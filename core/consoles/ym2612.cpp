// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "ym2612.h"
#include <algorithm>
#include <cmath>

namespace gpem {

namespace {
struct Tables {
    u16 sine[256], power[256]; // both of logarithms, 256 to a halving
    Tables() {
        for (int i = 0; i < 256; i++) {
            sine[i] = static_cast<u16>(std::lround(-std::log2(std::sin((2 * i + 1) * 3.14159265358979323846 / 1024)) * 256));
            power[i] = static_cast<u16>(std::lround((std::pow(2.0, (255 - i) / 256.0) - 1) * 1024) + 1024);
        }
    }
} const tables;
const u8 DETUNE[3][32] = {
    {0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 8, 8},
    {1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 9, 10, 11, 12, 13, 14, 16, 16, 16, 16},
    {2, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 7, 8, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 20, 22, 22, 22, 22}};
u8 codeOf(u16 note) { // the block, and two bits for where in it
    static const u8 PART[16] = {0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 3, 3, 3, 3, 3, 3};
    return static_cast<u8>(note >> 9 & 0x1C) | PART[note >> 7 & 15];
}
}

void Ym2612::reset() {
    for (Voice& v : voice_) v = {};
    for (u16& t : third_) t = 0;
    high_ = high3_ = address_ = mode_ = flags_ = timerB_ = beat_ = wobble_ = wobbles_ = rate_ = third3_ = 0;
    half_ = wobbling_ = sampling_ = pressed_ = false;
    timerA_ = countA_ = 0;
    countB_ = 0;
    sample_ = 0x80;
    clock_ = 1;
}

static int rateOf(int rate, int keep, u8 code) { return rate ? std::min(63, rate * 2 + (code >> (3 - keep))) : 0; }

void Ym2612::strike(Wave& w) { // from the beginning
    if (rateOf(w.attack, w.keep, w.code) >= 62) { w.level = 0; w.stage = w.sustain ? DECAY : SUSTAIN; }
    else w.stage = w.level ? ATTACK : w.sustain ? DECAY : SUSTAIN;
}

void Ym2612::key(Wave& w, bool on) {
    if (on == w.on) return;
    w.on = on;
    if (on) {
        w.phase = 0;
        w.turned = false;
        strike(w);
    } else {
        if (w.shape & 8 && w.turned != ((w.shape & 4) != 0)) w.level = static_cast<u16>((0x200 - w.level) & 0x3FF);
        w.stage = RELEASE;
    }
}

void Ym2612::step(Wave& w, u16 note, u8 vibrato) {
    // The first of these shifts, and the second, for each depth, and each step of a quarter of a wobble
    static const u8 ONE[8][8] = {{7, 7, 7, 7, 7, 7, 7, 7}, {7, 7, 7, 7, 7, 7, 7, 7}, {7, 7, 7, 7, 7, 7, 1, 1}, {7, 7, 7, 7, 1, 1, 1, 1}, {7, 7, 7, 1, 1, 1, 1, 0}, {7, 7, 1, 1, 0, 0, 0, 0}, {7, 7, 1, 1, 0, 0, 0, 0}, {7, 7, 1, 1, 0, 0, 0, 0}};
    static const u8 TWO[8][8] = {{7, 7, 7, 7, 7, 7, 7, 7}, {7, 7, 7, 7, 2, 2, 2, 2}, {7, 7, 7, 2, 2, 2, 7, 7}, {7, 7, 2, 2, 7, 7, 2, 2}, {7, 7, 2, 7, 7, 7, 2, 7}, {7, 7, 7, 2, 7, 7, 2, 1}, {7, 7, 7, 2, 7, 7, 2, 1}, {7, 7, 7, 2, 7, 7, 2, 1}};
    u32 number = (note & 0x7FFu) << 1;
    if (vibrato) {
        const u32 at = wobble_ >> 2, l = at & 8 ? ~at & 7 : at & 7, top = number >> 5;
        u32 by = (top >> ONE[vibrato][l]) + (top >> TWO[vibrato][l]);
        if (vibrato > 5) by <<= vibrato - 5;
        by >>= 2;
        number = (at & 16 ? number - by : number + by) & 0xFFF;
    }
    w.code = codeOf(note);
    u32 f = (number << (note >> 11 & 7)) >> 2;
    if (const u32 d = w.detune & 3) f = (w.detune & 4 ? f - DETUNE[d - 1][w.code] : f + DETUNE[d - 1][w.code]) & 0x1FFFF;
    w.step = (w.times ? f * w.times : f >> 1) & 0xFFFFF;
}

void Ym2612::pitch(Voice& v, bool all) {
    if (!v.vibrato && !all) return;
    for (int i = 0; i < 4; i++) step(v.wave[i], &v == &voice_[2] && mode_ & 0xC0 && i < 3 ? third_[i] : v.note, v.vibrato);
}

void Ym2612::write(u8 v) {
    const u8 r = address_;
    if (r < 0x30) {
        if (half_) return;
        switch (r) {
            case 0x22: wobbling_ = v & 8; rate_ = v & 7; if (!wobbling_) { wobble_ = wobbles_ = 0; for (Voice& w : voice_) pitch(w, true); } break;
            case 0x24: timerA_ = static_cast<u16>((timerA_ & 3) | v << 2); break;
            case 0x25: timerA_ = static_cast<u16>((timerA_ & 0x3FC) | (v & 3)); break;
            case 0x26: timerB_ = v; break;
            case 0x27: {
                if (v & 1 && !(mode_ & 1)) countA_ = timerA_;
                if (v & 2 && !(mode_ & 2)) { countB_ = timerB_; beat_ = 0; }
                if (v & 0x10) flags_ &= 2;
                if (v & 0x20) flags_ &= 1;
                const bool other = (v ^ mode_) & 0xC0;
                mode_ = v;
                if (other) pitch(voice_[2], true);
                break;
            }
            case 0x28: {
                if ((v & 3) == 3) break;
                Voice& w = voice_[(v & 3) + (v & 4 ? 3 : 0)];
                static const int BIT[4] = {0x10, 0x20, 0x40, 0x80};
                for (int i = 0; i < 4; i++) key(w.wave[i], v & BIT[i]);
                break;
            }
            case 0x2A: sample_ = v; break;
            case 0x2B: sampling_ = v & 0x80; break;
            default: break;
        }
        return;
    }
    if ((r & 3) == 3) return;
    Voice& c = voice_[(r & 3) + (half_ ? 3 : 0)];
    if (r < 0xA0) {
        static const u8 ORDER[4] = {0, 2, 1, 3};
        Wave& w = c.wave[ORDER[r >> 2 & 3]];
        switch (r >> 4) {
            case 3: w.detune = v >> 4 & 7; w.times = v & 15; pitch(c, true); break;
            case 4: w.total = v & 0x7F; break;
            case 5: w.keep = v >> 6; w.attack = v & 31; break;
            case 6: w.shakes = v >> 7; w.decay = v & 31; break;
            case 7: w.slow = v & 31; break;
            case 8: w.sustain = v >> 4; w.release = v & 15; break;
            default: w.shape = v & 15; break;
        }
        return;
    }
    switch (r & 0xFC) {
        case 0xA0: c.note = static_cast<u16>(high_ << 8 | v); pitch(c, true); break;
        case 0xA4: high_ = v & 0x3F; break;
        case 0xA8: { // the third voice's waves 3, 1 and 2
            static const u8 WHICH[3] = {2, 0, 1};
            if (!half_) { third_[WHICH[r & 3]] = static_cast<u16>(high3_ << 8 | v); pitch(voice_[2], true); }
            break;
        }
        case 0xAC: if (!half_) high3_ = v & 0x3F; break;
        case 0xB0: c.algorithm = v & 7; c.feedback = v >> 3 & 7; break;
        case 0xB4: c.sides = v & 0xC0; c.tremolo = v >> 4 & 3; c.vibrato = v & 7; pitch(c, true); break;
        default: break;
    }
}

void Ym2612::envelope(Wave& w) { // once in three samples
    static const u8 SLOW[4] = {0xAA, 0xBA, 0xEE, 0xFE}, QUICK[4] = {0, 0x88, 0xAA, 0xEE}; // which of eight steps go on, or go on twice as far
    const int rate = rateOf(w.stage == ATTACK ? w.attack : w.stage == DECAY ? w.decay : w.stage == SUSTAIN ? w.slow : w.release * 2 + 1, w.keep, w.code);
    if (w.stage == DECAY && w.level >= (w.sustain == 15 ? 0x3E0 : w.sustain << 5)) { w.stage = SUSTAIN; return envelope(w); }
    if (rate < 2) return;
    const int shift = rate < 48 ? 11 - (rate >> 2) : 0;
    if (clock_ & ((1 << shift) - 1)) return;
    const int turn = clock_ >> shift & 7;
    int by;
    if (rate < 48) by = SLOW[rate < 4 ? 0 : rate < 8 ? rate & 2 : rate & 3] >> turn & 1;
    else if (rate < 60) by = (1 << ((rate >> 2) - 12)) << (QUICK[rate & 3] >> turn & 1);
    else by = 8;
    if (!by) return;
    if (w.stage == ATTACK) {
        if (rate < 62) w.level = static_cast<u16>(std::max(0, w.level + (~w.level * by >> 4)));
        if (!w.level) w.stage = w.sustain ? DECAY : SUSTAIN;
        return;
    }
    if (w.shape & 8) { if (w.level < 0x200) w.level = static_cast<u16>(w.level + by * 4); else if (w.stage == RELEASE) w.level = 0x3FF; }
    else w.level = static_cast<u16>(w.level + by);
    if (w.level >= 0x3F0) w.level = 0x3FF;
}

void Ym2612::shape(Wave& w) { // those that go up and down by themselves
    if (!(w.shape & 8) || w.level < 0x200 || w.stage == RELEASE) return;
    if (w.shape & 1) { // once
        if (w.shape & 2) w.turned = true;
        if (w.stage != ATTACK && w.turned == ((w.shape & 4) != 0)) w.level = 0x3FF;
        return;
    }
    if (w.shape & 2) w.turned = !w.turned; else w.phase = 0;
    if (w.stage != ATTACK) strike(w);
}

int Ym2612::out(const Wave& w, int bend, u8 tremolo) const {
    static const u8 DEEP[4] = {8, 3, 1, 0};
    u32 level = w.level;
    if (w.shape & 8 && w.stage != RELEASE && w.turned != ((w.shape & 4) != 0)) level = (0x200 - level) & 0x3FF;
    level += w.total << 3;
    if (w.shakes) level += static_cast<u32>((wobble_ & 64 ? wobble_ & 63 : ~wobble_ & 63) << 1) >> DEEP[tremolo];
    if (level > 0x3FF) level = 0x3FF;
    const u32 at = (w.phase >> 10) + static_cast<u32>(bend);
    const u32 v = tables.sine[(at & 256 ? ~at : at) & 255] + (level << 2);
    if (v >= 0xD00) return 0;
    const int o = (tables.power[v & 255] << 2) >> (v >> 8);
    return at & 512 ? -o : o;
}

int Ym2612::play(Voice& v) {
    Wave* const w = v.wave;
    const u8 t = v.tremolo;
    // The first wave can bend itself, and is a sample late to the others; and so is the second to some
    const int one = v.first[1];
    const int self = v.feedback ? (v.first[0] + v.first[1]) >> (10 - v.feedback) : 0;
    v.first[0] = one;
    v.first[1] = out(w[0], self, t);
    const int late = v.late;
    const auto top = [](int x) { return x >> 5; }; // it keeps nine bits of each
    int sum = 0;
    switch (v.algorithm) {
        case 0: { const int three = out(w[2], late >> 1, t); v.late = out(w[1], one >> 1, t); sum = top(out(w[3], three >> 1, t)); break; }
        case 1: { const int three = out(w[2], late >> 1, t); v.late = one + out(w[1], 0, t); sum = top(out(w[3], three >> 1, t)); break; }
        case 2: { const int three = out(w[2], late >> 1, t); v.late = out(w[1], 0, t); sum = top(out(w[3], (one + three) >> 1, t)); break; }
        case 3: { const int three = out(w[2], 0, t); v.late = out(w[1], one >> 1, t); sum = top(out(w[3], (late + three) >> 1, t)); break; }
        case 4: { const int three = out(w[2], 0, t); sum = top(out(w[1], one >> 1, t)) + top(out(w[3], three >> 1, t)); break; }
        case 5: { v.late = one; sum = top(out(w[2], late >> 1, t)) + top(out(w[1], one >> 1, t)) + top(out(w[3], one >> 1, t)); break; }
        case 6: sum = top(out(w[1], one >> 1, t)) + top(out(w[2], 0, t)) + top(out(w[3], 0, t)); break;
        default: sum = top(one) + top(out(w[1], 0, t)) + top(out(w[2], 0, t)) + top(out(w[3], 0, t)); break;
    }
    return std::clamp(sum, -256, 255);
}

void Ym2612::tick(int& left, int& right) {
    left = right = 0;
    for (int i = 0; i < 6; i++) {
        Voice& v = voice_[i];
        for (Wave& w : v.wave) shape(w);
        int o = play(v);
        if (i == 5 && sampling_) o = (sample_ - 128) * 2;
        if (v.sides & 0x80) left += o;
        if (v.sides & 0x40) right += o;
        for (Wave& w : v.wave) w.phase = (w.phase + w.step) & 0xFFFFF;
    }
    if (++third3_ == 3) {
        third3_ = 0;
        for (Voice& v : voice_) for (Wave& w : v.wave) envelope(w);
        if (++clock_ == 4096) clock_ = 1;
    }
    if (wobbling_) {
        static const u8 EVERY[8] = {108, 77, 71, 67, 62, 44, 8, 5};
        if (++wobbles_ >= EVERY[rate_]) { wobbles_ = 0; wobble_ = (wobble_ + 1) & 127; for (Voice& v : voice_) pitch(v, false); }
    }
    if (pressed_) { pressed_ = false; for (Wave& w : voice_[2].wave) key(w, false); }
    if (mode_ & 1 && ++countA_ > 1023) {
        countA_ = timerA_;
        if (mode_ & 4) flags_ |= 1;
        if ((mode_ & 0xC0) == 0x80) { bool any = false; for (const Wave& w : voice_[2].wave) any |= w.on; if (!any) { pressed_ = true; for (Wave& w : voice_[2].wave) key(w, true); } }
    }
    if (mode_ & 2 && !(++beat_ & 15) && ++countB_ > 255) { countB_ = timerB_; if (mode_ & 8) flags_ |= 2; }
}

} // namespace gpem
