// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sharp SM8500 CPU, as in the Tiger Game.com's SM8521: 8-bit, with 16 registers in any of 32 places, and the machine's own
// registers and memory all within an instruction's reach. Sharp never published its instructions: these are what Wilbert Pol
// worked out for MAME.
#pragma once
#include <cstdint>

namespace gpem {

class Bus8500 {
public:
    virtual ~Bus8500() = default;
    virtual uint8_t read(uint16_t a) = 0;
    virtual void write(uint16_t a, uint8_t v) = 0;
};

class Sm8500 {
public:
    explicit Sm8500(Bus8500* bus) : bus_(bus) {}
    enum : uint8_t { CF = 0x80, ZF = 0x40, SF = 0x20, VF = 0x10, DF = 8, HF = 4, BF = 2, IF = 1 };
    // Requests, as they are in the two registers of them
    enum Ask : uint16_t { DMA = 0x8000, TIMER0 = 0x4000, UART = 0x800, LCD = 0x100, TIMER1 = 0x40, CLOCK = 0x10 };
    void reset();
    int step();                       // returns its cycles
    void ask(uint16_t which) { asked |= which; }

    uint16_t pc = 0, sp = 0, enabled = 0, asked = 0;
    uint8_t sys = 0, ps0 = 0, ps1 = 0; // ps0: where the registers are, and the level of interrupts; ps1: the flags
    bool halted = false;
    uint8_t depth = 0;                // of interrupts

    uint8_t r[0x108] = {};
    uint8_t peek(int n) const { return r[(ps0 & 0xF8) + n]; }
    template <class S> void state(S& s) { s(pc); s(sp); s(enabled); s(asked); s(sys); s(ps0); s(ps1); s(halted); s(depth); s(r); }

private:
    Bus8500* bus_;

    uint8_t rd(uint32_t a);
    void wr(uint32_t a, uint8_t v);
    uint16_t rd16(uint32_t a) { const uint8_t hi = rd(a); return uint16_t(hi << 8 | rd(a + 1)); }
    void wr16(uint32_t a, uint16_t v) { wr(a, uint8_t(v >> 8)); wr(a + 1, uint8_t(v)); }
    uint8_t next() { return rd(pc++); }
    uint16_t next16() { const uint8_t hi = next(); return uint16_t(hi << 8 | next()); }
    bool wide() const { return sys & 0x40; } // the stack pointer: 16 bits, or 8
    void push(uint8_t v) { if (wide()) wr(--sp, v); else { sp = uint16_t((sp & 0xFF00) | ((sp - 1) & 0xFF)); wr(sp & 0xFF, v); } }
    uint8_t pop();
    void push16(uint16_t v) { push(uint8_t(v)); push(uint8_t(v >> 8)); }
    uint16_t pop16() { const uint8_t hi = pop(); return uint16_t(hi << 8 | pop()); }

    void flags(uint8_t which, uint32_t f) { ps1 = uint8_t((ps1 & ~which) | f); }
    uint8_t sum(int op, uint8_t a, uint8_t b);
    uint16_t sum16(int op, uint16_t a, uint16_t b);
    uint8_t change(int op, uint8_t v);
    uint8_t adjust(uint8_t v);
    void bits(int op, uint8_t which, uint8_t v);
    bool when(int cc) const;
    int interrupt();
    int run(uint8_t op);
};

} // namespace gpem
