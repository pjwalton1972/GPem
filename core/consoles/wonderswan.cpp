// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "wonderswan.h"
#include "../state.h"
#include <ctime>

namespace gpem {

namespace {
enum Ask { SEND, KEY, CART, RECEIVE, LINE, VTIMER, VBLANK, HTIMER };
constexpr int LINE_CYCLES = 256, STEP = 32;

// Which bits of each port can be written and read back; the rest are 0. Those that do more are apart.
constexpr u8 KEPT[0x40] = {
    0x3F, 0xFF, 0x00, 0xFF, 0x3F, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0x03, 0x3F, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,
    0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x70, 0x77, 0x70, 0x77, 0x70, 0x77, 0x70, 0x77,
    0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x70, 0x77, 0x70, 0x77, 0x70, 0x77, 0x70, 0x77,
};
u8 bcd(int v) { return static_cast<u8>(v / 10 << 4 | v % 10); }
int plain(u8 v) { return (v >> 4) * 10 + (v & 15); }

// Days since 1970, and back again
s64 days(s64 y, int m, int d) {
    y -= m <= 2;
    const s64 era = y / 400, of = y - era * 400;
    return era * 146097 + of * 365 + of / 4 - of / 100 + (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1 - 719468;
}
void date(s64 z, int& y, int& m, int& d) {
    z += 719468;
    const s64 era = z / 146097, e = z - era * 146097, yy = (e - e / 1460 + e / 36524 - e / 146096) / 365, day = e - (365 * yy + yy / 4 - yy / 100), mp = (5 * day + 2) / 153;
    d = static_cast<int>(day - (153 * mp + 2) / 5 + 1);
    m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    y = static_cast<int>(yy + era * 400 + (m <= 2));
}
size_t keeps(u8 code) { // how much a cartridge does, by its label
    switch (code) {
        case 0x01: return 0x2000;
        case 0x02: return 0x8000;
        case 0x03: return 0x20000;
        case 0x04: return 0x40000;
        case 0x05: return 0x80000;
        case 0x10: return 0x80;
        case 0x20: return 0x800;
        case 0x50: return 0x400;
        default: return 0;
    }
}
}

WonderSwan::Label WonderSwan::label(const std::vector<u8>& d) {
    if (d.size() < 16) return {};
    const u8* p = &d[d.size() - 10];
    return {p[1], p[5], p[6], p[7]};
}
std::vector<u8> WonderSwan::whole(std::vector<u8> d) {
    size_t n = 0x10000;
    while (n < d.size() && n < 0x1000000) n *= 2;
    if (d.size() > n) d.erase(d.begin(), d.end() - static_cast<std::ptrdiff_t>(n));
    d.insert(d.begin(), n - d.size(), 0xFF); // the end is what counts
    return d;
}
bool WonderSwan::good(const std::vector<u8>& d) {
    if (d.size() < 0x1000 || d.size() % 0x1000 || d[d.size() - 16] != 0xEA) return false; // a jump, and then a sum that must agree
    u32 sum = 0;
    for (size_t i = 0; i < d.size() - 2; i++) sum += d[i];
    return (sum & 0xFFFF) == static_cast<u32>(d[d.size() - 2] | d[d.size() - 1] << 8);
}

WonderSwan::WonderSwan(std::vector<u8> file, bool colour)
    : Console(label(file).ways & 1 ? HIGH : WIDE, label(file).ways & 1 ? WIDE : HIGH, file), label_(label(file)), colour_(colour || label_.colour & 1), upright_(label_.ways & 1), cpu_(this, colour_) {
    rom_ = whole(std::move(file));
    cart_.assign(keeps(label_.save), label_.save >= 0x10 ? 0xFF : 0);
    // The owner's name, birthday, sex and blood group, of which the last two are for telling fortunes
    owner_.assign(colour_ ? 0x800 : 0x80, 0xFF);
    static const u8 WHO[22] = {0x15, 0x13, 0x16, 0x19, 0x0C, 0x23, 0x1E, 0x0F, 0, 0, 0, 0, 0, 0, 0, 0, 0x19, 0x99, 0x03, 0x04, 0, 0}; // KILOBYTE, and the day it went on sale
    for (size_t at : {0x60, 0x360}) if (at < owner_.size()) std::copy(std::begin(WHO), std::end(WHO), owner_.begin() + static_cast<std::ptrdiff_t>(at));
    ownerFirst_ = owner_;
    reset();
}

void WonderSwan::reset() {
    cpu_.reset();
    cpu_.r[V30MZ::SP] = 0x2000;
    cpu_.sr[V30MZ::DS] = colour_ ? 0xFE00 : 0xFF00;
    std::memset(ram_, 0, sizeof ram_);
    std::memset(io_, 0, sizeof io_);
    std::memset(sprites_, 0, sizeof sprites_);
    io_[0x03] = 0xBB;
    io_[0x16] = 0x9E;
    io_[0x17] = 0x9B;
    static const u8 SHADES[4] = {0x20, 0x64, 0xA8, 0xFC};
    std::copy(std::begin(SHADES), std::end(SHADES), io_ + 0x1C);
    if (colour_) { io_[0x60] = 0x0A; io_[0x6B] = 0x0F; }
    io_[0x9E] = 3;
    bank_[0] = 0x3F;
    bank_[1] = bank_[2] = bank_[3] = 0xFF;
    cycle_ = 0; line_ = HIGH; owed_ = over_ = 0;
    asked_ = held_ = lastKeys_ = 0;
    hTimer_ = vTimer_ = 0;
    spriteCount_ = 0;
    sending_ = 0; sendFull_ = false;
    for (int& p : phase_) p = 0;
    for (u8& p : place_) p = 0;
    noise_ = 0; sweep_ = 0; left_ = right_ = 0;
    dmaFrom_ = dmaLeft_ = dmaFirst_ = dmaLength_ = 0;
    dmaWait_ = hyperWait_ = 0;
    hyperIn_[0] = hyperIn_[1] = 0;
    hyperOut_[0] = hyperOut_[1] = 0;
    hyperSide_ = false;
    mine_ = theirs_ = {};
    mine_.unlocked = true;
    clock_ = now() + clockAhead_;
    second_ = clockAt_ = clockBusy_ = 0;
    clockHow_ = 0; clockByte_ = 0xFF;
    clockOn_ = clockReady_ = minute_ = false;
    std::fill(frame_.begin(), frame_.end(), 0xFFFFFF);
    look();
}

std::string WonderSwan::names() const {
    return upright_ ? "R A,L B,X X2,A X3,B X4,Y X1" : "X Y1,R Y2,Y Y3,L Y4";
}

u8 WonderSwan::keys() const {
    const auto pad = [&](u32 up, u32 right, u32 down, u32 left) { return static_cast<u8>((buttons_ & up ? 1 : 0) | (buttons_ & right ? 2 : 0) | (buttons_ & down ? 4 : 0) | (buttons_ & left ? 8 : 0)); };
    // On its end, the two pads of four are below the screen, the Y one on the left, with their first buttons to the left
    const u8 x = upright_ ? pad(Y, X, A, B) : pad(UP, RIGHT, DOWN, LEFT);
    const u8 y = upright_ ? pad(LEFT, UP, RIGHT, DOWN) : pad(X, R, Y, L);
    const u8 b = static_cast<u8>((buttons_ & START ? 2 : 0) | (buttons_ & (upright_ ? R : A) ? 4 : 0) | (buttons_ & (upright_ ? L : B) ? 8 : 0));
    const u8 which = io_[0xB5];
    return static_cast<u8>((which & 0x10 ? y : 0) | (which & 0x20 ? x : 0) | (which & 0x40 ? b : 0));
}

// ------------------------------------------------------------ what it keeps

std::vector<u8> WonderSwan::memory() const {
    std::vector<u8> d = cart_;
    if (owner_ == ownerFirst_ && !clockAhead_) return d;
    // Some games keep things in the console's own instead. That, and the clock, go after the cartridge's.
    d.insert(d.end(), owner_.begin(), owner_.end());
    for (int i = 0; i < 8; i++) d.push_back(static_cast<u8>(static_cast<u64>(clockAhead_) >> i * 8));
    return d;
}
void WonderSwan::setMemory(const std::vector<u8>& d) {
    std::copy(d.begin(), d.begin() + static_cast<std::ptrdiff_t>(std::min(d.size(), cart_.size())), cart_.begin());
    if (d.size() != cart_.size() + owner_.size() + 8) return;
    std::copy_n(d.begin() + static_cast<std::ptrdiff_t>(cart_.size()), owner_.size(), owner_.begin());
    u64 ahead = 0;
    for (size_t i = 0; i < 8; i++) ahead |= static_cast<u64>(d[d.size() - 8 + i]) << i * 8;
    clockAhead_ = static_cast<s64>(ahead);
    if (clockAhead_ > 4000000000 || clockAhead_ < -4000000000) clockAhead_ = 0;
    clock_ = now() + clockAhead_;
}

u8 WonderSwan::Keeper::in(int port, bool cart) const {
    switch (port) {
        case 0: return static_cast<u8>(output);
        case 1: return static_cast<u8>(output >> 8);
        case 2: return static_cast<u8>(command);
        case 3: return static_cast<u8>(command >> 8);
        default: return static_cast<u8>((locked ? 0x80 : 0) | (busy > 0 ? (cart && done ? 1 : 0) : 2 | (done ? 1 : 0)));
    }
}
void WonderSwan::Keeper::out(int port, u8 v, std::vector<u8>& d, bool cart) {
    switch (port) {
        case 0: input = static_cast<u16>((input & 0xFF00) | v); return;
        case 1: input = static_cast<u16>((input & 0xFF) | v << 8); return;
        case 2: command = static_cast<u16>((command & 0xFF00) | v); return;
        case 3: command = static_cast<u16>((command & 0xFF) | v << 8); return;
        default: break;
    }
    const u32 words = static_cast<u32>(d.size() / 2);
    if (!words) { done = true; return; }
    const int bits = command >> 9 ? 10 : 6; // of address: the first bit set tells
    const u32 at = command & ((1u << bits) - 1), special = at >> (bits - 2);
    const int what = command >> (bits + 2) == 1 ? 4 | (command >> bits & 3) : 0;
    const auto set = [&](u32 w, u16 x) {
        w &= words - 1;
        if (locked && w >= 0x30) return;
        d[w * 2] = static_cast<u8>(x);
        d[w * 2 + 1] = static_cast<u8>(x >> 8);
    };
    const auto all = [&](u16 x) { for (u32 w = 0; w < words; w++) set(w, x); };
    int sent = 0;
    switch (v & 0xF0) {
        case 0x10: {
            const u32 w = (at & (words - 1)) * 2;
            output = what == 6 ? static_cast<u16>(d[w] | d[w + 1] << 8) : 0xFFFF;
            done = true;
            sent = bits + 20;
            break;
        }
        case 0x20:
            sent = bits + 19;
            if (!unlocked) break;
            if (what == 5) set(at, input);
            else if (what == 4 && special == 1) all(input);
            break;
        case 0x40:
            sent = bits + 3;
            done = false;
            if (what == 4 && (special == 0 || special == 3)) unlocked = special == 3;
            else if (unlocked && what == 7) set(at, 0xFFFF);
            else if (unlocked && what == 4 && special == 2) all(0xFFFF);
            break;
        case 0x80: if (!cart) locked = true; break;
        default: break;
    }
    busy = sent * 8;
}

// The clock that a few cartridges have: a Seiko S-3511
s64 WonderSwan::now() {
    const std::time_t t = std::time(nullptr);
    std::tm n{};
#ifdef _WIN32
    localtime_s(&n, &t);
#else
    localtime_r(&t, &n);
#endif
    return days(n.tm_year + 1900, n.tm_mon + 1, n.tm_mday) * 86400 + n.tm_hour * 3600 + n.tm_min * 60 + std::min(n.tm_sec, 59);
}
void WonderSwan::clockRead() {
    const s64 day = clock_ / 86400;
    const int s = static_cast<int>(clock_ % 86400), h = s / 3600;
    int y, m, d;
    date(day, y, m, d);
    const u8 hour = clockStatus_ & 0x40 ? static_cast<u8>(bcd(h) | (h >= 12 ? 0x80 : 0)) : static_cast<u8>(bcd(h % 12) | (h >= 12 ? 0x80 : 0));
    const u8 all[7] = {bcd(y % 100), bcd(m), bcd(d), static_cast<u8>((day + 4) % 7), hour, bcd(s / 60 % 60), bcd(s % 60)};
    std::copy(std::begin(all), std::end(all), clockRegs_);
}
void WonderSwan::clockSet() {
    const int y = 2000 + std::min(plain(clockRegs_[0]), 99), m = std::clamp(plain(clockRegs_[1] & 0x1F), 1, 12), d = std::clamp(plain(clockRegs_[2] & 0x3F), 1, 31);
    int h = plain(clockRegs_[4] & 0x3F);
    if (!(clockStatus_ & 0x40)) h = h % 12 + (clockRegs_[4] & 0x80 ? 12 : 0);
    clock_ = days(y, m, d) * 86400 + std::min(h, 23) * 3600 + std::min(plain(clockRegs_[5] & 0x7F), 59) * 60 + std::min(plain(clockRegs_[6] & 0x7F), 59);
    clockAhead_ = clock_ - now();
    second_ = 0;
}
// What the command is to move next, and whether there's more after it
u8* WonderSwan::clockNext() {
    static u8 none;
    none = 0xFF;
    const int at = clockAt_++;
    switch (clockHow_ & 0x0E) {
        case 2: clockOn_ = false; return &clockStatus_;
        case 4: clockOn_ = at < 6; return at < 7 ? &clockRegs_[at] : &none;
        case 6: clockOn_ = at < 2; return at < 3 ? &clockRegs_[4 + at] : &none;
        case 8: clockOn_ = at < 1; return at < 2 ? &alarm_[at] : &none;
        case 10: clockOn_ = at < 1; return &none;
        default: if (clockAt_ > 1000) clockAt_ = 1000; return &none;
    }
}
void WonderSwan::clockData(u8 v) { // on its way in
    const int what = clockHow_ & 0x0E;
    *clockNext() = v;
    if (what == 2) { clockStatus_ &= 0x6A; minute_ = false; }
    if ((what == 4 || what == 6) && !clockOn_) clockSet();
}
void WonderSwan::clockOut(u8 v) {
    clockHow_ = v & 15;
    clockAt_ = 0;
    clockOn_ = clockReady_ = v & 0x10;
    if (!clockOn_) return;
    clockBusy_ = clockHow_ & 0x0E ? 128 : 64;
    clockRead();
    if (!(clockHow_ & 0x0E)) {
        clockStatus_ = 0;
        alarm_[0] = alarm_[1] = 0;
        static const u8 FIRST[7] = {0, 1, 1, 0, 0, 0, 0};
        std::copy(std::begin(FIRST), std::end(FIRST), clockRegs_);
        clockSet();
        clockOn_ = false;
    } else if (clockHow_ & 1) clockByte_ = *clockNext();
    else clockData(clockByte_); // the first is there already
}
u8 WonderSwan::clockIn() {
    const u8 v = clockByte_;
    if (!clockOn_) clockReady_ = false;
    else if (clockHow_ & 1) { clockBusy_ = 64; clockByte_ = *clockNext(); }
    return v;
}
void WonderSwan::clockTick() {
    if (++clock_ % 60 == 0) minute_ = true;
    const int m = static_cast<int>(clock_ / 60 % 1440), h = m / 60;
    bool on = false;
    if (clockStatus_ & 8) on = clockStatus_ & 2 ? clock_ % 60 < 30 : minute_;
    else if (clockStatus_ & 0x20) on = bcd(clockStatus_ & 0x40 ? h : h % 12) == (alarm_[0] & 0x3F) && bcd(m % 60) == (alarm_[1] & 0x7F) && (clockStatus_ & 0x40 || (h >= 12) == bool(alarm_[0] & 0x80));
    held_ = static_cast<u8>(on ? held_ | 1 << CART : held_ & ~(1 << CART));
    look();
}

// ------------------------------------------------------------ memory and ports

uint8_t WonderSwan::read(uint32_t a) {
    const u32 part = a >> 16;
    if (part == 0) return a < 0x4000 || full() ? ram_[a] : 0x90;
    const size_t last = rom_.size() - 1;
    if (part == 1) {
        if (label_.save && label_.save < 0x10 && !cart_.empty()) return cart_[(static_cast<u32>(bank_[1]) << 16 | (a & 0xFFFF)) & (cart_.size() - 1)];
        return colour_ ? 0 : 0x90;
    }
    const u32 bank = part == 2 ? bank_[2] : part == 3 ? bank_[3] : static_cast<u32>(bank_[0] << 4 | part);
    return rom_[(bank << 16 | (a & 0xFFFF)) & last];
}
void WonderSwan::write(uint32_t a, uint8_t v) {
    const u32 part = a >> 16;
    if (part == 0) { if (a < 0x4000 || full()) ram_[a] = v; }
    else if (part == 1 && label_.save && label_.save < 0x10 && !cart_.empty()) cart_[(static_cast<u32>(bank_[1]) << 16 | (a & 0xFFFF)) & (cart_.size() - 1)] = v;
}

void WonderSwan::look() {
    asked_ |= held_ & io_[0xB2];
    cpu_.irq = asked_ != 0;
}
uint8_t WonderSwan::vector() {
    int n = 7;
    while (n && !(asked_ >> n & 1)) n--;
    return static_cast<u8>((io_[0xB0] & 0xF8) | n);
}

uint8_t WonderSwan::in(uint16_t port) {
    const u8 none = colour_ ? 0 : 0x90;
    if (port > 0xFF) return none;
    if (port < 0x40) return port == 2 ? static_cast<u8>(line_) : (port == 0x19 || port == 0x1B) ? none : io_[port];
    if (port < 0x54) {
        if (!full()) return none;
        switch (port) {
            case 0x4A: case 0x4B: case 0x4C: return static_cast<u8>(dmaFrom_ >> (port - 0x4A) * 8);
            case 0x4E: case 0x4F: case 0x50: return static_cast<u8>(dmaLeft_ >> (port - 0x4E) * 8);
            default: return io_[port];
        }
    }
    if (port < 0x80) return colour_ ? io_[port] : 0x90;
    switch (port) {
        case 0x91: return static_cast<u8>(io_[0x91] | 0x80); // headphones, always, for the stereo
        case 0x92: return static_cast<u8>(noise_);
        case 0x93: return static_cast<u8>(noise_ >> 8);
        case 0x96: return static_cast<u8>(right_);
        case 0x97: return static_cast<u8>(right_ >> 8);
        case 0x98: return static_cast<u8>(left_);
        case 0x99: return static_cast<u8>(left_ >> 8);
        case 0x9A: return static_cast<u8>(left_ + right_);
        case 0x9B: return static_cast<u8>((left_ + right_) >> 8);
        case 0x9E: return colour_ ? io_[port] : 0x90;
        case 0xA0: return static_cast<u8>(0x81 | (colour_ ? 2 : 0) | io_[0xA0]);
        case 0x9F: case 0xA1: case 0xAC: case 0xAD: case 0xAE: case 0xAF: case 0xB8: case 0xB9: case 0xBF: return none;
        case 0xA8: return static_cast<u8>(hTimer_);
        case 0xA9: return static_cast<u8>(hTimer_ >> 8);
        case 0xAA: return static_cast<u8>(vTimer_);
        case 0xAB: return static_cast<u8>(vTimer_ >> 8);
        case 0xB0: return vector();
        case 0xB1: return 0; // nothing's ever received
        case 0xB3: return static_cast<u8>(io_[0xB3] | (io_[0xB3] & 0x80 && !sendFull_ ? 4 : 0));
        case 0xB4: return asked_;
        case 0xB5: return static_cast<u8>(io_[0xB5] | keys());
        case 0xB6: return 0;
        case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: return mine_.in(port - 0xBA, false);
        case 0xC0: case 0xC1: case 0xC2: case 0xC3: return bank_[port - 0xC0];
        case 0xC4: case 0xC5: case 0xC6: case 0xC7: case 0xC8: return label_.save >= 0x10 ? theirs_.in(port - 0xC4, true) : none;
        case 0xCA: return !label_.clock ? none : static_cast<u8>(clockHow_ | (clockOn_ || clockBusy_ > 0 ? 0x10 : 0) | (clockReady_ && clockBusy_ <= 0 ? 0x80 : 0));
        case 0xCB: return label_.clock ? clockIn() : none;
        case 0xCF: return bank_[0];
        case 0xD0: case 0xD2: case 0xD4: return bank_[1 + (port - 0xD0) / 2];
        default: return port >= 0xC0 ? none : io_[port];
    }
}

void WonderSwan::out(uint16_t port, uint8_t v) {
    if (port > 0xFF) return;
    if (port < 0x40) {
        u8 kept = KEPT[port];
        if (!full()) switch (port) { // what only the Color has
            case 0x01: kept = 0x07; break;
            case 0x04: kept = 0x1F; break;
            case 0x07: kept = 0x77; break;
            default: break;
        }
        if (port == 0x14 && !colour_) kept = 0xF1;
        if (kept) io_[port] = v & kept;
        return;
    }
    if (port < 0x54) {
        if (!full()) return;
        const int at = port < 0x4E ? (port - 0x4A) * 8 : (port - 0x4E) * 8;
        switch (port) {
            case 0x40: case 0x44: case 0x46: io_[port] = v & 0xFE; break;
            case 0x41: case 0x45: case 0x47: io_[port] = v; break;
            case 0x42: io_[port] = v & 15; break;
            case 0x48: io_[port] = v & 0xC0; if (v & 0x80) copy(); break;
            case 0x4A: case 0x4B: case 0x4C: dmaFrom_ = dmaFirst_ = ((dmaFrom_ & ~(0xFFu << at)) | static_cast<u32>(v) << at) & 0xFFFFF; break;
            case 0x4E: case 0x4F: case 0x50: dmaLeft_ = dmaLength_ = ((dmaLeft_ & ~(0xFFu << at)) | static_cast<u32>(v) << at) & 0xFFFFF; break;
            case 0x52: io_[port] = v & (dmaLeft_ ? 0xDF : 0x5F); break;
            default: break;
        }
        return;
    }
    if (port < 0x80) {
        if (!colour_) return;
        switch (port) {
            case 0x60: io_[port] = v & 0xEF; break;
            case 0x64: case 0x66: { int& o = hyperOut_[(port - 0x64) / 2]; o = static_cast<int16_t>((o & 0xFF00) | v); break; }
            case 0x65: case 0x67: { int& o = hyperOut_[(port - 0x65) / 2]; o = static_cast<int16_t>((o & 0xFF) | v << 8); break; }
            case 0x69: hyperIn_[hyperSide_] = v; hyperSide_ = !hyperSide_; break;
            case 0x6A: io_[port] = v; break;
            case 0x6B: io_[port] = v & 0x6F; if (v & 0x10) hyperSide_ = false; break;
            default: break;
        }
        return;
    }
    switch (port) {
        case 0x81: case 0x83: case 0x85: case 0x87: v &= 7; break;
        case 0x8D: v &= 0x1F; sweep_ = 0; break;
        case 0x8E: if (v & 8) noise_ = 0; v &= 0x17; break;
        case 0x90: v &= 0xEF; break;
        case 0x91: v &= 0x0F; break;
        case 0x94: v &= 0x0F; break;
        case 0x9E: v &= 3; break;
        case 0xA0: v &= 0x0C; break;
        case 0xA2: case 0xA3: v &= 15; break;
        case 0xA4: hTimer_ = static_cast<u16>(io_[0xA5] << 8 | v); break;
        case 0xA5: hTimer_ = static_cast<u16>(io_[0xA4] | v << 8); break;
        case 0xA6: vTimer_ = static_cast<u16>(io_[0xA7] << 8 | v); break;
        case 0xA7: vTimer_ = static_cast<u16>(io_[0xA6] | v << 8); break;
        case 0xB0: io_[port] = v & 0xF8; return;
        case 0xB1: if (io_[0xB3] & 0x80 && !sendFull_) { sendFull_ = true; sending_ = io_[0xB3] & 0x40 ? 800 : 3200; held_ &= static_cast<u8>(~(1 << SEND)); } break;
        case 0xB2: io_[port] = v; look(); return;
        case 0xB3:
            io_[port] = v & 0xC0;
            if (!(v & 0x80)) { sendFull_ = false; sending_ = 0; }
            held_ = static_cast<u8>(v & 0x80 && !sendFull_ ? held_ | 1 << SEND : held_ & ~(1 << SEND));
            look();
            return;
        case 0xB5: v &= 0x70; break;
        case 0xB6: asked_ &= static_cast<u8>(~v); look(); return;
        case 0xB7: v &= 0x10; break;
        case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: mine_.out(port - 0xBA, v, owner_, false); return;
        case 0xC0: bank_[0] = v & 0x3F; return;
        case 0xC1: case 0xC2: case 0xC3: bank_[port - 0xC0] = v; return;
        case 0xC4: case 0xC5: case 0xC6: case 0xC7: case 0xC8: if (label_.save >= 0x10) theirs_.out(port - 0xC4, v, cart_, true); return;
        case 0xCA: if (label_.clock) clockOut(v); return;
        case 0xCB:
            if (!label_.clock) return;
            clockByte_ = v;
            if (!clockOn_) clockReady_ = false;
            else if (!(clockHow_ & 1)) { clockBusy_ = 64; clockData(v); }
            return;
        case 0xCF: bank_[0] = v & 0x3F; return;
        case 0xD0: case 0xD2: case 0xD4: bank_[1 + (port - 0xD0) / 2] = v; return;
        default: break;
    }
    if (port < 0xC0) io_[port] = v;
}

void WonderSwan::copy() { // the Color's own, which stops everything else
    u32 from = static_cast<u32>(io_[0x40] | io_[0x41] << 8 | io_[0x42] << 16);
    u16 to = static_cast<u16>(io_[0x44] | io_[0x45] << 8);
    u32 left = static_cast<u32>(io_[0x46] | io_[0x47] << 8);
    const u32 by = io_[0x48] & 0x40 ? ~1u : 2;
    if (left && (from >> 16) != 1) {
        owed_ += static_cast<int>(5 + left);
        for (; left; left -= 2) {
            ram_[to] = read(from);
            ram_[to + 1] = read(from + 1);
            from = (from + by) & 0xFFFFE;
            to = static_cast<u16>(to + by);
        }
        io_[0x40] = static_cast<u8>(from); io_[0x41] = static_cast<u8>(from >> 8); io_[0x42] = static_cast<u8>(from >> 16);
        io_[0x44] = static_cast<u8>(to); io_[0x45] = static_cast<u8>(to >> 8);
        io_[0x46] = io_[0x47] = 0;
    }
    io_[0x48] &= 0x7F;
}

// ------------------------------------------------------------ time

void WonderSwan::runFrame() {
    // Its own frames are 75 a second; ours are 200 of its lines. What's drawn is there as each is finished.
    int left = static_cast<int>(CLOCK / 60) - over_;
    while (left > 0) {
        int n = cpu_.step();
        n += owed_;
        owed_ = 0;
        pass(n);
        left -= n;
    }
    over_ = -left;
}

void WonderSwan::pass(int n) {
    const auto down = [](int& x, int by) { if (x > 0) x -= by; };
    down(mine_.busy, n);
    down(theirs_.busy, n);
    down(clockBusy_, n);
    if (sending_ > 0 && (sending_ -= n) <= 0) {
        sending_ = 0;
        sendFull_ = false;
        held_ |= 1 << SEND;
        look();
    }
    if (label_.clock && (second_ += n) >= static_cast<int>(CLOCK)) { second_ -= CLOCK; clockTick(); }
    while (n > 0) {
        const int k = std::min(n, STEP - cycle_ % STEP);
        n -= k;
        cycle_ += k;
        if (cycle_ % STEP) break;
        sound();
        if (cycle_ % 128 == 0) soundDma();
        if (cycle_ == LINE_CYCLES) { cycle_ = 0; beginLine(); }
    }
}

bool WonderSwan::count(u16& now, u16 from, u8 how) {
    if (!now) return false;
    const u16 next = static_cast<u16>(now - 1);
    if (how & 1) now = !next && how & 2 ? from : next; // otherwise it isn't kept, though at 1 it still tells
    return !next;
}

void WonderSwan::beginLine() {
    line_ = line_ >= std::max<int>(HIGH, io_[0x16]) ? 0 : line_ + 1;
    if (line_ < HIGH) drawLine(); // changes made once a program sees that it's this line are for the next
    if (line_ == io_[0x03]) ask(LINE);
    if (count(hTimer_, static_cast<u16>(io_[0xA4] | io_[0xA5] << 8), io_[0xA2])) ask(HTIMER);
    if (line_ != HIGH) return;
    // The sprites are the next picture's
    const u8* const table = ram_ + ((io_[0x04] & (full() ? 0x3F : 0x1F)) << 9);
    spriteCount_ = std::min<int>(io_[0x06], 128);
    for (int i = 0; i < spriteCount_; i++) std::memcpy(sprites_ + i * 4, table + ((io_[0x05] + i) & 127) * 4, 4);
    ask(VBLANK);
    if (count(vTimer_, static_cast<u16>(io_[0xA6] | io_[0xA7] << 8), io_[0xA2] >> 2)) ask(VTIMER);
    const u8 k = keys();
    if (k & ~lastKeys_) ask(KEY);
    lastKeys_ = k;
}

// ------------------------------------------------------------ picture

void WonderSwan::tile(u8 (&dots)[8], u32 number, int row, bool bank, bool flipX, bool flipY) const {
    if (flipY) row = 7 - row;
    const u8 mode = full() ? io_[0x60] : 0;
    const bool packed = mode & 0x20;
    if (mode & 0x40) {
        const u8* const p = ram_ + (bank ? 0x8000 : 0x4000) + number * 32 + static_cast<u32>(row) * 4;
        for (int i = 0; i < 8; i++) dots[i] = packed ? static_cast<u8>(p[i / 2] >> (i & 1 ? 0 : 4) & 15) : static_cast<u8>((p[0] >> (7 - i) & 1) | (p[1] >> (7 - i) & 1) << 1 | (p[2] >> (7 - i) & 1) << 2 | (p[3] >> (7 - i) & 1) << 3);
    } else {
        const u8* const p = ram_ + (bank && mode ? 0x4000 : 0x2000) + number * 16 + static_cast<u32>(row) * 2;
        for (int i = 0; i < 8; i++) dots[i] = static_cast<u8>((p[0] >> (7 - i) & 1) | (p[1] >> (7 - i) & 1) << 1);
    }
    if (flipX) std::reverse(std::begin(dots), std::end(dots));
}

// Front, if there is one, is told where it's drawn; and where, if there is one, is where it may be.
void WonderSwan::layer(u8* out, u8* front, int map, u8 sx, u8 sy, const u8* where) {
    const u8 y = static_cast<u8>(line_ + sy);
    const u8* const row = ram_ + (map << 11) + (y >> 3) * 64;
    const bool many = full() && io_[0x60] & 0x40;
    u8 dots[8];
    for (int x = -(sx & 7), c = sx >> 3; x < WIDE; x += 8, c++) {
        const u32 e = static_cast<u32>(row[(c & 31) * 2] | row[(c & 31) * 2 + 1] << 8), palette = e >> 9 & 15;
        tile(dots, e & 0x1FF, y & 7, e & 0x2000, e & 0x4000, e & 0x8000);
        const bool solid = !many && !(palette & 4);
        for (int i = 0; i < 8; i++) {
            const int at = x + i;
            if (at < 0 || at >= WIDE || (!dots[i] && !solid) || (where && !where[at])) continue;
            out[at] = static_cast<u8>(palette << 4 | dots[i]);
            if (front) front[at] = 1;
        }
    }
}

u32 WonderSwan::shade(u8 dot) const {
    if (full()) {
        const u32 c = static_cast<u32>(ram_[0xFE00 + dot * 2] | ram_[0xFE01 + dot * 2] << 8);
        return ((c >> 8 & 15) << 16 | (c >> 4 & 15) << 8 | (c & 15)) * 17;
    }
    const int which = io_[0x20 + (dot >> 4) * 2 + (dot >> 1 & 1)] >> (dot & 1) * 4 & 7;
    return static_cast<u32>(15 - (io_[0x1C + which / 2] >> (which & 1) * 4 & 15)) * 0x111111;
}

void WonderSwan::drawLine() {
    u8 out[WIDE], front[WIDE] = {}, where[WIDE];
    const u8 on = io_[0x14] & 1 ? io_[0x00] : 0;
    const bool colour = full();
    const u8 back = io_[0x01];
    std::memset(out, colour ? back : 0, sizeof out);
    if (!colour) for (int x = 0; x < WIDE; x++) out[x] = 0x40; // a dot that no layer can draw: the first of a palette that has none
    const auto window = [&](int port, bool outside) {
        int x0 = io_[port], y0 = io_[port + 1], x1 = io_[port + 2], y1 = io_[port + 3];
        if (outside) { if (x0 > x1) std::swap(x0, x1); if (y0 > y1) std::swap(y0, y1); }
        const bool row = line_ >= y0 && line_ <= y1;
        for (int x = 0; x < WIDE; x++) where[x] = (row && x >= x0 && x <= x1) != outside;
    };
    const u8 maps = io_[0x07] & (colour ? 0xFF : 0x77);
    if (on & 1) layer(out, nullptr, maps & 15, io_[0x10], io_[0x11], nullptr);
    if (on & 2) {
        if (on & 0x20) window(0x08, on & 0x10);
        layer(out, front, maps >> 4, io_[0x12], io_[0x13], on & 0x20 ? where : nullptr);
    }
    if (on & 4) {
        int found[32], n = 0;
        for (int i = 0; i < spriteCount_ && n < 32; i++) if (static_cast<u8>(line_ - sprites_[i * 4 + 2]) < 8) found[n++] = i;
        u8 inside[2][WIDE];
        if (on & 8) for (int o = 0; o < 2; o++) { window(0x0C, o); std::memcpy(inside[o], where, WIDE); }
        const bool many = colour && io_[0x60] & 0x40;
        u8 dots[8];
        while (n-- > 0) {
            const u8* const s = sprites_ + found[n] * 4;
            const u32 e = static_cast<u32>(s[0] | s[1] << 8), palette = 8 | (e >> 9 & 7);
            tile(dots, e & 0x1FF, static_cast<u8>(line_ - s[2]), false, e & 0x4000, e & 0x8000);
            const bool solid = !many && !(palette & 4);
            for (int i = 0; i < 8; i++) {
                const int x = static_cast<u8>(s[3] + i);
                if (x >= WIDE || (!dots[i] && !solid) || (!(e & 0x2000) && front[x]) || (on & 8 && !inside[e >> 12 & 1][x])) continue;
                out[x] = static_cast<u8>(palette << 4 | dots[i]);
            }
        }
    }
    const u32 plain = colour ? shade(back) : static_cast<u32>(15 - (io_[0x1C + (back & 7) / 2] >> (back & 1) * 4 & 15)) * 0x111111;
    u32 c = 0;
    int last = -1;
    for (int x = 0; x < WIDE; x++) {
        if (out[x] != last) { last = out[x]; c = !colour && last == 0x40 ? plain : shade(out[x]); }
        frame_[static_cast<size_t>(upright_ ? (WIDE - 1 - x) * HIGH + line_ : line_ * WIDE + x)] = io_[0x14] & 1 ? c : colour ? 0 : 0xFFFFFF;
    }
}

// ------------------------------------------------------------ sound

int WonderSwan::hyper(u8 v) const {
    const int how = io_[0x6A], down = how & 3;
    switch (how >> 2 & 3) {
        case 0: return (v << 8) >> down;
        case 1: return ((v << 8) - 0x10000) >> down;
        case 2: return (static_cast<int8_t>(v) * 256) >> down;
        default: return static_cast<int8_t>(v) * 256;
    }
}

void WonderSwan::sound() { // 32 cycles
    const u8 on = io_[0x90];
    const u8* const waves = ram_ + (io_[0x8F] << 6);
    left_ = right_ = 0;
    for (int i = 0; i < 4; i++) {
        if (!(on >> i & 1)) continue;
        const int pitch = io_[0x80 + i * 2] | io_[0x81 + i * 2] << 8;
        const bool hiss = i == 3 && on & 0x80;
        for (phase_[i] -= STEP; phase_[i] <= 0; phase_[i] += 2048 - pitch) {
            place_[i] = (place_[i] + 1) & 31;
            if (i == 3 && io_[0x8E] & 0x10) {
                static const u8 TAP[8] = {14, 10, 13, 4, 8, 6, 9, 11};
                noise_ = static_cast<u16>((noise_ << 1 | (1 ^ (noise_ >> 7 & 1) ^ (noise_ >> TAP[io_[0x8E] & 7] & 1))) & 0x7FFF);
            }
        }
        const u8 loud = io_[0x88 + i];
        if (i == 1 && on & 0x20) { // whatever's written to its volume, as it is
            const u8 v = io_[0x94];
            left_ += v & 4 ? loud : v & 8 ? loud >> 1 : 0;
            right_ += v & 1 ? loud : v & 2 ? loud >> 1 : 0;
            continue;
        }
        const int s = hiss ? (noise_ & 1) * 15 : waves[i * 16 + place_[i] / 2] >> (place_[i] & 1) * 4 & 15;
        left_ += s * (loud >> 4);
        right_ += s * (loud & 15);
    }
    if ((on & 0x44) == 0x44) {
        sweep_ += io_[0x95] & 2 ? STEP * 8192 : STEP; // that's for testing
        const int every = 8192 * (io_[0x8D] + 1);
        while (sweep_ >= every) {
            sweep_ -= every;
            const int pitch = (io_[0x84] | io_[0x85] << 8) + static_cast<int8_t>(io_[0x8C]);
            io_[0x84] = static_cast<u8>(pitch);
            io_[0x85] = static_cast<u8>(pitch >> 8 & 7);
        }
    }
    int l = 0, r = 0;
    if (io_[0x91] & 9) { l = left_ * 32; r = right_ * 32; }
    if (colour_ && io_[0x6A] & 0x80 && io_[0x91] & 8) { l += hyperOut_[0]; r += hyperOut_[1]; }
    mixer_.add(l, r, audio_);
}

void WonderSwan::feed(u8 v) {
    if (!(io_[0x52] & 0x10)) { io_[0x89] = v; return; }
    switch (io_[0x6B] >> 5 & 3) {
        case 0: hyperIn_[hyperSide_] = v; hyperSide_ = !hyperSide_; break;
        case 1: hyperIn_[0] = v; break;
        case 2: hyperIn_[1] = v; break;
        default: hyperIn_[0] = hyperIn_[1] = v; break;
    }
}

void WonderSwan::soundDma() { // 128 cycles
    if (!colour_) return;
    if (io_[0x6A] & 0x80) {
        static const u8 EVERY[8] = {1, 2, 3, 4, 5, 6, 8, 12};
        if (++hyperWait_ >= EVERY[io_[0x6A] >> 4 & 7]) {
            hyperWait_ = 0;
            for (int i = 0; i < 2; i++) hyperOut_[i] = hyper(hyperIn_[i]);
        }
    }
    const u8 how = io_[0x52];
    if (!(how & 0x80)) return;
    static const u8 EVERY[4] = {6, 4, 2, 1};
    if (++dmaWait_ < EVERY[how & 3]) return;
    dmaWait_ = 0;
    if (how & 4) { feed(0); return; }
    feed(read(dmaFrom_));
    dmaFrom_ = (dmaFrom_ + (how & 0x40 ? ~0u : 1)) & 0xFFFFF;
    if (dmaLeft_) dmaLeft_--;
    if (!dmaLeft_) {
        if (how & 8) { dmaFrom_ = dmaFirst_; dmaLeft_ = dmaLength_; }
        else io_[0x52] &= 0x7F;
    }
}

// ------------------------------------------------------------ states

template <class S> void WonderSwan::state(S& s) {
    cpu_.state(s);
    s.block(ram_, sizeof ram_);
    s(io_);
    constexpr bool loading = std::is_same_v<S, StateReader>;
    if (!cart_.empty()) s.block(cart_.data(), cart_.size());
    s.block(owner_.data(), owner_.size());
    s(bank_); s(cycle_); s(line_); s(owed_); s(over_); s(asked_); s(held_); s(lastKeys_); s(hTimer_); s(vTimer_); s(sprites_); s(spriteCount_); s(sending_); s(sendFull_);
    s(phase_); s(place_); s(noise_); s(sweep_); s(left_); s(right_); s(dmaFrom_); s(dmaLeft_); s(dmaFirst_); s(dmaLength_); s(dmaWait_); s(hyperWait_); s(hyperIn_); s(hyperOut_); s(hyperSide_);
    mixer_.state(s);
    for (Keeper* k : {&mine_, &theirs_}) { s(k->command); s(k->input); s(k->output); s(k->done); s(k->unlocked); s(k->locked); s(k->busy); }
    s(clockAhead_); s(second_); s(clockAt_); s(clockBusy_); s(clockHow_); s(clockByte_); s(clockStatus_); s(clockRegs_); s(alarm_); s(clockOn_); s(clockReady_); s(minute_);
    if constexpr (loading) {
        const auto within = [&](s64 v, s64 low, s64 high) { s.must(v >= low && v <= high); };
        within(cycle_, 0, LINE_CYCLES - 1);
        within(line_, 0, 255);
        within(owed_, 0, 1 << 20);
        within(over_, 0, 1 << 20);
        within(spriteCount_, 0, 128);
        within(sending_, 0, 3200);
        for (int p : phase_) within(p, 0, 2048);
        for (u8 p : place_) within(p, 0, 31);
        within(sweep_, 0, 1 << 24);
        within(left_, 0, 1 << 12); within(right_, 0, 1 << 12);
        within(dmaFrom_, 0, 0xFFFFF); within(dmaLeft_, 0, 0xFFFFF); within(dmaFirst_, 0, 0xFFFFF); within(dmaLength_, 0, 0xFFFFF);
        within(dmaWait_, 0, 6); within(hyperWait_, 0, 12);
        for (int h : hyperOut_) within(h, -65536, 65535);
        within(second_, 0, CLOCK);
        within(clockAt_, 0, 1000);
        within(clockAhead_, -4000000000, 4000000000);
        for (const Keeper* k : {&mine_, &theirs_}) within(k->busy, -(1 << 20), 1 << 20);
        within(clockBusy_, -(1 << 20), 1 << 20);
        clock_ = now() + clockAhead_; // time has gone by since
    }
}

} // namespace gpem
