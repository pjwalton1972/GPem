// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "v30mz.h"

namespace gpem {

void V30MZ::szp(bool wide, uint32_t v) {
    uint8_t p = uint8_t(v);
    p ^= p >> 4; p ^= p >> 2; p ^= p >> 1;
    flag(PF, !(p & 1));
    flag(ZF, !(v & (wide ? 0xFFFFu : 0xFFu)));
    flag(SF, v & (wide ? 0x8000u : 0x80u));
}

// ADD OR ADC SBB AND SUB XOR CMP
uint16_t V30MZ::sum(int op, bool wide, uint32_t a, uint32_t b) {
    uint32_t v;
    const uint32_t top = wide ? 0x8000 : 0x80;
    if (op == 1 || op == 4 || op == 6) {
        v = op == 1 ? a | b : op == 4 ? a & b : a ^ b;
        f &= uint16_t(~(CF | AF | OF));
    } else {
        const uint32_t c = (op == 2 || op == 3) && is(CF);
        const bool add = op == 0 || op == 2;
        v = add ? a + b + c : a - b - c;
        flag(CF, v & top << 1);
        flag(AF, (a ^ b ^ v) & 0x10);
        flag(OF, (add ? (a ^ v) & (b ^ v) : (a ^ b) & (a ^ v)) & top);
    }
    szp(wide, v);
    return uint16_t(wide ? v : v & 0xFF);
}

// ROL ROR RCL RCR SHL SHR (nothing, which gives 0) SAR
uint16_t V30MZ::shift(int op, bool wide, uint32_t v, int n) {
    const uint32_t top = wide ? 0x8000 : 0x80, all = top * 2 - 1;
    bool c = is(CF);
    for (n &= 0x1F; n; n--) {
        const bool high = v & top, low = v & 1;
        switch (op) {
            case 0: v = v << 1 | high; c = high; break;
            case 1: v = v >> 1 | (low ? top : 0); c = low; break;
            case 2: v = v << 1 | c; c = high; break;
            case 3: v = v >> 1 | (c ? top : 0); c = low; break;
            case 4: case 6: v <<= 1; c = high; break;
            case 5: v >>= 1; c = low; break;
            default: v = v >> 1 | (v & top); c = low; break;
        }
        v &= all;
    }
    const bool left = !(op & 1);
    flag(OF, left ? c != bool(v & top) : (v ^ v << 1) & top);
    if (op == 6) { v = 0; flag(OF, false); }
    flag(CF, c);
    if (op >= 4) { flag(AF, false); szp(wide, v); }
    return uint16_t(v);
}

uint16_t V30MZ::bump(bool wide, uint16_t v, int by) {
    const uint16_t c = f & CF;
    const uint16_t x = sum(by > 0 ? 0 : 5, wide, v, 1);
    f = uint16_t((f & ~CF) | c);
    return x;
}

bool V30MZ::when(int c) const {
    bool y;
    switch (c >> 1) {
        case 0: y = is(OF); break;
        case 1: y = is(CF); break;
        case 2: y = is(ZF); break;
        case 3: y = is(CF) || is(ZF); break;
        case 4: y = is(SF); break;
        case 5: y = is(PF); break;
        case 6: y = is(SF) != is(OF); break;
        default: y = is(ZF) || is(SF) != is(OF); break;
    }
    return y != bool(c & 1);
}

// Where in memory. Always: even if it's a register, which then makes an address of its own.
void V30MZ::operand(bool always) {
    rm_ = next();
    const int mod = rm_ >> 6, rm = rm_ & 7;
    if (mod == 3) {
        if (!always) return;
        static const uint8_t PAIR[8][2] = {{BX, AX}, {BX, CX}, {BP, DX}, {BP, BX}, {SI, SP}, {DI, BP}, {BP, SI}, {BX, DI}};
        at_ = uint16_t(r[PAIR[rm][0]] + r[PAIR[rm][1]]);
        seg_ = base(rm == 2 || rm == 3 || rm == 6 ? SS : DS);
        return;
    }
    int s = DS;
    switch (rm) {
        case 0: at_ = uint16_t(r[BX] + r[SI]); break;
        case 1: at_ = uint16_t(r[BX] + r[DI]); break;
        case 2: at_ = uint16_t(r[BP] + r[SI]); s = SS; break;
        case 3: at_ = uint16_t(r[BP] + r[DI]); s = SS; break;
        case 4: at_ = r[SI]; break;
        case 5: at_ = r[DI]; break;
        case 6: if (mod) { at_ = r[BP]; s = SS; } else at_ = next16(); break;
        default: at_ = r[BX]; break;
    }
    if (rm < 4) cycles_ += always ? 1 : 2;
    if (mod == 1) at_ = uint16_t(at_ + int8_t(next()));
    else if (mod == 2) at_ = uint16_t(at_ + next16());
    seg_ = base(s);
}

void V30MZ::interrupt(int n) {
    cycles_ += 32;
    push(f);
    f &= uint16_t(~(TF | IF));
    push(sr[CS]);
    push(ip);
    const uint16_t to = rd16(0, uint16_t(n * 4));
    sr[CS] = rd16(0, uint16_t(n * 4 + 2));
    go(to);
}

// What the flags show after a division that couldn't be done
void V30MZ::failed(bool wide, bool zero) {
    const bool c = wide ? last16_ : last8_;
    f &= uint16_t(~(AF | PF | SF | ZF | CF | OF));
    if (c) f |= CF | OF;
    flag(ZF, zero);
    interrupt(0);
}

// Returns false if it can't be
bool V30MZ::divide(bool wide, bool isSigned, uint32_t by) {
    const uint32_t n = wide ? uint32_t(r[DX]) << 16 | r[AX] : r[AX];
    const int bits = wide ? 16 : 8;
    const uint32_t top = 1u << (bits - 1), all = top * 2 - 1, whole = wide ? 0xFFFFFFFFu : 0xFFFFu;
    uint32_t q, rest;
    if (!isSigned) {
        if (!by || n / by > all) {
            const uint32_t part = wide ? 0xFFFFC000u : 0xFFC0u;
            const uint32_t less = ((all + 1 - by) << (bits - 2)) & whole;
            failed(wide, by ? !((n + less) & part) || !((n + less * 3) & part) : !(n & (wide ? 0x3FFFC000u : 0x3FC0u)));
            return false;
        }
        q = n / by;
        rest = n % by;
    } else {
        const bool minus = n >> (bits * 2 - 1), other = by & top;
        const uint32_t a = (minus ? 0 - n : n) & whole, b = (other ? 0 - by : by) & all;
        if (!by && n == top << bits) { q = top | 1; rest = 0; }
        else if (!b || a / b >= top) {
            const int s = bits - 4;
            const uint32_t part = whole & ~((1u << s) - 1);
            bool zero = false;
            if (!b) zero = !(a & (wide ? 0x0FFFF000u : 0x0FF0u));
            else for (uint32_t k = 9; k < 16; k += 2) { // it's a shift and subtract that's been stopped
                const uint32_t x = (k * b) << s;
                zero |= !((a - x) & part) || !((a - (x - (k << (bits * 2 - 4)))) & part);
            }
            failed(wide, zero);
            return false;
        } else {
            q = a / b;
            rest = a % b;
            if (minus != other) q = 0 - q;
            if (minus) rest = 0 - rest;
        }
    }
    if (wide) { r[AX] = uint16_t(q); r[DX] = uint16_t(rest); }
    else r[AX] = uint16_t((q & 0xFF) | rest << 8);
    f &= uint16_t(~(AF | PF | SF | ZF | CF | OF));
    if (isSigned && !wide) { szp(false, q); return true; }
    if (wide ? last16_ : last8_) f |= CF | OF;
    flag(ZF, !(rest & all) && (q & 1));
    return true;
}

// TEST TEST NOT NEG MUL IMUL DIV IDIV
void V30MZ::group3(bool wide) {
    operand();
    const uint16_t v = get(wide);
    switch (reg()) {
        case 0: sum(4, wide, v, wide ? next16() : next()); take(1, 2); break;
        case 1: cycles_++; break;
        case 2: put(wide, uint16_t(~v)); take(1, 3); break;
        case 3: put(wide, sum(5, wide, 0, v)); take(1, 3); break;
        case 4: case 5: {
            const bool isSigned = reg() == 5;
            uint32_t x;
            bool over;
            if (wide) {
                x = isSigned ? uint32_t(int32_t(int16_t(r[AX])) * int16_t(v)) : uint32_t(r[AX]) * v;
                over = isSigned ? int32_t(x) != int16_t(x) : x >> 16;
                r[AX] = uint16_t(x);
                r[DX] = uint16_t(x >> 16);
                last16_ = over;
            } else {
                x = isSigned ? uint32_t(int8_t(r[AX]) * int8_t(v)) : uint32_t(uint8_t(r[AX])) * v;
                over = isSigned ? int32_t(x) != int8_t(x) : x >> 8;
                r[AX] = uint16_t(x);
                last8_ = over;
            }
            f &= uint16_t(~(AF | PF | SF | ZF | CF | OF));
            if (over) f |= CF | OF;
            if (isSigned || colour_) f |= ZF;
            take(3, 4);
            break;
        }
        case 6: if (divide(wide, false, v)) take(wide ? 23 : 15, wide ? 24 : 16); else take(16, 17); break;
        default: if (divide(wide, true, v)) take(wide ? 24 : 17, wide ? 25 : 18); else take(19, 20); break;
    }
}

// INC DEC CALL CALLF JMP JMPF PUSH and nothing
void V30MZ::group5(bool wide) {
    const uint8_t peek = rd(sr[CS], ip);
    const int op = peek >> 3 & 7;
    if (op == 3 || op == 5) {
        operand(true);
        if (op == 3) { push(sr[CS]); push(ip); } // before it looks where to go
        const uint16_t to = rd16(seg_, at_);
        sr[CS] = rd16(seg_, uint16_t(at_ + 2));
        go(to);
        cycles_ += op == 3 ? 12 : 10;
        return;
    }
    operand();
    if (op == 7) { cycles_++; return; }
    if (op >= 2) wide = true;
    const uint16_t v = get(wide);
    switch (op) {
        case 0: put(wide, bump(wide, v, 1)); take(1, 3); break;
        case 1: put(wide, bump(wide, v, -1)); take(1, 3); break;
        case 2: push(ip); go(v); take(5, 6); break;
        case 4: go(v); take(4, 6); break;
        default: push(v); take(1, 2); break;
    }
}

// Once, of however many
void V30MZ::string(uint8_t op) {
    const bool wide = op & 1;
    const uint16_t by = uint16_t(is(DF) ? (wide ? -2 : -1) : (wide ? 2 : 1));
    const auto from = [&] { const uint16_t v = wide ? rd16(base(DS), r[SI]) : rd(base(DS), r[SI]); r[SI] += by; return v; };
    const auto to = [&](uint16_t v) { if (wide) wr16(sr[ES], r[DI], v); else wr(sr[ES], r[DI], uint8_t(v)); r[DI] += by; };
    const auto other = [&] { const uint16_t v = wide ? rd16(sr[ES], r[DI]) : rd(sr[ES], r[DI]); r[DI] += by; return v; };
    switch (op & 0xFE) {
        case 0x6C: to(wide ? in16(r[DX]) : bus_->in(r[DX])); cycles_ += 5; break;
        case 0x6E: { const uint16_t v = from(); if (wide) out16(r[DX], v); else bus_->out(r[DX], uint8_t(v)); cycles_ += 5; break; }
        case 0xA4: to(from()); cycles_ += 5; break;
        case 0xA6: { const uint16_t a = from(); sum(7, wide, a, other()); cycles_ += 6; break; }
        case 0xAA: to(r[AX]); cycles_ += 3; break;
        case 0xAC: if (wide) r[AX] = from(); else set8(0, uint8_t(from())); cycles_ += 3; break;
        default: sum(7, wide, wide ? r[AX] : r[AX] & 0xFF, other()); cycles_ += 4; break;
    }
}

int V30MZ::step() {
    cycles_ = 0;
    if (irq) {
        halted = false; // whether or not it's to be taken
        if (is(IF) && !hold_) {
            again_ = false;
            interrupt(bus_->vector());
            cycles_ += 8;
            return cycles_;
        }
    }
    if (halted) return 1;
    hold_ = false;
    const bool trap = is(TF);
    const bool deaf = !is(IF);
    const uint16_t start = ip;
    over_ = -1;
    rep_ = 0;
    uint8_t op;
    for (int n = 0;; n++) {
        const int before = cycles_;
        op = next();
        if (n == 15) return cycles_ + 1; // nothing but these
        if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E) { over_ = op >> 3 & 3; cycles_ = before; continue; } // free
        else if (op == 0xF2 || op == 0xF3) rep_ = op;
        else if (op != 0xF0) break;
        cycles_ = before + 1;
    }
    if (again_) cycles_ = 0;        // they were counted the first time
    const bool str = (op >= 0x6C && op <= 0x6F) || (op >= 0xA4 && op <= 0xAF && (op < 0xA8 || op > 0xA9));
    if (str && rep_) {
        if (!again_) cycles_ += 4;
        again_ = false;
        if (r[CX]) {
            string(op);
            cycles_ += op < 0x70 ? 1 : op < 0xA6 ? 2 : op < 0xA8 ? 4 : op < 0xAE ? 3 : 5; // slower than on their own
            const bool compares = (op & 0xF6) == 0xA6;
            if (--r[CX] && (!compares || is(ZF) == (rep_ == 0xF3))) { ip = start; again_ = true; }
        }
    } else {
        again_ = false;
        if (str) string(op); else run(op);
    }
    if (deaf && is(IF)) hold_ = true;
    if (trap && !again_) { interrupt(1); cycles_++; }
    return cycles_;
}

void V30MZ::run(uint8_t op) {
    const bool wide = op & 1;
    if (op < 0x40 && (op & 7) < 6) {
        const int what = op >> 3;
        const auto as = [&](uint16_t v) { return uint32_t(v); };
        if ((op & 6) == 4) {
            const uint16_t v = sum(what, wide, wide ? r[AX] : r[AX] & 0xFF, wide ? next16() : next());
            if (what != 7) { if (wide) r[AX] = v; else set8(0, uint8_t(v)); }
            cycles_++;
            return;
        }
        operand();
        const uint16_t mem = get(wide), mine = wide ? r[reg()] : r8(reg());
        if (op & 2) {
            const uint16_t v = sum(what, wide, as(mine), as(mem));
            if (what != 7) { if (wide) r[reg()] = v; else set8(reg(), uint8_t(v)); }
            take(1, 2);
        } else {
            const uint16_t v = sum(what, wide, as(mem), as(mine));
            if (what != 7) put(wide, v);
            take(1, what == 7 ? 2 : 3);
        }
        return;
    }
    if (op >= 0x40 && op < 0x60) {
        uint16_t& x = r[op & 7];
        if (op < 0x50) x = bump(true, x, op < 0x48 ? 1 : -1);
        else if (op < 0x58) { r[SP] -= 2; wr16(sr[SS], r[SP], x); }
        else { const uint16_t v = pop(); x = v; }
        cycles_++;
        return;
    }
    if (op >= 0x70 && op < 0x80) {
        const int8_t by = int8_t(next());
        cycles_++;
        if (when(op & 15)) { go(uint16_t(ip + by)); cycles_ += 3; }
        return;
    }
    if (op >= 0xB0 && op < 0xC0) {
        if (op < 0xB8) set8(op & 7, next()); else r[op & 7] = next16();
        cycles_++;
        return;
    }
    switch (op) {
        case 0x06: case 0x0E: case 0x16: case 0x1E: push(sr[op >> 3]); cycles_ += 2; break;
        case 0x07: case 0x17: case 0x1F: sr[op >> 3] = pop(); cycles_ += 3; if (op == 0x17) hold_ = true; break;
        case 0x27: case 0x2F: {
            const uint8_t al = uint8_t(r[AX]);
            const bool low = is(AF) || (al & 15) > 9, high = is(CF) || al > 0x99;
            const uint16_t v = sum(op == 0x27 ? 0 : 5, false, al, uint32_t((low ? 6 : 0) + (high ? 0x60 : 0)));
            if (op == 0x27) f |= uint16_t((low ? AF : 0) | (high ? CF : 0));
            else { flag(AF, low); flag(CF, high); }
            set8(0, uint8_t(v));
            cycles_ += op == 0x27 ? 10 : 11;
            break;
        }
        case 0x37: case 0x3F: {
            const bool fix = is(AF) || (r[AX] & 15) > 9;
            uint8_t al = uint8_t(r[AX]), ah = uint8_t(r[AX] >> 8);
            if (fix) { al = uint8_t(op == 0x37 ? al + 6 : al - 6); ah = uint8_t(op == 0x37 ? ah + 1 : ah - 1); }
            r[AX] = uint16_t(ah << 8 | (al & 15));
            f &= uint16_t(~(OF | SF | ZF | AF | CF));
            f |= uint16_t(PF | (fix ? AF | CF | ZF : SF));
            cycles_ += 9;
            break;
        }
        case 0x60: { const uint16_t sp = r[SP]; for (int i = 0; i < 8; i++) push(i == SP ? sp : r[i]); cycles_ += 9; break; }
        case 0x61: for (int i = 7; i >= 0; i--) { const uint16_t v = pop(); if (i != SP) r[i] = v; } cycles_ += 9; break;
        case 0x62: {
            operand(true);
            const int16_t low = int16_t(rd16(seg_, at_)), high = int16_t(rd16(seg_, uint16_t(at_ + 2))), v = int16_t(r[reg()]);
            if (v < low || v > high) { interrupt(5); cycles_ += 7; }
            cycles_ += 14;
            break;
        }
        case 0x68: push(next16()); cycles_++; break;
        case 0x6A: push(uint16_t(int8_t(next()))); cycles_++; break;
        case 0x69: case 0x6B: {
            operand();
            const int16_t v = int16_t(get(true));
            const int32_t x = v * (op == 0x69 ? int16_t(next16()) : int8_t(next()));
            r[reg()] = uint16_t(x);
            last16_ = x != int16_t(x);
            f &= uint16_t(~(AF | PF | SF | CF | OF));
            f |= uint16_t(ZF | (last16_ ? CF | OF : 0));
            take(3, 4);
            break;
        }
        case 0x80: case 0x81: case 0x82: case 0x83: {
            operand();
            const uint16_t v = get(wide), by = op == 0x81 ? next16() : op == 0x83 ? uint16_t(int8_t(next())) : next();
            const uint16_t x = sum(reg(), wide, v, by);
            if (reg() != 7) put(wide, x);
            take(1, reg() == 7 ? 2 : 3);
            break;
        }
        case 0x84: case 0x85: operand(); sum(4, wide, get(wide), wide ? r[reg()] : r8(reg())); take(1, 2); break;
        case 0x86: case 0x87: {
            operand();
            const uint16_t v = get(wide);
            if (wide) { put(true, r[reg()]); r[reg()] = v; } else { put(false, r8(reg())); set8(reg(), uint8_t(v)); }
            take(3, 5);
            break;
        }
        case 0x88: case 0x89: operand(); put(wide, wide ? r[reg()] : r8(reg())); cycles_++; break;
        case 0x8A: case 0x8B: operand(); { const uint16_t v = get(wide); if (wide) r[reg()] = v; else set8(reg(), uint8_t(v)); } cycles_++; break;
        case 0x8C: operand(); put(true, sr[reg() & 3]); take(1, 1); break;
        case 0x8D: operand(true); r[reg()] = at_; cycles_++; break;
        case 0x8E: operand(); sr[reg() & 3] = get(true); take(2, 3); if ((reg() & 3) == SS) hold_ = true; break;
        case 0x8F: { const uint16_t v = pop(); operand(); put(true, v); take(1, (rm_ & 7) < 4 ? 2 : 3); break; }
        case 0x90: cycles_++; break;
        case 0x91: case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x97: { const uint16_t v = r[AX]; r[AX] = r[op & 7]; r[op & 7] = v; cycles_ += 3; break; }
        case 0x98: r[AX] = uint16_t(int8_t(r[AX])); cycles_++; break;
        case 0x99: r[DX] = r[AX] & 0x8000 ? 0xFFFF : 0; cycles_++; break;
        case 0x9A: { const uint16_t to = next16(), cs = next16(); push(sr[CS]); push(ip); sr[CS] = cs; go(to); cycles_ += 10; break; }
        case 0x9B: cycles_ += 10; break; // nothing keeps it waiting
        case 0x9C: push(f); cycles_ += 2; break;
        case 0x9D: f = uint16_t((pop() & 0x0FD5) | 0xF002); cycles_ += 3; break;
        case 0x9E: f = uint16_t((f & 0xFF00) | (r[AX] >> 8 & 0xD5) | 2); cycles_ += 4; break;
        case 0x9F: set8(4, uint8_t(f)); cycles_ += 2; break;
        case 0xA0: set8(0, rd(base(DS), next16())); cycles_++; break;
        case 0xA1: r[AX] = rd16(base(DS), next16()); cycles_++; break;
        case 0xA2: wr(base(DS), next16(), uint8_t(r[AX])); cycles_++; break;
        case 0xA3: wr16(base(DS), next16(), r[AX]); cycles_++; break;
        case 0xA8: sum(4, false, r[AX] & 0xFF, next()); cycles_++; break;
        case 0xA9: sum(4, true, r[AX], next16()); cycles_++; break;
        case 0xC0: case 0xC1: { operand(); const uint16_t v = get(wide); put(wide, shift(reg(), wide, v, next())); take(3, 5); break; }
        case 0xD0: case 0xD1: { operand(); put(wide, shift(reg(), wide, get(wide), 1)); take(1, 3); break; }
        case 0xD2: case 0xD3: { operand(); put(wide, shift(reg(), wide, get(wide), r8(CX))); take(3, 5); break; }
        case 0xC2: { const uint16_t n = next16(); const uint16_t to = pop(); r[SP] += n; go(to); cycles_ += 6; break; }
        case 0xC3: go(pop()); cycles_ += 6; break;
        case 0xC4: case 0xC5: { operand(true); const uint16_t v = rd16(seg_, at_); sr[op == 0xC4 ? ES : DS] = rd16(seg_, uint16_t(at_ + 2)); r[reg()] = v; cycles_ += 6; break; }
        case 0xC6: operand(); put(false, next()); cycles_++; break;
        case 0xC7: operand(); put(true, next16()); cycles_++; break;
        case 0xC8: {
            const uint16_t room = next16();
            const int level = next() & 31;
            push(r[BP]);
            const uint16_t frame = r[SP];
            cycles_ += level ? level == 1 ? 14 : 15 + 4 * (level - 1) : 8;
            if (level) {
                for (int i = 1; i < level; i++) { r[BP] -= 2; push(rd16(sr[SS], r[BP])); }
                push(frame);
            }
            r[BP] = frame;
            r[SP] -= room;
            break;
        }
        case 0xC9: r[SP] = r[BP]; r[BP] = pop(); cycles_ += 3; break;
        case 0xCA: { const uint16_t n = next16(), to = pop(); sr[CS] = pop(); r[SP] += n; go(to); cycles_ += 9; break; }
        case 0xCB: { const uint16_t to = pop(); sr[CS] = pop(); go(to); cycles_ += 8; break; }
        case 0xCC: cycles_ += 9; interrupt(3); break;
        case 0xCD: { const uint8_t n = next(); cycles_ += 10; interrupt(n); break; }
        case 0xCE: if (is(OF)) { cycles_ += 13; interrupt(4); } else cycles_ += 6; break;
        case 0xCF: { const uint16_t to = pop(); sr[CS] = pop(); f = uint16_t((pop() & 0x0FD5) | 0xF002); go(to); cycles_ += 10; break; }
        case 0xD4: {
            const uint8_t by = next(), al = uint8_t(r[AX]);
            cycles_ += 16;
            if (!by) { failed(false, !(al & 0xC0)); break; }
            r[AX] = uint16_t(al / by << 8 | al % by);
            f &= uint16_t(~(AF | CF | OF));
            szp(false, r[AX]);
            break;
        }
        case 0xD5: {
            const uint32_t x = uint32_t(r[AX] >> 8) * next();
            last16_ = x >= 0x8000;
            r[AX] = sum(0, false, r[AX] & 0xFF, x & 0xFF);
            cycles_ += 6;
            break;
        }
        case 0xD6: set8(0, is(CF) ? 0xFF : 0); cycles_ += 8; break;
        case 0xD7: set8(0, rd(base(DS), uint16_t(r[BX] + (r[AX] & 0xFF)))); cycles_ += 5; break;
        case 0xD8: case 0xD9: case 0xDA: case 0xDB: case 0xDC: case 0xDD: case 0xDE: case 0xDF: next(); cycles_++; break;
        case 0xE0: case 0xE1: case 0xE2: {
            const int8_t by = int8_t(next());
            cycles_ += op == 0xE2 ? 2 : 3;
            if (--r[CX] && (op == 0xE2 || is(ZF) == (op == 0xE1))) { go(uint16_t(ip + by)); cycles_ += 3; }
            break;
        }
        case 0xE3: { const int8_t by = int8_t(next()); cycles_++; if (!r[CX]) { go(uint16_t(ip + by)); cycles_ += 3; } break; }
        case 0xE4: set8(0, bus_->in(next())); cycles_ += 7; break;
        case 0xE5: r[AX] = in16(next()); cycles_ += 7; break;
        case 0xE6: bus_->out(next(), uint8_t(r[AX])); cycles_ += 7; break;
        case 0xE7: out16(next(), r[AX]); cycles_ += 7; break;
        case 0xE8: { const uint16_t by = next16(); push(ip); go(uint16_t(ip + by)); cycles_ += 5; break; }
        case 0xE9: { const uint16_t by = next16(); go(uint16_t(ip + by)); cycles_ += 4; break; }
        case 0xEA: { const uint16_t to = next16(), cs = next16(); sr[CS] = cs; go(to); cycles_ += 7; break; }
        case 0xEB: { const int8_t by = int8_t(next()); go(uint16_t(ip + by)); cycles_ += 4; break; }
        case 0xEC: set8(0, bus_->in(r[DX])); cycles_ += 5; break;
        case 0xED: r[AX] = in16(r[DX]); cycles_ += 5; break;
        case 0xEE: bus_->out(r[DX], uint8_t(r[AX])); cycles_ += 5; break;
        case 0xEF: out16(r[DX], r[AX]); cycles_ += 5; break;
        case 0xF4: halted = true; cycles_ += 12; break;
        case 0xF5: f ^= CF; cycles_ += 4; break;
        case 0xF6: case 0xF7: group3(wide); break;
        case 0xF8: case 0xF9: flag(CF, wide); cycles_ += 4; break;
        case 0xFA: case 0xFB: flag(IF, wide); cycles_ += 4; break;
        case 0xFC: case 0xFD: flag(DF, wide); cycles_ += 4; break;
        case 0xFE: case 0xFF: group5(wide); break;
        default: cycles_++; break; // it does nothing
    }
}

} // namespace gpem
