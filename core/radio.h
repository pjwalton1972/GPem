// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The GP32's wireless link: a radio module on the EXT socket, for up to four players in a room.
// It takes orders from the serial port, two bytes each. Here the room is the local network:
// consoles that are looking for others find them by themselves.
//   01 n   find a group of n + 1. The answer, when there is one, is 01 and which player this is, from 0.
//   10 v   send v to the others. The answer is the same again; the others get the sender's number and v.
//   04 00  leave.
// (Worked out from what games send and expect. What the others' first byte is with three or four isn't known.)
#pragma once
#include "arm9.h"
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gpem {

class Gp32;

class Radio {
public:
    static constexpr u16 PORT = 32032;
    explicit Radio(u16 port = PORT);
    ~Radio();
    Radio(const Radio&) = delete;
    Radio& operator=(const Radio&) = delete;
    // Once a frame, after the console has run
    void exchange(Gp32& g);
    void leave(); // when that console isn't running any more
    std::string takeNews(); // what to tell the player, once
    bool looking() const { return state_ == SEEKING || state_ == INVITING; }
    bool playing() const { return state_ == PLAYING; }

private:
    using Clock = std::chrono::steady_clock;
    struct Net; // sockets
    struct Address { u32 ip = 0; u16 port = 0; }; // as the network has them
    struct Peer {
        Address at;
        Clock::time_point seen{};
        int size = 0;        // of the group it's looking for: 0 if it isn't
        bool accepted = false, silent = false;
        int number = 0;
        u32 sent = 0, wanted = 0; // the next to acknowledge, and the next to come
        Clock::time_point told{};
    };
    enum State { IDLE, SEEKING, INVITING, PLAYING };
    void command(u8 what, u8 value);
    void receive(const u8* p, size_t n, Address from);
    void send(u8 kind, const std::vector<u8>& body, const Address* to);
    void sendData(Peer& p);
    void begin(int number);
    bool open();

    u16 port_;
    std::unique_ptr<Net> net_;
    State state_ = IDLE;
    u32 id_ = 0, group_ = 0;
    int size_ = 2, number_ = 0;
    std::vector<u32> members_;
    std::map<u32, Peer> peers_;
    std::vector<u8> orders_, answers_, history_; // history: all that this console has sent in this group
    u32 historyStart_ = 0;
    Clock::time_point called_{}, invited_{};
    std::string news_;
    u32 restarts_ = 0;
};

} // namespace gpem
