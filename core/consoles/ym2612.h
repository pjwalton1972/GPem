// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Yamaha's YM2612: six voices, each of four sine waves that bend one another; the sixth can play samples
// instead.  Made from what Nemesis, Sauraen and Nuke.YKT have found out about it.
#pragma once
#include "../arm9.h"

namespace gpem {

class Ym2612 {
public:
    void reset();
    void address(u32 half, u8 v) { address_ = v; half_ = half != 0; }
    void write(u8 v);
    u8 flags() const { return flags_; }
    void tick(int& left, int& right); // a sample: 144 of the processor's cycles. Each voice is -256 to 255

    template <class S> void state(S& s) {
        for (Voice& v : voice_) {
            for (Wave& w : v.wave) {
                s(w.detune); s(w.times); s(w.total); s(w.keep); s(w.attack); s(w.shakes); s(w.decay); s(w.slow); s(w.sustain); s(w.release); s(w.shape);
                s(w.phase); s(w.step); s(w.level); s(w.stage); s(w.on); s(w.turned); s(w.code);
                w.level &= 0x3FF; w.stage &= 3; w.phase &= 0xFFFFF; w.code &= 31; w.total &= 127; w.detune &= 7; w.times &= 15; w.keep &= 3; w.attack &= 31; w.decay &= 31; w.slow &= 31; w.sustain &= 15; w.release &= 15;
            }
            s(v.note); s(v.algorithm); s(v.feedback); s(v.sides); s(v.tremolo); s(v.vibrato); s(v.first); s(v.late);
            v.algorithm &= 7; v.feedback &= 7; v.tremolo &= 3; v.vibrato &= 7;
            for (int* i : {&v.first[0], &v.first[1], &v.late}) if (*i > 0x4000 || *i < -0x4000) *i = 0;
        }
        s(third_); s(high_); s(high3_); s(address_); s(half_); s(mode_); s(flags_); s(timerA_); s(timerB_); s(countA_); s(countB_); s(beat_);
        s(wobble_); s(wobbles_); s(wobbling_); s(rate_); s(sample_); s(sampling_); s(clock_); s(third3_); s(pressed_);
        rate_ &= 7; third3_ = static_cast<u8>(third3_ % 3); wobble_ &= 127; clock_ &= 0xFFF;
    }

private:
    enum Stage : u8 { ATTACK, DECAY, SUSTAIN, RELEASE };
    struct Wave {
        u8 detune = 0, times = 0, total = 0, keep = 0, attack = 0, shakes = 0, decay = 0, slow = 0, sustain = 0, release = 0, shape = 0;
        u32 phase = 0, step = 0;
        u16 level = 0x3FF;
        u8 stage = RELEASE;
        bool on = false, turned = false; // whether it's pressed; and for some shapes, upside down
        u8 code = 0;                     // how high the note is
    };
    struct Voice {
        Wave wave[4]; // as numbered on paper: 1, 2, 3, 4
        u16 note = 0;  // block and number
        u8 algorithm = 0, feedback = 0, sides = 0xC0, tremolo = 0, vibrato = 0;
        int first[2] = {}, late = 0;
    } voice_[6];
    void key(Wave& w, bool on);
    void strike(Wave& w);
    void pitch(Voice& v, bool all);
    void step(Wave& w, u16 note, u8 vibrato);
    void envelope(Wave& w);
    void shape(Wave& w);
    int out(const Wave& w, int bend, u8 tremolo) const;
    int play(Voice& v);
    u16 third_[3] = {};         // the third voice's others, when each wave has its own note
    u8 high_ = 0, high3_ = 0, address_ = 0;
    bool half_ = false;
    u8 mode_ = 0, flags_ = 0;
    u16 timerA_ = 0;
    u8 timerB_ = 0;
    u16 countA_ = 0, countB_ = 0;
    u8 beat_ = 0;               // sixteen to one of timer B's
    u8 wobble_ = 0, wobbles_ = 0;
    bool wobbling_ = false;
    u8 rate_ = 0, sample_ = 0x80;
    bool sampling_ = false;
    u16 clock_ = 1;
    u8 third3_ = 0;
    bool pressed_ = false;      // by timer A
};

} // namespace gpem
