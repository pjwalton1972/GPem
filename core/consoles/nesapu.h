// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The NES's sound: two square waves, a triangle, noise, and samples that it fetches for itself.
#pragma once
#include "../arm9.h"
#include <cstring>

namespace gpem {

class NesApu {
public:
    bool pal = false;
    void reset(bool power);
    void tick();                 // one of the processor's cycles
    void write(u32 r, u8 v);     // 0x4000 on
    u8 status(bool look = false);
    bool interrupt() const { return frameInt_ || sampleInt_; }
    int level() const { return level_; } // what's coming out, to 32767
    // Samples: when it wants a byte, and what it got
    bool wants() const { return want_; }
    u16 where() const { return at_; }
    void give(u8 v);
    template <class S> void state(S& s) {
        s(reg_); for (Square& q : square_) { envelope(s, q.env); s(q.period); s(q.count); s(q.at); s(q.sweep); s(q.sweepNew); }
        s(triangle_.count); s(triangle_.at); s(triangle_.linear); s(triangle_.again); envelope(s, noise_.env); s(noise_.count); s(noise_.shift);
        s(length_); s(load_); for (int i = 0; i < 4; i++) { s(halt_[i]); s(halting_[i]); s(on_[i]); } s(clock_); s(frame_); s(five_); s(quiet_); s(frameInt_); s(sampleInt_); s(turn_); s(turnTo_); s(had_); s(half_); s(clear_);
        s(period_); s(count_); s(at_); s(left_); s(buffer_); s(full_); s(want_); s(start_); s(shift_); s(bits_); s(silent_); s(out_);
        for (Square& q : square_) { q.at &= 7; q.env.now &= 15; }
        triangle_.at &= 31; noise_.env.now &= 15; out_ &= 127; at_ |= 0x8000; bits_ &= 7;
        frame_ = frame_ < 40000 ? frame_ : 0;
        changed_ = false;
        mix();
    }

private:
    struct Envelope { bool start = false; u8 count = 0, now = 0; };
    struct Square { Envelope env; u16 period = 0, count = 0; u8 at = 0, sweep = 0; bool sweepNew = false; };
    template <class S> static void envelope(S& s, Envelope& e) { s(e.start); s(e.count); s(e.now); }
    void quarter();
    void halfway();
    void envelope(Envelope& e, u8 r);
    void clocks();
    void load(u32 n, u8 v);
    int aim(int n) const;        // where a sweep's going
    bool heard(int n) const { return square_[n].period >= 8 && (reg_[n * 4 + 1] & 8 || aim(n) < 0x800); }
    u8 loud(const Envelope& e, u8 r) const { return r & 0x10 ? r & 15 : e.now; }
    void sample();
    void fill();
    void mix();

    u8 reg_[0x18] = {};
    Square square_[2];
    struct { u16 count = 0; u8 at = 0, linear = 0; bool again = false; } triangle_;
    struct { Envelope env; u16 count = 0, shift = 1; } noise_;
    u8 length_[4] = {}, had_[4] = {}, load_[4] = {};
    bool halt_[4] = {}, halting_[4] = {}, on_[4] = {};
    u64 clock_ = 0;
    u32 frame_ = 0;
    bool five_ = false, quiet_ = false, frameInt_ = false, sampleInt_ = false, half_ = false, clear_ = false;
    u8 turn_ = 0, turnTo_ = 0;   // cycles until a write to 4017 matters, and what it was
    u16 period_ = 428, count_ = 428, at_ = 0xC000, left_ = 0;
    u8 buffer_ = 0;
    bool full_ = false, want_ = false;
    u8 start_ = 0;
    u8 shift_ = 0, bits_ = 0;
    bool silent_ = true;
    u8 out_ = 0;
    int level_ = 0;
    bool changed_ = true;        // so that must be worked out again
};

} // namespace gpem
