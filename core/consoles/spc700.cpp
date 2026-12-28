// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "spc700.h"
#include <cmath>
#include <cstring>

namespace gpem {

static const u8 TIME[256] = {
    2, 8, 4, 5, 3, 4, 3, 6, 2, 6, 5, 4, 5, 4, 6, 8, 2, 8, 4, 5, 4, 5, 5, 6, 5, 5, 6, 5, 2, 2, 4, 6,
    2, 8, 4, 5, 3, 4, 3, 6, 2, 6, 5, 4, 5, 4, 5, 4, 2, 8, 4, 5, 4, 5, 5, 6, 5, 5, 6, 5, 2, 2, 3, 8,
    2, 8, 4, 5, 3, 4, 3, 6, 2, 6, 4, 4, 5, 4, 6, 6, 2, 8, 4, 5, 4, 5, 5, 6, 5, 5, 4, 5, 2, 2, 4, 3,
    2, 8, 4, 5, 3, 4, 3, 6, 2, 6, 4, 4, 5, 4, 5, 5, 2, 8, 4, 5, 4, 5, 5, 6, 5, 5, 5, 5, 2, 2, 3, 6,
    2, 8, 4, 5, 3, 4, 3, 6, 2, 6, 5, 4, 5, 2, 4, 5, 2, 8, 4, 5, 4, 5, 5, 6, 5, 5, 5, 5, 2, 2, 12, 5,
    3, 8, 4, 5, 3, 4, 3, 6, 2, 6, 4, 4, 5, 2, 4, 4, 2, 8, 4, 5, 4, 5, 5, 6, 5, 5, 5, 5, 2, 2, 3, 4,
    3, 8, 4, 5, 4, 5, 4, 7, 2, 5, 6, 4, 5, 2, 4, 9, 2, 8, 4, 5, 5, 6, 6, 7, 4, 5, 5, 5, 2, 2, 6, 3,
    2, 8, 4, 5, 3, 4, 3, 6, 2, 4, 5, 3, 4, 3, 4, 3, 2, 8, 4, 5, 4, 5, 5, 6, 3, 4, 5, 4, 2, 2, 4, 3};

void Spc700::reset() {
    auto* const o = out;
    *this = Spc700();
    out = o;
    reg_[0x6C] = 0xE0;
}

void Spc700::run(u32 cycles) {
    for (owed_ += static_cast<int>(cycles); owed_ > 0;) {
        const u32 t = step();
        owed_ -= static_cast<int>(t);
        timers(t);
        for (sample_ += t; sample_ >= 32; sample_ -= 32) sample();
    }
}

void Spc700::timers(u32 t) {
    for (u32 i = 0; i < 3; i++) {
        const u32 every = i == 2 ? 16 : 128;
        for (part_[i] += t; part_[i] >= every; part_[i] -= every) {
            if (!(control_ >> i & 1)) continue;
            if (++count_[i] == target_[i]) { count_[i] = 0; rounds_[i] = (rounds_[i] + 1) & 15; }
        }
    }
}

u8 Spc700::read(u16 a) {
    if (a < 0xF0 || a >= 0x100) return ram_[a];
    switch (a) {
        case 0xF2: return which_;
        case 0xF3: return reg_[which_ & 127];
        case 0xF4: case 0xF5: case 0xF6: case 0xF7: return in_[a & 3];
        case 0xF8: case 0xF9: return ram_[a];
        case 0xFD: case 0xFE: case 0xFF: { const u8 v = rounds_[a - 0xFD]; rounds_[a - 0xFD] = 0; return v; }
        default: return 0;
    }
}

void Spc700::write(u16 a, u8 v) {
    ram_[a] = v;
    if (a < 0xF0 || a >= 0x100) return;
    switch (a) {
        case 0xF0: test_ = v; break;
        case 0xF1:
            for (u32 i = 0; i < 3; i++) if (v >> i & 1 && !(control_ >> i & 1)) { count_[i] = rounds_[i] = 0; }
            if (v & 16) in_[0] = in_[1] = 0;
            if (v & 32) in_[2] = in_[3] = 0;
            control_ = v;
            break;
        case 0xF2: which_ = v; break;
        case 0xF3:
            if (which_ & 128) break;
            reg_[which_] = v;
            if (which_ == 0x4C) on_ = v;
            if (which_ == 0x5C) off_ = v;
            if (which_ == 0x7C) reg_[0x7C] = 0;
            break;
        case 0xF4: case 0xF5: case 0xF6: case 0xF7: out_[a & 3] = v; break;
        case 0xFA: case 0xFB: case 0xFC: target_[a - 0xFA] = v; break;
        default: break;
    }
}

// Takes in a program: where it goes, then its bytes, each with a number that goes up; and starts it
u32 Spc700::ipl() {
    switch (loading_) {
        case 0:
            if (pc_ == 0xFFC0) { std::memset(ram_, 0, 0xF0); sp_ = 0xEF; }
            out_[0] = 0xAA; out_[1] = 0xBB;
            loading_ = 1; pc_ = 0xFFCF;
            return 16;
        case 1: if (in_[0] == 0xCC) loading_ = 2; return 8;
        case 2:
            ram_[0] = in_[2]; ram_[1] = in_[3];
            out_[0] = in_[0];
            index_ = 0;
            if (in_[1]) { loading_ = 3; x_ = in_[1]; }
            else { loading_ = 0; a_ = x_ = y_ = 0; pc_ = static_cast<u16>(ram_[0] | ram_[1] << 8); }
            return 30;
        case 3: if (!in_[0]) loading_ = 4; return 6;
        default:
            if (in_[0] == index_) {
                const u8 v = in_[1];
                out_[0] = index_;
                write(static_cast<u16>((ram_[0] | ram_[1] << 8) + index_), v);
                if (!++index_) ram_[1]++;
                return 24;
            }
            if (static_cast<int8_t>(index_ - in_[0]) < 0) loading_ = 2;
            return 10;
    }
}

u8 Spc700::sum(u32 op, u8 a, u8 b) {
    switch (op) {
        case 0: a |= b; break;
        case 1: a &= b; break;
        case 2: a ^= b; break;
        case 3: { const int r = a - b; flag(C, r >= 0); nz(static_cast<u8>(r)); return a; }
        default: {
            if (op == 5) b = static_cast<u8>(~b);
            const u32 r = a + b + (p_ & C);
            flag(V, (~(a ^ b) & (a ^ r)) & 128);
            flag(H, (a & 15) + (b & 15) + (p_ & C) > 15);
            flag(C, r > 255);
            a = static_cast<u8>(r);
        }
    }
    nz(a);
    return a;
}

u8 Spc700::turn(u32 op, u8 v) { // ASL, ROL, LSR, ROR, DEC, INC
    const u8 c = p_ & C;
    switch (op) {
        case 0: flag(C, v & 128); v = static_cast<u8>(v << 1); break;
        case 1: flag(C, v & 128); v = static_cast<u8>(v << 1 | c); break;
        case 2: flag(C, v & 1); v >>= 1; break;
        case 3: flag(C, v & 1); v = static_cast<u8>(v >> 1 | c << 7); break;
        case 4: v--; break;
        default: v++; break;
    }
    nz(v);
    return v;
}

u32 Spc700::step() {
    if (pc_ >= 0xFFC0 && control_ & 128) return ipl();
    if (asleep_) return 4;
    const u8 op = fetch();
    u32 more = 0;
    const u32 kind = op >> 5, low = op & 31;
    const auto pointer = [&](bool after) { return after ? static_cast<u16>(word(dp(fetch())) + y_) : word(dp(static_cast<u8>(fetch() + x_))); };
    const auto place = [&]() -> u16 {
        switch (low) {
            case 0x04: return dp(fetch());
            case 0x05: return fetch16();
            case 0x06: return dp(x_);
            case 0x07: return pointer(false);
            case 0x14: return dp(static_cast<u8>(fetch() + x_));
            case 0x15: return static_cast<u16>(fetch16() + x_);
            case 0x16: return static_cast<u16>(fetch16() + y_);
            default: return pointer(true);
        }
    };
    switch (low) {
        case 0x00:
            switch (kind) { case 0: break; case 1: flag(PAGE, false); break; case 2: flag(PAGE, true); break; case 3: flag(C, false); break; case 4: flag(C, true); break; case 5: flag(I, true); break; case 6: flag(I, false); break; default: flag(V, false); flag(H, false); break; }
            break;
        case 0x10: { static const u8 WHICH[4] = {N, V, C, Z}; more = jump(((p_ & WHICH[kind >> 1]) != 0) == (kind & 1)); break; }
        case 0x01: case 0x11: { push(static_cast<u8>(pc_ >> 8)); push(static_cast<u8>(pc_)); const u16 a = static_cast<u16>(0xFFDE - (op >> 4) * 2); pc_ = static_cast<u16>(ram_[a] | ram_[a + 1] << 8); break; }
        case 0x02: case 0x12: { const u16 a = dp(fetch()); const u8 v = read(a), b = static_cast<u8>(1 << kind); write(a, low == 2 ? v | b : v & ~b); break; }
        case 0x03: case 0x13: { const u8 v = read(dp(fetch())); more = jump((v >> kind & 1) == (low == 3)); break; }
        case 0x04: case 0x05: case 0x06: case 0x07: case 0x14: case 0x15: case 0x16: case 0x17: {
            const u16 a = place();
            if (kind == 6) write(a, a_); else if (kind == 7) { a_ = read(a); nz(a_); } else a_ = sum(kind, a_, read(a));
            break;
        }
        case 0x08: { const u8 v = fetch(); if (kind == 6) sum(3, x_, v); else if (kind == 7) { a_ = v; nz(v); } else a_ = sum(kind, a_, v); break; }
        case 0x09:
            if (kind == 6) write(fetch16(), x_);
            else if (kind == 7) { x_ = read(fetch16()); nz(x_); }
            else { const u8 v = read(dp(fetch())); const u16 a = dp(fetch()); const u8 r = sum(kind, read(a), v); if (kind != 3) write(a, r); }
            break;
        case 0x18:
            if (kind == 6) write(dp(fetch()), x_);
            else if (kind == 7) { x_ = read(dp(fetch())); nz(x_); }
            else { const u8 v = fetch(); const u16 a = dp(fetch()); const u8 r = sum(kind, read(a), v); if (kind != 3) write(a, r); }
            break;
        case 0x19:
            if (kind == 6) write(dp(static_cast<u8>(fetch() + y_)), x_);
            else if (kind == 7) { x_ = read(dp(static_cast<u8>(fetch() + y_))); nz(x_); }
            else { const u8 r = sum(kind, read(dp(x_)), read(dp(y_))); if (kind != 3) write(dp(x_), r); }
            break;
        case 0x0A: {
            const u16 m = fetch16(), a = m & 0x1FFF;
            const u8 b = static_cast<u8>(m >> 13), v = read(a);
            const bool on = v >> b & 1, c = p_ & C;
            switch (kind) { case 0: flag(C, c || on); break; case 1: flag(C, c || !on); break; case 2: flag(C, c && on); break; case 3: flag(C, c && !on); break; case 4: flag(C, c != on); break; case 5: flag(C, on); break; case 6: write(a, static_cast<u8>((v & ~(1 << b)) | c << b)); break; default: write(a, static_cast<u8>(v ^ 1 << b)); break; }
            break;
        }
        case 0x1A: {
            const u8 o = fetch();
            if (kind == 7) { const u8 v = read(dp(o)); write(dp(fetch()), v); break; }
            const u16 a = dp(o), b = dp(static_cast<u8>(o + 1)), ya = static_cast<u16>(y_ << 8 | a_);
            if (kind == 6) { read(a); write(a, a_); write(b, y_); break; }
            const u16 v = static_cast<u16>(read(a) | read(b) << 8);
            const auto wide = [&](u16 r) { p_ = static_cast<u8>((p_ & ~(N | Z)) | (r >> 8 & N) | (r ? 0 : Z)); };
            switch (kind) {
                case 0: case 1: { const u16 r = static_cast<u16>(v + (kind ? 1 : -1)); write(a, static_cast<u8>(r)); write(b, static_cast<u8>(r >> 8)); wide(r); break; }
                case 2: flag(C, ya >= v); wide(static_cast<u16>(ya - v)); break;
                case 3: case 4: { flag(C, kind == 4); const u32 n = kind == 3 ? 4 : 5; a_ = sum(n, a_, static_cast<u8>(v)); y_ = sum(n, y_, static_cast<u8>(v >> 8)); wide(static_cast<u16>(y_ << 8 | a_)); break; }
                default: a_ = static_cast<u8>(v); y_ = static_cast<u8>(v >> 8); wide(v); break;
            }
            break;
        }
        case 0x0B: case 0x1B: {
            u8 o = fetch(); if (low == 0x1B) o = static_cast<u8>(o + x_);
            const u16 a = dp(o);
            if (kind == 6) write(a, y_); else if (kind == 7) { y_ = read(a); nz(y_); } else write(a, turn(kind, read(a)));
            break;
        }
        case 0x0C: { const u16 a = fetch16(); if (kind == 6) write(a, y_); else if (kind == 7) { y_ = read(a); nz(y_); } else write(a, turn(kind, read(a))); break; }
        case 0x1C: if (kind == 6) y_ = turn(4, y_); else if (kind == 7) y_ = turn(5, y_); else a_ = turn(kind, a_); break;
        case 0x0D:
            switch (kind) { case 0: push(p_); break; case 1: push(a_); break; case 2: push(x_); break; case 3: push(y_); break; case 4: y_ = fetch(); nz(y_); break; case 5: sum(3, y_, fetch()); break; case 6: x_ = fetch(); nz(x_); break; default: p_ ^= C; break; }
            break;
        case 0x1D:
            switch (kind) { case 0: x_--; nz(x_); break; case 1: x_++; nz(x_); break; case 2: x_ = a_; nz(x_); break; case 3: a_ = x_; nz(a_); break; case 4: x_ = sp_; nz(x_); break; case 5: sp_ = x_; break; case 6: a_ = y_; nz(a_); break; default: y_ = a_; nz(y_); break; }
            break;
        case 0x0E:
            switch (kind) {
                case 0: case 2: { const u16 a = fetch16(); const u8 v = read(a); nz(static_cast<u8>(a_ - v)); write(a, kind ? v & ~a_ : v | a_); break; }
                case 1: { const u8 v = read(dp(fetch())); more = jump(a_ != v); break; }
                case 3: { const u16 a = dp(fetch()); const u8 v = static_cast<u8>(read(a) - 1); write(a, v); more = jump(v); break; }
                case 4: p_ = pull(); break;
                case 5: a_ = pull(); break;
                case 6: x_ = pull(); break;
                default: y_ = pull(); break;
            }
            break;
        case 0x1E:
            switch (kind) {
                case 0: sum(3, x_, read(fetch16())); break;
                case 1: sum(3, x_, read(dp(fetch()))); break;
                case 2: sum(3, y_, read(fetch16())); break;
                case 3: sum(3, y_, read(dp(fetch()))); break;
                case 4: {
                    const u32 ya = static_cast<u32>(y_ << 8 | a_);
                    flag(V, y_ >= x_); flag(H, (y_ & 15) >= (x_ & 15));
                    if (y_ < x_ * 2) { a_ = static_cast<u8>(ya / x_); y_ = static_cast<u8>(ya % x_); }
                    else { a_ = static_cast<u8>(255 - (ya - x_ * 512u) / (256u - x_)); y_ = static_cast<u8>(x_ + (ya - x_ * 512u) % (256u - x_)); }
                    nz(a_);
                    break;
                }
                case 5: if (!(p_ & C) || a_ > 0x99) { a_ = static_cast<u8>(a_ - 0x60); flag(C, false); } if (!(p_ & H) || (a_ & 15) > 9) a_ = static_cast<u8>(a_ - 6); nz(a_); break;
                case 6: { const u8 v = read(dp(static_cast<u8>(fetch() + x_))); more = jump(a_ != v); break; }
                default: y_--; more = jump(y_); break;
            }
            break;
        case 0x0F:
            switch (kind) {
                case 0: push(static_cast<u8>(pc_ >> 8)); push(static_cast<u8>(pc_)); push(p_); flag(B, true); flag(I, false); pc_ = static_cast<u16>(ram_[0xFFDE] | ram_[0xFFDF] << 8); break;
                case 1: jump(true); break;
                case 2: { const u8 o = fetch(); push(static_cast<u8>(pc_ >> 8)); push(static_cast<u8>(pc_)); pc_ = static_cast<u16>(0xFF00 | o); break; }
                case 3: { const u8 l = pull(); pc_ = static_cast<u16>(l | pull() << 8); break; }
                case 4: { const u8 v = fetch(); const u16 a = dp(fetch()); read(a); write(a, v); break; }
                case 5: write(dp(x_++), a_); break;
                case 6: { const u32 r = static_cast<u32>(y_ * a_); a_ = static_cast<u8>(r); y_ = static_cast<u8>(r >> 8); nz(y_); break; }
                default: asleep_ = true; break;
            }
            break;
        default: // 0x1F
            switch (kind) {
                case 0: { const u16 a = static_cast<u16>(fetch16() + x_); const u8 l = read(a); pc_ = static_cast<u16>(l | read(static_cast<u16>(a + 1)) << 8); break; }
                case 1: { const u16 a = fetch16(); push(static_cast<u8>(pc_ >> 8)); push(static_cast<u8>(pc_)); pc_ = a; break; }
                case 2: pc_ = fetch16(); break;
                case 3: { p_ = pull(); const u8 l = pull(); pc_ = static_cast<u16>(l | pull() << 8); break; }
                case 4: a_ = static_cast<u8>(a_ >> 4 | a_ << 4); nz(a_); break;
                case 5: a_ = read(dp(x_++)); nz(a_); break;
                case 6: if (p_ & C || a_ > 0x99) { a_ = static_cast<u8>(a_ + 0x60); flag(C, true); } if (p_ & H || (a_ & 15) > 9) a_ = static_cast<u8>(a_ + 6); nz(a_); break;
                default: asleep_ = true; break;
            }
            break;
    }
    return TIME[op] + more;
}

// ------------------------------------------------------------------ the DSP

static int hold(int v) { return std::min(32767, std::max(-32768, v)); }

// Between samples it goes by a curve, which these sums give exactly
static const int16_t* curve() {
    static const std::vector<int16_t> all = [] {
        double t[512];
        for (int n = 0; n < 512; n++) {
            const double k = 0.5 + n, pi = 3.14159265358979323846;
            t[511 - n] = std::sin(pi * k * 1.280 / 1024) * ((std::cos(pi * k * 2.000 / 1023) - 1) * 0.50 + (std::cos(pi * k * 4.000 / 1023) - 1) * 0.08 + 1.0) / k;
        }
        std::vector<int16_t> g(512);
        for (int p = 0; p < 128; p++) {
            const double k = 2048 / (t[p] + t[p + 256] + t[511 - p] + t[255 - p]);
            for (int i : {p, p + 256, 511 - p, 255 - p}) g[static_cast<size_t>(i)] = static_cast<int16_t>(t[i] * k + 0.5);
        }
        return g;
    }();
    return all.data();
}

bool Spc700::now(u32 rate) const {
    static const u16 EVERY[32] = {0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80, 64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1};
    static const u16 FROM[3] = {536, 0, 1040};
    if (!rate) return false;
    return (counter_ + (rate > 29 ? 0 : FROM[rate % 3])) % EVERY[rate] == 0;
}

void Spc700::decode(Voice& v) { // four more samples
    const u8 head = ram_[v.at], *const p = &ram_[static_cast<u16>(v.at + 1 + v.block)];
    const u32 bits = static_cast<u32>(p[0] << 8 | ram_[static_cast<u16>(v.at + 2 + v.block)]);
    const int scale = head >> 4, filter = head >> 2 & 3;
    for (u32 i = 0; i < 4; i++) {
        int s = static_cast<int16_t>(bits << (i * 4)) >> 12;
        s = scale > 12 ? (s < 0 ? -2048 : 0) : (s << scale) >> 1;
        const int a = v.d[(v.n + 11) % 12], b = v.d[(v.n + 10) % 12] >> 1;
        if (filter == 1) s += (a >> 1) + (-a >> 5);
        else if (filter == 2) s += a - b + (b >> 4) + (a * -3 >> 6);
        else if (filter == 3) s += a - b + (a * -13 >> 7) + (b * 3 >> 4);
        v.d[v.n] = static_cast<int16_t>(hold(s) * 2);
        v.n = static_cast<u8>((v.n + 1) % 12);
    }
}

void Spc700::shape(u32 i, Voice& v) {
    enum { ATTACK, DECAY, SUSTAIN, RELEASE };
    const u8* const r = &reg_[i * 16];
    if (v.stage == RELEASE) { v.envelope = std::max(0, v.envelope - 8); return; }
    u32 rate;
    int e = v.envelope;
    if (r[5] & 128) {
        if (v.stage == ATTACK) { rate = (r[5] & 15) * 2u + 1; e += rate < 31 ? 32 : 1024; }
        else { e -= ((e - 1) >> 8) + 1; rate = v.stage == DECAY ? (r[5] >> 4 & 7) * 2u + 16 : r[6] & 31u; }
    } else {
        const u8 g = r[7];
        if (!(g & 128)) { rate = 31; e = g * 16; }
        else {
            rate = g & 31;
            switch (g >> 5 & 3) { case 0: e -= 32; break; case 1: e -= ((e - 1) >> 8) + 1; break; case 2: e += 32; break; default: e += v.hidden < 0x600 ? 32 : 8; break; }
        }
    }
    if (v.stage == DECAY && (e >> 8) == ((r[5] & 128 ? r[6] : r[7]) >> 5)) v.stage = SUSTAIN;
    v.hidden = e;
    if (e < 0 || e > 0x7FF) { e = e < 0 ? 0 : 0x7FF; if (v.stage == ATTACK) v.stage = DECAY; }
    if (now(rate)) v.envelope = e;
}

void Spc700::sample() {
    const int16_t* const g = curve();
    counter_ = counter_ ? counter_ - 1 : 30719;
    even_ = !even_;
    if (now(reg_[0x6C] & 31)) noise_ = static_cast<u16>(noise_ >> 1 | ((noise_ ^ noise_ >> 1) & 1) << 14);
    u8 fresh = 0;
    if (even_) { fresh = on_; on_ = 0; }
    int main[2] = {}, echo[2] = {}, before = 0;
    for (u32 i = 0; i < 8; i++) {
        Voice& v = voice_[i];
        u8* const r = &reg_[i * 16];
        const u8 bit = static_cast<u8>(1 << i);
        if (even_ && off_ & bit) v.stage = 3;
        const u16 book = static_cast<u16>(reg_[0x5D] * 256 + r[4] * 4);
        if (fresh & bit && !(off_ & bit)) { v.wait = 5; v.stage = 0; reg_[0x7C] &= static_cast<u8>(~bit); }
        int pitch = (r[2] | r[3] << 8) & 0x3FFF;
        if (reg_[0x2D] & bit && i) pitch = std::min(0x3FFF, std::max(0, pitch + ((before >> 5) * pitch >> 10)));
        int s = 0;
        if (v.wait) {
            if (v.wait == 5) { v.at = static_cast<u16>(ram_[book] | ram_[static_cast<u16>(book + 1)] << 8); v.block = 0; v.n = 0; v.next = 0; std::memset(v.d, 0, sizeof v.d); }
            v.envelope = v.hidden = 0;
            v.phase = 0;
            if (v.wait <= 3) { decode(v); v.block = static_cast<u8>(v.block + 2); }
            v.wait--;
            v.next = 0;
        } else {
            const u32 at = v.next + (v.phase >> 12), f = v.phase >> 4 & 255;
            const auto d = [&](u32 k) { return static_cast<int>(v.d[(at + k) % 12]); };
            s = (g[255 - f] * d(0) >> 11) + (g[511 - f] * d(1) >> 11) + (g[256 + f] * d(2) >> 11);
            s = static_cast<int16_t>(s);
            s = hold(s + (g[f] * d(3) >> 11)) & ~1;
            if (reg_[0x3D] & bit) s = static_cast<int16_t>(noise_ * 2);
            s = (s * v.envelope >> 11) & ~1;
        }
        r[8] = static_cast<u8>(v.envelope >> 4);
        r[9] = static_cast<u8>(s >> 8);
        before = s;
        if (reg_[0x6C] & 128) { v.stage = 3; v.envelope = 0; }
        if (!v.wait) {
            shape(i, v);
            v.phase = static_cast<u16>(std::min(0x7FFF, (v.phase & 0x3FFF) + pitch));
            if (v.phase >= 0x4000) { // four used up
                v.next = static_cast<u8>((v.next + 4) % 12);
                if (v.block >= 8) {
                    const u8 head = ram_[v.at];
                    v.at = static_cast<u16>(v.at + 9);
                    v.block = 0;
                    if (head & 1) { v.at = static_cast<u16>(ram_[static_cast<u16>(book + 2)] | ram_[static_cast<u16>(book + 3)] << 8); reg_[0x7C] |= bit; }
                }
                const u8 head = ram_[v.at];
                if ((head & 3) == 1) { v.stage = 3; v.envelope = 0; }
                decode(v);
                v.block = static_cast<u8>(v.block + 2);
                v.phase = static_cast<u16>(v.phase & 0x3FFF);
            }
        }
        for (u32 k = 0; k < 2; k++) { const int o = s * static_cast<int8_t>(r[k]) >> 7; main[k] = hold(main[k] + o); if (reg_[0x4D] & bit) echo[k] = hold(echo[k] + o); }
    }
    // The echo, from its place in memory, through eight taps, and back
    const u16 place = static_cast<u16>(reg_[0x6D] * 256 + echoAt_);
    int back[2];
    tap_ = (tap_ + 1) & 7;
    for (u32 k = 0; k < 2; k++) {
        taps_[k][tap_] = static_cast<int16_t>(static_cast<int16_t>(ram_[static_cast<u16>(place + k * 2)] | ram_[static_cast<u16>(place + k * 2 + 1)] << 8) >> 1);
        int f = 0;
        for (u32 t = 0; t < 7; t++) f += taps_[k][(tap_ + 1 + t) & 7] * static_cast<int8_t>(reg_[0x0F + t * 16]) >> 6;
        f = static_cast<int16_t>(f);
        back[k] = hold(f + (taps_[k][tap_] * static_cast<int8_t>(reg_[0x7F]) >> 6)) & ~1;
        if (!(reg_[0x6C] & 32)) { const int o = hold(echo[k] + (back[k] * static_cast<int8_t>(reg_[0x0D]) >> 7)) & ~1; ram_[static_cast<u16>(place + k * 2)] = static_cast<u8>(o); ram_[static_cast<u16>(place + k * 2 + 1)] = static_cast<u8>(o >> 8); }
    }
    if (!echoAt_) echoLength_ = (reg_[0x7D] & 15u) * 0x800;
    echoAt_ += 4;
    if (echoAt_ >= echoLength_) echoAt_ = 0;
    int o[2];
    for (u32 k = 0; k < 2; k++) {
        o[k] = hold((main[k] * static_cast<int8_t>(reg_[0x0C + k * 16]) >> 7) + (back[k] * static_cast<int8_t>(reg_[0x2C + k * 16]) >> 7));
        if (reg_[0x6C] & 64) o[k] = 0;
    }
    if (out) { mixer_.add((last_[0] + o[0]) / 2, (last_[1] + o[1]) / 2, *out); mixer_.add(o[0], o[1], *out); }
    last_[0] = o[0]; last_[1] = o[1];
}

} // namespace gpem
