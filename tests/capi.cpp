// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Flat C interface so the Python fuzzer can drive one CPU instruction at a time.
#include "../core/arm9.h"
#include <cstring>
using namespace gpem;
struct Flat : Bus {
    u8 mem[0x10000] = {};
    u32 read(u32 a, int n) override { u32 v = 0; if (a < sizeof mem) std::memcpy(&v, mem + a, n); return v; }
    void write(u32 a, u32 v, int n) override { if (a < sizeof mem) std::memcpy(mem + a, &v, n); }
    u8* hostPage(u32 a, bool) override { return a < sizeof mem ? mem + a : nullptr; }
};
static Flat bus;
static Arm9 cpu(bus, Arm9::Model::ARM920T);
extern "C" {
u8* mem() { return bus.mem; }
void run_one(u32* r, u32* cpsr) {
    cpu.setCpsr(*cpsr);
    for (int i = 0; i < 16; i++) cpu.setReg(i, r[i]);
    cpu.step();
    for (int i = 0; i < 16; i++) r[i] = cpu.reg(i);
    *cpsr = cpu.cpsr();
}
}
