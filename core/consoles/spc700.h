// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The sound of the Super Nintendo: Sony's SPC700 processor with 64 KB of its own, and the DSP that plays eight voices from
// it. It follows the notes of Anomie, blargg and the ares team. The 64 bytes that start it, which take in a program from
// the other side, aren't Sony's: ipl() does what they're known to do.
#pragma once
#include "../console.h"

namespace gpem {

class Spc700 {
public:
    static constexpr u32 CLOCK = 1025280; // 32 to a sample
    void reset();
    void run(u32 cycles);
    u8 port(u32 i) const { return out_[i & 3]; }
    void setPort(u32 i, u8 v) { in_[i & 3] = v; }
    std::vector<int16_t>* out = nullptr;
    template <class S> void state(S& s) {
        s(a_); s(x_); s(y_); s(sp_); s(p_); s(pc_); s(asleep_); s(owed_);
        s.block(ram_, sizeof ram_); s(in_); s(out_); s(test_); s(control_); s(which_);
        s(target_); s(part_); s(count_); s(rounds_); s(loading_); s(index_);
        s(reg_);
        for (Voice& v : voice_) {
            s(v.at); s(v.block); s(v.phase); s(v.envelope); s(v.hidden); s(v.stage); s(v.wait); s(v.heard); s(v.d); s(v.n); s(v.next);
            v.n %= 12; v.stage &= 3; if (v.block > 8) v.block = 0; v.next &= 15; v.wait = v.wait > 5 ? 0 : v.wait;
            v.envelope = std::min(0x7FF, std::max(0, v.envelope));
        }
        s(counter_); s(noise_); s(even_); s(on_); s(off_); s(echoAt_); s(echoLength_); s(taps_); s(tap_); s(sample_); s(last_);
        mixer_.state(s);
        counter_ %= 30720; echoAt_ &= 0xFFFC; tap_ &= 7; sample_ &= 31;
    }

private:
    enum : u8 { C = 1, Z = 2, I = 4, H = 8, B = 16, PAGE = 32, V = 64, N = 128 };
    u32 step();
    u32 ipl();
    u8 read(u16 a);
    void write(u16 a, u8 v);
    void timers(u32 cycles);
    // The processor
    u8 fetch() { return read(pc_++); }
    u16 fetch16() { const u8 l = fetch(); return static_cast<u16>(l | fetch() << 8); }
    u16 dp(u8 o) const { return static_cast<u16>((p_ & PAGE ? 0x100 : 0) | o); }
    u16 word(u16 a) { const u8 l = read(a); return static_cast<u16>(l | read(static_cast<u16>((a & 0xFF00) | ((a + 1) & 0xFF))) << 8); }
    void push(u8 v) { ram_[0x100 | sp_--] = v; }
    u8 pull() { return ram_[0x100 | ++sp_]; }
    void nz(u8 v) { p_ = static_cast<u8>((p_ & ~(N | Z)) | (v & N) | (v ? 0 : Z)); }
    void flag(u8 f, bool on) { p_ = static_cast<u8>(on ? p_ | f : p_ & ~f); }
    u8 sum(u32 op, u8 a, u8 b);
    u8 turn(u32 op, u8 v);
    u32 jump(bool yes) { const auto by = static_cast<int8_t>(fetch()); if (!yes) return 0; pc_ = static_cast<u16>(pc_ + by); return 2; }
    // The DSP
    struct Voice { u16 at = 0; u8 block = 0; u16 phase = 0; int envelope = 0, hidden = 0; u8 stage = 0, wait = 0; int heard = 0; int16_t d[12] = {}; u8 n = 0, next = 0; };
    void sample();
    void decode(Voice& v);
    void shape(u32 i, Voice& v);
    bool now(u32 rate) const;

    u8 a_ = 0, x_ = 0, y_ = 0, sp_ = 0xEF, p_ = 2;
    u16 pc_ = 0xFFC0;
    bool asleep_ = false;
    int owed_ = 0;
    u8 ram_[0x10000] = {}, in_[4] = {}, out_[4] = {}, test_ = 10, control_ = 0xB0, which_ = 0;
    u8 target_[3] = {}, count_[3] = {}, rounds_[3] = {};
    u32 part_[3] = {};
    u8 loading_ = 0, index_ = 0;
    u8 reg_[128] = {};
    Voice voice_[8];
    u32 counter_ = 0;
    u16 noise_ = 0x4000;
    bool even_ = false;
    u8 on_ = 0, off_ = 0;
    u32 echoAt_ = 0, echoLength_ = 0;
    int16_t taps_[2][8] = {}; u32 tap_ = 0, sample_ = 0;
    int last_[2] = {};
    Mixer mixer_{64080};
};

} // namespace gpem
