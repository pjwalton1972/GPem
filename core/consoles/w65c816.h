// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// WDC 65C816: the 16-bit 6502 in the Apple IIGS. 24-bit addresses (program
// and data bank registers), 8/16-bit accumulator and index registers (the M
// and X flags), a movable direct page and a 16-bit stack, and the 6502
// emulation mode it starts in. Cycles are counted per bus access plus the
// internal operation cycles. Checked against the SingleStepTests 65816 suite
// (tests/sst816.cpp). WDM (opcode 42) calls the bus's wdm() hook.
#pragma once
#include <cstdint>

class Bus65816 {
public:
    virtual ~Bus65816() = default;
    virtual uint8_t read(uint32_t addr) = 0;          // 24-bit address
    virtual void write(uint32_t addr, uint8_t v) = 0;
    virtual void idle() {}                            // an internal cycle
    // WDM: the byte after the opcode; return true if handled (an emulator trap).
    virtual bool wdm(uint8_t) { return false; }
    // Set while the CPU reads an interrupt or reset vector (the VPB pin).
    bool vectorPull = false;
};

class W65C816 {
public:
    explicit W65C816(Bus65816* b) : bus(b) {}
    void reset();
    // One instruction (or an interrupt); returns the cycles used.
    int step();

    enum : uint8_t { FC = 0x01, FZ = 0x02, FI = 0x04, FD = 0x08, FX = 0x10, FM = 0x20, FV = 0x40, FN = 0x80 };
    uint16_t A = 0, X = 0, Y = 0, S = 0x1FF, D = 0, PC = 0;
    uint8_t DBR = 0, PBR = 0, P = 0x34;
    bool E = true;
    bool irqLine = false, nmiPending = false;
    bool stopped = false, waiting = false;

    // Everything but the bus, for a save state (added for Kilobyte Console)
    template <class T> void state(T& s) {
        s(A); s(X); s(Y); s(S); s(D); s(PC); s(DBR); s(PBR); s(P); s(E); s(irqLine); s(nmiPending); s(stopped); s(waiting);
        normalise();
    }
    // After a register load from outside (save states, tests): keep E/M/X consistent.
    void normalise();

private:
    Bus65816* bus;
    int cyc = 0;

    bool m8() const { return P & FM; }
    bool x8() const { return P & FX; }
    uint8_t rd(uint32_t a) { cyc++; return bus->read(a & 0xFFFFFF); }
    void wr(uint32_t a, uint8_t v) { cyc++; bus->write(a & 0xFFFFFF, v); }
    void io() { cyc++; bus->idle(); }
    uint8_t fetch() { uint8_t v = rd(uint32_t(PBR) << 16 | PC); PC++; return v; }
    uint16_t fetch16() { uint16_t lo = fetch(); return uint16_t(lo | fetch() << 8); }

    // Stack: the 6502 instructions stay in page 1 in emulation mode; the new
    // ones (PEA, JSL...) use all 16 bits and fix the page afterwards.
    void push(uint8_t v) {
        wr(S, v);
        if (E) S = uint16_t(0x100 | ((S - 1) & 0xFF)); else S--;
    }
    uint8_t pull() {
        if (E) S = uint16_t(0x100 | ((S + 1) & 0xFF)); else S++;
        return rd(S);
    }
    void pushN(uint8_t v) { wr(S, v); S--; }
    uint8_t pullN() { S++; return rd(S); }
    void fixStack() { if (E) S = uint16_t(0x100 | (S & 0xFF)); }

    void setNZ8(uint8_t v) { P = uint8_t((P & ~(FN | FZ)) | (v & 0x80) | (v ? 0 : FZ)); }
    void setNZ16(uint16_t v) { P = uint8_t((P & ~(FN | FZ)) | ((v >> 8) & 0x80) | (v ? 0 : FZ)); }
    void setP(uint8_t v);

    // Effective addresses. `bank0` means a 16-bit value's high byte wraps within bank 0.
    struct Ea { uint32_t a; bool bank0; };
    uint32_t dpBase(uint8_t off) { if (D & 0xFF) io(); return uint32_t((D + off) & 0xFFFF); }
    Ea eaDp() { uint8_t o = fetch(); return {dpBase(o), true}; }
    Ea eaDpIdx(uint16_t idx);
    Ea eaAbs() { uint16_t a = fetch16(); return {uint32_t(DBR) << 16 | a, false}; }
    Ea eaAbsIdx(uint16_t idx, bool write);
    Ea eaLong() { uint32_t a = fetch16(); a |= uint32_t(fetch()) << 16; return {a, false}; }
    Ea eaLongX() { Ea e = eaLong(); e.a = (e.a + X) & 0xFFFFFF; return e; }
    uint16_t dpPointer(uint32_t at);
    Ea eaDpInd() { uint8_t o = fetch(); uint32_t at = dpBase(o); return {uint32_t(DBR) << 16 | dpPointer(at), false}; }
    Ea eaDpIndX();
    Ea eaDpIndY(bool write);
    Ea eaDpIndLong(bool indexY);
    Ea eaSr() { uint8_t o = fetch(); io(); return {uint32_t((S + o) & 0xFFFF), true}; }
    Ea eaSrIndY();

    uint8_t rd8(const Ea& e) { return rd(e.a); }
    uint32_t next(const Ea& e) const { return e.bank0 ? ((e.a + 1) & 0xFFFF) : ((e.a + 1) & 0xFFFFFF); }
    uint16_t rd16(const Ea& e) { uint16_t lo = rd(e.a); return uint16_t(lo | rd(next(e)) << 8); }
    void wr16(const Ea& e, uint16_t v) { wr(e.a, uint8_t(v)); wr(next(e), uint8_t(v >> 8)); }

    // Operations on a value read through an addressing mode (width from M or X).
    void opM(int op, const Ea& e);
    void opMImm(int op);
    void doM(int op, uint16_t v);
    void rmw(int op, const Ea& e);
    uint16_t rmwOp(int op, uint16_t v, bool w8);
    void adc(uint16_t v);
    void sbc(uint16_t v);
    void cmp(uint16_t r, uint16_t v, bool w8);
    void branch(bool take);
    void interrupt(uint16_t vecNative, uint16_t vecEmu, bool brk);
    void execute(uint8_t op);
};
