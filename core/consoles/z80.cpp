// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "z80.h"

enum : uint8_t { FC = 0x01, FN = 0x02, FP = 0x04, FX = 0x08, FH = 0x10, FY = 0x20, FZ = 0x40, FS = 0x80 };

uint8_t Z80::sz53[256], Z80::sz53p[256], Z80::parity[256];
bool Z80::tablesReady = false;

void Z80::initTables() {
    for (int i = 0; i < 256; i++) {
        int p = 0;
        for (int b = 0; b < 8; b++) p ^= (i >> b) & 1;
        parity[i] = p ? 0 : FP;
        sz53[i] = (i & (FS | FY | FX)) | (i == 0 ? FZ : 0);
        sz53p[i] = sz53[i] | parity[i];
    }
    tablesReady = true;
}

// Base T-states for unprefixed opcodes (conditional branches: not-taken cost).
static const uint8_t cycMain[256] = {
    4,10, 7, 6, 4, 4, 7, 4, 4,11, 7, 6, 4, 4, 7, 4,
    8,10, 7, 6, 4, 4, 7, 4,12,11, 7, 6, 4, 4, 7, 4,
    7,10,16, 6, 4, 4, 7, 4, 7,11,16, 6, 4, 4, 7, 4,
    7,10,13, 6,11,11,10, 4, 7,11,13, 6, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    7, 7, 7, 7, 7, 7, 4, 7, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
    5,10,10,10,10,11, 7,11, 5,10,10, 0,10,17, 7,11,
    5,10,10,11,10,11, 7,11, 5, 4,10,11,10, 0, 7,11,
    5,10,10,19,10,11, 7,11, 5, 4,10, 4,10, 0, 7,11,
    5,10,10, 4,10,11, 7,11, 5, 6,10, 4,10, 0, 7,11,
};

Z80::Z80(Z80Bus* b) : bus(b) {
    if (!tablesReady) initTables();
    reset();
}

void Z80::reset() {
    PC = 0; I = 0; R = 0; im = 0;
    iff1 = iff2 = false; halted = false; eiDelay = false;
    A = F = 0xFF; SP = 0xFFFF;
    xm = 0;
}

int Z80::interrupt(uint8_t dataBus) {
    if (!iff1 || eiDelay) return 0;
    if (halted) { halted = false; PC++; }
    iff1 = iff2 = false;
    incR();
    int c;
    switch (im) {
        case 2: {
            push(PC);
            uint16_t vec = (uint16_t(I) << 8) | dataBus;
            PC = rd16(vec);
            c = 19;
            break;
        }
        default:            // IM 0 with an RST on the bus (0xFF == RST 38); IM 1
            push(PC);
            PC = (im == 0 && (dataBus & 0xC7) == 0xC7) ? uint16_t(dataBus & 0x38) : 0x0038;
            c = 13;
            break;
    }
    WZ = PC;
    t += c;
    return c;
}

int Z80::nmi() {
    if (halted) { halted = false; PC++; }
    iff2 = iff1; iff1 = false;
    incR();
    push(PC);
    PC = 0x0066;
    t += 11;
    return 11;
}

// ---------------------------------------------------------------- helpers

uint16_t Z80::addrHL() {
    if (xm == 0) return HL;
    int8_t d = (int8_t)fetch();
    WZ = uint16_t((xm == 1 ? IX : IY) + d);
    return WZ;
}

uint8_t Z80::getRegRaw(int r) {
    switch (r) {
        case 0: return BC >> 8; case 1: return BC & 0xFF;
        case 2: return DE >> 8; case 3: return DE & 0xFF;
        case 4: return HL >> 8; case 5: return HL & 0xFF;
        default: return A;
    }
}
void Z80::setRegRaw(int r, uint8_t v) {
    switch (r) {
        case 0: BC = (BC & 0x00FF) | (v << 8); break;
        case 1: BC = (BC & 0xFF00) | v; break;
        case 2: DE = (DE & 0x00FF) | (v << 8); break;
        case 3: DE = (DE & 0xFF00) | v; break;
        case 4: HL = (HL & 0x00FF) | (v << 8); break;
        case 5: HL = (HL & 0xFF00) | v; break;
        default: A = v; break;
    }
}
uint8_t Z80::getRegX(int r) {
    if (r == 4) return HLx() >> 8;
    if (r == 5) return HLx() & 0xFF;
    return getRegRaw(r);
}
void Z80::setRegX(int r, uint8_t v) {
    if (r == 4) { uint16_t& x = HLx(); x = (x & 0x00FF) | (v << 8); return; }
    if (r == 5) { uint16_t& x = HLx(); x = (x & 0xFF00) | v; return; }
    setRegRaw(r, v);
}
uint16_t Z80::getRP(int p) { switch (p) { case 0: return BC; case 1: return DE; case 2: return HLx(); default: return SP; } }
void Z80::setRP(int p, uint16_t v) { switch (p) { case 0: BC = v; break; case 1: DE = v; break; case 2: HLx() = v; break; default: SP = v; } }
uint16_t Z80::getRP2(int p) { return p == 3 ? uint16_t((A << 8) | F) : getRP(p); }
void Z80::setRP2(int p, uint16_t v) { if (p == 3) { A = v >> 8; F = v & 0xFF; } else setRP(p, v); }

bool Z80::cond(int y) {
    switch (y) {
        case 0: return !(F & FZ); case 1: return F & FZ;
        case 2: return !(F & FC); case 3: return F & FC;
        case 4: return !(F & FP); case 5: return F & FP;
        case 6: return !(F & FS); default: return F & FS;
    }
}

// ---------------------------------------------------------------- ALU

void Z80::alu(int op, uint8_t v) {
    switch (op) {
        case 0: case 1: {          // ADD / ADC
            int c = (op == 1) ? (F & FC) : 0;
            int r = A + v + c;
            F = sz53[r & 0xFF] | ((A ^ v ^ r) & FH) | (((A ^ ~v) & (A ^ r) & 0x80) ? FP : 0) | ((r >> 8) & FC);
            A = r;
            break;
        }
        case 2: case 3: case 7: {  // SUB / SBC / CP
            int c = (op == 3) ? (F & FC) : 0;
            int r = A - v - c;
            uint8_t f = FN | (r & FS) | ((r & 0xFF) ? 0 : FZ) | ((A ^ v ^ r) & FH) |
                        (((A ^ v) & (A ^ r) & 0x80) ? FP : 0) | ((r >> 8) & FC);
            if (op == 7) { F = f | (v & (FY | FX)); }
            else { A = r; F = f | (A & (FY | FX)); }
            break;
        }
        case 4: A &= v; F = sz53p[A] | FH; break;
        case 5: A ^= v; F = sz53p[A]; break;
        case 6: A |= v; F = sz53p[A]; break;
    }
}

uint8_t Z80::inc8(uint8_t v) {
    uint8_t r = v + 1;
    F = (F & FC) | sz53[r] | ((r & 0x0F) ? 0 : FH) | (r == 0x80 ? FP : 0);
    return r;
}
uint8_t Z80::dec8(uint8_t v) {
    uint8_t r = v - 1;
    F = (F & FC) | FN | sz53[r] | ((v & 0x0F) ? 0 : FH) | (v == 0x80 ? FP : 0);
    return r;
}
void Z80::add16(uint16_t& dst, uint16_t v) {
    uint32_t r = dst + v;
    WZ = dst + 1;
    F = (F & (FS | FZ | FP)) | ((r >> 8) & (FY | FX)) | (((dst ^ v ^ r) >> 8) & FH) | ((r >> 16) & FC);
    dst = r;
}
void Z80::adc16(uint16_t v) {
    uint32_t r = HL + v + (F & FC);
    WZ = HL + 1;
    F = ((r >> 8) & (FS | FY | FX)) | ((r & 0xFFFF) ? 0 : FZ) | (((HL ^ v ^ r) >> 8) & FH) |
        (((HL ^ ~v) & (HL ^ r) & 0x8000) ? FP : 0) | ((r >> 16) & FC);
    HL = r;
}
void Z80::sbc16(uint16_t v) {
    uint32_t r = HL - v - (F & FC);
    WZ = HL + 1;
    F = FN | ((r >> 8) & (FS | FY | FX)) | ((r & 0xFFFF) ? 0 : FZ) | (((HL ^ v ^ r) >> 8) & FH) |
        (((HL ^ v) & (HL ^ r) & 0x8000) ? FP : 0) | ((r >> 16) & FC);
    HL = r;
}
uint8_t Z80::rot(int op, uint8_t v) {
    uint8_t r, c;
    switch (op) {
        case 0: c = v >> 7; r = (v << 1) | c; break;                 // RLC
        case 1: c = v & 1; r = (v >> 1) | (c << 7); break;           // RRC
        case 2: c = v >> 7; r = (v << 1) | (F & FC); break;          // RL
        case 3: c = v & 1; r = (v >> 1) | ((F & FC) << 7); break;    // RR
        case 4: c = v >> 7; r = v << 1; break;                       // SLA
        case 5: c = v & 1; r = (v >> 1) | (v & 0x80); break;         // SRA
        case 6: c = v >> 7; r = (v << 1) | 1; break;                 // SLL (undocumented)
        default: c = v & 1; r = v >> 1; break;                       // SRL
    }
    F = sz53p[r] | c;
    return r;
}
void Z80::bit(int n, uint8_t v, uint8_t xy) {
    uint8_t m = v & (1 << n);
    F = (F & FC) | FH | (xy & (FY | FX)) | (m ? 0 : (FZ | FP)) | (m & FS);
}
void Z80::daa() {
    uint8_t add = 0, carry = F & FC;
    if ((F & FH) || (A & 0x0F) > 9) add = 6;
    if (carry || A > 0x99) { add |= 0x60; carry = FC; }
    uint8_t h;
    if (F & FN) { h = ((F & FH) && (A & 0x0F) < 6) ? FH : 0; A -= add; }
    else { h = ((A & 0x0F) > 9) ? FH : 0; A += add; }
    F = (F & FN) | sz53p[A] | h | carry;
}

// ---------------------------------------------------------------- execution

int Z80::step() {
    if (halted) { incR(); t += 4; eiDelay = false; return 4; }
    eiDelay = false;
    xm = 0;
    int c = 0;
    uint8_t op = bus->fetchOpcode(PC++); incR();
    while (op == 0xDD || op == 0xFD) {
        xm = (op == 0xDD) ? 1 : 2;
        c += 4;
        op = fetch(); incR();
    }
    if (op == 0xED) { xm = 0; c += execED(); }
    else if (op == 0xCB) c += execCB();
    else c += execMain(op);
    t += c;
    return c;
}

int Z80::execMain(uint8_t op) {
    extra = 0;
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    switch (x) {
    case 0:
        switch (z) {
        case 0:
            switch (y) {
                case 0: break;
                case 1: { uint8_t ta = A, tf = F; A = A_; F = F_; A_ = ta; F_ = tf; break; }
                case 2: { int8_t d = fetch(); uint8_t b = (BC >> 8) - 1; BC = (BC & 0xFF) | (b << 8);
                          if (b) { PC += d; WZ = PC; extra = 5; } break; }
                case 3: { int8_t d = fetch(); PC += d; WZ = PC; break; }
                default: { int8_t d = fetch(); if (cond(y - 4)) { PC += d; WZ = PC; extra = 5; } break; }
            }
            break;
        case 1:
            if (!q) setRP(p, fetch16());
            else add16(HLx(), getRP(p));
            break;
        case 2:
            switch (y) {
                case 0: wr(BC, A); WZ = ((BC + 1) & 0xFF) | (A << 8); break;
                case 1: A = rd(BC); WZ = BC + 1; break;
                case 2: wr(DE, A); WZ = ((DE + 1) & 0xFF) | (A << 8); break;
                case 3: A = rd(DE); WZ = DE + 1; break;
                case 4: { uint16_t a = fetch16(); wr16(a, HLx()); WZ = a + 1; break; }
                case 5: { uint16_t a = fetch16(); HLx() = rd16(a); WZ = a + 1; break; }
                case 6: { uint16_t a = fetch16(); wr(a, A); WZ = ((a + 1) & 0xFF) | (A << 8); break; }
                case 7: { uint16_t a = fetch16(); A = rd(a); WZ = a + 1; break; }
            }
            break;
        case 3:
            setRP(p, getRP(p) + (q ? -1 : 1));
            break;
        case 4: case 5:
            if (y == 6) {
                uint16_t a = addrHL(); if (xm) extra = 8;
                uint8_t v = rd(a);
                wr(a, z == 4 ? inc8(v) : dec8(v));
            } else {
                uint8_t v = getRegX(y);
                setRegX(y, z == 4 ? inc8(v) : dec8(v));
            }
            break;
        case 6:
            if (y == 6) { uint16_t a = addrHL(); if (xm) extra = 5; wr(a, fetch()); }
            else setRegX(y, fetch());
            break;
        case 7:
            switch (y) {
                case 0: A = (A << 1) | (A >> 7); F = (F & (FS | FZ | FP)) | (A & (FY | FX | FC)); break;
                case 1: { uint8_t c = A & 1; A = (A >> 1) | (c << 7); F = (F & (FS | FZ | FP)) | (A & (FY | FX)) | c; break; }
                case 2: { uint8_t c = A >> 7; A = (A << 1) | (F & FC); F = (F & (FS | FZ | FP)) | (A & (FY | FX)) | c; break; }
                case 3: { uint8_t c = A & 1; A = (A >> 1) | ((F & FC) << 7); F = (F & (FS | FZ | FP)) | (A & (FY | FX)) | c; break; }
                case 4: daa(); break;
                case 5: A = ~A; F = (F & (FS | FZ | FP | FC)) | FH | FN | (A & (FY | FX)); break;
                case 6: F = (F & (FS | FZ | FP)) | FC | (A & (FY | FX)); break;
                case 7: F = ((F & (FS | FZ | FP)) | ((F & FC) ? FH : FC) | (A & (FY | FX))); break;
            }
            break;
        }
        break;
    case 1:
        if (op == 0x76) { halted = true; PC--; }
        else if (z == 6) { uint16_t a = addrHL(); if (xm) extra = 8; setRegRaw(y, rd(a)); }
        else if (y == 6) { uint16_t a = addrHL(); if (xm) extra = 8; wr(a, getRegRaw(z)); }
        else setRegX(y, getRegX(z));
        break;
    case 2:
        if (z == 6) { uint16_t a = addrHL(); if (xm) extra = 8; alu(y, rd(a)); }
        else alu(y, getRegX(z));
        break;
    case 3:
        switch (z) {
        case 0: if (cond(y)) { PC = pop(); WZ = PC; extra = 6; } break;
        case 1:
            if (!q) setRP2(p, pop());
            else switch (p) {
                case 0: PC = pop(); WZ = PC; break;
                case 1: { uint16_t t1 = BC; BC = BC_; BC_ = t1; t1 = DE; DE = DE_; DE_ = t1; t1 = HL; HL = HL_; HL_ = t1; break; }
                case 2: PC = HLx(); break;
                case 3: SP = HLx(); break;
            }
            break;
        case 2: { uint16_t a = fetch16(); WZ = a; if (cond(y)) PC = a; break; }
        case 3:
            switch (y) {
                case 0: PC = fetch16(); WZ = PC; break;
                case 2: { uint8_t n = fetch(); out((A << 8) | n, A); WZ = ((n + 1) & 0xFF) | (A << 8); break; }
                case 3: { uint16_t port = (A << 8) | fetch(); A = in(port); WZ = port + 1; break; }
                case 4: { uint16_t v = rd16(SP); wr16(SP, HLx()); HLx() = v; WZ = v; break; }
                case 5: { uint16_t t1 = DE; DE = HL; HL = t1; break; }
                case 6: iff1 = iff2 = false; break;
                case 7: iff1 = iff2 = true; eiDelay = true; break;
            }
            break;
        case 4: { uint16_t a = fetch16(); WZ = a; if (cond(y)) { push(PC); PC = a; extra = 7; } break; }
        case 5:
            if (!q) push(getRP2(p));
            else { uint16_t a = fetch16(); WZ = a; push(PC); PC = a; }   // CALL nn (p==0)
            break;
        case 6: alu(y, fetch()); break;
        case 7: push(PC); PC = y * 8; WZ = PC; break;
        }
        break;
    }
    return cycMain[op] + extra;
}

int Z80::execCB() {
    uint16_t a = 0;
    uint8_t op;
    if (xm) {
        a = addrHL();      // displacement comes before the opcode
        op = fetch();      // not an M1 cycle: R not incremented
    } else {
        op = fetch(); incR();
    }
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7;
    if (xm) {
        uint8_t v = rd(a);
        if (x == 1) { bit(y, v, WZ >> 8); return 16; }
        uint8_t r;
        if (x == 0) r = rot(y, v);
        else if (x == 2) r = v & ~(1 << y);
        else r = v | (1 << y);
        wr(a, r);
        if (z != 6) setRegRaw(z, r);    // undocumented copy to register
        return 19;
    }
    if (z == 6) {
        uint8_t v = rd(HL);
        if (x == 1) { bit(y, v, WZ >> 8); return 12; }
        uint8_t r = (x == 0) ? rot(y, v) : (x == 2 ? (v & ~(1 << y)) : (v | (1 << y)));
        wr(HL, r);
        return 15;
    }
    uint8_t v = getRegRaw(z);
    if (x == 1) { bit(y, v, v); return 8; }
    uint8_t r = (x == 0) ? rot(y, v) : (x == 2 ? (v & ~(1 << y)) : (v | (1 << y)));
    setRegRaw(z, r);
    return 8;
}

int Z80::execED() {
    uint8_t op = fetch(); incR();
    int x = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    if (x == 1) {
        switch (z) {
        case 0: { uint8_t v = in(BC); WZ = BC + 1; if (y != 6) setRegRaw(y, v); F = (F & FC) | sz53p[v]; return 12; }
        case 1: out(BC, y == 6 ? 0 : getRegRaw(y)); WZ = BC + 1; return 12;
        case 2: if (!q) sbc16(p == 2 ? HL : getRP(p)); else adc16(p == 2 ? HL : getRP(p)); return 15;
        case 3: {
            uint16_t a = fetch16(); WZ = a + 1;
            if (!q) wr16(a, getRP(p)); else setRP(p, rd16(a));
            return 20;
        }
        case 4: { uint8_t v = A; A = 0; alu(2, v); return 8; }
        case 5: iff1 = iff2; PC = pop(); WZ = PC; if (y == 1) bus->reti(); return 14;
        case 6: { static const uint8_t ims[8] = {0, 0, 1, 2, 0, 0, 1, 2}; im = ims[y]; return 8; }
        case 7:
            switch (y) {
                case 0: I = A; return 9;
                case 1: R = A; return 9;
                case 2: A = I; F = (F & FC) | sz53[A] | (iff2 ? FP : 0); return 9;
                case 3: A = R; F = (F & FC) | sz53[A] | (iff2 ? FP : 0); return 9;
                case 4: { uint8_t v = rd(HL); wr(HL, (A << 4) | (v >> 4)); A = (A & 0xF0) | (v & 0x0F); F = (F & FC) | sz53p[A]; WZ = HL + 1; return 18; }
                case 5: { uint8_t v = rd(HL); wr(HL, (v << 4) | (A & 0x0F)); A = (A & 0xF0) | (v >> 4); F = (F & FC) | sz53p[A]; WZ = HL + 1; return 18; }
                default: return 8;
            }
        }
    }
    if (x == 2 && z <= 3 && y >= 4) {
        bool dec = y & 1, rep = y >= 6;
        int step = dec ? -1 : 1;
        switch (z) {
        case 0: { // LDI/LDD/LDIR/LDDR
            uint8_t v = rd(HL); wr(DE, v);
            HL += step; DE += step; BC--;
            uint8_t n = v + A;
            F = (F & (FS | FZ | FC)) | (BC ? FP : 0) | (n & FX) | ((n & 0x02) ? FY : 0);
            if (rep && BC) { PC -= 2; WZ = PC + 1; return 21; }
            return 16;
        }
        case 1: { // CPI/CPD/CPIR/CPDR
            uint8_t v = rd(HL); uint8_t r = A - v;
            HL += step; BC--; WZ += step;
            uint8_t h = (A ^ v ^ r) & FH;
            F = (F & FC) | FN | (BC ? FP : 0) | h | (r ? 0 : FZ) | (r & FS);
            uint8_t n = r - (h ? 1 : 0);
            F |= (n & FX) | ((n & 0x02) ? FY : 0);
            if (rep && BC && r) { PC -= 2; WZ = PC + 1; return 21; }
            return 16;
        }
        case 2: { // INI/IND/INIR/INDR
            uint8_t v = in(BC);
            WZ = BC + step;
            wr(HL, v); HL += step;
            uint8_t b = (BC >> 8) - 1; BC = (BC & 0xFF) | (b << 8);
            unsigned k = v + (((BC & 0xFF) + step) & 0xFF);
            F = sz53[b] | ((v & 0x80) ? FN : 0) | (k > 255 ? (FH | FC) : 0) | parity[((k & 7) ^ b) & 0xFF];
            if (rep && b) { PC -= 2; return 21; }
            return 16;
        }
        case 3: { // OUTI/OUTD/OTIR/OTDR
            uint8_t v = rd(HL);
            uint8_t b = (BC >> 8) - 1; BC = (BC & 0xFF) | (b << 8);
            WZ = BC + step;
            out(BC, v); HL += step;
            unsigned k = v + (HL & 0xFF);
            F = sz53[b] | ((v & 0x80) ? FN : 0) | (k > 255 ? (FH | FC) : 0) | parity[((k & 7) ^ b) & 0xFF];
            if (rep && b) { PC -= 2; return 21; }
            return 16;
        }
        }
    }
    return 8;   // undefined ED opcodes act as 2-byte NOPs
}
