// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "tlcs900.h"
#include <bit>

namespace gpem {

namespace {
constexpr uint32_t ALL[3] = {0xFF, 0xFFFF, 0xFFFFFFFF}, TOP[3] = {0x80, 0x8000, 0x80000000};
int32_t extend(uint32_t v, int size) { return size == 0 ? int8_t(v) : size == 1 ? int16_t(v) : int32_t(v); }
}

void Tlcs900::reset(uint32_t start, uint32_t stack) {
    Bus900* const b = bus_;
    *this = Tlcs900(b);
    pc = start;
    reg_[4][3] = stack;
}

uint32_t* Tlcs900::find(uint8_t code) {
    const int part = code >> 2 & 3;
    switch (code >> 4) {
        case 0: case 1: case 2: case 3: return &reg_[code >> 4][part];
        case 13: return &reg_[((sr >> 8) - 1) & 3][part]; // the bank before
        case 14: return &reg_[sr >> 8 & 3][part];
        case 15: return &reg_[4][part];
        default: return nullptr;
    }
}
uint32_t Tlcs900::get(uint8_t code, int size) {
    const uint32_t* const r = find(code);
    if (!r) return 0;
    return size == 2 ? *r : *r >> (size ? code & 2 : code & 3) * 8 & ALL[size];
}
void Tlcs900::set(uint8_t code, int size, uint32_t v) {
    uint32_t* const r = find(code);
    if (!r) return;
    const int by = size == 2 ? 0 : (size ? code & 2 : code & 3) * 8;
    *r = (*r & ~(ALL[size] << by)) | (v & ALL[size]) << by;
}
uint32_t Tlcs900::load(uint32_t a, int size) {
    uint32_t v = 0;
    went++;
    if (size && (a & 1 || a < 0x100)) split++;
    last = a & 0xFFFFFF;
    for (int i = 0; i < 1 << size; i++) v |= uint32_t(bus_->read((a + uint32_t(i)) & 0xFFFFFF)) << i * 8;
    return v;
}
void Tlcs900::store(uint32_t a, int size, uint32_t v) {
    went++;
    if (size && (a & 1 || a < 0x100)) split++;
    for (int i = 0; i < 1 << size; i++) bus_->write((a + uint32_t(i)) & 0xFFFFFF, uint8_t(v >> i * 8));
}
uint32_t Tlcs900::next(int size) {
    uint32_t v = 0;
    for (int i = 0; i < 1 << size; i++) v |= next() << i * 8;
    return v;
}

bool Tlcs900::when(int cc) const {
    const bool less = bool(sr & SF) != bool(sr & VF);
    bool y;
    switch (cc & 7) {
        case 0: y = false; break;
        case 1: y = less; break;
        case 2: y = less || sr & ZF; break;
        case 3: y = sr & (CF | ZF); break;
        case 4: y = sr & VF; break;
        case 5: y = sr & SF; break;
        case 6: y = sr & ZF; break;
        default: y = sr & CF; break;
    }
    return y != bool(cc & 8);
}

// ADD ADC SUB SBC AND XOR OR CP
uint32_t Tlcs900::sum(int op, int size, uint32_t a, uint32_t b) {
    const uint32_t all = ALL[size], top = TOP[size];
    uint32_t v;
    uint8_t f = 0;
    if (op >= 4 && op <= 6) {
        v = (op == 4 ? a & b : op == 5 ? a ^ b : a | b) & all;
        if (op == 4) f |= HF;
        if (size < 2) { if (!(std::popcount(v) & 1)) f |= VF; } else f |= sr & VF; // long ones leave it
    } else {
        const uint32_t c = (op == 1 || op == 3) && sr & CF;
        const bool add = op < 2;
        const uint64_t w = add ? uint64_t(a) + b + c : uint64_t(a) - b - c;
        v = uint32_t(w) & all;
        if (w >> (8 << size) & 1) f |= CF;
        if ((a ^ b ^ v) & 0x10 && size < 2) f |= HF;
        if ((add ? (a ^ v) & (b ^ v) : (a ^ b) & (a ^ v)) & top) f |= VF;
        if (!add) f |= NF;
    }
    if (!v) f |= ZF;
    if (v & top) f |= SF;
    flags(0xFF, f);
    return v;
}
uint32_t Tlcs900::bump(int size, uint32_t a, uint32_t by, bool up) {
    const uint8_t c = sr & CF;
    const uint32_t v = sum(up ? 0 : 2, size, a, by);
    flags(CF, c);
    return v;
}

// RLC RRC RL RR SLA SRA SLL SRL
uint32_t Tlcs900::shift(int op, int size, uint32_t v, int n) {
    n = n & 15 ? n & 15 : 16;
    cycles_ += n / 4;
    const uint32_t top = TOP[size];
    bool c = sr & CF;
    while (n--) {
        const bool high = v & top, low = v & 1;
        switch (op) {
            case 0: v = v << 1 | high; c = high; break;
            case 1: v = v >> 1 | (low ? top : 0); c = low; break;
            case 2: v = v << 1 | c; c = high; break;
            case 3: v = v >> 1 | (c ? top : 0); c = low; break;
            case 5: v = v >> 1 | (v & top); c = low; break;
            case 7: v >>= 1; c = low; break;
            default: v <<= 1; c = high; break;
        }
        v &= ALL[size];
    }
    uint8_t f = c ? CF : 0;
    if (!v) f |= ZF;
    if (v & top) f |= SF;
    if (size < 2) { if (!(std::popcount(v) & 1)) f |= VF; } else f |= sr & VF;
    flags(CF | NF | VF | HF | ZF | SF, f);
    return v;
}

// MUL MULS DIV DIVS: size is of what it's by, and to is twice as long
void Tlcs900::times(int kind, int size, uint8_t to, uint32_t by) {
    const uint32_t a = get(to, size + 1), all = ALL[size];
    const int bits = 8 << size;
    if (kind < 2) { set(to, size + 1, kind ? uint32_t(extend(a, size) * extend(by, size)) : (a & all) * (by & all)); return; }
    by &= all;
    if (!by) { flags(0, VF); set(to, size + 1, a << bits | (a >> bits ^ all)); return; }
    uint32_t q, rest;
    bool over;
    if (kind == 2) {
        q = a / by;
        rest = a % by;
        over = q > all;
        if (!size && a >= 0x200 * by) { // it's a shift and subtract, that goes on regardless
            const uint32_t more = a - 0x200 * by, range = 0x100 - by;
            q = 0x1FF - more / range;
            rest = more % range + by;
        }
    } else {
        const int64_t x = extend(a, size + 1), y = extend(by, size), w = x / y;
        q = uint32_t(w);
        rest = uint32_t(x % y);
        over = w > int64_t(all >> 1) || w < -int64_t(all >> 1) - 1;
    }
    flags(VF, over ? VF : 0);
    set(to, size + 1, (q & all) | (rest & all) << bits);
}

// ANDCF ORCF XORCF LDCF, and BIT as 5
void Tlcs900::bit(int op, int size, uint32_t v, int n) {
    const bool b = v >> (n & (size ? 15 : 7)) & 1, c = sr & CF;
    if (op == 5) { flags(ZF | NF, uint8_t(HF | (b ? 0 : ZF))); return; }
    const bool y = op == 0 ? c && b : op == 1 ? c || b : op == 2 ? c != b : b;
    flags(CF, y ? CF : 0);
}

void Tlcs900::interrupt(uint32_t to, int level) {
    halted = false;
    push(pc, 2);
    push(sr, 1);
    sr = uint16_t((sr & 0x8FFF) | (level > 7 ? 7 : level) << 12);
    nest_++;
    pc = to & 0xFFFFFF;
}

// The ways of saying where that take more bytes
uint32_t Tlcs900::address(int mode, int& cycles) {
    switch (mode) {
        case 0: cycles += 1; return next();
        case 1: cycles += 2; return next(1);
        case 2: { cycles += 3; const uint32_t lo = next(1); return lo | next() << 16; }
        case 3: {
            const uint8_t r = uint8_t(next());
            if ((r & 3) == 0) { cycles += 1; return get(r, 2); }
            cycles += 3;
            if ((r & 3) == 1) { const uint32_t base = get(uint8_t(r & ~3), 2); return base + uint32_t(int16_t(next(1))); }
            if (r == 0x13) { const int16_t by = int16_t(next(1)); return pc + uint32_t(by); }
            if (r == 3 || r == 7) {
                const uint8_t base = uint8_t(next()), more = uint8_t(next());
                return get(uint8_t(base & ~3), 2) + uint32_t(extend(get(more, r == 7), r == 7));
            }
            return 0;
        }
        default: {
            cycles += 1;
            const uint8_t r = uint8_t(next());
            uint32_t* const x = find(r);
            if (!x) return 0;
            const uint32_t by = (r & 3) == 3 ? 0 : 1u << (r & 3), was = *x;
            if (mode == 4) return *x = was - by;
            *x = was + by;
            return was;
        }
    }
}

int Tlcs900::step() {
    cycles_ = fetched = went = split = 0;
    hold_ = jumped = again = false;
    const uint32_t from = pc;
    run();
    jumped = !again && pc != from + uint32_t(fetched);
    return cycles_;
}

void Tlcs900::run() {
    const int op = int(next());
    if (op < 0x80) { direct(op); return; }
    if (op >= 0xF8) { cycles_ = 19; bus_->software(op & 7); return; }
    if (op == 0xF7) { // LDX, with a byte to be ignored after each that counts
        next();
        const uint32_t a = next();
        next();
        const uint32_t v = next();
        next();
        store(a, 0, v);
        cycles_ = 8;
        return;
    }
    const int size = op >> 4 & 3;
    if (op >= 0xC0 && op & 8) onRegister(codeOf(op & 7, size), size);
    else if (op >= 0xC0 && (op & 7) == 7) onRegister(uint8_t(next()), size);
    else if (op >= 0xC0 && (op & 7) == 6) cycles_ = 2;
    else {
        uint32_t a;
        if (op < 0xC0) {
            a = get(code16(op & 7), 2);
            if (op & 8) { a += uint32_t(int8_t(next())); cycles_++; }
        } else a = address(op & 7, cycles_);
        if (size == 3) target(a, op); else source(a, size, op);
    }
}

void Tlcs900::direct(int op) {
    const int r = op & 7;
    static const uint8_t COST[0x20] = {2, 2, 3, 4, 2, 6, 3, 12, 5, 4, 6, 5, 2, 2, 9, 11, 2, 2, 2, 2, 3, 4, 2, 2, 3, 4, 5, 6, 9, 10, 10, 8};
    if (op < 0x20) {
        cycles_ += COST[op];
        switch (op) {
            case 0x02: push(sr, 1); break;
            case 0x03: sr = uint16_t((pop(1) & 0x73D7) | 0x8800); break;
            case 0x05: halted = true; break;
            case 0x06: sr = uint16_t((sr & 0x8FFF) | (next() & 7) << 12); hold_ = true; break;
            case 0x07: sr = uint16_t((pop(1) & 0x73D7) | 0x8800); pc = pop(2) & 0xFFFFFF; if (nest_) nest_--; hold_ = true; break;
            case 0x08: { const uint32_t a = next(); store(a, 0, next()); break; }
            case 0x09: push(next(), 0); break;
            case 0x0A: { const uint32_t a = next(); store(a, 1, next(1)); break; }
            case 0x0B: push(next(1), 1); break;
            case 0x0C: case 0x0D: sr = uint16_t((sr & ~0x300) | (((sr >> 8) + (op & 1 ? 3 : 1)) & 3) << 8); break;
            case 0x0E: pc = pop(2) & 0xFFFFFF; break;
            case 0x0F: { const int16_t n = int16_t(next(1)); pc = pop(2) & 0xFFFFFF; reg_[4][3] += uint32_t(int32_t(n)); break; }
            case 0x10: flags(HF | NF | CF, 0); break;
            case 0x11: flags(HF | NF, CF); break;
            case 0x12: flags(NF, 0); sr ^= CF; break;
            case 0x13: flags(NF | CF, sr & ZF ? 0 : CF); break;
            case 0x14: push(get(0xE0, 0), 0); break;
            case 0x15: set(0xE0, 0, pop(0)); break;
            case 0x16: { const uint8_t f = uint8_t(sr); sr = uint16_t((sr & 0xFF00) | other_); other_ = f; break; }
            case 0x17: sr = uint16_t((sr & ~0x300) | (next() & 3) << 8); break;
            case 0x18: push(sr & 0xFF, 0); break;
            case 0x19: sr = uint16_t((sr & 0xFF00) | (pop(0) & 0xD7)); break;
            case 0x1A: pc = next(1); break;
            case 0x1B: case 0x1D: { const uint32_t lo = next(1), to = lo | next() << 16; if (op == 0x1D) push(pc, 2); pc = to; break; }
            case 0x1C: { const uint32_t to = next(1); push(pc, 2); pc = to; break; }
            case 0x1E: { const int16_t by = int16_t(next(1)); push(pc, 2); pc = (pc + uint32_t(int32_t(by))) & 0xFFFFFF; break; }
            case 0x1F: bus_->trap(pc - 1); break;
            default: break;
        }
        return;
    }
    switch (op >> 3) {
        case 4: set(code8(r), 0, next()); cycles_ += 2; break;
        case 5: push(get(code16(r), 1), 1); cycles_ += 3; break;
        case 6: set(code16(r), 1, next(1)); cycles_ += 3; break;
        case 7: push(get(code16(r), 2), 2); cycles_ += 5; break;
        case 8: set(code16(r), 2, next(2)); cycles_ += 5; break;
        case 9: set(code16(r), 1, pop(1)); cycles_ += 4; break;
        case 11: set(code16(r), 2, pop(2)); cycles_ += 6; break;
        case 12: case 13: case 14: case 15: {
            const uint32_t by = op < 0x70 ? uint32_t(int32_t(int8_t(next()))) : uint32_t(int32_t(int16_t(next(1))));
            cycles_ += 2;
            if (when(op & 15)) { pc = (pc + by) & 0xFFFFFF; cycles_ += 3; }
            break;
        }
        default: cycles_ += 2; break;
    }
}

// LDI LDIR LDD LDDR CPI CPIR CPD CPDR
void Tlcs900::block(int op, int size, int first) {
    const uint8_t from = code16(first & 7), to = code16(((first & 7) - 1) & 7);
    const uint32_t by = op & 2 ? 0u - (1u << size) : 1u << size;
    const uint32_t v = load(get(from, 2), size), left = (get(code16(1), 1) - 1) & 0xFFFF;
    uint8_t f = left ? VF : 0;
    set(from, 2, get(from, 2) + by);
    if (op < 4) {
        store(get(to, 2), size, v);
        set(to, 2, get(to, 2) + by);
        flags(HF | VF | NF, f);
        cycles_ += 8;
    } else {
        const uint8_t c = sr & CF;
        sum(7, size, get(0xE0, size), v);
        flags(CF | VF, uint8_t(c | f));
        cycles_ += 6;
    }
    set(code16(1), 1, left);
    if (op & 1 && left && (op < 4 || !(sr & ZF))) { pc -= 2; if (op < 4) cycles_--; again = true; }
}

// What's done with something in memory
void Tlcs900::source(uint32_t a, int size, int first) {
    const int op = int(next()), r = op & 7;
    const uint8_t reg = codeOf(r, size);
    if (op >= 0x80) {
        const int what = op >> 4 & 7;
        const uint32_t mem = load(a, size), mine = get(reg, size);
        if (op & 8) {
            const uint32_t v = sum(what, size, mem, mine);
            if (what != 7) store(a, size, v);
            cycles_ += what == 7 ? (size == 2 ? 6 : 4) : size == 2 ? 10 : 6;
        } else {
            const uint32_t v = sum(what, size, mine, mem);
            if (what != 7) set(reg, size, v);
            cycles_ += size == 2 ? 6 : 4;
        }
        return;
    }
    if (op >> 3 == 4) { set(reg, size, load(a, size)); cycles_ += size == 2 ? 6 : 4; return; }
    if (size == 2) { cycles_ += 2; return; }
    switch (op >> 3) {
        case 0:
            if (op == 4) { push(load(a, size), size); cycles_ += 6; }
            else if ((op == 6 || op == 7) && !size) { // RLD RRD: digits, round A and there
                const uint32_t v = load(a, 0), x = get(0xE0, 0);
                const uint32_t y = (x & 0xF0) | (op == 6 ? v >> 4 : v & 15);
                store(a, 0, op == 6 ? v << 4 | (x & 15) : v >> 4 | x << 4);
                set(0xE0, 0, y);
                flags(SF | ZF | HF | VF | NF, uint8_t((y & SF) | (y ? 0 : ZF) | (std::popcount(y) & 1 ? 0 : VF)));
                cycles_ += 14;
            } else cycles_ += 2;
            break;
        case 2: if (first < 0xA0 && !(first & 8)) block(r, size, first); else cycles_ += 2; break;
        case 3: if (op == 0x19) { const uint32_t to = next(1); store(to, size, load(a, size)); cycles_ += 8; } else cycles_ += 2; break;
        case 6: { const uint32_t v = load(a, size); store(a, size, get(reg, size)); set(reg, size, v); cycles_ += 6; break; }
        case 7: {
            const uint32_t v = load(a, size), x = sum(r, size, v, next(size));
            if (r != 7) store(a, size, x);
            cycles_ += (r == 7 ? 5 : 7) + size;
            break;
        }
        case 8: case 9: case 10: case 11: {
            static const uint8_t COST[2][4] = {{13, 11, 16, 19}, {16, 14, 24, 27}};
            times(op >> 3 & 3, size, size ? code16(r) : code16(r >> 1), load(a, size));
            cycles_ += COST[size][op >> 3 & 3];
            break;
        }
        case 12: case 13: store(a, size, bump(size, load(a, size), r ? uint32_t(r) : 8, op < 0x68)); cycles_ += 6; break;
        case 15: store(a, size, shift(r, size, load(a, size), 1)); cycles_ += 6; break;
        default: cycles_ += 2; break;
    }
}

// With memory that's to be written, jumped to, or have its bits looked at
void Tlcs900::target(uint32_t a, int first) {
    const int op = int(next()), r = op & 7;
    if (op >= 0x80) {
        cycles_ += 4;
        switch (op >> 4) {
            case 13: if (when(op & 15)) { pc = a & 0xFFFFFF; cycles_ += 3; } return;
            case 14: if (when(op & 15)) { push(pc, 2); pc = a & 0xFFFFFF; cycles_ += 8; } return;
            case 15: if (first == 0xB0 && when(op & 15)) { pc = pop(2) & 0xFFFFFF; cycles_ += 8; } return;
            default: break;
        }
        const uint32_t v = load(a, 0), b = 1u << r;
        const int what = (op >> 3) - 16;
        cycles_ += what < 4 || what == 9 ? 2 : 3;
        switch (what) {
            case 0: case 1: case 2: case 3: bit(what, 0, v, r); break;
            case 4: store(a, 0, sr & CF ? v | b : v & ~b); break;
            case 5: bit(5, 0, v, r); store(a, 0, v | b); break;
            case 6: store(a, 0, v & ~b); break;
            case 7: store(a, 0, v | b); break;
            case 8: store(a, 0, v ^ b); break;
            default: bit(5, 0, v, r); break;
        }
        return;
    }
    switch (op) {
        case 0x00: store(a, 0, next()); cycles_ += 5; return;
        case 0x02: store(a, 1, next(1)); cycles_ += 6; return;
        case 0x04: store(a, 0, pop(0)); cycles_ += 7; return;
        case 0x06: store(a, 1, pop(1)); cycles_ += 7; return;
        case 0x14: case 0x16: { const int size = op >> 1 & 1; const uint32_t from = next(1); store(a, size, load(from, size)); cycles_ += 8; return; }
        case 0x28: case 0x29: case 0x2A: case 0x2B: bit(op & 3, 0, load(a, 0), int(get(0xE0, 0))); cycles_ += 6; return;
        case 0x2C: { const uint32_t b = 1u << (get(0xE0, 0) & 7), v = load(a, 0); store(a, 0, sr & CF ? v | b : v & ~b); cycles_ += 7; return; }
        default: break;
    }
    switch (op >> 3) {
        case 4: set(code16(r), 1, a); cycles_ += 4; break;
        case 6: set(code16(r), 2, a); cycles_ += 4; break;
        case 8: store(a, 0, get(code8(r), 0)); cycles_ += 4; break;
        case 10: store(a, 1, get(code16(r), 1)); cycles_ += 4; break;
        case 12: store(a, 2, get(code16(r), 2)); cycles_ += 6; break;
        default: cycles_ += 2; break;
    }
}

void Tlcs900::onRegister(uint8_t code, int size) {
    if (size == 3) { cycles_ += 2; return; }
    const int op = int(next()), r = op & 7;
    const uint8_t reg = codeOf(r, size);
    const uint32_t mine = get(code, size);
    static const uint8_t TIMES[2][2][4] = {{{12, 10, 15, 18}, {15, 13, 23, 26}}, {{11, 9, 15, 18}, {14, 12, 23, 26}}}; // by a number, and by a register
    if (op >= 0x80) {
        const int what = op >> 4 & 7;
        cycles_ += 2;
        if (!(op & 8)) {
            const uint32_t v = sum(what, size, get(reg, size), mine);
            if (what != 7) set(reg, size, v);
            if (size == 2 && (what == 2 || what == 3)) cycles_ += 5;
            return;
        }
        switch (what) {
            case 0: set(reg, size, mine); break;
            case 1: set(code, size, get(reg, size)); break;
            case 2: set(code, size, uint32_t(r)); if (size == 2) cycles_ += 2; break;
            case 3: if (size < 2) { const uint32_t v = get(reg, size); set(reg, size, mine); set(code, size, v); cycles_++; } break;
            case 4: { const uint32_t v = sum(r, size, mine, next(size)); if (r != 7) set(code, size, v); cycles_ += 1 << size; break; }
            case 5: sum(7, size, mine, uint32_t(r)); break;
            case 6: set(code, size, shift(r, size, mine, int(next()))); cycles_++; break;
            default: set(code, size, shift(r, size, mine, int(get(0xE0, 0)))); cycles_++; break;
        }
        return;
    }
    switch (op >> 3) {
        case 8: case 9: case 10: case 11: if (size < 2) { times(op >> 3 & 3, size, size ? code16(r) : code16(r >> 1), mine); cycles_ += TIMES[1][size][op >> 3 & 3]; } else cycles_ += 2; return;
        case 12: case 13: { // of words and longs these don't touch the flags
            const uint32_t by = r ? uint32_t(r) : 8;
            if (size) set(code, size, op < 0x68 ? mine + by : mine - by); else set(code, 0, bump(0, mine, by, op < 0x68));
            cycles_ += 2;
            return;
        }
        case 14: case 15: if (size < 2) set(code, size, when(op & 15)); cycles_ += 2; return;
        default: break;
    }
    cycles_ += 3;
    switch (op) {
        case 0x03: set(code, size, next(size)); cycles_ += size == 2 ? 3 : size; break;
        case 0x04: push(mine, size); cycles_ += size == 2 ? 3 : 1; break;
        case 0x05: set(code, size, pop(size)); cycles_ += size == 2 ? 3 : 2; break;
        case 0x06: if (size < 2) { set(code, size, ~mine); flags(0, HF | NF); cycles_--; } break;
        case 0x07: if (size < 2) { set(code, size, sum(2, size, 0, mine)); cycles_--; } break;
        case 0x08: case 0x09: case 0x0A: case 0x0B: if (size < 2) { const uint32_t by = next(size); times(op & 3, size, uint8_t(size ? code & ~3 : code & ~1), by); cycles_ += TIMES[0][size][op & 3] - 3; } break;
        case 0x0C: if (size == 2) { const int16_t by = int16_t(next(1)); push(mine, 2); set(code, 2, reg_[4][3]); reg_[4][3] += uint32_t(int32_t(by)); cycles_ += 5; } break;
        case 0x0D: if (size == 2) { reg_[4][3] = mine; const uint32_t v = pop(2); set(code, 2, v); cycles_ += 4; } break;
        case 0x0E: case 0x0F: if (size == 1) { // the first bit that's set, from below or above
            if (!mine) { flags(0, VF); break; }
            flags(VF, 0);
            set(0xE0, 0, uint32_t(op == 0x0E ? std::countr_zero(mine) : 31 - std::countl_zero(mine)));
        } break;
        case 0x10: if (!size) { // DAA
            const bool c = sr & CF, h = sr & HF, n = sr & NF;
            uint32_t by = 0;
            if (h || (mine & 15) > 9) by |= 6;
            if (c || mine > 0x99) by |= 0x60;
            const uint32_t v = (n ? mine - by : mine + by) & 0xFF;
            set(code, 0, v);
            flags(CF | VF | HF | ZF | SF, uint8_t((c || (n ? v > mine : v < mine) ? CF : 0) | (std::popcount(v) & 1 ? 0 : VF) | ((mine ^ by ^ v) & HF) | (v ? 0 : ZF) | (v & SF)));
            cycles_++;
        } break;
        case 0x12: if (size) set(code, size, mine & ALL[size - 1]); break;
        case 0x13: if (size) set(code, size, uint32_t(extend(mine, size - 1))); break;
        case 0x14: if (size && mine & 1) set(code, size, mine + 1); if (size) cycles_++; break;
        case 0x16: if (size == 1) { uint32_t v = 0; for (int i = 0; i < 16; i++) v |= (mine >> i & 1) << (15 - i); set(code, 1, v); } break;
        case 0x19: if (size == 1) { // MULA: adds a product to a long one, and steps back
            const uint32_t was = get(uint8_t(code & ~3), 2), more = uint32_t(int16_t(load(get(code16(2), 2), 1)) * int16_t(load(get(code16(3), 2), 1))), v = was + more;
            set(uint8_t(code & ~3), 2, v);
            set(code16(3), 2, get(code16(3), 2) - 2);
            flags(SF | ZF | VF, uint8_t((v ? 0 : ZF) | (v >> 24 & SF) | (((was ^ v) & (more ^ v)) >> 31 ? VF : 0)));
            cycles_ += 16;
        } break;
        case 0x1C: { const int8_t by = int8_t(next()); if (size < 2) { const uint32_t v = (mine - 1) & ALL[size]; set(code, size, v); cycles_++; if (v) { pc = (pc + uint32_t(int32_t(by))) & 0xFFFFFF; cycles_ += 2; } } break; }
        case 0x20: case 0x21: case 0x22: case 0x23: if (size < 2) bit(op & 3, size, mine, int(next())); break;
        case 0x24: case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: if (size < 2) {
            const int n = int(next()) & (size ? 15 : 7);
            const uint32_t b = 1u << n;
            if (op >= 0x33) bit(5, size, mine, n);
            if (op == 0x24) set(code, size, sr & CF ? mine | b : mine & ~b);
            else if (op == 0x30) set(code, size, mine & ~b);
            else if (op == 0x31 || op == 0x34) set(code, size, mine | b);
            else if (op == 0x32) set(code, size, mine ^ b);
            if (op == 0x34) cycles_++;
        } break;
        case 0x28: case 0x29: case 0x2A: case 0x2B: if (size < 2) bit(op & 3, size, mine, int(get(0xE0, 0))); break;
        case 0x2C: if (size < 2) { const uint32_t b = 1u << (get(0xE0, 0) & (size ? 15 : 7)); set(code, size, sr & CF ? mine | b : mine & ~b); } break;
        case 0x2E: case 0x2F: { // LDC: what the DMA has
            const int cr = int(next()), i = cr >> 2 & 3;
            const bool in = op == 0x2E;
            if (size == 2 && cr < 0x20) { uint32_t& x = cr < 0x10 ? dma[i].from : dma[i].to; if (in) x = mine; else set(code, 2, x); }
            else if (size == 1 && (cr & 0xF3) == 0x20) { if (in) dma[i].left = uint16_t(mine); else set(code, 1, dma[i].left); }
            else if (size == 1 && cr == 0x3C) { if (in) nest_ = uint16_t(mine); else set(code, 1, nest_); }
            else if (size == 0 && (cr & 0xF3) == 0x22) { if (in) dma[i].how = uint8_t(mine); else set(code, 0, dma[i].how); }
            else if (!in) set(code, size, 0);
            break;
        }
        case 0x38: case 0x39: case 0x3A: case 0x3C: case 0x3D: case 0x3E: if (size == 1) { // round and round a part of memory, of a power of two
            const uint32_t last = next(1), by = 1u << (op & 3);
            if (op < 0x3C) set(code, 1, (mine & last) == last ? mine - last : mine + by);
            else set(code, 1, mine & last ? mine - by : mine + last);
            cycles_ += op < 0x3C ? 2 : 1;
        } break;
        default: break;
    }
}

} // namespace gpem
