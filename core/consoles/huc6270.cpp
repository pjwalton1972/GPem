// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "huc6270.h"
#include <cstring>

namespace gpem {

enum : u8 { COLLIDED = 1, CROWDED = 2, RASTER = 4, SPRITES = 8, COPIED = 16, BLANK = 32, BUSY = 64 };

void Huc6270::reset() {
    std::memset(vram_, 0, sizeof vram_);
    std::memset(sprites_, 0, sizeof sprites_);
    std::memset(palette_, 0, sizeof palette_);
    std::memset(reg_, 0, sizeof reg_);
    std::memset(dots_, 0, sizeof dots_);
    for (u16& w : widths_) w = 256;
    reg_[10] = 0x0202; reg_[11] = 0x041F; reg_[12] = 0x0F02; reg_[13] = 0xEF; reg_[14] = 4;
    which_ = status_ = latch_ = control_ = step_ = 0;
    buffer_ = colour_ = raster_ = y_ = x_ = 0;
    copyAt_ = copied_ = now_ = 0;
    copySprites_ = yNew_ = active_ = done = false;
    burst_ = true;
    at_ = line_ = shown_ = 0;
    wide_ = 256; tall_ = 240;
    plan();
}

// A line, from where the one before stops being drawn: 0, the scroll is noted; 1, the dots begin; 2, they end, and it counts; 3, the line does
void Huc6270::plan() {
    const u32 d = divide() * 8, start = std::min(((reg_[10] & 31u) + (reg_[10] >> 8 & 127u) + 2) * d, LINE - 200), end = std::min(start + ((reg_[11] & 127u) + 1) * d, LINE - 1);
    next_ = std::max(at_, step_ == 0 ? start - std::min(start, 3 * d) : step_ == 1 ? start : step_ == 2 ? end : LINE);
}

void Huc6270::run(u64 to) {
    while (now_ + (next_ - at_) <= to) {
        now_ += next_ - at_;
        at_ = next_;
        event();
        plan();
    }
    at_ += static_cast<u32>(to > now_ ? to - now_ : 0);
    now_ = std::max(now_, to);
    if (copied_ && now_ >= copied_) { copied_ = 0; if (reg_[15] & 1) ask(SPRITES); }
    if (copyAt_ && now_ >= copyAt_) { copyAt_ = 0; status_ &= static_cast<u8>(~BUSY); if (reg_[15] & 2) ask(COPIED); }
}

void Huc6270::event() {
    const u32 first = top(), lines = control_ & 4 ? 263 : 262;
    switch (step_) {
        case 0:
            if (line_ == first) { active_ = true; y_ = reg_[8]; burst_ = !(reg_[5] & 0xC0); }
            else if (active_) y_ = yNew_ ? static_cast<u16>(reg_[8] + 1) : static_cast<u16>(y_ + 1);
            yNew_ = false;
            x_ = reg_[7];
            step_ = 1;
            break;
        case 1:
            draw();
            step_ = 2;
            break;
        case 2:
            raster_ = line_ + 1 == first ? 64 : static_cast<u16>(raster_ + 1);
            if (raster_ == (reg_[6] & 1023) && reg_[5] & 4) ask(RASTER);
            if (active_ && (line_ + 1 == first + deep() || line_ + 1 == lines)) blank();
            step_ = 3;
            break;
        default:
            at_ = 0;
            step_ = 0;
            if (++line_ >= lines) { line_ = 0; done = true; }
            break;
    }
}

void Huc6270::blank() {
    active_ = false;
    burst_ = true;
    if (reg_[5] & 8) ask(BLANK);
    if (copySprites_ || reg_[15] & 16) {
        for (u32 i = 0; i < 256; i++) sprites_[i] = get(static_cast<u16>(reg_[19] + i));
        copySprites_ = false;
        copied_ = now_ + 1024 * divide();
    }
    tall_ = deep() <= 226 ? 224 : 240;
}

void Huc6270::copy() {
    status_ |= BUSY;
    const int from = reg_[15] & 4 ? -1 : 1, to = reg_[15] & 8 ? -1 : 1;
    const u32 n = reg_[18] + 1u;
    for (u32 i = 0; i < n; i++) { put(reg_[17], get(reg_[16])); reg_[16] = static_cast<u16>(reg_[16] + from); reg_[17] = static_cast<u16>(reg_[17] + to); }
    reg_[18] = 0xFFFF;
    copyAt_ = now_ + n * 4 * divide();
}

void Huc6270::sprites(u16* out, u32 w) {
    static constexpr u32 HIGH[4] = {16, 32, 64, 64};
    static constexpr u16 KEEP[4] = {0x3FF, 0x3FD, 0x3F9, 0x3F9};
    const int y = raster_; // which starts at 64, as their places do
    u8 taken[WIDEST + 64] = {}; // 1 if there's a dot of one, 2 if it's the first's
    u32 n = 0;
    for (u32 i = 0; i < 64; i++) {
        const u16* const e = &sprites_[i * 4];
        const u16 how = e[3];
        const u32 high = HIGH[how >> 12 & 3];
        const int row0 = y - (e[0] & 1023);
        if (row0 < 0 || row0 >= static_cast<int>(high)) continue;
        const u32 row = how & 0x8000 ? high - 1 - static_cast<u32>(row0) : static_cast<u32>(row0);
        const bool wide = how & 0x100;
        u16 code = (e[2] >> 1) & KEEP[how >> 12 & 3];
        if (wide) code &= 0x3FE;
        code = static_cast<u16>(code + (row >> 4) * 2);
        for (u32 part = 0; part < (wide ? 2u : 1u); part++) {
            if (n++ == 16) { if (reg_[5] & 2) ask(CROWDED); return; }
            const u16 at = static_cast<u16>((code + (wide && how & 0x800 ? 1 - part : part)) * 64 + (row & 15));
            const u16 p[4] = {get(at), get(static_cast<u16>(at + 16)), get(static_cast<u16>(at + 32)), get(static_cast<u16>(at + 48))};
            if (!(p[0] | p[1] | p[2] | p[3])) continue;
            const int x = static_cast<int>(e[1] & 1023) - 32 + static_cast<int>(part * 16);
            for (int k = 0; k < 16; k++) {
                const int to = x + k;
                if (to < 0 || to >= static_cast<int>(w)) continue;
                const int b = how & 0x800 ? k : 15 - k;
                const u32 c = (p[0] >> b & 1) | (p[1] >> b & 1) << 1 | (p[2] >> b & 1) << 2 | (p[3] >> b & 1) << 3;
                if (!c) continue;
                if (taken[to]) { if (taken[to] == 2 && reg_[5] & 1) ask(COLLIDED); continue; }
                taken[to] = i ? 1 : 2;
                if (how & 0x80 || !(out[to] & 15)) out[to] = static_cast<u16>(0x100 | (how & 15) << 4 | c);
            }
        }
    }
}

void Huc6270::draw() {
    // The picture, with whatever's round it if it's short
    const int spare = (static_cast<int>(tall_) - static_cast<int>(std::min(deep(), 262u))) / 2;
    const u32 from = static_cast<u32>(std::max(0, static_cast<int>(top()) - spare));
    if (line_ < from || line_ - from >= TALLEST) return;
    const u32 y = line_ - from, w = std::min(((reg_[11] & 127u) + 1) * 8, WIDEST);
    u16* const out = &dots_[y * WIDEST];
    widths_[y] = static_cast<u16>(std::max(w, 8u));
    if (active_ && line_ == top()) wide_ = std::max(256u, w);
    if (!active_ || burst_) { std::fill_n(out, w, palette_[256]); return; }
    if (reg_[5] & 0x80) {
        static constexpr u32 WIDE[4] = {32, 64, 128, 128};
        const u32 across = WIDE[reg_[9] >> 4 & 3], down = reg_[9] & 0x40 ? 64 : 32;
        const u32 row = (y_ >> 3) % down * across, fine = y_ & 7;
        int x = -static_cast<int>(x_ & 7);
        for (u32 tile = x_ >> 3; x < static_cast<int>(w); tile++, x += 8) {
            const u16 e = get(static_cast<u16>(row + tile % across));
            const u32 at = (e & 0xFFFu) * 16 + fine;
            const u16 p = get(static_cast<u16>(at)), q = get(static_cast<u16>(at + 8)), pal = static_cast<u16>(e >> 12 << 4);
            for (int k = 0; k < 8; k++) if (x + k >= 0 && x + k < static_cast<int>(w)) {
                const int b = 7 - k;
                out[x + k] = static_cast<u16>(pal | (p >> b & 1) | (p >> (b + 8) & 1) << 1 | (q >> b & 1) << 2 | (q >> (b + 8) & 1) << 3);
            }
        }
    } else std::fill_n(out, w, u16(0));
    if (reg_[5] & 0x40) sprites(out, w);
    for (u32 x = 0; x < w; x++) out[x] = palette_[out[x] & 15 ? out[x] : 0];
}

u8 Huc6270::read(u32 a) {
    switch (a & 3) {
        case 0: { const u8 v = status_; status_ &= BUSY; return v; }
        case 2: return static_cast<u8>(buffer_);
        case 3: {
            const u8 v = static_cast<u8>(buffer_ >> 8);
            if (which_ == 2) { reg_[1] = static_cast<u16>(reg_[1] + more()); buffer_ = get(reg_[1]); }
            return v;
        }
        default: return 0;
    }
}

void Huc6270::store(u16 v) { put(reg_[0], v); reg_[0] = static_cast<u16>(reg_[0] + more()); }

void Huc6270::write(u32 a, u8 v) {
    if ((a & 3) == 0) { which_ = v & 31; return; }
    if ((a & 3) == 1) return;
    const bool high = a & 1;
    if (which_ == 2) { if (high) store(static_cast<u16>(latch_ | v << 8)); else latch_ = v; return; }
    u16& r = reg_[which_];
    r = high ? static_cast<u16>((r & 0xFF) | v << 8) : static_cast<u16>((r & 0xFF00) | v);
    switch (which_) {
        case 1: if (high) buffer_ = get(r); break;
        case 8: r &= 511; yNew_ = true; break;
        case 18: if (high) copy(); break;
        case 19: copySprites_ = true; break;
        case 10: case 11: plan(); break;
        default: break;
    }
}

u8 Huc6270::colourRead(u32 a) {
    switch (a & 7) {
        case 4: return static_cast<u8>(palette_[colour_]);
        case 5: { const u8 v = static_cast<u8>(palette_[colour_] >> 8 | 0xFE); colour_ = (colour_ + 1) & 511; return v; }
        default: return 0xFF;
    }
}

void Huc6270::colourWrite(u32 a, u8 v) {
    switch (a & 7) {
        case 0: control_ = v; plan(); break;
        case 2: colour_ = static_cast<u16>((colour_ & 0x100) | v); break;
        case 3: colour_ = static_cast<u16>((colour_ & 0xFF) | (v & 1) << 8); break;
        case 4: palette_[colour_] = static_cast<u16>((palette_[colour_] & 0x100) | v); break;
        case 5: palette_[colour_] = static_cast<u16>((palette_[colour_] & 0xFF) | (v & 1) << 8); colour_ = (colour_ + 1) & 511; break;
        default: break;
    }
}

} // namespace gpem
