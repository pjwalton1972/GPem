// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// NEC V30MZ, the WonderSwan's processor: an 80186 that takes a cycle or two for most things. What its
// manual leaves undefined is as Fredrik Ahlström's test programs found it on real consoles.
#pragma once
#include <cstdint>

namespace gpem {

class BusV30 {
public:
    virtual ~BusV30() = default;
    virtual uint8_t read(uint32_t a) = 0; // 20 bits
    virtual void write(uint32_t a, uint8_t v) = 0;
    virtual uint8_t in(uint16_t port) = 0;
    virtual void out(uint16_t port, uint8_t v) = 0;
    virtual uint8_t vector() = 0;         // of the interrupt that's asking
};

class V30MZ {
public:
    V30MZ(BusV30* bus, bool colour) : bus_(bus), colour_(colour) {}
    void reset() { *this = V30MZ(bus_, colour_); }
    int step(); // an instruction, a round of a repeated one, or an interrupt; returns its cycles
    bool irq = false, halted = false;

    enum { AX, CX, DX, BX, SP, BP, SI, DI };
    enum { ES, CS, SS, DS };
    enum : uint16_t { CF = 1, PF = 4, AF = 0x10, ZF = 0x40, SF = 0x80, TF = 0x100, IF = 0x200, DF = 0x400, OF = 0x800 };
    uint16_t r[8] = {}, sr[4] = {0, 0xFFFF, 0, 0}, ip = 0, f = 0xF002;

    template <class S> void state(S& s) { s(irq); s(halted); s(r); s(sr); s(ip); s(f); s(hold_); s(again_); s(last8_); s(last16_); }

private:
    BusV30* bus_;
    bool colour_;                         // the Color's differs in one flag
    bool hold_ = false;                   // no interrupt before the next instruction
    bool again_ = false;                  // in the middle of a repeated one
    bool last8_ = false, last16_ = false; // whether the last products of each size overflowed: divisions show it
    int cycles_ = 0, over_ = -1, rep_ = 0;
    uint8_t rm_ = 0;                      // the byte that says which operands
    uint16_t seg_ = 0, at_ = 0;

    uint8_t rd(uint16_t s, uint16_t a) { return bus_->read(((uint32_t(s) << 4) + a) & 0xFFFFF); }
    void wr(uint16_t s, uint16_t a, uint8_t v) { bus_->write(((uint32_t(s) << 4) + a) & 0xFFFFF, v); }
    uint16_t rd16(uint16_t s, uint16_t a) { cycles_ += a & 1; const uint8_t lo = rd(s, a); return uint16_t(lo | rd(s, uint16_t(a + 1)) << 8); }
    void wr16(uint16_t s, uint16_t a, uint16_t v) { cycles_ += a & 1; wr(s, a, uint8_t(v)); wr(s, uint16_t(a + 1), uint8_t(v >> 8)); }
    uint8_t next() { return rd(sr[CS], ip++); }
    uint16_t next16() { const uint8_t lo = next(); return uint16_t(lo | next() << 8); }
    void push(uint16_t v) { r[SP] -= 2; wr16(sr[SS], r[SP], v); }
    uint16_t pop() { const uint16_t v = rd16(sr[SS], r[SP]); r[SP] += 2; return v; }
    uint16_t in16(uint16_t p) { cycles_ += p & 1; const uint8_t lo = bus_->in(p); return uint16_t(lo | bus_->in(uint16_t(p + 1)) << 8); }
    void out16(uint16_t p, uint16_t v) { cycles_ += p & 1; bus_->out(p, uint8_t(v)); bus_->out(uint16_t(p + 1), uint8_t(v >> 8)); }
    void go(uint16_t to) { ip = to; cycles_ += to & 1; }
    void interrupt(int n);

    uint8_t r8(int i) const { return uint8_t(i < 4 ? r[i] : r[i - 4] >> 8); }
    void set8(int i, uint8_t v) { if (i < 4) r[i] = uint16_t((r[i] & 0xFF00) | v); else r[i - 4] = uint16_t((r[i - 4] & 0xFF) | v << 8); }
    uint16_t base(int s) const { return sr[over_ >= 0 ? over_ : s]; }
    void operand(bool always = false);
    bool isReg() const { return rm_ >= 0xC0; }
    int reg() const { return rm_ >> 3 & 7; }
    uint16_t get(bool wide) { return isReg() ? (wide ? r[rm_ & 7] : r8(rm_ & 7)) : wide ? rd16(seg_, at_) : rd(seg_, at_); }
    void put(bool wide, uint16_t v) {
        if (isReg()) { if (wide) r[rm_ & 7] = v; else set8(rm_ & 7, uint8_t(v)); }
        else if (wide) wr16(seg_, at_, v); else wr(seg_, at_, uint8_t(v));
    }
    void take(int regs, int mem) { cycles_ += isReg() ? regs : mem; }

    bool is(uint16_t x) const { return f & x; }
    void flag(uint16_t x, bool on) { f = uint16_t(on ? f | x : f & ~x); }
    void szp(bool wide, uint32_t v);
    uint16_t sum(int op, bool wide, uint32_t a, uint32_t b);
    uint16_t shift(int op, bool wide, uint32_t v, int n);
    uint16_t bump(bool wide, uint16_t v, int by);
    bool when(int c) const;
    void group3(bool wide);
    void group5(bool wide);
    bool divide(bool wide, bool isSigned, uint32_t by);
    void failed(bool wide, bool zero);
    void string(uint8_t op);
    void run(uint8_t op);
};

} // namespace gpem
