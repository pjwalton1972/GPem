// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "nescart.h"
#include <algorithm>
#include <cstring>

namespace gpem {

bool NesCart::known(const std::vector<u8>& d) { return d.size() >= 16 + 0x2000 && !std::memcmp(d.data(), "NES\x1A", 4); }

NesCart::NesCart(const std::vector<u8>& d) {
    if (!known(d)) { prg_.assign(0x8000, 0xFF); chrRam_.assign(0x2000, 0); ram_.assign(0x2000, 0); works_ = false; reset(); return; }
    const bool two = (d[7] & 12) == 8, dirty = !two && (d[12] | d[13] | d[14] | d[15]); // some had a name written over the end of it
    board_ = d[6] >> 4 | (dirty ? 0 : d[7] & 0xF0) | (two ? (d[8] & 15) << 8 : 0);
    sub_ = two ? d[8] >> 4 : 0;
    upright_ = d[6] & 1;
    battery_ = d[6] & 2;
    four_ = d[6] & 8;
    pal_ = two ? (d[12] & 3) == 1 : !dirty && d[9] & 1;
    const auto size = [&](u32 low, u32 high, u32 unit) -> size_t {
        if (!two || high < 15) return (low | (two ? high << 8 : 0)) * size_t(unit);
        return std::min<size_t>((size_t(1) << std::min<u32>(low >> 2, 24)) * ((low & 3) * 2 + 1), 1 << 25);
    };
    size_t at = 16 + (d[6] & 4 ? 512 : 0);
    const auto take = [&](size_t n, std::vector<u8>& to) {
        if (at < d.size()) to.assign(d.begin() + static_cast<ptrdiff_t>(at), d.begin() + static_cast<ptrdiff_t>(std::min(d.size(), at + n)));
        at += n;
        to.resize(n, 0xFF);
    };
    const size_t p = size(d[4], d[9] & 15, 0x4000);
    take(std::max<size_t>(0x2000, std::min<size_t>(p ? p : 0x400000, std::max(d.size(), size_t(0x4000)))), prg_);
    take(std::min<size_t>(size(d[5], d[9] >> 4, 0x2000), d.size()), chr_);
    const auto shifted = [](u32 n) { return n ? size_t(64) << n : 0; };
    size_t chrRam = two ? shifted(d[11] & 15) + shifted(d[11] >> 4) : chr_.empty() ? (board_ == 13 ? 0x4000 : board_ == 30 || board_ == 28 ? 0x8000 : 0x2000) : 0;
    if (board_ == 119) chrRam = 0x2000;
    if (chr_.empty() && !chrRam) chrRam = 0x2000;
    chrRam_.assign(chrRam ? (std::min<size_t>(chrRam, 1 << 20) + 0x3FF) & ~size_t(0x3FF) : 0, 0);
    size_t ram = two ? shifted(d[10] & 15) + shifted(d[10] >> 4) : board_ == 5 ? 0x10000 : board_ == 1 ? 0x8000 : 0x2000;
    if (ram && ram < 0x2000) ram = 0x2000;
    ram_.assign((std::min<size_t>(ram, 1 << 20) + 0x1FFF) & ~size_t(0x1FFF), 0);
    static const u16 HERE[] = {0, 1, 2, 3, 4, 5, 7, 9, 10, 11, 13, 16, 18, 19, 21, 22, 23, 24, 25, 26, 28, 30, 32, 33, 34, 38, 48, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 75, 76, 78, 79, 80, 82, 85, 86, 87, 88, 89, 92, 93, 94, 95, 97, 101,
        111, 113, 118, 119, 140, 146, 148, 152, 153, 154, 155, 157, 159, 177, 180, 184, 185, 206, 207, 210, 232, 241};
    works_ = std::find(std::begin(HERE), std::end(HERE), board_) != std::end(HERE);
    counts_ = board_ == 4 || board_ == 48 || board_ == 64 || board_ == 118 || board_ == 119;
    special_ = board_ == 5 || board_ == 9 || board_ == 10;
    ticks_ = counts_ || (board_ >= 16 && board_ <= 26 && board_ != 22) || board_ == 5 || board_ == 65 || board_ == 67 || board_ == 69 || board_ == 73 || board_ == 85 || board_ == 153 || board_ == 157 || board_ == 159 || board_ == 1 || board_ == 155;
    sings_ = board_ == 5 || board_ == 19 || board_ == 24 || board_ == 26 || board_ == 69;
    reset();
}

void NesCart::reset() {
    std::memset(reg_, 0, sizeof reg_);
    std::memset(vram_, 0, sizeof vram_);
    std::memset(extra_, 0, sizeof extra_);
    std::fill(chrRam_.begin(), chrRam_.end(), u8(0));
    if (!battery_) std::fill(ram_.begin(), ram_.end(), u8(0));
    irq_ = on_ = again_ = high_ = byCycle_ = toggle_ = inFrame_ = pending_ = twin_ = false;
    count_ = latch_ = tile_ = 0;
    scale_ = sound_ = 0;
    control_ = line_ = ctrl_ = mask_ = soundAt_ = turn_ = 0;
    lowAt_ = clock_ = wrote_ = seen_ = 0;
    for (Voice& v : voice_) v = {};
    switch (board_) {
        case 1: case 155: reg_[0] = 12; reg_[8] = 0x10; break;
        case 4: case 118: case 119: case 206: case 76: case 88: case 95: case 154: { static const u8 S[8] = {0, 2, 4, 5, 6, 7, 0, 1}; for (int i = 0; i < 8; i++) reg_[i] = S[i]; reg_[10] = 0x80; break; }
        case 5: reg_[0] = 3; reg_[1] = 3; reg_[0x17] = 0xFF; break;
        case 28: reg_[1] = reg_[3] = 0xFF; break;
        case 32: reg_[1] = 0; break;
        case 64: for (u16 i = 0; i < 8; i++) reg_[i] = i; break;
        case 65: reg_[8] = 0; reg_[9] = 1; reg_[10] = 0xFE; break;
        case 69: reg_[8] = 0; break;
        case 80: case 82: case 207: break;
        case 97: break;
        default: break;
    }
    map();
}

// ---------------------------------------------------------------------------------------------

void NesCart::prg8(u32 slot, int bank, bool ram) {
    if (ram && !ram_.empty()) { prgRam_[slot] = &ram_[static_cast<u32>(bank) * 0x2000u % ram_.size()]; prgAt_[slot] = prgRam_[slot]; return; }
    const int n = std::max(1, static_cast<int>(prg_.size() / 0x2000));
    prgAt_[slot] = &prg_[static_cast<u32>(((bank % n) + n) % n) * 0x2000];
}

void NesCart::chr1(u32 slot, u32 bank, bool ram) {
    if (chr_.empty() || (ram && !chrRam_.empty())) { paint_[slot] = &chrRam_[bank % (chrRam_.size() / 0x400) * 0x400]; page_[slot] = paint_[slot]; }
    else { page_[slot] = &chr_[bank % (chr_.size() / 0x400) * 0x400]; paint_[slot] = nullptr; }
}

void NesCart::mirror(u32 how) {
    for (u32 i = 0; i < 4; i++) names_[i] = &vram_[(four_ ? i : how == UPRIGHT ? i & 1 : how == FLAT ? i >> 1 : how == FIRST ? 0 : 1) * 0x400];
}

void NesCart::map() {
    for (int i = 0; i < 4; i++) prgRam_[i] = nullptr;
    low_ = ram_.empty() ? nullptr : ram_.data();
    lowRom_ = nullptr;
    keep_ = false;
    u16* const r = reg_;
    const int last = static_cast<int>(prg_.size() / 0x4000) - 1;
    mirror(upright_ ? UPRIGHT : FLAT);
    chr8(0);
    prg16(0, 0);
    prg16(1, last);
    static const u8 TURNED[4] = {UPRIGHT, FLAT, FIRST, SECOND};
    switch (board_) {
        case 1: case 155: {
            static const u8 HOW[4] = {FIRST, SECOND, UPRIGHT, FLAT};
            mirror(HOW[r[0] & 3]);
            if (r[0] & 16) { chr4(0, r[1]); chr4(1, r[2]); } else chr8(r[1] >> 1);
            const int high = prg_.size() > 0x40000 ? r[1] & 16 : 0, end = prg_.size() > 0x40000 ? 15 : last;
            if (!(r[0] & 8)) { prg16(0, high | (r[3] & 14)); prg16(1, high | (r[3] & 14) | 1); }
            else if (r[0] & 4) { prg16(0, high | (r[3] & 15)); prg16(1, high | end); }
            else { prg16(0, high); prg16(1, high | (r[3] & 15)); }
            if (low_) low_ = &ram_[(ram_.size() == 0x4000 ? r[1] >> 3 & 1 : r[1] >> 2 & 3) * 0x2000u % ram_.size()];
            if (r[3] & 16 && board_ == 1) low_ = nullptr;
            break;
        }
        case 2: prg16(0, r[0]); break;
        case 3: chr8(r[0]); break;
        case 4: case 118: case 119: case 206: case 76: case 88: case 95: case 154: {
            const bool simple = board_ != 4 && board_ != 118 && board_ != 119;
            const u32 swap = !simple && r[8] & 0x80 ? 4 : 0;
            if (board_ == 76) for (u32 i = 0; i < 4; i++) chr2(i, r[i + 2]);
            else for (u32 i = 0; i < 8; i++) {
                u32 b = i < 4 ? (r[i >> 1] & 0xFEu) | (i & 1) : r[i - 2];
                if (board_ == 88 || board_ == 154) b = (b & 0x3F) | (i < 4 ? 0 : 0x40);
                chr1(i ^ swap, board_ == 119 ? b & 0x3F : b, board_ == 119 && b & 0x40);
            }
            const bool turned = !simple && r[8] & 0x40;
            const int end = static_cast<int>(prg_.size() / 0x2000);
            prg8(0, turned ? end - 2 : r[6] & 0x3F); prg8(1, r[7] & 0x3F); prg8(2, turned ? r[6] & 0x3F : end - 2); prg8(3, end - 1);
            if (board_ == 4 || board_ == 119) mirror(r[9] & 1 ? FLAT : UPRIGHT);
            if (board_ == 154) mirror(r[9] & 0x40 ? SECOND : FIRST);
            if (board_ == 95) for (u32 i = 0; i < 4; i++) names_[i] = &vram_[(r[i >> 1] >> 5 & 1) * 0x400];
            if (board_ == 118) for (u32 i = 0; i < 4; i++) { const u32 q = swap ? r[i + 2] : r[i >> 1]; names_[i] = &vram_[(q >> 7 & 1) * 0x400]; }
            if (!simple) { if (!(r[10] & 0x80) && board_ != 118 && false) low_ = nullptr; keep_ = r[10] & 0x40; }
            break;
        }
        case 5: {
            const auto put = [&](u32 slot, u32 v) { prg8(slot, static_cast<int>(v & (v & 0x80 ? 0x7F : 7)), !(v & 0x80)); };
            switch (r[0] & 3) {
                case 0: for (u32 i = 0; i < 4; i++) prg8(i, static_cast<int>((r[0x17] & 0x7C) | i)); break;
                case 1: put(0, r[0x15] & 0xFEu); put(1, r[0x15] | 1u); prg8(2, r[0x17] & 0x7E); prg8(3, (r[0x17] & 0x7F) | 1); break;
                case 2: put(0, r[0x15] & 0xFEu); put(1, r[0x15] | 1u); put(2, r[0x16]); prg8(3, r[0x17] & 0x7F); break;
                default: put(0, r[0x14]); put(1, r[0x15]); put(2, r[0x16]); prg8(3, r[0x17] & 0x7F); break;
            }
            if (low_) low_ = &ram_[(r[0x13] & 15) * 0x2000u % ram_.size()];
            keep_ = (r[2] & 3) != 2 || (r[3] & 3) != 1;
            break; // the picture's banks are found as they're wanted
        }
        case 7: prg32(r[0] & 15); mirror(r[0] & 16 ? SECOND : FIRST); break;
        case 9: case 10:
            if (board_ == 9) { prg8(0, r[0] & 15); for (int i = 1; i < 4; i++) prg8(static_cast<u32>(i), i - 4); }
            else prg16(0, r[0] & 15);
            chr4(0, r[r[8] ? 2 : 1] & 31u); chr4(1, r[r[9] ? 4 : 3] & 31u);
            mirror(r[5] & 1 ? FLAT : UPRIGHT);
            break;
        case 11: prg32(r[0] & 3); chr8(r[0] >> 4 & 15u); break;
        case 13: prg32(0); chr4(0, 0); chr4(1, r[0] & 3u); break;
        case 16: case 153: case 157: case 159:
            if (board_ == 153) { const int up = r[0] & 1 ? 16 : 0; prg16(0, (r[8] & 15) | up); prg16(1, 15 | up); if (!(r[13] & 0x20)) low_ = nullptr; }
            else { prg16(0, r[8] & 15); low_ = nullptr; }
            if (!chr_.empty()) for (u32 i = 0; i < 8; i++) chr1(i, r[i]);
            mirror(TURNED[r[9] & 3]);
            break;
        case 18: {
            for (u32 i = 0; i < 3; i++) prg8(i, r[i]);
            for (u32 i = 0; i < 8; i++) chr1(i, r[i + 3]);
            static const u8 HOW[4] = {FLAT, UPRIGHT, FIRST, SECOND};
            mirror(HOW[r[11] & 3]);
            break;
        }
        case 19: case 210:
            for (u32 i = 0; i < 8; i++) {
                if (board_ == 19 && r[i] >= 0xE0 && !(r[13] & (i < 4 ? 0x40 : 0x80))) { page_[i] = paint_[i] = &vram_[(r[i] & 1) * 0x400]; }
                else chr1(i, r[i]);
            }
            for (u32 i = 0; i < 3; i++) prg8(i, r[12 + i] & 0x3F);
            if (board_ == 19) for (u32 i = 0; i < 4; i++) {
                if (r[8 + i] >= 0xE0) names_[i] = &vram_[(r[8 + i] & 1) * 0x400];
                else if (!chr_.empty()) { names_[i] = nullptr; name_[i] = &chr_[r[8 + i] % (chr_.size() / 0x400) * 0x400]; }
            } else if (sub_ != 1 && r[12] >> 6) { static const u8 HOW[4] = {FIRST, UPRIGHT, FLAT, SECOND}; mirror(HOW[r[12] >> 6 & 3]); }
            break;
        case 21: case 22: case 23: case 25: {
            const bool swap = r[11] & 2;
            prg8(swap ? 2 : 0, r[8] & 31); prg8(1, r[9] & 31); prg8(swap ? 0 : 2, -2);
            for (u32 i = 0; i < 8; i++) chr1(i, board_ == 22 ? r[i] >> 1 : r[i]);
            mirror(TURNED[r[10] & 3]);
            break;
        }
        case 24: case 26: {
            prg16(0, r[8]); prg8(2, r[9]); prg8(3, -1);
            for (u32 i = 0; i < 8; i++) chr1(i, (r[10] & 3) == 0 ? r[i] : i < 4 && (r[10] & 3) != 1 ? r[i] : (r[10] & 3) == 1 ? (r[i >> 1] & 0xFEu) | (i & 1) : (r[4 + ((i - 4) >> 1)] & 0xFEu) | (i & 1));
            mirror(TURNED[r[10] >> 2 & 3]);
            break;
        }
        case 28: {
            const int outer = r[3] * 2, size = r[2] >> 4 & 3, how = r[2] >> 2 & 3, inner = r[1];
            const int mask = (2 << size) - 1, base = outer & ~mask;
            const auto bank = [&](int b) { return base | (b & mask); };
            if (how < 2) { prg16(0, bank(inner * 2)); prg16(1, bank(inner * 2 + 1)); }
            else if (how == 2) { prg16(0, outer); prg16(1, bank(inner)); }
            else { prg16(0, bank(inner)); prg16(1, outer | 1); }
            static const u8 HOW[4] = {FIRST, SECOND, UPRIGHT, FLAT};
            mirror(HOW[r[2] & 3]);
            chr8(r[0] & 3u);
            break;
        }
        case 30: prg16(0, r[0] & 31); chr8(r[0] >> 5 & 3u); if (!four_ && !upright_ && false) mirror(FIRST); break;
        case 32: {
            const bool swap = r[1] & 2;
            prg8(swap ? 2 : 0, r[8]); prg8(1, r[9]); prg8(swap ? 0 : 2, -2);
            mirror(r[1] & 1 ? FLAT : UPRIGHT);
            for (u32 i = 0; i < 8; i++) chr1(i, r[16 + i]);
            break;
        }
        case 33: case 48:
            prg8(0, r[0] & 0x3F); prg8(1, r[1] & 0x3F);
            chr2(0, r[2]); chr2(1, r[3]);
            for (u32 i = 0; i < 4; i++) chr1(4 + i, r[4 + i]);
            mirror((board_ == 33 ? r[0] : r[8]) & 0x40 ? FLAT : UPRIGHT);
            break;
        case 34: prg32(r[0]); if (!chr_.empty()) { chr4(0, r[1]); chr4(1, r[2]); } break;
        case 38: prg32(r[0] & 3); chr8(r[0] >> 2 & 3u); break;
        case 64: {
            const u32 swap = r[16] & 0x80 ? 4 : 0;
            if (r[16] & 0x20) { chr1(0 ^ swap, r[0]); chr1(1 ^ swap, r[8]); chr1(2 ^ swap, r[1]); chr1(3 ^ swap, r[9]); }
            else for (u32 i = 0; i < 4; i++) chr1(i ^ swap, (r[i >> 1] & 0xFEu) | (i & 1));
            for (u32 i = 0; i < 4; i++) chr1((4 + i) ^ swap, r[2 + i]);
            if (r[16] & 0x40) { prg8(0, r[15]); prg8(1, r[6]); prg8(2, r[7]); } else { prg8(0, r[6]); prg8(1, r[7]); prg8(2, r[15]); }
            prg8(3, -1);
            mirror(r[17] & 1 ? FLAT : UPRIGHT);
            break;
        }
        case 65:
            for (u32 i = 0; i < 3; i++) prg8(i, r[8 + i]);
            for (u32 i = 0; i < 8; i++) chr1(i, r[i]);
            mirror(r[11] & 0x80 ? FLAT : UPRIGHT);
            break;
        case 66: prg32(r[0] >> 4 & 3); chr8(r[0] & 3u); break;
        case 67: for (u32 i = 0; i < 4; i++) chr2(i, r[i]); mirror(TURNED[r[4] & 3]); prg16(0, r[5]); break;
        case 68:
            for (u32 i = 0; i < 4; i++) chr2(i, r[i]);
            mirror(TURNED[r[6] & 3]);
            if (r[6] & 16 && !chr_.empty()) for (u32 i = 0; i < 4; i++) {
                const u32 which = names_[i] == vram_ ? 4 : 5;
                names_[i] = nullptr;
                name_[i] = &chr_[(r[which] | 0x80u) % (chr_.size() / 0x400) * 0x400];
            }
            prg16(0, r[7] & 15);
            if (!(r[7] & 16)) low_ = nullptr;
            break;
        case 69:
            for (u32 i = 0; i < 8; i++) chr1(i, r[i]);
            if (r[8] & 0x40) low_ = r[8] & 0x80 && !ram_.empty() ? &ram_[(r[8] & 63) * 0x2000u % ram_.size()] : nullptr;
            else { low_ = nullptr; lowRom_ = &prg_[(r[8] & 63) * 0x2000u % prg_.size()]; }
            for (u32 i = 0; i < 3; i++) prg8(i, r[9 + i] & 63);
            mirror(TURNED[r[12] & 3]);
            break;
        case 70: case 152: prg16(0, r[0] >> 4 & (board_ == 70 ? 15 : 7)); chr8(r[0] & 15u); if (board_ == 152) mirror(r[0] & 0x80 ? SECOND : FIRST); break;
        case 71: prg16(0, r[0] & 15); if (r[2]) mirror(r[1] & 16 ? SECOND : FIRST); break;
        case 72: case 92: if (board_ == 72) prg16(0, r[0] & 15); else { prg16(0, 0); prg16(1, r[0] & 15); } chr8(r[1] & 15u); break;
        case 73: prg16(0, r[0] & 15); break;
        case 75:
            for (u32 i = 0; i < 3; i++) prg8(i, r[i] & 15);
            chr4(0, (r[4] & 15u) | (r[3] & 2) << 3); chr4(1, (r[5] & 15u) | (r[3] & 4) << 2);
            mirror(r[3] & 1 ? FLAT : UPRIGHT);
            break;
        case 78: prg16(0, r[0] & 7); chr8(r[0] >> 4 & 15u); if (sub_ == 3 || four_) { const bool was = four_; four_ = false; mirror(r[0] & 8 ? UPRIGHT : FLAT); four_ = was; } else mirror(r[0] & 8 ? SECOND : FIRST); break;
        case 79: case 146: case 113: prg32(r[0] >> 3 & (board_ == 113 ? 7 : 1)); chr8((r[0] & 7u) | (board_ == 113 ? r[0] >> 3 & 8u : 0)); if (board_ == 113) mirror(r[0] & 0x80 ? UPRIGHT : FLAT); break;
        case 148: prg32(r[0] >> 3 & 1); chr8(r[0] & 7u); break;
        case 80: case 207: case 82: {
            const u32 swap = board_ == 82 && r[9] & 2 ? 4 : 0;
            for (u32 i = 0; i < 4; i++) chr1(i ^ swap, (r[i >> 1] & (board_ == 207 ? 0x7Eu : 0xFEu)) | (i & 1));
            for (u32 i = 0; i < 4; i++) chr1((4 + i) ^ swap, r[2 + i]);
            for (u32 i = 0; i < 3; i++) prg8(i, board_ == 82 ? r[6 + i] >> 2 : r[6 + i]);
            if (board_ == 207) for (u32 i = 0; i < 4; i++) names_[i] = &vram_[(r[i >> 1] >> 7 & 1) * 0x400];
            else mirror(r[9] & 1 ? UPRIGHT : FLAT);
            break;
        }
        case 85:
            for (u32 i = 0; i < 3; i++) prg8(i, r[8 + i] & 63);
            for (u32 i = 0; i < 8; i++) chr1(i, r[i]);
            mirror(TURNED[r[11] & 3]);
            break;
        case 86: prg32(r[0] >> 4 & 3); chr8((r[0] & 3u) | (r[0] >> 4 & 4u)); break;
        case 87: chr8((r[0] >> 1 & 1u) | (r[0] << 1 & 2u)); break;
        case 101: chr8(r[0] & 3u); break;
        case 89: prg16(0, r[0] >> 4 & 7); chr8((r[0] & 7u) | (r[0] >> 4 & 8u)); mirror(r[0] & 8 ? SECOND : FIRST); break;
        case 93: prg16(0, r[0] >> 4 & 7); break;
        case 94: prg16(0, r[0] >> 2 & 7); break;
        case 97: { static const u8 HOW[4] = {FIRST, FLAT, UPRIGHT, SECOND}; prg16(0, last); prg16(1, r[0] & 15); mirror(HOW[r[0] >> 6 & 3]); break; }
        case 111: prg32(r[0] & 15); chr8(r[0] >> 4 & 1u); break;
        case 140: prg32(r[0] >> 4 & 3); chr8(r[0] & 15u); low_ = nullptr; break;
        case 177: prg32(r[0] & 31); mirror(r[0] & 32 ? FLAT : UPRIGHT); break;
        case 180: prg16(0, 0); prg16(1, r[0] & 15); break;
        case 184: chr4(0, r[0] & 7u); chr4(1, (r[0] >> 4 & 7u) | 4); break;
        case 185: if (!(r[0] & 3) || (r[0] & 0x3F) == 0x13) { if (r[1]) for (u32 i = 0; i < 8; i++) { page_[i] = none_; paint_[i] = nullptr; } } break;
        case 232: prg16(0, (r[1] >> 1 & 12) | (r[0] & 3)); prg16(1, (r[1] >> 1 & 12) | 3); break;
        case 241: prg32(r[0]); break;
        default: break;
    }
    for (int i = 0; i < 4; i++) if (names_[i]) name_[i] = names_[i];
}

// ---------------------------------------------------------------------------------------------

u8 NesCart::read(u16 a, u8 bus) {
    if (a >= 0x8000) { if (board_ == 5 && (a & 0xFFFE) == 0xFFFA) inFrame_ = false; return prgAt_[a >> 13 & 3][a & 0x1FFF]; }
    if (a >= 0x6000) {
        if (board_ == 80 || board_ == 207) return a >= 0x7F00 && (reg_[10] & 0xFF) == 0xA3 && low_ ? low_[a & 0x7F] : bus;
        if (board_ == 16 || board_ == 157 || board_ == 159) return static_cast<u8>(bus & 0xEF);
        return low_ ? low_[a & 0x1FFF] : lowRom_ ? lowRom_[a & 0x1FFF] : bus;
    }
    if (board_ == 5) return five(a, bus);
    if (board_ == 19) {
        if ((a & 0xF800) == 0x4800) { const u8 v = extra_[soundAt_ & 0x7F]; if (soundAt_ & 0x80) soundAt_ = static_cast<u8>(0x80 | ((soundAt_ + 1) & 0x7F)); return v; }
        if ((a & 0xF800) == 0x5000) return static_cast<u8>(count_);
        if ((a & 0xF800) == 0x5800) return static_cast<u8>(count_ >> 8);
    }
    return bus;
}

void NesCart::serial(u16 a, u8 v) { // MMC1: a bit at a time
    if (wrote_ + 1 == clock_) { wrote_ = clock_; return; } // the second of two together is missed
    wrote_ = clock_;
    if (v & 0x80) { reg_[8] = 0x10; reg_[0] |= 12; map(); return; }
    const bool full = reg_[8] & 1;
    reg_[8] = static_cast<u16>(reg_[8] >> 1 | (v & 1) << 4);
    if (full) { reg_[a >> 13 & 3] = reg_[8] & 31; reg_[8] = 0x10; map(); }
}

static u16 low(u16 r, u8 v) { return static_cast<u16>((r & 0xF0) | (v & 15)); }
static u16 high(u16 r, u8 v) { return static_cast<u16>((r & 0x10F) | (v & 15) << 4); }

void NesCart::vrcControl(u8 v) {
    irq_ = false;
    on_ = v & 2;
    again_ = v & 1;
    byCycle_ = v & 4;
    if (on_) { count_ = latch_; scale_ = 341; }
}

void NesCart::write(u16 a, u8 v) {
    u16* const r = reg_;
    if (a < 0x6000) {
        if (board_ == 5) fiveWrite(a, v);
        else if (board_ == 19) {
            if ((a & 0xF800) == 0x4800) { extra_[soundAt_ & 0x7F] = v; if (soundAt_ & 0x80) soundAt_ = static_cast<u8>(0x80 | ((soundAt_ + 1) & 0x7F)); }
            else if ((a & 0xF800) == 0x5000) { count_ = static_cast<u16>((count_ & 0x7F00) | v); irq_ = false; }
            else if ((a & 0xF800) == 0x5800) { count_ = static_cast<u16>((count_ & 0xFF) | (v & 0x7F) << 8); on_ = v & 0x80; irq_ = false; }
        } else if ((board_ == 79 || board_ == 146 || board_ == 113) && (a & 0xE100) == 0x4100) { r[0] = v; map(); }
        else if (board_ == 28 && a >= 0x5000) r[8] = v;
        else if (board_ == 111 && a >= 0x5000) { r[0] = v; map(); }
        return;
    }
    if (a < 0x8000) {
        switch (board_) {
            case 34: if (a >= 0x7FFD) { r[a - 0x7FFD] = a == 0x7FFD ? v & 1 : v & 15; map(); } break;
            case 38: r[0] = v; map(); return;
            case 86: if (a < 0x7000) { r[0] = v; map(); } return;
            case 87: case 101: case 140: case 184: case 146: r[0] = v; map(); return;
            case 16: case 159: if (sub_ != 5) break; return;
            case 80: case 207: case 82:
                if (a >= 0x7EF0) {
                    static const u8 WHERE[16] = {0, 1, 2, 3, 4, 5, 9, 9, 10, 10, 6, 6, 7, 7, 8, 8}, WHERE2[16] = {0, 1, 2, 3, 4, 5, 9, 11, 11, 11, 6, 7, 8, 11, 11, 11};
                    if (a >= 0x7F00) { if ((board_ == 82 || (r[10] & 0xFF) == 0xA3) && low_) low_[a & 0x7F] = v; return; }
                    r[(board_ == 82 ? WHERE2 : WHERE)[a & 15]] = v; map(); return;
                }
                if (board_ != 82) return;
                break;
            default: break;
        }
        if (low_ && !keep_) low_[a & 0x1FFF] = v;
        if (board_ != 16 && board_ != 159) return;
    }
    if (board_ == 5) { if (u8* const p = prgRam_[a >> 13 & 3]; p && !keep_) p[a & 0x1FFF] = v; return; }
    switch (board_) {
        case 1: case 155: serial(a, v); return;
        case 2: case 3: case 7: case 11: case 13: case 30: case 66: case 70: case 78: case 89: case 93: case 94: case 97: case 148: case 152: case 177: case 180: case 241: r[0] = v; break;
        case 34: if (chr_.empty()) r[0] = v; break;
        case 101: break;
        case 185: r[0] = v; r[1] = 1; break;
        case 4: case 118: case 119: case 206: case 76: case 88: case 95: case 154:
            if (board_ == 154) r[9] = v;
            if (board_ != 4 && board_ != 118 && board_ != 119 && a >= 0xA000) break;
            switch (a & 0xE001) {
                case 0x8000: r[8] = v; break;
                case 0x8001: r[r[8] & 7] = v; break;
                case 0xA000: r[9] = v; break;
                case 0xA001: r[10] = v; break;
                case 0xC000: latch_ = v; return;
                case 0xC001: count_ = 0; again_ = true; return;
                case 0xE000: on_ = irq_ = false; return;
                default: on_ = true; return;
            }
            break;
        case 9: case 10: {
            const u32 n = a >> 12;
            if (n < 10) return;
            r[n - 10] = v;
            break;
        }
        case 16: case 153: case 157: case 159: {
            const u32 n = a & 15;
            if (n < 10) r[n] = v;
            else if (n == 10) { irq_ = false; on_ = v & 1; count_ = latch_; }
            else if (n == 11) latch_ = static_cast<u16>((latch_ & 0xFF00) | v);
            else if (n == 12) latch_ = static_cast<u16>((latch_ & 0xFF) | v << 8);
            else if (n == 13) r[13] = v;
            break;
        }
        case 18: {
            const u32 n = (a >> 12 & 7) * 4 + (a & 3);
            if (n < 6) r[n >> 1] = n & 1 ? high(r[n >> 1], v) : low(r[n >> 1], v);
            else if (n >= 8 && n < 24) { u16& c = r[3 + (n - 8) / 2]; c = n & 1 ? high(c, v) : low(c, v); }
            else if (n >= 24 && n < 28) { const u32 s = (n & 3) * 4; latch_ = static_cast<u16>((latch_ & ~(15 << s)) | (v & 15) << s); }
            else if (n == 28) { count_ = latch_; irq_ = false; }
            else if (n == 29) { control_ = v; irq_ = false; }
            else if (n == 30) r[11] = v;
            break;
        }
        case 19: case 210: {
            const u32 n = a >> 11 & 15;
            if (n < 15) r[n] = v; else if (board_ == 19) soundAt_ = v;
            break;
        }
        case 21: case 22: case 23: case 25: {
            const auto bit = [&](int n) { return a >> n & 1u; };
            const u32 at = board_ == 21 ? (bit(1) | bit(6)) | (bit(2) | bit(7)) << 1 : board_ == 22 ? bit(1) | bit(0) << 1 : board_ == 23 ? (bit(0) | bit(2)) | (bit(1) | bit(3)) << 1 : (bit(1) | bit(3)) | (bit(0) | bit(2)) << 1;
            switch (a >> 12) {
                case 8: r[8] = v; break;
                case 9: if (at < 2 || board_ == 22) r[10] = v & (board_ == 22 ? 1 : 3); else r[11] = v; break;
                case 10: r[9] = v; break;
                case 15:
                    if (board_ == 22) return;
                    if (at == 0) latch_ = static_cast<u16>((latch_ & 0xF0) | (v & 15));
                    else if (at == 1) latch_ = static_cast<u16>((latch_ & 15) | (v & 15) << 4);
                    else if (at == 2) vrcControl(v);
                    else { irq_ = false; on_ = again_; }
                    return;
                default: { u16& c = r[((a >> 12) - 11) * 2 + (at >> 1)]; c = static_cast<u16>(at & 1 ? (c & 15) | (v & 31) << 4 : (c & 0x1F0) | (v & 15)); break; }
            }
            break;
        }
        case 24: case 26: {
            const u32 at = board_ == 24 ? a & 3u : (a >> 1 & 1u) | (a & 1u) << 1;
            switch (a >> 12) {
                case 8: r[8] = v; break;
                case 9: case 10: case 11: {
                    Voice& w = voice_[(a >> 12) - 9];
                    if (at == 0) w.how = v;
                    else if (at == 1) w.period = static_cast<u16>((w.period & 0xF00) | v);
                    else if (at == 2) { w.period = static_cast<u16>((w.period & 0xFF) | (v & 15) << 8); w.on = v & 0x80; if (!w.on) { w.at = 0; w.level = 0; } }
                    else if (a >> 12 == 9) r[20] = v;
                    else if (a >> 12 == 11) { r[10] = v; map(); }
                    return;
                }
                case 12: r[9] = v; break;
                case 13: r[at] = v; break;
                case 14: r[4 + at] = v; break;
                default: if (at == 0) latch_ = v; else if (at == 1) vrcControl(v); else if (at == 2) { irq_ = false; on_ = again_; } return;
            }
            break;
        }
        case 28: r[(r[8] & 1) | (r[8] >> 6 & 2)] = v; if (!(r[8] & 0x80) && !(r[2] & 2)) r[2] = static_cast<u16>((r[2] & ~1) | (v >> 4 & 1)); break;
        case 32: {
            const u32 n = a >> 12;
            if (n == 8) r[8] = v & 31; else if (n == 9) r[1] = v; else if (n == 10) r[9] = v & 31; else if (n == 11) r[16 + (a & 7)] = v;
            break;
        }
        case 33: case 48:
            if (a < 0xC000) r[(a >> 11 & 4) + (a & 3)] = v;
            else if (board_ == 48) switch (a & 0xE003) {
                case 0xC000: latch_ = v ^ 0xFF; return;
                case 0xC001: count_ = 0; again_ = true; return;
                case 0xC002: on_ = true; return;
                case 0xC003: on_ = irq_ = false; return;
                case 0xE000: r[8] = v; break;
                default: return;
            }
            break;
        case 64:
            switch (a & 0xE001) {
                case 0x8000: r[16] = v; break;
                case 0x8001: r[r[16] & 15] = v; break;
                case 0xA000: r[17] = v; break;
                case 0xC000: latch_ = v; return;
                case 0xC001: byCycle_ = v & 1; again_ = true; scale_ = 0; return;
                case 0xE000: on_ = irq_ = false; return;
                case 0xE001: on_ = true; return;
                default: return;
            }
            break;
        case 65:
            if (a >> 12 == 9) {
                switch (a & 7) {
                    case 1: r[11] = v; break;
                    case 3: on_ = v & 0x80; irq_ = false; break;
                    case 4: count_ = latch_; irq_ = false; break;
                    case 5: latch_ = static_cast<u16>((latch_ & 0xFF) | v << 8); break;
                    case 6: latch_ = static_cast<u16>((latch_ & 0xFF00) | v); break;
                    default: break;
                }
            } else if (a >> 12 == 11) r[a & 7] = v;
            else if (!(a & 0x1FFF)) r[8 + (a >> 13 & 3)] = v;
            break;
        case 67: {
            const u32 n = a >> 11 & 15;
            if (n & 1) {
                if (n < 8) r[n >> 1] = v;
                else if (n == 9) { count_ = static_cast<u16>(toggle_ ? (count_ & 0xFF00) | v : (count_ & 0xFF) | v << 8); toggle_ = !toggle_; }
                else if (n == 11) { on_ = v & 16; toggle_ = false; irq_ = false; }
                else if (n == 13) r[4] = v;
                else r[5] = v;
            } else if (n < 8) irq_ = false;
            break;
        }
        case 68: r[a >> 12 & 7] = v; break;
        case 69:
            switch (a >> 13) {
                case 4: r[32] = v & 15; return;
                case 5:
                    if (r[32] < 13) r[r[32]] = v;
                    else if (r[32] == 13) { control_ = v; irq_ = false; }
                    else if (r[32] == 14) count_ = static_cast<u16>((count_ & 0xFF00) | v);
                    else count_ = static_cast<u16>((count_ & 0xFF) | v << 8);
                    break;
                case 6: r[33] = v & 15; return;
                default: r[40 + (r[33] & 15)] = v; return;
            }
            break;
        case 71: if (a >= 0xC000) r[0] = v; else if (a >= 0x9000 && a < 0xA000) { r[1] = v; r[2] = 1; } break;
        case 72: case 92: if (v & 0x80) r[0] = v; if (v & 0x40) r[1] = v; break;
        case 73:
            switch (a >> 12) {
                case 8: latch_ = static_cast<u16>((latch_ & 0xFFF0) | (v & 15)); return;
                case 9: latch_ = static_cast<u16>((latch_ & 0xFF0F) | (v & 15) << 4); return;
                case 10: latch_ = static_cast<u16>((latch_ & 0xF0FF) | (v & 15) << 8); return;
                case 11: latch_ = static_cast<u16>((latch_ & 0x0FFF) | (v & 15) << 12); return;
                case 12: irq_ = false; on_ = v & 2; again_ = v & 1; byCycle_ = v & 4; if (on_) count_ = latch_; return;
                case 13: irq_ = false; on_ = again_; return;
                case 15: r[0] = v; break;
                default: return;
            }
            break;
        case 75: switch (a >> 12) { case 8: r[0] = v; break; case 9: r[3] = v; break; case 10: r[1] = v; break; case 12: r[2] = v; break; case 14: r[4] = v; break; case 15: r[5] = v; break; default: break; } break;
        case 85: {
            const u32 n = (a >> 12 & 7) * 2 + ((a >> 3 | a >> 4) & 1);
            if (n < 3) r[8 + n] = v;
            else if (n >= 4 && n < 12) r[n - 4] = v;
            else if (n == 12) r[11] = v;
            else if (n == 13) latch_ = v;
            else if (n == 14) vrcControl(v);
            else if (n == 15) { irq_ = false; on_ = again_; }
            break;
        }
        case 111: r[0] = v; break;
        case 232: r[a >= 0xC000 ? 0 : 1] = v; break;
        default: return;
    }
    map();
}

// ---------------------------------------------------------------------------------------------

// MMC3 and its like: each time that the picture's address goes up to 0x1000, having been below for a while
void NesCart::edge() {
    high_ = !high_;
    if (!high_) { lowAt_ = clock_; return; }
    if (clock_ - lowAt_ >= 3) { if (board_ != 64) count3(); else if (!byCycle_) count3(); }
}

void NesCart::count3() {
    if (!count_ || again_) { count_ = latch_; if (board_ == 64 && again_ && latch_) count_ |= 1; again_ = false; } else count_--;
    if (!count_ && on_) irq_ = true;
}

void NesCart::vrcCount() {
    if (count_ == 0xFF) { count_ = latch_; irq_ = true; } else count_ = (count_ + 1) & 0xFF;
}

void NesCart::clock() {
    if (!ticks_) return;
    clock_++;
    switch (board_) {
        case 5: if (inFrame_ && clock_ - seen_ > 3) { inFrame_ = false; } break;
        case 16: case 153: case 157: case 159: if (on_) { if (!count_) irq_ = true; count_--; } break;
        case 18: if (control_ & 1) {
            const u32 m = control_ & 8 ? 15 : control_ & 4 ? 0xFF : control_ & 2 ? 0xFFF : 0xFFFF;
            if (!(count_ & m)) irq_ = true;
            count_ = static_cast<u16>((count_ & ~m) | ((count_ - 1u) & m));
        } break;
        case 19: if (on_ && count_ < 0x7FFF && ++count_ == 0x7FFF) irq_ = true; break;
        case 21: case 23: case 24: case 25: case 26: case 85:
            if (!on_) break;
            if (byCycle_) vrcCount(); else if ((scale_ -= 3) <= 0) { scale_ += 341; vrcCount(); }
            break;
        case 64: if (byCycle_ && ++scale_ == 4) { scale_ = 0; count3(); } break;
        case 65: if (on_ && count_ && !--count_) { irq_ = true; on_ = false; } break;
        case 67: if (on_ && count_-- == 0) { irq_ = true; on_ = false; } break;
        case 69: if (control_ & 0x80 && count_-- == 0 && control_ & 1) irq_ = true; break;
        case 73: if (on_) {
            if (byCycle_) { if ((count_ & 0xFF) == 0xFF) { count_ = static_cast<u16>((count_ & 0xFF00) | (latch_ & 0xFF)); irq_ = true; } else count_++; }
            else if (count_ == 0xFFFF) { count_ = latch_; irq_ = true; } else count_++;
        } break;
        default: break;
    }
    if (sings_) ear();
}

// Famicom cartridges could add sound of their own
void NesCart::ear() {
    switch (board_) {
        case 24: case 26: {
            if (!(reg_[20] & 1)) for (int i = 0; i < 3; i++) {
                Voice& w = voice_[i];
                if (!w.on) continue;
                if (w.count) { w.count--; continue; }
                w.count = static_cast<u16>(w.period >> (reg_[20] & 4 ? 8 : reg_[20] & 2 ? 4 : 0));
                if (i < 2) w.at = (w.at + 1) & 15;
                else { w.at++; if (w.at == 14) { w.at = 0; w.level = 0; } else if (!(w.at & 1)) w.level = static_cast<u8>(w.level + (w.how & 63)); }
            }
            int s = 0;
            for (int i = 0; i < 2; i++) { const Voice& w = voice_[i]; if (w.on && (w.how & 0x80 || w.at <= (w.how >> 4 & 7u))) s += w.how & 15; }
            s += voice_[2].level >> 3;
            sound_ = s * 270;
            break;
        }
        case 69: {
            if (++turn_ >= 16) {
                turn_ = 0;
                for (u32 i = 0; i < 3; i++) {
                    Voice& w = voice_[i];
                    const u32 period = std::max(1, (reg_[40 + i * 2] & 0xFF) | (reg_[41 + i * 2] & 15) << 8);
                    if (++w.count >= period) { w.count = 0; w.on = !w.on; }
                }
                static const int LEVEL[16] = {0, 25, 35, 50, 71, 100, 141, 200, 282, 399, 563, 795, 1123, 1586, 2240, 3164};
                int s = 0;
                for (u32 i = 0; i < 3; i++) if (voice_[i].on || reg_[47] >> i & 1) s += LEVEL[reg_[48 + i] & 15];
                sound_ = s * 2;
            }
            break;
        }
        case 19: {
            if (++turn_ < 15) break;
            turn_ = 0;
            if (reg_[12] & 0x40) { sound_ = 0; break; }
            const u32 used = (extra_[0x7F] >> 4 & 7u) + 1;
            line_ = static_cast<u8>((line_ + 1) % used);
            const u32 n = 7 - line_;
            u8* const e = &extra_[0x40 + n * 8];
            const u32 step = e[0] | e[2] << 8 | (e[4] & 3u) << 16, length = 256 - (e[4] & 0xFCu);
            u32 at = e[1] | e[3] << 8 | static_cast<u32>(e[5]) << 16;
            at = (at + step) % (length << 16);
            e[1] = static_cast<u8>(at); e[3] = static_cast<u8>(at >> 8); e[5] = static_cast<u8>(at >> 16);
            const u32 w = ((at >> 16) + e[6]) & 0xFF;
            const int sample = extra_[(w >> 1) & 0x7F] >> (w & 1 ? 4 : 0) & 15;
            voice_[n].level = static_cast<u8>(sample * (e[7] & 15));
            int s = 0;
            for (u32 i = 8 - used; i < 8; i++) s += voice_[i].level;
            sound_ = s * 36 / static_cast<int>(used);
            break;
        }
        case 5: {
            if (++turn_ >= 120) turn_ = 0;
            if (turn_ & 1) for (int i = 0; i < 2; i++) { Voice& w = voice_[i]; if (w.count) w.count--; else { w.count = w.period; w.at = (w.at - 1) & 7; } }
            if (clock_ % 7457 == 0) for (int i = 0; i < 2; i++) { // its own quarters of a frame; length and envelope
                Voice& w = voice_[i];
                if (w.how & 0x10) w.level = w.how & 15;
                else if (w.level && !(--w.level)) w.level = w.how & 0x20 ? 15 : 0;
                u16& length = reg_[40 + i];
                if (length && !(w.how & 0x20) && clock_ % (7457 * 2) == 0) length--;
            }
            static const u8 DUTY[4] = {0x02, 0x06, 0x1E, 0xF9};
            int s = 0;
            for (int i = 0; i < 2; i++) { const Voice& w = voice_[i]; if (w.on && reg_[40 + i] && DUTY[w.how >> 6] >> (w.at & 7) & 1) s += w.level; }
            sound_ = s * 250 + reg_[42] * 50;
            break;
        }
        default: break;
    }
}

// ------------------------------------------------------------------------------------- MMC5

void NesCart::follow(u32 line, u32 dot, u32 last) {
    seen_ = clock_;
    if (dot != 4 || line == last) return;
    if (!inFrame_) { inFrame_ = true; line_ = 0; pending_ = irq_ = false; }
    else if (++line_ == (reg_[43] & 0xFF) && line_) { pending_ = true; if (on_) irq_ = true; }
}

u8 NesCart::five(u16 a, u8 bus) {
    if (a >= 0x5C00) return (reg_[4] & 3) >= 2 ? extra_[a & 0x3FF] : bus;
    switch (a) {
        case 0x5015: return static_cast<u8>((reg_[40] ? 1 : 0) | (reg_[41] ? 2 : 0));
        case 0x5204: { const u8 v = static_cast<u8>((pending_ ? 0x80 : 0) | (inFrame_ ? 0x40 : 0) | (bus & 0x3F)); pending_ = irq_ = false; return v; }
        case 0x5205: return static_cast<u8>(reg_[44] * reg_[45]);
        case 0x5206: return static_cast<u8>(reg_[44] * reg_[45] >> 8);
        default: return bus;
    }
}

void NesCart::fiveWrite(u16 a, u8 v) {
    static const u8 LENGTH[32] = {10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14, 12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
    if (a >= 0x5C00) { if ((reg_[4] & 3) != 3) extra_[a & 0x3FF] = (reg_[4] & 3) < 2 && !inFrame_ ? 0 : v; return; }
    if (a >= 0x5000 && a < 0x5008) {
        const u32 i = a >> 2 & 1;
        Voice& w = voice_[i];
        switch (a & 3) {
            case 0: w.how = v; if (v & 0x10) w.level = v & 15; break;
            case 2: w.period = static_cast<u16>((w.period & 0x700) | v); break;
            case 3: w.period = static_cast<u16>((w.period & 0xFF) | (v & 7) << 8); w.at = 0; if (w.on) reg_[40 + i] = LENGTH[v >> 3]; w.level = w.how & 0x10 ? w.how & 15 : 15; break;
            default: break;
        }
        return;
    }
    if (a == 0x5011) { if (v) reg_[42] = v; return; }
    if (a == 0x5015) { for (int i = 0; i < 2; i++) { voice_[i].on = v >> i & 1; if (!voice_[i].on) reg_[40 + i] = 0; } return; }
    if (a >= 0x5100 && a < 0x5118) { reg_[a & 31] = v; map(); return; }
    if (a >= 0x5120 && a < 0x512C) { reg_[0x18 + (a & 15)] = static_cast<u16>(v | (reg_[46] & 3) << 8); twin_ = a >= 0x5128; return; }
    switch (a) {
        case 0x5130: reg_[46] = v; break;
        case 0x5203: reg_[43] = v; break;
        case 0x5204: on_ = v & 0x80; irq_ = on_ && pending_; break;
        case 0x5205: reg_[44] = v; break;
        case 0x5206: reg_[45] = v; break;
        default: break;
    }
}

u8 NesCart::odd(u16 a, int kind) {
    if (board_ != 5) {
        if (a >= 0x2000) return name_[a >> 10 & 3][a & 0x3FF];
        const u8 v = page_[a >> 10][a & 0x3FF];
        // MMC2 and MMC4: reading one of two tiles swaps what comes after it
        const u16 row = a & 0x1FF8;
        const bool any = board_ == 10 || a >= 0x1000;
        if ((row & 0xFF8) == 0xFD8 && (any || a == 0x0FD8)) { reg_[a >= 0x1000 ? 9 : 8] = 0; map(); }
        else if ((row & 0xFF8) == 0xFE8 && (any || a == 0x0FE8)) { reg_[a >= 0x1000 ? 9 : 8] = 1; map(); }
        return v;
    }
    const u32 how = reg_[4] & 3;
    if (a >= 0x2000) {
        const u32 at = a & 0x3FF;
        if (kind == NAME) tile_ = static_cast<u16>(at);
        if (kind == ATTRIBUTE && how == 1 && inFrame_) return static_cast<u8>((extra_[tile_] >> 6) * 0x55);
        switch (reg_[5] >> (a >> 9 & 6) & 3) {
            case 0: return vram_[at];
            case 1: return vram_[0x400 + at];
            case 2: return how < 2 ? extra_[at] : 0;
            default: return at < 0x3C0 ? static_cast<u8>(reg_[6]) : static_cast<u8>((reg_[7] & 3) * 0x55);
        }
    }
    if (chr_.empty()) return chrRam_[a % chrRam_.size()];
    if (kind == TILE && how == 1) return chr_[(((extra_[tile_] & 0x3Fu) | (reg_[46] & 3u) << 6) * 0x1000 + (a & 0xFFF)) % chr_.size()];
    const bool second = ctrl_ & 0x20 && (kind == TILE || (kind == PROGRAM && twin_));
    const u16* const b = &reg_[0x18];
    const u32 slot = a >> 10;
    u32 page;
    if (!second) switch (reg_[1] & 3) {
        case 0: page = b[7] * 8u + slot; break;
        case 1: page = b[slot | 3] * 4u + (slot & 3); break;
        case 2: page = b[slot | 1] * 2u + (slot & 1); break;
        default: page = b[slot]; break;
    } else switch (reg_[1] & 3) {
        case 0: page = b[11] * 8u + slot; break;
        case 1: page = b[11] * 4u + (slot & 3); break;
        case 2: page = b[8 + ((slot & 3) | 1)] * 2u + (slot & 1); break;
        default: page = b[8 + (slot & 3)]; break;
    }
    return chr_[(page * 0x400u + (a & 0x3FF)) % chr_.size()];
}

void NesCart::paint(u16 a, u8 v) {
    a &= 0x3FFF;
    if (a < 0x2000) {
        if (board_ == 5) { if (chr_.empty()) chrRam_[a % chrRam_.size()] = v; }
        else if (u8* const p = paint_[a >> 10]) p[a & 0x3FF] = v;
        return;
    }
    if (board_ == 5) switch (reg_[5] >> (a >> 9 & 6) & 3) {
        case 0: vram_[a & 0x3FF] = v; break;
        case 1: vram_[0x400 + (a & 0x3FF)] = v; break;
        case 2: if ((reg_[4] & 3) < 2) extra_[a & 0x3FF] = v; break;
        default: break;
    } else if (u8* const p = names_[a >> 10 & 3]) p[a & 0x3FF] = v;
}

std::vector<u8> NesCart::memory() const {
    if (!battery_) return {};
    std::vector<u8> d = ram_;
    if (board_ == 19) d.insert(d.end(), extra_, extra_ + 0x80);
    return d;
}
void NesCart::setMemory(const std::vector<u8>& d) {
    if (!battery_) return;
    std::copy_n(d.begin(), std::min(d.size(), ram_.size()), ram_.begin());
    if (board_ == 19 && d.size() >= ram_.size() + 0x80) std::copy_n(d.begin() + static_cast<ptrdiff_t>(ram_.size()), 0x80, extra_);
}

} // namespace gpem
