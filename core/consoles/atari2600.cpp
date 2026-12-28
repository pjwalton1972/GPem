// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "atari2600.h"
#include "../state.h"
#include <cmath>

namespace gpem {

// ------------------------------------------------------------------ the picture and sound

void Tia::reset() {
    *this = Tia();
    for (u8 i = 0; i < 5; i++) move_[i].how = i;
    for (Voice& v : voice_) v = Voice();
}

// A moving thing's counter goes round once a line, and starts it again each time it gets to certain places
void Tia::step(Moving& m) {
    const bool player = m.how < M0;
    if (player) m.bit = m.shown < 8 && m.part >= 0 && ((m.delay ? m.was : m.on) >> (m.flip ? m.shown : 7 - m.shown) & 1);
    else m.bit = m.drawing && m.part >= 0 && (m.delay ? m.was : m.on) && !m.locked;
    static const u8 WHERE[8] = {0, 1, 2, 3, 4, 0, 6, 0}; // near, middling and far, a bit each
    const u8 more = m.how == BALL ? 0 : WHERE[m.copies];
    if (m.at == 156 || (m.at == 12 && more & 1) || (m.at == 28 && more & 2) || (m.at == 60 && more & 4)) {
        if (player) { m.part = m.divide == 1 ? -5 : -6; m.shown = 0; }
        else { m.part = -4; m.drawing = !m.locked; }
        m.drawing |= player;
    } else if (player) {
        if (m.shown < 8) { if (m.part < 0) m.part++; else if (++m.part % m.divide == 0) m.shown++; }
    } else if (m.drawing && ++m.part >= m.wide) m.drawing = false;
    if (++m.at == 160) m.at = 0;
}

void Tia::field() {
    fieldBits_ = 0;
    for (u32 i = 0; i < 20; i++) if (i < 4 ? field_[0] >> (4 + i) & 1 : i < 12 ? field_[1] >> (11 - i) & 1 : field_[2] >> (i - 12) & 1) fieldBits_ |= 1u << i;
}

void Tia::tick() {
    // What was asked for a moment ago
    if (laters_) {
        u32 n = 0;
        for (u32 i = 0; i < laters_; i++) if (later_[i].left-- == 0) set(later_[i].a, later_[i].v); else later_[n++] = later_[i];
        laters_ = static_cast<u8>(n);
    }
    const u32 from = late_ ? 76 : 68;
    if (moving_ && !(across & 3)) {
        bool any = false;
        for (Moving& m : move_) {
            if (moved_ == m.steps) m.moves = false;
            if (m.moves && across < from) step(m);
            any |= m.moves;
        }
        moved_ = (moved_ + 1) & 15;
        moving_ = any;
    }
    if (across >= 68) {
        const u32 x = across - 68;
        u8 c = 0;
        if (across >= from) {
            const u32 half = x >> 2 >= 20 ? (control_ & 1 ? 39 - (x >> 2) : (x >> 2) - 20) : x >> 2;
            const bool f = fieldBits_ >> half & 1;
            // They're seen, and then step
            for (Moving& m : move_) step(m);
            const bool p0 = move_[P0].bit, p1 = move_[P1].bit, m0 = move_[M0].bit, m1 = move_[M1].bit, b = move_[BALL].bit;
            if (!blank) {
                const u32 on = u32(m0) | u32(m1) << 1 | u32(p0) << 2 | u32(p1) << 3 | u32(b) << 4 | u32(f) << 5;
                if (on & (on - 1)) {
                    static const u8 PAIRS[16][2] = {{0, 2}, {0, 3}, {1, 3}, {1, 2}, {2, 4}, {2, 5}, {3, 4}, {3, 5}, {0, 4}, {0, 5}, {1, 4}, {1, 5}, {6, 6}, {4, 5}, {0, 1}, {2, 3}};
                    for (u32 i = 0; i < 16; i++) if (on >> PAIRS[i][0] & on >> PAIRS[i][1] & 1) met_ |= static_cast<u16>(1 << i);
                }
                const u8 own = control_ & 2 && !(control_ & 4) ? colour_[x < 80 ? 0 : 1] : colour_[2];
                const bool front = control_ & 4;
                if (front && (f || b)) c = f ? own : colour_[2];
                else if (p0 || m0) c = colour_[0];
                else if (p1 || m1) c = colour_[1];
                else if (f) c = own;
                else c = b ? colour_[2] : colour_[3];
            }
        }
        dots_[line][x] = c;
    }
    if (across == 9 || across == 81) for (Voice& v : voice_) first(v);
    if (across == 37 || across == 149) for (Voice& v : voice_) second(v);
    if (++across == LINE) {
        across = 0;
        late_ = false;
        // With no sign of a new picture, the television starts one for itself
        if (++line == MOST) { std::memcpy(seen_, dots_, sizeof seen_); std::memset(dots_, 0, sizeof dots_); lines = MOST; line = 0; done = true; }
    }
}

void Tia::write(u32 a, u8 v) {
    static const u8 DELAY[64] = {0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 2, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 0, 0, 0, 0, 0, 6, 2, 0};
    a &= 63;
    if (DELAY[a] && laters_ < 8) later_[laters_++] = {static_cast<u8>(a), v, static_cast<u8>(DELAY[a] - 1)};
    else set(a, v);
}

void Tia::set(u32 a, u8 v) {
    switch (a) {
        case 0x00:
            if (sync_ && !(v & 2) && line - vsyncAt_ + (line < vsyncAt_ ? MOST : 0) >= 1) { // a new picture
                std::memcpy(seen_, dots_, sizeof seen_);
                std::memset(dots_, 0, sizeof dots_);
                lines = line; line = 0; done = true;
            }
            if (!sync_ && v & 2) vsyncAt_ = line;
            sync_ = v & 2;
            break;
        case 0x01: blank = v & 2; dumps = v & 0x80; latches = v & 0x40; break;
        case 0x02: waits = true; break;
        case 0x03: across = 225; break;
        case 0x04: case 0x05: {
            Moving& p = move_[P0 + a - 4]; Moving& m = move_[M0 + a - 4];
            p.copies = m.copies = v & 7;
            p.divide = (v & 7) == 5 ? 2 : (v & 7) == 7 ? 4 : 1;
            m.wide = static_cast<u8>(1 << (v >> 4 & 3));
            break;
        }
        case 0x06: case 0x07: case 0x08: case 0x09: colour_[a - 6] = v >> 1; break;
        case 0x0A: control_ = v; move_[BALL].wide = static_cast<u8>(1 << (v >> 4 & 3)); break;
        case 0x0B: case 0x0C: move_[a - 0x0B].flip = v & 8; break;
        case 0x0D: case 0x0E: case 0x0F: field_[a - 0x0D] = v; field(); break;
        case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: {
            Moving& m = move_[a - 0x10];
            m.at = static_cast<u8>(placed());
            break;
        }
        case 0x15: case 0x16: voice_[a - 0x15].control = v & 15; break;
        case 0x17: case 0x18: voice_[a - 0x17].pitch = v & 31; break;
        case 0x19: case 0x1A: voice_[a - 0x19].volume = v & 15; break;
        case 0x1B: move_[P0].on = v; move_[P1].was = move_[P1].on; break;
        case 0x1C: move_[P1].on = v; move_[P0].was = move_[P0].on; move_[BALL].was = move_[BALL].on; break;
        case 0x1D: case 0x1E: case 0x1F: move_[M0 + a - 0x1D].on = v & 2; break;
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: move_[a - 0x20].steps = static_cast<u8>((v >> 4) ^ 8); break;
        case 0x25: case 0x26: move_[a - 0x25].delay = v & 1; break;
        case 0x27: move_[BALL].delay = v & 1; break;
        case 0x28: case 0x29: { // a missile that's with its player
            Moving& m = move_[M0 + a - 0x28]; const Moving& p = move_[a - 0x28];
            if (m.locked && !(v & 2)) m.at = static_cast<u8>((p.at + 160 - (p.divide == 1 ? 5 : p.divide == 2 ? 9 : 12)) % 160);
            m.locked = v & 2;
            if (m.locked) m.drawing = false;
            break;
        }
        case 0x2A:
            moving_ = true; moved_ = 0;
            for (Moving& m : move_) m.moves = true;
            if (across < 68 + 0u) late_ = true;
            break;
        case 0x2B: for (Moving& m : move_) m.steps = 8; break;
        case 0x2C: met_ = 0; break;
        default: break;
    }
}

u8 Tia::read(u32 a) const { return a < 8 ? static_cast<u8>((met_ >> (a * 2) & 1) << 6 | (met_ >> (a * 2 + 1) & 1) << 7 | 0) : 0; }

// Two shift registers, that feed themselves and each other in ways that the control picks
void Tia::first(Voice& v) {
    if (v.go) {
        v.bit = v.noise & 1;
        const u32 low = v.control & 3;
        v.hold = low == 2 ? (v.noise & 0x1E) != 2 : low == 3 ? !v.bit : false;
        v.feed = low ? ((v.noise >> 2 ^ v.noise) & 1) || !v.noise : ((v.pulse ^ v.noise) & 1) || !(v.noise || v.pulse != 10) || !(v.control & 12);
    }
    v.go = v.divide == v.pitch;
    v.divide = v.divide == v.pitch || v.divide == 31 ? 0 : static_cast<u8>(v.divide + 1);
}
void Tia::second(Voice& v) {
    if (v.go) {
        bool p = false;
        switch (v.control >> 2) {
            case 0: p = ((v.pulse >> 1 ^ v.pulse) & 1) && v.pulse != 10 && v.control & 3; break;
            case 1: p = !(v.pulse & 8); break;
            case 2: p = !v.bit; break;
            default: p = !(v.pulse & 2 || !(v.pulse & 14)); break;
        }
        v.noise = static_cast<u8>(v.noise >> 1 | (v.feed ? 16 : 0));
        if (!v.hold) v.pulse = static_cast<u8>((~(v.pulse >> 1) & 7) | (p ? 8 : 0));
    }
    v.out = v.pulse & 1 ? v.volume : 0;
}

// Its colours are phases of a wave, 26 degrees or so apart. Europe's go two ways round
static u32 shade(u32 c, bool pal) {
    static const double GREY[8] = {0, .29, .435, .557, .667, .753, .839, .925};
    static const double EURO[16] = {0, 0, 150, 200, 127, 232, 100, 285, 60, 325, 35, 350, 15, 5, 0, 0};
    const u32 hue = c >> 3 & 15;
    const double y = GREY[c & 7];
    const bool plain = pal ? hue < 2 || hue > 13 : !hue;
    const double a = (pal ? EURO[hue] : 180 - 25.7 * (hue - 1.0)) * 3.14159265358979 / 180, k = plain ? 0 : .22;
    const double u = std::cos(a) * k, v = std::sin(a) * k;
    const auto b = [](double d) { return static_cast<u32>(std::lround(std::min(1.0, std::max(0.0, d)) * 255)); };
    const double lift = plain ? 0 : .06 * (1 - y);
    return b(y + lift + 1.14 * v) << 16 | b(y + lift - .395 * u - .581 * v) << 8 | b(y + lift + 2.032 * u);
}

// ------------------------------------------------------------------ the cartridge

static u32 count(const std::vector<u8>& d, std::initializer_list<u8> what) {
    u32 n = 0;
    for (auto at = d.begin(); (at = std::search(at, d.end(), what.begin(), what.end())) != d.end(); ++at) n++;
    return n;
}

static bool sized(size_t n) { return n == 2048 || n == 4096 || n == 6144 || n == 8192 || n == 12288 || n == 16384 || n == 32768 || n == 65536 || (n >= 10240 && n <= 10495); }
bool Atari2600::mine(const std::vector<u8>& d) {
    if (!sized(d.size())) return false;
    // It waits for lines, all the time; and starts at an odd place
    const size_t end = d.size() >= 10240 && d.size() < 12288 ? 8192 : d.size();
    return count(d, {0x85, 0x02}) >= 2 && (d[end - 3] & 0x10) && (count(d, {0x9A}) || count(d, {0xD8}));
}

static std::vector<u8> tidy(std::vector<u8> d) {
    if (d.size() > 0x80000) d.resize(0x80000);
    if (d.size() >= 10240 && d.size() < 10496) { d.resize(10240); return d; }
    size_t n = 4096;
    if (d.size() <= 2048) { d.resize(2048, 0xFF); d.insert(d.end(), d.begin(), d.end()); return d; }
    if (d.size() == 12288) return d;
    while (n < d.size()) n *= 2;
    d.resize(n, 0xFF);
    return d;
}

Atari2600::Board Atari2600::guess() const {
    const std::vector<u8>& d = rom_;
    const auto any = [&](std::initializer_list<std::initializer_list<u8>> all) { return std::any_of(all.begin(), all.end(), [&](auto& w) { return count(d, w) > 0; }); };
    if (d.size() == 10240) return DPC;
    if (d.size() == 4096) return any({{0x9D, 0xFF, 0xF3}, {0x99, 0x00, 0xF4}}) && std::equal(d.begin(), d.begin() + 2048, d.begin() + 2048) ? CV : PLAIN;
    const bool tigervision = count(d, {0x85, 0x3F}) >= 2;
    if (tigervision && count(d, {0x85, 0x3E})) return TV3E;
    if (d.size() == 8192) {
        if (any({{0x8D, 0xE0, 0x1F}, {0x8D, 0xE0, 0x5F}, {0x8D, 0xE9, 0xFF}, {0x0C, 0xE0, 0x1F}, {0xAD, 0xE0, 0x1F}, {0xAD, 0xE9, 0xFF}, {0xAD, 0xED, 0xFF}, {0xAD, 0xF3, 0xBF}})) return E0;
        if (any({{0x8D, 0x40, 0x02}, {0xAD, 0x40, 0x02}, {0xBD, 0x1F, 0x02}})) return UA;
        if (any({{0x20, 0x00, 0xD0, 0xC6, 0xC5}, {0x20, 0xC3, 0xF8, 0xA5, 0x82}, {0xD0, 0xFB, 0x20, 0x73, 0xFE}, {0x20, 0x00, 0xF0, 0x84, 0xD6}})) return FE;
        return tigervision ? TV3F : F8;
    }
    if (d.size() == 12288) return FA;
    if (d.size() == 16384) return any({{0xAD, 0xE2, 0xFF}, {0xAD, 0xE5, 0xFF}, {0xAD, 0xE5, 0x1F}, {0xAD, 0xE7, 0x1F}, {0x0C, 0xE7, 0x1F}, {0x8D, 0xE7, 0xFF}, {0x8D, 0xE7, 0x1F}}) ? E7 : tigervision ? TV3F : F6;
    if (tigervision && d.size() > 0x8000) return TV3F;
    if (d.size() == 0x8000) return F4;
    if (d.size() == 0x10000) return any({{0x0C, 0xE0, 0xFF}, {0xAD, 0xE0, 0xFF}, {0x0C, 0xE0, 0x1F}, {0xAD, 0xE0, 0x1F}}) ? EF : F0;
    return TV3F;
}

Atari2600::Atari2600(std::vector<u8> rom) : Console(320, 228, tidy(std::move(rom))) {
    board_ = guess();
    if (board_ == F8 || board_ == F6 || board_ == F4 || board_ == EF) {
        // Where that memory goes there's nothing in the file: the same 128 bytes twice, in every part
        extra_ = true;
        for (size_t p = 0; p < rom_.size(); p += 0x1000) extra_ &= std::equal(rom_.begin() + static_cast<long>(p), rom_.begin() + static_cast<long>(p) + 128, rom_.begin() + static_cast<long>(p) + 128);
    }
    // Paddles, if it reads them and not the joystick's button
    const auto reads = [&](u8 from) { for (u8 op : {0xA5, 0x24, 0xA6, 0xA4, 0xB5}) for (u8 a : {from, static_cast<u8>(from + 0x30)}) if (count(rom_, {op, a}) && (op != 0xB5 || from == 8)) return true; return false; };
    paddles_ = reads(8) && !reads(0x0C);
    reset();
}

void Atari2600::reset() {
    tia_.reset();
    std::memset(ram_, 0, sizeof ram_);
    std::memset(more_, 0, sizeof more_);
    std::memset(port_, 0, sizeof port_);
    std::memset(bank_, 0, sizeof bank_);
    const u8 last = static_cast<u8>(rom_.size() / 0x1000 - 1);
    if (board_ == F8 || board_ == F6 || board_ == F4 || board_ == FA) bank_[0] = last;
    if (board_ == DPC) bank_[0] = 1;
    if (board_ == E0) { bank_[0] = 4; bank_[1] = 5; bank_[2] = 6; }
    dpc_ = {};
    dpc_.random = 1;
    on_ = 0; count_ = 0; every_ = left_ = 1024; past_ = flag_ = false;
    held_ = 0; since_ = 0; next_ = false; pressed_[0] = pressed_[1] = false;
    for (int& t : turned_) t = 190;
    clock_ = frames_ = 0; long_ = 0;
    mixer_ = Mixer(speed() / 8);
    cpu_ = M6502(this);
    cpu_.reset();
}

bool Atari2600::hot(u32 a) {
    const auto pick = [&](u32 first, u32 n) { if (a >= first && a < first + n) { bank_[0] = static_cast<u8>(a - first); return true; } return false; };
    switch (board_) {
        case F8: case DPC: return pick(0xFF8, 2);
        case F6: return pick(0xFF6, 4);
        case F4: return pick(0xFF4, 8);
        case FA: return pick(0xFF8, 3);
        case EF: return pick(0xFE0, 16);
        case F0: if (a == 0xFF0) { bank_[0] = (bank_[0] + 1) & 15; return true; } return false;
        case E0: if (a >= 0xFE0 && a < 0xFF8) { bank_[(a - 0xFE0) >> 3] = a & 7; return true; } return false;
        case E7: if (a >= 0xFE0 && a < 0xFE8) bank_[0] = a & 7; else if (a >= 0xFE8 && a < 0xFEC) bank_[1] = a & 3; else return false; return true;
        default: return false;
    }
}

u8 Atari2600::cart(u32 a) {
    a &= 0xFFF;
    if (board_ == DPC && a < 0x80) return dpcRead(a);
    hot(a);
    if (extra_ && a < 0x100) { if (a < 0x80) more_[a] = on_; return more_[a & 0x7F]; }
    const size_t n = rom_.size();
    switch (board_) {
        case CV: return a < 0x400 ? more_[a] : a < 0x800 ? on_ : rom_[a];
        case FA: if (a < 0x200) return more_[a & 0xFF]; return rom_[bank_[0] * 0x1000u + a];
        case E0: return rom_[(a >= 0xC00 ? 7u : bank_[a >> 10]) * 0x400 + (a & 0x3FF)];
        case E7:
            if (a < 0x800) return bank_[0] == 7 ? (a & 0x400 ? more_[0x400 + (a & 0x3FF)] : on_) : rom_[bank_[0] * 0x800u + a];
            if (a >= 0x800 && a < 0xA00) return a & 0x100 ? more_[bank_[1] * 0x100u + (a & 0xFF)] : on_;
            return rom_[n - 0x800 + (a & 0x7FF)];
        case TV3F: case TV3E:
            if (a >= 0x800) return rom_[n - 0x800 + (a & 0x7FF)];
            if (bank_[1]) return a < 0x400 ? more_[(bank_[0] & 31) * 0x400u + a] : on_;
            return rom_[(bank_[0] | bank_[2] << 8) * 0x800u % n + a];
        default: return rom_[(bank_[0] * 0x1000u + a) % n];
    }
}

void Atari2600::poke(u32 a, u8 v) {
    a &= 0xFFF;
    if (board_ == DPC && a < 0x80) { dpcWrite(a, v); return; }
    if (hot(a)) return;
    if (extra_ && a < 0x80) more_[a] = v;
    else if (board_ == CV && a >= 0x400 && a < 0x800) more_[a & 0x3FF] = v;
    else if (board_ == FA && a < 0x100) more_[a] = v;
    else if (board_ == E7 && a < 0x400 && bank_[0] == 7) more_[0x400 + a] = v;
    else if (board_ == E7 && a >= 0x800 && a < 0x900) more_[bank_[1] * 0x100u + (a & 0xFF)] = v;
    else if (board_ == TV3E && bank_[1] && a >= 0x400 && a < 0x800) more_[(bank_[0] & 31) * 0x400u + (a & 0x3FF)] = v;
}

// The chip in Pitfall II: it hands out what's to be drawn, in order, and plays three notes
u8 Atari2600::dpcRead(u32 a) {
    auto& c = dpc_;
    const u32 i = a & 7, what = a >> 3 & 7;
    if (a >= 0x40) return 0;
    c.random = static_cast<u8>(c.random << 1 | (~(c.random >> 7 ^ c.random >> 5 ^ c.random >> 4 ^ c.random >> 3) & 1));
    const u8 low = static_cast<u8>(c.count[i]);
    if (low == c.top[i]) c.flag[i] = 0xFF; else if (low == c.bottom[i]) c.flag[i] = 0;
    u8 v = 0;
    const u8 data = rom_[0x2000 + (2047 - (c.count[i] & 2047))];
    if (what == 0) {
        static const u8 LEVEL[8] = {0, 4, 5, 9, 6, 10, 11, 15};
        if (i < 4) return c.random;
        u32 on = 0;
        for (u32 k = 0; k < 3; k++) if (c.music[k] && c.flag[5 + k]) on |= 1u << k;
        return LEVEL[on];
    }
    if (what == 1) v = data;
    else if (what == 2) v = data & c.flag[i];
    else if (what == 3) v = static_cast<u8>((data << 4 | data >> 4) & c.flag[i]);
    else if (what == 4) { for (u32 k = 0; k < 8; k++) v |= static_cast<u8>((data >> k & 1) << (7 - k)); v &= c.flag[i]; }
    else if (what == 5) v = static_cast<u8>((data >> 1) & c.flag[i]);
    else if (what == 6) v = static_cast<u8>((data << 1) & c.flag[i]);
    else v = c.flag[i];
    if (i < 5 || !c.music[i - 5]) c.count[i] = (c.count[i] - 1) & 2047;
    return v;
}
void Atari2600::dpcWrite(u32 a, u8 v) {
    auto& c = dpc_;
    if (a < 0x40) return;
    const u32 i = a & 7;
    switch (a >> 3 & 7) {
        case 0: c.top[i] = v; c.flag[i] = 0; break;
        case 1: c.bottom[i] = v; break;
        case 2: c.count[i] = static_cast<u16>((c.count[i] & 0x700) | (i >= 5 && c.music[i - 5] ? c.top[i] : v)); break;
        case 3: c.count[i] = static_cast<u16>((c.count[i] & 0xFF) | (v & 7) << 8); if (i >= 5) c.music[i - 5] = v & 0x10; break;
        case 6: c.random = 1; break;
        default: break;
    }
}
void Atari2600::dpcTick() {
    auto& c = dpc_;
    if ((c.part += 20000) < 1193182) return;
    c.part -= 1193182;
    for (u32 i = 5; i < 8; i++) if (c.music[i - 5]) {
        u8 low = static_cast<u8>(c.count[i]);
        low = low ? static_cast<u8>(low - 1) : c.top[i];
        if (!low) low = c.top[i];
        if (low == c.top[i]) c.flag[i] = 0xFF; else if (low == c.bottom[i]) c.flag[i] = 0;
        c.count[i] = static_cast<u16>((c.count[i] & 0x700) | low);
    }
}

// ------------------------------------------------------------------ the rest of it

void Atari2600::pass() {
    for (int i = 0; i < 3; i++) tia_.tick();
    if (!(++clock_ & 7)) { int v; tia_.sound(v); mixer_.add(v, v, audio_); }
    if (!--left_) {
        if (!count_) { past_ = flag_ = true; }
        count_--;
        left_ = past_ ? 1 : every_;
    }
    if (tia_.dumps) since_ = 0; else if (since_ < 1u << 20) since_++;
    if (board_ == DPC) dpcTick();
    if (tia_.done) { tia_.done = false; show(); }
}

void Atari2600::show() {
    if (tia_.lines < 100) return;
    long_ = tia_.lines > 285 ? std::min(8u, long_ + 1) : long_ ? long_ - 1 : 0;
    if (long_ > 5) pal_ = true; else if (!long_) pal_ = false;
    const int tall = pal_ ? 268 : 228;
    if (tall != height_) { height_ = tall; frame_.assign(320 * static_cast<size_t>(tall), 0); mixer_ = Mixer(speed() / 8); }
    static const std::vector<u32> COLOURS = [] { std::vector<u32> c(256); for (u32 i = 0; i < 256; i++) c[i] = shade(i & 127, i > 127); return c; }();
    const u32 from = pal_ ? 25 : 19;
    for (u32 y = 0, at = 0; y < static_cast<u32>(tall); y++) {
        const u8* const row = from + y < Tia::MOST ? tia_.row(from + y) : tia_.row(0);
        for (u32 x = 0; x < 160; x++, at += 2) frame_[at] = frame_[at + 1] = COLOURS[(row[x] & 127) | (pal_ ? 128 : 0)];
    }
}

u8 Atari2600::timer(bool flag) {
    if (flag) return flag_ ? 0x80 : 0;
    flag_ = false;
    if (past_ && left_ == 1) { past_ = false; left_ = every_; const u8 v = count_; return v; }
    return count_;
}

// How long they take to charge says where they're turned to
u8 Atari2600::paddle(u32 i) const {
    if (!paddles_) return 0x80;
    return !tia_.dumps && since_ >= static_cast<u32>(turned_[i]) * 76 ? 0x80 : 0;
}

uint8_t Atari2600::read(uint16_t a) {
    if (tia_.waits) { while (tia_.across >= 3) pass(); tia_.waits = false; }
    pass();
    u8 v = on_;
    if (a & 0x1000) v = cart(a);
    else if (!(a & 0x80)) {
        const u32 r = a & 15;
        if (r < 8) v = static_cast<u8>(tia_.read(r) | (on_ & 0x3F));
        else if (r < 12) v = static_cast<u8>(paddle(r - 8) | (on_ & 0x7F));
        else if (r < 14) v = static_cast<u8>((pressed_[r - 12] ? 0 : 0x80) | (on_ & 0x7F));
    } else if (!(a & 0x200)) v = ram_[a & 0x7F];
    else if (a & 4) v = timer(a & 1);
    else if (!(a & 1)) {
        if (a & 2) { // the console's own switches
            v = static_cast<u8>(0x3F | (switches_ & 3) << 6);
            if (buttons_ & START) v &= 0xFE;
            if (buttons_ & SELECT) v &= 0xFD;
            v = static_cast<u8>((v & ~port_[3]) | (port_[2] & port_[3]));
        } else {
            v = 0xFF;
            if (paddles_) {
                if (buttons_ & (A | B)) v &= 0x7F;
                if (two_ && buttons2_ & (A | B)) v &= 0xBF;
            } else {
                static const u32 way[4] = {RIGHT, LEFT, DOWN, UP};
                for (int i = 0; i < 4; i++) { if (buttons_ & way[i]) v &= static_cast<u8>(~(0x80 >> i)); if (two_ && buttons2_ & way[i]) v &= static_cast<u8>(~(8 >> i)); }
            }
            v = static_cast<u8>(v & (port_[0] | ~port_[1]));
        }
    } else v = port_[(a & 2) | 1];
    on_ = v;
    if (board_ == FE) { if (next_) { bank_[0] = v & 0x20 ? 0 : 1; next_ = false; } if ((a & 0x1FFF) == 0x1FE) next_ = true; }
    if (board_ == UA && (a & 0x1260) == 0x220) bank_[0] = 0; else if (board_ == UA && (a & 0x1260) == 0x240) bank_[0] = 1;
    return v;
}

void Atari2600::write(uint16_t a, uint8_t v) {
    pass();
    on_ = v;
    if (a & 0x1000) { poke(a, v); return; }
    if (board_ == FE) { if (next_) { bank_[0] = v & 0x20 ? 0 : 1; next_ = false; } if ((a & 0x1FFF) == 0x1FE) next_ = true; }
    if (board_ == UA && (a & 0x1260) == 0x220) bank_[0] = 0; else if (board_ == UA && (a & 0x1260) == 0x240) bank_[0] = 1;
    if (!(a & 0x80)) {
        if ((board_ == TV3F || board_ == TV3E) && (a & 0x3F) == 0x3F) { bank_[0] = v; bank_[1] = 0; }
        if (board_ == TV3E && (a & 0x3F) == 0x3E) { bank_[0] = v; bank_[1] = 1; }
        tia_.write(a, v);
    } else if (!(a & 0x200)) ram_[a & 0x7F] = v;
    else if (a & 4) {
        if (a & 0x10) {
            static const u32 EVERY[4] = {1, 8, 64, 1024};
            count_ = v; every_ = EVERY[a & 3]; left_ = 1; past_ = flag_ = false;
        }
    } else port_[a & 3] = v;
}

void Atari2600::runFrame() {
    const u32 fresh = buttons_ & ~held_;
    held_ = buttons_;
    if (fresh & L) switches_ ^= 1;
    if (fresh & R) switches_ ^= 2;
    if (fresh & X) paddles_ = !paddles_;
    for (u32 i = 0; i < 2; i++) {
        const u32 b = i ? (two_ ? buttons2_ : 0) : buttons_;
        const bool fire = b & (A | B) && !paddles_;
        pressed_[i] = tia_.latches ? pressed_[i] || fire : fire;
        // Turned, faster the longer it's held
        const int by = b & UP || b & DOWN ? 2 : 6;
        if (b & LEFT) turned_[i] = std::min(380, turned_[i] + by);
        if (b & RIGHT) turned_[i] = std::max(2, turned_[i] - by);
    }
    const u64 end = ++frames_ * speed() / 60;
    if (clock_ > end + 100000 || clock_ + 100000 < end) frames_ = clock_ * 60 / speed(); // it's just found which kind it is
    const u64 to = frames_ * speed() / 60;
    while (clock_ < to) { if (cpu_.jammed) pass(); else cpu_.step(); }
}

template <class S> void Atari2600::state(S& s) {
    cpu_.state(s); tia_.state(s);
    s(pal_);
    mixer_.state(s);
    s(paddles_); s(ram_); s.block(more_, sizeof more_); s(bank_); s(on_); s(port_); s(count_); s(every_); s(left_); s(past_); s(flag_); s(switches_); s(held_);
    s(turned_); s(since_); s(pressed_[0]); s(pressed_[1]); s(next_);
    s(dpc_.top); s(dpc_.bottom); s(dpc_.flag); s(dpc_.count); for (bool& m : dpc_.music) s(m); s(dpc_.random); s(dpc_.part);
    s(clock_); s(frames_); s(long_);
}
void Atari2600::save(StateWriter& s) { state(s); tia_.picture(s); }
void Atari2600::load(StateReader& s) {
    const bool was = pal_;
    state(s);
    if (pal_ != was) mixer_ = Mixer(speed() / 8); // which starts from nothing
    tia_.picture(s);
    s.must(every_ && every_ <= 1024 && left_ && left_ <= 1024 && clock_ < u64(1) << 45 && frames_ < u64(1) << 40);
    for (int& t : turned_) t = std::min(380, std::max(2, t));
    const u32 parts = static_cast<u32>(board_ == E0 ? 8 : board_ == E7 ? 8 : rom_.size() / 0x1000);
    if (board_ == FA) bank_[0] %= 3;
    if (board_ == DPC) bank_[0] &= 1;
    if (board_ == E0) for (u8& b : bank_) b &= 7;
    if (board_ == E7) { bank_[0] &= 7; bank_[1] &= 3; }
    (void)parts;
    const int tall = pal_ ? 268 : 228;
    if (tall != height_) { height_ = tall; frame_.assign(320 * static_cast<size_t>(tall), 0); }
}

} // namespace gpem
