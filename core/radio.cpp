// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "radio.h"
#include "gp32.h"
#include <algorithm>
#include <cstring>
#include <random>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace gpem {

using namespace std::chrono_literals;

// A packet: "GPmR", a version, its kind, the sender, and then
//   CALL    the size of group it's looking for      to everyone
//   INVITE  the group, its size, its members        from the lowest of them, until all have accepted
//   ACCEPT  the group
//   DATA    the group, which byte is first, the bytes; repeated until acknowledged
//   ACK     the group, the next byte wanted
//   BYE     the group
enum Kind : u8 { CALL = 1, INVITE, ACCEPT, DATA, ACK, BYE };
static constexpr u8 NAME[5] = {'G', 'P', 'm', 'R', 1};

static void put32(std::vector<u8>& b, u32 v) { for (int i = 0; i < 4; i++) b.push_back(static_cast<u8>(v >> i * 8)); }
static u32 get32(const u8* p) { return p[0] | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24; }

// Two sockets: one at the port that everyone calls, which others on this computer may be
// listening to as well, and one of our own for the rest.
struct Radio::Net {
#ifdef _WIN32
    using Socket = SOCKET;
    static constexpr Socket NONE = INVALID_SOCKET;
    static void close(Socket s) { closesocket(s); }
    static void quick(Socket s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); }
    Net() { WSADATA d; WSAStartup(MAKEWORD(2, 2), &d); }
    ~Net() { shut(); WSACleanup(); }
#else
    using Socket = int;
    static constexpr Socket NONE = -1;
    static void close(Socket s) { ::close(s); }
    static void quick(Socket s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
    Net() = default;
    ~Net() { shut(); }
#endif
    Socket ear = NONE, own = NONE;
    void shut() { if (ear != NONE) close(ear); if (own != NONE) close(own); ear = own = NONE; }
    static sockaddr_in address(u32 ip, u16 port) { sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = ip; a.sin_port = port; return a; }
    bool open(u16 port) {
        if (own != NONE) return true;
        const int on = 1;
        ear = socket(AF_INET, SOCK_DGRAM, 0);
        own = socket(AF_INET, SOCK_DGRAM, 0);
        if (ear == NONE || own == NONE) { shut(); return false; }
        setsockopt(ear, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on);
#ifdef SO_REUSEPORT
        setsockopt(ear, SOL_SOCKET, SO_REUSEPORT, reinterpret_cast<const char*>(&on), sizeof on);
#endif
        setsockopt(own, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
        const sockaddr_in a = address(htonl(INADDR_ANY), htons(port)), b = address(htonl(INADDR_ANY), 0);
        if (bind(ear, reinterpret_cast<const sockaddr*>(&a), sizeof a) || bind(own, reinterpret_cast<const sockaddr*>(&b), sizeof b)) { shut(); return false; }
        quick(ear);
        quick(own);
        return true;
    }
    void send(const std::vector<u8>& b, u32 ip, u16 port) {
        const sockaddr_in a = address(ip, port);
        sendto(own, reinterpret_cast<const char*>(b.data()), static_cast<int>(b.size()), 0, reinterpret_cast<const sockaddr*>(&a), sizeof a);
    }
    void call(const std::vector<u8>& b, u16 port) { // everyone on every network we're on, and this computer
        std::vector<u32> to = {htonl(INADDR_BROADCAST), htonl(0x7FFFFFFF)};
#ifndef _WIN32
        ifaddrs* all = nullptr;
        if (getifaddrs(&all) == 0) {
            for (const ifaddrs* i = all; i; i = i->ifa_next)
                if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_BROADCAST) && (i->ifa_flags & IFF_UP) && i->ifa_broadaddr)
                    to.push_back(reinterpret_cast<const sockaddr_in*>(i->ifa_broadaddr)->sin_addr.s_addr);
            freeifaddrs(all);
        }
#endif
        for (const u32 ip : to) send(b, ip, htons(port));
    }
    // 0 if there's nothing more
    int receive(u8* p, int n, Address& from) {
        for (const Socket s : {own, ear}) {
            sockaddr_in a{};
            socklen_t k = sizeof a;
            const auto got = recvfrom(s, reinterpret_cast<char*>(p), n, 0, reinterpret_cast<sockaddr*>(&a), &k);
            if (got > 0) { from = {static_cast<u32>(a.sin_addr.s_addr), a.sin_port}; return static_cast<int>(got); }
        }
        return 0;
    }
};

Radio::Radio(u16 port) : port_(port) {}
Radio::~Radio() { leave(); }

bool Radio::open() {
    if (!net_) net_ = std::make_unique<Net>();
    if (!id_) { std::random_device r; while (!id_) id_ = r() ^ static_cast<u32>(Clock::now().time_since_epoch().count()); }
    return net_->open(port_);
}

void Radio::send(u8 kind, const std::vector<u8>& body, const Address* to) {
    if (!net_ || net_->own == Net::NONE) return;
    std::vector<u8> b(NAME, NAME + sizeof NAME);
    b.push_back(kind);
    put32(b, id_);
    b.insert(b.end(), body.begin(), body.end());
    if (to) net_->send(b, to->ip, to->port); else net_->call(b, port_);
}

void Radio::leave() {
    if (state_ == PLAYING || state_ == INVITING) {
        std::vector<u8> b;
        put32(b, group_);
        for (int i = 0; i < 3; i++) for (const u32 m : members_) if (const auto p = peers_.find(m); p != peers_.end()) send(BYE, b, &p->second.at);
    }
    state_ = IDLE;
    members_.clear();
    peers_.clear();
    orders_.clear();
    answers_.clear();
    history_.clear();
    historyStart_ = 0;
    if (net_) net_->shut(); // nothing's listening when it isn't wanted
}

std::string Radio::takeNews() { std::string s; s.swap(news_); return s; }

void Radio::begin(int number) {
    number_ = number;
    state_ = PLAYING;
    invited_ = Clock::now();
    history_.clear();
    historyStart_ = 0;
    for (size_t i = 0; i < members_.size(); i++) if (members_[i] != id_) { Peer& p = peers_[members_[i]]; p.number = static_cast<int>(i); p.sent = p.wanted = 0; p.seen = Clock::now(); }
    answers_.insert(answers_.end(), {1, static_cast<u8>(number)});
    news_ = "Wireless: connected, you're player " + std::to_string(number + 1);
}

void Radio::command(u8 what, u8 value) {
    switch (what) {
        case 0x01:
            leave();
            if (!open()) { news_ = "Wireless: no network"; return; }
            size_ = std::clamp(value + 1, 1, 4);
            state_ = SEEKING;
            called_ = {};
            news_ = "Wireless: looking for others";
            break;
        case 0x10:
            if (state_ != PLAYING) return;
            history_.push_back(value);
            answers_.insert(answers_.end(), {0x10, value});
            for (const u32 m : members_) if (m != id_) sendData(peers_[m]);
            break;
        case 0x04: leave(); break;
        default: break;
    }
}

void Radio::sendData(Peer& p) {
    const u32 end = historyStart_ + static_cast<u32>(history_.size());
    if (p.sent >= end || p.sent < historyStart_ || !p.at.port) return;
    std::vector<u8> b;
    put32(b, group_);
    put32(b, p.sent);
    const size_t at = p.sent - historyStart_, n = std::min<size_t>(history_.size() - at, 256);
    b.insert(b.end(), history_.begin() + static_cast<std::ptrdiff_t>(at), history_.begin() + static_cast<std::ptrdiff_t>(at + n));
    send(DATA, b, &p.at);
    p.told = Clock::now();
}

void Radio::receive(const u8* p, size_t n, Address from) {
    if (n < 10 || std::memcmp(p, NAME, sizeof NAME)) return;
    const u8 kind = p[5];
    const u32 id = get32(p + 6);
    if (id == id_) return;
    p += 10;
    n -= 10;
    const auto now = Clock::now();
    if (kind == CALL) {
        const bool ours = std::find(members_.begin(), members_.end(), id) != members_.end();
        if (n < 1 || state_ == IDLE || (state_ == PLAYING && !ours) || peers_.size() >= 64) return;
        Peer& q = peers_[id];
        q.at = from;
        q.seen = now;
        q.size = p[0];
        return;
    }
    if (n < 4) return;
    const u32 group = get32(p);
    p += 4;
    n -= 4;
    if (kind == INVITE) {
        if (n < 1 || p[0] < 2 || p[0] > 4 || n < 1 + p[0] * 4u) return;
        std::vector<u32> members;
        for (u32 i = 0; i < p[0]; i++) members.push_back(get32(p + 1 + i * 4));
        const auto me = std::find(members.begin(), members.end(), id_);
        if (me == members.end() || members[0] != id) return;
        std::vector<u8> b;
        put32(b, group);
        if (state_ == PLAYING && group == group_) { send(ACCEPT, b, &from); return; } // it missed the last one
        if (state_ != SEEKING || p[0] != size_) return;
        group_ = group;
        members_ = members;
        peers_[id].at = from;
        begin(static_cast<int>(me - members.begin()));
        send(ACCEPT, b, &from);
        return;
    }
    if (group != group_ || std::find(members_.begin(), members_.end(), id) == members_.end()) return;
    Peer& q = peers_[id];
    q.at = from;
    q.seen = now;
    if (kind == ACCEPT) {
        q.accepted = true;
        if (state_ == INVITING && std::all_of(members_.begin() + 1, members_.end(), [&](u32 m) { return peers_[m].accepted; })) begin(0);
        return;
    }
    if (state_ != PLAYING) return;
    if (kind == DATA && n >= 4) {
        const u32 first = get32(p);
        p += 4;
        n -= 4;
        if (first <= q.wanted) for (u32 i = q.wanted - first; i < n; i++) { answers_.insert(answers_.end(), {static_cast<u8>(q.number), p[i]}); q.wanted++; }
        std::vector<u8> b;
        put32(b, group_);
        put32(b, q.wanted);
        send(ACK, b, &from);
    } else if (kind == ACK && n >= 4) {
        const u32 wanted = get32(p);
        if (wanted > q.sent && wanted <= historyStart_ + history_.size()) q.sent = wanted;
        u32 all = ~0u;
        for (const u32 m : members_) if (m != id_) all = std::min(all, peers_[m].sent);
        if (all > historyStart_ + 1024) { history_.erase(history_.begin(), history_.begin() + (all - historyStart_)); historyStart_ = all; }
    } else if (kind == BYE) {
        news_ = "Wireless: player " + std::to_string(q.number + 1) + " has gone";
    }
}

void Radio::exchange(Gp32& g) {
    if (g.restarts() != restarts_) { leave(); restarts_ = g.restarts(); } // it's not the console it was
    const std::vector<u8> sent = g.takeSent(0);
    const u32 baud = g.baud(0); // other things that use the port don't speak at its speed
    if (!sent.empty() && baud > 17000 && baud < 21500) {
        orders_.insert(orders_.end(), sent.begin(), sent.end());
        size_t at = 0;
        std::vector<u8> all;
        all.swap(orders_);
        while (at + 2 <= all.size()) {
            const u8 what = all[at];
            if (what != 0x01 && what != 0x04 && what != 0x10) { at++; continue; } // out of step
            command(what, all[at + 1]);
            at += 2;
        }
        orders_.assign(all.begin() + static_cast<std::ptrdiff_t>(at), all.end());
    }
    if (state_ == IDLE) return;

    u8 packet[1500];
    Address from;
    for (int i = 0, n; i < 200 && state_ != IDLE && (n = net_->receive(packet, sizeof packet, from)) > 0; i++) receive(packet, static_cast<size_t>(n), from);

    const auto now = Clock::now();
    // With three or more, some may not have heard each other yet, so they go on calling for a while.
    if ((looking() || (state_ == PLAYING && size_ > 2 && now - invited_ < 5s)) && now - called_ > 200ms) {
        called_ = now;
        send(CALL, {static_cast<u8>(looking() ? size_ : 0)}, nullptr);
    }
    if (state_ == SEEKING) {
        if (size_ < 2) { members_ = {id_}; begin(0); }
        std::vector<u32> others;
        for (const auto& [id, p] : peers_) if (p.size == size_ && now - p.seen < 1s) others.push_back(id);
        if (state_ == SEEKING && others.size() + 1 >= static_cast<size_t>(size_) && id_ < others[0]) { // the lowest asks the rest
            members_ = {id_};
            for (int i = 0; i + 1 < size_; i++) { members_.push_back(others[static_cast<size_t>(i)]); peers_[others[static_cast<size_t>(i)]].accepted = false; }
            group_ = std::random_device()();
            state_ = INVITING;
            invited_ = now;
            called_ = {};
        }
    }
    if (state_ == INVITING) {
        if (now - invited_ > 2s) state_ = SEEKING;
        else for (size_t i = 1; i < members_.size(); i++) if (Peer& p = peers_[members_[i]]; !p.accepted && now - p.told > 50ms) {
            std::vector<u8> b;
            put32(b, group_);
            b.push_back(static_cast<u8>(members_.size()));
            for (const u32 m : members_) put32(b, m);
            send(INVITE, b, &p.at);
            p.told = now;
        }
    }
    if (state_ == PLAYING) for (const u32 m : members_) {
        if (m == id_) continue;
        Peer& p = peers_[m];
        if (now - p.told > 30ms) sendData(p);
        const bool waiting = p.sent < historyStart_ + history_.size() && now - p.seen > 4s;
        if (waiting && !p.silent && news_.empty()) news_ = "Wireless: player " + std::to_string(p.number + 1) + " isn't answering";
        p.silent = waiting;
    }
    if (!answers_.empty()) { g.received(0, answers_); answers_.clear(); }
}

} // namespace gpem
