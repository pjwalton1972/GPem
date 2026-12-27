// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Motorola 68000 CPU, from Kilobyte. Instruction-level
// emulation with the 68000's documented cycle counts, address errors with their
// group 0 stack frames, privilege and trace exceptions, and autovectored or
// vectored interrupts. Checked there against the SingleStepTests 68000 suite.
#pragma once
#include <cstdint>

class Bus68k {
public:
    virtual ~Bus68k() = default;
    // 24-bit addresses; word accesses are always even.
    virtual uint8_t read8(uint32_t a) = 0;
    virtual uint16_t read16(uint32_t a) = 0;
    virtual void write8(uint32_t a, uint8_t v) = 0;
    virtual void write16(uint32_t a, uint16_t v) = 0;
    // Interrupt acknowledge for `level`: the vector number, or AUTOVECTOR.
    virtual int iack(int level) { (void)level; return AUTOVECTOR; }
    virtual void resetDevices() {}
    static constexpr int AUTOVECTOR = -1;
    // Set when a device asserts a bus error for the access in progress.
    bool busError = false;
    // Function code of the access in progress (1/2 user data/program, 5/6
    // supervisor data/program); set by the CPU before each access.
    uint8_t fc = 0;
};

class M68000 {
public:
    explicit M68000(Bus68k* b) : bus(b) {}
    void reset();
    // Execute one instruction or take an exception; returns the clock cycles used.
    int step();
    void setIpl(int level) { ipl = level & 7; }

    enum : uint16_t { C = 1, V = 2, Z = 4, N = 8, X = 16, S = 0x2000, T = 0x8000 };

    uint32_t d[8] = {}, a[8] = {};       // a[7] is the active stack pointer
    uint32_t usp = 0, ssp = 0;           // the inactive one is kept here
    uint32_t pc = 0;
    uint16_t sr = 0x2700;
    bool stopped = false, halted = false;
    int ipl = 0;

    // 68010 mode: vector base register, SFC/DFC, MOVEC/MOVES/RTD/MOVE from CCR,
    // a format word in every exception frame, and restartable bus errors with
    // the 29-word format 8 frame.
    // 68008: an 8-bit data bus, so every word access takes two bus cycles.
    bool m68008 = false;
    bool m68010 = false;
    uint32_t vbr = 0;
    uint8_t sfc = 0, dfc = 0;

    // 68020 mode (also sets m68010): the full extension word addressing modes
    // with scaled indexes and memory indirection, 32-bit branches, MULx.L/DIVx.L,
    // bit fields, CAS/CAS2, CHK2/CMP2, PACK/UNPK, TRAPcc, EXTB, LINK.L, CACR,
    // format 2 exception frames, and data accesses at any alignment.
    bool m68020 = false;
    // 68000: a bus error fetching the first word at a jump's target is reported
    // as the real chip does (it prefetches inside the jump): the frame holds the
    // jump's opcode and a PC relative to the jump, and a JSR hasn't pushed yet.
    // The Lisa's operating systems restart such faults to swap code in.
    bool prefetchFaults = false;
    uint32_t cacr = 0, caar = 0, msp = 0;

    // The Mega Drive doesn't let TAS write to memory.
    bool tasReads = false;
    // How far into the instruction it is, for what's on the bus.
    int elapsed() const { return cyc; }
    template <class S_> void state(S_& s) {
        s(d); s(a); s(usp); s(ssp); s(pc); s(sr); s(stopped); s(halted); s(ipl); s(ir); s(instrPc); s(prevPc); s(prevIr); s(nmiSeen);
        ipl &= 7;
    }

    uint16_t getSR() const { return sr; }
    void setSR(uint16_t v);
    uint32_t getUSP() const { return (sr & S) ? usp : a[7]; }
    uint32_t getSSP() const { return (sr & S) ? a[7] : ssp; }
    void setUSP(uint32_t v) { if (sr & S) usp = v; else a[7] = v; }
    void setSSP(uint32_t v) { if (sr & S) a[7] = v; else ssp = v; }

private:
    Bus68k* bus;
    int cyc = 0;
    uint16_t ir = 0;                     // the instruction word
    uint32_t instrPc = 0;                // where the instruction started
    uint32_t prevPc = 0;                 // the instruction before
    uint16_t prevIr = 0;
    int pendingIpl = 0;
    bool nmiSeen = false;
    int fcOverride = -1;                 // MOVES: SFC or DFC for the access
    uint32_t saveD[8] = {}, saveA[8] = {};   // 68010: registers as the instruction began
    uint32_t berrPc = 0;                 // 68010: PC when the bus error struck

    struct AddrError { uint32_t addr; bool write; bool instr; int vector = 3; };

    // Memory
    void checkBus(uint32_t a, bool write) {
        if (bus->busError) { bus->busError = false; throw AddrError{a, write, false, 2}; }
    }
    void dataFc() { bus->fc = uint8_t(fcOverride >= 0 ? fcOverride : (sr & S) ? 5 : 1); }
    uint8_t rd8(uint32_t a) { cyc += 4; dataFc(); uint8_t v = bus->read8(a & 0xFFFFFF); checkBus(a, false); return v; }
    uint16_t rd16(uint32_t a);
    uint32_t rd32(uint32_t a);
    void wr8(uint32_t a, uint8_t v) { cyc += 4; dataFc(); bus->write8(a & 0xFFFFFF, v); checkBus(a, true); }
    void wr16(uint32_t a, uint16_t v);
    void wr32(uint32_t a, uint32_t v);
    uint16_t fetch16();
    uint32_t fetch32();

    // Effective addresses: size 1, 2 or 4
    struct Ea { int mode, reg; uint32_t addr; };
    Ea ea(int mode, int reg, int size);
    uint32_t readEa(const Ea& e, int size);
    void writeEa(const Ea& e, int size, uint32_t v);
    uint32_t readOp(int mode, int reg, int size) { Ea e = ea(mode, reg, size); return readEa(e, size); }
    int eaCycles(int mode, int reg, int size) const;

    void push16(uint16_t v) { a[7] -= 2; wr16(a[7], v); }
    void push32(uint32_t v) { a[7] -= 4; wr32(a[7], v); }
    uint16_t pop16() { uint16_t v = rd16(a[7]); a[7] += 2; return v; }
    uint32_t pop32() { uint32_t v = rd32(a[7]); a[7] += 4; return v; }

    // Flags
    void nz(uint32_t v, int size);
    void flag(uint16_t f, bool on) { if (on) sr |= f; else sr &= uint16_t(~f); }
    bool cond(int c) const;
    uint32_t add(uint32_t s, uint32_t d, int size, bool withX, bool setX);
    uint32_t sub(uint32_t s, uint32_t d, int size, bool withX, bool setX);
    uint32_t sbcd(uint32_t dst, uint32_t s);
    void jumpTo(uint32_t target);
    static int divuCycles(uint32_t dividend, uint16_t divisor);
    static int divsCycles(int32_t dividend, int16_t divisor);

    void exception(int vector);
    void pushFrame(int vector, uint32_t retPc, uint16_t oldSr);
    uint32_t vectorAddr(int vector) const { return vbr + uint32_t(vector) * 4; }
    void addressError(const AddrError& e);
    void privilege() { pc = instrPc; exception(8); }
    void illegal() { pc = instrPc; exception(4); }

    void execute();
    uint32_t indexValue(uint16_t ext);
    uint32_t fullExtension(uint32_t base, uint16_t ext, bool pcBase);
    void mulLong(int mode, int reg);
    void divLong(int mode, int reg);
    void bitField(int mode, int reg);
    void chk2(int mode, int reg, int size);
    void cas(int mode, int reg, int size);
    void cas2(int size);
    void packUnpk(bool pack);
    void rte020();
    void group0();   // immediate, bit ops, MOVEP
    void group4();   // misc
    void group5();   // ADDQ, SUBQ, Scc, DBcc
    void group6();   // branches
    void group8();   // OR, DIV, SBCD
    void group9D(bool add);   // ADD/SUB family
    void groupB();   // CMP, EOR
    void groupC();   // AND, MUL, ABCD, EXG
    void groupE();   // shifts
    void shiftReg(int type, bool left, int size, int count, int reg);
    uint32_t shift(int type, bool left, int size, int count, uint32_t v);
};
