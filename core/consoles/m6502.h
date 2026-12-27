// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// MOS 6502 / 6510 CPU core (NMOS), including the stable undocumented
// opcodes many C64 games use. Shared by the C64 and future 6502 machines
// (VIC-20, Atari 800, BBC Micro).
//
// Every clock cycle of an instruction is exactly one bus access, including
// the 6502's dummy reads and writes, so a machine that advances its chips
// inside read()/write() is cycle exact: a device sees each access on the
// cycle the real CPU makes it. step() returns the number of cycles used.
#pragma once
#include <cstdint>

class Bus6502 {
public:
    virtual ~Bus6502() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t v) = 0;
};

// What lets a read miss out the bus (M6502::quick): where each 256-byte page
// is (null: ask the bus), and the clock, which may be counted on without the
// bus as far as the cycle before `due`.
struct QuickBus {
    const uint8_t* page[256] = {};
    uint64_t cycles = 0, due = 0;
};

class M6502 {
public:
    explicit M6502(Bus6502* bus) : bus(bus) {}
    void reset();
    // Execute one instruction (or take a pending interrupt); returns cycles.
    int step();
    void nmi() { nmiPending = true; }
    // The SO pin (used by the 1541's "byte ready" line) sets the V flag.
    void setOverflow() { P |= FV; }
    // RDY held the CPU for a cycle before its pending read: interrupt
    // sampling carries on meanwhile.
    void stalled() { waited = true; irqSeen = irqLine; nmiSeen = nmiPending; poll(); }

    uint8_t A = 0, X = 0, Y = 0, S = 0xFD, P = 0x24;
    uint16_t PC = 0;
    bool irqLine = false;        // level-triggered IRQ input, set by the machine
    bool nmiPending = false;     // set on an NMI edge, cleared when taken
    bool jammed = false;         // a JAM opcode halted the CPU

    // Cycle-exact interrupt recognition: the lines are sampled every cycle
    // and an interrupt is taken after an instruction only if it was present
    // before its last cycle. The machine must update irqLine / nmiPending
    // while it advances inside read()/write(). Without it (exact = false)
    // interrupts are checked between instructions.
    bool exact = false;
    QuickBus* quick = nullptr;
    // 65C02 (Apple IIe enhanced / IIc): new instructions, no undocumented
    // opcodes (they're NOPs), fixed JMP (ind), D cleared by interrupts.
    bool cmos = false;
    // The NES's has no decimal mode, though it has the flag.
    bool decimal = true;
    // The Rockwell bit instructions (RMB/SMB/BBR/BBS); the 65SC12 (BBC Master) lacks them.
    bool rockwell = true;
    bool takeIrq = false, takeNmi = false;   // decided at the end of the last instruction

    enum : uint8_t { FC = 0x01, FZ = 0x02, FI = 0x04, FD = 0x08, FB = 0x10, FU = 0x20, FV = 0x40, FN = 0x80 };

    // Everything but the bus, for a save state (added for Kilobyte Console)
    template <class S> void state(S& s) {
        s(A); s(X); s(Y); s(this->S); s(P); s(PC); s(irqLine); s(nmiPending); s(jammed); s(takeIrq); s(takeNmi);
        s(irqSeen); s(nmiSeen); s(irqPoll); s(nmiPoll);
    }

private:
    Bus6502* bus;
    int cycles = 0;
    bool waited = false;                     // stalled, lately
    bool irqSeen = false, nmiSeen = false;   // line levels at the end of the previous cycle
    bool irqPoll = false, nmiPoll = false;   // what the current cycle sampled

    inline void poll() { irqPoll = irqSeen && !(P & FI); nmiPoll = nmiSeen; }
    inline void sampled() { irqSeen = irqLine; nmiSeen = nmiPending; cycles++; }
    inline uint8_t rd(uint16_t a) {
        poll();
        const uint8_t* p = quick ? quick->page[a >> 8] : nullptr;
        uint8_t v;
        if (p && quick->cycles + 1 < quick->due) { quick->cycles++; v = p[a & 0xFF]; }
        else v = bus->read(a);
        sampled();
        return v;
    }
    inline void wr(uint16_t a, uint8_t v) { poll(); bus->write(a, v); sampled(); }
    inline uint8_t fetch() { return rd(PC++); }
    inline void dummyPC() { rd(PC); }
    inline void push(uint8_t v) { wr(0x100 | S, v); S--; }
    inline uint8_t pop() { S++; return rd(0x100 | S); }
    inline void setNZ(uint8_t v) { P = (P & ~(FN | FZ)) | (v & FN) | (v ? 0 : FZ); }

    // The cycle that carries into the high byte. The NMOS 6502 reads from the
    // address as it stands (the wrong page if it crosses one: a device there
    // sees the access, and a slow one stretches it); the CMOS ones read the
    // instruction's last byte again.
    void fixUp(uint16_t wrong, uint16_t right) { rd(cmos && wrong != right ? uint16_t(PC - 1) : wrong); }

    // Addressing: each returns the effective address after the cycles that
    // precede the data access. `wrMode` forces the dummy read of indexed
    // modes (writes and read-modify-write never shortcut a page crossing).
    uint16_t zp() { return fetch(); }
    uint16_t zpi(uint8_t i) { uint8_t z = fetch(); rd(z); return uint8_t(z + i); }
    uint16_t abs_() { uint16_t lo = fetch(); return lo | (fetch() << 8); }
    uint16_t absi(uint8_t i, bool wrMode) {
        uint16_t lo = fetch(), hi = fetch() << 8;
        uint16_t a = (hi | lo) + i;
        uint16_t wrong = hi | ((lo + i) & 0xFF);
        if (wrMode || wrong != a) fixUp(wrong, a);
        return a;
    }
    uint16_t indx() {
        uint8_t z = fetch(); rd(z); z += X;
        uint16_t lo = rd(z);
        return lo | (rd(uint8_t(z + 1)) << 8);
    }
    uint16_t indy(bool wrMode) {
        uint8_t z = fetch();
        uint16_t lo = rd(z), hi = rd(uint8_t(z + 1)) << 8;
        uint16_t a = (hi | lo) + Y;
        uint16_t wrong = hi | ((lo + Y) & 0xFF);
        if (wrMode || wrong != a) fixUp(wrong, a);
        return a;
    }
    // The unstable "SH?" stores: the high byte written is ANDed with H+1, and
    // a page crossing puts that value on the high address lines.
    void shStore(uint16_t base, uint8_t idx, uint8_t val);

    void adc(uint8_t v);
    void sbc(uint8_t v);
    void cmp(uint8_t r, uint8_t v);
    uint8_t asl(uint8_t v);
    uint8_t lsr(uint8_t v);
    uint8_t rol(uint8_t v);
    uint8_t ror(uint8_t v);
    void branch(bool cond);
    void interrupt(bool brk, bool nmiSource);
    uint8_t rmwOp(int op, uint8_t v);
    bool cmosStep(uint8_t op);
};
