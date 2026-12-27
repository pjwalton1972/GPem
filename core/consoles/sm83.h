// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Sharp SM83 of the Mega Duck and the Game Boy: something between an 8080 and a Z80.
// Each cycle that it takes is a call to its bus, so everything else keeps time with it.
#pragma once
#include "../arm9.h"

namespace gpem {

class BusSm83 {
public:
    virtual ~BusSm83() = default;
    virtual u8 read(u16 a) = 0;         // each of these takes a cycle (of 1.05 MHz)
    virtual void write(u16 a, u8 v) = 0;
    virtual void idle() = 0;
    virtual u8 interrupts() = 0;        // those asked for and allowed, as bits; takes no time
    virtual void taken(int which) = 0;
    virtual bool slowToWake() = 0;      // a HALT that's over takes a cycle more
    virtual void stopped() = 0;         // it ran a STOP
};

class Sm83 {
public:
    explicit Sm83(BusSm83* bus) : bus_(*bus) {}
    void reset();
    void step(); // an instruction, or an interrupt, or a cycle of waiting
    u8 a = 0, f = 0, b = 0, c = 0, d = 0, e = 0, h = 0, l = 0;
    u16 pc = 0, sp = 0;
    bool ime = false, halted = false, jammed = false;
    template <class S> void state(S& s) { s(a); s(f); s(b); s(c); s(d); s(e); s(h); s(l); s(pc); s(sp); s(ime); s(halted); s(jammed); s(soon_); s(again_); }

private:
    enum : u8 { Z = 0x80, N = 0x40, H = 0x20, C = 0x10 };
    u8 fetch() { const u8 v = bus_.read(pc); if (again_) again_ = false; else pc++; return v; }
    u16 fetch16() { const u8 lo = fetch(); return static_cast<u16>(lo | fetch() << 8); }
    u16 bc() const { return static_cast<u16>(b << 8 | c); }
    u16 de() const { return static_cast<u16>(d << 8 | e); }
    u16 hl() const { return static_cast<u16>(h << 8 | l); }
    void setHl(u16 v) { h = static_cast<u8>(v >> 8); l = static_cast<u8>(v); }
    u16 pair(int n) const { return n == 0 ? bc() : n == 1 ? de() : n == 2 ? hl() : sp; }
    void setPair(int n, u16 v);
    u8 get(int r);
    void set(int r, u8 v);
    void push(u16 v) { bus_.write(--sp, static_cast<u8>(v >> 8)); bus_.write(--sp, static_cast<u8>(v)); }
    u16 pop() { const u8 lo = bus_.read(sp++); return static_cast<u16>(lo | bus_.read(sp++) << 8); }
    bool when(int n) const { return n == 0 ? !(f & Z) : n == 1 ? (f & Z) != 0 : n == 2 ? !(f & C) : (f & C) != 0; }
    void sum(int op, u8 v);
    void bits(u8 op);
    BusSm83& bus_;
    bool soon_ = false;  // EI takes effect after the instruction that follows it
    bool again_ = false; // the next byte is fetched twice, after a HALT that didn't
};

} // namespace gpem
