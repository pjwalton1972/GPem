// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The sound of the Mega Duck and the Game Boy: two square waves, one drawn by the program, and noise.
// Registers are numbered as the Game Boy's: 0x10 to 0x26, and 0x30 to 0x3F for the wave.
#pragma once
#include "../console.h"

namespace gpem {

class DmgSound {
public:
    void reset();
    void tick(); // a cycle: four of its clocks
    void fade() { voice_[0].volume = 0; }
    void slow(); // 512 times a second, from the divider
    u8 read(u32 r) const;
    void write(u32 r, u8 v);
    bool on() const { return on_; }
    std::vector<int16_t>* out = nullptr;
    bool colour = false;                // a Game Boy Color's, which differs a little
    bool advance = false;               // a Game Boy Advance's, whose wave comes in two parts: one can be played while the other's written
    template <class S> void advanced(S& s) { s(other_); s(far_); far_ &= 63; }
    u8 one(int v) const { return now_[v]; }
    u8 level(int v) const { return static_cast<u8>(now_[v] | now_[v + 1] << 4); } // what two of the voices are at
    template <class S> void state(S& s) {
        s(reg_); s(wave_); s(on_); s(part_);
        for (Voice& v : voice_) { s(v.on); s(v.length); s(v.wait); s(v.at); s(v.volume); s(v.turn); }
        s(sweepOn_); s(sweepDown_); s(sweepAt_); s(sweepTurn_); s(shift_); s(held_); s(fresh_); s(now_);
        mixer_.state(s);
        for (Voice& v : voice_) { v.at &= &v < &voice_[2] ? 7 : 31; v.volume &= 15; if (v.wait < 1 || v.wait > (1 << 23)) v.wait = 1; if (v.length < 0 || v.length > 256) v.length = 0; }
        sweepAt_ &= 2047;
        part_ &= 7;
    }

private:
    struct Voice { bool on = false; int length = 0, wait = 1; u32 at = 0; int volume = 0, turn = 0; } voice_[4];
    u8 reg_[0x30] = {}; // from 0x10
    u8 wave_[16] = {}, now_[4] = {};
    u8 other_[16] = {}; // the Advance's second part
    u32 far_ = 0;       // and where in the two it's playing
    bool on_ = false;
    u32 part_ = 0;      // which eighth of the slow clock's round comes next
    bool sweepOn_ = false, sweepDown_ = false;
    int sweepAt_ = 0, sweepTurn_ = 0;
    u16 shift_ = 0;
    u8 held_ = 0;       // the byte of the wave being played
    bool fresh_ = false; // and whether it was read this moment
    Mixer mixer_{1048576};

    u8 r(u32 n) const { return reg_[n - 0x10]; }
    int pitch(int v) const { return r(0x13 + static_cast<u32>(v) * 5) | (r(0x14 + static_cast<u32>(v) * 5) & 7) << 8; }
    bool amplifier(int v) const { return v == 2 ? r(0x1A) & 0x80 : r(0x12 + static_cast<u32>(v) * 5) & 0xF8; }
    int period(int v) const;
    void lengths();
    void sweep();
    int swept();
    void trigger(int v);
};

} // namespace gpem
