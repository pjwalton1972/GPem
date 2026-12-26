// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "s1c88.h"

namespace gpem {

namespace {
// How long each takes; those that go nowhere are noted in the code. 0 isn't an instruction.
constexpr char FIRST[] = "2222342222223422222234222222342222223422222234222222342222223422111132221111322211113222111132222222433322224333222243333333044422222432222224322222232222223333444433433333223222222333555555553333333333332300333333335554442255552222666633335263242345688402";
constexpr char CE[] = "444445554444455544444555444445554444455544444555444434444444455544444444444444444444444444444444555500005555000000000000555500003354335433543354335433543354335433543354300000333330333033303333222243332222322255555555CD00000033333333333333336666666666666666";
constexpr char CFS[] = "4444444444444444000000004444000044444444444444440000000044440000444444004444440000000000000044004444000040404040666666666000600000000000000000000000000000000000000000000000000033333333CF00BE005555555500000000555555555555555522222222222222222222220022200020";
int cost(const char* t, int op) { const char c = t[op]; return c == '0' ? 1 : c <= '9' ? c - '0' : c - 'A' + 10; }
}

void S1c88::reset(int vector) {
    Bus88* const b = bus_;
    *this = S1c88(b);
    pc = rd16(uint32_t(vector) * 2);
}
void S1c88::interrupt(int vector, int level) {
    halted = false;
    push(cb);
    push16(pc);
    push(sc);
    pc = rd16(uint32_t(vector) * 2);
    sc = uint8_t((sc & 0x3F) | level << 6);
}

uint32_t S1c88::at(int how) {
    switch (how) {
        case 0: return uint32_t(ep) << 16 | uint32_t(br) << 8 | next();
        case 1: return uint32_t(ep) << 16 | hl;
        case 2: return uint32_t(xp) << 16 | ix;
        default: return uint32_t(yp) << 16 | iy;
    }
}
uint32_t S1c88::indexed(int how) { // [IX+dd] [IY+dd] [IX+L] [IY+L]
    const int8_t by = int8_t(how & 2 ? uint8_t(hl) : next());
    return how & 1 ? uint32_t(yp) << 16 | uint16_t(iy + by) : uint32_t(xp) << 16 | uint16_t(ix + by);
}

// ADD ADC SUB SBC AND OR CP XOR
uint8_t S1c88::sum(int op, uint8_t a, uint8_t b) {
    if (op == 4 || op == 5 || op == 7) { const uint8_t v = uint8_t(op == 4 ? a & b : op == 5 ? a | b : a ^ b); sign(v); return v; }
    const int by = sc & UF && op != 6 ? 4 : 0; // a digit at a time, which it does in the top half
    const bool ten = sc & DF && op != 6;
    const int x = uint8_t(a << by), y = uint8_t(b << by), c = (op & 1) && sc & CF ? 1 << by : 0;
    int v;
    uint8_t f = 0;
    if (op < 2) {
        v = x + y + c;
        if (ten) { if ((x & 15) + (y & 15) + c >= 10) v += 6; if (v >= 0xA0) v += 0x60; }
        else if (~(x ^ y) & (x ^ v) & 0x80) f |= VF;
        if (v > 0xFF) f |= CF;
    } else {
        v = x - y - c;
        if (ten) { if ((x & 15) - (y & 15) - c < 0) v -= 6; if (v < 0) v -= 0x60; }
        else if ((x ^ y) & (x ^ v) & 0x80) f |= VF;
        if (v < 0) f |= CF;
    }
    if (!(v & 0xFF)) f |= ZF;
    if (v & 0x80 && !ten) f |= NF;
    flags(ZF | CF | VF | NF, f);
    return uint8_t((v & 0xFF) >> by);
}
uint16_t S1c88::sum16(int op, uint16_t a, uint16_t b) { // ADD ADC SUB SBC
    const int c = (op & 1) && sc & CF, v = op < 2 ? a + b + c : a - b - c;
    uint8_t f = 0;
    if ((op < 2 ? ~(a ^ b) : a ^ b) & (a ^ v) & 0x8000) f |= VF;
    if (v < 0 || v > 0xFFFF) f |= CF;
    if (v & 0x8000) f |= NF;
    if (!(v & 0xFFFF)) f |= ZF;
    flags(ZF | CF | VF | NF, f);
    return uint16_t(v);
}
// SLA SLL SRA SRL RL RLC RR RRC CPL NEG
uint8_t S1c88::shift(int op, uint8_t v) {
    if (op == 8) { v = uint8_t(~v); sign(v); return v; }
    if (op == 9) return sum(2, 0, v);
    const bool c = sc & CF, right = op & 2, out = right ? v & 1 : v >> 7;
    uint8_t to;
    switch (op) {
        case 0: case 1: to = uint8_t(v << 1); break;
        case 2: to = uint8_t(v >> 1 | (v & 0x80)); break;
        case 3: to = uint8_t(v >> 1); break;
        case 4: to = uint8_t(v << 1 | (c ? 1 : 0)); break;
        case 5: to = uint8_t(v << 1 | v >> 7); break;
        case 6: to = uint8_t(v >> 1 | (c ? 0x80 : 0)); break;
        default: to = uint8_t(v >> 1 | v << 7); break;
    }
    if (op == 0) flags(VF, (v ^ to) & 0x80 ? VF : 0);
    if (op == 2) flags(VF, 0);
    flags(CF, out ? CF : 0);
    sign(to);
    return to;
}
bool S1c88::when(int cc) const { // LT LE GT GE V NV P M, and four flags for things outside that aren't there
    const bool less = bool(sc & NF) != bool(sc & VF);
    switch (cc) {
        case 0: return less;
        case 1: return less || sc & ZF;
        case 2: return !less && !(sc & ZF);
        case 3: return !less;
        case 4: return sc & VF;
        case 5: return !(sc & VF);
        case 6: return !(sc & NF);
        case 7: return sc & NF;
        default: return cc >= 12;
    }
}

int S1c88::step() {
    const int op = next();
    if (op == 0xCE) { const int o = next(); cycles_ = cost(CE, o); ce(o); }
    else if (op == 0xCF) { const int o = next(); cycles_ = cost(CFS, o); cf(o); }
    else { cycles_ = cost(FIRST, op); first(op); }
    return cycles_;
}

void S1c88::first(int op) {
    const int r = op & 7;
    if (op < 0x40) { // sums with A
        uint8_t v;
        switch (r) {
            case 0: case 1: v = get(r); break;
            case 2: v = next(); break;
            case 3: v = rd(at(1)); break;
            case 4: v = rd(at(0)); break;
            case 5: v = rd(uint32_t(ep) << 16 | next16()); break;
            default: v = rd(at(r - 4)); break;
        }
        const uint8_t x = sum(op >> 3, get(0), v);
        if (op >> 3 != 6) set(0, x);
        return;
    }
    if (op < 0x80) { // copies: to A B L H [IX] [HL] [IY] [BR:ll]
        static const int TO[4] = {2, 1, 3, 0};
        if (op == 0x7C) return;
        const int to = op >> 3 & 7;
        const uint32_t there = to == 7 ? at(0) : 0;
        const uint8_t v = r < 4 ? get(r) : rd(at(r - 4));
        if (to < 4) set(to, v); else wr(to == 7 ? there : at(TO[to - 4]), v);
        return;
    }
    if (op < 0xA0 && (op & 0x10) == 0) { // INC and DEC
        const uint8_t by = op & 8 ? 0xFF : 1;
        const auto z = [&](bool zero) { flags(ZF, zero ? ZF : 0); };
        if (r < 4) { set(r, uint8_t(get(r) + by)); z(!get(r)); }
        else if (r == 4) z(!(br = uint8_t(br + by)));
        else if (r == 7) z(!(sp = uint16_t(sp + int8_t(by))));
        else { const uint32_t a = at(r - 5); const uint8_t v = uint8_t(rd(a) + by); wr(a, v); z(!v); }
        return;
    }
    switch (op) {
        case 0x90: case 0x91: case 0x92: case 0x93: flags(ZF, ++pair(r) ? 0 : ZF); break;
        case 0x98: case 0x99: case 0x9A: case 0x9B: flags(ZF, --pair(op & 3) ? 0 : ZF); break;
        case 0x94: sign(get(0) & get(1)); break;
        case 0x95: { const uint8_t v = rd(at(1)); sign(v & next()); break; }
        case 0x96: case 0x97: { const uint8_t v = next(); sign(v & get(r - 6)); break; }
        case 0x9C: sc &= next(); break;
        case 0x9D: sc |= next(); break;
        case 0x9E: sc ^= next(); break;
        case 0x9F: sc = next(); break;
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: push16(pair(r)); break;
        case 0xA4: push(br); break;
        case 0xA5: push(ep); break;
        case 0xA6: push(xp); push(yp); break;
        case 0xA7: push(sc); break;
        case 0xA8: case 0xA9: case 0xAA: case 0xAB: pair(op & 3) = pop16(); break;
        case 0xAC: br = pop(); break;
        case 0xAD: ep = pop(); break;
        case 0xAE: yp = pop(); xp = pop(); break;
        case 0xAF: sc = pop(); break;
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: set(r, next()); break;
        case 0xB4: br = next(); break;
        case 0xB5: case 0xB6: case 0xB7: { const uint8_t v = next(); wr(at(r - 4), v); break; }
        case 0xB8: case 0xB9: case 0xBA: case 0xBB: pair(op & 3) = rd16(uint32_t(ep) << 16 | next16()); break;
        case 0xBC: case 0xBD: case 0xBE: case 0xBF: wr16(uint32_t(ep) << 16 | next16(), pair(op & 3)); break;
        case 0xC0: case 0xC1: case 0xC2: case 0xC3: pair(r) = sum16(0, pair(r), next16()); break;
        case 0xC4: case 0xC5: case 0xC6: case 0xC7: pair(op & 3) = next16(); break;
        case 0xC8: case 0xC9: case 0xCA: case 0xCB: { uint16_t& p = op == 0xCB ? sp : pair((op & 3) + 1); const uint16_t v = p; p = ba; ba = v; break; }
        case 0xCC: ba = uint16_t(ba << 8 | ba >> 8); break;
        case 0xCD: { const uint32_t a = at(1); const uint8_t v = rd(a); wr(a, get(0)); set(0, v); break; }
        case 0xD0: case 0xD1: case 0xD2: case 0xD3: pair(r) = sum16(2, pair(r), next16()); break;
        case 0xD4: case 0xD5: case 0xD6: case 0xD7: sum16(2, pair(op & 3), next16()); break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: {
            const uint32_t a = at(0);
            const uint8_t by = next();
            static const uint8_t WHAT[4] = {4, 5, 7, 6};
            if (op == 0xDD) wr(a, by);
            else if (op == 0xDC) sign(rd(a) & by);
            else { const uint8_t v = sum(WHAT[r], rd(a), by); if (op != 0xDB) wr(a, v); }
            break;
        }
        case 0xDE: set(0, uint8_t(get(1) << 4 | (get(0) & 15))); break;
        case 0xDF: ba = uint16_t((ba & 0xF0) << 4 | (ba & 15)); break;
        // Jumps, from the last byte of the instruction
        case 0xE0: case 0xE1: case 0xE2: case 0xE3: case 0xE4: case 0xE5: case 0xE6: case 0xE7:
        case 0xE8: case 0xE9: case 0xEA: case 0xEB: case 0xEC: case 0xED: case 0xEE: case 0xEF:
        case 0xF0: case 0xF1: case 0xF2: case 0xF3: {
            const bool far = op < 0xF0 ? op & 8 : op & 2, calls = op < 0xF0 ? !(op & 4) : !(op & 1);
            const uint16_t by = far ? next16() : uint16_t(int8_t(next()));
            if (op < 0xF0 && bool(sc & (op & 2 ? ZF : CF)) == bool(op & 1)) { if (calls) cycles_ -= 3; break; }
            const uint16_t to = uint16_t(pc + by - 1);
            if (calls) call(to); else go(to);
            break;
        }
        case 0xF4: go(hl); break;
        case 0xF5: {
            const int8_t by = int8_t(next());
            set(1, uint8_t(get(1) - 1));
            flags(ZF, get(1) ? 0 : ZF);
            if (get(1)) go(uint16_t(pc + by - 1));
            break;
        }
        case 0xF6: set(0, uint8_t(get(0) << 4 | get(0) >> 4)); break;
        case 0xF7: { const uint32_t a = at(1); const uint8_t v = rd(a); wr(a, uint8_t(v << 4 | v >> 4)); break; }
        case 0xF8: back(); break;
        case 0xF9: sc = pop(); back(); break;
        case 0xFA: back(); pc = uint16_t(pc + 2); break;
        case 0xFB: { const uint16_t to = rd16(uint32_t(ep) << 16 | next16()); call(to); break; }
        case 0xFC: { const uint16_t to = rd16(next()); push(cb); push16(pc); push(sc); go(to); break; }
        case 0xFD: go(rd16(next())); break;
        default: break;
    }
}

void S1c88::ce(int op) {
    const int r = op & 7;
    if (op < 0x40) {
        const int what = op >> 3;
        if (r < 4) { const uint8_t v = sum(what, get(0), rd(indexed(r))); if (what != 6) set(0, v); return; }
        const uint8_t by = r == 4 ? get(0) : r == 5 ? next() : rd(at(r - 4)); // on [HL]
        const uint8_t v = sum(what, rd(at(1)), by);
        if (what != 6) wr(at(1), v);
        return;
    }
    if (op < 0x60) { const int g = op >> 3 & 3; if (r < 4) set(g, rd(indexed(r))); else wr(indexed(r & 3), get(g)); return; }
    if (op < 0x80) {
        if (r > 3 || op >> 3 == 14) return;
        const uint8_t v = rd(indexed(r));
        wr(at(op < 0x68 ? 1 : op < 0x70 ? 2 : 3), v);
        return;
    }
    if (op < 0xA8) { // shifts, of A B [BR:ll] [HL]
        const int what = (op - 0x80) >> 2;
        const bool memory = op & 2;
        if (!memory) set(op & 1, shift(what, get(op & 1)));
        else { const uint32_t a = at(op & 1); wr(a, shift(what, rd(a))); }
        return;
    }
    if (op >= 0xB0 && op < 0xC0) { // sums on B L H, with a number
        static const uint8_t WHAT[4] = {4, 5, 7, 6};
        const int what = WHAT[op >> 2 & 3], g = (op & 3) + 1;
        if (g == 4 && what != 6) return;
        const uint8_t by = next(), v = sum(what, g == 4 ? br : get(g), by);
        if (what != 6) set(g, v);
        return;
    }
    if (op >= 0xE0) { // jumps and calls, on more conditions
        const uint16_t by = uint16_t(int8_t(next()));
        const bool calls = op >= 0xF0;
        if (!when(op & 15)) { if (calls) cycles_ -= 3; return; }
        const uint16_t to = uint16_t(pc + by - 1);
        if (calls) call(to); else go(to);
        return;
    }
    switch (op) {
        case 0xA8: set(1, ba & 0x80 ? 0xFF : 0); break;
        case 0xAE: case 0xAF: halted = true; break;
        case 0xC0: set(0, br); break;
        case 0xC1: set(0, sc); break;
        case 0xC2: br = get(0); break;
        case 0xC3: sc = get(0); break;
        case 0xC4: nb = next(); break;
        case 0xC5: ep = next(); break;
        case 0xC6: xp = next(); break;
        case 0xC7: yp = next(); break;
        case 0xC8: set(0, nb); break;
        case 0xC9: set(0, ep); break;
        case 0xCA: set(0, xp); break;
        case 0xCB: set(0, yp); break;
        case 0xCC: nb = get(0); break;
        case 0xCD: ep = get(0); break;
        case 0xCE: xp = get(0); break;
        case 0xCF: yp = get(0); break;
        case 0xD0: case 0xD1: case 0xD2: case 0xD3: set(r, rd(uint32_t(ep) << 16 | next16())); break;
        case 0xD4: case 0xD5: case 0xD6: case 0xD7: wr(uint32_t(ep) << 16 | next16(), get(op & 3)); break;
        case 0xD8: hl = uint16_t((hl & 0xFF) * (ba & 0xFF)); flags(ZF | CF | VF | NF, uint8_t((hl ? 0 : ZF) | (hl & 0x8000 ? NF : 0))); break;
        case 0xD9: {
            const int by = ba & 0xFF;
            if (!by) { interrupt(1, 3); break; }
            const int q = hl / by;
            if (q > 0xFF) { flags(CF | VF | NF, VF | NF); break; }
            hl = uint16_t((hl % by) << 8 | q);
            flags(ZF | CF | VF | NF, uint8_t((q ? 0 : ZF) | (q & 0x80 ? NF : 0)));
            break;
        }
        default: break;
    }
}

void S1c88::cf(int op) {
    const int r = op & 3;
    if (op < 0x40) { // sums of BA and HL with a pair
        if (op & 0x10 && (op & 0x0C) != 8) return;
        uint16_t& to = op & 0x20 ? hl : ba;
        const uint16_t v = sum16(op & 0x10 ? 2 : op >> 2 & 3, to, pair(r));
        if (!(op & 0x10)) to = v;
        return;
    }
    if (op < 0x50) { // and of IX, IY and SP
        const int which = op >> 1 & 3;
        if (which == 3) return;
        uint16_t& to = which == 0 ? ix : which == 1 ? iy : sp;
        to = sum16(op & 8 ? 2 : 0, to, op & 1 ? hl : ba);
        return;
    }
    if (op >= 0xC0 && op < 0xE0) { // pairs in memory, at [HL] [IX] [IY]
        const uint32_t a = at(op < 0xD0 ? 1 : op < 0xD8 ? 2 : 3);
        if (op < 0xC8 || op >= 0xD0) { if (op & 4) wr16(a, pair(r)); else pair(r) = rd16(a); }
        return;
    }
    if (op >= 0xE0 && op < 0xF0) { pair(op >> 2 & 3) = pair(r); return; }
    switch (op) {
        case 0x5C: sum16(2, sp, ba); break;
        case 0x5D: sum16(2, sp, hl); break;
        case 0x60: case 0x62: ba = sum16(op & 2 ? 3 : 1, ba, next16()); break;
        case 0x61: case 0x63: hl = sum16(op & 2 ? 3 : 1, hl, next16()); break;
        case 0x68: sp = sum16(0, sp, next16()); break;
        case 0x6A: sp = sum16(2, sp, next16()); break;
        case 0x6C: sum16(2, sp, next16()); break;
        case 0x6E: sp = next16(); break;
        case 0x70: case 0x71: case 0x72: case 0x73: { const int8_t by = int8_t(next()); pair(r) = rd16(uint16_t(sp + by)); break; }
        case 0x74: case 0x75: case 0x76: case 0x77: { const int8_t by = int8_t(next()); wr16(uint16_t(sp + by), pair(r)); break; }
        case 0x78: sp = rd16(uint32_t(ep) << 16 | next16()); break;
        case 0x7C: wr16(uint32_t(ep) << 16 | next16(), sp); break;
        case 0xB0: case 0xB1: case 0xB2: case 0xB3: push(get(r)); break;
        case 0xB4: case 0xB5: case 0xB6: case 0xB7: set(r, pop()); break;
        case 0xB8: case 0xB9:
            for (int i = 0; i < 4; i++) push16(pair(i));
            push(br);
            if (op & 1) { push(ep); push(xp); push(yp); }
            break;
        case 0xBC: case 0xBD:
            if (op & 1) { yp = pop(); xp = pop(); ep = pop(); }
            br = pop();
            for (int i = 3; i >= 0; i--) pair(i) = pop16();
            break;
        case 0xF0: case 0xF1: case 0xF2: case 0xF3: sp = pair(r); break;
        case 0xF4: hl = sp; break;
        case 0xF5: hl = pc; break;
        case 0xF8: ba = sp; break;
        case 0xF9: ba = pc; break;
        case 0xFA: ix = sp; break;
        case 0xFE: iy = sp; break;
        default: break;
    }
}

} // namespace gpem
