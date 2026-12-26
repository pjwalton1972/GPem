// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Zilog Z80 CPU core.
// Shared by every Z80-based machine (ZX Spectrum, Amstrad CPC, MSX...).
#pragma once
#include <cstdint>

class Z80Bus {
public:
    virtual ~Z80Bus() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t v) = 0;
    virtual uint8_t in(uint16_t port) = 0;
    virtual void out(uint16_t port, uint8_t v) = 0;
    // Opcode fetch (M1). The ZX81's video circuit uses it to read the
    // characters of the screen while feeding the processor a NOP.
    virtual uint8_t fetchOpcode(uint16_t addr) { return read(addr); }
    // RETI (ED 4D) was executed: Z80 peripherals end their interrupt service.
    virtual void reti() {}
};

class Z80 {
public:
    explicit Z80(Z80Bus* bus);

    void reset();
    // Execute one instruction. Returns T-states used and adds them to `t`.
    int step();
    // Raise a maskable interrupt (data bus value for IM2/IM0). Returns
    // T-states used, or 0 if the interrupt was not accepted.
    int interrupt(uint8_t dataBus = 0xFF);
    int nmi();

    // Registers (public so machines can load/save snapshots).
    uint8_t A = 0xFF, F = 0xFF;
    uint16_t BC = 0, DE = 0, HL = 0;
    uint8_t A_ = 0, F_ = 0;
    uint16_t BC_ = 0, DE_ = 0, HL_ = 0;
    uint16_t IX = 0, IY = 0, SP = 0xFFFF, PC = 0, WZ = 0;
    uint8_t I = 0, R = 0;
    bool iff1 = false, iff2 = false, halted = false;
    uint8_t im = 0;
    bool eiDelay = false;   // interrupts blocked for one instruction after EI

    // T-state counter, owned by the machine (it rewinds it every frame).
    int32_t t = 0;
    // Opcode fetches (R register increments), for .RZX playback.
    uint32_t m1Count = 0;

private:
    Z80Bus* bus;
    int xm = 0;             // index mode: 0 = HL, 1 = IX, 2 = IY
    int extra = 0;          // extra T-states for the current instruction

    // flag helpers
    static uint8_t sz53[256], sz53p[256], parity[256];
    static bool tablesReady;
    static void initTables();

    inline uint8_t rd(uint16_t a) { return bus->read(a); }
    inline void wr(uint16_t a, uint8_t v) { bus->write(a, v); }
    inline uint8_t in(uint16_t port) { return bus->in(port); }
    inline void out(uint16_t port, uint8_t v) { bus->out(port, v); }
    inline uint8_t fetch() { return rd(PC++); }
    inline uint16_t fetch16() { uint16_t lo = fetch(); return lo | (fetch() << 8); }
    inline uint16_t rd16(uint16_t a) { return rd(a) | (rd(a + 1) << 8); }
    inline void wr16(uint16_t a, uint16_t v) { wr(a, v & 0xFF); wr(a + 1, v >> 8); }
    inline void push(uint16_t v) { SP -= 2; wr16(SP, v); }
    inline uint16_t pop() { uint16_t v = rd16(SP); SP += 2; return v; }
    inline void incR() { R = (R & 0x80) | ((R + 1) & 0x7F); m1Count++; }

    uint16_t& HLx() { return xm == 0 ? HL : (xm == 1 ? IX : IY); }
    uint16_t addrHL();                 // (HL) or (IX+d)/(IY+d)
    uint8_t getRegX(int r);            // index-aware (H->IXh)
    void setRegX(int r, uint8_t v);
    uint8_t getRegRaw(int r);          // never index-aware, r != 6
    void setRegRaw(int r, uint8_t v);
    uint16_t getRP(int p);
    void setRP(int p, uint16_t v);
    uint16_t getRP2(int p);
    void setRP2(int p, uint16_t v);
    bool cond(int y);

    void alu(int op, uint8_t v);
    uint8_t inc8(uint8_t v);
    uint8_t dec8(uint8_t v);
    void add16(uint16_t& dst, uint16_t v);
    void adc16(uint16_t v);
    void sbc16(uint16_t v);
    uint8_t rot(int op, uint8_t v);
    void bit(int n, uint8_t v, uint8_t xy);
    void daa();

    int execMain(uint8_t op);
    int execCB();
    int execED();
};
