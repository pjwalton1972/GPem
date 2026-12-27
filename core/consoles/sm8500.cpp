// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sm8500.h"

namespace gpem {

namespace {
constexpr uint8_t PAIR[8] = {0, 8, 2, 10, 4, 12, 6, 14}; // how instructions number the pairs
enum : uint32_t { IE0 = 0x10, IE1, IR0, IR1, SYS = 0x19, SPH = 0x1C, SPL, PS0, PS1 };
}

uint8_t Sm8500::rd(uint32_t a) {
    a &= 0xFFFF;
    if (a < 0x10) return r[(ps0 & 0xF8) + a];
    switch (a) {
        case IE0: return uint8_t(enabled >> 8);
        case IE1: return uint8_t(enabled);
        case IR0: return uint8_t(asked >> 8);
        case IR1: return uint8_t(asked);
        case SYS: return sys;
        case SPH: return uint8_t(sp >> 8);
        case SPL: return uint8_t(sp);
        case PS0: return ps0;
        case PS1: return ps1;
        default: return bus_->read(uint16_t(a));
    }
}
void Sm8500::wr(uint32_t a, uint8_t v) {
    a &= 0xFFFF;
    if (a < 0x10) { r[(ps0 & 0xF8) + a] = v; return; }
    switch (a) {
        case IE0: enabled = uint16_t((enabled & 0xFF) | v << 8); break;
        case IE1: enabled = uint16_t((enabled & 0xFF00) | v); break;
        case IR0: asked = uint16_t((asked & 0xFF) | v << 8); break;
        case IR1: asked = uint16_t((asked & 0xFF00) | v); break;
        case SYS: sys = v; break;
        case SPH: sp = uint16_t((sp & 0xFF) | v << 8); break;
        case SPL: sp = uint16_t((sp & 0xFF00) | v); break;
        case PS0: ps0 = v; break;
        case PS1: ps1 = v; break;
        default: bus_->write(uint16_t(a), v);
    }
}

void Sm8500::reset() {
    pc = 0x1020;
    sp = enabled = asked = 0;
    sys = ps0 = ps1 = depth = 0;
    halted = false;
    for (uint8_t& v : r) v = 0;
}

uint8_t Sm8500::pop() {
    if (wide()) return rd(sp++);
    const uint8_t v = rd(sp & 0xFF);
    sp = uint16_t((sp & 0xFF00) | ((sp + 1) & 0xFF));
    return v;
}

// CMP ADD SUB ADC SBC AND OR XOR
uint8_t Sm8500::sum(int op, uint8_t a, uint8_t b) {
    if (op >= 5) {
        const uint8_t v = op == 5 ? a & b : op == 6 ? a | b : a ^ b;
        flags(ZF | SF | VF, (v ? 0 : ZF) | (v & 0x80 ? SF : 0));
        return v;
    }
    const int carry = op >= 3 && ps1 & CF, add = op & 1;
    const int v = add ? a + b + carry : a - b - carry;
    const int over = add ? (a ^ v) & (b ^ v) : (a ^ b) & (a ^ v);
    const uint32_t f = (v & 0x100 ? CF : 0) | (v & 0xFF ? 0 : ZF) | (v & 0x80 ? SF : 0) | (over & 0x80 ? VF : 0);
    if (op == 0) flags(CF | ZF | SF | VF, f);
    else flags(CF | ZF | SF | VF | DF | HF, f | (add ? 0 : DF) | ((a ^ b ^ v) & 0x10 ? HF : 0));
    return uint8_t(v);
}
uint16_t Sm8500::sum16(int op, uint16_t a, uint16_t b) {
    if (op >= 5) {
        const uint16_t v = op == 5 ? a & b : op == 6 ? a | b : a ^ b;
        flags(ZF | VF, v ? 0 : ZF);
        return v;
    }
    const int carry = op >= 3 && ps1 & CF, add = op & 1;
    const int v = add ? a + b + carry : a - b - carry;
    const int over = add ? (a ^ v) & (b ^ v) : (a ^ b) & (a ^ v);
    const uint32_t f = (v & 0x10000 ? CF : 0) | (v & 0xFFFF ? 0 : ZF) | (v & 0x8000 ? SF : 0) | (over & 0x8000 ? VF : 0);
    if (op == 0) flags(CF | ZF | SF | VF, f);
    else flags(CF | ZF | SF | VF | DF | HF, f | (add ? 0 : DF) | ((a ^ b ^ v) & 0x10 ? HF : 0));
    return uint16_t(v);
}

uint8_t Sm8500::adjust(uint8_t v) {
    const bool c = ps1 & CF, h = ps1 & HF;
    int by = 0;
    bool over = false;
    if (ps1 & DF) by = (c ? 0xA0 : 0) + (h ? (c ? -6 : 0xFA) : 0);
    else {
        const bool low = h || (v & 15) > 9;
        over = (v & 0xF0) >= (low && !h ? 0x90 : 0xA0);
        by = (low ? 6 : 0) + (c || over ? 0x60 : 0);
    }
    v = uint8_t(v + by);
    flags(ZF | SF, (v ? 0 : ZF) | (v & 0x80 ? SF : 0) | (over ? CF : 0));
    return v;
}

// CLR NEG COM RR RL RRC RLC SRL INC DEC SRA SLL DA SWAP
uint8_t Sm8500::change(int op, uint8_t a) {
    const uint32_t carry = ps1 & CF;
    uint8_t v = 0;
    uint32_t f = 0;
    uint8_t which = CF | ZF | SF | VF;
    const auto turned = [&] { if ((a ^ v) & 0x80 && (op == 4 || op == 6 || !(v & 0x80))) f |= VF; };
    switch (op) {
        case 0: return 0;
        case 1: v = uint8_t(-a); f = (v ? 0 : CF) | (v == 0x80 ? VF : 0); break;
        case 2: v = uint8_t(~a); which = ZF | SF | VF; break;
        case 3: v = uint8_t(a >> 1 | a << 7); f = a & 1 ? CF : 0; turned(); break;
        case 4: v = uint8_t(a << 1 | a >> 7); f = a & 0x80; turned(); break;
        case 5: v = uint8_t(a >> 1 | carry); f = a & 1 ? CF : 0; turned(); break;
        case 6: v = uint8_t(a << 1 | carry >> 7); f = a & 0x80; turned(); break;
        case 7: v = a >> 1; f = a & 1 ? CF : 0; break;
        case 8: v = uint8_t(a + 1); f = v == 0x80 ? VF : 0; which = ZF | SF | VF; break;
        case 9: v = uint8_t(a - 1); f = v == 0x7F ? VF : 0; which = ZF | SF | VF; break;
        case 10: v = uint8_t(a >> 1 | (a & 0x80)); f = a & 1 ? CF : 0; break;
        case 11: v = uint8_t(a << 1); f = a & 0x80; break;
        case 12: return adjust(a);
        default: return uint8_t(a << 4 | a >> 4);
    }
    flags(which, f | (v ? 0 : ZF) | (v & 0x80 ? SF : 0));
    return v;
}

void Sm8500::bits(int op, uint8_t which, uint8_t v) { // BCMP BAND BOR BXOR
    const bool a = v & 1 << which, b = ps1 & BF;
    if (op == 0) { flags(ZF | VF, a == b ? ZF : 0); return; }
    flags(ZF | VF | BF, (op == 1 ? a && b : op == 2 ? a || b : a != b) ? BF : ZF);
}

bool Sm8500::when(int cc) const {
    const bool c = ps1 & CF, z = ps1 & ZF, s = ps1 & SF, v = ps1 & VF;
    bool yes = false;
    switch (cc & 7) {
        case 1: yes = s != v; break;
        case 2: yes = z || s != v; break;
        case 3: yes = z || c; break;
        case 4: yes = v; break;
        case 5: yes = s; break;
        case 6: yes = z; break;
        case 7: yes = c; break;
    }
    return yes != (cc >= 8);
}

int Sm8500::interrupt() {
    static constexpr struct { uint16_t bit; uint8_t below, vector; } LINE[8] = {
        {0x8000, 8, 0x00}, {0x4000, 8, 0x02}, {0x1000, 7, 0x06}, {0x800, 6, 0x08}, {0x100, 5, 0x0E}, {0x40, 4, 0x12}, {0x10, 3, 0x16}, {4, 2, 0x1A}};
    const uint16_t ready = asked & enabled & 0xD954;
    if (!ready) return 0;
    halted = false;
    if (!(ps1 & IF)) return 0;
    for (const auto& l : LINE) {
        if (!(ready & l.bit) || (ps0 & 7) >= l.below) continue;
        asked = uint16_t(asked & ~l.bit);
        push16(pc);
        push(ps1);
        ps1 &= uint8_t(~IF);
        pc = rd16(0x1000u + l.vector);
        if (depth < 255) depth++;
        break;
    }
    return 0;
}

int Sm8500::step() {
    interrupt();
    return halted ? 4 : run(next());
}

int Sm8500::run(uint8_t op) {
    const auto jump = [&](bool yes, int taken, int not_) { const int8_t by = static_cast<int8_t>(next()); if (yes) pc = uint16_t(pc + by); return yes ? taken : not_; };
    // How the others name a place in memory: the second byte has the register and the way
    uint8_t how = 0;
    const auto small = [&]() -> uint32_t { // by a byte
        how = next();
        const uint32_t n = how & 7;
        switch (how >> 6) {
            case 0: return rd(n);
            case 1: { const uint8_t a = rd(n); wr(n, uint8_t(a + 1)); return a; }
            case 2: { const uint8_t a = next(); return a + (n ? rd(n) : 0u); }
            default: { const uint8_t a = uint8_t(rd(n) - 1); wr(n, a); return a; }
        }
    };
    const auto large = [&](int by) -> uint32_t { // by a word
        how = next();
        const uint32_t n = PAIR[how & 7];
        switch (how >> 6) {
            case 0: return rd16(n);
            case 1: { const uint16_t a = rd16(n); wr16(n, uint16_t(a + by)); return a; }
            case 2: { const uint16_t a = next16(); return uint16_t(a + (how & 7 ? rd16(n) : 0)); }
            default: { const uint16_t a = uint16_t(rd16(n) - by); wr16(n, a); return a; }
        }
    };
    const auto time = [&](int plain, int after, int at, int with, int before) { switch (how >> 6) { case 0: return plain; case 1: return after; case 2: return how & 7 ? with : at; default: return before; } };
    const auto bitAt = [&]() -> uint32_t { how = next(); const uint8_t a = next(); return how & 0x38 ? a + rd(how >> 3 & 7) : 0xFF00u + a; };
    const int wideMore = wide();

    switch (op >> 4) {
    case 0: {
        const uint8_t at = next();
        if (op == 0x0E) { push(rd(at)); return wideMore ? 12 : 10; }
        if (op == 0x0F) { const uint8_t v = pop(); wr(at, v); return wideMore ? 9 : 8; }
        wr(at, op ? change(op, rd(at)) : 0);
        return op == 1 ? 5 : op == 0x0D ? 7 : 4;
    }
    case 1: {
        if (op < 0x18) {
            const uint8_t b = next();
            const uint32_t to = b < 0x40 ? b >> 3 & 7 : b, from = b < 0x40 ? b & 7 : 0;
            const uint8_t v = sum(op & 7, rd(to), rd(from));
            if (op != 0x10) wr(to, v);
            return 5;
        }
        switch (op) {
        case 0x18: case 0x19: {
            const uint8_t at = next();
            const uint16_t v = uint16_t(rd16(at) + (op == 0x18 ? 1 : -1));
            flags(ZF | SF | VF, (v ? 0 : ZF) | (v & 0x8000 ? SF : 0) | (v == (op == 0x18 ? 0x8000 : 0x7FFF) ? VF : 0));
            wr16(at, v);
            return 8;
        }
        case 0x1A: case 0x1B: {
            const uint8_t b = next();
            const uint32_t to = rd(b < 0x40 ? b >> 3 & 7 : b);
            const int which = (b < 0x40 ? b & 7 : 0) + (op == 0x1B ? 8 : 0);
            if (which == 14) { push(rd(to)); return wideMore ? 13 : 8; }
            if (which == 15) { const uint8_t v = pop(); wr(to, v); return wideMore ? 12 : 11; }
            wr(to, which ? change(which, rd(to)) : 0);
            static constexpr uint8_t T[14] = {7, 8, 7, 7, 7, 7, 7, 6, 7, 7, 6, 6, 7, 9};
            return T[which];
        }
        case 0x1C: case 0x1D: {
            const uint32_t at = bitAt();
            const uint8_t bit = uint8_t(1 << (how & 7)), v = rd(at);
            wr(at, op & 1 ? v | bit : v & ~bit);
            return how & 0x38 ? 8 : 12;
        }
        case 0x1E: { const uint8_t at = next(); push(rd(at + 1u)); push(rd(at)); return wideMore ? 12 : 9; }
        default: { const uint8_t at = next(); wr(at, pop()); wr(at + 1u, pop()); return wideMore ? 12 : 13; }
        }
    }
    case 2: {
        if (op < 0x2A) {
            const uint32_t at = small(), n = how >> 3 & 7;
            if (op == 0x28) { wr(n, rd(at)); return time(6, 7, 10, 7, 8); }
            if (op == 0x29) { wr(at, rd(n)); return time(8, 8, 10, 9, 9); }
            const uint8_t v = sum(op & 7, rd(n), rd(at));
            if (op != 0x20) wr(n, v);
            return time(7, 8, 10, 8, 9);
        }
        switch (op) {
        case 0x2A: case 0x2B: {
            const uint32_t at = bitAt();
            const bool set = rd(at) & 1 << (how & 7);
            return jump(set == (op == 0x2B), 14, 10) + (how & 0x38 ? 0 : 2);
        }
        case 0x2C: { const uint8_t at = next(); wr16(at, uint16_t(static_cast<int8_t>(rd(at + 1u)))); return 6; }
        case 0x2D: return 4;
        case 0x2E: ps0 = next(); return 4;
        default: { const uint8_t at = next(), mask = next(); flags(ZF | VF, rd(at) & mask ? 0 : ZF); return 6; }
        }
    }
    case 3: {
        if (op < 0x3A) {
            const uint32_t at = large(1), n = how >> 3 & 7;
            if (op == 0x38) wr(n, rd(at));
            else if (op == 0x39) wr(at, rd(n));
            else { const uint8_t v = sum(op & 7, rd(n), rd(at)); if (op != 0x30) wr(n, v); }
            return time(8, 13, 11, 15, 13);
        }
        switch (op) {
        case 0x3A: { const uint32_t at = large(2); wr16(PAIR[how >> 3 & 7], rd16(at)); return time(11, 16, 14, 18, 16); }
        case 0x3B: { const uint32_t at = large(2); wr16(at, rd16(PAIR[how >> 3 & 7])); return time(11, 16, 14, 18, 16); }
        case 0x3C: { const uint8_t b = next(); wr16(b < 0x40 ? PAIR[b >> 3 & 7] : b, rd16(b < 0x40 ? PAIR[b & 7] : 0u)); return 7; }
        case 0x3D: return 4;
        default: {
            how = next();
            uint16_t to = 0;
            if (how < 0x40) to = rd16(PAIR[how & 7]);
            else if (how < 0x80) { to = next16(); if (how & 0x38) to = uint16_t(to + rd(how >> 3 & 7)); to = rd16(to); }
            if (op == 0x3F) push16(pc);
            pc = to;
            const int t = how < 0x40 ? 7 : how >= 0x80 ? 4 : how & 0x38 ? 19 : 15;
            return op == 0x3E || how >= 0x80 ? t : t + (wideMore ? 7 : 4);
        }
        }
    }
    case 4: {
        if (op < 0x48) {
            const uint8_t from = next(), to = next(), v = sum(op & 7, rd(to), rd(from));
            if (op != 0x40) wr(to, v);
            return 6;
        }
        switch (op) {
        case 0x48: { const uint8_t from = next(), to = next(); wr(to, rd(from)); return 6; }
        case 0x49: { const uint16_t to = next16(); push16(pc); pc = to; return wideMore ? 12 : 10; }
        case 0x4A: { const uint8_t from = next(), to = next(); wr16(to, rd16(from)); return 8; }
        case 0x4B: { const uint8_t to = next(); wr16(to, next16()); return 9; }
        case 0x4C: case 0x4D: {
            const uint8_t b = next(), to = next();
            const uint16_t v = uint16_t(rd(to | 1u) * (op & 1 ? b : rd(b)));
            wr16(to, v);
            flags(ZF | VF, v ? 0 : ZF);
            return 24;
        }
        case 0x4E: {
            const uint8_t b = next(), at = next(), bit = uint8_t(1 << (b & 7)), v = rd(at);
            if (b >> 6 == 1) wr(at, ps1 & BF ? v | bit : v & ~bit);
            else if (b < 0x40) flags(ZF | VF | BF, v & bit ? BF : ZF);
            return 6;
        }
        default: { const uint8_t b = next(), at = next(); bits(b >> 6, b & 7, rd(at)); return 6; }
        }
    }
    case 5: {
        if (op < 0x58) {
            const uint8_t b = next(), to = next(), v = sum(op & 7, rd(to), b);
            if (op != 0x50) wr(to, v);
            return 6;
        }
        switch (op) {
        case 0x58: { const uint8_t v = next(), to = next(); wr(to, v); return 6; }
        case 0x59: return 2;
        case 0x5A: case 0x5B: {
            // The place first, as the others of its kind have it, and then what's to go there or be compared with it
            const uint8_t b = next(), n = b & 7;
            uint32_t at = rd(n);
            if (b >> 6 == 2) at += next();
            if (b >> 6 == 3) wr(n, uint8_t(at = (at - 1) & 0xFF));
            const uint8_t v = next();
            if (op == 0x5A) sum(0, rd(at), v); else wr(at, v);
            if (b >> 6 == 1) wr(n, uint8_t(at + 1));
            return (op == 0x5A ? 7 : 6) + (b >> 6 == 2 ? 4 : 0);
        }
        case 0x5C: case 0x5D: {
            const uint8_t b = next(), to = next(), by = op & 1 ? b : rd(b | 1u);
            flags(ZF | VF, by ? 0 : VF);
            if (by) {
                const uint16_t v = rd16(to), q = v / by;
                if (op == 0x5C) wr(b & 0xFEu, uint8_t(v % by));
                wr16(to, q);
                if (!q) ps1 |= ZF;
            }
            return op & 1 ? 44 : 47;
        }
        default: { const uint8_t to = next(), mask = next(), b = next(); wr(to, uint8_t((rd(to) & mask) | (op & 1 ? b : rd(b)))); return op & 1 ? 8 : 9; }
        }
    }
    case 6: {
        uint16_t b;
        uint8_t to;
        if (op & 8) { to = next(); b = next16(); } else { const uint8_t from = next(); to = next(); b = rd16(from); }
        const uint16_t v = sum16(op & 7, rd16(to), b);
        if (op & 7) wr16(to, v);
        return (op & 7) >= 5 ? (op & 8 ? 13 : 14) : op & 7 ? 10 : 9;
    }
    case 7:
        if (op < 0x78) { const uint8_t v = uint8_t(rd(op & 7) - 1); wr(op & 7, v); return jump(v, 10, 6); }
        wr16(PAIR[op & 7], next16());
        return 6;
    case 8: { const uint8_t at = next(); return jump(bool(rd(at) & 1 << (op & 7)) == bool(op & 8), 10, 6); }
    case 9: { const uint16_t to = next16(); if (when(op & 15)) pc = to; return 6; }
    case 10: { const uint8_t at = next(), bit = uint8_t(1 << (op & 7)), v = rd(at); wr(at, op & 8 ? v | bit : v & ~bit); return 4; }
    case 11: { const uint8_t at = next(); if (op & 8) wr(at, rd(op & 7)); else wr(op & 7, rd(at)); return 4; }
    case 12: { const uint8_t v = next(); wr((op & 7u) + (op & 8 ? 0x10 : 0), v); return 4; }
    case 13: return jump(when(op & 15), 8, 4);
    case 14: { const uint16_t to = uint16_t(0x1000 | (op & 15) << 8 | next()); push16(pc); pc = to; return wideMore ? 12 : 9; }
    default:
        switch (op) {
        case 0xF1: halted = true; break;
        case 0xF8: pc = pop16(); return wideMore ? 10 : 8;
        case 0xF9: ps1 = pop(); pc = pop16(); if (depth) depth--; return wideMore ? 12 : 10;
        case 0xFA: ps1 &= uint8_t(~CF); break;
        case 0xFB: ps1 ^= CF; break;
        case 0xFC: ps1 |= CF; break;
        case 0xFD: ps1 |= IF; break;
        case 0xFE: ps1 &= uint8_t(~IF); break;
        }
        return 2;
    }
}

} // namespace gpem
