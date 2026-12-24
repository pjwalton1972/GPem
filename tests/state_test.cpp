// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A console restored from a state must carry on exactly as the original did.
// Args: firmware.bin|- card.smc|program.gxb [frames to run first]
#include "../core/cardimage.h"
#include "../core/gp32.h"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
using namespace gpem;
static std::vector<u8> slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static void run(Gp32& g, int from, int to) {
    for (int f = from; f < to; f++) {
        g.setButtons(f < 36 ? 32 : (f % 140) < 6 ? 64 : (f % 90) < 40 ? 4 : 0);
        g.audio().clear();
        g.runFrame();
    }
}
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string rom = argv[1], file = argv[2];
    const int first = argc > 3 ? std::atoi(argv[3]) : 120;
    std::vector<u8> card = slurp(file);
    if (file.ends_with(".gxb")) card = makeCard({{"GAME/T.GXB", card}, {"AUTORUN.GPM", {}}});
    auto make = [&] { auto g = std::make_unique<Gp32>(); if (rom != "-") g->loadFirmware(slurp(rom)); return g; };
    auto a = make(), b = make();
    if (!a->card().load(card)) return 2;
    run(*a, 0, first);
    const std::vector<u8> s = a->saveState();
    run(*a, first, first + 200);
    if (b->loadState(s) != Gp32::Load::Done) { std::puts("state refused"); return 1; }
    run(*b, first, first + 200);
    const std::vector<u8> x = a->saveState(), y = b->saveState();
    std::vector<u8> bad = s;
    bad[bad.size() / 2] ^= 1;
    if (b->loadState(bad) != Gp32::Load::Bad || b->loadState({s.begin(), s.begin() + 5000}) != Gp32::Load::Bad || b->saveState() != y) { std::puts("damaged state accepted"); return 1; }
    b->loadFirmware(std::vector<u8>(0x80000));
    if (b->loadState(s) != Gp32::Load::OtherFirmware) { std::puts("wrong firmware accepted"); return 1; }
    std::printf("%s, %zu KB\n", x == y ? "identical" : "DIFFERENT", s.size() / 1024);
    return x != y;
}
