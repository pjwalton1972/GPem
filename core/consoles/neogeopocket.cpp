// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "neogeopocket.h"
#include "../state.h"
#include "ngpfont.h"
#include <ctime>
#include <utility>

namespace gpem {

namespace {
constexpr u32 FONT_AT = 0x8DCF, RETI_AT = 0x23DF, TABLE = 0xFE00, HANDLERS = 0x6FB8;
constexpr int CALLS = 0x1B;
// In clocks: what going to memory costs code in a cartridge, a jump, and an interrupt until the game has it; and how far ahead it reads
constexpr int WENT = 4, JUMP = 4, TAKEN = 83, AHEAD = 12;
// Where each of the BIOS's calls is, which is where they are in SNK's, for any game that goes straight there. The odd ones do nothing.
constexpr u16 CALL[CALLS] = {
    0x27A2, 0x1030, 0x1440, 0x3003, 0x1222, 0x8D8A, 0x6FD8, 0x7042, 0x7082, 0x149B, 0x300A, 0x1487, 0x300C, 0x70CA, 0x17C4, 0x300F,
    0x2BBD, 0x2C0C, 0x2C44, 0x2C86, 0x2CB4, 0x2D27, 0x2D33, 0x2D3A, 0x2D4E, 0x2D6C, 0x2D85,
};
u32 call(int n) { return 0xFF0000u | CALL[n]; }
// What each interrupt is to the DMA, which port has its priority and in which half, and where it is in the games' own table
struct Source { u8 dma, port, shift, table; };
constexpr Source SOURCE[] = {
    {0x0A, 0x70, 0, 4}, {0x0B, 0x71, 0, 5}, {0x0C, 0x71, 4, 6}, {0x10, 0x73, 0, 7}, {0x11, 0x73, 4, 8}, {0x12, 0x74, 0, 9}, {0x13, 0x74, 4, 10},
    {0x18, 0x77, 0, 11}, {0x19, 0x77, 4, 12}, {0x1D, 0x79, 0, 14}, {0x1E, 0x79, 4, 15}, {0x1F, 0x7A, 0, 16}, {0x20, 0x7A, 4, 17},
};
// How the ports are when a game starts
constexpr u8 PORTS[0xC0] = {
    0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x08, 0xFF, 0xFF,
    0x34, 0x3C, 0xFF, 0xFF, 0xFF, 0x3F, 0x00, 0x00, 0x3F, 0xFF, 0x2D, 0x01, 0xFF, 0xFF, 0x03, 0xB2,
    0x80, 0x00, 0x01, 0x90, 0x03, 0xB0, 0x90, 0x62, 0x05, 0x00, 0x00, 0x00, 0x0C, 0x0C, 0x4C, 0x4C,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x20, 0xFF, 0x80, 0x7F,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x20, 0x69, 0x15, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x17, 0x17, 0x03, 0x03, 0x02, 0x00, 0xF0, 0x4E,
    0x02, 0x32,
};
// The start-up ROM leaves this among the characters, and Metal Slug: 2nd Mission counts on it, as Mednafen's authors found
constexpr u8 LEFT_THERE[64] = {
    255, 63, 255, 255, 0, 252, 255, 255, 255, 63, 3, 0, 255, 255, 255, 255, 240, 243, 252, 243, 255, 3, 255, 195, 255, 243, 243, 243, 240, 243, 240, 195,
    207, 15, 207, 15, 207, 15, 207, 207, 207, 255, 207, 255, 207, 255, 207, 63, 255, 192, 252, 195, 240, 207, 192, 255, 192, 255, 240, 207, 252, 195, 255, 192,
};
u32 long32(const u8* p) { return static_cast<u32>(p[0] | p[1] << 8 | p[2] << 16) | static_cast<u32>(p[3]) << 24; }
}

bool NeoGeoPocket::good(const std::vector<u8>& d) {
    return d.size() >= 0x40 && (!std::memcmp(d.data(), "COPYRIGHT BY SNK CORPORATION", 28) || !std::memcmp(d.data(), " LICENSED BY SNK CORPORATION", 28));
}

NeoGeoPocket::NeoGeoPocket(std::vector<u8> file, bool colour) : Console(WIDE, HIGH, file), colour_(colour || (file.size() > 0x23 && file[0x23] == 0x10)), bios_(0x10000, 0x07) {
    file.resize(std::min<size_t>(file.size(), 0x400000));
    size_t n = 0x80000;
    while (n < file.size()) n *= 2;
    file.resize(n, 0xFF);
    rom_ = file;
    cart_ = std::move(file);
    touched_.assign(cart_.size() / 256, false);
    for (int i = 0; i < CALLS; i++) {
        const u32 to = call(i);
        bios_[to & 0xFFFF] = 0x1F;
        for (u32 k = 0; k < 4; k++) bios_[TABLE + static_cast<u32>(i) * 4 + k] = static_cast<u8>(to >> k * 8);
    }
    std::copy(std::begin(NGP_FONT), std::end(NGP_FONT), bios_.begin() + FONT_AT);
    bios_[0xFFFE] = 0x68; // round and round
    bios_[0xFFFF] = 0xFE;
    reset();
}

void NeoGeoPocket::reset() {
    const u8 mode = colour_ && cart_[0x23] == 0x10 ? 0x10 : 0;
    cpu_.reset(long32(&cart_[0x1C]) & 0xFFFFFF, 0x6C00);
    cpu_.set(0xF0, 2, 0xFF23C3); cpu_.set(0xF4, 2, 0xFF0000 | RETI_AT); cpu_.set(0xF8, 2, 0x6480);
    z80_ = Z80(this);
    std::memset(ram_, 0, sizeof ram_);
    std::memset(video_, 0, sizeof video_);
    std::memset(io_, 0, sizeof io_);
    std::copy(std::begin(PORTS), std::end(PORTS), io_);
    io_[0xB4] = 0x0A;
    asked_ = 0; over_ = line_ = across_ = 0; ahead_ = stolen_ = 0; scale_ = 0;
    std::memset(timer_, 0, sizeof timer_);
    flip_ = zOn_ = ring_ = chipOn_ = false;
    zLeft_ = 0; between_ = 0;
    std::memset(step_, 0, sizeof step_);
    std::memset(order_, 0, sizeof order_);
    part_ = 0;
    std::memset(period_, 0, sizeof period_);
    std::memset(wait_, 0, sizeof wait_);
    std::memset(loud_, 0, sizeof loud_);
    std::memset(chosen_, 0, sizeof chosen_);
    hiss_ = high_ = 0; noise_ = 0x4000;
    dac_[0] = dac_[1] = 0x80;

    // What the BIOS leaves in memory: about the game, the battery, the language, and where interrupts go
    const auto set = [&](u32 a, std::initializer_list<u8> v) { for (u8 b : v) ram_[a++ - 0x4000] = b; };
    std::copy_n(&cart_[0x1C], 4, ram_ + 0x2C00);
    std::copy_n(&cart_[0x20], 3, ram_ + 0x2C04);
    std::copy_n(&cart_[0x20], 3, ram_ + 0x2E82);
    std::copy_n(&cart_[0x24], 12, ram_ + 0x2C08);
    set(0x6C55, {1});
    set(0x6C58, {1, static_cast<u8>(cart_.size() > 0x200000)});
    set(0x6F80, {0xFF, 0x03});
    set(0x6F84, {0x40, 0, 0, 1}); // the last is for English
    set(0x6F91, {mode});
    set(0x6F95, {mode});
    for (u32 i = 0; i < 0x12; i++) set(HANDLERS + i * 4, {RETI_AT & 0xFF, RETI_AT >> 8, 0xFF, 0});

    video_[0] = 0xC0;
    video_[4] = video_[5] = 0xFF;
    video_[6] = 0xC6;
    video_[0x118] = 0x80;
    for (int i = 0x100; i < 0x118; i++) video_[i] = 7;
    for (int at : {0x3E0, 0x3F0}) { video_[at] = 0xFF; video_[at + 1] = 0x0F; }
    video_[0x400] = 0xFF; video_[0x402] = 0x80;
    video_[0x7E2] = mode ? 0 : 0x80;
    std::copy(std::begin(LEFT_THERE), std::end(LEFT_THERE), video_ + 0x21C0);
    std::memcpy(now_, video_, sizeof now_);
    back_ = video_[0x118]; outside_ = video_[0x12];
    std::fill(frame_.begin(), frame_.end(), 0xFFFFFF);
}

// ------------------------------------------------------------ memory

uint8_t NeoGeoPocket::read(uint32_t a) {
    if (a >= 0x4000 && a < 0x8000) return ram_[a - 0x4000];
    if (a >= 0x200000 && a < 0x400000) {
        const u32 at = a - 0x200000;
        if (step_[0] == 5 && (at & 0x1FFC) == 0) { const u8 id[4] = {0x98, kind(0), 2, 0x80}; return id[at & 3]; }
        return at < cart_.size() ? cart_[at] : 0xFF;
    }
    if (a >= 0x8000 && a < 0xC000) {
        switch (a) {
            case 0x8008: return static_cast<u8>((LINE - across_) >> 2);
            case 0x8009: return static_cast<u8>(line_);
            case 0x8010: return line_ >= HIGH ? 0x40 : 0;
            default: return video_[a - 0x8000];
        }
    }
    if (a >= 0xFF0000) return bios_[a & 0xFFFF];
    if (a >= 0x800000 && a < 0xA00000) {
        const u32 at = a - 0x800000 + 0x200000;
        if (step_[1] == 5 && (at & 0x1FFC) == 0) { const u8 id[4] = {0x98, kind(1), 2, 0x80}; return id[at & 3]; }
        return at < cart_.size() ? cart_[at] : 0xFF;
    }
    return a < 0x100 ? port(a) : 0;
}

void NeoGeoPocket::write(uint32_t a, uint8_t v) {
    if (a >= 0x4000 && a < 0x8000) { ram_[a - 0x4000] = v; return; }
    if (a >= 0x8000 && a < 0xC000) {
        u32 at = a - 0x8000;
        if (at < 0x200) {
            if (at == 0) v &= 0xC0;
            else if (at == 0x12) v &= 0x87;
            else if (at == 0x30) v &= 0x80;
            else if (at == 0x118) v &= 0xC7;
            else if (at >= 0x100 && at < 0x118) v &= 7;
        } else if (at >= 0xC00 && at < 0xC40) v &= 15;
        else if (at == 0x7E2) { if (!colour_) return; v &= 0x80; }
        if (at >= 0x1000 && line_ < HIGH) slow_ = 3;
        video_[at] = v;
        return;
    }
    if (a < 0x100) { setPort(a, v); return; }
    if (a >= 0x200000 && a < 0x400000) flash(0, a - 0x200000, v);
    else if (a >= 0x800000 && a < 0xA00000) flash(1, a - 0x800000, v);
}

u8 NeoGeoPocket::port(u32 a) {
    if (a >= 0x70 && a <= 0x7A) { // which interrupts are waiting
        u8 v = 0;
        for (int i = 0; i < ASKS; i++) if (asked_ >> i & 1 && SOURCE[i].port == a) v |= static_cast<u8>(8 << SOURCE[i].shift);
        return v;
    }
    if (a >= 0x91 && a <= 0x97) return static_cast<u8>(now(static_cast<int>(a - 0x91)));
    switch (a) {
        case 0xB0: return static_cast<u8>((buttons_ & UP ? 1 : 0) | (buttons_ & DOWN ? 2 : 0) | (buttons_ & LEFT ? 4 : 0) | (buttons_ & RIGHT ? 8 : 0) | (buttons_ & A ? 0x10 : 0) | (buttons_ & B ? 0x20 : 0) | (buttons_ & START ? 0x40 : 0));
        case 0xB1: return 7; // the power button isn't pressed, the little battery's well, and there's nobody on the cable
        case 0xBC: return between_;
        case 0x5A: case 0x5B: case 0x68: case 0x69: case 0x6A: case 0x6B: case 0x6C: return 0xFF; // these can only be written
        default: return io_[a];
    }
}

void NeoGeoPocket::setPort(u32 a, u8 v) {
    if (a >= 0x70 && a <= 0x7A) for (int i = 0; i < ASKS; i++) if (SOURCE[i].port == a && !(v >> SOURCE[i].shift & 8)) asked_ &= ~(1u << i);
    io_[a] = v;
    switch (a) {
        case 0x20: for (int i = 0; i < 4; i++) if (!(v >> i & 1)) timer_[i] = 0; break;
        case 0x25: if (const int f = v >> 6; f == 0) flip_ = !flip_; else if (f < 3) { if (f == 1 && !flip_) ring_ = zOn_; flip_ = f == 1; } break;
        case 0xA0: case 0xA1: if (!zOn_) chip(a & 1 ? 0 : 1, v); break;
        case 0xA2: case 0xA3: dac_[a & 1] = v; break;
        case 0xB8:
            if (v == 0x55) chipOn_ = true;
            else if (v == 0xAA) { chipOn_ = false; std::memset(loud_, 0, sizeof loud_); }
            break;
        case 0xB9:
            if (v == 0x55 && !zOn_) { z80_ = Z80(this); zOn_ = true; ring_ = false; zLeft_ = 0; }
            else if (v == 0xAA) zOn_ = false;
            break;
        case 0xBA: if (zOn_) z80_.nmi(); break;
        case 0xBC: between_ = v; break;
        default: break;
    }
}

uint8_t NeoGeoPocket::read(uint16_t a) { return a < 0x1000 ? ram_[0x3000 + a] : a == 0x8000 ? between_ : 0; }
void NeoGeoPocket::write(uint16_t a, uint8_t v) {
    if (a < 0x1000) ram_[0x3000 + a] = v;
    else if (a == 0x4000 || a == 0x4001) chip(a & 1 ? 0 : 1, v);
    else if (a == 0x8000) between_ = v;
    else if (a == 0xC000) ask(SOUND);
}

s64 NeoGeoPocket::now(int part) {
    const std::time_t t = std::time(nullptr);
    std::tm n{};
#ifdef _WIN32
    localtime_s(&n, &t);
#else
    localtime_r(&t, &n);
#endif
    const int v[6] = {n.tm_year % 100, n.tm_mon + 1, n.tm_mday, n.tm_hour, n.tm_min, std::min(n.tm_sec, 59)};
    return part < 6 ? v[part] / 10 << 4 | v[part] % 10 : (n.tm_year % 4) << 4 | n.tm_wday; // the last is how long since a leap year, and the day
}

// ------------------------------------------------------------ the cartridge

u8 NeoGeoPocket::kind(int chip) const { // by its size: 4, 8 or 16 Mbit
    const size_t n = cart_.size() - (chip ? std::min<size_t>(cart_.size(), 0x200000) : 0);
    return n <= 0x80000 ? 0xAB : n <= 0x100000 ? 0x2C : 0x2F;
}
// The part that's erased together: 64 KB, but the last 64 KB is in four parts
void NeoGeoPocket::block(int chip, u32 a, u32& start, u32& length) const {
    const u32 size = kind(chip) == 0xAB ? 0x80000 : kind(chip) == 0x2C ? 0x100000 : 0x200000;
    a &= size - 1;
    if (a < size - 0x10000) { start = a & ~0xFFFFu; length = 0x10000; }
    else if (!(a & 0x8000)) { start = a & ~0x7FFFu; length = 0x8000; }
    else if (a & 0x4000) { start = a & ~0x3FFFu; length = 0x4000; }
    else { start = a & ~0x1FFFu; length = 0x2000; }
    start += chip ? 0x200000 : 0;
}
void NeoGeoPocket::put(u32 at, u8 v) {
    if (at >= cart_.size() || cart_[at] == v) return;
    cart_[at] = v;
    touched_[at / 256] = true;
}
void NeoGeoPocket::erase(int chip, u32 a) {
    u32 start, length;
    block(chip, a, start, length);
    for (u32 i = 0; i < length; i++) put(start + i, 0xFF);
}
// Commands are three writes, or six: 1 and 2 are how many so far, 3 is to program a byte, 4 is half way to erasing, 5 is telling what it is
void NeoGeoPocket::flash(int chip, u32 a, u8 v) {
    u8& at = step_[chip];
    if (chip && cart_.size() <= 0x200000) return;
    const u32 low = a & 0x7FFF;
    if (at == 3) { const u32 to = a + (chip ? 0x200000 : 0); if (to < cart_.size()) put(to, cart_[to] & v); at = 0; order_[chip] = 0; return; }
    if (v == 0xF0) { at = 0; order_[chip] = 0; return; }
    if (at != 1 && at != 2) { if (low == 0x5555 && v == 0xAA) { if (at != 4) order_[chip] = 0; at = 1; } else at = 0; return; }
    if (at == 1) { at = low == 0x2AAA && v == 0x55 ? 2 : 0; return; }
    at = 0;
    if (v == 0x30 && order_[chip] == 0x80) erase(chip, a);
    else if (v == 0x10 && order_[chip] == 0x80) { for (u32 i = 0; i < 0x200000; i++) put(i + (chip ? 0x200000 : 0), 0xFF); }
    else if (low == 0x5555 && (v == 0x80 || v == 0x9A)) { order_[chip] = v; at = 4; return; }
    else if (low == 0x5555 && v == 0x90) at = 5;
    else if (low == 0x5555 && v == 0xA0) at = 3;
    order_[chip] = 0;
}

// What's changed, as NeoPop keeps it: a header, and then each part with where it goes and how long it is
std::vector<u8> NeoGeoPocket::memory() const {
    std::vector<u8> d(8);
    int parts = 0;
    const auto add = [&](u32 v, int n) { while (n--) { d.push_back(static_cast<u8>(v)); v >>= 8; } };
    for (size_t i = 0; i < touched_.size();) {
        if (!touched_[i] || !std::memcmp(&cart_[i * 256], &rom_[i * 256], 256)) { i++; continue; }
        size_t end = i + 1;
        while (end < touched_.size() && end - i < 128 && end != 0x2000 && touched_[end] && std::memcmp(&cart_[end * 256], &rom_[end * 256], 256)) end++;
        const u32 at = static_cast<u32>(i * 256);
        add(at < 0x200000 ? at + 0x200000 : at + 0x600000, 4);
        add(static_cast<u32>((end - i) * 256), 4);
        d.insert(d.end(), cart_.begin() + static_cast<std::ptrdiff_t>(i * 256), cart_.begin() + static_cast<std::ptrdiff_t>(end * 256));
        parts++;
        i = end;
    }
    if (!parts) return {};
    d[0] = 0x53; d[1] = 0; d[2] = static_cast<u8>(parts); d[3] = static_cast<u8>(parts >> 8);
    for (size_t i = 0; i < 4; i++) d[4 + i] = static_cast<u8>(d.size() >> i * 8);
    return d;
}
void NeoGeoPocket::setMemory(const std::vector<u8>& d) {
    if (d.size() < 8 || d[0] != 0x53 || d[1]) return;
    size_t at = 8;
    for (int n = d[2] | d[3] << 8; n--;) {
        if (d.size() - at < 8) return;
        const u32 to = long32(&d[at]) & 0xFFFFFF, length = static_cast<u32>(d[at + 4] | d[at + 5] << 8);
        at += 8;
        if (d.size() - at < length) return;
        for (u32 i = 0; i < length; i++, at++) {
            const u32 a = to + i;
            if (a >= 0x200000 && a < 0x400000) put(a - 0x200000, d[at]);
            else if (a >= 0x800000 && a < 0xA00000) put(a - 0x600000, d[at]);
        }
    }
}

// ------------------------------------------------------------ the BIOS

void NeoGeoPocket::software(int n) {
    // 1 is for the BIOS, with which call in W of bank 3; 3 to 6 are the game's own
    if (n == 1) { cpu_.push(cpu_.pc, 2); cpu_.pc = call(static_cast<int>(cpu_.get(0x31, 0)) % CALLS); }
    else if (n >= 3 && n <= 6) cpu_.interrupt(cpu_.load(HANDLERS + static_cast<u32>(n - 3) * 4, 2), cpu_.mask());
}

void NeoGeoPocket::trap(uint32_t at) {
    const auto which = std::find(std::begin(CALL), std::end(CALL), static_cast<u16>(at));
    if (at >> 16 != 0xFF || which == std::end(CALL)) return;
    enum : u8 { A3 = 0x30, WA3 = 0x30, C3 = 0x34, B3 = 0x35, BC3 = 0x34, XDE3 = 0x38, XHL3 = 0x3C };
    const auto done = [&] { cpu_.set(A3, 0, 0); };
    const u32 from = cpu_.get(XHL3, 2);
    switch (which - std::begin(CALL)) {
        case 0x00: cpu_.pc = at; return;                          // switches off: stays here
        case 0x02: for (u32 i = 0; i < 7; i++) cpu_.store(from + i, 0, static_cast<u32>(now(static_cast<int>(i)))); break; // the time
        case 0x04: {                                              // how much an interrupt matters
            static constexpr u8 WHICH[10] = {ALARM, SOUND, T0, T1, T2, T3, D0, D1, D2, D3};
            const u32 which = cpu_.get(C3, 0), level = std::min(cpu_.get(B3, 0) & 7, 5u);
            if (which < 10) { const Source& s = SOURCE[WHICH[which]]; io_[s.port] = static_cast<u8>((io_[s.port] & (0xF0 >> s.shift)) | level << s.shift); }
            break;
        }
        case 0x05: {                                              // the font, in two of four colours
            const u32 a = cpu_.get(A3, 0), ink = a & 3, paper = a >> 4 & 3;
            for (u32 i = 0; i < 0x800; i++) {
                u32 w = 0;
                for (int b = 7; b >= 0; b--) w = w << 2 | (NGP_FONT[i] >> b & 1 ? ink : paper);
                video_[0x2000 + i * 2] = static_cast<u8>(w);
                video_[0x2001 + i * 2] = static_cast<u8>(w >> 8);
            }
            break;
        }
        case 0x06: {                                              // writes to the cartridge
            const u32 to = (cpu_.get(XDE3, 2) & 0x1FFFFF) + (cpu_.get(A3, 0) == 1 ? 0x200000 : 0);
            for (u32 i = 0, n = cpu_.get(BC3, 1) * 256; i < n && to + i < cart_.size(); i++) put(to + i, read((from + i) & 0xFFFFFF));
            done();
            break;
        }
        case 0x08: {                                              // erases a part of it, by its number
            const int chip = cpu_.get(A3, 0) == 1;
            const u32 size = kind(chip) == 0xAB ? 0x80000 : kind(chip) == 0x2C ? 0x100000 : 0x200000, last = size / 0x10000 - 1, n = cpu_.get(B3, 0);
            static constexpr u32 PARTS[4] = {0, 0x8000, 0xA000, 0xC000};
            if (n < last + 4 && (!chip || cart_.size() > 0x200000)) erase(chip, n < last ? n * 0x10000 : last * 0x10000 + PARTS[n - last]);
            done();
            break;
        }
        case 0x07: case 0x09: case 0x0B: case 0x0D: case 0x10: done(); break; // erase everything (it doesn't), alarms, protection, the link
        case 0x13: ask(LINK0); done(); break;                     // sends a byte, to nobody
        case 0x14: cpu_.set(A3, 0, 1); break;                     // there's never one for us
        case 0x15: io_[0xB2] = 0; break;
        case 0x16: io_[0xB2] = 1; break;
        case 0x17: case 0x18: cpu_.set(WA3, 1, 0); break;         // nothing's waiting to go or be read
        case 0x19: cpu_.set(XHL3, 2, from + cpu_.get(B3, 0)); cpu_.set(B3, 0, 0); ask(LINK0); break;
        default: break;
    }
    cpu_.pc = cpu_.pop(2) & 0xFFFFFF;
}

// ------------------------------------------------------------ time

void NeoGeoPocket::ask(int which) {
    for (int i = 0; i < 4; i++) if ((io_[0x7C + i] & 0x3F) == SOURCE[which].dma) { move(i); return; } // it's to copy something instead
    asked_ |= 1u << which;
}

void NeoGeoPocket::move(int i) {
    auto& d = cpu_.dma[i];
    const int size = std::min(d.how & 3, 2), how = d.how >> 2 & 7;
    const u32 by = 1u << size;
    if (how < 5) cpu_.store(d.to, size, cpu_.load(d.from, size));
    stolen_ += how == 5 ? 5 : size == 2 ? 17 : 13;
    switch (how) {
        case 0: d.to += by; break;
        case 1: d.to -= by; break;
        case 2: d.from += by; break;
        case 3: d.from -= by; break;
        case 5: d.from++; break;
        default: break;
    }
    if (--d.left == 0) { io_[0x7C + i] = 0; asked_ |= 1u << (D0 + i); }
}

bool NeoGeoPocket::take() {
    cpu_.halted = false;
    if (!cpu_.ready()) return false;
    int best = -1, level = std::max(1, cpu_.mask()) - 1;
    for (int i = 0; i < ASKS; i++) if (asked_ >> i & 1) {
        const int p = io_[SOURCE[i].port] >> SOURCE[i].shift & 7;
        if (p > level && p < 7) { best = i; level = p; }
    }
    if (best < 0) return false;
    asked_ &= ~(1u << best);
    cpu_.interrupt(cpu_.load(HANDLERS + SOURCE[best].table * 4u, 2), level + 1);
    return true;
}

// How long it really takes. The cartridge gives a byte in four clocks, and up to four are read ahead while the processor's
// busy. All measured on the real thing, by the people of the NgpCraft wiki: without it, games run up to three times too fast.
int NeoGeoPocket::step() {
    const bool cartridge = cpu_.pc < 0xFF0000 && cpu_.pc >= 0x200000;
    slow_ = 0;
    int n = cpu_.step() * 2;
    if (cpu_.again) { // copying, it only reads its code once
        ahead_ = 0;
        return n + (cpu_.last >= 0x200000 && cpu_.last < 0xFF0000 ? 4 : 0);
    }
    const int code = cpu_.fetched * (cartridge ? 4 : 2), wait = std::max(code - ahead_, 0);
    ahead_ = std::min(std::max(ahead_ - code, 0) + n, cartridge ? AHEAD : 8);
    n += ((cartridge ? cpu_.went : 0) + cpu_.split) * WENT;
    if (cpu_.jumped && cartridge) n += JUMP;
    return n + wait + slow_;
}

void NeoGeoPocket::runFrame() {
    int left = static_cast<int>(CLOCK / 60) - over_;
    while (left > 0) {
        const int n = std::exchange(stolen_, 0) + (asked_ && take() ? TAKEN : cpu_.halted ? 8 : step()); // with what the DMA took
        pass(n);
        left -= n;
    }
    over_ = -left;
}

void NeoGeoPocket::tick(int i) {
    if (++timer_[i] != io_[i < 2 ? 0x22 + i : 0x24 + i]) return; // the one that it counts to
    const u8 mode = io_[i < 2 ? 0x24 : 0x28];
    if (!(i & 1)) { // which can go on to the next one
        if ((mode & 0xC0) != 0x40) { timer_[i] = 0; ask(T0 + i); }
        if (io_[0x20] >> (i + 1) & 1 && !(mode & 0x0C)) tick(i + 1);
        return;
    }
    timer_[i] = 0;
    if ((mode & 0xC0) == 0x40) timer_[i - 1] = 0;
    ask(T0 + i);
    if (i == 3 && io_[0x25] & 0x20) { flip_ = !flip_; if (flip_) ring_ = true; }
}

void NeoGeoPocket::pass(int n) {
    // The Z80, at half the speed
    if (zOn_) {
        zLeft_ += n;
        while (zLeft_ > 0) {
            int t = ring_ ? z80_.interrupt() : 0;
            if (!t) t = z80_.step();
            zLeft_ -= std::max(t, 1) * 2;
            z80_.t = 0;
        }
    }
    const u8 run = io_[0x20];
    if (run & 0x80) {
        const u32 was = scale_ >> 7;
        scale_ += static_cast<u32>(n);
        for (u32 k = was + 1; k <= scale_ >> 7; k++) {
            const auto every = [&](u32 m) { return !(k & (m - 1)); };
            const int a = io_[0x24], b = io_[0x28];
            const auto due = [&](int how, bool second) { return how == 1 ? true : how == 2 ? every(second ? 16 : 4) : how == 3 ? every(second ? 256 : 16) : false; };
            if (run & 1 && due(a & 3, false)) tick(0);
            if (run & 2 && due(a >> 2 & 3, true)) tick(1);
            if (run & 4 && due(b & 3, false)) tick(2);
            if (run & 8 && due(b >> 2 & 3, true)) tick(3);
        }
        scale_ &= 0xFFFFFF;
    }
    for (part_ += n; part_ >= 32; part_ -= 32) sound();
    if ((across_ += n) >= LINE) { across_ -= LINE; endLine(); }
}

void NeoGeoPocket::endLine() {
    if (line_ < HIGH - 1 || line_ == video_[6]) {
        std::memcpy(now_, video_, sizeof now_);
        back_ = video_[0x118];
        outside_ = video_[0x12];
        if (video_[0] & 0x40 && io_[0x20] & 1 && !(io_[0x24] & 3)) tick(0);
    }
    if (line_ < HIGH) drawLine();
    if (++line_ == HIGH) {
        ram_[0x2F82] = port(0xB0); // the BIOS looks at the buttons now
        if (video_[0] & 0x80) ask(VBLANK);
    }
    if (line_ > std::max<int>(video_[6], HIGH)) line_ = 0;
}

// ------------------------------------------------------------ picture

// Eight dots of a character. The palette says which four colours, or which three greys.
void NeoGeoPocket::pattern(int x, u32 cell, int row, int palette, int depth) {
    if (cell & 0x4000) row = 7 - row;
    const u8* const p = video_ + 0x2000 + (cell & 0x1FF) * 16 + row * 2;
    const u32 w = static_cast<u32>(p[0] | p[1] << 8);
    const int left = now_[2], right = std::min(left + now_[4], WIDE);
    for (int i = 0; i < 8; i++) {
        const int at = (x + i) & 0xFF;
        const u32 c = w >> (cell & 0x8000 ? i : 7 - i) * 2 & 3;
        if (!c || at < left || at >= right || depth <= depth_[at]) continue;
        depth_[at] = static_cast<u8>(depth);
        if (grey()) { const u32 g = video_[palette + static_cast<int>(c)] & 7u; out_[at] = (15 - g * 2) * 0x111; }
        else out_[at] = static_cast<u32>(video_[palette + static_cast<int>(c) * 2] | video_[palette + 1 + static_cast<int>(c) * 2] << 8);
    }
}

void NeoGeoPocket::drawLine() {
    u32 dots[WIDE];
    out_ = dots;
    std::memset(depth_, 0, sizeof depth_);
    const bool mono = grey();
    const auto colour = [&](int at) { return static_cast<u32>(video_[at] | video_[at + 1] << 8); };
    const u32 edge = mono ? (15u - (outside_ & 7u) * 2) * 0x111 : colour(0x3F0 + (outside_ & 7) * 2);
    const u32 back = mono ? ((back_ & 0xC0) == 0x80 ? (15u - (back_ & 7u) * 2) * 0x111 : 0xFFF) : colour(0x3E0 + (back_ & 7) * 2);
    const int left = now_[2], right = std::min(left + now_[4], WIDE);
    const bool within = line_ >= now_[3] && line_ < now_[3] + now_[5];
    for (int x = 0; x < WIDE; x++) dots[x] = within && x >= left && x < right ? back : edge;
    if (within) {
        for (int layer = 0; layer < 2; layer++) { // 1 is the scroll plane at 9800
            const int y = (line_ + now_[layer ? 0x35 : 0x33]) & 0xFF, sx = now_[layer ? 0x34 : 0x32];
            const u8* const row = video_ + (layer ? 0x1800 : 0x1000) + (y >> 3) * 64;
            const int depth = (layer == 1) == bool(now_[0x30] & 0x80) ? 5 : 3;
            for (int i = 0; i < 32; i++) {
                const u32 cell = static_cast<u32>(row[i * 2] | row[i * 2 + 1] << 8);
                const int palette = mono ? (layer ? 0x110 : 0x108) + (cell & 0x2000 ? 4 : 0) : (layer ? 0x300 : 0x280) + static_cast<int>(cell >> 9 & 15) * 8;
                pattern(i * 8 - sx, cell, y & 7, palette, depth);
            }
        }
        int px = 0, py = 0;
        for (int i = 0; i < 64; i++) {
            const u8* const s = video_ + 0x800 + i * 4;
            const u32 cell = static_cast<u32>(s[0] | s[1] << 8);
            px = (cell & 0x400 ? px : 0) + s[2]; // some are placed from the one before
            py = (cell & 0x200 ? py : 0) + s[3];
            const int depth = static_cast<int>(cell >> 11 & 3) * 2, y = (line_ - py - now_[0x21]) & 0xFF;
            if (!depth || y > 7) continue;
            pattern(px + now_[0x20], cell, y, mono ? 0x100 + (cell & 0x2000 ? 4 : 0) : 0x200 + (video_[0xC00 + i] & 15) * 8, depth);
        }
    }
    const u32 flip = outside_ & 0x80 ? 0xFFF : 0;
    for (int x = 0; x < WIDE; x++) frame_[static_cast<size_t>(line_ * WIDE + x)] = shade(dots[x] ^ flip);
}

// ------------------------------------------------------------ sound: a T6W28, which is two SN76489s that share their voices

void NeoGeoPocket::chip(int side, u8 v) { // 0 is the left
    if (!chipOn_) return;
    u8& which = chosen_[side];
    if (v & 0x80) which = v >> 4 & 7;
    const int i = which >> 1;
    if (which & 1) { static constexpr u8 VOLUME[16] = {64, 50, 39, 31, 24, 19, 15, 12, 9, 7, 5, 4, 3, 2, 1, 0}; loud_[side][i] = VOLUME[v & 15]; return; }
    if (i == 3) { if (side) { hiss_ = v & 7; noise_ = 0x4000; } return; }
    int* const p = side == 0 ? &period_[i] : i == 2 ? &period_[3] : nullptr; // the right one's third is for the noise
    if (p) *p = v & 0x80 ? (*p & ~15) | (v & 15) : (*p & 15) | (v & 0x3F) << 4;
}

void NeoGeoPocket::sound() { // 16 cycles of the sound chip's, which is what it counts in
    int l = 0, r = 0;
    for (int i = 0; i < 3; i++) {
        if (--wait_[i] <= 0) { wait_[i] = std::max(period_[i], 1); high_ ^= static_cast<u8>(1 << i); }
        if (period_[i] <= 4) continue; // too high to hear
        const int s = high_ >> i & 1 ? 1 : -1;
        l += s * loud_[0][i];
        r += s * loud_[1][i];
    }
    if (--wait_[3] <= 0) {
        wait_[3] = (hiss_ & 3) == 3 ? std::max(period_[3], 1) * 2 : 32 << (hiss_ & 3);
        noise_ = static_cast<u16>(noise_ >> 1 | ((noise_ ^ (hiss_ & 4 ? noise_ >> 1 : 0)) & 1) << 14);
    }
    const int s = noise_ & 1 ? -1 : 1;
    l += s * loud_[0][3];
    r += s * loud_[1][3];
    mixer_.add(l * 40 + (dac_[0] - 0x80) * 125, r * 40 + (dac_[1] - 0x80) * 125, audio_);
}

// ------------------------------------------------------------ states

template <class S> void NeoGeoPocket::state(S& s) {
    constexpr bool loading = std::is_same_v<S, StateReader>;
    cpu_.state(s);
    s(z80_.A); s(z80_.F); s(z80_.BC); s(z80_.DE); s(z80_.HL); s(z80_.A_); s(z80_.F_); s(z80_.BC_); s(z80_.DE_); s(z80_.HL_); s(z80_.IX); s(z80_.IY); s(z80_.SP); s(z80_.PC); s(z80_.WZ);
    s(z80_.I); s(z80_.R); s(z80_.iff1); s(z80_.iff2); s(z80_.halted); s(z80_.im); s(z80_.eiDelay);
    s.block(ram_, sizeof ram_);
    s.block(video_, sizeof video_);
    s(io_); s(asked_); s(over_); s(line_); s(across_); s(ahead_); s(stolen_); s(scale_); s(timer_); s(flip_); s(zOn_); s(ring_); s(chipOn_); s(zLeft_); s(between_); s(step_); s(order_); s(now_); s(back_); s(outside_);
    s(part_); s(period_); s(wait_); s(loud_); s(chosen_); s(hiss_); s(high_); s(noise_); s(dac_);
    mixer_.state(s);
    // Of the cartridge, only what's been written to
    u32 n = 0;
    if constexpr (loading) {
        for (size_t i = 0; i < touched_.size(); i++) if (touched_[i]) { std::copy_n(&rom_[i * 256], 256, &cart_[i * 256]); touched_[i] = false; }
        s(n);
        for (s64 last = -1; n-- && s.ok();) {
            u32 i = 0;
            s(i);
            if (!s.must(i < touched_.size() && s64(i) > last)) break;
            last = i;
            touched_[i] = true;
            s.block(&cart_[i * 256], 256);
        }
        const auto within = [&](s64 v, s64 low, s64 high) { s.must(v >= low && v <= high); };
        within(ahead_, 0, 16); within(stolen_, 0, 1000); within(over_, 0, 100000); within(line_, 0, 256); within(across_, 0, LINE); within(zLeft_, -1000, 1000); within(part_, 0, 31); within(z80_.im, 0, 2);
        within(asked_, 0, (1 << ASKS) - 1); within(scale_, 0, 0xFFFFFF);
        for (int i = 0; i < 4; i++) { within(period_[i], 0, 1023); within(wait_[i], -1, 4096); for (int k : {0, 1}) within(loud_[k][i], 0, 64); }
        for (u8 v : chosen_) within(v, 0, 7);
        for (u8 v : step_) within(v, 0, 5);
        z80_.t = 0;
    } else {
        for (const bool b : touched_) n += b;
        s(n);
        for (size_t i = 0; i < touched_.size(); i++) if (touched_[i]) { s(static_cast<u32>(i)); s.block(&cart_[i * 256], 256); }
    }
}

} // namespace gpem
