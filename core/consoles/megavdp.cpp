// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "megavdp.h"
#include <algorithm>
#include <cstring>

namespace gpem {

namespace {
enum Slot : u8 { OTHER, FREE, REFRESH, SCROLL, DRAW, FRAME }; // what a slot's for while there's a picture
// Lines are counted from when the counter goes on, which is just after the last dot that's shown
struct Table {
    u16 at[2][211];             // when each is
    u8 hslot[2][211];           // the counter then: half of it
    Slot kind[2][211];
    u8 pair[2][211];            // for DRAW
    Table() {
        for (int w = 0; w < 2; w++) {
            const int n = w ? 210 : 171, first = w ? 165 : 133, last = w ? 182 : 147, on = w ? 229 : 233;
            int t = 0, h = first;
            for (int i = 0; i < n; i++) {
                at[w][i] = static_cast<u16>(t);
                hslot[w][i] = static_cast<u8>(h);
                kind[w][i] = OTHER;
                pair[w][i] = 0;
                t += !w || (h >= 230 && h <= 244) ? 20 : 16;
                const int columns = w ? 20 : 16;
                if (h == (w ? 232 : 243) || h == columns * 8 + 1 || h == columns * 8 + 2 || (!w && h == 144)) kind[w][i] = FREE;
                else if (h == 244) kind[w][i] = SCROLL;
                else if (h == 251) kind[w][i] = DRAW;
                else if (h == 0) kind[w][i] = FRAME;
                else if (h >= 1 && h <= columns * 8) {
                    const int k = (h - 1) / 8 + 1;
                    if ((h - 1) % 8 == 1) kind[w][i] = k % 4 ? FREE : REFRESH;
                    if ((h - 1) % 8 == 3) { kind[w][i] = DRAW; pair[w][i] = static_cast<u8>(k); }
                }
                h = h == last ? on : (h + 1) & 255;
            }
            at[w][n] = LINE;
            hslot[w][n] = 0; kind[w][n] = OTHER; pair[w][n] = 0;
        }
    }
    static constexpr u16 LINE = 3420;
};
const Table& table() { static const Table t; return t; }
}

void MegaVdp::reset() {
    std::memset(vram_, 0, sizeof vram_); std::memset(cram_, 0, sizeof cram_); std::memset(vsram_, 0, sizeof vsram_);
    std::memset(reg_, 0, sizeof reg_); std::memset(sat_, 0, sizeof sat_); std::memset(dots_, 0, sizeof dots_);
    std::memset(sprites_, 0, sizeof sprites_); std::memset(index_, 0, sizeof index_); std::memset(lineA_, 0, sizeof lineA_); std::memset(lineB_, 0, sizeof lineB_);
    for (u16& w : widths_) w = 256;
    for (Entry& e : fifo_) e = {};
    from_ = ended_ = 0;
    line_ = slot_ = composed_ = coloured_ = 0;
    address_ = buffer_ = scroll_[0] = scroll_[1] = 0;
    code_ = head_ = count_ = left_ = 0;
    wide_ = second_ = half_ = dma_ = filling_ = copied_ = want_ = frameInt_ = lineInt_ = over_ = hit_ = full_ = odd_ = done = false;
}

u64 MegaVdp::time() const { return from_ + table().at[wide_][slot_]; }
u32 MegaVdp::hslot() const { return table().hslot[wide_][slot_ < slots() ? slot_ : 0]; }

u64 MegaVdp::wake() const {
    const u32 frame = wide_ ? 45 : 38;
    return line_ == tall() && slot_ <= frame ? from_ + table().at[wide_][frame] : from_ + LINE;
}

void MegaVdp::run(u64 to) { while (time() <= to) step(); }

u64 MegaVdp::step() {
    const Table& t = table();
    const u64 now = time();
    const Slot kind = t.kind[wide_][slot_];
    if (kind == FRAME && line_ == tall()) { frameInt_ = true; ended_ = now; }
    if (line_ < tall()) {
        if (kind == DRAW) {
            const u32 k = t.pair[wide_][slot_];
            if (shown()) fetch(k);
            if (k) compose(k - 1);
        } else if (kind == SCROLL) {
            static const u8 WHICH[4] = {0, 7, 0xF8, 0xFF};
            const u32 at = (reg_[13] & 0x3Fu) << 10 | (line_ & WHICH[reg_[11] & 3]) * 4;
            scroll_[0] = word(at) & 0x3FF;
            scroll_[1] = word(at + 2) & 0x3FF;
        }
    }
    if ((count_ || dma_ || want_) && (resting() ? kind != REFRESH : kind == FREE)) access();
    if (++slot_ >= slots()) begin();
    return now;
}

void MegaVdp::begin() {
    if (line_ < tall()) {
        colour(WIDTH);
        if (left_) left_--; else { left_ = reg_[10]; lineInt_ = true; }
    } else left_ = reg_[10];
    from_ += LINE;
    slot_ = 0;
    if (++line_ >= lines()) line_ = 0;
    wide_ = reg_[12] & 1;
    if (line_ == tall()) { done = true; odd_ = reg_[12] & 2 && !odd_; }
    composed_ = coloured_ = 0;
    if (line_ < tall()) {
        const u32 y = doubled() ? line_ * 2 + odd_ : line_;
        if (y < MOST) widths_[y] = static_cast<u16>(width());
        sprites();
    }
}

// ---------------------------------------------------------------------------------------------
// Getting at its memory

void MegaVdp::byte(u32 a, u8 v) {
    a &= 0xFFFF;
    vram_[a] = v;
    // It keeps its own copy of where the sprites are, which only changes when they're written
    const u32 off = a - ((reg_[5] & (reg_[12] & 1 ? 0x7Eu : 0x7Fu)) << 9);
    if (off < sizeof sat_ && !(off & 4)) sat_[off] = v;
}

void MegaVdp::store(const Entry& e) {
    switch (e.code & 15) {
        case 1: byte(e.address & 0xFFFE, static_cast<u8>(e.address & 1 ? e.value : e.value >> 8)); byte(e.address | 1, static_cast<u8>(e.address & 1 ? e.value >> 8 : e.value)); break;
        case 3: if (line_ < tall()) colour(static_cast<u32>(std::max(0, static_cast<int>(hslot() < 200 ? hslot() * 2 : 0) - 12))); cram_[e.address >> 1 & 63] = e.value & 0xEEE; break;
        case 5: if ((e.address >> 1 & 63) < 40) vsram_[e.address >> 1 & 63] = e.value & 0x7FF; break;
        default: break;
    }
}

void MegaVdp::counted() {
    const u16 left = static_cast<u16>((reg_[19] | reg_[20] << 8) - 1);
    reg_[19] = static_cast<u8>(left);
    reg_[20] = static_cast<u8>(left >> 8);
    const u16 at = static_cast<u16>((reg_[21] | reg_[22] << 8) + 1);
    reg_[21] = static_cast<u8>(at);
    reg_[22] = static_cast<u8>(at >> 8);
    if (!left) { dma_ = filling_ = false; code_ &= 0x1F; }
}

void MegaVdp::access() {
    const u32 kind = reg_[23] >> 6;
    if (dma_ && kind < 2 && count_ < 4) { // from the processor's memory
        const u16 v = source_.fetch((reg_[21] | reg_[22] << 8 | (reg_[23] & 0x7Fu) << 16) << 1);
        fifo_[(head_ + count_++) & 3] = {v, address_, code_};
        address_ = static_cast<u16>(address_ + reg_[15]);
        counted();
    }
    if (count_) {
        const Entry& e = fifo_[head_];
        if ((e.code & 15) == 1 && !half_) { half_ = true; return; } // a byte at a time
        half_ = false;
        store(e);
        head_ = (head_ + 1) & 3;
        count_--;
        if (dma_ && kind == 2) filling_ = true;
    } else if (dma_ && kind == 2 && filling_) {
        const u16 v = fifo_[(head_ + 3) & 3].value;
        if ((code_ & 15) == 1) byte(address_ ^ 1u, static_cast<u8>(v >> 8));
        else store({fifo_[head_].value, address_, code_});
        address_ = static_cast<u16>(address_ + reg_[15]);
        counted();
    } else if (dma_ && kind == 3) {
        if ((copied_ = !copied_)) return;
        byte(address_ ^ 1u, vram_[(reg_[21] | reg_[22] << 8) ^ 1]);
        address_ = static_cast<u16>(address_ + reg_[15]);
        counted();
    } else if (want_) {
        const u16 old = fifo_[head_].value;
        const u32 n = address_ >> 1 & 63;
        switch (code_ & 15) {
            case 0: buffer_ = word(address_); break;
            case 8: buffer_ = static_cast<u16>((old & ~0xEEE) | cram_[n]); break;
            case 4: buffer_ = static_cast<u16>((old & ~0x7FF) | vsram_[n < 40 ? n : 0]); break;
            case 12: buffer_ = static_cast<u16>((old & 0xFF00) | vram_[address_ ^ 1]); break;
            default: break;
        }
        address_ = static_cast<u16>(address_ + reg_[15]);
        want_ = false;
    }
}

u64 MegaVdp::data(u16 v) {
    u64 until = 0;
    second_ = false;
    while (count_ == 4) until = step();
    fifo_[(head_ + count_++) & 3] = {v, address_, code_};
    address_ = static_cast<u16>(address_ + reg_[15]);
    return until;
}

u64 MegaVdp::data(u16* v) {
    u64 until = 0;
    second_ = false;
    if (code_ & 1) { *v = buffer_; return 0; } // it's set to write: a real one would stop there
    while (want_ || count_) until = step();
    *v = buffer_;
    want_ = true;
    return until;
}

u64 MegaVdp::control(u16 v) {
    if (!second_ && (v & 0xC000) == 0x8000) {
        const u32 r = v >> 8 & 31;
        if (r < 24 && (reg_[1] & 4 || r < 11)) {
            if (r == 7 && line_ < tall()) colour(static_cast<u32>(std::max(0, static_cast<int>(hslot() < 200 ? hslot() * 2 : 0) - 12)));
            reg_[r] = static_cast<u8>(v);
        }
        return 0;
    }
    if (!second_) {
        address_ = static_cast<u16>((address_ & 0xC000) | (v & 0x3FFF));
        code_ = static_cast<u8>((code_ & 0x3C) | v >> 14);
        second_ = true;
        return 0;
    }
    address_ = static_cast<u16>((address_ & 0x3FFF) | (v & 3) << 14);
    code_ = static_cast<u8>((code_ & 3) | (v >> 2 & 0x3C));
    second_ = false;
    u64 until = 0;
    if (code_ & 0x20 && reg_[1] & 0x10) {
        dma_ = true;
        filling_ = copied_ = false;
        if (reg_[23] < 0x80) while (dma_) until = step(); // the processor's off the bus until it's all been read
    } else {
        code_ &= 0x1F;
        want_ = !(code_ & 1);
    }
    return until;
}

u16 MegaVdp::status() {
    const u32 h = hslot();
    const bool blank = wide_ ? h >= 179 || h < 5 : h >= 147 || h < 5;
    const u16 v = static_cast<u16>(0x3400 | (count_ == 0) << 9 | (count_ == 4) << 8 | frameInt_ << 7 | over_ << 6 | hit_ << 5 | odd_ << 4
        | ((line_ >= tall() && line_ != lines() - 1) || !shown()) << 3 | blank << 2 | dma_ << 1 | pal);
    over_ = hit_ = second_ = false;
    return v;
}

u16 MegaVdp::counters() const {
    const u32 last = pal ? (reg_[1] & 8 ? 0x10A : 0x102) : (reg_[1] & 8 ? 0x1FF : 0xEA);
    u32 v = line_ > last ? line_ + 512 - lines() : line_;
    if (reg_[12] & 2) { if (doubled()) v = (v << 1 & 0x1FE) | (v >> 7 & 1); else v = (v & 0x1FE) | (v >> 8 & 1); }
    return static_cast<u16>((v & 255) << 8 | hslot());
}

// ---------------------------------------------------------------------------------------------
// The picture

// A dot's four bits of colour, two of palette, and 0x40 if it's in front
void MegaVdp::cells(u8* to, u16 name, u32 row) const {
    const u32 most = doubled() ? 15 : 7;
    if (name & 0x1000) row ^= most;
    const u32 at = ((name & 0x7FFu) << (doubled() ? 6 : 5)) + row * 4;
    const u8 look = static_cast<u8>(name >> 9 & 0x70);
    const u32 v = static_cast<u32>(word(at)) << 16 | word(at + 2);
    if (name & 0x800) for (int i = 0; i < 8; i++) to[i] = static_cast<u8>(look | (v >> i * 4 & 15));
    else for (int i = 0; i < 8; i++) to[i] = static_cast<u8>(look | (v >> (28 - i * 4) & 15));
}

void MegaVdp::fetch(u32 k) {
    static const u8 WIDE[4] = {32, 64, 32, 128}, HIGH[4] = {32, 64, 64, 128};
    const u32 shape = reg_[16] & 3, w = WIDE[shape], h = HIGH[reg_[16] >> 4 & 3];
    const u32 y = doubled() ? line_ * 2 + odd_ : line_, deep = doubled() ? 4 : 3;
    const u32 edge = (reg_[18] & 31u) * 8, side = reg_[17] & 31;
    const bool whole = reg_[18] & 0x80 ? line_ >= edge : line_ < edge;
    const auto covered = [&](u32 c) { return whole || (reg_[17] & 0x80 ? c >= side : c < side); };
    for (int p = 0; p < 2; p++) {
        u8* const to = (p ? lineB_ : lineA_) + k * 16;
        if (!p && k && covered(k - 1)) {
            const u32 across = reg_[12] & 1 ? 64 : 32, base = (reg_[3] & (reg_[12] & 1 ? 0x3Cu : 0x3Eu)) << 10, x = (k - 1) * 2;
            const u32 at = base + ((y >> deep) * across + x) * 2;
            cells(to, word(at), y & ((1u << deep) - 1));
            cells(to + 8, word(at + 2), y & ((1u << deep) - 1));
            if (covered(k)) continue;
            // and what scrolls begins again after it
        }
        const u32 fine = scroll_[p] & 15;
        const u32 v = reg_[11] & 4 ? (k ? vsram_[(k - 1) * 2 + static_cast<u32>(p)] : reg_[12] & 1 ? vsram_[38] & vsram_[39] : 0) : vsram_[p];
        const u32 row = (y + v) & (doubled() ? 0x7FF : 0x3FF), column = ((k * 16 - 16u - (scroll_[p] & 0x3F0)) >> 3) & (w - 1);
        const u32 base = p ? (reg_[4] & 7u) << 13 : (reg_[2] & 0x38u) << 10;
        const u32 at = base + ((((shape == 2 ? 0 : row >> deep) & (h - 1)) * w * 2) & 0x1FFF);
        u8 got[16];
        cells(got, word(at + column * 2), row & ((1u << deep) - 1));
        cells(got + 8, word(at + ((column + 1) & (w - 1)) * 2), row & ((1u << deep) - 1));
        if (!p && k && covered(k - 1)) { std::memcpy(to + 16, got + 16 - fine, fine); continue; }
        std::memcpy(to + fine, got, 16);
    }
}

void MegaVdp::compose(u32 column) {
    const u32 x0 = column * 16, back = reg_[7] & 63;
    if (x0 + 16 > WIDTH) return;
    composed_ = x0 + 16;
    if (!shown()) { std::memset(index_ + x0, static_cast<int>(back), 16); return; }
    const u8 *const as = lineA_ + 16 + x0, *const bs = lineB_ + 16 + x0;
    const bool shades = reg_[12] & 8;
    for (u32 i = 0; i < 16; i++) {
        const u8 a = as[i], b = bs[i], s = sprites_[x0 + i];
        u32 v = back;
        bool front = false;
        if (a & 0x40 && a & 15) { v = a & 63; front = true; }
        else if (b & 0x40 && b & 15) { v = b & 63; front = true; }
        else if (a & 15) v = a & 63;
        else if (b & 15) v = b & 63;
        const bool over = s & 15 && (s & 0x40 || !front);
        if (!shades) { index_[x0 + i] = static_cast<u8>(over ? s & 63 : v); continue; }
        const u32 dark = (a | b) & 0x40 ? 0 : 0x40;
        if (!over) v |= dark;
        else if ((s & 63) == 62) v |= dark ? 0 : 0x80;  // lights what's behind it
        else if ((s & 63) == 63) v |= 0x40;             // and this puts it in shadow
        else v = (s & 63) | (s & 0x40 || (s & 15) == 14 ? 0 : dark);
        index_[x0 + i] = static_cast<u8>(v);
    }
    if (reg_[0] & 0x20 && !column) std::memset(index_, static_cast<int>(back), 8);
}

void MegaVdp::colour(u32 to) {
    const u32 y = doubled() ? line_ * 2 + odd_ : line_;
    if (y >= MOST) return;
    for (to = std::min(to, composed_); coloured_ < to; coloured_++) {
        const u32 i = index_[coloured_], c = cram_[i & 63];
        dots_[y * WIDTH + coloured_] = static_cast<u16>((c >> 1 & 7) | (c >> 2 & 0x38) | (c >> 3 & 0x1C0) | (i & 0xC0) << 3);
    }
}

u32 MegaVdp::rgb(u16 c) {
    static const u8 LEVEL[3][8] = {{0, 52, 87, 116, 144, 172, 206, 255}, {0, 29, 52, 70, 87, 101, 116, 130}, {130, 144, 158, 172, 187, 206, 228, 255}};
    const u8* const l = LEVEL[c >> 9 > 2 ? 2 : c >> 9];
    return static_cast<u32>(l[c & 7] << 16 | l[c >> 3 & 7] << 8 | l[c >> 6 & 7]);
}

void MegaVdp::sprites() {
    std::memset(sprites_, 0, sizeof sprites_);
    if (!shown()) { full_ = false; return; }
    const bool wide = reg_[12] & 1, dbl = doubled();
    const u32 base = (reg_[5] & (wide ? 0x7Eu : 0x7Fu)) << 9, most = wide ? 80 : 64;
    const int y = dbl ? static_cast<int>(line_ * 2 + odd_) + 256 : static_cast<int>(line_) + 128;
    int dots = wide ? 320 : 256;
    u32 n = 0, on = 0;
    bool seen = full_, masked = false;
    full_ = false;
    for (u32 i = 0; i < most; i++) {
        const u8* const s = sat_ + n * 8;
        const int top = (s[0] << 8 | s[1]) & (dbl ? 0x3FF : 0x1FF), across = (s[2] >> 2 & 3) + 1, down = (s[2] & 3) + 1;
        const int row = y - top, cell = dbl ? 16 : 8;
        if (row >= 0 && row < down * cell) {
            if (on++ == (wide ? 20u : 16u)) { over_ = true; break; }
            const u16 name = word(base + n * 8 + 4);
            const int x = (word(base + n * 8 + 6) & 0x1FF) - 128;
            if (x != -128) seen = true;
            else if (seen) masked = true;
            const int r = name & 0x1000 ? down * cell - 1 - row : row;
            for (int c = 0; c < across; c++) {
                if (dots <= 0) { full_ = true; break; }
                dots -= 8;
                if (masked) continue;
                const u32 tile = (name + static_cast<u32>((name & 0x800 ? across - 1 - c : c) * down + r / cell)) & 0x7FF;
                u8 got[8];
                cells(got, static_cast<u16>((name & 0xE800) | tile), static_cast<u32>(r % cell));
                for (int j = 0; j < 8; j++) {
                    const int at = x + c * 8 + j;
                    if (at < 0 || at >= (wide ? 320 : 256) || !(got[j] & 15)) continue;
                    if (sprites_[at] & 15) hit_ = true; else sprites_[at] = got[j];
                }
            }
            if (full_) { over_ = true; break; }
        }
        n = s[3] & 0x7F;
        if (!n || n >= most) break;
    }
}

} // namespace gpem
