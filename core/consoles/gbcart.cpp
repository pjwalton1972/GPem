// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gbcart.h"
#include <ctime>

namespace gpem {

void GbCart::open(const std::vector<u8>& rom) {
    const u8 type = rom.size() > 0x149 ? rom[0x147] : 0, ram = rom.size() > 0x149 ? rom[0x149] : 0;
    u32 banks = static_cast<u32>(rom.size() / 0x4000);
    mask_ = 1;
    while (mask_ + 1 < banks) mask_ = mask_ * 2 + 1;
    kind_ = PLAIN;
    battery_ = clock_ = shakes_ = many_ = false;
    static const u32 sizes[6] = {0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000};
    size_ = ram < 6 ? sizes[ram] : 0;
    switch (type) {
        case 0x01: case 0x02: case 0x03: kind_ = MBC1; battery_ = type == 3; break;
        case 0x05: case 0x06: kind_ = MBC2; battery_ = type == 6; size_ = 0x200; break;
        case 0x08: case 0x09: battery_ = type == 9; break;
        case 0x0B: case 0x0C: case 0x0D: kind_ = MMM01; battery_ = type == 0x0D; break;
        case 0x0F: case 0x10: case 0x11: case 0x12: case 0x13: kind_ = MBC3; clock_ = type < 0x11; battery_ = clock_ || type == 0x13; break;
        case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: kind_ = MBC5; shakes_ = type >= 0x1C; battery_ = type == 0x1B || type == 0x1E; break;
        case 0xFE: kind_ = HUC3; battery_ = true; break;
        case 0xFF: kind_ = HUC1; battery_ = true; break;
        default: if (rom.size() > 0x8000) kind_ = MBC5; break;
    }
    // Several games in one: each begins as a cartridge does
    many_ = kind_ == MBC1 && rom.size() == 0x100000 && std::equal(rom.begin() + 0x104, rom.begin() + 0x134, rom.begin() + 0x40104);
    ram_.assign(size_, 0xFF);
    reset();
}

void GbCart::reset() { // its memory and its clock carry on
    enabled_ = kind_ == PLAIN;
    motor_ = false;
    mode_ = two_ = ramBank_ = 0;
    latch_ = 0xFF;
    one_ = 1;
    map();
}

void GbCart::map() {
    u32 low = 0, high = 1;
    switch (kind_) {
        case PLAIN: break;
        case MBC1: {
            const u32 n = one_ & 31 ? one_ & 31 : 1, up = many_ ? two_ << 4 : two_ << 5;
            high = up | (many_ ? n & 15 : n);
            low = mode_ & 1 ? up : 0;
            break;
        }
        case MBC2: high = one_ & 15 ? one_ & 15 : 1; break;
        case MMM01: { // till it's told where its game is, the last 32 KB is there
            const u32 base = mode_ & 0x40 ? two_ : mask_ & ~1u;
            low = base; high = mode_ & 0x40 ? base + (one_ & 31 ? one_ & 31 : 1) : base + 1;
            break;
        }
        case MBC3: high = one_ ? one_ : 1; break;
        case HUC1: case HUC3: high = one_ ? one_ : 1; break;
        case MBC5: high = one_; break;
    }
    low_ = (low & mask_) * 0x4000;
    high_ = (high & mask_) * 0x4000;
}

void GbCart::write(u16 a, u8 v) {
    switch (kind_) {
        case PLAIN: return;
        case MBC1:
            if (a < 0x2000) enabled_ = (v & 15) == 10;
            else if (a < 0x4000) one_ = v & 31;
            else if (a < 0x6000) two_ = v & 3;
            else mode_ = v & 1;
            break;
        case MBC2:
            if (a >= 0x4000) return;
            if (a & 0x100) one_ = v & 15; else enabled_ = (v & 15) == 10;
            break;
        case MMM01:
            if (a < 0x2000) { enabled_ = (v & 15) == 10; if (!(mode_ & 0x40)) mode_ = static_cast<u8>(mode_ | (v & 0x40)); }
            else if (a < 0x4000) { if (mode_ & 0x40) one_ = v & 31; else two_ = v & 0x7F; }
            else if (a < 0x6000) ramBank_ = v & 3;
            break;
        case MBC3:
            if (a < 0x2000) enabled_ = (v & 15) == 10;
            else if (a < 0x4000) one_ = mask_ > 127 ? v : v & 127;
            else if (a < 0x6000) ramBank_ = v & 15;
            else { if (!latch_ && v == 1) std::memcpy(latched_, now_, 5); latch_ = v; }
            break;
        case MBC5:
            if (a < 0x2000) enabled_ = v == 10;
            else if (a < 0x3000) one_ = static_cast<u16>((one_ & 0x100) | v);
            else if (a < 0x4000) one_ = static_cast<u16>((one_ & 0xFF) | (v & 1) << 8);
            else if (a < 0x6000) { motor_ = v & 8; ramBank_ = v & (shakes_ ? 7 : 15); }
            break;
        case HUC1: case HUC3:
            if (a < 0x2000) mode_ = v & 15;
            else if (a < 0x4000) one_ = v & (kind_ == HUC1 ? 63 : 127);
            else if (a < 0x6000) ramBank_ = v & 3;
            break;
    }
    map();
}

u8 GbCart::readRam(u16 a) const {
    u32 at = a & 0x1FFF;
    if (kind_ == HUC1 || kind_ == HUC3) {
        if (mode_ == 14) return 0xC0;           // no light for its infra-red eye
        if (mode_ > 10) return 1;               // and a clock that's always ready, and says nothing
    } else if (!enabled_) return 0xFF;
    if (kind_ == MBC2) return static_cast<u8>(0xF0 | ram_[at & 0x1FF]);
    if (kind_ == MBC3 && ramBank_ >= 8) return clock_ && ramBank_ < 13 ? latched_[ramBank_ - 8] : 0xFF;
    if (kind_ == MBC1) at |= mode_ & 1 ? two_ * 0x2000u : 0; else at |= ramBank_ * 0x2000u;
    return size_ ? ram_[at & (size_ - 1)] : 0xFF;
}
void GbCart::writeRam(u16 a, u8 v) {
    u32 at = a & 0x1FFF;
    if (kind_ == HUC1 || kind_ == HUC3) { if (mode_ != 10 && !(kind_ == HUC1 && mode_ != 14)) return; }
    else if (!enabled_) return;
    if (kind_ == MBC2) { ram_[at & 0x1FF] = v & 15; return; }
    if (kind_ == MBC3 && ramBank_ >= 8) {
        if (!clock_ || ramBank_ > 12) return;
        static const u8 used[5] = {0x3F, 0x3F, 0x1F, 0xFF, 0xC1};
        now_[ramBank_ - 8] = v & used[ramBank_ - 8];
        if (ramBank_ == 8) part_ = 0;
        return;
    }
    if (kind_ == MBC1) at |= mode_ & 1 ? two_ * 0x2000u : 0; else at |= ramBank_ * 0x2000u;
    if (size_) ram_[at & (size_ - 1)] = v;
}

void GbCart::second() {
    if (now_[4] & 0x40) return; // stopped
    if ((now_[0] = (now_[0] + 1) & 0x3F) != 60) return;
    now_[0] = 0;
    if ((now_[1] = (now_[1] + 1) & 0x3F) != 60) return;
    now_[1] = 0;
    if ((now_[2] = (now_[2] + 1) & 0x1F) != 24) return;
    now_[2] = 0;
    if (++now_[3]) return;
    if (now_[4] & 1) now_[4] = static_cast<u8>((now_[4] & 0x40) | 0x80); else now_[4] |= 1; // after 512 days it says so
}

std::vector<u8> GbCart::memory() const {
    if (!battery_) return {};
    std::vector<u8> d = ram_;
    if (clock_) {
        for (const u8* t : {now_, latched_}) for (int i = 0; i < 5; i++) { d.push_back(t[i]); d.insert(d.end(), 3, 0); }
        const u64 at = static_cast<u64>(std::time(nullptr));
        for (int i = 0; i < 8; i++) d.push_back(static_cast<u8>(at >> i * 8));
    }
    return d;
}
void GbCart::setMemory(const std::vector<u8>& d) {
    if (!battery_ || d.size() < size_) return;
    std::copy(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(size_), ram_.begin());
    if (!clock_ || d.size() < size_ + 44) return;
    const u8* const p = &d[size_];
    static const u8 used[5] = {0x3F, 0x3F, 0x1F, 0xFF, 0xC1};
    for (int i = 0; i < 5; i++) { now_[i] = p[i * 4] & used[i]; latched_[i] = p[20 + i * 4] & used[i]; }
    u64 at = 0;
    for (size_t i = 0; i < (d.size() < size_ + 48 ? 4u : 8u); i++) at |= static_cast<u64>(p[40 + i]) << i * 8;
    const u64 n = static_cast<u64>(std::time(nullptr));
    if (n <= at || (now_[4] & 0x40)) return;
    // The time that's gone by since
    u64 gone = n - at;
    if (gone > u64(86400) * 366 * 50) return;
    const u64 all = gone + now_[0] + now_[1] * 60u + now_[2] * 3600u + (now_[3] | (now_[4] & 1) << 8) * u64(86400), days = all / 86400;
    now_[0] = static_cast<u8>(all % 60); now_[1] = static_cast<u8>(all / 60 % 60); now_[2] = static_cast<u8>(all / 3600 % 24);
    now_[3] = static_cast<u8>(days); now_[4] = static_cast<u8>((now_[4] & 0x80) | (days >> 8 & 1) | (days > 511 ? 0x80 : 0));
}

} // namespace gpem
