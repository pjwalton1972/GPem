// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Hudson's HuC6280: a 65C02 with more instructions, and pages of 8 KB from two megabytes.
// Each cycle is a call to its bus, so everything else keeps time with it.
#pragma once
#include "../arm9.h"

namespace gpem {

class Huc6280 {
public:
    struct Bus {
        virtual ~Bus() = default;
        virtual u8 read(u32 a) = 0;      // 21 bits
        virtual void write(u32 a, u8 v) = 0;
        virtual void idle() = 0;         // a cycle with nothing on it
        virtual u8 interrupts() = 0;     // those asked for and allowed: 1 is IRQ2, 2 IRQ1, 4 the timer. Takes no time
        virtual void hurry(bool fast) = 0;
    };
    explicit Huc6280(Bus& bus) : bus_(bus) {}
    void reset();
    void step();
    u8 a = 0, x = 0, y = 0, s = 0, p = 4;
    u16 pc = 0;
    u8 map[8] = {};
    template <class S> void state(S& st) { st(a); st(x); st(y); st(s); st(p); st(pc); st(map); st(held_); st(last_); }

    enum : u8 { C = 1, Z = 2, I = 4, D = 8, B = 16, T = 32, V = 64, N = 128 };

private:
    u32 at(u16 v) const { return static_cast<u32>(map[v >> 13]) << 13 | (v & 0x1FFF); }
    u8 rd(u16 v) { return bus_.read(at(v)); }
    void wr(u16 v, u8 d) { bus_.write(at(v), d); }
    u8 zp(u8 v) { return rd(static_cast<u16>(0x2000 | v)); }
    void zpw(u8 v, u8 d) { wr(static_cast<u16>(0x2000 | v), d); }
    u8 next() { return rd(pc++); }
    void idle(int n = 1) { while (n--) bus_.idle(); }
    void push(u8 d) { wr(static_cast<u16>(0x2100 | s), d); s--; }
    u8 pull() { s++; return rd(static_cast<u16>(0x2100 | s)); }
    void nz(u8 v) { p = static_cast<u8>((p & ~(N | Z)) | (v & N) | (v ? 0 : Z)); }
    u16 absolute() { const u8 l = next(); return static_cast<u16>(l | next() << 8); }
    u16 pointer(u8 z) { const u8 l = zp(z); return static_cast<u16>(l | zp(static_cast<u8>(z + 1)) << 8); }
    u16 address(int mode);
    void operate(int what, u8 v, bool memory);
    u8 add(u8 to, u8 v);
    u8 take(u8 from, u8 v);
    void compare(u8 r, u8 v);
    u8 change(int what, u8 v);
    void test(u8 mask, u8 v);
    void branch(bool yes);
    void move(int how);
    void interrupt(u16 vector, bool brk);
    Bus& bus_;
    bool held_ = false;   // whether interrupts were off as the last instruction looked
    u8 last_ = 0xFF;      // the page TAM last wrote, which TMA of none reads
};

} // namespace gpem
