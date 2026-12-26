// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Toshiba TLCS-900/H, the Neo Geo Pocket's main processor: 32-bit registers in four banks, 24-bit addresses, and
// instructions made of a first byte (or more) that says what's worked on, and another for what's done to it.
#pragma once
#include <cstdint>

namespace gpem {

class Bus900 {
public:
    virtual ~Bus900() = default;
    virtual uint8_t read(uint32_t a) = 0; // 24 bits
    virtual void write(uint32_t a, uint8_t v) = 0;
    virtual void software(int n) = 0;     // SWI
    virtual void trap(uint32_t at) = 0;   // 1F, which is no instruction: our own BIOS is made of them
};

class Tlcs900 {
public:
    explicit Tlcs900(Bus900* bus) : bus_(bus) {}
    enum : uint8_t { CF = 1, NF = 2, VF = 4, HF = 0x10, ZF = 0x40, SF = 0x80 };
    void reset(uint32_t start, uint32_t stack);
    int step(); // returns how many states it takes, each two clocks, if it needn't wait for the memory
    // And what the last step did with it: bytes of code read, times that it went for anything else, how many of
    // those took a second go (odd places), and if it jumped, or is to do the same again (it's copying)
    int fetched = 0, went = 0, split = 0;
    bool jumped = false, again = false;
    uint32_t last = 0; // where it last read something that isn't code
    void interrupt(uint32_t to, int level); // takes it
    int mask() const { return sr >> 12 & 7; }
    bool ready() const { return !hold_; }   // to be interrupted: not straight after EI or RETI

    // By their codes: 0x30 is A of bank 3, 0xE0 A of the one in use, 0xFC the stack pointer
    uint32_t get(uint8_t code, int size);   // 0 a byte, 1 a word, 2 long
    void set(uint8_t code, int size, uint32_t v);
    void push(uint32_t v, int size) { reg_[4][3] -= 1u << size; store(reg_[4][3], size, v); }
    uint32_t pop(int size) { const uint32_t v = load(reg_[4][3], size); reg_[4][3] += 1u << size; return v; }
    uint32_t load(uint32_t a, int size);
    void store(uint32_t a, int size, uint32_t v);

    uint32_t pc = 0;
    uint16_t sr = 0xF800;                   // flags in the lower half; above them the bank, and the mask for interrupts
    bool halted = false;
    struct { uint32_t from = 0, to = 0; uint16_t left = 0; uint8_t how = 0; } dma[4]; // LDC reaches them

    template <class S> void state(S& s) { s(pc); s(sr); s(halted); s(dma); s(reg_); s(other_); s(nest_); s(hold_); }

private:
    Bus900* bus_;
    uint32_t reg_[5][4] = {};               // the banks, and then XIX XIY XIZ XSP
    uint8_t other_ = 0;                     // F'
    uint16_t nest_ = 0;
    bool hold_ = false;
    int cycles_ = 0;

    uint32_t* find(uint8_t code);
    static uint8_t code8(int r) { return uint8_t(0xE0 | (r >> 1) << 2 | (r & 1 ? 0 : 1)); } // W A B C D E H L
    static uint8_t code16(int r) { return uint8_t((r & 4 ? 0xF0 : 0xE0) | (r & 3) << 2); }  // and of 32
    static uint8_t codeOf(int r, int size) { return size ? code16(r) : code8(r); }
    uint32_t next() { fetched++; return bus_->read(pc++ & 0xFFFFFF); }
    uint32_t next(int size);
    bool when(int cc) const;
    void flags(uint8_t clear, uint8_t set) { sr = uint16_t((sr & ~clear) | set); }
    uint32_t sum(int op, int size, uint32_t a, uint32_t b);
    uint32_t bump(int size, uint32_t a, uint32_t by, bool up);
    uint32_t shift(int op, int size, uint32_t v, int n);
    void times(int kind, int size, uint8_t to, uint32_t by);
    void bit(int op, int size, uint32_t v, int n); // those that give C, or Z
    uint32_t address(int mode, int& cycles);
    void source(uint32_t a, int size, int first);
    void target(uint32_t a, int first);
    void onRegister(uint8_t code, int size);
    void block(int op, int size, int first);
    void direct(int op);
    void run();
};

} // namespace gpem
