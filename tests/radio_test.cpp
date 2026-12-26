// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The GP32's serial port, and its wireless link between two, three and four consoles on this computer.
#include "../core/gp32.h"
#include "../core/radio.h"
#include <cstdio>
#include <memory>
#include <thread>
using namespace gpem;

static int bad;
static void check(const char* what, bool ok) { if (!ok) { std::printf("WRONG: %s\n", what); bad++; } }
static constexpr u32 UART = 0x15000000;

struct Console {
    std::unique_ptr<Gp32> g = std::make_unique<Gp32>();
    Radio radio;
    std::vector<u8> got;
    explicit Console(u16 port) : radio(port) {
        g->runFrame();
        g->write(UART, 3, 4);
        const u32 pclk = g->fclk() / (g->read(0x14800014, 4) & 2 ? 2 : 1) / (g->read(0x14800014, 4) & 1 ? 2 : 1);
        g->write(UART + 0x28, (pclk + 19200 * 8) / (19200 * 16) - 1, 4);
        g->write(UART + 8, 1, 4); // buffers on; asked, not told
        g->write(UART + 4, 5, 4);
    }
    void send(std::initializer_list<int> b) { for (int v : b) g->write(UART + 0x20, static_cast<u32>(v), 1); }
    void run() {
        g->runFrame();
        radio.exchange(*g);
        while (g->read(UART + 0x10, 4) & 1) got.push_back(static_cast<u8>(g->read(UART + 0x24, 1)));
    }
};

static void play(int players, u16 port) {
    std::vector<std::unique_ptr<Console>> c;
    for (int i = 0; i < players; i++) c.push_back(std::make_unique<Console>(port));
    const auto turn = [&](int most, auto done) { for (int f = 0; f < most && !done(); f++) { for (auto& x : c) x->run(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); } };
    for (auto& x : c) { x->send({1, players - 1}); x->run(); x->run(); }
    turn(800, [&] { bool all = true; for (auto& x : c) all = all && x->got.size() >= 2; return all; });
    int numbers = 0;
    for (auto& x : c) if (x->got.size() == 2 && x->got[0] == 1) numbers |= 1 << x->got[1];
    check("everyone has a number", numbers == (1 << players) - 1);
    if (numbers != (1 << players) - 1) return;
    std::vector<int> me;
    for (auto& x : c) { me.push_back(x->got[1]); x->got.clear(); }
    constexpr int TURNS = 60;
    for (int t = 0; t < TURNS; t++) {
        for (int i = 0; i < players; i++) c[static_cast<size_t>(i)]->send({0x10, (t * 7 + me[static_cast<size_t>(i)]) & 255});
        turn(400, [&] { bool all = true; for (auto& x : c) all = all && x->got.size() >= static_cast<size_t>(t + 1) * 2 * static_cast<size_t>(players); return all; });
    }
    for (int i = 0; i < players; i++) { // each hears itself, and all the others, in order
        std::vector<int> next(4);
        const std::vector<u8>& g = c[static_cast<size_t>(i)]->got;
        check("nothing's missing", g.size() == static_cast<size_t>(TURNS * 2 * players));
        bool right = true;
        for (size_t k = 0; k + 1 < g.size(); k += 2) { const int from = g[k] == 0x10 ? me[static_cast<size_t>(i)] : g[k]; right = right && from < players && g[k + 1] == ((next[static_cast<size_t>(from & 3)]++ * 7 + from) & 255); }
        check("it's all in order", right);
    }
    c[0]->send({4, 0});
    c[0]->run(); c[0]->run();
    c[1]->radio.takeNews();
    std::string news;
    turn(100, [&] { news = c[1]->radio.takeNews(); return !news.empty(); });
    check("told when one leaves", news.find("has gone") != std::string::npos && !c[0]->radio.playing());
}

int main() {
    { // the port by itself: 16 bytes at a time, and as fast as it should be
        Console a(1);
        const u32 baud = a.g->baud(0);
        check("speed", baud > 18500 && baud < 19900);
        for (int i = 0; i < 40; i++) a.g->write(UART + 0x20, static_cast<u32>(i), 1);
        check("full", a.g->read(UART + 0x18, 4) >> 9 & 1);
        a.g->runFrame();
        const std::vector<u8> sent = a.g->takeSent(0);
        check("what's sent", sent.size() == 17 && sent[16] == 16);
        std::vector<u8> long_(100);
        for (size_t i = 0; i < 100; i++) long_[i] = static_cast<u8>(i);
        a.g->received(0, long_);
        a.g->runFrame();
        check("what's come", (a.g->read(UART + 0x18, 4) & 0x100) && a.g->read(UART + 0x24, 1) == 0 && a.g->read(UART + 0x24, 1) == 1 && a.g->read(UART + 0x14, 4) == 1);
        const auto s = a.g->saveState();
        a.g->runFrame();
        const auto x = a.g->saveState();
        check("states", a.g->loadState(s) == Gp32::Load::Done);
        a.g->runFrame();
        check("the same again", a.g->saveState() == x);
    }
    const u16 port = static_cast<u16>(20000 + std::chrono::steady_clock::now().time_since_epoch().count() / 1000 % 20000);
    for (int n = 2; n <= 4; n++) play(n, static_cast<u16>(port + n));
    std::printf(bad ? "%d wrong\n" : "all well\n", bad);
    return bad != 0;
}
