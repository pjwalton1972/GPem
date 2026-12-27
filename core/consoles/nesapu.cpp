// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "nesapu.h"

namespace gpem {

static constexpr u8 LENGTH[32] = {10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14, 12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
static constexpr u16 NOISE[2][16] = {{4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068}, {4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778}};
static constexpr u16 SAMPLE[2][16] = {{428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54}, {398, 354, 316, 298, 276, 236, 210, 198, 176, 148, 132, 118, 98, 78, 66, 50}};

void NesApu::reset(bool power) {
    if (power) {
        std::memset(reg_, 0, sizeof reg_);
        for (Square& q : square_) q = {};
        triangle_ = {};
        noise_ = {};
        for (int i = 0; i < 4; i++) { length_[i] = 0; halt_[i] = halting_[i] = false; }
        period_ = SAMPLE[pal][0];
        at_ = 0xC000;
        five_ = quiet_ = false;
        clock_ = 0;
        out_ = 0;
    }
    for (int i : {0, 1, 3}) halt_[i] = halting_[i] = false;
    for (int i = 0; i < 4; i++) { on_[i] = false; length_[i] = had_[i] = load_[i] = 0; }
    frameInt_ = sampleInt_ = half_ = clear_ = false;
    turn_ = 0;
    turnTo_ = 0;
    write(23, reg_[23]);
    frame_ = 4; // it's been going a little while before the first instruction
    turn_ = 0; five_ = reg_[23] & 0x80;
    count_ = period_;
    left_ = 0;
    full_ = want_ = false;
    start_ = shift_ = bits_ = 0;
    silent_ = true;
    out_ &= 1;
    mix();
}

int NesApu::aim(int n) const {
    const u8 r = reg_[n * 4 + 1];
    const int p = square_[n].period, by = p >> (r & 7);
    return r & 8 ? p - by - (n == 0) : p + by;
}

void NesApu::envelope(Envelope& e, u8 r) {
    if (e.start) { e.start = false; e.now = 15; e.count = r & 15; return; }
    if (e.count) { e.count--; return; }
    e.count = r & 15;
    if (e.now) e.now--; else if (r & 0x20) e.now = 15;
}

void NesApu::quarter() {
    changed_ = true;
    envelope(square_[0].env, reg_[0]);
    envelope(square_[1].env, reg_[4]);
    envelope(noise_.env, reg_[12]);
    if (triangle_.again) triangle_.linear = reg_[8] & 0x7F; else if (triangle_.linear) triangle_.linear--;
    if (!(reg_[8] & 0x80)) triangle_.again = false;
}

void NesApu::halfway() {
    half_ = true;
    for (int i = 0; i < 4; i++) { had_[i] = length_[i]; if (length_[i] && !halt_[i]) length_[i]--; }
    for (int n = 0; n < 2; n++) {
        Square& q = square_[n];
        const u8 r = reg_[n * 4 + 1];
        const int to = aim(n);
        if (!q.sweep && r & 0x80 && r & 7 && q.period >= 8 && to >= 0 && to < 0x800) q.period = static_cast<u16>(to);
        if (!q.sweep || q.sweepNew) { q.sweep = r >> 4 & 7; q.sweepNew = false; } else q.sweep--;
    }
}

void NesApu::clocks() {
    static constexpr u32 WHEN[2][6] = {{7457, 14913, 22371, 29828, 29829, 37281}, {8313, 16627, 24939, 33252, 33253, 41565}};
    const u32* const w = WHEN[pal];
    if (clear_ && !(clock_ & 1)) { clear_ = false; frameInt_ = false; }
    frame_++;
    if (frame_ == w[0] || frame_ == w[2]) quarter();
    else if (frame_ == w[1]) { quarter(); halfway(); }
    else if (!five_) {
        if (frame_ >= w[3] && !quiet_) frameInt_ = true;
        if (frame_ == w[4]) { quarter(); halfway(); }
        if (frame_ == w[4] + 1) frame_ = 0;
    } else if (frame_ == w[5]) { quarter(); halfway(); }
    else if (frame_ == w[5] + 1) frame_ = 0;
    if (turn_ && --turn_ == 0) {
        frame_ = 0;
        five_ = turnTo_ & 0x80;
        if (five_ && !half_) { quarter(); halfway(); }
    }
}

void NesApu::fill() {
    if (!full_ && left_ && !want_ && !start_) want_ = true;
}

void NesApu::give(u8 v) {
    want_ = false;
    if (!left_) return;
    buffer_ = v;
    full_ = true;
    at_ = static_cast<u16>(at_ == 0xFFFF ? 0x8000 : at_ + 1);
    if (--left_ == 0) {
        if (reg_[16] & 0x40) { at_ = static_cast<u16>(0xC000 | reg_[18] << 6); left_ = static_cast<u16>(reg_[19] * 16 + 1); }
        else if (reg_[16] & 0x80) sampleInt_ = true;
    }
}

void NesApu::sample() {
    if (start_ && --start_ == 0) fill();
    if (--count_) return;
    count_ = period_;
    if (!silent_) {
        changed_ = true;
        if (shift_ & 1) { if (out_ <= 125) out_ += 2; } else if (out_ >= 2) out_ -= 2;
    }
    shift_ >>= 1;
    if (bits_) { bits_--; return; }
    bits_ = 7;
    silent_ = !full_;
    if (full_) { shift_ = buffer_; full_ = false; fill(); }
}

void NesApu::tick() {
    clock_++;
    half_ = false;
    clocks();
    for (int i = 0; i < 4; i++) { // what was written the cycle before comes after that
        halt_[i] = halting_[i];
        if (load_[i]) { changed_ = true; if (!(half_ && had_[i])) length_[i] = load_[i]; load_[i] = 0; } // and not at all if it's just been counted
    }
    // The triangle and noise go at the processor's speed, the square waves at half it
    if (triangle_.count) triangle_.count--;
    else {
        triangle_.count = static_cast<u16>(reg_[10] | (reg_[11] & 7) << 8);
        if (length_[2] && triangle_.linear && triangle_.count >= 2) { triangle_.at = (triangle_.at + 1) & 31; changed_ = true; }
    }
    if (noise_.count) noise_.count--;
    else {
        noise_.count = static_cast<u16>(NOISE[pal][reg_[14] & 15] - 1);
        noise_.shift = static_cast<u16>(noise_.shift >> 1 | ((noise_.shift ^ noise_.shift >> (reg_[14] & 0x80 ? 6 : 1)) & 1) << 14);
        changed_ = true;
    }
    if (clock_ & 1) for (Square& q : square_) { if (q.count) q.count--; else { q.count = q.period; q.at = (q.at - 1) & 7; changed_ = true; } }
    sample();
    if (changed_ || half_) { changed_ = false; mix(); }
}

void NesApu::mix() {
    static constexpr u8 DUTY[4] = {0x02, 0x06, 0x1E, 0xF9};
    static const struct Table {
        int square[31], rest[203];
        Table() {
            square[0] = rest[0] = 0;
            for (int i = 1; i < 31; i++) square[i] = static_cast<int>(30000 * 95.52 / (8128.0 / i + 100));
            for (int i = 1; i < 203; i++) rest[i] = static_cast<int>(30000 * 163.67 / (24329.0 / i + 100));
        }
    } t;
    int s = 0;
    for (int n = 0; n < 2; n++) if (length_[n] && heard(n) && DUTY[reg_[n * 4] >> 6] >> square_[n].at & 1) s += loud(square_[n].env, reg_[n * 4]);
    const int tri = triangle_.at < 16 ? 15 - triangle_.at : triangle_.at - 16;
    const int noise = length_[3] && !(noise_.shift & 1) ? loud(noise_.env, reg_[12]) : 0;
    level_ = t.square[s] + t.rest[3 * tri + 2 * noise + out_];
}

void NesApu::load(u32 n, u8 v) {
    if (on_[n]) load_[n] = LENGTH[v >> 3];
}

void NesApu::write(u32 r, u8 v) {
    r &= 31;
    changed_ = true;
    if (r < 0x18) reg_[r] = v;
    switch (r) {
        case 0: case 4: halting_[r >> 2] = v & 0x20; break;
        case 1: case 5: square_[r >> 2].sweepNew = true; break;
        case 2: case 6: square_[r >> 2].period = static_cast<u16>((square_[r >> 2].period & 0x700) | v); break;
        case 3: case 7: {
            Square& q = square_[r >> 2];
            q.period = static_cast<u16>((q.period & 0xFF) | (v & 7) << 8);
            q.at = 0;
            q.env.start = true;
            load(r >> 2, v);
            break;
        }
        case 8: halting_[2] = v & 0x80; break;
        case 11: triangle_.again = true; load(2, v); break;
        case 12: halting_[3] = v & 0x20; break;
        case 15: noise_.env.start = true; load(3, v); break;
        case 16: if (count_ == period_) count_ = SAMPLE[pal][v & 15]; period_ = SAMPLE[pal][v & 15]; if (!(v & 0x80)) sampleInt_ = false; break;
        case 17: out_ = v & 0x7F; break;
        case 21:
            for (int i = 0; i < 4; i++) { on_[i] = v >> i & 1; if (!on_[i]) length_[i] = load_[i] = 0; }
            sampleInt_ = false;
            if (!(v & 0x10)) { left_ = 0; want_ = false; }
            else if (!left_) { at_ = static_cast<u16>(0xC000 | reg_[18] << 6); left_ = static_cast<u16>(reg_[19] * 16 + 1); start_ = clock_ & 1 ? 2 : 3; }
            break;
        case 23:
            quiet_ = v & 0x40;
            if (quiet_) frameInt_ = false;
            turnTo_ = v;
            turn_ = clock_ & 1 ? 3 : 4;
            break;
        default: break;
    }
}

u8 NesApu::status(bool look) {
    u8 v = static_cast<u8>((left_ ? 0x10 : 0) | (frameInt_ ? 0x40 : 0) | (sampleInt_ ? 0x80 : 0));
    for (int i = 0; i < 4; i++) if (length_[i]) v |= static_cast<u8>(1 << i);
    if (!look) clear_ = true;
    return v;
}

} // namespace gpem
