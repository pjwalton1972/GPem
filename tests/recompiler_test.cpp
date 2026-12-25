// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs random ARM and Thumb programs on the recompiler and the interpreter side by side. They
// must agree on every register, all of memory and the clock, whenever they're stopped.
// Args: first seed, how many. Where there's no recompiler it has nothing to do.
#include "../core/arm9.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
using namespace gpem;

static u32 seed;
static u32 rnd() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static u32 rnd(u32 n) { return rnd() % n; }

static constexpr u32 SIZE = 1 << 20, CODE = 0x8000, CODE_SIZE = 0x1000, TABLE = 0x500000; // where programs can't change it

struct Machine : Bus {
    std::vector<u8> ram = std::vector<u8>(SIZE);
    CodeWatch watch;
    u32 device = 0;
    Arm9 cpu;
    explicit Machine(Arm9::Model m) : cpu(*this, m) {}
    u32 read(u32 a, int n) override {
        u32 v = 0;
        if (a < SIZE) std::memcpy(&v, &ram[a], size_t(n));
        else if (a >> 20 == TABLE >> 20) {
            // Sections of 1 MB: memory cached, the same uncached, the same write-through, a device, then nothing.
            static const u32 sections[4] = {0xC1E, 0xC12, 0xC1A, 0x300C12};
            const u32 i = (a - TABLE) / 4;
            v = i < 4 ? sections[i] : 0;
        } else if (a >> 20 == 3) { // a device, which may stop the CPU or interrupt it
            v = device = device * 69069 + static_cast<u32>(cpu.cycles());
            if (!(device >> 8 & 7)) cpu.stop();
            cpu.setIrq(!(device >> 12 & 7));
            if (n < 4) v &= (1u << n * 8) - 1;
        }
        return v;
    }
    void write(u32 a, u32 v, int n) override {
        if (a < SIZE) { std::memcpy(&ram[a], &v, size_t(n)); watch.changed(a, size_t(n)); }
        else device ^= v + a;
    }
    u8* hostPage(u32 a, bool) override { return a < SIZE ? &ram[a & ~0x3FFu] : nullptr; }
    Timing timing(u32 a) override { if (a < SIZE) return {int(a >> 10), 9, 3, 4, 20}; return {-1, 7, 7, 5, 1}; }
    u32 memoryPages() const override { return SIZE >> 10; }
    CodeWatch* codeWatch() override { return &watch; }
    u64 idleLimit() override { return 700; }
};

static u32 arm() {
    const u32 cc = rnd(3) ? 14u << 28 : rnd(15) << 28;
    const auto r = [] { return rnd(16) ? rnd(15) : 15u; };
    switch (rnd(24)) {
        case 0: case 1: case 2: case 3: case 4: case 5: // data processing by a constant or a shifted register
            return cc | (rnd() & 0x03F00000 & ~(rnd(2) ? 0u : 1u << 25)) | r() << 16 | rnd(15) << 12 | (rnd() & 0xFEF);
        case 6: case 7: return cc | (rnd() & 0x01F00000) | r() << 16 | rnd(15) << 12 | rnd(15) << 8 | (rnd() & 0x60) | 0x10 | rnd(15);
        case 8: return cc | (rnd() & 0x00300000) | rnd(15) << 16 | rnd(15) << 12 | rnd(15) << 8 | 0x90 | rnd(15);
        case 9: return cc | 0x00800000 | (rnd() & 0x00700000) | rnd(15) << 16 | rnd(15) << 12 | rnd(15) << 8 | 0x90 | rnd(15);
        case 10: case 11: case 12: // LDR and the like, near the base
            return cc | 0x04000000 | (rnd() & 0x01F00000) | r() << 16 | (rnd(30) ? rnd(15) : 15) << 12 | (rnd() & (rnd(3) ? 0xFC : 0xFF));
        case 13: return cc | 0x06000000 | (rnd() & 0x01F00000) | rnd(15) << 16 | rnd(15) << 12 | (rnd() & 0xFE0) | rnd(15);
        case 14: case 15: return cc | (rnd() & 0x01F00000) | r() << 16 | rnd(15) << 12 | (rnd() & 0xF00) | 0x90 | (1 + rnd(3)) << 5 | rnd(15);
        case 16: case 17: return cc | 0x08000000 | (rnd() & (rnd(12) ? 0x01B00000 : 0x01F00000)) | rnd(15) << 16 | (rnd() & (rnd(12) ? 0x7FFF : 0xFFFF) & (rnd(2) ? 0xFFFF : rnd()));
        case 18: return cc | 0x0A000000 | (rnd(8) ? 0 : 1u << 24) | ((rnd(2) ? rnd(30) : 0u - rnd(30)) & 0xFFFFFF);
        case 19: return cc | 0x01000090 | (rnd() & 0x00400000) | rnd(15) << 16 | rnd(15) << 12 | rnd(15);
        case 20: return rnd(3) ? cc | 0x010F0000 | rnd(15) << 12 : cc | 0x0128F000 | rnd(15);
        case 21: return rnd(4) ? cc | 0x0A000000 | (0u - 3 - rnd(14)) : rnd(2) ? cc | 0x0F000000 | rnd(99) : cc | 0x0E000110;
        case 22: return cc | 0x012FFF10 | rnd(15);
        default: return cc | 0x01A0F000 | rnd(15); // MOV pc
    }
}

static u16 thumbOp() {
    const u32 v = rnd();
    switch (rnd(40)) {
        case 0: return u16(0xD000 | rnd(14) << 8 | ((rnd(2) ? rnd(20) : 0u - rnd(20)) & 0xFF));
        case 1: return u16(0xE000 | ((rnd(2) ? rnd(20) : 0u - rnd(20)) & 0x7FF));
        case 2: return u16(0xB400 | (v & 0x9FF));       // PUSH, POP
        case 3: return u16(0xC000 | (v & 0xFFF));       // LDMIA, STMIA
        case 4: return u16(0xF000 | (rnd(2) ? 0 : 0x7FF));
        case 5: return u16(0xF800 | rnd(20));
        case 6: return u16(0x4400 | (v & 0x3BF));
        case 7: return u16(0xB000 | (v & 0x83));
        case 8: return rnd(3) ? u16(0x4700 | rnd(15) << 3) : u16(0xDF00);
        default: { const u16 o = u16(v); return o < 0xB000 && o >> 10 != 0x11 ? o : u16(o & 0x3FFF); }
    }
}

static void place(Machine& a, Machine& b, u32 at, u32 v, int n) {
    for (Machine* m : {&a, &b}) { std::memcpy(&m->ram[at], &v, size_t(n)); m->watch.changed(at, size_t(n)); }
}

static bool differ(Machine& a, Machine& b, bool quick) {
    for (int i = 0; i < 16; i++) if (a.cpu.reg(i) != b.cpu.reg(i)) return true;
    return a.cpu.cpsr() != b.cpu.cpsr() || a.cpu.spsr() != b.cpu.spsr() || a.cpu.cycles() != b.cpu.cycles() || a.cpu.faultAddress() != b.cpu.faultAddress() ||
           a.device != b.device || (!quick && a.ram != b.ram);
}

int main(int argc, char** argv) {
    const u32 first = argc > 1 ? u32(std::atoi(argv[1])) : 1, count = argc > 2 ? u32(std::atoi(argv[2])) : 300;
    u64 clocks = 0;
    for (u32 s = first; s < first + count; s++) {
        seed = s * 2654435761u | 1;
        const Arm9::Model model = rnd(4) ? Arm9::Model::ARM920T : Arm9::Model::ARM940T;
        auto a = std::make_unique<Machine>(model), b = std::make_unique<Machine>(model);
        if (!a->cpu.recompiling()) { std::puts("no recompiler here"); return 0; }
        b->cpu.useRecompiler(false);
        const bool thumb = rnd(2);
        // Exceptions go back to the start, or carry on after a call or an odd instruction.
        static const u32 vectors[8] = {0xE51FF004, 0xE1B0F00E, 0xE1B0F00E, 0xE59FF010, 0xE25EF004, 0, 0xE25EF004, 0xE25EF004};
        for (u32 i = 0; i < 8; i++) place(*a, *b, i * 4, vectors[i], 4);
        place(*a, *b, 0x24, CODE | thumb, 4);
        place(*a, *b, 0x0C, 0xEA00000B, 4);       // prefetch abort: to 0x40
        place(*a, *b, 0x40, 0xE59F0008, 4);       // LDR r0, [pc, 8]
        place(*a, *b, 0x44, 0xE161F000 | 0x00080000, 4); // MSR spsr, r0
        place(*a, *b, 0x48, 0xE59FE004, 4);       // LDR lr, [pc, 4]
        place(*a, *b, 0x4C, 0xE1B0F00E, 4);       // MOVS pc, lr
        place(*a, *b, 0x50, 0x10 | (thumb ? 0x20 : 0), 4);
        place(*a, *b, 0x54, CODE, 4);
        for (u32 i = CODE + CODE_SIZE; i < SIZE; i += 4) { u32 v = rnd(); std::memcpy(&a->ram[i], &v, 4); std::memcpy(&b->ram[i], &v, 4); }
        const auto write = [&](u32 at) { place(*a, *b, at, thumb ? thumbOp() : arm(), thumb ? 2 : 4); };
        const u32 length = rnd(3) ? 64 + rnd(200) : CODE_SIZE;
        for (u32 i = 0; i < CODE_SIZE; i += thumb ? 2 : 4) write(CODE + i);
        if (thumb) place(*a, *b, CODE + (length & ~1u), 0xE000 | (((0u - length) / 2 - 2) & 0x7FF), 2);
        else place(*a, *b, CODE + (length & ~3u) % CODE_SIZE, 0xEA000000 | (((0u - (length & ~3u) % CODE_SIZE) / 4 - 2) & 0xFFFFFF), 4);
        const u32 mode = rnd(3) ? 0x10 : rnd(2) ? 0x1F : 0x13;
        for (Machine* m : {a.get(), b.get()}) {
            if (model == Arm9::Model::ARM920T) m->cpu.setPageTables(TABLE);
            m->cpu.setCpsr(mode | (thumb ? 0x20 : 0));
            m->cpu.setReg(15, CODE);
            if (s % 7 == 0) m->cpu.setBusRatio(2);
        }
        const auto point = [&] {
            for (int i = 0; i < 15; i++) {
                const u32 v = rnd(3) ? (model == Arm9::Model::ARM920T ? rnd(20) ? rnd(3) : 3 + rnd(2) : 0) << 20 | (CODE + CODE_SIZE + rnd(rnd(2) ? 0x800 : 0xE0000)) & ~(rnd(4) ? 3u : 0u) : rnd(3) ? rnd() : rnd(70);
                a->cpu.setReg(i, v); b->cpu.setReg(i, v);
            }
        };
        point();
        for (int k = 0; k < 400; k++) {
            const u64 n = rnd(4) ? 1 + rnd(4000) : 1 + rnd(40);
            a->cpu.run(n); b->cpu.run(n);
            if (differ(*a, *b, k % 40)) {
                std::printf("seed %u differs at stop %d (%s, %s)\n", s, k, thumb ? "Thumb" : "ARM", model == Arm9::Model::ARM920T ? "920T" : "940T");
                for (Machine* m : {a.get(), b.get()}) {
                    std::printf("%s clock %llu cpsr %08x spsr %08x far %08x device %08x\n", m == a.get() ? "recompiler " : "interpreter", (unsigned long long)m->cpu.cycles(), m->cpu.cpsr(), m->cpu.spsr(), m->cpu.faultAddress(), m->device);
                    for (int i = 0; i < 16; i++) std::printf(" %08x", m->cpu.reg(i));
                    std::puts("");
                }
                return 1;
            }
            if (!rnd(6)) point();
            if (!rnd(10)) write(CODE + (rnd(length) & (thumb ? ~1u : ~3u))); // rewrite some of it
            if (!rnd(12)) { const bool on = rnd(2); a->cpu.setIrq(on); b->cpu.setIrq(on); }
            if (!rnd(30) || a->cpu.reg(15) - CODE >= CODE_SIZE) for (Machine* m : {a.get(), b.get()}) { m->cpu.setCpsr(mode | (thumb ? 0x20 : 0)); m->cpu.setReg(15, CODE); }
        }
        clocks += a->cpu.cycles();
    }
    std::printf("%u programs, %llu million clocks: all the same\n", count, (unsigned long long)clocks / 1000000);
}
