// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sm83.h"

namespace gpem {

void Sm83::reset() {
    a = f = b = c = d = e = h = l = 0;
    pc = 0;
    sp = 0xFFFE;
    ime = halted = jammed = soon_ = again_ = false;
}

void Sm83::setPair(int n, u16 v) {
    const u8 hi = static_cast<u8>(v >> 8), lo = static_cast<u8>(v);
    if (n == 0) { b = hi; c = lo; } else if (n == 1) { d = hi; e = lo; } else if (n == 2) { h = hi; l = lo; } else sp = v;
}
u8 Sm83::get(int r) {
    switch (r) { case 0: return b; case 1: return c; case 2: return d; case 3: return e; case 4: return h; case 5: return l; case 6: return bus_.read(hl()); default: return a; }
}
void Sm83::set(int r, u8 v) {
    switch (r) { case 0: b = v; break; case 1: c = v; break; case 2: d = v; break; case 3: e = v; break; case 4: h = v; break; case 5: l = v; break; case 6: bus_.write(hl(), v); break; default: a = v; }
}

void Sm83::sum(int op, u8 v) {
    const int carry = (op == 1 || op == 3) && (f & C) ? 1 : 0;
    switch (op) {
        case 0: case 1: { // ADD, ADC
            const int r = a + v + carry;
            f = static_cast<u8>((r & 0xFF ? 0 : Z) | ((a & 15) + (v & 15) + carry > 15 ? H : 0) | (r > 255 ? C : 0));
            a = static_cast<u8>(r);
            break;
        }
        case 2: case 3: case 7: { // SUB, SBC, CP
            const int r = a - v - carry;
            f = static_cast<u8>((r & 0xFF ? 0 : Z) | N | ((a & 15) - (v & 15) - carry < 0 ? H : 0) | (r < 0 ? C : 0));
            if (op != 7) a = static_cast<u8>(r);
            break;
        }
        case 4: a &= v; f = static_cast<u8>((a ? 0 : Z) | H); break;
        case 5: a ^= v; f = a ? 0 : Z; break;
        default: a |= v; f = a ? 0 : Z; break;
    }
}

void Sm83::bits(u8 op) { // those after CB
    const int r = op & 7, n = op >> 3 & 7;
    u8 v = get(r);
    if (op >> 6 == 1) { f = static_cast<u8>((v >> n & 1 ? 0 : Z) | H | (f & C)); return; }
    if (op >> 6 == 2) { set(r, static_cast<u8>(v & ~(1 << n))); return; }
    if (op >> 6 == 3) { set(r, static_cast<u8>(v | 1 << n)); return; }
    int out = 0;
    const int in = f & C ? 1 : 0;
    switch (n) {
        case 0: out = v >> 7; v = static_cast<u8>(v << 1 | out); break;
        case 1: out = v & 1; v = static_cast<u8>(v >> 1 | out << 7); break;
        case 2: out = v >> 7; v = static_cast<u8>(v << 1 | in); break;
        case 3: out = v & 1; v = static_cast<u8>(v >> 1 | in << 7); break;
        case 4: out = v >> 7; v = static_cast<u8>(v << 1); break;
        case 5: out = v & 1; v = static_cast<u8>(v >> 1 | (v & 0x80)); break;
        case 6: v = static_cast<u8>(v << 4 | v >> 4); break;
        default: out = v & 1; v >>= 1; break;
    }
    f = static_cast<u8>((v ? 0 : Z) | (out ? C : 0));
    set(r, v);
}

void Sm83::step() {
    if (jammed) { bus_.idle(); return; }
    if (halted) {
        if (!bus_.interrupts()) { bus_.idle(); return; }
        halted = false;
        if (bus_.slowToWake()) bus_.idle();
    }
    if (ime && bus_.interrupts()) {
        ime = false;
        bus_.idle();
        bus_.idle();
        if (again_) { again_ = false; pc--; } // back to the HALT
        bus_.write(--sp, static_cast<u8>(pc >> 8));
        const u8 want = bus_.interrupts(); // the write may have been to what allows them
        bus_.write(--sp, static_cast<u8>(pc));
        bus_.idle();
        pc = 0;
        for (int i = 0; i < 5; i++) if (want >> i & 1) { pc = static_cast<u16>(0x40 + i * 8); bus_.taken(i); break; }
        return;
    }
    if (soon_) { soon_ = false; ime = true; }

    const u8 op = fetch();
    const int x = op >> 6, y = op >> 3 & 7, z = op & 7;
    if (x == 1) {
        if (op == 0x76) {
            if (!ime && bus_.interrupts()) again_ = true; else halted = true;
        } else set(y, get(z));
        return;
    }
    if (x == 2) { sum(y, get(z)); return; }
    if (x == 0) {
        switch (z) {
            case 0:
                if (y == 0) return; // NOP
                if (y == 1) { const u16 at = fetch16(); bus_.write(at, static_cast<u8>(sp)); bus_.write(static_cast<u16>(at + 1), static_cast<u8>(sp >> 8)); return; }
                if (y == 2) { fetch(); bus_.stopped(); return; }
                { const int8_t by = static_cast<int8_t>(fetch()); if (y == 3 || when(y - 4)) { bus_.idle(); pc = static_cast<u16>(pc + by); } return; }
            case 1:
                if (!(y & 1)) { setPair(y >> 1, fetch16()); return; }
                {
                    const u16 v = pair(y >> 1), o = hl(); // ADD HL,
                    f = static_cast<u8>((f & Z) | ((o & 0xFFF) + (v & 0xFFF) > 0xFFF ? H : 0) | (o + v > 0xFFFF ? C : 0));
                    bus_.idle();
                    setHl(static_cast<u16>(o + v));
                    return;
                }
            case 2: {
                const u16 at = y >> 1 == 0 ? bc() : y >> 1 == 1 ? de() : hl();
                if (y >> 1 == 2) setHl(static_cast<u16>(at + 1)); else if (y >> 1 == 3) setHl(static_cast<u16>(at - 1));
                if (y & 1) a = bus_.read(at); else bus_.write(at, a);
                return;
            }
            case 3: bus_.idle(); setPair(y >> 1, static_cast<u16>(pair(y >> 1) + (y & 1 ? -1 : 1))); return;
            case 4: { const u8 v = static_cast<u8>(get(y) + 1); f = static_cast<u8>((v ? 0 : Z) | (v & 15 ? 0 : H) | (f & C)); set(y, v); return; }
            case 5: { const u8 v = static_cast<u8>(get(y) - 1); f = static_cast<u8>((v ? 0 : Z) | N | ((v & 15) == 15 ? H : 0) | (f & C)); set(y, v); return; }
            case 6: { const u8 v = fetch(); set(y, v); return; }
            default:
                switch (y) {
                    case 0: f = a & 0x80 ? C : 0; a = static_cast<u8>(a << 1 | a >> 7); return;
                    case 1: f = a & 1 ? C : 0; a = static_cast<u8>(a >> 1 | a << 7); return;
                    case 2: { const int in = f & C ? 1 : 0; f = a & 0x80 ? C : 0; a = static_cast<u8>(a << 1 | in); return; }
                    case 3: { const int in = f & C ? 0x80 : 0; f = a & 1 ? C : 0; a = static_cast<u8>(a >> 1 | in); return; }
                    case 4: { // DAA
                        int by = 0;
                        bool carry = f & C;
                        if ((f & H) || (!(f & N) && (a & 15) > 9)) by = 6;
                        if (carry || (!(f & N) && a > 0x99)) { by |= 0x60; carry = true; }
                        a = static_cast<u8>(f & N ? a - by : a + by);
                        f = static_cast<u8>((a ? 0 : Z) | (f & N) | (carry ? C : 0));
                        return;
                    }
                    case 5: a = static_cast<u8>(~a); f |= N | H; return;
                    case 6: f = static_cast<u8>((f & Z) | C); return;
                    default: f = static_cast<u8>((f & Z) | (~f & C)); return;
                }
        }
    }
    switch (z) {
        case 0:
            if (y < 4) { bus_.idle(); if (when(y)) { pc = pop(); bus_.idle(); } return; }
            if (y == 4) { const u8 n = fetch(); bus_.write(static_cast<u16>(0xFF00 | n), a); return; }
            if (y == 6) { const u8 n = fetch(); a = bus_.read(static_cast<u16>(0xFF00 | n)); return; }
            {
                const int by = static_cast<int8_t>(fetch()), v = sp; // ADD SP, and LD HL,SP+
                f = static_cast<u8>(((v & 15) + (by & 15) > 15 ? H : 0) | ((v & 0xFF) + (by & 0xFF) > 0xFF ? C : 0));
                bus_.idle();
                if (y == 5) { bus_.idle(); sp = static_cast<u16>(v + by); } else setHl(static_cast<u16>(v + by));
                return;
            }
        case 1:
            if (!(y & 1)) { const u16 v = pop(); if (y == 6) { a = static_cast<u8>(v >> 8); f = v & 0xF0; } else setPair(y >> 1, v); return; }
            if (y == 5) { pc = hl(); return; }
            if (y == 7) { bus_.idle(); sp = hl(); return; }
            pc = pop();
            bus_.idle();
            if (y == 3) ime = true;
            return;
        case 2:
            if (y < 4) { const u16 at = fetch16(); if (when(y)) { bus_.idle(); pc = at; } return; }
            if (y == 4) { bus_.write(static_cast<u16>(0xFF00 | c), a); return; }
            if (y == 6) { a = bus_.read(static_cast<u16>(0xFF00 | c)); return; }
            { const u16 at = fetch16(); if (y == 5) bus_.write(at, a); else a = bus_.read(at); return; }
        case 3:
            if (y == 0) { const u16 at = fetch16(); bus_.idle(); pc = at; return; }
            if (y == 1) { bits(fetch()); return; }
            if (y == 6) { ime = soon_ = false; return; }
            if (y == 7) { soon_ = true; return; }
            break;
        case 4:
            if (y < 4) { const u16 at = fetch16(); if (when(y)) { bus_.idle(); push(pc); pc = at; } return; }
            break;
        case 5:
            if (!(y & 1)) { bus_.idle(); push(y == 6 ? static_cast<u16>(a << 8 | f) : pair(y >> 1)); return; }
            if (y == 1) { const u16 at = fetch16(); bus_.idle(); push(pc); pc = at; return; }
            break;
        case 6: sum(y, fetch()); return;
        default: bus_.idle(); push(pc); pc = static_cast<u16>(y * 8); return;
    }
    jammed = true; // no such instruction: it stops for good
}

} // namespace gpem
