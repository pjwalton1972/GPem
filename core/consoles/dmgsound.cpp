// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "dmgsound.h"

namespace gpem {

void DmgSound::reset() {
    std::vector<int16_t>* const o = out;
    const bool c = colour, a = advance;
    *this = DmgSound();
    out = o;
    colour = c;
    advance = a;
}

int DmgSound::period(int v) const { // in clocks
    if (v < 2) return (2048 - pitch(v)) * 4;
    if (v == 2) return (2048 - pitch(2)) * 2;
    const int n = r(0x22) & 7;
    return (n ? n * 16 : 8) << (r(0x22) >> 4);
}

void DmgSound::tick() {
    int left = 0, right = 0;
    fresh_ = false;
    if (on_) {
        for (int i = 0; i < 4; i++) {
            Voice& v = voice_[i];
            if (v.on) for (v.wait -= 4; v.wait <= 0; v.wait += period(i)) {
                if (i < 2) v.at = (v.at + 1) & 7;
                else if (i == 2 && advance) { far_ = (far_ + 1) & 63; v.at = far_ & 31; const bool second = (r(0x1A) >> 6 & 1) != (r(0x1A) & 0x20 && far_ & 32 ? 1 : 0); held_ = (second ? other_ : wave_)[v.at / 2]; }
                else if (i == 2) { v.at = (v.at + 1) & 31; held_ = wave_[v.at / 2]; fresh_ = -v.wait < 2; } // the memory's the program's too, but only for that moment
                else if ((r(0x22) >> 4) < 14) {
                    const u16 in = static_cast<u16>((shift_ ^ shift_ >> 1) & 1);
                    shift_ = static_cast<u16>(shift_ >> 1 | in << 14);
                    if (r(0x22) & 8) shift_ = static_cast<u16>((shift_ & ~0x40) | in << 6);
                }
            }
            now_[i] = 0;
            if (!amplifier(i)) continue;
            int level = 0;
            static const u8 duty[4] = {0x80, 0x81, 0xE1, 0x7E};
            if (v.on) {
                if (i < 2) level = duty[r(0x11 + static_cast<u32>(i) * 5) >> 6] >> (7 - v.at) & 1 ? v.volume : 0;
                else if (i == 2) { const int s = v.at & 1 ? held_ & 15 : held_ >> 4, n = r(0x1C) >> 5 & 3; level = advance && r(0x1C) & 0x80 ? s * 3 / 4 : n ? s >> (n - 1) : 0; }
                else level = shift_ & 1 ? 0 : v.volume;
            }
            now_[i] = static_cast<u8>(level);
            level = level * 2 - 15;
            if (r(0x25) >> (4 + i) & 1) left += level;
            if (r(0x25) >> i & 1) right += level;
        }
        left *= ((r(0x24) >> 4 & 7) + 1) * 40;
        right *= ((r(0x24) & 7) + 1) * 40;
    }
    if (out) mixer_.add(left, right, *out);
}

void DmgSound::lengths() {
    for (int i = 0; i < 4; i++) {
        Voice& v = voice_[i];
        if ((r(0x14 + static_cast<u32>(i) * 5) & 0x40) && v.length && !--v.length) v.on = false;
    }
}

int DmgSound::swept() {
    const int by = sweepAt_ >> (r(0x10) & 7), to = r(0x10) & 8 ? sweepAt_ - by : sweepAt_ + by;
    if (r(0x10) & 8) sweepDown_ = true;
    if (to > 2047) voice_[0].on = false;
    return to;
}

void DmgSound::sweep() {
    if (--sweepTurn_ > 0) return;
    const int every = r(0x10) >> 4 & 7;
    sweepTurn_ = every ? every : 8;
    if (!sweepOn_ || !every) return;
    const int to = swept();
    if (to <= 2047 && (r(0x10) & 7)) {
        sweepAt_ = to;
        reg_[3] = static_cast<u8>(to);
        reg_[4] = static_cast<u8>((reg_[4] & 0xF8) | to >> 8);
        swept();
    }
}

void DmgSound::slow() {
    if (!on_) return;
    if (!(part_ & 1)) lengths();
    if (part_ == 2 || part_ == 6) sweep();
    if (part_ == 7) for (int i = 0; i < 4; i++) {
        if (i == 2) continue;
        Voice& v = voice_[i];
        const u8 e = r(0x12 + static_cast<u32>(i) * 5);
        if (!(e & 7)) continue;
        if (--v.turn > 0) continue;
        v.turn = e & 7;
        if (e & 8) { if (v.volume < 15) v.volume++; } else if (v.volume) v.volume--;
    }
    part_ = (part_ + 1) & 7;
}

void DmgSound::trigger(int i) {
    Voice& v = voice_[i];
    if (i == 2 && !colour && v.on && v.wait <= 2) { // started again just as it reads: the start of the wave is spoilt
        const u32 at = (v.at + 1) / 2 & 15;
        if (at < 4) wave_[0] = wave_[at]; else for (u32 k = 0; k < 4; k++) wave_[k] = wave_[(at & ~3u) + k];
    }
    v.on = amplifier(i);
    if (!v.length) {
        v.length = i == 2 ? 256 : 64;
        if ((r(0x14 + static_cast<u32>(i) * 5) & 0x40) && (part_ & 1)) v.length--;
    }
    v.wait = period(i) + (i == 2 ? 6 : i < 2 ? v.wait & 3 : 0);
    if (i == 2) { v.at = 0; far_ = 0; return; }
    const u8 e = r(0x12 + static_cast<u32>(i) * 5);
    v.volume = e >> 4;
    v.turn = e & 7 ? e & 7 : 8;
    if (i == 3) shift_ = 0x7FFF;
    if (i == 0) {
        sweepAt_ = pitch(0);
        sweepDown_ = false;
        const int every = r(0x10) >> 4 & 7;
        sweepTurn_ = every ? every : 8;
        sweepOn_ = every || (r(0x10) & 7);
        if (r(0x10) & 7) swept();
    }
}

u8 DmgSound::read(u32 n) const {
    static const u8 unseen[0x20] = {0x80, 0x3F, 0x00, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF, 0x9F, 0xFF, 0xBF, 0xFF, 0xFF, 0x00, 0x00, 0xBF, 0x00, 0x00, 0x70,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    if (n >= 0x30 && advance) return (r(0x1A) & 0x40 ? wave_ : other_)[n & 15];
    if (n >= 0x30) return !voice_[2].on ? wave_[n & 15] : colour ? wave_[voice_[2].at / 2] : fresh_ ? held_ : 0xFF;
    if (n == 0x26) {
        u8 v = on_ ? 0xF0 : 0x70;
        for (int i = 0; i < 4; i++) if (voice_[i].on) v |= static_cast<u8>(1 << i);
        return v;
    }
    return reg_[n - 0x10] | unseen[n - 0x10];
}

void DmgSound::write(u32 n, u8 v) {
    if (n >= 0x30 && advance) { (r(0x1A) & 0x40 ? wave_ : other_)[n & 15] = v; return; }
    if (n >= 0x30) { if (!voice_[2].on) wave_[n & 15] = v; else if (colour || fresh_) wave_[voice_[2].at / 2] = v; return; }
    if (n == 0x26) {
        if (on_ && !(v & 0x80)) { // off: everything's forgotten but the lengths
            for (Voice& x : voice_) { x.on = false; if (colour) x.length = 0; }
            for (u8& x : now_) x = 0;
            for (u32 i = 0; i < 0x16; i++) reg_[i] = 0;
            sweepOn_ = false;
        } else if (!on_ && (v & 0x80)) { part_ = 0; voice_[0].at = voice_[1].at = voice_[2].at = 0; held_ = 0; }
        on_ = v & 0x80;
        return;
    }
    const int i = static_cast<int>(n - 0x10) / 5, w = static_cast<int>(n - 0x10) % 5;
    if (!on_) { if (n < 0x24 && w == 1 && !colour) voice_[i].length = i == 2 ? 256 - v : 64 - (v & 63); return; }
    const u8 was = reg_[n - 0x10];
    reg_[n - 0x10] = v;
    if (n >= 0x24) return;
    Voice& x = voice_[i];
    if (n == 0x10 && sweepDown_ && !(v & 8)) x.on = false; // it can't change its mind
    if (w == 1) x.length = i == 2 ? 256 - v : 64 - (v & 63);
    if (!amplifier(i)) x.on = false;
    if (w == 4) {
        if ((v & 0x40) && !(was & 0x40) && (part_ & 1) && x.length && !--x.length && !(v & 0x80)) x.on = false;
        if (v & 0x80) trigger(i);
    }
}

} // namespace gpem
