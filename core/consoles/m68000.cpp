// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "m68000.h"

namespace {
inline uint32_t maskOf(int size) { return size == 1 ? 0xFFu : size == 2 ? 0xFFFFu : 0xFFFFFFFFu; }
inline uint32_t msbOf(int size) { return size == 1 ? 0x80u : size == 2 ? 0x8000u : 0x80000000u; }
inline uint32_t sext(uint32_t v, int size) {
    return size == 1 ? uint32_t(int32_t(int8_t(v))) : size == 2 ? uint32_t(int32_t(int16_t(v))) : v;
}
}

void M68000::reset() {
    sr = 0x2700;
    stopped = false; halted = false;
    for (auto& r : d) r = 0;
    for (auto& r : a) r = 0;
    usp = 0;
    vbr = 0; sfc = dfc = 0; fcOverride = -1;
    bus->fc = 6;
    try {
        a[7] = bus->read16(0) << 16 | bus->read16(2);
        pc = uint32_t(bus->read16(4) << 16 | bus->read16(6));
    } catch (...) {}
    ssp = a[7];
}

void M68000::setSR(uint16_t v) {
    v &= 0xA71F;
    if ((v ^ sr) & S) {
        if (v & S) { usp = a[7]; a[7] = ssp; }
        else { ssp = a[7]; a[7] = usp; }
    }
    sr = v;
}

// ------------------------------------------------------------------ memory

uint16_t M68000::rd16(uint32_t addr) {
    if (addr & 1) {
        if (!m68020) throw AddrError{addr, false, false};
        uint16_t hi = rd8(addr);
        return uint16_t(hi << 8 | rd8(addr + 1));
    }
    cyc += m68008 ? 8 : 4;
    dataFc();
    uint16_t v = bus->read16(addr & 0xFFFFFF);
    checkBus(addr, false);
    return v;
}

uint32_t M68000::rd32(uint32_t addr) {
    if ((addr & 1) && !m68020) throw AddrError{addr, false, false};
    uint32_t hi = rd16(addr);
    return (hi << 16) | rd16(addr + 2);
}

void M68000::wr16(uint32_t addr, uint16_t v) {
    if (addr & 1) {
        if (!m68020) throw AddrError{addr, true, false};
        wr8(addr, uint8_t(v >> 8));
        wr8(addr + 1, uint8_t(v));
        return;
    }
    cyc += m68008 ? 8 : 4;
    dataFc();
    bus->write16(addr & 0xFFFFFF, v);
    checkBus(addr, true);
}

void M68000::wr32(uint32_t addr, uint32_t v) {
    if ((addr & 1) && !m68020) throw AddrError{addr, true, false};
    wr16(addr, uint16_t(v >> 16));
    wr16(addr + 2, uint16_t(v));
}

uint16_t M68000::fetch16() {
    if (pc & 1) throw AddrError{pc, false, true};
    cyc += m68008 ? 8 : 4;
    bus->fc = (sr & S) ? 6 : 2;
    uint16_t v = bus->read16(pc & 0xFFFFFF);
    if (bus->busError) { bus->busError = false; pc += 2; throw AddrError{pc - 2, false, true, 2}; }
    pc += 2;
    return v;
}

uint32_t M68000::fetch32() {
    uint32_t hi = fetch16();
    return (hi << 16) | fetch16();
}

// ------------------------------------------------------------------ addressing

M68000::Ea M68000::ea(int mode, int reg, int size) {
    Ea e{mode, reg, 0};
    switch (mode) {
        case 0: case 1: break;
        case 2: e.addr = a[reg]; break;
        case 3: e.addr = a[reg]; a[reg] += (reg == 7 && size == 1) ? 2 : size; break;
        case 4: a[reg] -= (reg == 7 && size == 1) ? 2 : size; e.addr = a[reg]; cyc += 2; break;
        case 5: e.addr = a[reg] + uint32_t(int32_t(int16_t(fetch16()))); break;
        case 6: {
            uint16_t ext = fetch16();
            if (m68020 && (ext & 0x100)) { e.addr = fullExtension(a[reg], ext, false); break; }
            e.addr = a[reg] + indexValue(ext) + uint32_t(int32_t(int8_t(ext)));
            cyc += 2;
            break;
        }
        case 7:
            switch (reg) {
                case 0: e.addr = uint32_t(int32_t(int16_t(fetch16()))); break;
                case 1: e.addr = fetch32(); break;
                case 2: { uint32_t base = pc; e.addr = base + uint32_t(int32_t(int16_t(fetch16()))); break; }
                case 3: {
                    uint32_t base = pc;
                    uint16_t ext = fetch16();
                    if (m68020 && (ext & 0x100)) { e.addr = fullExtension(base, ext, true); break; }
                    e.addr = base + indexValue(ext) + uint32_t(int32_t(int8_t(ext)));
                    cyc += 2;
                    break;
                }
                case 4:
                    e.addr = size == 4 ? fetch32() : (fetch16() & maskOf(size));   // the value itself
                    break;
                default: throw 0;
            }
            break;
    }
    return e;
}

// The index register of an extension word, sized and (68020) scaled.
uint32_t M68000::indexValue(uint16_t ext) {
    uint32_t idx = (ext & 0x8000) ? a[(ext >> 12) & 7] : d[(ext >> 12) & 7];
    if (!(ext & 0x0800)) idx = uint32_t(int32_t(int16_t(idx)));
    if (m68020) idx <<= (ext >> 9) & 3;
    return idx;
}

// 68020 full extension word: base and outer displacements, optional
// suppression of base and index, memory indirection before or after indexing.
uint32_t M68000::fullExtension(uint32_t base, uint16_t ext, bool pcBase) {
    (void)pcBase;
    if (ext & 0x80) base = 0;                                 // BS
    uint32_t idx = (ext & 0x40) ? 0 : indexValue(ext);        // IS
    uint32_t bd = 0;
    switch ((ext >> 4) & 3) {
        case 0: throw 0;
        case 1: break;
        case 2: bd = uint32_t(int32_t(int16_t(fetch16()))); break;
        case 3: bd = fetch32(); break;
    }
    int iis = ext & 7;
    if (iis == 0) return base + bd + idx;
    if ((ext & 0x40) && iis > 3) throw 0;
    if (iis == 4) throw 0;
    uint32_t od = 0;
    switch (iis & 3) {
        case 1: break;
        case 2: od = uint32_t(int32_t(int16_t(fetch16()))); break;
        case 3: od = fetch32(); break;
    }
    cyc += 4;
    if (!(iis & 4)) return rd32(base + bd + idx) + od;       // pre-indexed
    return rd32(base + bd) + idx + od;                        // post-indexed
}

uint32_t M68000::readEa(const Ea& e, int size) {
    switch (e.mode) {
        case 0: return d[e.reg] & maskOf(size);
        case 1: return a[e.reg] & maskOf(size);
        case 7: if (e.reg == 4) return e.addr; break;
    }
    if (size == 1) return rd8(e.addr);
    if (size == 2) return rd16(e.addr);
    return rd32(e.addr);
}

void M68000::writeEa(const Ea& e, int size, uint32_t v) {
    switch (e.mode) {
        case 0: d[e.reg] = (d[e.reg] & ~maskOf(size)) | (v & maskOf(size)); return;
        case 1: a[e.reg] = v; return;
    }
    if (size == 1) wr8(e.addr, uint8_t(v));
    else if (size == 2) wr16(e.addr, uint16_t(v));
    else wr32(e.addr, v);
}

// ------------------------------------------------------------------ flags

void M68000::nz(uint32_t v, int size) {
    v &= maskOf(size);
    flag(N, v & msbOf(size));
    flag(Z, v == 0);
}

bool M68000::cond(int c) const {
    bool n = sr & N, z = sr & Z, v = sr & V, cf = sr & C;
    switch (c) {
        case 0: return true;
        case 1: return false;
        case 2: return !cf && !z;
        case 3: return cf || z;
        case 4: return !cf;
        case 5: return cf;
        case 6: return !z;
        case 7: return z;
        case 8: return !v;
        case 9: return v;
        case 10: return !n;
        case 11: return n;
        case 12: return n == v;
        case 13: return n != v;
        case 14: return !z && n == v;
        default: return z || n != v;
    }
}

uint32_t M68000::add(uint32_t s, uint32_t dst, int size, bool withX, bool setX) {
    uint32_t m = maskOf(size), msb = msbOf(size);
    s &= m; dst &= m;
    uint64_t r = uint64_t(s) + dst + ((withX && (sr & X)) ? 1 : 0);
    uint32_t res = uint32_t(r) & m;
    bool carry = r > m;
    flag(C, carry);
    if (setX) flag(X, carry);
    flag(V, ((s ^ res) & (dst ^ res) & msb) != 0);
    flag(N, res & msb);
    if (withX) { if (res) sr &= uint16_t(~Z); }
    else flag(Z, res == 0);
    return res;
}

uint32_t M68000::sub(uint32_t s, uint32_t dst, int size, bool withX, bool setX) {
    uint32_t m = maskOf(size), msb = msbOf(size);
    s &= m; dst &= m;
    uint64_t sx = uint64_t(s) + ((withX && (sr & X)) ? 1 : 0);
    uint32_t res = uint32_t(uint64_t(dst) - sx) & m;
    bool borrow = sx > dst;
    flag(C, borrow);
    if (setX) flag(X, borrow);
    flag(V, ((s ^ dst) & (res ^ dst) & msb) != 0);
    flag(N, res & msb);
    if (withX) { if (res) sr &= uint16_t(~Z); }
    else flag(Z, res == 0);
    return res;
}

// Division timings (Jorge Cwik's analysis of the 68000 microcode), without the EA time.
int M68000::divuCycles(uint32_t dividend, uint16_t divisor) {
    if ((dividend >> 16) >= divisor) return 10;
    uint32_t hdivisor = uint32_t(divisor) << 16;
    int mcycles = 38;
    for (int i = 0; i < 15; i++) {
        uint32_t temp = dividend;
        dividend <<= 1;
        if (temp & 0x80000000) dividend -= hdivisor;
        else {
            mcycles += 2;
            if (dividend >= hdivisor) { dividend -= hdivisor; mcycles--; }
        }
    }
    return mcycles * 2;
}

int M68000::divsCycles(int32_t dividend, int16_t divisor) {
    int mcycles = 6;
    if (dividend < 0) mcycles++;
    uint32_t adividend = dividend < 0 ? uint32_t(-int64_t(dividend)) : uint32_t(dividend);
    uint32_t adivisor = divisor < 0 ? uint32_t(-int32_t(divisor)) : uint32_t(divisor);
    if ((adividend >> 16) >= adivisor) return (mcycles + 2) * 2;
    uint32_t aquot = adividend / adivisor;
    bool negative = (dividend < 0) != (divisor < 0);
    if (aquot > (negative ? 0x8000u : 0x7FFFu)) return (mcycles + 2) * 2;
    mcycles += 55;
    if (divisor >= 0) { if (dividend >= 0) mcycles--; else mcycles++; }
    for (int i = 0; i < 15; i++) { if (int16_t(aquot) >= 0) mcycles++; aquot <<= 1; }
    return mcycles * 2;
}

uint32_t M68000::sbcd(uint32_t dst, uint32_t s) {
    uint32_t dd = (dst - s - ((sr & X) ? 1 : 0)) & 0xFF;
    uint32_t bc = ((~dst & s) | (dd & ~dst) | (dd & s)) & 0x88;
    uint32_t corf = bc - (bc >> 2);
    uint32_t rr = (dd - corf) & 0xFF;
    bool carry = ((bc | (~dd & rr)) >> 7) & 1;
    flag(X, carry); flag(C, carry);
    flag(V, ((dd & ~rr) >> 7) & 1);
    flag(N, rr & 0x80);
    if (rr) sr &= uint16_t(~Z);
    return rr;
}

void M68000::jumpTo(uint32_t target) {
    // The 68000 fetches from the new address straight away, so a jump to an odd
    // address faults inside the jump instruction.
    if (target & 1) { pc = target - 2; throw AddrError{target, false, true}; }
    pc = target;
}

// ------------------------------------------------------------------ exceptions

void M68000::pushFrame(int vector, uint32_t retPc, uint16_t oldSr) {
    if (m68020 && (vector == 5 || vector == 6 || vector == 7 || vector == 9)) {
        // Format 2: the address of the instruction that caused it.
        push32(instrPc);
        push16(uint16_t(0x2000 | vector * 4));
    } else if (m68010) push16(uint16_t(vector * 4));          // format 0
    push32(retPc);
    push16(oldSr);
}

void M68000::exception(int vector) {
    uint16_t old = sr;
    setSR(uint16_t((sr | S) & ~T));
    pushFrame(vector, pc, old);
    pc = rd32(vectorAddr(vector));
    cyc += 10;
}

void M68000::addressError(const AddrError& e) {
    fcOverride = -1;
    if (m68020) {
        // Format A (short bus cycle fault): the PC of the instruction and the fault address.
        uint16_t old = sr;
        setSR(uint16_t((old | S) & ~T));
        try {
            push32(0); push32(0);                        // internal, data output buffer
            push32(0);                                   // internal
            push32(e.addr);                              // data cycle fault address
            push16(0); push16(0);                        // instruction pipe stages B and C
            push16(uint16_t((e.write ? 0 : 0x40) | (bus->fc & 7)));   // special status word
            push16(0);                                   // internal
            push16(uint16_t(0xA000 | e.vector * 4));
            push32(instrPc);
            push16(old);
            pc = rd32(vectorAddr(e.vector));
        } catch (const AddrError&) {
            halted = true;
        }
        cyc += 50;
        return;
    }
    if (m68010) {
        // Undo the instruction's register changes so RTE can run it again, then
        // stack the 29-word format 8 frame.
        uint8_t afc = bus->fc;
        berrPc = pc;
        for (int i = 0; i < 8; i++) { d[i] = saveD[i]; a[i] = saveA[i]; }
        uint16_t old = sr;
        setSR(uint16_t((old | S) & ~T));
        uint16_t ssw = uint16_t((afc & 7) | ((afc & 3) == 1 ? 0x1000 : 0) | ((afc & 3) == 2 ? 0x2000 : 0) |
                                (e.write ? 0 : 0x100));
        try {
            a[7] -= 32;                                  // internal information
            push16(0);                                   // instruction input buffer
            a[7] -= 2; push16(0);                        // data input buffer
            a[7] -= 2; push16(0);                        // data output buffer
            a[7] -= 2;
            push32(e.addr);
            push16(ssw);
            push16(uint16_t(0x8000 | (e.vector * 4)));
            push32(instrPc);
            push16(old);
            pc = rd32(vectorAddr(e.vector));
        } catch (const AddrError&) {
            halted = true;
        }
        cyc += 50;
        return;
    }
    uint16_t frameIr = ir;
    uint32_t savedPc = pc - 2;
    if (prefetchFaults && e.vector == 2 && e.instr && e.addr == instrPc) {
        // The opcode fetch at a jump's target: report it against the jump.
        frameIr = prevIr;
        savedPc = prevPc + 2;
        if ((prevIr & 0xFFC0) == 0x4E80) {               // JSR: undo the push, PC after the instruction
            a[7] += 4;
            int mode = (prevIr >> 3) & 7, reg = prevIr & 7;
            int len = mode == 5 || (mode == 7 && reg == 2) ? 4 : mode == 6 || (mode == 7 && reg == 3) ? 4
                    : mode == 7 && reg == 0 ? 4 : mode == 7 && reg == 1 ? 6 : 2;
            savedPc = prevPc + uint32_t(len);
        } else if (prevIr == 0x4E73) {
            savedPc = prevPc;
        }
    }
    uint16_t old = sr;
    setSR(uint16_t((sr | S) & ~T));
    // Group 0 frame: PC, SR, the instruction register, the faulting address and
    // the access type (read/write, instruction/data, function code).
    uint16_t status = uint16_t((frameIr & 0xFFE0) | (e.write ? 0 : 0x10) | (e.instr ? 0x08 : 0) |
                               ((old & S) ? 4 : 0) | (e.instr ? 2 : 1));
    try {
        push32(savedPc);
        push16(old);
        push16(frameIr);
        push32(e.addr);
        push16(status);
        pc = rd32(vectorAddr(e.vector));
    } catch (const AddrError&) {
        halted = true;                                       // double fault
    }
    cyc += 50;
}

// ------------------------------------------------------------------ main loop

int M68000::step() {
    cyc = 0;
    if (halted) return 4;
    if (m68010) for (int i = 0; i < 8; i++) { saveD[i] = d[i]; saveA[i] = a[i]; }
    // Interrupts: level 7 can't be masked.
    int mask = (sr >> 8) & 7;
    // Level 7 is also taken on its rising edge, whatever the mask.
    bool nmi = ipl == 7 && !nmiSeen;
    nmiSeen = ipl == 7;
    if (ipl > mask || nmi) {
        {
            int level = ipl;
            stopped = false;
            int vec = bus->iack(level);
            if (vec == Bus68k::AUTOVECTOR) vec = 24 + level;
            uint16_t old = sr;
            try {
                setSR(uint16_t((sr | S) & ~T));
                sr = uint16_t((sr & ~0x0700) | (level << 8));
                pushFrame(vec, pc, old);
                pc = rd32(vectorAddr(vec));
            } catch (const AddrError& e) { addressError(e); }
            cyc += 24;
            return cyc;
        }
    }
    if (stopped) return 4;
    bool trace = sr & T;
    prevPc = instrPc; prevIr = ir;
    instrPc = pc;
    try {
        ir = fetch16();
        execute();
        if (trace) exception(9);
    } catch (const AddrError& e) {
        addressError(e);
    } catch (int) {
        pc = instrPc;
        try { exception(4); } catch (const AddrError& e) { addressError(e); }
    }
    return cyc;
}

void M68000::execute() {
    uint16_t op = ir;
    switch (op >> 12) {
        case 0x0: group0(); return;
        case 0x1: case 0x2: case 0x3: {
            // MOVE / MOVEA
            int size = (op >> 12) == 1 ? 1 : (op >> 12) == 3 ? 2 : 4;
            int sm = (op >> 3) & 7, sreg = op & 7, dm = (op >> 6) & 7, dreg = (op >> 9) & 7;
            if (size == 1 && sm == 1) throw 0;
            if (dm == 7 && dreg > 1) throw 0;
            uint32_t v = readOp(sm, sreg, size);
            if (dm == 1) {
                if (size == 1) throw 0;
                a[dreg] = sext(v, size);
                return;
            }
            // (An)+ only steps on once the write has worked.
            Ea e = ea(dm == 3 ? 2 : dm, dreg, size);
            if (dm == 4) cyc -= 2;
            sr &= uint16_t(~(V | C));
            nz(v, size);
            writeEa(e, size, v);
            if (dm == 3) a[dreg] += (dreg == 7 && size == 1) ? 2 : size;
            return;
        }
        case 0x4: group4(); return;
        case 0x5: group5(); return;
        case 0x6: group6(); return;
        case 0x7: {
            if (op & 0x100) throw 0;
            uint32_t v = uint32_t(int32_t(int8_t(op & 0xFF)));
            d[(op >> 9) & 7] = v;
            sr &= uint16_t(~(V | C));
            nz(v, 4);
            return;
        }
        case 0x8: group8(); return;
        case 0x9: group9D(false); return;
        case 0xA: pc = instrPc; exception(10); return;
        case 0xB: groupB(); return;
        case 0xC: groupC(); return;
        case 0xD: group9D(true); return;
        case 0xE: groupE(); return;
        case 0xF: pc = instrPc; exception(11); return;
    }
}

// ------------------------------------------------------------------ group 0: immediates, bits, MOVEP

void M68000::group0() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7;
    if (op & 0x100) {
        if (mode == 1) {
            // MOVEP
            int dreg = (op >> 9) & 7;
            uint32_t addr = a[reg] + uint32_t(int32_t(int16_t(fetch16())));
            int kind = (op >> 6) & 3;
            if (kind == 0) { d[dreg] = (d[dreg] & 0xFFFF0000) | (rd8(addr) << 8) | rd8(addr + 2); }
            else if (kind == 1) { d[dreg] = (uint32_t(rd8(addr)) << 24) | (rd8(addr + 2) << 16) | (rd8(addr + 4) << 8) | rd8(addr + 6); }
            else if (kind == 2) { wr8(addr, uint8_t(d[dreg] >> 8)); wr8(addr + 2, uint8_t(d[dreg])); }
            else { wr8(addr, uint8_t(d[dreg] >> 24)); wr8(addr + 2, uint8_t(d[dreg] >> 16)); wr8(addr + 4, uint8_t(d[dreg] >> 8)); wr8(addr + 6, uint8_t(d[dreg])); }
            return;
        }
        // Dynamic bit operations: bit number in Dn
        int kind = (op >> 6) & 3;
        uint32_t bit = d[(op >> 9) & 7];
        if (mode == 0) {
            bit &= 31;
            flag(Z, !((d[reg] >> bit) & 1));
            if (kind == 1) d[reg] ^= 1u << bit;
            else if (kind == 2) d[reg] &= ~(1u << bit);
            else if (kind == 3) d[reg] |= 1u << bit;
            cyc += (kind == 0 ? 2 : (bit < 16 ? 2 : 4)) + (kind == 2 ? 2 : 0);
            return;
        }
        if (kind != 0 && mode == 7 && reg > 1) throw 0;
        if (kind == 0 && mode == 7 && reg == 4) cyc += 2;
        bit &= 7;
        Ea e = ea(mode, reg, 1);
        uint8_t v = uint8_t(readEa(e, 1));
        flag(Z, !((v >> bit) & 1));
        if (kind == 0) return;
        if (kind == 1) v ^= uint8_t(1 << bit);
        else if (kind == 2) v &= uint8_t(~(1 << bit));
        else v |= uint8_t(1 << bit);
        writeEa(e, 1, v);
        return;
    }
    int which = (op >> 9) & 7;
    if (which == 4) {
        // Static bit operations: bit number in the next word
        int kind = (op >> 6) & 3;
        uint32_t bit = fetch16() & 0xFF;
        if (mode == 0) {
            bit &= 31;
            flag(Z, !((d[reg] >> bit) & 1));
            if (kind == 1) d[reg] ^= 1u << bit;
            else if (kind == 2) d[reg] &= ~(1u << bit);
            else if (kind == 3) d[reg] |= 1u << bit;
            cyc += (kind == 0 ? 2 : (bit < 16 ? 2 : 4)) + (kind == 2 ? 2 : 0);
            return;
        }
        if (mode == 1 || (mode == 7 && (kind != 0 ? reg > 1 : reg > 3))) throw 0;
        bit &= 7;
        Ea e = ea(mode, reg, 1);
        uint8_t v = uint8_t(readEa(e, 1));
        flag(Z, !((v >> bit) & 1));
        if (kind == 0) return;
        if (kind == 1) v ^= uint8_t(1 << bit);
        else if (kind == 2) v &= uint8_t(~(1 << bit));
        else v |= uint8_t(1 << bit);
        writeEa(e, 1, v);
        return;
    }
    int sizeBits = (op >> 6) & 3;
    if (m68020 && sizeBits == 3) {
        if (which <= 2) { chk2(mode, reg, 1 << which); return; }
        if (which >= 5) {
            int size = which == 5 ? 1 : which == 6 ? 2 : 4;
            if (mode == 7 && reg == 4) { if (size == 1) throw 0; cas2(size); return; }
            cas(mode, reg, size);
            return;
        }
        throw 0;
    }
    if (which == 7 && sizeBits != 3 && m68010) {
        // MOVES: a transfer in the SFC/DFC address space
        if (!(sr & S)) { privilege(); return; }
        uint16_t ext = fetch16();
        int size = 1 << sizeBits;
        if (mode < 2 || (mode == 7 && reg > 1)) throw 0;
        Ea e = ea(mode, reg, size);
        uint32_t& r = (ext & 0x8000) ? a[(ext >> 12) & 7] : d[(ext >> 12) & 7];
        if (ext & 0x800) {
            uint32_t v = r;
            fcOverride = dfc;
            writeEa(e, size, v);
        } else {
            fcOverride = sfc;
            uint32_t v = readEa(e, size);
            fcOverride = -1;
            if (ext & 0x8000) r = sext(v, size);
            else r = (r & ~maskOf(size)) | v;
        }
        fcOverride = -1;
        cyc += 4;
        return;
    }
    if (sizeBits == 3 || which == 7) throw 0;
    // to CCR / SR
    if ((which == 0 || which == 1 || which == 5) && mode == 7 && reg == 4) {
        if (sizeBits == 0) {
            uint16_t v = fetch16() & 0xFF;
            uint16_t ccr = sr & 0xFF;
            ccr = which == 0 ? (ccr | v) : which == 1 ? (ccr & v) : (ccr ^ v);
            sr = uint16_t((sr & 0xFF00) | (ccr & 0x1F));
            cyc += 12;
            return;
        }
        if (sizeBits == 1) {
            if (!(sr & S)) { privilege(); return; }
            uint16_t v = fetch16();
            uint16_t nsr = which == 0 ? (sr | v) : which == 1 ? (sr & v) : (sr ^ v);
            setSR(nsr);
            cyc += 12;
            return;
        }
        throw 0;
    }
    int size = sizeBits == 0 ? 1 : sizeBits == 1 ? 2 : 4;
    uint32_t imm = size == 4 ? fetch32() : (fetch16() & maskOf(size));
    if (mode == 1 || (mode == 7 && reg > (which == 6 && m68020 ? 3 : 1))) throw 0;
    Ea e = ea(mode, reg, size);
    uint32_t v = readEa(e, size);
    uint32_t r;
    switch (which) {
        case 0: r = v | imm; sr &= uint16_t(~(V | C)); nz(r, size); break;
        case 1: r = v & imm; sr &= uint16_t(~(V | C)); nz(r, size); break;
        case 2: r = sub(imm, v, size, false, true); break;
        case 3: r = add(imm, v, size, false, true); break;
        case 5: r = v ^ imm; sr &= uint16_t(~(V | C)); nz(r, size); break;
        default: sub(imm, v, size, false, false); if (mode == 0 && size == 4) cyc += 2; return;     // CMPI
    }
    if (mode == 0 && size == 4) cyc += 4;
    writeEa(e, size, r);
}

// ------------------------------------------------------------------ group 4: miscellaneous

void M68000::group4() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7;
    int sizeBits = (op >> 6) & 3;
    auto isControl = [&]() { return mode == 2 || mode == 5 || mode == 6 || (mode == 7 && reg <= 3); };
    if (m68020) {
        if ((op & 0xFFF8) == 0x49C0) {                   // EXTB.L
            d[reg] = uint32_t(int32_t(int8_t(d[reg])));
            sr &= uint16_t(~(V | C));
            nz(d[reg], 4);
            return;
        }
        if ((op & 0xFFF8) == 0x4808) {                   // LINK.L
            uint32_t disp = fetch32();
            if (reg == 7) { a[7] -= 4; wr32(a[7], a[7]); }
            else push32(a[reg]);
            a[reg] = a[7];
            a[7] += disp;
            return;
        }
        if ((op & 0xFFF8) == 0x4848) throw 0;            // BKPT
        if ((op & 0xFFC0) == 0x4C00) { mulLong(mode, reg); return; }
        if ((op & 0xFFC0) == 0x4C40) { divLong(mode, reg); return; }
        if ((op & 0x1C0) == 0x100) {
            // CHK.L
            if (mode == 1) throw 0;
            int32_t bound = int32_t(readOp(mode, reg, 4));
            int32_t v = int32_t(d[(op >> 9) & 7]);
            sr &= uint16_t(~(Z | V | C));
            if (v == 0) sr |= Z;
            if (v < 0) { sr |= N; exception(6); return; }
            if (v > bound) { sr &= uint16_t(~N); exception(6); return; }
            return;
        }
    }
    if ((op & 0x1C0) == 0x1C0) {
        // LEA
        if (!isControl()) throw 0;
        Ea e = ea(mode, reg, 4);
        a[(op >> 9) & 7] = e.addr;
        if (mode == 6 || (mode == 7 && reg == 3)) cyc += 2;
        return;
    }
    if ((op & 0x1C0) == 0x180) {
        // CHK.W
        if (mode == 1) throw 0;
        int16_t bound = int16_t(readOp(mode, reg, 2));
        int16_t v = int16_t(d[(op >> 9) & 7]);
        cyc += 6;
        sr &= uint16_t(~(Z | V | C));
        if (v == 0) sr |= Z;
        if (v < 0) { sr |= N; cyc += 0; exception(6); return; }
        if (v > bound) { sr &= uint16_t(~N); cyc -= 2; exception(6); return; }
        return;
    }
    switch ((op >> 8) & 0xF) {
        case 0x0: {
            if (sizeBits == 3) {
                // MOVE from SR (privileged on the 68010)
                if (m68010 && !(sr & S)) { privilege(); return; }
                if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
                Ea e = ea(mode, reg, 2);
                if (mode != 0 && !m68010) readEa(e, 2);
                writeEa(e, 2, sr);
                cyc += mode == 0 ? 2 : 0;
                return;
            }
            // NEGX
            int size = 1 << sizeBits;
            if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
            Ea e = ea(mode, reg, size);
            uint32_t v = readEa(e, size);
            uint32_t r = sub(v, 0, size, true, true);
            if (mode == 0 && size == 4) cyc += 2;
            writeEa(e, size, r);
            return;
        }
        case 0x2: {
            if (sizeBits == 3) {                         // MOVE from CCR: 68010 and later
                if (!m68010 || mode == 1 || (mode == 7 && reg > 1)) throw 0;
                Ea e = ea(mode, reg, 2);
                writeEa(e, 2, sr & 0x1F);
                return;
            }
            int size = 1 << sizeBits;
            if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
            Ea e = ea(mode, reg, size);
            if (mode != 0 && !m68010) readEa(e, size);             // the 68000 reads before clearing
            sr = uint16_t((sr & ~(N | V | C)) | Z);
            if (mode == 0 && size == 4) cyc += 2;
            writeEa(e, size, 0);
            return;
        }
        case 0x4: {
            if (sizeBits == 3) {
                // MOVE to CCR
                if (mode == 1) throw 0;
                uint16_t v = uint16_t(readOp(mode, reg, 2));
                sr = uint16_t((sr & 0xFF00) | (v & 0x1F));
                cyc += 8;
                return;
            }
            int size = 1 << sizeBits;
            if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
            Ea e = ea(mode, reg, size);
            uint32_t v = readEa(e, size);
            uint32_t r = sub(v, 0, size, false, true);
            if (mode == 0 && size == 4) cyc += 2;
            writeEa(e, size, r);
            return;
        }
        case 0x6: {
            if (sizeBits == 3) {
                // MOVE to SR
                if (!(sr & S)) { privilege(); return; }
                if (mode == 1) throw 0;
                uint16_t v = uint16_t(readOp(mode, reg, 2));
                setSR(v);
                cyc += 8;
                return;
            }
            int size = 1 << sizeBits;
            if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
            Ea e = ea(mode, reg, size);
            uint32_t r = ~readEa(e, size);
            sr &= uint16_t(~(V | C));
            nz(r, size);
            if (mode == 0 && size == 4) cyc += 2;
            writeEa(e, size, r);
            return;
        }
        case 0x8: {
            if (sizeBits == 0) {
                // NBCD
                if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
                Ea e = ea(mode, reg, 1);
                uint32_t dst = readEa(e, 1);
                uint32_t res = sbcd(0, dst);
                writeEa(e, 1, res);
                if (mode == 0) cyc += 2;
                return;
            }
            if (sizeBits == 1) {
                if (mode == 0) {
                    // SWAP
                    d[reg] = (d[reg] >> 16) | (d[reg] << 16);
                    sr &= uint16_t(~(V | C));
                    nz(d[reg], 4);
                    return;
                }
                // PEA
                if (!isControl()) throw 0;
                Ea e = ea(mode, reg, 4);
                if (mode == 6 || (mode == 7 && reg == 3)) cyc += 2;
                push32(e.addr);
                return;
            }
            if (mode == 0) {
                // EXT
                if (sizeBits == 2) { d[reg] = (d[reg] & 0xFFFF0000) | uint16_t(int16_t(int8_t(d[reg]))); nz(d[reg], 2); }
                else { d[reg] = uint32_t(int32_t(int16_t(d[reg]))); nz(d[reg], 4); }
                sr &= uint16_t(~(V | C));
                return;
            }
            // MOVEM registers to memory
            if (mode == 1 || mode == 3 || (mode == 7 && reg > 1)) throw 0;
            int size = sizeBits == 2 ? 2 : 4;
            uint16_t mask = fetch16();
            if (mode == 4) {
                uint32_t addr = a[reg];
                for (int i = 0; i < 16; i++) {
                    if (!(mask & (1 << i))) continue;
                    int r = 15 - i;
                    uint32_t v = r < 8 ? d[r] : a[r - 8];
                    addr -= size;
                    if (size == 2) wr16(addr, uint16_t(v)); else wr32(addr, v);
                }
                a[reg] = addr;
                return;
            }
            Ea e = ea(mode, reg, size);
            uint32_t addr = e.addr;
            for (int i = 0; i < 16; i++) {
                if (!(mask & (1 << i))) continue;
                uint32_t v = i < 8 ? d[i] : a[i - 8];
                if (size == 2) wr16(addr, uint16_t(v)); else wr32(addr, v);
                addr += size;
            }
            return;
        }
        case 0xA: {
            if (sizeBits == 3) {
                if (op == 0x4AFC) throw 0;               // ILLEGAL
                // TAS
                if (mode == 1 || (mode == 7 && reg > 1)) throw 0;
                Ea e = ea(mode, reg, 1);
                uint32_t v = readEa(e, 1);
                sr &= uint16_t(~(V | C));
                nz(v, 1);
                if (tasReads && mode) cyc += 4; else writeEa(e, 1, v | 0x80);
                cyc += mode == 0 ? 0 : 2;
                return;
            }
            // TST (the 68020 also takes An, PC-relative and immediate)
            int size = 1 << sizeBits;
            if (!m68020 && (mode == 1 || (mode == 7 && reg > 1))) throw 0;
            if (mode == 1 && size == 1) throw 0;
            if (mode == 7 && reg > 4) throw 0;
            uint32_t v = readOp(mode, reg, size);
            sr &= uint16_t(~(V | C));
            nz(v, size);
            return;
        }
        case 0xC: {
            // MOVEM memory to registers
            if (sizeBits < 2) throw 0;
            if (mode < 2 || mode == 4 || (mode == 7 && reg > 3)) throw 0;
            int size = sizeBits == 2 ? 2 : 4;
            uint16_t mask = fetch16();
            Ea e = ea(mode == 3 ? 2 : mode, reg, size);
            uint32_t addr = e.addr;
            if ((addr & 1) && mask && mode == 3) { a[reg] += 2; throw AddrError{addr, false, false}; }
            for (int i = 0; i < 16; i++) {
                if (!(mask & (1 << i))) continue;
                uint32_t v = size == 2 ? uint32_t(int32_t(int16_t(rd16(addr)))) : rd32(addr);
                if (i < 8) d[i] = v; else a[i - 8] = v;
                addr += size;
            }
            if (!m68020) rd16(addr);                      // the 68000 reads one word more
            if (mode == 3) a[reg] = addr;
            return;
        }
        case 0xE: {
            if ((op & 0xFFF0) == 0x4E40) { exception(32 + (op & 15)); return; }   // TRAP
            if ((op & 0xFFF8) == 0x4E50) {               // LINK
                int16_t disp = int16_t(fetch16());
                if (reg == 7) { a[7] -= 4; wr32(a[7], a[7]); }
                else push32(a[reg]);
                a[reg] = a[7];
                a[7] += uint32_t(int32_t(disp));
                return;
            }
            if ((op & 0xFFF8) == 0x4E58) {               // UNLK
                a[7] = a[reg];
                uint32_t v = pop32();
                a[reg] = v;
                return;
            }
            if ((op & 0xFFF0) == 0x4E60) {               // MOVE USP
                if (!(sr & S)) { privilege(); return; }
                if (op & 8) a[reg] = usp; else usp = a[reg];
                return;
            }
            switch (op) {
                case 0x4E70:                               // RESET
                    if (!(sr & S)) { privilege(); return; }
                    bus->resetDevices();
                    cyc += 128;
                    return;
                case 0x4E71: return;                       // NOP
                case 0x4E72: {                             // STOP
                    if (!(sr & S)) { privilege(); return; }
                    uint16_t v = fetch16();
                    setSR(v);
                    stopped = true;
                    return;
                }
                case 0x4E73: {                             // RTE
                    if (!(sr & S)) { privilege(); return; }
                    if (m68020) { rte020(); return; }
                    if (m68010) {
                        int format = rd16(a[7] + 6) >> 12;
                        if (format != 0 && format != 8) { exception(14); return; }
                        uint16_t nsr = pop16();
                        uint32_t npc = pop32();
                        pop16();
                        if (format == 8) {
                            uint16_t ssw = pop16();
                            a[7] += 48;
                            if (ssw & 0x8000) npc = berrPc;   // software finished the cycle
                        }
                        setSR(nsr);
                        jumpTo(npc);
                        cyc += 4;
                        return;
                    }
                    uint16_t nsr = pop16();
                    uint32_t npc = pop32();
                    setSR(nsr);
                    jumpTo(npc);
                    cyc += 4;
                    return;
                }
                case 0x4E75: jumpTo(pop32()); cyc += 4; return;   // RTS
                case 0x4E74: {                             // RTD (68010)
                    if (!m68010) throw 0;
                    int16_t disp = int16_t(fetch16());
                    uint32_t npc = pop32();
                    a[7] += uint32_t(int32_t(disp));
                    jumpTo(npc);
                    return;
                }
                case 0x4E7A: case 0x4E7B: {                // MOVEC (68010)
                    if (!m68010) throw 0;
                    if (!(sr & S)) { privilege(); return; }
                    uint16_t ext = fetch16();
                    uint32_t& r = (ext & 0x8000) ? a[(ext >> 12) & 7] : d[(ext >> 12) & 7];
                    int cr = ext & 0xFFF;
                    if (op == 0x4E7A) {
                        switch (cr) {
                            case 0x000: r = sfc; break;
                            case 0x001: r = dfc; break;
                            case 0x800: r = usp; break;
                            case 0x801: r = vbr; break;
                            case 0x002: if (!m68020) { illegal(); return; } r = cacr; break;
                            case 0x802: if (!m68020) { illegal(); return; } r = caar; break;
                            case 0x803: if (!m68020) { illegal(); return; } r = msp; break;
                            case 0x804: if (!m68020) { illegal(); return; } r = a[7]; break;
                            default: illegal(); return;
                        }
                    } else {
                        switch (cr) {
                            case 0x000: sfc = r & 7; break;
                            case 0x001: dfc = r & 7; break;
                            case 0x800: usp = r; break;
                            case 0x801: vbr = r; break;
                            case 0x002: if (!m68020) { illegal(); return; } cacr = r & 0x0F; break;
                            case 0x802: if (!m68020) { illegal(); return; } caar = r; break;
                            case 0x803: if (!m68020) { illegal(); return; } msp = r; break;
                            case 0x804: if (!m68020) { illegal(); return; } a[7] = r; break;
                            default: illegal(); return;
                        }
                    }
                    cyc += 6;
                    return;
                }
                case 0x4E76: if (sr & V) exception(7); return; // TRAPV
                case 0x4E77: {                             // RTR
                    uint16_t ccr = pop16();
                    sr = uint16_t((sr & 0xFF00) | (ccr & 0x1F));
                    jumpTo(pop32());
                    cyc += 4;
                    return;
                }
            }
            if ((op & 0xFFC0) == 0x4E80 || (op & 0xFFC0) == 0x4EC0) {
                // JSR / JMP
                if (!isControl()) throw 0;
                Ea e = ea(mode, reg, 4);
                if (mode == 6 || (mode == 7 && reg == 3)) cyc += 4;
                else if (mode == 2) cyc += 4;
                else if (mode == 5 || (mode == 7 && (reg == 0 || reg == 2))) cyc += 2;
                if (e.addr & 1) jumpTo(e.addr);           // faults before pushing anything
                if ((op & 0xFFC0) == 0x4E80) push32(pc);
                jumpTo(e.addr);
                return;
            }
            throw 0;
        }
    }
    throw 0;
}

// ------------------------------------------------------------------ group 5: ADDQ, SUBQ, Scc, DBcc

void M68000::group5() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7;
    int sizeBits = (op >> 6) & 3;
    if (sizeBits == 3) {
        int c = (op >> 8) & 15;
        if (mode == 1) {
            // DBcc
            int16_t disp = int16_t(fetch16());
            if (cond(c)) { cyc += 4; return; }
            uint16_t cnt = uint16_t(d[reg] - 1);
            d[reg] = (d[reg] & 0xFFFF0000) | cnt;
            if (cnt != 0xFFFF) { jumpTo(instrPc + 2 + uint32_t(int32_t(disp))); cyc += 2; }
            else cyc += 6;
            return;
        }
        if (m68020 && mode == 7 && reg >= 2 && reg <= 4) {
            // TRAPcc, with an optional operand that's only there for the handler
            if (reg == 2) fetch16(); else if (reg == 3) fetch32();
            if (cond(c)) exception(7);
            return;
        }
        if (mode == 7 && reg > 1) throw 0;
        Ea e = ea(mode, reg, 1);
        if (mode != 0 && !m68010) readEa(e, 1);
        bool t = cond(c);
        if (mode == 0 && t) cyc += 2;
        writeEa(e, 1, t ? 0xFF : 0);
        return;
    }
    int size = 1 << sizeBits;
    uint32_t q = (op >> 9) & 7;
    if (q == 0) q = 8;
    if (mode == 1) {
        if (size == 1) throw 0;
        a[reg] = (op & 0x100) ? a[reg] - q : a[reg] + q;
        cyc += size == 4 ? 2 : 4;
        return;
    }
    if (mode == 7 && reg > 1) throw 0;
    Ea e = ea(mode, reg, size);
    uint32_t v = readEa(e, size);
    uint32_t r = (op & 0x100) ? sub(q, v, size, false, true) : add(q, v, size, false, true);
    if (mode == 0 && size == 4) cyc += 4;
    writeEa(e, size, r);
}

// ------------------------------------------------------------------ group 6: branches

void M68000::group6() {
    uint16_t op = ir;
    int c = (op >> 8) & 15;
    int32_t disp = int8_t(op & 0xFF);
    uint32_t base = pc;
    if (disp == 0) disp = int16_t(fetch16());
    else if (disp == -1 && m68020) disp = int32_t(fetch32());
    bool shortForm = (op & 0xFF) != 0 && (op & 0xFF) != 0xFF;
    if (c == 1) {                                          // BSR
        push32(pc);
        jumpTo(base + uint32_t(disp));
        cyc += shortForm ? 6 : 2;
        return;
    }
    if (cond(c)) { jumpTo(base + uint32_t(disp)); cyc += shortForm ? 6 : 2; }
    else cyc += shortForm ? 4 : 4;
}

// ------------------------------------------------------------------ group 8: OR, DIVU/DIVS, SBCD

void M68000::group8() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7, dreg = (op >> 9) & 7;
    if (m68020 && (op & 0x1F0) == 0x140) { packUnpk(true); return; }
    if (m68020 && (op & 0x1F0) == 0x180) { packUnpk(false); return; }
    if ((op & 0x1F0) == 0x100) {
        // SBCD
        uint32_t s, dst;
        Ea e{0, dreg, 0};
        if (op & 8) {
            Ea se = ea(4, reg, 1); s = readEa(se, 1);
            e = ea(4, dreg, 1); dst = readEa(e, 1);
            cyc -= 2;
        } else { s = d[reg] & 0xFF; dst = d[dreg] & 0xFF; cyc += 2; }
        uint32_t res = sbcd(dst, s);
        writeEa(e, 1, res);
        return;
    }
    if ((op & 0xC0) == 0xC0) {
        if (mode == 1) throw 0;
        uint16_t divisor = uint16_t(readOp(mode, reg, 2));
        if (divisor == 0) {
            sr &= uint16_t(~(V | C | N | Z));
            cyc += 4;
            exception(5);
            return;
        }
        if (!(op & 0x100)) {
            // DIVU
            uint32_t dividend = d[dreg];
            uint32_t q = dividend / divisor, r = dividend % divisor;
            cyc += divuCycles(dividend, divisor) - 4;
            if (q > 0xFFFF) { sr = uint16_t((sr & ~C) | V); return; }
            d[dreg] = (r << 16) | q;
            sr &= uint16_t(~(V | C));
            nz(q, 2);
        } else {
            // DIVS
            int32_t dividend = int32_t(d[dreg]);
            int32_t dv = int16_t(divisor);
            cyc += divsCycles(dividend, int16_t(divisor)) - 4;
            if (dividend == INT32_MIN && dv == -1) { sr = uint16_t((sr & ~C) | V); return; }
            int32_t q = dividend / dv, r = dividend % dv;
            if (q > 32767 || q < -32768) { sr = uint16_t((sr & ~C) | V); return; }
            d[dreg] = (uint32_t(uint16_t(r)) << 16) | uint16_t(q);
            sr &= uint16_t(~(V | C));
            nz(uint32_t(q), 2);
        }
        return;
    }
    // OR
    int size = 1 << ((op >> 6) & 3);
    if (!(op & 0x100)) {
        if (mode == 1) throw 0;
        uint32_t v = readOp(mode, reg, size) | d[dreg];
        d[dreg] = (d[dreg] & ~maskOf(size)) | (v & maskOf(size));
        sr &= uint16_t(~(V | C));
        nz(v, size);
        if (size == 4) cyc += (mode == 0 || (mode == 7 && reg == 4)) ? 4 : 2;
    } else {
        if (mode < 2 || (mode == 7 && reg > 1)) throw 0;
        Ea e = ea(mode, reg, size);
        uint32_t v = readEa(e, size) | d[dreg];
        sr &= uint16_t(~(V | C));
        nz(v, size);
        writeEa(e, size, v);
    }
}

// ------------------------------------------------------------------ groups 9 and D: SUB and ADD

void M68000::group9D(bool isAdd) {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7, dreg = (op >> 9) & 7;
    int sizeBits = (op >> 6) & 3;
    if (sizeBits == 3) {
        // ADDA / SUBA
        int size = (op & 0x100) ? 4 : 2;
        uint32_t v = sext(readOp(mode, reg, size), size);
        a[dreg] = isAdd ? a[dreg] + v : a[dreg] - v;
        cyc += (size == 4 && !(mode == 0 || mode == 1 || (mode == 7 && reg == 4))) ? 2 : 4;
        return;
    }
    int size = 1 << sizeBits;
    if ((op & 0x130) == 0x100) {
        // ADDX / SUBX
        if (op & 8) {
            // Long -(An): the 68000 reads the low word first, so a fault leaves An down by 2.
            if (size == 4 && (a[reg] & 1)) { a[reg] -= 2; throw AddrError{a[reg], false, false}; }
            Ea se = ea(4, reg, size); uint32_t s = readEa(se, size);
            if (size == 4 && (a[dreg] & 1)) { a[dreg] -= 2; throw AddrError{a[dreg], false, false}; }
            Ea de = ea(4, dreg, size); uint32_t dv = readEa(de, size);
            uint32_t r = isAdd ? add(s, dv, size, true, true) : sub(s, dv, size, true, true);
            cyc -= 2;
            writeEa(de, size, r);
        } else {
            uint32_t r = isAdd ? add(d[reg], d[dreg], size, true, true) : sub(d[reg], d[dreg], size, true, true);
            d[dreg] = (d[dreg] & ~maskOf(size)) | r;
            if (size == 4) cyc += 4;
        }
        return;
    }
    if (!(op & 0x100)) {
        if (size == 1 && mode == 1) throw 0;
        uint32_t s = readOp(mode, reg, size);
        uint32_t r = isAdd ? add(s, d[dreg], size, false, true) : sub(s, d[dreg], size, false, true);
        d[dreg] = (d[dreg] & ~maskOf(size)) | r;
        if (size == 4) cyc += (mode == 0 || mode == 1 || (mode == 7 && reg == 4)) ? 4 : 2;
    } else {
        if (mode < 2 || (mode == 7 && reg > 1)) throw 0;
        Ea e = ea(mode, reg, size);
        uint32_t v = readEa(e, size);
        uint32_t r = isAdd ? add(d[dreg], v, size, false, true) : sub(d[dreg], v, size, false, true);
        writeEa(e, size, r);
    }
}

// ------------------------------------------------------------------ group B: CMP, CMPA, CMPM, EOR

void M68000::groupB() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7, dreg = (op >> 9) & 7;
    int sizeBits = (op >> 6) & 3;
    if (sizeBits == 3) {
        int size = (op & 0x100) ? 4 : 2;
        uint32_t v = sext(readOp(mode, reg, size), size);
        sub(v, a[dreg], 4, false, false);
        cyc += 2;
        return;
    }
    int size = 1 << sizeBits;
    if (!(op & 0x100)) {
        if (size == 1 && mode == 1) throw 0;
        uint32_t v = readOp(mode, reg, size);
        sub(v, d[dreg], size, false, false);
        if (size == 4) cyc += 2;
        return;
    }
    if (mode == 1) {
        // CMPM
        Ea se = ea(3, reg, size); uint32_t s = readEa(se, size);
        Ea de = ea(3, dreg, size); uint32_t dv = readEa(de, size);
        sub(s, dv, size, false, false);
        return;
    }
    if (mode == 7 && reg > 1) throw 0;
    Ea e = ea(mode, reg, size);
    uint32_t v = readEa(e, size) ^ d[dreg];
    sr &= uint16_t(~(V | C));
    nz(v, size);
    if (mode == 0 && size == 4) cyc += 4;
    writeEa(e, size, v);
}

// ------------------------------------------------------------------ group C: AND, MUL, ABCD, EXG

void M68000::groupC() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7, dreg = (op >> 9) & 7;
    if ((op & 0x1F0) == 0x100) {
        // ABCD (flags as the hardware computes them, undocumented V and N included)
        uint32_t s, dst;
        Ea e{0, dreg, 0};
        if (op & 8) {
            Ea se = ea(4, reg, 1); s = readEa(se, 1);
            e = ea(4, dreg, 1); dst = readEa(e, 1);
            cyc -= 2;
        } else { s = d[reg] & 0xFF; dst = d[dreg] & 0xFF; cyc += 2; }
        uint32_t ss = (s + dst + ((sr & X) ? 1 : 0)) & 0xFF;
        uint32_t bc = ((s & dst) | (~ss & s) | (~ss & dst)) & 0x88;
        uint32_t dc = (((ss + 0x66) ^ ss) & 0x110) >> 1;
        uint32_t corf = (bc | dc) - ((bc | dc) >> 2);
        uint32_t rr = (ss + corf) & 0xFF;
        bool carry = ((bc | (ss & ~rr)) >> 7) & 1;
        flag(X, carry); flag(C, carry);
        flag(V, ((~ss & rr) >> 7) & 1);
        flag(N, rr & 0x80);
        uint32_t res = rr;
        if (res) sr &= uint16_t(~Z);
        writeEa(e, 1, res);
        return;
    }
    if ((op & 0x1F8) == 0x140) { uint32_t t = d[dreg]; d[dreg] = d[reg]; d[reg] = t; cyc += 2; return; }
    if ((op & 0x1F8) == 0x148) { uint32_t t = a[dreg]; a[dreg] = a[reg]; a[reg] = t; cyc += 2; return; }
    if ((op & 0x1F8) == 0x188) { uint32_t t = d[dreg]; d[dreg] = a[reg]; a[reg] = t; cyc += 2; return; }
    if ((op & 0xC0) == 0xC0) {
        if (mode == 1) throw 0;
        uint16_t s = uint16_t(readOp(mode, reg, 2));
        uint32_t r;
        if (!(op & 0x100)) {
            r = uint32_t(uint16_t(d[dreg])) * s;
            int ones = 0; for (uint16_t t = s; t; t >>= 1) ones += t & 1;
            cyc += 34 + 2 * ones;
        } else {
            r = uint32_t(int32_t(int16_t(d[dreg])) * int16_t(s));
            int bits = 0; uint32_t t = uint32_t(s) << 1;
            for (int i = 0; i < 16; i++) { if (((t >> i) & 3) == 1 || ((t >> i) & 3) == 2) bits++; }
            cyc += 34 + 2 * bits;
        }
        d[dreg] = r;
        sr &= uint16_t(~(V | C));
        nz(r, 4);
        return;
    }
    int size = 1 << ((op >> 6) & 3);
    if (!(op & 0x100)) {
        if (mode == 1) throw 0;
        uint32_t v = readOp(mode, reg, size) & d[dreg];
        d[dreg] = (d[dreg] & ~maskOf(size)) | (v & maskOf(size));
        sr &= uint16_t(~(V | C));
        nz(v, size);
        if (size == 4) cyc += (mode == 0 || (mode == 7 && reg == 4)) ? 4 : 2;
    } else {
        if (mode < 2 || (mode == 7 && reg > 1)) throw 0;
        Ea e = ea(mode, reg, size);
        uint32_t v = readEa(e, size) & d[dreg];
        sr &= uint16_t(~(V | C));
        nz(v, size);
        writeEa(e, size, v);
    }
}

// ------------------------------------------------------------------ group E: shifts and rotates

uint32_t M68000::shift(int type, bool left, int size, int count, uint32_t v) {
    uint32_t m = maskOf(size), msb = msbOf(size);
    v &= m;
    sr &= uint16_t(~(V | C));
    if (count == 0) {
        if (type == 2) flag(C, sr & X);                   // ROXd: C = X
        nz(v, size);
        return v;
    }
    bool vflag = false;
    for (int i = 0; i < count; i++) {
        bool out;
        switch (type) {
            case 0:                                          // AS
                if (!left && i >= int(size * 8)) { out = false; flag(C, false); flag(X, false); break; }
                if (left) {
                    out = v & msb;
                    uint32_t nv = (v << 1) & m;
                    if ((nv ^ v) & msb) vflag = true;
                    v = nv;
                } else { out = v & 1; v = (v >> 1) | (v & msb); }
                flag(C, out); flag(X, out);
                break;
            case 1:                                          // LS
                if (left) { out = v & msb; v = (v << 1) & m; }
                else { out = v & 1; v >>= 1; }
                flag(C, out); flag(X, out);
                break;
            case 2: {                                        // ROX
                bool x = sr & X;
                if (left) { out = v & msb; v = ((v << 1) & m) | (x ? 1 : 0); }
                else { out = v & 1; v = (v >> 1) | (x ? msb : 0); }
                flag(C, out); flag(X, out);
                break;
            }
            default:                                         // RO
                if (left) { out = v & msb; v = ((v << 1) & m) | (out ? 1 : 0); }
                else { out = v & 1; v = (v >> 1) | (out ? msb : 0); }
                flag(C, out);
                break;
        }
    }
    flag(V, vflag);
    nz(v, size);
    cyc += 2 * count;
    return v;
}

void M68000::groupE() {
    uint16_t op = ir;
    int mode = (op >> 3) & 7, reg = op & 7;
    int sizeBits = (op >> 6) & 3;
    bool left = op & 0x100;
    if (sizeBits == 3) {
        if (m68020 && ((op >> 11) & 1)) { bitField(mode, reg); return; }
        // Memory, one bit, word
        if ((op >> 11) & 1) throw 0;
        if (mode < 2 || (mode == 7 && reg > 1)) throw 0;
        int type = (op >> 9) & 3;
        Ea e = ea(mode, reg, 2);
        uint32_t v = readEa(e, 2);
        v = shift(type, left, 2, 1, v);
        cyc -= 2;
        writeEa(e, 2, v);
        return;
    }
    int size = 1 << sizeBits;
    int type = (op >> 3) & 3;
    int count = (op & 0x20) ? int(d[(op >> 9) & 7] & 63) : (((op >> 9) & 7) ? ((op >> 9) & 7) : 8);
    uint32_t v = shift(type, left, size, count, d[reg]);
    d[reg] = (d[reg] & ~maskOf(size)) | v;
    cyc += size == 4 ? 4 : 2;
}

void M68000::shiftReg(int, bool, int, int, int) {}
int M68000::eaCycles(int, int, int) const { return 0; }

// ------------------------------------------------------------------ 68020 additions

void M68000::mulLong(int mode, int reg) {
    uint16_t ext = fetch16();
    if (mode == 1) throw 0;
    uint32_t src = readOp(mode, reg, 4);
    int dl = (ext >> 12) & 7, dh = ext & 7;
    bool sgn = ext & 0x800, quad = ext & 0x400;
    uint64_t r;
    if (sgn) r = uint64_t(int64_t(int32_t(src)) * int64_t(int32_t(d[dl])));
    else r = uint64_t(src) * uint64_t(d[dl]);
    sr &= uint16_t(~(N | Z | V | C));
    if (quad) {
        d[dh] = uint32_t(r >> 32);
        d[dl] = uint32_t(r);
        if (r >> 63) sr |= N;
        if (r == 0) sr |= Z;
    } else {
        uint32_t lo = uint32_t(r);
        bool ovf = sgn ? int64_t(r) != int64_t(int32_t(lo)) : (r >> 32) != 0;
        d[dl] = lo;
        if (ovf) sr |= V;
        nz(lo, 4);
    }
    cyc += 40;
}

void M68000::divLong(int mode, int reg) {
    uint16_t ext = fetch16();
    if (mode == 1) throw 0;
    uint32_t divisor = readOp(mode, reg, 4);
    int dq = (ext >> 12) & 7, dr = ext & 7;
    bool sgn = ext & 0x800, quad = ext & 0x400;
    if (divisor == 0) { sr &= uint16_t(~C); exception(5); return; }
    cyc += 70;
    sr &= uint16_t(~(N | Z | V | C));
    if (sgn) {
        int64_t dividend = quad ? int64_t(uint64_t(d[dr]) << 32 | d[dq]) : int64_t(int32_t(d[dq]));
        int64_t dv = int32_t(divisor);
        if (dividend == INT64_MIN && dv == -1) { sr |= V; return; }
        int64_t q = dividend / dv, rem = dividend % dv;
        if (q > INT32_MAX || q < INT32_MIN) { sr |= V; return; }
        if (dr != dq || !quad) d[dr] = uint32_t(int32_t(rem));
        d[dq] = uint32_t(int32_t(q));
        nz(d[dq], 4);
    } else {
        uint64_t dividend = quad ? (uint64_t(d[dr]) << 32 | d[dq]) : d[dq];
        uint64_t q = dividend / divisor, rem = dividend % divisor;
        if (q > 0xFFFFFFFFull) { sr |= V; return; }
        if (dr != dq || !quad) d[dr] = uint32_t(rem);
        d[dq] = uint32_t(q);
        nz(d[dq], 4);
    }
}

void M68000::bitField(int mode, int reg) {
    uint16_t op = ir;
    int type = (op >> 8) & 7;
    uint16_t ext = fetch16();
    int32_t offset = (ext & 0x800) ? int32_t(d[(ext >> 6) & 7]) : int32_t((ext >> 6) & 31);
    int width = (ext & 0x20) ? int(d[ext & 7] & 31) : (ext & 31);
    if (width == 0) width = 32;
    int dn = (ext >> 12) & 7;
    bool modifies = type == 2 || type == 4 || type == 6 || type == 7;
    if (mode == 1 || (mode == 7 && reg > (modifies ? 1 : 3)) || mode == 3 || mode == 4) throw 0;
    uint32_t wmask = width == 32 ? 0xFFFFFFFFu : ((1u << width) - 1);
    uint32_t field;                       // the field, right-aligned
    uint32_t insert = d[dn] & wmask;
    auto setFlags = [&](uint32_t f) {
        sr &= uint16_t(~(N | Z | V | C));
        if (f & (1u << (width - 1))) sr |= N;
        if (f == 0) sr |= Z;
    };
    auto apply = [&](uint32_t f) -> uint32_t {
        switch (type) {
            case 2: return ~f & wmask;    // BFCHG
            case 4: return 0;             // BFCLR
            case 6: return wmask;         // BFSET
            case 7: return insert;        // BFINS
            default: return f;
        }
    };
    if (mode == 0) {
        int off = offset & 31;
        uint32_t v = d[reg];
        uint32_t rot = (v << off) | (off ? v >> (32 - off) : 0);     // field at the top
        field = rot >> (32 - width);
        if (type == 7) setFlags(insert); else setFlags(field);
        if (modifies) {
            uint32_t nf = apply(field);
            uint32_t m = wmask << (32 - width);
            rot = (rot & ~m) | (nf << (32 - width));
            d[reg] = (rot >> off) | (off ? rot << (32 - off) : 0);
        }
    } else {
        Ea e = ea(mode, reg, 1);
        uint32_t addr = e.addr + uint32_t(offset >> 3);     // offset is signed
        int bitOff = offset & 7;
        int bytes = (bitOff + width + 7) / 8;
        uint64_t v = 0;
        for (int i = 0; i < bytes; i++) v = (v << 8) | rd8(addr + i);
        int total = bytes * 8;
        int shiftR = total - bitOff - width;
        field = uint32_t(v >> shiftR) & wmask;
        if (type == 7) setFlags(insert); else setFlags(field);
        if (modifies) {
            uint64_t nf = apply(field);
            uint64_t m = uint64_t(wmask) << shiftR;
            v = (v & ~m) | (nf << shiftR);
            for (int i = bytes - 1; i >= 0; i--) { wr8(addr + i, uint8_t(v)); v >>= 8; }
        }
    }
    switch (type) {
        case 1: d[dn] = field; break;                                       // BFEXTU
        case 3: d[dn] = (field & (1u << (width - 1))) ? (field | ~wmask) : field; break;   // BFEXTS
        case 5: {                                                           // BFFFO
            int n = 0;
            while (n < width && !(field & (1u << (width - 1 - n)))) n++;
            d[dn] = uint32_t(offset + n);
            break;
        }
        default: break;
    }
    cyc += 12;
}

void M68000::chk2(int mode, int reg, int size) {
    uint16_t ext = fetch16();
    if (mode < 2 || mode == 3 || mode == 4 || (mode == 7 && reg > 3)) throw 0;
    Ea e = ea(mode, reg, size);
    uint32_t lo, hi, v;
    bool isA = ext & 0x8000;
    int r = (ext >> 12) & 7;
    if (size == 1) { lo = rd8(e.addr); hi = rd8(e.addr + 1); }
    else if (size == 2) { lo = rd16(e.addr); hi = rd16(e.addr + 2); }
    else { lo = rd32(e.addr); hi = rd32(e.addr + 4); }
    uint32_t m = 0xFFFFFFFFu;
    if (isA) { lo = sext(lo, size); hi = sext(hi, size); v = a[r]; }
    else { m = maskOf(size); v = d[r] & m; }
    // In bounds when (v - lo) <= (hi - lo): right for signed and unsigned bounds alike.
    bool out = ((v - lo) & m) > ((hi - lo) & m);
    sr &= uint16_t(~(Z | C));
    if (v == lo || v == hi) sr |= Z;
    if (out) sr |= C;
    cyc += 18;
    if (out && (ext & 0x800)) exception(6);
}

void M68000::cas(int mode, int reg, int size) {
    uint16_t ext = fetch16();
    if (mode < 2 || (mode == 7 && reg > 1)) throw 0;
    Ea e = ea(mode, reg, size);
    uint32_t v = readEa(e, size);
    int dc = ext & 7, du = (ext >> 6) & 7;
    sub(d[dc], v, size, false, false);
    if (sr & Z) writeEa(e, size, d[du]);
    else d[dc] = (d[dc] & ~maskOf(size)) | (v & maskOf(size));
    cyc += 12;
}

void M68000::cas2(int size) {
    uint16_t e1 = fetch16(), e2 = fetch16();
    uint32_t a1 = (e1 & 0x8000) ? a[(e1 >> 12) & 7] : d[(e1 >> 12) & 7];
    uint32_t a2 = (e2 & 0x8000) ? a[(e2 >> 12) & 7] : d[(e2 >> 12) & 7];
    uint32_t v1 = size == 2 ? rd16(a1) : rd32(a1);
    uint32_t v2 = size == 2 ? rd16(a2) : rd32(a2);
    int dc1 = e1 & 7, du1 = (e1 >> 6) & 7, dc2 = e2 & 7, du2 = (e2 >> 6) & 7;
    sub(d[dc1], v1, size, false, false);
    if (sr & Z) sub(d[dc2], v2, size, false, false);
    if (sr & Z) {
        if (size == 2) { wr16(a1, uint16_t(d[du1])); wr16(a2, uint16_t(d[du2])); }
        else { wr32(a1, d[du1]); wr32(a2, d[du2]); }
    } else {
        uint32_t m = maskOf(size);
        d[dc1] = (d[dc1] & ~m) | (v1 & m);
        d[dc2] = (d[dc2] & ~m) | (v2 & m);
    }
    cyc += 24;
}

void M68000::packUnpk(bool pack) {
    uint16_t op = ir;
    int rx = op & 7, ry = (op >> 9) & 7;
    bool mem = op & 8;
    uint16_t adj = fetch16();
    if (pack) {
        uint16_t v;
        if (mem) {
            a[rx] -= 1; uint8_t lo = rd8(a[rx]);
            a[rx] -= 1; uint8_t hi = rd8(a[rx]);
            v = uint16_t((hi << 8 | lo) + adj);
        } else v = uint16_t(d[rx] + adj);
        uint8_t r = uint8_t(((v >> 4) & 0xF0) | (v & 0x0F));
        if (mem) { a[ry] -= (ry == 7) ? 2 : 1; wr8(a[ry], r); }
        else d[ry] = (d[ry] & 0xFFFFFF00) | r;
    } else {
        uint8_t b;
        if (mem) { a[rx] -= (rx == 7) ? 2 : 1; b = rd8(a[rx]); }
        else b = uint8_t(d[rx]);
        uint16_t v = uint16_t((((b & 0xF0) << 4) | (b & 0x0F)) + adj);
        if (mem) {
            a[ry] -= 1; wr8(a[ry], uint8_t(v));
            a[ry] -= 1; wr8(a[ry], uint8_t(v >> 8));
        } else d[ry] = (d[ry] & 0xFFFF0000) | v;
    }
    cyc += 8;
}

void M68000::rte020() {
    int format = rd16(a[7] + 6) >> 12;
    uint16_t nsr = rd16(a[7]);
    uint32_t npc = rd32(a[7] + 2);
    int words;
    switch (format) {
        case 0: words = 4; break;
        case 1: words = 4; break;
        case 2: words = 6; break;
        case 9: words = 10; break;
        case 0xA: words = 16; break;
        case 0xB: words = 46; break;
        default: exception(14); return;
    }
    a[7] += uint32_t(words * 2);
    setSR(nsr);
    if (format == 1) {
        // Throwaway frame: take the real one from the stack we are on now.
        rte020();
        return;
    }
    jumpTo(npc);
    cyc += 20;
}
