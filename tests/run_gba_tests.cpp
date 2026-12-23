// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs jsmolka's gba-tests (MIT) for their ARM/Thumb coverage. Not a GBA emulator:
// just enough memory map for the test code. Args: rom, result register.
// The register holds the first failing test number, or 0.
#include "../core/arm9.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
using namespace gpem;
struct Map : Bus {
    std::vector<u8> rom, ram = std::vector<u8>(0x100000);
    u32 toggles = 0;
    u8* at(u32 a) {
        if (a >> 24 == 8) { a &= 0xFFFFFF; return a + 4 <= rom.size() ? &rom[a] : nullptr; }
        if (a >> 24 == 0 || a >> 24 == 4) return nullptr;
        return &ram[(a >> 24 & 7) << 17 | (a & (a >> 24 == 3 ? 0x7FFF : 0x1FFFF))];
    }
    u32 read(u32 a, int n) override { u32 v = 0; if (a >> 24 == 4) return ++toggles & 1; if (u8* p = at(a)) std::memcpy(&v, p, n); return v; }
    void write(u32 a, u32 v, int n) override { if (a >> 24 != 8) if (u8* p = at(a)) std::memcpy(p, &v, n); }
};
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    Map m;
    std::ifstream f(argv[1], std::ios::binary);
    m.rom.assign(std::istreambuf_iterator<char>(f), {});
    m.rom.resize(m.rom.size() + 4096);
    Arm9 cpu(m, Arm9::Model::ARM920T);
    cpu.setCpsr(0x1F);
    cpu.setReg(13, 0x03007F00);
    cpu.setReg(15, 0x08000000);
    // The suite first polls the display status register after its last (or first failing) test.
    // A failing test ends "b eval"; for tests that check ARM7-only behaviour (extra args)
    // we resume right after that branch, which is where the next test starts.
    const int rr = std::atoi(argv[2]);
    int skipped = 0;
    for (;;) {
        u32 from = 0;
        bool thumb = false;
        m.toggles = 0;
        for (int i = 0; i < 5000000 && !m.toggles; i++) {
            const u32 pc = cpu.reg(15), size = cpu.cpsr() & 0x20 ? 2 : 4;
            cpu.step();
            if (cpu.reg(15) != pc + size) { from = pc + size; thumb = size == 2; }
        }
        bool allowed = false;
        for (int i = 3; i < argc; i++) allowed |= cpu.reg(rr) && static_cast<u32>(std::atoi(argv[i])) == cpu.reg(rr);
        if (!allowed) break;
        skipped++;
        cpu.setReg(rr, 0);
        cpu.setCpsr((cpu.cpsr() & ~0x20u) | (thumb ? 0x20 : 0));
        cpu.setReg(15, from);
    }
    std::printf("%s: %s %u (%d ARM7-only skipped, %llu instructions)\n", argv[1], cpu.reg(rr) ? "FAILED test" : "passed", cpu.reg(rr), skipped, (unsigned long long)cpu.cycles());
    return cpu.reg(rr) != 0 || !m.toggles;
}
