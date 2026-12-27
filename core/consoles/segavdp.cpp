// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "segavdp.h"
#include "../console.h"
#include <cstring>

namespace gpem {

void SegaVdp::reset() {
    std::memset(vram_, 0, sizeof vram_);
    std::memset(cram_, 0, sizeof cram_);
    std::memset(dots_, 0, sizeof dots_);
    std::memset(sprites_, 0, sizeof sprites_);
    static const u8 START[16] = {0x36, 0x80, 0xFF, 0xFF, 0xFF, 0xFF, 0xFB, 0, 0, 0, 0xFF}; // as Sega's BIOS leaves them
    if (first) std::memset(reg_, 0, sizeof reg_); else std::memcpy(reg_, START, sizeof reg_);
    for (u32 i = 0; i < 32; i++) colour(i);
    line_ = at_ = drawn_ = met_ = 0;
    now_ = 0;
    address_ = 0;
    code_ = buffer_ = low_ = scrollX_ = scrollY_ = 0;
    second_ = frameInt_ = lineInt_ = over_ = hit_ = late_ = done = false;
    left_ = 0xFF;
    tall_ = 192;
}

static u16 six(u32 c) { return static_cast<u16>((c & 3) * 0x500 | (c >> 2 & 3) * 0x50 | (c >> 4 & 3) * 5); } // two bits of each
void SegaVdp::colour(u32 i) {
    if (gear) {
        const u32 c = cram_[i * 2] | cram_[i * 2 + 1] << 8;
        colours_[i] = static_cast<u16>((c & 15) << 8 | (c & 0xF0) | (c >> 8 & 15));
    } else colours_[i] = six(cram_[i]);
}

// The steps of a line: the frame's interrupt, the line's, the counter, then the dots
void SegaVdp::run(u64 to) {
    while (now_ < to) {
        const u32 next = at_ < 4 ? 4 : at_ < 6 ? 6 : LINE;
        const u32 n = static_cast<u32>(std::min<u64>(next - at_, to - now_));
        at_ += n;
        now_ += n;
        if (at_ == 4) {
            if (line_ <= tall_) { if (left_-- == 0) { left_ = reg_[10]; lineInt_ = true; } }
            else left_ = reg_[10];
        } else if (at_ == 6) {
            if (late_) { over_ = true; late_ = false; }
        } else if (at_ == LINE) {
            draw(WIDTH);
            meet(WIDTH);
            at_ = drawn_ = met_ = 0;
            if (++line_ >= lines()) line_ = 0;
            begin();
        }
    }
    if (at_ > FIRST) draw(std::min(WIDTH, (at_ - FIRST) / 2));
    if (at_ > MEET) meet(std::min(WIDTH, (at_ - MEET) / 2));
}

void SegaVdp::begin() {
    if (line_ == 0) {
        scrollY_ = reg_[9];
        tall_ = !four() || !(reg_[0] & 2) ? 192 : (reg_[1] & 0x18) == 0x10 ? 224 : (reg_[1] & 0x18) == 8 ? 240 : 192;
    }
    if (line_ == tall_) done = true;
    if (line_ == tall_ + !first) frameInt_ = true;
    scrollX_ = reg_[8];
    if (four()) find(); else if (line_ < tall_) findOld(); else std::memset(sprites_, 0, sizeof sprites_);
}

// It goes by the counter that programs see, so they're there in the border too: not to be seen, but they can meet
void SegaVdp::find() {
    std::memset(sprites_, 0, sizeof sprites_);
    const u8* const list = &vram_[(reg_[5] & 0x7E) << 7];
    const int zoom = reg_[1] & 1, high = reg_[1] & 2 ? 16 : 8, back = reg_[0] & 8, count = counted(line_);
    int n = 0;
    for (int i = 0; i < 64; i++) {
        if (list[i] == 0xD0 && tall_ == 192) break;
        const int row = ((count - list[i] - 1) & 255) >> zoom;
        if (row >= high) continue;
        if (++n > 8) { late_ = line_ < tall_; break; }
        const int x = list[128 + i * 2] - back;
        u32 tile = list[129 + i * 2] | (reg_[6] & 4) << 6;
        if (high == 16) tile &= ~1u;
        const u8* const p = &vram_[(tile * 32 + static_cast<u32>(row) * 4) & 0x3FFF];
        for (int k = 0; k < 8 << zoom; k++) {
            const int at = x + k, b = 7 - (k >> zoom);
            if (at < 0 || at > 255) continue;
            const u32 c = (p[0] >> b & 1) | (p[1] >> b & 1) << 1 | (p[2] >> b & 1) << 2 | (p[3] >> b & 1) << 3;
            if (!c) continue;
            if (sprites_[at]) sprites_[at] |= 0x80; else sprites_[at] = static_cast<u8>(c);
        }
    }
}

// Four to a line, each in one colour
void SegaVdp::findOld() {
    std::memset(sprites_, 0, sizeof sprites_);
    if ((reg_[1] & 0x10) != 0) return; // none with text
    const u8* const list = &vram_[(reg_[5] & 0x7F) << 7];
    const int zoom = reg_[1] & 1, high = reg_[1] & 2 ? 16 : 8;
    int n = 0;
    for (int i = 0; i < 32; i++) {
        const u8* const e = &list[i * 4];
        if (first && !over_ && !late_) low_ = static_cast<u8>(i);
        int y = e[0];
        if (y == 0xD0) break;
        if (++y > 240) y -= 256;
        const int row = (static_cast<int>(line_) - y) >> zoom;
        if (static_cast<int>(line_) < y || row >= high) continue;
        if (++n > 4) { late_ = true; break; }
        const int x = e[1] - (e[3] & 0x80 ? 32 : 0);
        const u32 at0 = ((reg_[6] & 7) << 11) + (high == 16 ? e[2] & 0xFCu : e[2]) * 8 + static_cast<u32>(row);
        const u32 bits = static_cast<u32>(vram_[at0 & 0x3FFF] << 8 | vram_[(at0 + 16) & 0x3FFF]);
        for (int k = 0; k < high << zoom; k++) {
            const int at = x + k;
            if (at < 0 || at > 255 || !(bits << (k >> zoom) & 0x8000)) continue;
            if (sprites_[at]) { sprites_[at] |= 0x80; if (!(sprites_[at] & 15)) sprites_[at] |= e[3] & 15; }
            else sprites_[at] = static_cast<u8>(0x40 | (e[3] & 15));
        }
    }
}

u32 SegaVdp::old(u32 x) const {
    const u32 y = line_, names = (reg_[2] & 15u) << 10, how = (reg_[1] & 0x10 ? 1u : 0) | (reg_[0] & 2) | (reg_[1] & 8 ? 4u : 0);
    if (how & 1) { // text, of 40 across
        if (x < 8 || x >= 248) return 0;
        const u32 c = vram_[(names + y / 8 * 40 + (x - 8) / 6) & 0x3FFF];
        return vram_[((reg_[4] & 7) << 11) + c * 8 + (y & 7)] >> (7 - (x - 8) % 6) & 1 ? reg_[7] >> 4 : 0;
    }
    const u32 c = vram_[names + y / 8 * 32 + x / 8];
    if (how & 4) { const u8 v = vram_[((reg_[4] & 7) << 11) + c * 8 + (y >> 2 & 7)]; return x & 4 ? v & 15 : v >> 4; }
    u8 p, k;
    if (how & 2) {
        const u32 at = (y / 64 * 256 + c) * 8 + (y & 7);
        p = vram_[((reg_[4] & 4) << 11) + (at & ((reg_[4] & 3u) << 11 | 0x7FF))];
        k = vram_[((reg_[3] & 0x80) << 6) + (at & ((reg_[3] & 0x7Fu) << 6 | 0x3F))];
    } else {
        p = vram_[((reg_[4] & 7) << 11) + c * 8 + (y & 7)];
        k = vram_[(reg_[3] << 6) + c / 8];
    }
    return p >> (7 - (x & 7)) & 1 ? k >> 4 : k & 15;
}

void SegaVdp::draw(u32 to) {
    if (line_ >= tall_) return;
    u16* const out = &dots_[line_ * WIDTH];
    static const u16 TI[16] = {0, 0, 0x2C4, 0x5D7, 0x55E, 0x77F, 0xD55, 0x4EF, 0xF55, 0xF77, 0xDC5, 0xEC8, 0x2B4, 0xC5B, 0xCCC, 0xFFF};
    if (!(reg_[1] & 0x40)) { const u16 c = first ? TI[reg_[7] & 15] : colours_[16 + (reg_[7] & 15)]; while (drawn_ < to) out[drawn_++] = c; return; }
    if (!four()) {
        // The TMS9918's colours, as near as these can come to them
        static const u8 NEAR[16] = {0x00, 0x00, 0x08, 0x0C, 0x10, 0x30, 0x01, 0x3C, 0x02, 0x03, 0x05, 0x0F, 0x04, 0x33, 0x15, 0x3F};
        for (; drawn_ < to; drawn_++) {
            const u8 s = sprites_[drawn_];
            u32 c = s & 15 ? s & 15 : old(drawn_);
            if (!c) c = reg_[7] & 15;
            out[drawn_] = first ? TI[c] : six(NEAR[c]);
        }
        return;
    }
    const u32 across = reg_[0] & 0x40 && line_ < 16 ? 0 : scrollX_, names = tall_ == 192 ? (reg_[2] & 14u) << 10 : (reg_[2] & 12u) << 10 | 0x700;
    u32 last = ~0u, tile = 0;
    const u8* p = vram_;
    for (; drawn_ < to; drawn_++) {
        const u32 x = drawn_, from = (x - across) & 255, fixed = reg_[0] & 0x80 && x >= 192 + (across & 7);
        if (const u32 which = from >> 3 | fixed << 5; which != last) {
            last = which;
            const u32 y = (line_ + (fixed ? 0u : scrollY_)) % (tall_ == 192 ? 224 : 256);
            const u8* const e = &vram_[(names + (y >> 3) * 64 + (from >> 3) * 2) & 0x3FFF];
            tile = e[0] | e[1] << 8;
            p = &vram_[(tile & 511) * 32 + ((tile & 0x400 ? 7 - y : y) & 7) * 4];
        }
        const u32 b = tile & 0x200 ? from & 7 : 7 - (from & 7);
        const u32 c = (p[0] >> b & 1) | (p[1] >> b & 1) << 1 | (p[2] >> b & 1) << 2 | (p[3] >> b & 1) << 3;
        const u8 s = sprites_[x];
        if (reg_[0] & 0x20 && x < 8) out[x] = colours_[16 + (reg_[7] & 15)];
        else if (s && !(tile & 0x1000 && c)) out[x] = colours_[16 + (s & 15)];
        else out[x] = colours_[(tile >> 7 & 16) + c];
    }
}

void SegaVdp::meet(u32 to) {
    for (; met_ < to; met_++) if (sprites_[met_] & 0x80 && reg_[1] & 0x40) hit_ = true;
}

u8 SegaVdp::data() {
    second_ = false;
    const u8 v = buffer_;
    buffer_ = vram_[address_];
    address_ = (address_ + 1) & 0x3FFF;
    return v;
}

u8 SegaVdp::status() {
    const u8 v = static_cast<u8>((frameInt_ && !(line_ == tall_ + !first && at_ < 6) ? 0x80 : 0) | (over_ ? 0x40 : 0) | (hit_ ? 0x20 : 0) | (first ? low_ & 31 : 0x1F));
    second_ = frameInt_ = lineInt_ = over_ = hit_ = false;
    return v;
}

void SegaVdp::data(u8 v) {
    second_ = false;
    buffer_ = v;
    if (code_ != 3 || first) vram_[address_] = v;
    else if (!gear) { cram_[address_ & 31] = v; colour(address_ & 31); }
    else if (!(address_ & 1)) low_ = v;
    else { cram_[address_ & 62] = low_; cram_[address_ & 63] = v; colour(address_ >> 1 & 31); }
    address_ = (address_ + 1) & 0x3FFF;
}

void SegaVdp::control(u8 v) {
    if (!second_) { second_ = true; address_ = static_cast<u16>((address_ & 0x3F00) | v); return; }
    second_ = false;
    code_ = v >> 6;
    address_ = static_cast<u16>((v & 0x3F) << 8 | (address_ & 0xFF));
    if (code_ == 0) { buffer_ = vram_[address_]; address_ = (address_ + 1) & 0x3FFF; }
    else if (first ? code_ > 1 : code_ == 2) reg_[v & (first ? 7 : 15)] = static_cast<u8>(address_);
}

u8 SegaVdp::counted(u32 n) const {
    static const u32 LAST[2][3] = {{0xDA, 0xEA, 0x106}, {0xF2, 0x102, 0x10A}}; // then it goes back, to end on 0xFF
    const u32 last = LAST[pal][tall_ == 192 ? 0 : tall_ == 224 ? 1 : 2];
    return static_cast<u8>(n > last ? n + 256 - lines() : n);
}
u8 SegaVdp::lineCounter() const { return counted(at_ >= 4 ? line_ : line_ ? line_ - 1 : lines() - 1); }

u8 SegaVdp::dotCounter() const {
    int h = static_cast<int>(at_ / 2) - 18;
    if (h > 295) h -= 342;
    return static_cast<u8>(h >> 1);
}

// ---------------------------------------------------------------------------------------------

void SegaSound::reset() {
    for (int i = 0; i < 4; i++) { volume_[i] = 15; count_[i] = 0; high_[i] = false; }
    for (u16& p : period_) p = 0;
    noise_ = latch_ = 0;
    sides_ = 0xFF;
    shift_ = 0x8000;
}

void SegaSound::write(u8 v) {
    if (v & 0x80) latch_ = v >> 4 & 7;
    const int n = latch_ >> 1;
    if (latch_ & 1) volume_[n] = v & 15;
    else if (n == 3) { noise_ = v & 7; shift_ = first ? 0x4000 : 0x8000; }
    else if (v & 0x80) period_[n] = static_cast<u16>((period_[n] & 0x3F0) | (v & 15));
    else period_[n] = static_cast<u16>((period_[n] & 15) | (v & 0x3F) << 4);
}

void SegaSound::tick(std::vector<int16_t>& out, Mixer& mixer) {
    int side[2];
    tick(side);
    mixer.add(side[0], side[1], out);
}

void SegaSound::tick(int (&side)[2]) {
    static const int LEVEL[16] = {7000, 5560, 4417, 3508, 2787, 2214, 1758, 1397, 1109, 881, 700, 556, 442, 351, 279, 0}; // 2 dB apart
    int now[4];
    for (int i = 0; i < 3; i++) {
        if (count_[i]) count_[i]--;
        if (!count_[i]) { count_[i] = first && !period_[i] ? 1024 : period_[i]; high_[i] = (!first && period_[i] < 2) || !high_[i]; } // one that's too high to hear holds still: speech is played so
        now[i] = high_[i] ? LEVEL[volume_[i]] : 0;
    }
    if (count_[3]) count_[3]--;
    if (!count_[3]) {
        count_[3] = (noise_ & 3) == 3 ? period_[2] : static_cast<u16>(16 << (noise_ & 3));
        if ((high_[3] = !high_[3])) shift_ = first ? static_cast<u16>(shift_ >> 1 | ((noise_ & 4 ? shift_ ^ shift_ >> 1 : shift_) & 1) << 14) : static_cast<u16>(shift_ >> 1 | ((noise_ & 4 ? shift_ ^ shift_ >> 3 : shift_) & 1) << 15);
    }
    now[3] = shift_ & 1 ? LEVEL[volume_[3]] : 0;
    side[0] = side[1] = 0;
    for (int i = 0; i < 4; i++) { if (sides_ & 0x10 << i) side[0] += now[i]; if (sides_ & 1 << i) side[1] += now[i]; }
}

} // namespace gpem
