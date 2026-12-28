// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The ARM7TDMI, as the Game Boy Advance has it: each instruction as a whole, with the bus told of every access in order,
// and whether it follows on from the last.
#pragma once
#include "../arm9.h"

namespace gpem {

struct Arm7Bus {
    virtual ~Arm7Bus() = default;
    virtual u32 fetch(u32 a, bool thumb, bool next) = 0;
    virtual u32 load(u32 a, u32 bytes, bool next) = 0;   // not turned round, if it's between places
    virtual void store(u32 a, u32 v, u32 bytes, bool next) = 0;
    virtual void idle(u32 n) = 0;
    virtual bool call(u32 n) = 0;                        // SWI: whether it's been dealt with
};

class Arm7 {
public:
    enum Mode : u32 { USR = 0x10, FIQ = 0x11, IRQ = 0x12, SVC = 0x13, ABT = 0x17, UND = 0x1B, SYS = 0x1F };
    explicit Arm7(Arm7Bus& b) : bus_(b) {}
    void reset();
    void step(bool interrupt);
    void jump(u32 to, bool thumb) { thumb_ = thumb; r[15] = to; fill(); }
    u32 r[16] = {};
    u32 cpsr() const { return u32(n_) << 31 | u32(z_) << 30 | u32(c_) << 29 | u32(v_) << 28 | u32(noIrq_) << 7 | u32(noFiq_) << 6 | u32(thumb_) << 5 | mode_; }
    void setCpsr(u32 v);
    u32 bankOf(u32 mode) const { return mode == FIQ ? 1 : mode == IRQ ? 2 : mode == SVC ? 3 : mode == ABT ? 4 : mode == UND ? 5 : 0; }
    void setStack(u32 mode, u32 v) { if (bankOf(mode) == bankOf(mode_)) r[13] = v; else sp_[bankOf(mode)] = v; }
    u32 ahead() const { return pipe_[1]; } // what's on the bus when nothing answers
    bool thumb() const { return thumb_; }
    template <class S> void state(S& s) {
        s(r); s(n_); s(z_); s(c_); s(v_); s(noIrq_); s(noFiq_); s(thumb_); s(mode_); s(sp_); s(lr_); s(spsr_); s(low_); s(fast_); s(pipe_); s(next_);
        if ((mode_ & 0x1F) < 0x10) mode_ = SYS;
        mode_ &= 0x1F;
    }

private:
    void fill();
    void enter(u32 mode, u32 vector, u32 back);
    void arm(u32 op);
    void thumb(u32 op);
    bool passes(u32 cond) const;
    void bank(u32 to);
    u32 shifted(u32 kind, u32 v, u32 by, bool fixed, bool& carry) const;
    u32 add(u32 a, u32 b, u32 c, bool flags);
    void nz(u32 v) { n_ = v >> 31; z_ = !v; }
    void sums(u32 op, bool flags, u32 rd, u32 a, u32 b, bool carry);
    u32 word(u32 a, bool next = false) { const u32 v = bus_.load(a, 4, next); const u32 by = (a & 3) * 8; return by ? v >> by | v << (32 - by) : v; }
    u32 half(u32 a) { const u32 v = bus_.load(a, 2, false) & 0xFFFF; return a & 1 ? v >> 8 | v << 24 : v; }
    u32 signedHalf(u32 a) { return a & 1 ? static_cast<u32>(static_cast<int8_t>(bus_.load(a, 1, false))) : static_cast<u32>(static_cast<int16_t>(bus_.load(a, 2, false))); }
    void times(u32 by, bool sign);
    void many(u32 op);
    u32& user(u32 n);

    Arm7Bus& bus_;
    bool n_ = false, z_ = false, c_ = false, v_ = false, noIrq_ = true, noFiq_ = true, thumb_ = false;
    u32 mode_ = SVC;
    u32 sp_[6] = {}, lr_[6] = {}, spsr_[6] = {}, low_[5] = {}, fast_[5] = {};
    u32 pipe_[2] = {};
    bool next_ = false;
};

} // namespace gpem
