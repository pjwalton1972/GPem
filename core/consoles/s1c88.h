// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Epson S1C88 CPU, as in the Pokémon Mini, whose homebrew writers first called it the Minx: 8-bit, with 16-bit pairs and
// 24-bit addresses. From Epson's manual, with the table of times that Bryon Vandiver keeps for minimon.
#pragma once
#include <cstdint>

namespace gpem {

class Bus88 {
public:
    virtual ~Bus88() = default;
    virtual uint8_t read(uint32_t a) = 0;
    virtual void write(uint32_t a, uint8_t v) = 0;
};

class S1c88 {
public:
    explicit S1c88(Bus88* bus) : bus_(bus) {}
    enum : uint8_t { ZF = 1, CF = 2, VF = 4, NF = 8, DF = 0x10, UF = 0x20 };
    void reset(int vector);
    int step();                          // returns its cycles, each four clocks
    void interrupt(int vector, int level);
    int mask() const { return sc >> 6; }
    bool ready() const { return nb == cb; } // not between choosing a bank and jumping to it

    uint16_t pc = 0, sp = 0, ba = 0, hl = 0, ix = 0, iy = 0;
    uint8_t sc = 0xC0, br = 0, ep = 0, xp = 0, yp = 0, cb = 0, nb = 1;
    bool halted = false;

    template <class S> void state(S& s) { s(pc); s(sp); s(ba); s(hl); s(ix); s(iy); s(sc); s(br); s(ep); s(xp); s(yp); s(cb); s(nb); s(halted); }

private:
    Bus88* bus_;
    int cycles_ = 0;

    uint8_t rd(uint32_t a) { return bus_->read(a & 0xFFFFFF); }
    void wr(uint32_t a, uint8_t v) { bus_->write(a & 0xFFFFFF, v); }
    static uint32_t after(uint32_t a) { return (a & 0xFF0000) | ((a + 1) & 0xFFFF); } // stays in its page
    uint16_t rd16(uint32_t a) { const uint8_t lo = rd(a); return uint16_t(lo | rd(after(a)) << 8); }
    void wr16(uint32_t a, uint16_t v) { wr(a, uint8_t(v)); wr(after(a), uint8_t(v >> 8)); }
    uint8_t next() { const uint32_t a = pc & 0x8000 ? uint32_t(cb) << 15 | (pc & 0x7FFF) : pc; pc++; return rd(a); }
    uint16_t next16() { const uint8_t lo = next(); return uint16_t(lo | next() << 8); }
    void push(uint8_t v) { wr(--sp, v); }
    uint8_t pop() { return rd(sp++); }
    void push16(uint16_t v) { push(uint8_t(v >> 8)); push(uint8_t(v)); }
    uint16_t pop16() { const uint8_t lo = pop(); return uint16_t(lo | pop() << 8); }

    uint8_t get(int r) const { const uint16_t v = r < 2 ? ba : hl; return uint8_t(r & 1 ? v >> 8 : v); } // A B L H
    void set(int r, uint8_t v) { uint16_t& p = r < 2 ? ba : hl; p = uint16_t(r & 1 ? (p & 0xFF) | v << 8 : (p & 0xFF00) | v); }
    uint16_t& pair(int r) { return r == 0 ? ba : r == 1 ? hl : r == 2 ? ix : iy; }
    uint32_t at(int how); // where [BR:ll] [HL] [IX] [IY] are
    uint32_t indexed(int how);
    void flags(uint8_t which, uint8_t f) { sc = uint8_t((sc & ~which) | f); }
    void sign(uint8_t v) { flags(ZF | NF, uint8_t((v ? 0 : ZF) | (v & 0x80 ? NF : 0))); }
    uint8_t sum(int op, uint8_t a, uint8_t b);
    uint16_t sum16(int op, uint16_t a, uint16_t b);
    uint8_t shift(int op, uint8_t v);
    bool when(int cc) const;
    void go(uint16_t to) { pc = to; cb = nb; }
    void call(uint16_t to) { push(cb); push16(pc); go(to); }
    void back() { pc = pop16(); cb = nb = pop(); }
    void first(int op);
    void ce(int op);
    void cf(int op);
};

} // namespace gpem
