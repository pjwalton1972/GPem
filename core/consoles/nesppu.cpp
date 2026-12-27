// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "nesppu.h"
#include "nescart.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace gpem {

// What a television makes of the signal: a square wave at one of twelve phases for the hue, between two of eight levels
const u32* NesPpu::colours() {
    static const std::vector<u32> all = [] {
        std::vector<u32> a(512);
        static const double LEVEL[8] = {0.350, 0.518, 0.962, 1.550, 1.094, 1.506, 1.962, 1.962}; // low, then high
        for (u32 n = 0; n < 512; n++) {
            const u32 hue = n & 15, bright = hue > 13 ? 1 : n >> 4 & 3, strong = n >> 6;
            const double lo = LEVEL[bright + (hue == 0 ? 4 : 0)], hi = LEVEL[bright + (hue < 13 ? 4 : 0)];
            double y = 0, i = 0, q = 0;
            const auto wave = [](u32 p, u32 h) { return (h + p) % 12 < 6; };
            for (u32 p = 0; p < 12; p++) {
                double v = wave(p, hue) ? hi : lo;
                if (hue < 14 && ((strong & 1 && wave(p, 12)) || (strong & 2 && wave(p, 4)) || (strong & 4 && wave(p, 8)))) v *= 0.746;
                v = (v - 0.518) / (1.962 - 0.518) / 12;
                y += v;
                i += v * std::cos(3.14159265358979 / 6 * (p + 3.7));
                q += v * std::sin(3.14159265358979 / 6 * (p + 3.7));
            }
            i *= 1.6; q *= 1.6;
            const auto out = [](double v) { return static_cast<u32>(std::lround(255 * std::pow(std::min(1.0, std::max(0.0, v)), 2.2 / 2.0))); };
            a[n] = out(y + 0.946882 * i + 0.623557 * q) << 16 | out(y - 0.274788 * i - 0.635691 * q) << 8 | out(y - 1.108545 * i + 1.709007 * q);
        }
        return a;
    }();
    return all.data();
}

void NesPpu::reset() {
    ctrl_ = mask_ = shown_ = earlier_ = settle_ = 0;
    blank_ = over_ = hit_ = soon_ = second_ = odd_ = done = false;
    v_ = t_ = next_ = address_ = 0;
    fine_ = wait_ = buffer_ = bus_ = 0;
    line_ = dot_ = 0;
    clock_ = 0;
    std::memset(busAt_, 0, sizeof busAt_);
    name_ = attribute_ = low_ = high_ = 0;
    shift_ = 0;
    std::memset(oam_, 0, sizeof oam_);
    std::memset(second2_, 0xFF, sizeof second2_);
    oamAt_ = oamBus_ = put_ = copying_ = spare_ = count_ = 0;
    full_ = wrapped_ = zeroNext_ = zeroNow_ = false;
    for (Unit& u : units_) u = {};
    std::memset(sprites_, 0, sizeof sprites_);
    static const u8 START[32] = {9, 1, 0, 1, 0, 2, 2, 13, 8, 16, 8, 36, 0, 0, 4, 44, 9, 1, 52, 3, 0, 4, 0, 20, 8, 58, 0, 2, 0, 32, 44, 8}; // as one was found to have
    std::memcpy(palette_, START, sizeof palette_);
    for (u16& d : dots_) d = 15;
}

void NesPpu::put(u32 a) { address_ = static_cast<u16>(a & 0x3FFF); cart_.address(address_); }
u8 NesPpu::get(int kind) { return cart_.picture(address_, kind); }

void NesPpu::nextY() {
    if ((v_ & 0x7000) != 0x7000) { v_ += 0x1000; return; }
    v_ &= 0xFFF;
    const u32 y = v_ >> 5 & 31;
    if (y == 29) v_ = static_cast<u16>((v_ & ~0x3E0) ^ 0x800);
    else if (y == 31) v_ &= static_cast<u16>(~0x3E0);
    else v_ += 32;
}

inline void NesPpu::fetch() {
    switch ((dot_ - 1) & 7) {
        case 0: put(0x2000 | (v_ & 0xFFF)); break;
        case 1: name_ = get(NesCart::NAME); break;
        case 2: put(0x23C0 | (v_ & 0xC00) | (v_ >> 4 & 0x38) | (v_ >> 2 & 7)); break;
        case 3: attribute_ = static_cast<u8>(get(NesCart::ATTRIBUTE) >> ((v_ >> 4 & 4) | (v_ & 2)) & 3); break;
        case 4: put((ctrl_ & 0x10u) << 8 | name_ << 4 | v_ >> 12); break;
        case 5: low_ = get(NesCart::TILE); break;
        case 6: put((ctrl_ & 0x10u) << 8 | name_ << 4 | 8 | v_ >> 12); break;
        default: high_ = get(NesCart::TILE); nextX(); break;
    }
}

inline void NesPpu::evaluate() {
    if (dot_ < 65) {
        oamBus_ = 0xFF;
        if (dot_ & 1) second2_[(dot_ - 1) / 2 & 31] = 0xFF;
        return;
    }
    if (dot_ == 65) { put_ = copying_ = spare_ = 0; full_ = wrapped_ = false; zeroNext_ = false; }
    if (dot_ & 1) { oamBus_ = oam_[oamAt_]; return; }
    const u32 tall = ctrl_ & 0x20 ? 16 : 8;
    const bool here = line_ - oamBus_ < tall; // and never above it
    const auto on = [&](u8 n) { const u8 was = oamAt_; oamAt_ = static_cast<u8>(oamAt_ + n); if (oamAt_ < was) wrapped_ = true; };
    if (wrapped_) { oamBus_ = second2_[put_ & 31]; on(4); return; }
    if (!full_) {
        second2_[put_ & 31] = oamBus_;
        if (copying_) {
            put_++;
            on(1);
            if (--copying_ == 0) { if (!here) oamAt_ &= 0xFC; if (put_ == 32) { full_ = true; put_ = 0; } }
        } else if (here) {
            if (dot_ == 66) zeroNext_ = true;
            copying_ = 3;
            put_++;
            on(1);
        } else { on(4); oamAt_ &= 0xFC; }
        return;
    }
    // Full: it looks for a ninth, but goes astray, reading each from a byte further along
    const u8 read = oamBus_;
    oamBus_ = second2_[0];
    if (spare_) { on(1); if (--spare_ == 0) { oamAt_ &= 0xFC; wrapped_ = true; } return; }
    if (line_ - read < tall) { over_ = true; spare_ = 3; on(1); }
    else { const u8 m = static_cast<u8>((oamAt_ + 1) & 3); on(4); oamAt_ = static_cast<u8>((oamAt_ & 0xFC) | m); }
}

inline void NesPpu::sprites() {
    const u32 i = (dot_ - 257) >> 3;
    const u8* const e = &second2_[i * 4];
    Unit& u = units_[i];
    const u32 part = (dot_ - 257) & 7;
    oamAt_ = 0;
    oamBus_ = e[std::min<u32>(part, 3)];
    const auto where = [&] {
        const bool tall = ctrl_ & 0x20;
        u32 row = line_ - e[0];
        if (e[2] & 0x80) row = ~row;
        row &= tall ? 15 : 7;
        return tall ? (e[1] & 1u) << 12 | (e[1] & 0xFEu) << 4 | (row & 8) << 1 | (row & 7) : (ctrl_ & 8u) << 9 | e[1] << 4 | row;
    };
    const bool real = (line_ & 255) - e[0] < (ctrl_ & 0x20 ? 16u : 8u); // even before the picture starts, with whatever was left there
    switch (part) {
        case 0: put(0x2000 | (v_ & 0xFFF)); break;
        case 1: get(NesCart::NAME); break;
        case 2: put(0x2000 | (v_ & 0xFFF)); break;
        case 3: get(NesCart::NAME); break;
        case 4: put(where()); break;
        case 5: u.low = get(NesCart::SPRITE); u.how = e[2]; u.x = e[3]; if (!real) u.low = 0; break;
        case 6: put(where() | 8); break;
        default: u.high = get(NesCart::SPRITE); if (!real) u.high = 0; break;
    }
}

void NesPpu::line() {
    std::memset(sprites_, 0, sizeof sprites_);
    for (int i = 7; i >= 0; i--) {
        const Unit& u = units_[i];
        if (!(u.low | u.high)) continue;
        for (int k = 0; k < 8 && u.x + k < 256; k++) {
            const int b = u.how & 0x40 ? k : 7 - k;
            const u32 c = (u.low >> b & 1) | (u.high >> b & 1) << 1;
            if (c) sprites_[u.x + k] = static_cast<u8>(0x10 | (u.how & 3) << 2 | c | (u.how & 0x20) | (i == 0 && zeroNow_ ? 0x40 : 0));
        }
    }
}

inline void NesPpu::pixel() {
    const u32 x = dot_ - 1;
    u32 c = 0;
    if (drawing()) {
        if (shown_ & 8 && (x >= 8 || shown_ & 2)) {
            const int b = 15 - fine_;
            const u64 at = shift_ >> b;
            c = static_cast<u32>((at & 1) | (at >> 15 & 2));
            if (c) c |= static_cast<u32>((at >> 30 & 4) | (at >> 45 & 8));
        }
        const u8 s = sprites_[x];
        if (s && shown_ & 0x10 && (x >= 8 || shown_ & 4)) {
            if (s & 0x40 && c && x != 255) hit_ = true;
            if (!c || !(s & 0x20)) c = s & 0x1F;
        }
    } else if ((v_ & 0x3F00) == 0x3F00) c = v_ & 31; // left there: it's shown
    if (!(c & 3)) c &= 15;
    dots_[line_ * WIDTH + x] = static_cast<u16>((palette_[c] & (shown_ & 1 ? 0x30 : 0x3F)) | (shown_ & 0xE0) << 1);
}

void NesPpu::start() { // the first dots of a line, where the flags change
    if (line_ == 241) { if (dot_ == 1) { if (!soon_) blank_ = true; } else if (dot_ == 2) soon_ = false; }
    else if (line_ == 240) { if (dot_ == 0) done = true; }
    else if (line_ == last() && dot_ == 1) { blank_ = over_ = hit_ = false; }
}

void NesPpu::dot() {
    clock_++;
    // The last dot before the picture is left out every other time, if it's drawing
    if (dot_ == 339 && odd_ && line_ == last() && earlier_ & 0x18 && !pal) dot_ = 340;
    if (++dot_ > 340) {
        dot_ = 0;
        if (++line_ > last()) { line_ = 0; odd_ = !odd_; }
    }
    if (dot_ <= 2) start();
    if (line_ < 240) { if (dot_ - 1 < 256) pixel(); work(true); }
    else if (line_ == last()) work(false);
    if (wait_ | settle_) {
        if (settle_) { settle_--; earlier_ = shown_; shown_ = mask_; }
        if (wait_ && --wait_ == 0) { v_ = next_; if (!busy()) put(v_); }
    }
}

inline void NesPpu::work(bool seen) {
    if (!drawing()) { if (dot_ == 320) std::memset(sprites_, 0, sizeof sprites_); return; }
    if (!dot_) return;
    cart_.dot(line_, dot_, last());
    if (dot_ <= 256 || (dot_ >= 321 && dot_ <= 336)) {
        shift_ = (shift_ << 1 & 0xFFFEFFFEFFFEFFFEu) | 0x10001;
        fetch();
        if (!(dot_ & 7)) shift_ = (shift_ & 0xFF00FF00FF00FF00u) | low_ | static_cast<u32>(high_) << 16 | (attribute_ & 1 ? u64(0xFF) << 32 : 0) | (attribute_ & 2 ? u64(0xFF) << 48 : 0);
        if (dot_ == 256) nextY();
        if (seen && dot_ <= 256) evaluate();
    } else if (dot_ <= 320) {
        if (dot_ == 257) { v_ = static_cast<u16>((v_ & ~0x41F) | (t_ & 0x41F)); zeroNow_ = zeroNext_; }
        sprites();
        if (dot_ == 320) line();
        if (!seen && dot_ >= 280 && dot_ <= 304) v_ = static_cast<u16>((v_ & 0x41F) | (t_ & ~0x41F));
    } else {
        if (dot_ & 1) put(0x2000 | (v_ & 0xFFF)); else name_ = get(NesCart::NAME);
        oamBus_ = second2_[0];
    }
}

// What was last put on its bus stays there for a while, a bit at a time
void NesPpu::refresh(u8 v, u8 bits) {
    bus_ = static_cast<u8>((bus_ & ~bits) | (v & bits));
    for (int i = 0; i < 8; i++) if (bits >> i & 1) busAt_[i] = clock_;
}
u8 NesPpu::decayed() {
    for (int i = 0; i < 8; i++) if (clock_ - busAt_[i] > 3200000) bus_ &= static_cast<u8>(~(1 << i));
    return bus_;
}

void NesPpu::turn() {
    if (busy()) { nextX(); nextY(); }
    else { v_ = static_cast<u16>((v_ + (ctrl_ & 4 ? 32 : 1)) & 0x7FFF); put(v_); }
}

u8 NesPpu::read(u32 r) {
    decayed();
    switch (r) {
        case 2: {
            refresh(static_cast<u8>((blank_ ? 0x80 : 0) | (hit_ ? 0x40 : 0) | (over_ ? 0x20 : 0)), 0xE0);
            blank_ = false;
            second_ = false;
            if (line_ == 241 && dot_ == 0) soon_ = true; // just before it'd be so: it never is
            break;
        }
        case 4: {
            u8 v;
            if (busy()) v = oamBus_;
            else { v = oam_[oamAt_]; if ((oamAt_ & 3) == 2) v &= 0xE3; }
            refresh(v, 0xFF);
            break;
        }
        case 7: {
            const u32 a = v_ & 0x3FFF;
            if (!busy()) put(a);
            const u8 under = get(NesCart::PROGRAM);
            if (a >= 0x3F00) {
                u32 c = a & 31;
                if (!(c & 3)) c &= 15;
                refresh(static_cast<u8>(palette_[c] & (mask_ & 1 ? 0x30 : 0x3F)), 0x3F);
            } else refresh(buffer_, 0xFF);
            buffer_ = under;
            turn();
            break;
        }
        default: break;
    }
    return bus_;
}

void NesPpu::write(u32 r, u8 v) {
    refresh(v, 0xFF);
    switch (r) {
        case 0: ctrl_ = v; t_ = static_cast<u16>((t_ & ~0xC00) | (v & 3) << 10); cart_.mode(ctrl_, mask_); break;
        case 1: mask_ = v; settle_ = 2; cart_.mode(ctrl_, mask_); break;
        case 3: oamAt_ = v; break;
        case 4:
            if (busy()) { oamAt_ = static_cast<u8>((oamAt_ + 4) & 0xFC); break; }
            if ((oamAt_ & 3) == 2) v &= 0xE3;
            oam_[oamAt_++] = v;
            break;
        case 5:
            if (!second_) { t_ = static_cast<u16>((t_ & ~31) | v >> 3); fine_ = v & 7; }
            else t_ = static_cast<u16>((t_ & ~0x73E0) | (v & 7) << 12 | (v & 0xF8) << 2);
            second_ = !second_;
            break;
        case 6:
            if (!second_) t_ = static_cast<u16>((t_ & 0xFF) | (v & 0x3F) << 8);
            else { t_ = static_cast<u16>((t_ & 0x7F00) | v); next_ = t_; wait_ = 3; }
            second_ = !second_;
            break;
        case 7: {
            const u32 a = v_ & 0x3FFF;
            if (a >= 0x3F00) {
                u32 c = a & 31;
                if (!(c & 3)) c &= 15;
                palette_[c] = v & 0x3F;
            } else { if (!busy()) put(a); cart_.paint(a, v); }
            turn();
            break;
        }
        default: break;
    }
}

} // namespace gpem
