// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "huc6280.h"
#include <utility>

namespace gpem {

void Huc6280::reset() {
    a = x = y = 0;
    s = 0xFF;
    p = I;
    for (u8& m : map) m = 0xFF;
    map[7] = 0;
    held_ = true;
    last_ = 0xFF;
    bus_.hurry(false);
    const u8 l = rd(0xFFFE);
    pc = static_cast<u16>(l | rd(0xFFFF) << 8);
}

enum { ZP, ZPX, ZPY, ABS, ABSX, ABSY, IND, INDX, INDY };

u16 Huc6280::address(int mode) { // up to the cycle before the data
    u16 v = 0;
    switch (mode) {
        case ZP: v = static_cast<u16>(0x2000 | next()); break;
        case ZPX: v = static_cast<u16>(0x2000 | static_cast<u8>(next() + x)); break;
        case ZPY: v = static_cast<u16>(0x2000 | static_cast<u8>(next() + y)); break;
        case ABS: v = absolute(); break;
        case ABSX: v = static_cast<u16>(absolute() + x); break;
        case ABSY: v = static_cast<u16>(absolute() + y); break;
        case IND: { const u8 z = next(); idle(); v = pointer(z); break; }
        case INDX: { const u8 z = next(); idle(); v = pointer(static_cast<u8>(z + x)); break; }
        default: { const u8 z = next(); idle(); v = static_cast<u16>(pointer(z) + y); break; }
    }
    idle();
    return v;
}

u8 Huc6280::add(u8 to, u8 v) {
    const int c = p & C;
    if (p & D) {
        int l = (to & 15) + (v & 15) + c, h = (to >> 4) + (v >> 4);
        if (l > 9) { l += 6; h++; }
        p &= static_cast<u8>(~C);
        if (h > 9) { h += 6; p |= C; }
        const u8 r = static_cast<u8>((h << 4) | (l & 15));
        nz(r);
        idle();
        return r;
    }
    const int r = to + v + c;
    p = static_cast<u8>((p & ~(C | V)) | (r > 255 ? C : 0) | (~(to ^ v) & (to ^ r) & 0x80 ? V : 0));
    nz(static_cast<u8>(r));
    return static_cast<u8>(r);
}

u8 Huc6280::take(u8 from, u8 v) {
    const int c = 1 - (p & C), r = from - v - c;
    p = static_cast<u8>((p & ~C) | (r >= 0 ? C : 0));
    if (!(p & D)) {
        p = static_cast<u8>((p & ~V) | ((from ^ v) & (from ^ r) & 0x80 ? V : 0));
        nz(static_cast<u8>(r)); return static_cast<u8>(r); }
    int l = (from & 15) - (v & 15) - c, h = (from >> 4) - (v >> 4);
    if (l < 0) { l -= 6; h--; }
    if (h < 0) h -= 6;
    const u8 d = static_cast<u8>((h << 4) | (l & 15));
    nz(d);
    idle();
    return d;
}

void Huc6280::compare(u8 r, u8 v) { p = static_cast<u8>((p & ~C) | (r >= v ? C : 0)); nz(static_cast<u8>(r - v)); }

// The eight that the 6502 has in every mode. After SET, four of them work on what X points to rather than on A
void Huc6280::operate(int what, u8 v, bool memory) {
    u8 to = memory ? 0 : a;
    if (memory) { to = zp(x); idle(); }
    switch (what) {
        case 0: to |= v; nz(to); break;
        case 1: to &= v; nz(to); break;
        case 2: to ^= v; nz(to); break;
        case 3: to = add(to, v); break;
        case 5: a = v; nz(a); return;
        case 6: compare(a, v); return;
        default: a = take(a, v); return;
    }
    if (memory) zpw(x, to); else a = to;
}

u8 Huc6280::change(int what, u8 v) {
    const u8 c = p & C;
    switch (what) {
        case 0: p = static_cast<u8>((p & ~C) | v >> 7); v = static_cast<u8>(v << 1); break;
        case 1: p = static_cast<u8>((p & ~C) | v >> 7); v = static_cast<u8>(v << 1 | c); break;
        case 2: p = static_cast<u8>((p & ~C) | (v & 1)); v >>= 1; break;
        case 3: p = static_cast<u8>((p & ~C) | (v & 1)); v = static_cast<u8>(v >> 1 | c << 7); break;
        case 6: v--; break;
        default: v++; break;
    }
    nz(v);
    return v;
}

void Huc6280::test(u8 mask, u8 v) { p = static_cast<u8>((p & ~(N | V | Z)) | (v & 0xC0) | (mask & v ? 0 : Z)); }

void Huc6280::branch(bool yes) {
    const int8_t d = static_cast<int8_t>(next());
    if (yes) { idle(2); pc = static_cast<u16>(pc + d); }
}

void Huc6280::interrupt(u16 vector, bool brk) {
    push(static_cast<u8>(pc >> 8));
    push(static_cast<u8>(pc));
    push(static_cast<u8>(brk ? p | B : p & ~B));
    p = static_cast<u8>((p & ~(D | T)) | I);
    const u8 l = rd(vector);
    pc = static_cast<u16>(l | rd(static_cast<u16>(vector + 1)) << 8);
}

// Blocks: 0 up, 1 down, 2 up to one place, 3 up to two by turns, 4 up from two by turns
void Huc6280::move(int how) {
    idle(2);
    push(y); push(a); push(x);
    u16 from = absolute(), to = absolute(), n = absolute();
    idle(2);
    bool turn = false;
    do {
        const u8 v = rd(how == 4 ? static_cast<u16>(from + turn) : from);
        idle();
        wr(how == 3 ? static_cast<u16>(to + turn) : to, v);
        idle(3);
        turn = !turn;
        if (how == 1) { from--; to--; } else { if (how != 4) from++; if (how == 0 || how == 4) to++; }
    } while (--n);
    x = pull(); a = pull(); y = pull();
}

void Huc6280::step() {
    if (const u8 i = bus_.interrupts(); i && !held_) {
        idle(3);
        interrupt(i & 4 ? 0xFFFA : i & 2 ? 0xFFF8 : 0xFFF6, false);
        held_ = true;
        return;
    }
    const bool before = p & I, memory = p & T;
    const u8 op = next();
    p &= static_cast<u8>(~T);
    bool look = true; // whether it looks for interrupts with the flag as this leaves it
    const int row = op >> 5;
    switch (op) {
        case 0x00: pc++; rd(static_cast<u16>(pc - 1)); interrupt(0xFFF6, true); idle(); break;
        case 0x02: idle(2); std::swap(x, y); break;
        case 0x22: idle(2); std::swap(a, x); break;
        case 0x42: idle(2); std::swap(a, y); break;
        case 0x62: idle(); a = 0; break;
        case 0x82: idle(); x = 0; break;
        case 0xC2: idle(); y = 0; break;
        case 0x03: case 0x13: case 0x23: { const u8 v = next(); idle(); bus_.write(0x1FE000 | (op == 0x03 ? 0 : op == 0x13 ? 2 : 3), v); break; }
        case 0x43: { const u8 v = next(); idle(2); u8 r = v ? 0 : last_; if (v) for (int i = 0; i < 8; i++) if (v >> i & 1) r |= map[i]; if (v) last_ = r; a = r; break; }
        case 0x53: { const u8 v = next(); idle(3); if (v) last_ = a; for (int i = 0; i < 8; i++) if (v >> i & 1) map[i] = a; break; }
        case 0x54: idle(2); bus_.hurry(false); break;
        case 0xD4: idle(2); bus_.hurry(true); break;
        case 0xF4: idle(); p |= T; break;
        case 0x73: move(0); break;
        case 0xC3: move(1); break;
        case 0xD3: move(2); break;
        case 0xE3: move(3); break;
        case 0xF3: move(4); break;
        case 0x83: case 0x93: case 0xA3: case 0xB3: { // TST: a mask against memory
            const u8 m = next();
            u16 v = op & 0x10 ? absolute() : static_cast<u16>(next());
            if (op & 0x20) v = static_cast<u16>(op & 0x10 ? v + x : static_cast<u8>(v + x));
            if (!(op & 0x10)) v |= 0x2000;
            idle(2);
            const u8 d = rd(v);
            idle();
            test(m, d);
            break;
        }
        case 0x20: case 0x44: { // JSR and BSR
            if (op == 0x20) {
                const u8 l = next();
                idle();
                push(static_cast<u8>(pc >> 8)); push(static_cast<u8>(pc));
                pc = static_cast<u16>(l | rd(pc) << 8);
                idle();
            } else {
                const int8_t d = static_cast<int8_t>(next());
                pc--;
                idle();
                push(static_cast<u8>(pc >> 8)); push(static_cast<u8>(pc));
                pc = static_cast<u16>(pc + 1 + d);
                idle(3);
            }
            break;
        }
        case 0x40: { idle(2); p = pull() & static_cast<u8>(~B); const u8 l = pull(); pc = static_cast<u16>(l | pull() << 8); idle(); break; }
        case 0x60: { idle(2); const u8 l = pull(); pc = static_cast<u16>((l | pull() << 8) + 1); idle(2); break; }
        case 0x4C: pc = absolute(); idle(); break;
        case 0x6C: case 0x7C: { u16 v = absolute(); if (op == 0x7C) v = static_cast<u16>(v + x); idle(); const u8 l = rd(v); pc = static_cast<u16>(l | rd(static_cast<u16>(v + 1)) << 8); idle(); break; }
        case 0x80: branch(true); break;
        case 0x10: branch(!(p & N)); break;
        case 0x30: branch(p & N); break;
        case 0x50: branch(!(p & V)); break;
        case 0x70: branch(p & V); break;
        case 0x90: branch(!(p & C)); break;
        case 0xB0: branch(p & C); break;
        case 0xD0: branch(!(p & Z)); break;
        case 0xF0: branch(p & Z); break;
        case 0x08: idle(); push(p | B); break;
        case 0x48: idle(); push(a); break;
        case 0x5A: idle(); push(y); break;
        case 0xDA: idle(); push(x); break;
        case 0x28: idle(2); p = pull() & static_cast<u8>(~B); look = false; break;
        case 0x68: idle(2); a = pull(); nz(a); break;
        case 0x7A: idle(2); y = pull(); nz(y); break;
        case 0xFA: idle(2); x = pull(); nz(x); break;
        case 0x18: idle(); p &= static_cast<u8>(~C); break;
        case 0x38: idle(); p |= C; break;
        case 0x58: idle(); p &= static_cast<u8>(~I); look = false; break;
        case 0x78: idle(); p |= I; look = false; break;
        case 0xB8: idle(); p &= static_cast<u8>(~V); break;
        case 0xD8: idle(); p &= static_cast<u8>(~D); break;
        case 0xF8: idle(); p |= D; break;
        case 0x88: idle(); nz(--y); break;
        case 0xC8: idle(); nz(++y); break;
        case 0xCA: idle(); nz(--x); break;
        case 0xE8: idle(); nz(++x); break;
        case 0x98: idle(); a = y; nz(a); break;
        case 0xA8: idle(); y = a; nz(y); break;
        case 0x8A: idle(); a = x; nz(a); break;
        case 0xAA: idle(); x = a; nz(x); break;
        case 0x9A: idle(); s = x; break;
        case 0xBA: idle(); x = s; nz(x); break;
        case 0x0A: case 0x2A: case 0x4A: case 0x6A: idle(); a = change(row, a); break;
        case 0x1A: idle(); nz(++a); break;
        case 0x3A: idle(); nz(--a); break;
        case 0xA0: y = next(); nz(y); break;
        case 0xA2: x = next(); nz(x); break;
        case 0xC0: compare(y, next()); break;
        case 0xE0: compare(x, next()); break;
        case 0x89: test(a, next()); break;
        case 0xA4: y = rd(address(ZP)); nz(y); break;
        case 0xB4: y = rd(address(ZPX)); nz(y); break;
        case 0xAC: y = rd(address(ABS)); nz(y); break;
        case 0xBC: y = rd(address(ABSX)); nz(y); break;
        case 0xA6: x = rd(address(ZP)); nz(x); break;
        case 0xB6: x = rd(address(ZPY)); nz(x); break;
        case 0xAE: x = rd(address(ABS)); nz(x); break;
        case 0xBE: x = rd(address(ABSY)); nz(x); break;
        case 0x84: wr(address(ZP), y); break;
        case 0x94: wr(address(ZPX), y); break;
        case 0x8C: wr(address(ABS), y); break;
        case 0x86: wr(address(ZP), x); break;
        case 0x96: wr(address(ZPY), x); break;
        case 0x8E: wr(address(ABS), x); break;
        case 0x64: wr(address(ZP), 0); break;
        case 0x74: wr(address(ZPX), 0); break;
        case 0x9C: wr(address(ABS), 0); break;
        case 0x9E: wr(address(ABSX), 0); break;
        case 0xC4: compare(y, rd(address(ZP))); break;
        case 0xCC: compare(y, rd(address(ABS))); break;
        case 0xE4: compare(x, rd(address(ZP))); break;
        case 0xEC: compare(x, rd(address(ABS))); break;
        case 0x24: test(a, rd(address(ZP))); break;
        case 0x34: test(a, rd(address(ZPX))); break;
        case 0x2C: test(a, rd(address(ABS))); break;
        case 0x3C: test(a, rd(address(ABSX))); break;
        case 0x04: case 0x0C: case 0x14: case 0x1C: { // TSB and TRB
            const u16 v = address(op & 8 ? ABS : ZP);
            const u8 d = rd(v), r = static_cast<u8>(op & 0x10 ? d & ~a : d | a);
            idle();
            p = static_cast<u8>((p & ~(N | V | Z)) | (d & 0xC0) | (d & a ? 0 : Z));
            wr(v, r);
            break;
        }
        default:
            if ((op & 0x0F) == 7) { // RMB and SMB
                const u16 v = address(ZP);
                u8 d = rd(v);
                const u8 bit = static_cast<u8>(1 << (op >> 4 & 7));
                d = static_cast<u8>(op & 0x80 ? d | bit : d & ~bit);
                idle(2);
                wr(v, d);
            } else if ((op & 0x0F) == 15) { // BBR and BBS
                const u16 v = address(ZP);
                const int8_t to = static_cast<int8_t>(next());
                idle();
                const bool set = rd(v) >> (op >> 4 & 7) & 1;
                if (set == (op >> 7)) { idle(2); pc = static_cast<u16>(pc + to); }
            } else if ((op & 3) == 1 || (op & 0x1F) == 0x12) {
                static const u8 MODE[8] = {INDX, ZP, 0, ABS, INDY, ZPX, ABSY, ABSX};
                const int m = op >> 2 & 7;
                if (row == 4) { wr(address((op & 3) == 2 ? int(IND) : MODE[m]), a); break; }
                const bool x4 = memory && row < 4;
                if ((op & 3) == 2) { const u16 v = address(IND); const u8 d = rd(v); operate(row, d, x4); }
                else if (m == 2) operate(row, next(), x4);
                else { const u16 v = address(MODE[m]); const u8 d = rd(v); operate(row, d, x4); }
            } else if ((op & 7) == 6) {
                static const u8 MODE[4] = {ZP, ABS, ZPX, ABSX};
                const u16 v = address(MODE[op >> 3 & 3]);
                const u8 d = rd(v);
                idle();
                wr(v, change(row, d));
            } else idle(); // the rest do nothing
            break;
    }
    held_ = look ? p & I : before;
}

} // namespace gpem
