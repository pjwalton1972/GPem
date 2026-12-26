// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pokemonmini.h"
#include "../state.h"
#include "pmbios.h"
#include <ctime>

namespace gpem {

namespace {
// Where each interrupt is in its registers: which of four, and which bit; and its group's priority, by how far along three
struct Source { u8 reg, bit, group; };
constexpr Source SOURCE[32] = {
    {0, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 7, 6}, {0, 6, 6}, {0, 5, 4}, {0, 4, 4}, {0, 3, 2}, {0, 2, 2}, {0, 1, 0}, {0, 0, 0},
    {1, 5, 14}, {1, 4, 14}, {1, 3, 14}, {1, 2, 14}, {3, 7, 16}, {3, 6, 16}, {3, 5, 16}, {3, 4, 16}, {1, 1, 12}, {1, 0, 12},
    {2, 7, 10}, {2, 6, 10}, {2, 5, 10}, {2, 4, 10}, {2, 3, 10}, {2, 2, 10}, {2, 1, 10}, {2, 0, 10}, {3, 2, 8}, {3, 1, 8}, {3, 0, 8},
};
constexpr u8 USED[4] = {0xFF, 0x3F, 0xFF, 0xF7};
constexpr int MAP_WIDE[4] = {12, 16, 24, 24}, MAP_HIGH[4] = {16, 12, 8, 16};
constexpr u8 EVERY[8] = {3, 6, 9, 12, 2, 4, 6, 8}; // it draws one picture of so many
constexpr int SCALE[8] = {1, 3, 5, 6, 7, 8, 10, 12};  // as powers of two
enum : u8 { STOPPED, CHOOSING, HIGH_HALF, LOW_HALF, WRITING, READING };
constexpr size_t TIME_AT = 0x1FF6;
}

PokemonMini::PokemonMini(std::vector<u8> file) : Console(WIDE, HIGH, file), eeprom_(0x2000, 0xFF) {
    size_t n = 0x10000;
    while (n < file.size() && n < 0x200000) n *= 2;
    file.resize(n, 0xFF);
    rom_ = std::move(file);
    mask_ = static_cast<u32>(n - 1);
    reset();
}

void PokemonMini::reset() {
    std::memset(ram_, 0xFF, sizeof ram_);
    std::memset(io_, 0, sizeof io_);
    // As if it's been on before, so that it keeps the time
    io_[0] = 0x7F; io_[1] = 0x20; io_[2] = 0x5E; io_[8] = 1; io_[0x10] = 8;
    io_[0x50] = 0xFF; io_[0x54] = io_[0x55] = 1; io_[0x60] = 0x32; io_[0x61] = 0x64; io_[0x81] = 7;
    bus_ = 0;
    priority_[0] = 0; priority_[1] = 0x30; priority_[2] = 2;
    for (int i = 0; i < 4; i++) enabled_[i] = asked_[i] = 0;
    enabled_[1] = 2;
    owed_ = slow_ = 0; stalled_ = 0;
    for (Timer& t : timer_) t = Timer();
    fast_ = crystal_ = 0; hz256_ = 0; seconds_ = part_ = 0;
    line_ = 1; across_ = 0; turn_ = 0; at_[0] = at_[1] = 0;
    std::memset(lcd_, 0, sizeof lcd_);
    std::memset(seen_, 0, sizeof seen_);
    page_ = column_ = latch_ = first_ = 0; contrast_ = 0x1F;
    contrastNext_ = backwards_ = upsideDown_ = allOn_ = inverse_ = on_ = holding_ = shook_ = shaking_ = false;
    data_ = clock_ = reply_ = true; mode_ = STOPPED; shift_ = 0; bit_ = 0; address_ = 0;
    keys_ = 0;
    cpu_.reset(2);
    setTime();
    refresh();
}

// Games keep the date that the clock was set in their memory, and add on the seconds since
void PokemonMini::setTime() {
    const std::time_t t = std::time(nullptr);
    std::tm n{};
#ifdef _WIN32
    localtime_s(&n, &t);
#else
    localtime_r(&t, &n);
#endif
    const int v[6] = {n.tm_year % 100, n.tm_mon + 1, n.tm_mday, n.tm_hour, n.tm_min, std::min(n.tm_sec, 59)};
    int sum = 0;
    for (size_t i = 0; i < 3; i++) eeprom_[TIME_AT + i] = 0;
    for (size_t i = 0; i < 6; i++) { eeprom_[TIME_AT + 3 + i] = static_cast<u8>(v[i]); sum += v[i]; }
    eeprom_[TIME_AT + 9] = static_cast<u8>(sum);
}
std::vector<u8> PokemonMini::memory() const {
    for (size_t i = 0; i < TIME_AT; i++) if (eeprom_[i] != 0xFF) return eeprom_;
    return {}; // the time alone isn't worth keeping
}
void PokemonMini::setMemory(const std::vector<u8>& d) {
    std::copy_n(d.begin(), static_cast<std::ptrdiff_t>(std::min(d.size(), eeprom_.size())), eeprom_.begin());
    setTime();
}

// ------------------------------------------------------------ memory

uint8_t PokemonMini::read(uint32_t a) {
    if (a >= 0x2100) return bus_ = rom_[a & mask_];
    if (a < 0x1000) return bus_ = PM_BIOS[a];
    if (a < 0x2000) return bus_ = ram_[a & 0xFFF];
    return bus_ = port(a & 0xFF);
}
void PokemonMini::write(uint32_t a, uint8_t v) {
    bus_ = v;
    if (a >= 0x1000 && a < 0x2000) ram_[a & 0xFFF] = v;
    else if (a >= 0x2000 && a < 0x2100) setPort(a & 0xFF, v);
}

u8 PokemonMini::port(u32 a) {
    if (a >= 0x30 && a < 0x50 && (a < 0x40 || a >= 0x48)) {
        const Timer& t = timer_[a >= 0x48 ? 2 : (a >> 3) & 1];
        const u16 v = (a & 7) < 4 ? t.preset : (a & 7) < 6 ? t.pivot : t.count;
        return (a & 7) < 2 ? t.flags[a & 1] : static_cast<u8>(a & 1 ? v >> 8 : v);
    }
    switch (a) {
        case 0x09: case 0x0A: case 0x0B: return static_cast<u8>(seconds_ >> (a - 9) * 8);
        case 0x20: case 0x21: case 0x22: return priority_[a - 0x20];
        case 0x23: case 0x24: case 0x25: case 0x26: return enabled_[a - 0x23];
        case 0x27: case 0x28: case 0x29: case 0x2A: return asked_[a - 0x27];
        case 0x41: return static_cast<u8>(hz256_ >> 7);
        case 0x52: return static_cast<u8>(~keys_);
        case 0x61: { // what it drives, and what the memory for saving does
            const u8 in = static_cast<u8>((clock_ ? 8 : 0) | (data_ ? 4 : 0));
            return static_cast<u8>((io_[0x61] & io_[0x60]) | (in & ~io_[0x60]));
        }
        case 0x81: return static_cast<u8>((io_[a] & 0x0F) | turn_ << 4);
        case 0x8A: return static_cast<u8>(line_);
        case 0xFE: contrastNext_ = false; return static_cast<u8>(0x40 | (on_ ? 0x20 : 0));
        case 0xFF: { // a step behind, so the first after choosing where is to be ignored
            contrastNext_ = false;
            const u8 v = latch_;
            latch_ = lcd_[page_][backwards_ ? 131 - column_ : column_];
            if (!holding_ && column_ < 131) column_++;
            return v;
        }
        case 0x00: case 0x01: case 0x02: case 0x08: case 0x10: case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x40:
        case 0x44: case 0x45: case 0x46: case 0x47: case 0x50: case 0x51: case 0x53: case 0x54: case 0x55: case 0x60: case 0x62: case 0x70: case 0x71:
        case 0x80: case 0x82: case 0x83: case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89: return io_[a];
        default: return bus_;
    }
}

void PokemonMini::setPort(u32 a, u8 v) {
    if (a >= 0x30 && a < 0x50 && (a < 0x40 || a >= 0x48)) {
        Timer& t = timer_[a >= 0x48 ? 2 : (a >> 3) & 1];
        const auto half = [&](u16& x) { x = static_cast<u16>(a & 1 ? (x & 0xFF) | v << 8 : (x & 0xFF00) | v); };
        if ((a & 7) >= 6) return;
        if ((a & 7) >= 4) half(t.pivot);
        else if ((a & 7) >= 2) half(t.preset);
        else { // bit 1 loads it
            t.flags[a & 1] = v & (a & 1 ? 0x0D : 0x8D);
            if (v & 2) {
                if (!(a & 1)) t.count = t.flags[0] & 0x80 ? t.preset : static_cast<u16>((t.count & 0xFF00) | (t.preset & 0xFF));
                else if (!(t.flags[0] & 0x80)) t.count = static_cast<u16>((t.count & 0xFF) | (t.preset & 0xFF00));
            }
        }
        return;
    }
    switch (a) {
        case 0x08: io_[a] = v & 1; if (v & 2) seconds_ = part_ = 0; break;
        case 0x10: io_[a] = v & 0x1F; break;
        case 0x20: case 0x21: priority_[a - 0x20] = v; break;
        case 0x22: priority_[2] = v & 3; break;
        case 0x23: case 0x24: case 0x25: case 0x26: enabled_[a - 0x23] = v & USED[a - 0x23]; break;
        case 0x27: case 0x28: case 0x29: case 0x2A: asked_[a - 0x27] &= static_cast<u8>(~v); break;
        case 0x40: io_[a] = v & 1; if (v & 2) hz256_ = 0; break;
        case 0x44: io_[a] = v & 0xF7; break;
        case 0x45: case 0x47: io_[a] = v & 0x0F; break;
        case 0x51: io_[a] = v & 3; break;
        case 0x53: break;
        case 0x54: io_[a] = v & 0x77; break;
        case 0x55: case 0x70: case 0x71: io_[a] = v & 7; break;
        case 0x60: case 0x61: io_[a] = v; lines(); break;
        case 0x62: io_[a] = v & 0xF0; break;
        case 0x80: io_[a] = v & 0x3F; break;
        case 0x81: if ((io_[a] ^ v) & 0x0E) turn_ = 0; io_[a] = v & 0x0F; break;
        case 0x82: io_[a] = v & 0xF8; break;
        case 0x84: case 0x89: io_[a] = v & 0x1F; break;
        case 0x85: case 0x86: { // it doesn't look past the end of the map
            io_[a] = v &= 0x7F;
            const int size = io_[0x80] >> 4 & 3, most = a == 0x85 ? MAP_HIGH[size] * 8 - HIGH : MAP_WIDE[size] * 8 - WIDE;
            if (v <= most) at_[a & 1] = v; // 1 is down
            break;
        }
        case 0x87: io_[a] = v & 0xC0; break;
        case 0x00: case 0x01: case 0x02: case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x46: case 0x50: case 0x83: case 0x88: io_[a] = v; break;
        case 0xFE: lcdCommand(v); break;
        case 0xFF: lcdWrite(v); break;
        default: break;
    }
}

// ------------------------------------------------------------ interrupts and time

void PokemonMini::ask(int which) { asked_[SOURCE[which].reg] |= static_cast<u8>(1 << SOURCE[which].bit); }

bool PokemonMini::take() {
    if (!((asked_[0] & enabled_[0]) | (asked_[1] & enabled_[1]) | (asked_[2] & enabled_[2]) | (asked_[3] & enabled_[3])) || !cpu_.ready()) return false;
    const u32 levels = static_cast<u32>(priority_[0] | priority_[1] << 8 | priority_[2] << 16);
    int best = 0, level = cpu_.mask();
    for (int i = 3; i < 32; i++) {
        const Source& s = SOURCE[i];
        if (const int p = static_cast<int>(levels >> s.group & 3); p > level && (asked_[s.reg] & enabled_[s.reg]) >> s.bit & 1) { best = i; level = p; }
    }
    if (!best) return false;
    cpu_.interrupt(best, level);
    return true;
}

void PokemonMini::runFrame() {
    // The buttons: A B C, up, down, left, right and power, each of which can interrupt
    static constexpr u32 KEY[8] = {A, B, R, UP, DOWN, LEFT, RIGHT, START};
    u16 now = 0;
    for (int i = 0; i < 8; i++) if (buttons_ & KEY[i]) now |= static_cast<u16>(1 << i);
    if (buttons_ & L) now |= 0x100;
    for (int i = 0; i < 8; i++) {
        const int bit = 1 << i;
        const bool falls = io_[0x50] & bit; // when it's pressed, or let go of
        if ((now ^ keys_) & bit && bool(now & bit) == falls) ask(KEYS - i);
    }
    if (now & ~keys_ & 0x100) ask(SHAKE);
    keys_ = now;
    shaking_ = io_[0x60] & io_[0x61] & 0x10;

    owed_ += 1000000;
    int left = static_cast<int>(owed_ / 60) + stalled_;
    owed_ %= 60;
    while (left > 0) {
        // The picture chip has the memory to itself while it draws
        const bool drawing = io_[0x80] & 8 && turn_ >= EVERY[io_[0x81] >> 1 & 7] - 1 && line_ >= (io_[0x80] & 6 ? 0x18 : 0x39);
        int n = drawing ? 1 : take() ? 8 : cpu_.halted ? 1 : cpu_.step();
        left -= n;
        while (n--) tick();
    }
    stalled_ = left;
    shook_ = shaking_;
    refresh();
}

void PokemonMini::tick() {
    const u32 was = fast_;
    fast_ += 4;
    if (io_[0x19] & 0x20) for (int i = 0; i < 3; i++) if (io_[0x18 + i * 2] & 0x88) { clockTimer(i, false, was); clockTimer(i, false, was + 2); }
    if ((slow_ += 32768) >= 1000000) {
        slow_ -= 1000000;
        crystal_++;
        if (io_[0x19] & 0x10) for (int i = 0; i < 3; i++) clockTimer(i, true, crystal_);
        if (io_[0x40] & 1) {
            hz256_ = (hz256_ + 1) & 0x7FFF;
            if (!(hz256_ & 0x03FF)) ask(HZ32);
            if (!(hz256_ & 0x0FFF)) ask(HZ8);
            if (!(hz256_ & 0x3FFF)) ask(HZ2);
            if (!hz256_) ask(HZ1);
        }
        if (io_[8] & 1 && ++part_ == 32768) { part_ = 0; seconds_ = (seconds_ + 1) & 0xFFFFFF; }
    }
    if (++across_ == 214) { across_ = 0; picture(); }
    // The buzzer is timer 3 against its pivot
    int v = 0;
    if (const int loud = io_[0x71] & 3; loud && !(io_[0x70] & 3)) v = (loud == 3 ? 8000 : 4000) * (timer_[2].count < timer_[2].pivot ? 1 : -1);
    mixer_.add(v, v, audio_);
}

// One of the clock's ticks: half a 2 MHz period, or one of 32768 Hz
void PokemonMini::clockTimer(int i, bool crystal, u32 now) {
    static constexpr u8 RATES[3] = {0x18, 0x1A, 0x1C};
    const u8 rate = io_[RATES[i]], from = io_[RATES[i] + 1];
    const bool wide = timer_[i].flags[0] & 0x80;
    for (int half = 0; half < (wide ? 1 : 2); half++) {
        const u8 r = half ? rate >> 4 : rate & 15;
        if (!(r & 8) || !(timer_[i].flags[half] & 4) || bool(from >> half & 1) != crystal) continue;
        const u32 every = 1u << (crystal ? r & 7 : SCALE[r & 7]);
        if (!(now & (every - 1))) count(i, wide ? 2 : half);
    }
}

void PokemonMini::count(int i, int half) { // the lower, the upper, or both as one
    static constexpr int UPPER[3] = {TIMER1, TIMER2, TIMER3};
    Timer& t = timer_[i];
    const int low = half == 1 ? 8 : 0, all = half == 2 ? 0xFFFF : 0xFF;
    int n = t.count >> low & all;
    const int preset = t.preset >> low & all, pivot = t.pivot >> low & all;
    if (n) n--;
    else {
        n = preset;
        if (half) ask(UPPER[i]); else if (i < 2) ask(UPPER[i] + 1);
    }
    t.count = static_cast<u16>((t.count & ~(all << low)) | n << low);
    if (i == 2 && half != 0 && n == pivot) ask(PIVOT);
}

// ------------------------------------------------------------ picture

void PokemonMini::picture() { // one of 65 steps, 72 times a second
    const u8 mode = io_[0x80];
    const bool mine = turn_ >= EVERY[io_[0x81] >> 1 & 7] - 1;
    line_++;
    if (mine && line_ == 0x18 && mode & 8 && mode & 6) draw();
    if (mine && line_ == 0x39 && mode & 8) {
        for (int p = 0; p < 8; p++) std::memcpy(lcd_[p], ram_ + p * WIDE, WIDE);
        ask(COPIED);
    }
    if (line_ < 0x42) return;
    line_ = 1;
    if (mine) { turn_ = 0; ask(DRAWN); } else turn_++;
    for (int y = 0; y < HIGH; y++) { // the LCD takes a while to change, which games use to make greys
        const int r = (y + first_) & 63, row = upsideDown_ ? 63 - r : r;
        for (int x = 0; x < WIDE; x++) {
            const bool dark = on_ && ((lcd_[row >> 3][x] >> (row & 7) & 1) != inverse_ || allOn_);
            u8& s = seen_[y * WIDE + x];
            s = static_cast<u8>((s << 1 | (dark ? 1 : 0)) & 15);
        }
    }
}

void PokemonMini::draw() {
    const u8 mode = io_[0x80];
    u64 column[WIDE]; // bit 0 at the top
    const auto base = [&](int at) { return static_cast<u32>(io_[at] | io_[at + 1] << 8 | io_[at + 2] << 16); };
    const auto get = [&](u32 a) { return a >= 0x2100 ? rom_[a & mask_] : a < 0x1000 ? PM_BIOS[a] : a < 0x2000 ? ram_[a & 0xFFF] : u8(0); };
    if (mode & 2) {
        const u32 tiles = base(0x82);
        const int wide = MAP_WIDE[mode >> 4 & 3], sx = at_[0], sy = at_[1];
        for (int x = 0; x < WIDE; x++) {
            u64 c = 0;
            const int mx = x + sx;
            for (int row = 0; row < 9; row++) {
                const u32 tile = ram_[(0x360 + ((sy >> 3) + row) * wide + (mx >> 3)) & 0xFFF];
                const u64 v = get(tiles + tile * 8 + static_cast<u32>(mx & 7));
                const int y = row * 8 - (sy & 7);
                if (y < HIGH) c |= y < 0 ? v >> -y : v << y;
            }
            column[x] = mode & 1 ? ~c : c;
        }
    } else for (int x = 0; x < WIDE; x++) { column[x] = 0; for (int p = 0; p < 8; p++) column[x] |= static_cast<u64>(ram_[p * WIDE + x]) << p * 8; }
    if (mode & 4) for (int i = 23; i >= 0; i--) { // the first is on top
        const u8* const s = ram_ + 0x300 + i * 4;
        if (!(s[3] & 8)) continue;
        const int left = (s[0] & 0x7F) - 16, top = (s[1] & 0x7F) - 16;
        if (top >= HIGH) continue;
        for (int x = 0; x < 16; x++) {
            if (left + x < 0 || left + x >= WIDE) continue;
            const int from = s[3] & 1 ? 15 - x : x;
            const u32 a = base(0x87) + s[2] * 64u + static_cast<u32>((from >> 3) * 32 + (from & 7));
            u32 keep = static_cast<u32>(get(a) | get(a + 8) << 8), ink = static_cast<u32>(get(a + 16) | get(a + 24) << 8);
            if (s[3] & 2) { u32 k = 0, n = 0; for (int b = 0; b < 16; b++) { k |= (keep >> b & 1) << (15 - b); n |= (ink >> b & 1) << (15 - b); } keep = k; ink = n; }
            if (s[3] & 4) ink ^= 0xFFFF;
            const u64 there = ~keep & 0xFFFF, put = ink & there;
            u64& c = column[left + x];
            c = top < 0 ? (c & ~(there >> -top)) | put >> -top : (c & ~(there << top)) | put << top;
        }
    }
    for (int x = 0; x < WIDE; x++) for (int p = 0; p < 8; p++) ram_[p * WIDE + x] = static_cast<u8>(column[x] >> p * 8);
}

void PokemonMini::refresh() {
    // Contrast is usually in the middle: less, and what's dark fades; more, and what's light darkens
    const int c = contrast_, dark = std::min(256, c * 256 / 31), light = std::max(0, c - 32) * 160 / 31;
    u32 shade[5];
    for (int i = 0; i < 5; i++) {
        const int d = light + (dark - light) * i / 4;
        const auto mix = [&](int from, int to) { return static_cast<u32>(from + (to - from) * d / 256); };
        shade[i] = mix(0xB6, 0x16) << 16 | mix(0xC4, 0x1E) << 8 | mix(0xAC, 0x1A);
    }
    for (size_t i = 0; i < frame_.size(); i++) { const u8 s = seen_[i]; frame_[i] = shade[(s & 1) + (s >> 1 & 1) + (s >> 2 & 1) + (s >> 3)]; }
}

void PokemonMini::lcdCommand(u8 v) {
    if (contrastNext_) { contrastNext_ = false; contrast_ = v & 0x3F; return; }
    if (v < 0x20) {
        if (holding_) return;
        column_ = static_cast<u8>(v < 0x10 ? (column_ & 0xF0) | v : (column_ & 0x0F) | v << 4);
        if (column_ > 131) column_ = 131;
    }
    else if (v >= 0x40 && v < 0x80) first_ = v & 0x3F;
    else if (v == 0x81) contrastNext_ = true;
    else if ((v & 0xFE) == 0xA0) backwards_ = v & 1;
    else if ((v & 0xFE) == 0xA4) allOn_ = v & 1;
    else if ((v & 0xFE) == 0xA6) inverse_ = v & 1;
    else if ((v & 0xFE) == 0xAE) on_ = v & 1;
    else if ((v & 0xF0) == 0xB0) page_ = static_cast<u8>(std::min(v & 15, 8));
    else if ((v & 0xF0) == 0xC0) upsideDown_ = v & 8;
    else if (v == 0xE0) holding_ = true;
    else if (v == 0xEE) holding_ = false;
    else if (v == 0xE2) { first_ = page_ = column_ = 0; contrast_ = 0x20; backwards_ = upsideDown_ = holding_ = false; }
}
void PokemonMini::lcdWrite(u8 v) {
    if (contrastNext_) { contrastNext_ = false; contrast_ = v & 0x3F; return; }
    lcd_[page_][backwards_ ? 131 - column_ : column_] = page_ == 8 ? v & 1 : v;
    if (column_ < 131) column_++;
}

// ------------------------------------------------------------ the EEPROM that it saves in, on two wires

void PokemonMini::lines() {
    const u8 out = io_[0x60], v = io_[0x61];
    if (out & v & 0x10) shaking_ = true;
    const bool drives = !(out & 4) || v & 4, clock = !(out & 8) || v & 8; // they float up
    const bool data = drives && reply_; // and either can pull it down
    if (clock && clock_ && data != data_) { // starts and stops
        mode_ = data ? STOPPED : CHOOSING;
        bit_ = 0;
        reply_ = true;
    } else if (clock && !clock_ && mode_ != STOPPED) { // it takes a bit as the clock goes up
        if (bit_ < 8) shift_ = static_cast<u8>(shift_ << 1 | (data ? 1 : 0));
        else if (mode_ == READING && data) mode_ = STOPPED; // that was the last wanted
        bit_++;
    } else if (!clock && clock_ && mode_ != STOPPED) { // and gives one as it goes down
        reply_ = true;
        if (bit_ == 8) { // the ninth says that it heard
            if (mode_ == READING) address_ = (address_ + 1) & 0x1FFF;
            else {
                reply_ = false;
                switch (mode_) {
                    case CHOOSING: if ((shift_ & 0xFE) == 0xA0) mode_ = shift_ & 1 ? READING : HIGH_HALF; else { mode_ = STOPPED; reply_ = true; } break;
                    case HIGH_HALF: address_ = static_cast<u16>(shift_ << 8 & 0x1F00); mode_ = LOW_HALF; break;
                    case LOW_HALF: address_ |= shift_; mode_ = WRITING; break;
                    default: eeprom_[address_] = shift_; address_ = static_cast<u16>((address_ & 0x1FE0) | ((address_ + 1) & 0x1F)); break; // round and round 32
                }
            }
        } else if (bit_ >= 9) bit_ = 0;
        if (mode_ == READING && bit_ < 8) reply_ = eeprom_[address_] >> (7 - bit_) & 1;
    }
    data_ = drives && reply_;
    clock_ = clock;
}

// ------------------------------------------------------------ states

template <class S> void PokemonMini::state(S& s) {
    cpu_.state(s);
    s.block(ram_, sizeof ram_);
    s(io_); s(bus_); s(priority_); s(enabled_); s(asked_); s(owed_); s(slow_); s(stalled_);
    for (Timer& t : timer_) { s(t.flags); s(t.preset); s(t.pivot); s(t.count); }
    s(fast_); s(crystal_); s(hz256_); s(seconds_); s(part_); s(line_); s(across_); s(turn_); s(at_);
    s.block(&lcd_[0][0], sizeof lcd_);
    s.block(seen_, sizeof seen_);
    s(page_); s(column_); s(latch_); s(contrast_); s(first_); s(contrastNext_); s(backwards_); s(upsideDown_); s(allOn_); s(inverse_); s(on_); s(holding_);
    s.block(eeprom_.data(), eeprom_.size());
    s(shook_); s(shaking_); s(data_); s(clock_); s(reply_); s(mode_); s(shift_); s(bit_); s(address_); s(keys_);
    mixer_.state(s);
    if constexpr (std::is_same_v<S, StateReader>) {
        const auto within = [&](s64 v, s64 low, s64 high) { s.must(v >= low && v <= high); };
        within(owed_, 0, 59); within(slow_, 0, 999999); within(stalled_, -32, 0); within(hz256_, 0, 0x7FFF); within(part_, 0, 32767);
        within(line_, 1, 0x41); within(across_, 0, 213); within(turn_, 0, 15); within(at_[0], 0, 96); within(at_[1], 0, 64);
        within(page_, 0, 8); within(column_, 0, 131); within(contrast_, 0, 63); within(first_, 0, 63);
        within(mode_, 0, READING); within(bit_, 0, 9); within(address_, 0, 0x1FFF);
        for (u8 v : seen_) within(v, 0, 15);
    }
}

} // namespace gpem
