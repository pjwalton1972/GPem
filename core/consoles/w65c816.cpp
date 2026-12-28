// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "w65c816.h"

namespace {
enum { ORA, AND, EOR, ADC, STA, LDA, CMP, SBC, BIT };
enum { ASL, ROL, LSR, ROR, INC, DEC, TSB, TRB };
}

void W65C816::reset() {
    E = true;
    P = uint8_t((P | FM | FX | FI) & ~FD);
    D = 0; DBR = 0; PBR = 0;
    S = uint16_t(0x100 | (S & 0xFF));
    X &= 0xFF; Y &= 0xFF;
    stopped = waiting = false;
    nmiPending = false;
    bus->vectorPull = true;
    uint16_t lo = bus->read(0xFFFC);
    PC = uint16_t(lo | bus->read(0xFFFD) << 8);
    bus->vectorPull = false;
}

void W65C816::normalise() {
    if (E) { P |= FM | FX; S = uint16_t(0x100 | (S & 0xFF)); }
    if (P & FX) { X &= 0xFF; Y &= 0xFF; }
}

void W65C816::setP(uint8_t v) {
    P = v;
    if (E) P |= FM | FX;
    if (P & FX) { X &= 0xFF; Y &= 0xFF; }
}

// ------------------------------------------------------------------ addressing

W65C816::Ea W65C816::eaDpIdx(uint16_t idx) {
    uint8_t o = fetch();
    if (D & 0xFF) io();
    io();
    if (E && !(D & 0xFF)) return {uint32_t(D | ((o + idx) & 0xFF)), true};    // the 6502's page wrap
    return {uint32_t((D + o + idx) & 0xFFFF), true};
}

W65C816::Ea W65C816::eaAbsIdx(uint16_t idx, bool write) {
    uint16_t a = fetch16();
    uint32_t base = uint32_t(DBR) << 16 | a;
    uint32_t ea = (base + idx) & 0xFFFFFF;
    if (write || !x8() || ((base ^ ea) & 0xFF00)) io();
    return {ea, false};
}

uint16_t W65C816::dpPointer(uint32_t at) {
    uint16_t lo = rd(at);
    uint32_t hiAt = (E && !(D & 0xFF)) ? ((at & 0xFF00) | ((at + 1) & 0xFF)) : ((at + 1) & 0xFFFF);
    return uint16_t(lo | rd(hiAt) << 8);
}

W65C816::Ea W65C816::eaDpIndX() {
    uint8_t o = fetch();
    if (D & 0xFF) io();
    io();
    uint32_t at = (E && !(D & 0xFF)) ? uint32_t(D | ((o + X) & 0xFF)) : uint32_t((D + o + X) & 0xFFFF);
    return {uint32_t(DBR) << 16 | dpPointer(at), false};
}

W65C816::Ea W65C816::eaDpIndY(bool write) {
    uint8_t o = fetch();
    uint32_t at = dpBase(o);
    uint32_t base = uint32_t(DBR) << 16 | dpPointer(at);
    uint32_t ea = (base + Y) & 0xFFFFFF;
    if (write || !x8() || ((base ^ ea) & 0xFF00)) io();
    return {ea, false};
}

W65C816::Ea W65C816::eaDpIndLong(bool indexY) {
    uint8_t o = fetch();
    uint32_t at = dpBase(o);
    uint32_t a = rd(at);
    a |= uint32_t(rd((at + 1) & 0xFFFF)) << 8;
    a |= uint32_t(rd((at + 2) & 0xFFFF)) << 16;
    if (indexY) a = (a + Y) & 0xFFFFFF;
    return {a, false};
}

W65C816::Ea W65C816::eaSrIndY() {
    uint8_t o = fetch();
    io();
    uint32_t at = uint32_t((S + o) & 0xFFFF);
    uint16_t lo = rd(at);
    uint16_t ptr = uint16_t(lo | rd((at + 1) & 0xFFFF) << 8);
    io();
    return {((uint32_t(DBR) << 16 | ptr) + Y) & 0xFFFFFF, false};
}

// ------------------------------------------------------------------ ALU

void W65C816::adc(uint16_t v) {
    int c = P & FC;
    if (m8()) {
        int a = A & 0xFF, d = v & 0xFF, r;
        if (!(P & FD)) r = a + d + c;
        else {
            r = (a & 0x0F) + (d & 0x0F) + c;
            if (r > 0x09) r += 0x06;
            c = r > 0x0F;
            r = (a & 0xF0) + (d & 0xF0) + (c << 4) + (r & 0x0F);
        }
        bool v8 = ~(a ^ d) & (a ^ r) & 0x80;
        if ((P & FD) && r > 0x9F) r += 0x60;
        P = uint8_t((P & ~(FC | FV)) | (r > 0xFF ? FC : 0) | (v8 ? FV : 0));
        A = uint16_t((A & 0xFF00) | (r & 0xFF));
        setNZ8(uint8_t(r));
    } else {
        int a = A, d = v, r;
        if (!(P & FD)) r = a + d + c;
        else {
            r = (a & 0x000F) + (d & 0x000F) + c;
            if (r > 0x0009) r += 0x0006;
            c = r > 0x000F;
            r = (a & 0x00F0) + (d & 0x00F0) + (c << 4) + (r & 0x000F);
            if (r > 0x009F) r += 0x0060;
            c = r > 0x00FF;
            r = (a & 0x0F00) + (d & 0x0F00) + (c << 8) + (r & 0x00FF);
            if (r > 0x09FF) r += 0x0600;
            c = r > 0x0FFF;
            r = (a & 0xF000) + (d & 0xF000) + (c << 12) + (r & 0x0FFF);
        }
        bool v16 = ~(a ^ d) & (a ^ r) & 0x8000;
        if ((P & FD) && r > 0x9FFF) r += 0x6000;
        P = uint8_t((P & ~(FC | FV)) | (r > 0xFFFF ? FC : 0) | (v16 ? FV : 0));
        A = uint16_t(r);
        setNZ16(A);
    }
}

void W65C816::sbc(uint16_t v) {
    int c = P & FC;
    if (m8()) {
        int a = A & 0xFF, d = ~v & 0xFF, r;
        if (!(P & FD)) r = a + d + c;
        else {
            r = (a & 0x0F) + (d & 0x0F) + c;
            if (r <= 0x0F) r -= 0x06;
            c = r > 0x0F;
            r = (a & 0xF0) + (d & 0xF0) + (c << 4) + (r & 0x0F);
        }
        bool v8 = ~(a ^ d) & (a ^ r) & 0x80;
        if ((P & FD) && r <= 0xFF) r -= 0x60;
        P = uint8_t((P & ~(FC | FV)) | (r > 0xFF ? FC : 0) | (v8 ? FV : 0));
        A = uint16_t((A & 0xFF00) | (r & 0xFF));
        setNZ8(uint8_t(r));
    } else {
        int a = A, d = ~v & 0xFFFF, r;
        if (!(P & FD)) r = a + d + c;
        else {
            r = (a & 0x000F) + (d & 0x000F) + c;
            if (r <= 0x000F) r -= 0x0006;
            c = r > 0x000F;
            r = (a & 0x00F0) + (d & 0x00F0) + (c << 4) + (r & 0x000F);
            if (r <= 0x00FF) r -= 0x0060;
            c = r > 0x00FF;
            r = (a & 0x0F00) + (d & 0x0F00) + (c << 8) + (r & 0x00FF);
            if (r <= 0x0FFF) r -= 0x0600;
            c = r > 0x0FFF;
            r = (a & 0xF000) + (d & 0xF000) + (c << 12) + (r & 0x0FFF);
        }
        bool v16 = ~(a ^ d) & (a ^ r) & 0x8000;
        if ((P & FD) && r <= 0xFFFF) r -= 0x6000;
        P = uint8_t((P & ~(FC | FV)) | (r > 0xFFFF ? FC : 0) | (v16 ? FV : 0));
        A = uint16_t(r);
        setNZ16(A);
    }
}

void W65C816::cmp(uint16_t r, uint16_t v, bool w8) {
    if (w8) {
        int d = (r & 0xFF) - (v & 0xFF);
        P = uint8_t((P & ~FC) | (d >= 0 ? FC : 0));
        setNZ8(uint8_t(d));
    } else {
        int d = int(r) - int(v);
        P = uint8_t((P & ~FC) | (d >= 0 ? FC : 0));
        setNZ16(uint16_t(d));
    }
}

void W65C816::doM(int op, uint16_t v) {
    bool w8 = m8();
    switch (op) {
        case ORA: if (w8) { A = uint16_t((A & 0xFF00) | ((A | v) & 0xFF)); setNZ8(uint8_t(A)); } else { A |= v; setNZ16(A); } break;
        case AND: if (w8) { A = uint16_t((A & 0xFF00) | ((A & v) & 0xFF)); setNZ8(uint8_t(A)); } else { A &= v; setNZ16(A); } break;
        case EOR: if (w8) { A = uint16_t((A & 0xFF00) | ((A ^ v) & 0xFF)); setNZ8(uint8_t(A)); } else { A ^= v; setNZ16(A); } break;
        case ADC: adc(v); break;
        case LDA: if (w8) { A = uint16_t((A & 0xFF00) | (v & 0xFF)); setNZ8(uint8_t(v)); } else { A = v; setNZ16(A); } break;
        case CMP: cmp(A, v, w8); break;
        case SBC: sbc(v); break;
        case BIT:
            if (w8) {
                P = uint8_t((P & ~(FN | FV | FZ)) | (v & 0xC0) | ((A & v & 0xFF) ? 0 : FZ));
            } else {
                P = uint8_t((P & ~(FN | FV | FZ)) | ((v >> 8) & 0xC0) | ((A & v) ? 0 : FZ));
            }
            break;
    }
}

void W65C816::opM(int op, const Ea& e) {
    if (op == STA) {
        if (m8()) wr(e.a, uint8_t(A)); else wr16(e, A);
        return;
    }
    doM(op, m8() ? rd8(e) : rd16(e));
}

void W65C816::opMImm(int op) {
    uint16_t v = m8() ? fetch() : fetch16();
    if (op == BIT) {                                     // BIT #imm sets only Z
        if (m8()) P = uint8_t((P & ~FZ) | ((A & v & 0xFF) ? 0 : FZ));
        else P = uint8_t((P & ~FZ) | ((A & v) ? 0 : FZ));
        return;
    }
    doM(op, v);
}

uint16_t W65C816::rmwOp(int op, uint16_t v, bool w8) {
    uint16_t msb = w8 ? 0x80 : 0x8000, mask = w8 ? 0xFF : 0xFFFF;
    uint16_t r = v;
    switch (op) {
        case ASL: P = uint8_t((P & ~FC) | ((v & msb) ? FC : 0)); r = uint16_t((v << 1) & mask); break;
        case ROL: { bool c = P & FC; P = uint8_t((P & ~FC) | ((v & msb) ? FC : 0)); r = uint16_t(((v << 1) | (c ? 1 : 0)) & mask); break; }
        case LSR: P = uint8_t((P & ~FC) | (v & 1)); r = uint16_t((v & mask) >> 1); break;
        case ROR: { bool c = P & FC; P = uint8_t((P & ~FC) | (v & 1)); r = uint16_t(((v & mask) >> 1) | (c ? msb : 0)); break; }
        case INC: r = uint16_t((v + 1) & mask); break;
        case DEC: r = uint16_t((v - 1) & mask); break;
        case TSB: case TRB: {
            uint16_t a = A & mask;
            P = uint8_t((P & ~FZ) | ((a & v) ? 0 : FZ));
            return op == TSB ? uint16_t(v | a) : uint16_t(v & ~a & mask);
        }
    }
    if (w8) setNZ8(uint8_t(r)); else setNZ16(r);
    return r;
}

void W65C816::rmw(int op, const Ea& e) {
    if (m8()) {
        uint8_t v = rd8(e);
        io();
        wr(e.a, uint8_t(rmwOp(op, v, true)));
    } else {
        uint16_t v = rd16(e);
        io();
        uint16_t r = rmwOp(op, v, false);
        wr(next(e), uint8_t(r >> 8));                    // the high byte goes first
        wr(e.a, uint8_t(r));
    }
}

void W65C816::branch(bool take) {
    int8_t off = int8_t(fetch());
    if (!take) return;
    io();
    uint16_t to = uint16_t(PC + off);
    if (E && ((to ^ PC) & 0xFF00)) io();
    PC = to;
}

void W65C816::interrupt(uint16_t vecNative, uint16_t vecEmu, bool brk) {
    if (!E) push(PBR);
    push(uint8_t(PC >> 8));
    push(uint8_t(PC));
    push(E ? uint8_t(brk ? (P | 0x10) : (P & ~0x10)) : P);
    P = uint8_t((P | FI) & ~FD);
    PBR = 0;
    uint16_t v = E ? vecEmu : vecNative;
    bus->vectorPull = true;
    uint16_t lo = rd(v);
    PC = uint16_t(lo | rd(v + 1) << 8);
    bus->vectorPull = false;
}

// ------------------------------------------------------------------ main loop

int W65C816::step() {
    cyc = 0;
    if (stopped) return 1;
    if (nmiPending) {
        nmiPending = false;
        waiting = false;
        io(); io();
        interrupt(0xFFEA, 0xFFFA, false);
        return cyc;
    }
    if (irqLine) {
        waiting = false;                                 // WAI wakes up even with I set
        if (!(P & FI)) {
            io(); io();
            interrupt(0xFFEE, 0xFFFE, false);
            return cyc;
        }
    }
    if (waiting) return 1;
    execute(fetch());
    return cyc;
}

void W65C816::execute(uint8_t op) {
    // The eight accumulator operations share one layout of addressing modes.
    switch (op & 0x1F) {
        case 0x01: case 0x03: case 0x05: case 0x07: case 0x09: case 0x0D: case 0x0F:
        case 0x11: case 0x12: case 0x13: case 0x15: case 0x17: case 0x19: case 0x1D: case 0x1F: {
            if (op == 0x89) { opMImm(BIT); return; }
            int alu = op >> 5;
            bool write = alu == STA;
            Ea e{0, false};
            switch (op & 0x1F) {
                case 0x01: e = eaDpIndX(); break;
                case 0x03: e = eaSr(); break;
                case 0x05: e = eaDp(); break;
                case 0x07: e = eaDpIndLong(false); break;
                case 0x09: opMImm(alu); return;
                case 0x0D: e = eaAbs(); break;
                case 0x0F: e = eaLong(); break;
                case 0x11: e = eaDpIndY(write); break;
                case 0x12: e = eaDpInd(); break;
                case 0x13: e = eaSrIndY(); break;
                case 0x15: e = eaDpIdx(X); break;
                case 0x17: e = eaDpIndLong(true); break;
                case 0x19: e = eaAbsIdx(Y, write); break;
                case 0x1D: e = eaAbsIdx(X, write); break;
                default: e = eaLongX(); break;
            }
            opM(alu, e);
            return;
        }
        default: break;
    }
    auto ldReg = [&](uint16_t& r, const Ea& e) {
        if (x8()) { r = rd8(e); setNZ8(uint8_t(r)); } else { r = rd16(e); setNZ16(r); }
    };
    auto ldRegImm = [&](uint16_t& r) {
        if (x8()) { r = fetch(); setNZ8(uint8_t(r)); } else { r = fetch16(); setNZ16(r); }
    };
    auto stReg = [&](uint16_t r, const Ea& e) { if (x8()) wr(e.a, uint8_t(r)); else wr16(e, r); };
    auto stZ = [&](const Ea& e) { if (m8()) wr(e.a, 0); else wr16(e, 0); };
    auto cpReg = [&](uint16_t r, const Ea& e) { cmp(r, x8() ? rd8(e) : rd16(e), x8()); };
    auto cpRegImm = [&](uint16_t r) { uint16_t v = x8() ? fetch() : fetch16(); cmp(r, v, x8()); };
    auto bitM = [&](const Ea& e) { doM(BIT, m8() ? rd8(e) : rd16(e)); };
    auto accRmw = [&](int o) {
        io();
        if (m8()) A = uint16_t((A & 0xFF00) | rmwOp(o, A & 0xFF, true));
        else A = rmwOp(o, A, false);
    };
    auto pushReg = [&](uint16_t r, bool w8) { if (!w8) push(uint8_t(r >> 8)); push(uint8_t(r)); };
    auto pullReg = [&](bool w8) -> uint16_t { uint16_t lo = pull(); if (w8) return lo; return uint16_t(lo | pull() << 8); };
    auto transfer = [&](uint16_t& dst, uint16_t src, bool w8) {
        io();
        if (w8) { dst = uint16_t((dst & 0xFF00) | (src & 0xFF)); setNZ8(uint8_t(dst)); }
        else { dst = src; setNZ16(dst); }
    };
    auto incReg = [&](uint16_t& r, int d) {
        io();
        if (x8()) { r = uint16_t((r + d) & 0xFF); setNZ8(uint8_t(r)); }
        else { r = uint16_t(r + d); setNZ16(r); }
    };

    switch (op) {
        // ---- read-modify-write
        case 0x06: rmw(ASL, eaDp()); break;
        case 0x0E: rmw(ASL, eaAbs()); break;
        case 0x16: rmw(ASL, eaDpIdx(X)); break;
        case 0x1E: rmw(ASL, eaAbsIdx(X, true)); break;
        case 0x26: rmw(ROL, eaDp()); break;
        case 0x2E: rmw(ROL, eaAbs()); break;
        case 0x36: rmw(ROL, eaDpIdx(X)); break;
        case 0x3E: rmw(ROL, eaAbsIdx(X, true)); break;
        case 0x46: rmw(LSR, eaDp()); break;
        case 0x4E: rmw(LSR, eaAbs()); break;
        case 0x56: rmw(LSR, eaDpIdx(X)); break;
        case 0x5E: rmw(LSR, eaAbsIdx(X, true)); break;
        case 0x66: rmw(ROR, eaDp()); break;
        case 0x6E: rmw(ROR, eaAbs()); break;
        case 0x76: rmw(ROR, eaDpIdx(X)); break;
        case 0x7E: rmw(ROR, eaAbsIdx(X, true)); break;
        case 0xE6: rmw(INC, eaDp()); break;
        case 0xEE: rmw(INC, eaAbs()); break;
        case 0xF6: rmw(INC, eaDpIdx(X)); break;
        case 0xFE: rmw(INC, eaAbsIdx(X, true)); break;
        case 0xC6: rmw(DEC, eaDp()); break;
        case 0xCE: rmw(DEC, eaAbs()); break;
        case 0xD6: rmw(DEC, eaDpIdx(X)); break;
        case 0xDE: rmw(DEC, eaAbsIdx(X, true)); break;
        case 0x04: rmw(TSB, eaDp()); break;
        case 0x0C: rmw(TSB, eaAbs()); break;
        case 0x14: rmw(TRB, eaDp()); break;
        case 0x1C: rmw(TRB, eaAbs()); break;
        case 0x0A: accRmw(ASL); break;
        case 0x2A: accRmw(ROL); break;
        case 0x4A: accRmw(LSR); break;
        case 0x6A: accRmw(ROR); break;
        case 0x1A: accRmw(INC); break;
        case 0x3A: accRmw(DEC); break;

        // ---- index registers and stores
        case 0xA2: ldRegImm(X); break;
        case 0xA6: ldReg(X, eaDp()); break;
        case 0xAE: ldReg(X, eaAbs()); break;
        case 0xB6: ldReg(X, eaDpIdx(Y)); break;
        case 0xBE: ldReg(X, eaAbsIdx(Y, false)); break;
        case 0xA0: ldRegImm(Y); break;
        case 0xA4: ldReg(Y, eaDp()); break;
        case 0xAC: ldReg(Y, eaAbs()); break;
        case 0xB4: ldReg(Y, eaDpIdx(X)); break;
        case 0xBC: ldReg(Y, eaAbsIdx(X, false)); break;
        case 0x86: stReg(X, eaDp()); break;
        case 0x8E: stReg(X, eaAbs()); break;
        case 0x96: stReg(X, eaDpIdx(Y)); break;
        case 0x84: stReg(Y, eaDp()); break;
        case 0x8C: stReg(Y, eaAbs()); break;
        case 0x94: stReg(Y, eaDpIdx(X)); break;
        case 0x64: stZ(eaDp()); break;
        case 0x74: stZ(eaDpIdx(X)); break;
        case 0x9C: stZ(eaAbs()); break;
        case 0x9E: stZ(eaAbsIdx(X, true)); break;
        case 0xE0: cpRegImm(X); break;
        case 0xE4: cpReg(X, eaDp()); break;
        case 0xEC: cpReg(X, eaAbs()); break;
        case 0xC0: cpRegImm(Y); break;
        case 0xC4: cpReg(Y, eaDp()); break;
        case 0xCC: cpReg(Y, eaAbs()); break;
        case 0x24: bitM(eaDp()); break;
        case 0x2C: bitM(eaAbs()); break;
        case 0x34: bitM(eaDpIdx(X)); break;
        case 0x3C: bitM(eaAbsIdx(X, false)); break;

        // ---- jumps and calls
        case 0x4C: PC = fetch16(); break;
        case 0x5C: { uint16_t a = fetch16(); PBR = fetch(); PC = a; break; }
        case 0x6C: { uint16_t a = fetch16(); uint16_t lo = rd(a); PC = uint16_t(lo | rd(uint16_t(a + 1)) << 8); break; }
        case 0x7C: {
            uint16_t a = fetch16();
            io();
            uint16_t at = uint16_t(a + X);
            uint16_t lo = rd(uint32_t(PBR) << 16 | at);
            PC = uint16_t(lo | rd(uint32_t(PBR) << 16 | uint16_t(at + 1)) << 8);
            break;
        }
        case 0xDC: {
            uint16_t a = fetch16();
            uint16_t lo = rd(a);
            uint16_t hi = rd(uint16_t(a + 1));
            PBR = rd(uint16_t(a + 2));
            PC = uint16_t(lo | hi << 8);
            break;
        }
        case 0x20: {
            uint16_t a = fetch16();
            io();
            uint16_t ret = uint16_t(PC - 1);
            push(uint8_t(ret >> 8)); push(uint8_t(ret));
            PC = a;
            break;
        }
        case 0xFC: {
            uint16_t lo = fetch();
            uint16_t ret = PC;                           // pushed before the high byte is fetched
            pushN(uint8_t(ret >> 8)); pushN(uint8_t(ret));
            uint16_t a = uint16_t(lo | fetch() << 8);
            io();
            uint16_t at = uint16_t(a + X);
            uint16_t plo = rd(uint32_t(PBR) << 16 | at);
            PC = uint16_t(plo | rd(uint32_t(PBR) << 16 | uint16_t(at + 1)) << 8);
            fixStack();
            break;
        }
        case 0x22: {
            uint16_t a = fetch16();
            pushN(PBR);
            io();
            uint8_t bank = fetch();
            uint16_t ret = uint16_t(PC - 1);
            pushN(uint8_t(ret >> 8)); pushN(uint8_t(ret));
            PBR = bank; PC = a;
            fixStack();
            break;
        }
        case 0x60: { io(); io(); uint16_t lo = pull(); PC = uint16_t((lo | pull() << 8) + 1); io(); break; }
        case 0x6B: { io(); io(); uint16_t lo = pullN(); uint16_t hi = pullN(); PBR = pullN(); PC = uint16_t((lo | hi << 8) + 1); fixStack(); break; }
        case 0x40: {
            io(); io();
            setP(pull());
            uint16_t lo = pull();
            PC = uint16_t(lo | pull() << 8);
            if (!E) PBR = pull();
            break;
        }

        // ---- branches
        case 0x10: branch(!(P & FN)); break;
        case 0x30: branch(P & FN); break;
        case 0x50: branch(!(P & FV)); break;
        case 0x70: branch(P & FV); break;
        case 0x90: branch(!(P & FC)); break;
        case 0xB0: branch(P & FC); break;
        case 0xD0: branch(!(P & FZ)); break;
        case 0xF0: branch(P & FZ); break;
        case 0x80: branch(true); break;
        case 0x82: { uint16_t off = fetch16(); io(); PC = uint16_t(PC + off); break; }

        // ---- flags
        case 0x18: io(); P &= ~FC; break;
        case 0x38: io(); P |= FC; break;
        case 0x58: io(); P &= ~FI; break;
        case 0x78: io(); P |= FI; break;
        case 0xB8: io(); P &= ~FV; break;
        case 0xD8: io(); P &= ~FD; break;
        case 0xF8: io(); P |= FD; break;
        case 0xC2: { uint8_t v = fetch(); io(); setP(uint8_t(P & ~v)); break; }
        case 0xE2: { uint8_t v = fetch(); io(); setP(uint8_t(P | v)); break; }
        case 0xFB: {
            io();
            bool c = P & FC;
            P = uint8_t((P & ~FC) | (E ? FC : 0));
            E = c;
            if (E) { P |= FM | FX; X &= 0xFF; Y &= 0xFF; S = uint16_t(0x100 | (S & 0xFF)); }
            break;
        }

        // ---- transfers
        case 0xAA: transfer(X, A, x8()); break;
        case 0xA8: transfer(Y, A, x8()); break;
        case 0x8A: transfer(A, X, m8()); break;
        case 0x98: transfer(A, Y, m8()); break;
        case 0xBA: transfer(X, S, x8()); break;
        case 0x9A: io(); S = E ? uint16_t(0x100 | (X & 0xFF)) : X; break;
        case 0x9B: transfer(Y, X, x8()); break;
        case 0xBB: transfer(X, Y, x8()); break;
        case 0x5B: io(); D = A; setNZ16(D); break;
        case 0x7B: io(); A = D; setNZ16(A); break;
        case 0x1B: io(); S = E ? uint16_t(0x100 | (A & 0xFF)) : A; break;
        case 0x3B: io(); A = S; setNZ16(A); break;
        case 0xEB: io(); io(); A = uint16_t(A >> 8 | A << 8); setNZ8(uint8_t(A)); break;
        case 0xE8: incReg(X, 1); break;
        case 0xC8: incReg(Y, 1); break;
        case 0xCA: incReg(X, -1); break;
        case 0x88: incReg(Y, -1); break;

        // ---- stack
        case 0x48: io(); pushReg(A, m8()); break;
        case 0x68: { io(); io(); uint16_t v = pullReg(m8()); if (m8()) { A = uint16_t((A & 0xFF00) | v); setNZ8(uint8_t(v)); } else { A = v; setNZ16(A); } break; }
        case 0xDA: io(); pushReg(X, x8()); break;
        case 0xFA: { io(); io(); uint16_t v = pullReg(x8()); X = v; if (x8()) setNZ8(uint8_t(v)); else setNZ16(v); break; }
        case 0x5A: io(); pushReg(Y, x8()); break;
        case 0x7A: { io(); io(); uint16_t v = pullReg(x8()); Y = v; if (x8()) setNZ8(uint8_t(v)); else setNZ16(v); break; }
        case 0x08: io(); push(P); break;
        case 0x28: io(); io(); setP(pull()); break;
        case 0x8B: io(); push(DBR); break;
        case 0xAB: io(); io(); DBR = uint8_t(pullN()); setNZ8(DBR); fixStack(); break;
        case 0x4B: io(); push(PBR); break;
        case 0x0B: io(); pushN(uint8_t(D >> 8)); pushN(uint8_t(D)); fixStack(); break;
        case 0x2B: { io(); io(); uint16_t lo = pullN(); D = uint16_t(lo | pullN() << 8); setNZ16(D); fixStack(); break; }
        case 0xF4: { uint16_t v = fetch16(); pushN(uint8_t(v >> 8)); pushN(uint8_t(v)); fixStack(); break; }
        case 0xD4: {
            uint8_t o = fetch();
            uint32_t at = dpBase(o);
            uint16_t lo = rd(at);
            uint16_t v = uint16_t(lo | rd((at + 1) & 0xFFFF) << 8);
            pushN(uint8_t(v >> 8)); pushN(uint8_t(v));
            fixStack();
            break;
        }
        case 0x62: { uint16_t off = fetch16(); io(); uint16_t v = uint16_t(PC + off); pushN(uint8_t(v >> 8)); pushN(uint8_t(v)); fixStack(); break; }

        // ---- block moves: one byte each time round, until A runs out
        case 0x54: case 0x44: {
            uint8_t dst = fetch(), src = fetch();
            DBR = dst;
            uint8_t v = rd(uint32_t(src) << 16 | X);
            wr(uint32_t(dst) << 16 | Y, v);
            io(); io();
            int d = op == 0x54 ? 1 : -1;
            if (x8()) { X = uint16_t((X + d) & 0xFF); Y = uint16_t((Y + d) & 0xFF); }
            else { X = uint16_t(X + d); Y = uint16_t(Y + d); }
            A--;
            if (A != 0xFFFF) PC = uint16_t(PC - 3);
            break;
        }

        // ---- interrupts and the rest
        case 0x00: fetch(); interrupt(0xFFE6, 0xFFFE, true); break;
        case 0x02: fetch(); interrupt(0xFFE4, 0xFFF4, true); break;
        case 0x42: { uint8_t b = fetch(); bus->wdm(b); break; }
        case 0xCB: io(); io(); waiting = true; break;
        case 0xDB: io(); io(); stopped = true; break;
        case 0xEA: io(); break;
        default: io(); break;
    }
}
