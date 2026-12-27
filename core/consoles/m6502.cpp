// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "m6502.h"

void M6502::reset() {
    A = X = Y = 0;
    S = 0xFD;
    P = FU | FI;
    cycles = 0;
    PC = bus->read(0xFFFC) | (bus->read(0xFFFD) << 8);
    irqLine = false;
    nmiPending = false;
    jammed = false;
    takeIrq = takeNmi = false;
    irqSeen = nmiSeen = irqPoll = nmiPoll = false;
}

// 7-cycle interrupt sequence (BRK, IRQ, NMI). An NMI arriving before the
// vector is fetched hijacks a BRK or IRQ.
void M6502::interrupt(bool brk, bool nmiSource) {
    if (brk) fetch(); else { dummyPC(); dummyPC(); }
    push(PC >> 8);
    push(PC & 0xFF);
    bool nmiNow = nmiSource || (exact ? nmiSeen : nmiPending);
    uint8_t flags = (P | FU) & ~FB;
    if (brk) flags |= FB;
    push(flags);
    P |= FI;
    if (cmos) P &= ~FD;
    if (nmiNow) nmiPending = false;
    uint16_t vec = nmiNow ? 0xFFFA : 0xFFFE;
    uint16_t lo = rd(vec);
    PC = lo | (rd(vec + 1) << 8);
}

void M6502::adc(uint8_t v) {
    int c = P & FC;
    if (P & FD && decimal) {
        int al = (A & 0x0F) + (v & 0x0F) + c;
        if (al > 9) al = ((al + 6) & 0x0F) + 0x10;
        int a = (A & 0xF0) + (v & 0xF0) + al;
        uint8_t bin = A + v + c;
        P &= ~(FN | FV | FZ | FC);
        if (!bin) P |= FZ;
        if (a & 0x80) P |= FN;
        if (~(A ^ v) & (A ^ a) & 0x80) P |= FV;
        if (a >= 0xA0) a += 0x60;
        if (a >= 0x100) P |= FC;
        A = a & 0xFF;
    } else {
        int r = A + v + c;
        P &= ~(FV | FC);
        if (~(A ^ v) & (A ^ r) & 0x80) P |= FV;
        if (r > 0xFF) P |= FC;
        A = r & 0xFF;
        setNZ(A);
    }
}

void M6502::sbc(uint8_t v) {
    int c = P & FC;
    int r = A - v - (1 - c);
    uint8_t res = r & 0xFF;
    P &= ~(FV | FC);
    if ((A ^ v) & (A ^ res) & 0x80) P |= FV;
    if (r >= 0) P |= FC;
    if (P & FD && decimal) {
        int al = (A & 0x0F) - (v & 0x0F) + c - 1;
        if (al < 0) al = ((al - 6) & 0x0F) - 0x10;
        int a = (A & 0xF0) - (v & 0xF0) + al;
        if (a < 0) a -= 0x60;
        setNZ(res);
        A = a & 0xFF;
    } else {
        A = res;
        setNZ(A);
    }
}

void M6502::cmp(uint8_t r, uint8_t v) {
    uint8_t d = r - v;
    P = (P & ~FC) | (r >= v ? FC : 0);
    setNZ(d);
}

uint8_t M6502::asl(uint8_t v) { P = (P & ~FC) | (v >> 7); v <<= 1; setNZ(v); return v; }
uint8_t M6502::lsr(uint8_t v) { P = (P & ~FC) | (v & 1); v >>= 1; setNZ(v); return v; }
uint8_t M6502::rol(uint8_t v) { uint8_t c = P & FC; P = (P & ~FC) | (v >> 7); v = (v << 1) | c; setNZ(v); return v; }
uint8_t M6502::ror(uint8_t v) { uint8_t c = P & FC; P = (P & ~FC) | (v & 1); v = (v >> 1) | (c << 7); setNZ(v); return v; }

void M6502::branch(bool cond) {
    int8_t d = (int8_t)fetch();
    if (!cond) return;
    // A taken branch that stays in the page doesn't sample interrupts in its
    // last cycle.
    bool ip = irqPoll, np = nmiPoll;
    dummyPC();
    uint16_t n = PC + d;
    if ((n ^ PC) & 0xFF00) {
        rd((PC & 0xFF00) | (n & 0xFF));
        irqPoll |= ip; nmiPoll |= np; // seen the first time is enough
    } else {
        irqPoll = ip; nmiPoll = np;
    }
    PC = n;
}

void M6502::shStore(uint16_t base, uint8_t idx, uint8_t val) {
    uint16_t a = base + idx;
    waited = false;
    rd((base & 0xFF00) | (a & 0xFF));
    uint8_t v = waited ? val : val & ((base >> 8) + 1); // kept waiting, it forgets the address
    if ((a ^ base) & 0xFF00) a = (a & 0xFF) | (v << 8);
    wr(a, v);
}

// Read-modify-write operations, including the undocumented combinations.
uint8_t M6502::rmwOp(int op, uint8_t v) {
    int aaa = op >> 5;
    if ((op & 3) == 2) {
        switch (aaa) {
            case 0: return asl(v);
            case 1: return rol(v);
            case 2: return lsr(v);
            case 3: return ror(v);
            case 6: v--; setNZ(v); return v;
            default: v++; setNZ(v); return v;
        }
    }
    switch (aaa) {
        case 0: v = asl(v); A |= v; setNZ(A); return v;      // SLO
        case 1: v = rol(v); A &= v; setNZ(A); return v;      // RLA
        case 2: v = lsr(v); A ^= v; setNZ(A); return v;      // SRE
        case 3: v = ror(v); adc(v); return v;                // RRA
        case 6: v--; cmp(A, v); return v;                    // DCP
        default: v++; sbc(v); return v;                      // ISC
    }
}

int M6502::step() {
    cycles = 0;
    if (!exact) {
        takeNmi = nmiPending;
        takeIrq = irqLine && !(P & FI);
    }
    if (takeNmi || (takeIrq && !(P & FI)) || (takeIrq && exact)) {
        bool nmiSrc = takeNmi;
        if (nmiSrc) nmiPending = false;
        takeNmi = takeIrq = false;
        jammed = false;
        interrupt(false, nmiSrc);
        // The first instruction of a handler always runs before another
        // interrupt is taken.
        takeNmi = takeIrq = false;
        return cycles;
    }
    if (jammed) {
        rd(0xFFFF);
        takeNmi = takeIrq = false;
        return cycles;
    }

    uint8_t op = fetch();
    int cc = op & 3, aaa = op >> 5, mode = (op >> 2) & 7;
    if (cmos && cmosStep(op)) {
        takeNmi = nmiPoll;
        takeIrq = irqPoll;
        return cycles;
    }

    // Effective address for the column-encoded modes.
    auto ea = [&](int m, bool yIndex, bool wrMode) -> uint16_t {
        switch (m) {
            case 0: return indx();
            case 1: return zp();
            case 2: return PC++;                         // immediate
            case 3: return abs_();
            case 4: return indy(wrMode);
            case 5: return zpi(yIndex ? Y : X);
            case 6: return absi(Y, wrMode);
            default: return absi(yIndex ? Y : X, wrMode);
        }
    };
    auto rmw = [&](uint16_t a) {
        uint8_t v = rd(a);
        wr(a, v);                                         // the 6502 writes the old value back first
        wr(a, rmwOp(op, v));
    };

    switch (op) {
    // ---------------------------------------------------- control
    case 0x00: interrupt(true, false); break;                                       // BRK
    case 0x20: {                                                                    // JSR
        uint16_t lo = fetch();
        rd(0x100 | S);
        push(PC >> 8); push(PC & 0xFF);
        PC = lo | (fetch() << 8);
        break;
    }
    case 0x40: dummyPC(); rd(0x100 | S);                                            // RTI
               P = (pop() & ~FB) | FU; PC = pop(); PC |= pop() << 8; break;
    case 0x60: dummyPC(); rd(0x100 | S);                                            // RTS
               PC = pop(); PC |= pop() << 8; rd(PC); PC++; break;
    case 0x08: dummyPC(); push(P | FB | FU); break;                                  // PHP
    case 0x48: dummyPC(); push(A); break;                                           // PHA
    case 0x28: dummyPC(); rd(0x100 | S); P = (pop() & ~FB) | FU; break;              // PLP
    case 0x68: dummyPC(); rd(0x100 | S); A = pop(); setNZ(A); break;                 // PLA
    case 0x4C: PC = abs_(); break;                                                  // JMP abs
    case 0x6C: { uint16_t a = abs_(); uint16_t lo = rd(a);                          // JMP (ind) with page bug
                 PC = lo | (rd((a & 0xFF00) | ((a + 1) & 0xFF)) << 8); break; }
    case 0x10: branch(!(P & FN)); break;
    case 0x30: branch(P & FN); break;
    case 0x50: branch(!(P & FV)); break;
    case 0x70: branch(P & FV); break;
    case 0x90: branch(!(P & FC)); break;
    case 0xB0: branch(P & FC); break;
    case 0xD0: branch(!(P & FZ)); break;
    case 0xF0: branch(P & FZ); break;

    // ---------------------------------------------------- implied (2 cycles)
    case 0x18: dummyPC(); P &= ~FC; break;
    case 0x38: dummyPC(); P |= FC; break;
    case 0x58: dummyPC(); P &= ~FI; break;
    case 0x78: dummyPC(); P |= FI; break;
    case 0xB8: dummyPC(); P &= ~FV; break;
    case 0xD8: dummyPC(); P &= ~FD; break;
    case 0xF8: dummyPC(); P |= FD; break;
    case 0x88: dummyPC(); Y--; setNZ(Y); break;
    case 0xC8: dummyPC(); Y++; setNZ(Y); break;
    case 0xE8: dummyPC(); X++; setNZ(X); break;
    case 0xCA: dummyPC(); X--; setNZ(X); break;
    case 0x98: dummyPC(); A = Y; setNZ(A); break;
    case 0xA8: dummyPC(); Y = A; setNZ(Y); break;
    case 0x8A: dummyPC(); A = X; setNZ(A); break;
    case 0xAA: dummyPC(); X = A; setNZ(X); break;
    case 0x9A: dummyPC(); S = X; break;
    case 0xBA: dummyPC(); X = S; setNZ(X); break;
    case 0x0A: dummyPC(); A = asl(A); break;
    case 0x2A: dummyPC(); A = rol(A); break;
    case 0x4A: dummyPC(); A = lsr(A); break;
    case 0x6A: dummyPC(); A = ror(A); break;
    case 0xEA: case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: dummyPC(); break;

    // ---------------------------------------------------- X / Y loads, stores, compares, BIT
    case 0x24: case 0x2C: { uint8_t v = rd(ea(mode, false, false));                    // BIT
                 P = (P & ~(FN | FV | FZ)) | (v & (FN | FV)) | ((A & v) ? 0 : FZ); break; }
    case 0x84: case 0x8C: case 0x94: wr(ea(mode, false, true), Y); break;              // STY
    case 0x86: case 0x8E: case 0x96: wr(ea(mode, true, true), X); break;               // STX
    case 0xA0: case 0xA4: case 0xAC: case 0xB4: case 0xBC:                             // LDY
        Y = rd(mode == 0 ? PC++ : ea(mode, false, false)); setNZ(Y); break;
    case 0xA2: case 0xA6: case 0xAE: case 0xB6: case 0xBE:                             // LDX
        X = rd(mode == 0 ? PC++ : ea(mode, true, false)); setNZ(X); break;
    case 0xC0: case 0xC4: case 0xCC: cmp(Y, rd(mode == 0 ? PC++ : ea(mode, false, false))); break;
    case 0xE0: case 0xE4: case 0xEC: cmp(X, rd(mode == 0 ? PC++ : ea(mode, false, false))); break;

    // ---------------------------------------------------- undocumented NOPs that read
    case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: fetch(); break;            // NOP #imm
    case 0x04: case 0x44: case 0x64: case 0x0C:
    case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4:
    case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC:
        rd(ea(mode, false, false)); break;

    // ---------------------------------------------------- JAM
    case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52:
    case 0x62: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2:
        jammed = true; PC--; break;

    // ---------------------------------------------------- undocumented specials
    case 0x0B: case 0x2B: A &= fetch(); setNZ(A); P = (P & ~FC) | (A >> 7); break;   // ANC
    case 0x4B: A &= fetch(); A = lsr(A); break;                                        // ALR
    case 0x6B: {                                                                       // ARR
        A &= fetch();
        uint8_t c = P & FC;
        if (P & FD && decimal) {
            uint8_t t = A;
            A = (A >> 1) | (c << 7);
            setNZ(A);
            P = (P & ~FV) | (((t ^ A) & 0x40) ? FV : 0);
            if ((t & 0x0F) + (t & 1) > 5) A = (A & 0xF0) | ((A + 6) & 0x0F);
            if ((t & 0xF0) + (t & 0x10) > 0x50) { A += 0x60; P |= FC; } else P &= ~FC;
        } else {
            A = (A >> 1) | (c << 7);
            setNZ(A);
            P = (P & ~(FC | FV)) | ((A >> 6) & 1) | ((((A >> 6) ^ (A >> 5)) & 1) ? FV : 0);
        }
        break;
    }
    case 0x8B: A = (A | 0xEE) & X & fetch(); setNZ(A); break;                         // ANE
    case 0xAB: A = X = (A | (decimal ? 0xEE : 0xFF)) & fetch(); setNZ(A); break;                          // LXA
    case 0xCB: { uint8_t v = fetch(), ax = A & X; P = (P & ~FC) | (ax >= v ? FC : 0);  // SBX
                 X = ax - v; setNZ(X); break; }
    case 0xEB: sbc(fetch()); break;
    case 0x9C: { uint16_t b = abs_(); shStore(b, X, Y); break; }                       // SHY
    case 0x9E: { uint16_t b = abs_(); shStore(b, Y, X); break; }                       // SHX
    case 0x9F: { uint16_t b = abs_(); shStore(b, Y, A & X); break; }                   // SHA abs,Y
    case 0x9B: { uint16_t b = abs_(); S = A & X; shStore(b, Y, S); break; }            // TAS
    case 0x93: { uint8_t z = fetch(); uint16_t lo = rd(z);                             // SHA (zp),Y
                 uint16_t b = lo | (rd(uint8_t(z + 1)) << 8); shStore(b, Y, A & X); break; }
    case 0xBB: { uint8_t v = rd(absi(Y, false)) & S; A = X = S = v; setNZ(v); break; } // LAS

    default:
        if (cc == 1) {                                           // ORA AND EOR ADC STA LDA CMP SBC
            if (aaa == 4) { wr(ea(mode, false, true), A); break; }
            uint8_t v = rd(ea(mode, false, false));
            switch (aaa) {
                case 0: A |= v; setNZ(A); break;
                case 1: A &= v; setNZ(A); break;
                case 2: A ^= v; setNZ(A); break;
                case 3: adc(v); break;
                case 5: A = v; setNZ(A); break;
                case 6: cmp(A, v); break;
                default: sbc(v); break;
            }
            if (cmos && (aaa == 3 || aaa == 7) && (P & FD)) { setNZ(A); rd(PC); }   // 65C02: valid flags, one more cycle
        } else if (cc == 2) {                                    // ASL ROL LSR ROR DEC INC (memory)
            rmw(ea(mode, false, true));
        } else if (cc == 3) {
            if (aaa == 4) { wr(ea(mode, true, true), A & X); break; }                 // SAX
            if (aaa == 5) { uint8_t v = rd(ea(mode, true, false)); A = X = v; setNZ(v); break; }   // LAX
            rmw(ea(mode, false, true));                                                // SLO RLA SRE RRA DCP ISC
        }
        break;
    }
    takeNmi = nmiPoll;
    takeIrq = irqPoll;
    if (op == 0x00) takeNmi = takeIrq = false;    // as after any interrupt sequence
    return cycles;
}

// 65C02 instructions and the ones that behave differently from the NMOS 6502.
// Returns false for opcodes the shared NMOS code handles identically.
bool M6502::cmosStep(uint8_t op) {
    int mode = (op >> 2) & 7;
    auto bitFlags = [&](uint8_t v) { P = (P & ~(FN | FV | FZ)) | (v & (FN | FV)) | ((A & v) ? 0 : FZ); };
    switch (op) {
    case 0x80: branch(true); return true;                                          // BRA
    case 0x12: case 0x32: case 0x52: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2: {   // (zp)
        uint8_t z = fetch();
        uint16_t a = rd(z) | (rd(uint8_t(z + 1)) << 8);
        int aaa = op >> 5;
        if (aaa == 4) { wr(a, A); return true; }
        uint8_t v = rd(a);
        switch (aaa) {
            case 0: A |= v; setNZ(A); break;
            case 1: A &= v; setNZ(A); break;
            case 2: A ^= v; setNZ(A); break;
            case 3: adc(v); break;
            case 5: A = v; setNZ(A); break;
            case 6: cmp(A, v); break;
            default: sbc(v); break;
        }
        if ((aaa == 3 || aaa == 7) && (P & FD)) { setNZ(A); rd(PC); }
        return true;
    }
    case 0x89: { uint8_t v = fetch(); P = (P & ~FZ) | ((A & v) ? 0 : FZ); return true; }   // BIT #
    case 0x34: bitFlags(rd(zpi(X))); return true;                                  // BIT zp,X
    case 0x3C: bitFlags(rd(absi(X, false))); return true;                          // BIT abs,X
    case 0x04: case 0x0C: case 0x14: case 0x1C: {                                  // TSB / TRB
        uint16_t a = (op & 8) ? abs_() : zp();
        uint8_t v = rd(a);
        rd(a);
        P = (P & ~FZ) | ((A & v) ? 0 : FZ);
        wr(a, (op & 0x10) ? (v & ~A) : (v | A));
        return true;
    }
    case 0x1A: dummyPC(); A++; setNZ(A); return true;                              // INC A
    case 0x3A: dummyPC(); A--; setNZ(A); return true;                              // DEC A
    case 0x5A: dummyPC(); push(Y); return true;                                    // PHY
    case 0xDA: dummyPC(); push(X); return true;                                    // PHX
    case 0x7A: dummyPC(); rd(0x100 | S); Y = pop(); setNZ(Y); return true;          // PLY
    case 0xFA: dummyPC(); rd(0x100 | S); X = pop(); setNZ(X); return true;          // PLX
    case 0x64: wr(zp(), 0); return true;                                           // STZ
    case 0x74: wr(zpi(X), 0); return true;
    case 0x9C: wr(abs_(), 0); return true;
    case 0x9E: wr(absi(X, true), 0); return true;
    case 0x6C: {                                                                   // JMP (abs), no page bug
        uint16_t a = abs_();
        rd(PC - 1);
        uint16_t lo = rd(a);
        PC = lo | (rd(uint16_t(a + 1)) << 8);
        return true;
    }
    case 0x7C: {                                                                   // JMP (abs,X)
        uint16_t lo = fetch(), hi = fetch() << 8;
        rd(PC - 1);
        uint16_t a = (hi | lo) + X;
        uint16_t l = rd(a);
        PC = l | (rd(uint16_t(a + 1)) << 8);
        return true;
    }
    // Unused opcodes are NOPs of various lengths.
    case 0x02: case 0x22: case 0x42: case 0x62: case 0x82: case 0xC2: case 0xE2: fetch(); return true;
    case 0x44: rd(zp()); return true;
    case 0x54: case 0xD4: case 0xF4: rd(zpi(X)); return true;
    case 0x5C: fetch(); fetch(); for (int i = 0; i < 5; i++) rd(0xFF00 | (PC & 0xFF)); return true;
    case 0xDC: case 0xFC: rd(abs_()); return true;
    default: break;
    }
    if (rockwell && (op & 0x0F) == 0x07) {                                         // RMB / SMB (Rockwell)
        uint8_t z = fetch();
        uint8_t v = rd(z);
        rd(z);
        uint8_t bit = 1 << ((op >> 4) & 7);
        wr(z, (op & 0x80) ? (v | bit) : (v & ~bit));
        return true;
    }
    if (rockwell && (op & 0x0F) == 0x0F) {                                         // BBR / BBS (Rockwell)
        uint8_t z = fetch();
        uint8_t v = rd(z);
        rd(z);
        bool set = v & (1 << ((op >> 4) & 7));
        branch((op & 0x80) ? set : !set);
        return true;
    }
    if ((op & 3) == 3) return true;                                                // 1-cycle NOPs
    if ((op & 3) == 2 && (mode & 1) && op != 0x96 && op != 0xB6 && (op >> 5) != 4 && (op >> 5) != 5) {
        // Read-modify-write: a second read instead of the NMOS dummy write;
        // shifts on abs,X skip the extra cycle when no page is crossed.
        uint16_t a;
        switch (mode) {
            case 1: a = zp(); break;
            case 3: a = abs_(); break;
            case 5: a = zpi(X); break;
            default: a = absi(X, op == 0xDE || op == 0xFE); break;
        }
        uint8_t v = rd(a);
        rd(a);
        wr(a, rmwOp(op, v));
        return true;
    }
    return false;
}
