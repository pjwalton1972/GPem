// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gba.h"
#include "../state.h"
#include <cmath>
#include <ctime>

namespace gpem {

#include "gba_bios.inc"

static const u8* ownBios() {
    static const std::vector<u8> b = [] { std::vector<u8> d(0x4000); std::memcpy(d.data(), GBA_BIOS, sizeof GBA_BIOS); return d; }();
    return b.data();
}

bool Gba::mine(const std::vector<u8>& d) {
    if (d.size() < 0xC0 || d[0xB2] != 0x96 || d[3] != 0xEA) return false;
    u32 sum = 0x19;
    for (u32 i = 0xA0; i <= 0xBD; i++) sum += d[i];
    return !(sum & 0xFF);
}

static std::vector<u8> tidy(std::vector<u8> d) {
    if (d.size() > 0x2000000) d.resize(0x2000000);
    d.resize((d.size() + 3) & ~size_t(3));
    if (d.size() < 0x200) d.resize(0x200);
    return d;
}

Gba::Gba(std::vector<u8> rom) : Console(240, 160, tidy(std::move(rom))) {
    // Nintendo's own libraries say what they are
    const auto any = [&](const char* w) { const size_t n = std::strlen(w); for (size_t i = 0; i + n <= rom_.size(); i += 4) if (!std::memcmp(&rom_[i], w, n)) return true; return false; };
    keeps_ = any("EEPROM_V") ? EEPROM : any("FLASH1M_V") ? FLASH128 : any("FLASH_V") || any("FLASH512_V") ? FLASH64 : any("SRAM_V") || any("SRAM_F_V") ? SRAM : NOTHING;
    if (keeps_ == NOTHING && !any("NINTENDO")) keeps_ = SRAM; // homebrew seldom says
    hasClock_ = any("SIIRTC_V");
    std::memset(kept_, 0xFF, sizeof kept_);
    psg_.advance = psg_.colour = true;
    useBios(givenBios(NAME));
    reset();
}

void Gba::useBios(bool theirs) {
    const std::vector<u8>* const own = theirs ? givenBios(NAME) : nullptr;
    theirs_ = own;
    bios_ = own ? own->data() : ownBios();
}

void Gba::reset() {
    std::memset(work_, 0, sizeof work_); std::memset(fast_, 0, sizeof fast_); std::memset(palette_, 0, sizeof palette_);
    std::memset(video_, 0, sizeof video_); std::memset(oam_, 0, sizeof oam_); std::memset(io_, 0, sizeof io_);
    for (Timer& t : timer_) t = Timer();
    for (Dma& d : dma_) d = Dma();
    for (Queue& q : queue_) q = Queue();
    owed_ = latch_ = depth_ = 0; said_ = 0xE129F000;
    halted_ = dark_ = false;
    clock_ = frames_ = line_ = heard_ = 0; next_ = DRAWN;
    y_ = 0; phase_ = 0;
    std::memset(at_, 0, sizeof at_);
    credit_ = ready_ = where_ = 0;
    flash_ = half_ = 0; names_ = erases_ = writes_ = picks_ = false;
    bits_ = bitsIn_ = bitsOut_ = cell_ = 0; word_ = 0;
    pins_ = ways_ = shows_ = step_ = count_ = byte_ = order_ = 0; status_ = 0x40;
    std::memset(answer_, 0, sizeof answer_);
    psg_.reset();
    io_[0] = 0x80;
    io_[0x10] = io_[0x13] = io_[0x18] = io_[0x1B] = 0x100;
    io_[0x44] = 0x200;
    io_[0x98] = 0xFFFF; // no one's at the other end of the cable
    waits();
    cpu_.reset();
    if (theirs_) return;
    cpu_.setStack(Arm7::IRQ, 0x03007FA0);
    cpu_.setStack(Arm7::SVC, 0x03007FE0);
    cpu_.setCpsr(Arm7::SYS);
    cpu_.r[13] = 0x03007F00;
    io_[0x180] = 1;
    cpu_.jump(0x08000000, false);
    said_ = 0xE129F000;
}

// ------------------------------------------------------------------ memory

void Gba::waits() {
    static const u32 FIRST[4] = {4, 3, 2, 8};
    const u32 w = io_[0x102];
    for (u32 i = 0; i < 16; i++) for (u32 k = 0; k < 2; k++) cost_[0][i][k] = cost_[1][i][k] = 1;
    for (u32 k = 0; k < 2; k++) { cost_[0][2][k] = 3; cost_[1][2][k] = 6; cost_[1][5][k] = cost_[1][6][k] = 2; }
    const u32 n[3] = {FIRST[w >> 2 & 3], FIRST[w >> 5 & 3], FIRST[w >> 8 & 3]}, s[3] = {w & 0x10 ? 1u : 2u, w & 0x80 ? 1u : 4u, w & 0x400 ? 1u : 8u};
    for (u32 i = 0; i < 6; i++) {
        const u32 a = 1 + n[i / 2], b = 1 + s[i / 2];
        cost_[0][8 + i][0] = a; cost_[0][8 + i][1] = b; cost_[1][8 + i][0] = a + b; cost_[1][8 + i][1] = b * 2;
    }
    for (u32 i = 14; i < 16; i++) for (u32 k = 0; k < 2; k++) cost_[0][i][k] = cost_[1][i][k] = 1 + FIRST[w & 3];
    ahead_ = w & 0x4000;
    pace_ = ahead_ ? 1 + s[0] : ~0u;
    ready_ = credit_ = 0;
}

u32 Gba::cost(u32 a, u32 bytes, bool next) const {
    const u32 r = a >> 24;
    if (r > 15) return 1;
    if (r >= 8 && r < 14 && !(a & 0x1FFFF)) next = false;
    return cost_[bytes == 4][r][next];
}

void Gba::prefetch() {
    while (credit_ >= pace_ && ready_ < 8) { credit_ -= pace_; ready_++; }
    if (ready_ == 8) credit_ = 0;
}

u32 Gba::fetch(u32 a, bool thumb, bool next) {
    const u32 bytes = thumb ? 2 : 4, r = a >> 24;
    if (r >= 8 && r < 14) {
        u32 c;
        if (ahead_) {
            const u32 k = bytes / 2;
            if (next && a == where_) {
                if (ready_ >= k) { ready_ -= k; c = 1; }
                else { const u32 left = (k - ready_) * pace_; c = left > credit_ ? left - credit_ : 1; ready_ = 0; credit_ = 0; clock_ += c; where_ = a + bytes; goto got; }
            } else { c = cost(a, bytes, next); ready_ = credit_ = 0; clock_ += c; where_ = a + bytes; goto got; }
            where_ = a + bytes;
            spend(c);
        } else clock_ += cost(a, bytes, next);
    got:
        const u32 o = a & 0x1FFFFFF;
        if (o + bytes <= rom_.size()) { if (thumb) { u16 v; std::memcpy(&v, &rom_[o], 2); return v; } u32 v; std::memcpy(&v, &rom_[o], 4); return v; }
        return thumb ? (o >> 1 & 0xFFFF) : (o >> 1 & 0xFFFE) | ((o >> 1 & 0xFFFE) + 1) << 16;
    }
    spend(cost(a, bytes, next));
    if (r == 3) { const u32 o = a & 0x7FFF & ~(bytes - 1); if (thumb) { u16 v; std::memcpy(&v, &fast_[o], 2); return v; } u32 v; std::memcpy(&v, &fast_[o], 4); return v; }
    if (r == 0 && a < 0x4000) { u32 v; std::memcpy(&v, bios_ + (a & 0x3FFC), 4); said_ = theirs_ ? v : a <= 0x34 ? 0xE25EF004 : a < 0x40 ? 0xE55EC002 : 0xE3A02004; return thumb ? v >> (a & 2) * 8 & 0xFFFF : v; }
    return look(a, bytes);
}

u32 Gba::nobody(u32) const { const u32 v = cpu_.ahead(); return cpu_.thumb() ? v | v << 16 : v; }

static u32 screen(u32 a) { a &= 0x1FFFF; return a >= 0x18000 ? a - 0x8000 : a; }

u32 Gba::look(u32 a, u32 bytes) {
    const u32 b = a & ~(bytes - 1), turn = (b & 3) * 8;
    const auto from = [&](const u8* m, u32 o) { u32 v = 0; std::memcpy(&v, m + o, bytes); return v; };
    switch (a >> 24) {
        case 0:
            if (a >= 0x4000) return nobody(a) >> turn;
            return cpu_.r[15] < 0x4000 ? from(bios_, b) : said_ >> turn;
        case 2: return from(work_, b & 0x3FFFF);
        case 3: return from(fast_, b & 0x7FFF);
        case 4: {
            if (bytes == 4) { const u32 v = in(b); return v | u32(in(b + 2)) << 16; }
            const u32 v = in(b & ~1u);
            return bytes == 1 ? v >> (b & 1) * 8 & 0xFF : v;
        }
        case 5: return from(palette_, b & 0x3FF);
        case 6: return (io_[0] & 7) > 2 && (b & 0x1C000) == 0x18000 ? 0 : from(video_, screen(b));
        case 7: return from(oam_, b & 0x3FF);
        case 8: case 9: case 10: case 11: case 12: case 13: {
            const u32 o = b & 0x1FFFFFF;
            if (keeps_ == EEPROM && (a >> 24) == 13 && (rom_.size() <= 0x1000000 || o >= 0x1FFFF00)) return eepromOut();
            if (hasClock_ && o >= 0xC4 && o < 0xCA && shows_ & 1) return o < 0xC6 ? pins_ : o < 0xC8 ? ways_ : shows_;
            if (o + bytes <= rom_.size()) return from(rom_.data(), o);
            if (bytes == 4) return (o >> 1 & 0xFFFF) | ((o >> 1) + 1) << 16;
            return bytes == 2 ? o >> 1 & 0xFFFF : (o >> 1) >> (o & 1) * 8 & 0xFF;
        }
        case 14: case 15: return kept(a) * (bytes == 4 ? 0x01010101u : bytes == 2 ? 0x101u : 1u);
        default: return nobody(a) >> turn;
    }
}

void Gba::put(u32 a, u32 v, u32 bytes) {
    const u32 b = a & ~(bytes - 1);
    switch (a >> 24) {
        case 2: std::memcpy(work_ + (b & 0x3FFFF), &v, bytes); break;
        case 3: std::memcpy(fast_ + (b & 0x7FFF), &v, bytes); break;
        case 4:
            if (bytes == 4) { out(b, static_cast<u16>(v), 0xFFFF); out(b + 2, static_cast<u16>(v >> 16), 0xFFFF); }
            else if (bytes == 2) out(b, static_cast<u16>(v), 0xFFFF);
            else out(b & ~1u, static_cast<u16>((v & 0xFF) * 0x101), b & 1 ? 0xFF00 : 0xFF);
            break;
        // There, a byte's put twice; but not where the sprites are
        case 5: if (bytes == 1) { palette_[b & 0x3FE] = palette_[(b & 0x3FE) + 1] = static_cast<u8>(v); } else std::memcpy(palette_ + (b & 0x3FF), &v, bytes); break;
        case 6: {
            if ((io_[0] & 7) > 2 && (b & 0x1C000) == 0x18000) break; // with a bitmap, that part's not seen again
            const u32 o = screen(b);
            if (bytes > 1) { std::memcpy(video_ + o, &v, bytes); break; }
            if (o < ((io_[0] & 7) > 2 ? 0x14000u : 0x10000u)) video_[o & ~1u] = video_[o | 1] = static_cast<u8>(v);
            break;
        }
        case 7: if (bytes > 1) std::memcpy(oam_ + (b & 0x3FF), &v, bytes); break;
        case 8: case 9: case 10: case 11: case 12: case 13: {
            const u32 o = b & 0x1FFFFFF;
            if (keeps_ == EEPROM && (a >> 24) == 13) { eepromIn(v & 1, 0); break; }
            if (!hasClock_ || o < 0xC4 || o >= 0xCA) break;
            if (o < 0xC6) { pins_ = static_cast<u8>((pins_ & ~ways_) | (v & ways_ & 7)); clockPins(); } else if (o < 0xC8) ways_ = v & 15; else shows_ = v & 1;
            break;
        }
        case 14: case 15: keep(a, static_cast<u8>(v >> (a & (bytes - 1)) * 8)); break;
        default: break;
    }
}

u32 Gba::load(u32 a, u32 bytes, bool next) {
    const u32 r = a >> 24;
    if (r >= 8 && r < 14) { clock_ += cost(a, bytes, next); ready_ = credit_ = 0; } else spend(cost(a, bytes, next));
    return look(a, bytes);
}
void Gba::store(u32 a, u32 v, u32 bytes, bool next) {
    const u32 r = a >> 24;
    if (r >= 8 && r < 14) { clock_ += cost(a, bytes, next); ready_ = credit_ = 0; } else spend(cost(a, bytes, next));
    put(a, v, bytes);
}

// ------------------------------------------------------------------ the registers

static u32 voiceAt(u32 a) { // where the Game Boy had each of them, or 0
    static const u8 AT[0x28] = {0x10, 0, 0x11, 0x12, 0x13, 0x14, 0, 0, 0x16, 0x17, 0, 0, 0x18, 0x19, 0, 0, 0x1A, 0, 0x1B, 0x1C, 0x1D, 0x1E, 0, 0, 0x20, 0x21, 0, 0, 0x22, 0x23, 0, 0, 0x24, 0x25, 0, 0, 0x26, 0, 0, 0};
    return a < 0x60 ? 0 : a < 0x88 ? AT[a - 0x60] : 0;
}

u16 Gba::in(u32 a) {
    a &= 0xFFFFFF;
    if (a >= 0x400) return static_cast<u16>(nobody(a) >> (a & 2) * 8);
    if (a >= 0x60 && a < 0xA0) {
        sound(clock_);
        if (a >= 0x90) return static_cast<u16>(psg_.read(0x30 + (a & 15)) | psg_.read(0x31 + (a & 15)) << 8);
        if (a == 0x82) return io_[0x41] & 0x770F;
        if (a == 0x88) return io_[0x44];
        // What can't be seen comes back as noughts here, where the Game Boy had ones
        static const u16 SEEN[0x14] = {0x7F, 0xFFC0, 0x4000, 0, 0xFFC0, 0, 0x4000, 0, 0xE0, 0xE000, 0x4000, 0, 0xFF00, 0, 0x40FF, 0, 0xFF77, 0, 0x8F, 0};
        const u32 i = (a - 0x60) / 2;
        if (i >= 0x14) return 0;
        const u32 lo = voiceAt(a), hi = voiceAt(a + 1);
        return static_cast<u16>(((lo ? psg_.read(lo) : 0) | (hi ? psg_.read(hi) : 0) << 8) & SEEN[i]);
    }
    if (a >= 0x100 && a < 0x110) return a & 2 ? io_[a / 2] : now((a - 0x100) / 4);
    static const auto readable = [](u32 r) -> u32 {
        if (r < 0x10) return 0xFFFF;
        if (r < 0x48) return 0;
        if (r == 0x48 || r == 0x4A) return 0x3F3F;
        if (r == 0x50) return 0x3FFF;
        if (r == 0x52) return 0x1F1F;
        if (r < 0x60) return 0;
        if (r >= 0xB0 && r < 0xE0) { const u32 k = (r - 0xB0) % 12; return k == 10 ? (r == 0xDE ? 0xFFE0 : 0xF7E0) : k == 8 ? 0x10000 : 0; }
        if (r >= 0xE0 && r < 0x100) return 0;
        return 0xFFFF;
    };
    const u32 m = readable(a);
    if (m == 0x10000) return 0;
    if (!m) return static_cast<u16>(nobody(a) >> (a & 2) * 8);
    if (a == 0x130) { u32 k = 0; static const u32 ORDER[10] = {A, B, SELECT, START, RIGHT, LEFT, UP, DOWN, R, L}; for (u32 i = 0; i < 10; i++) if (buttons_ & ORDER[i]) k |= 1u << i; return static_cast<u16>(~k & 0x3FF); }
    if ((a >= 0x136 && a < 0x140) || (a >= 0x142 && a < 0x150) || a == 0x15A || a == 0x206 || a == 0x20A || (a > 0x20A && a < 0x300) || a > 0x300) return a == 0x136 || a == 0x142 || a == 0x15A || a == 0x206 || a == 0x20A || a == 0x302 ? 0 : static_cast<u16>(nobody(a) >> (a & 2) * 8);
    return static_cast<u16>(io_[a / 2] & m);
}

void Gba::soundOut(u32 a, u8 v) {
    if (a >= 0x90) { psg_.write(0x30 + (a & 15), v); return; }
    if (const u32 r = voiceAt(a)) psg_.write(r, v);
}

void Gba::out(u32 a, u16 v, u16 mask) {
    a &= 0xFFFFFF;
    if (a >= 0x400) return;
    u16& r = io_[a / 2];
    const u16 was = r, now = static_cast<u16>((was & ~mask) | (v & mask));
    if (a >= 0x60 && a < 0xA8) {
        sound(clock_);
        if (a >= 0xA0) { // samples
            Queue& q = queue_[a >= 0xA4];
            for (u32 i = 0; i < 2; i++) if (mask >> i * 8 & 0xFF) { if (q.n < 32) { q.d[(q.at + q.n) & 31] = static_cast<int8_t>(v >> i * 8); q.n++; } else { q.at = (q.at + 1) & 31; q.d[(q.at + 31) & 31] = static_cast<int8_t>(v >> i * 8); } }
            return;
        }
        if (a == 0x82) { r = now; if (now & 0x800) { queue_[0].n = 0; queue_[0].now = 0; } if (now & 0x8000) { queue_[1].n = 0; queue_[1].now = 0; } r &= 0x77FF; return; }
        if (a == 0x88) { r = now; return; }
        for (u32 i = 0; i < 2; i++) if (mask >> i * 8 & 0xFF) soundOut(a + i, static_cast<u8>(v >> i * 8));
        return;
    }
    switch (a) {
        case 0x00: r = static_cast<u16>((now & ~8) | (was & 8)); return;
        case 0x04: r = static_cast<u16>((now & 0xFF38) | (was & 7)); return;
        case 0x06: return;
        case 0x08: case 0x0A: r = now & 0xDFFF; return;
        case 0x28: case 0x2A: case 0x2C: case 0x2E: case 0x38: case 0x3A: case 0x3C: case 0x3E: {
            r = now;
            const u32 i = a & 0x3C, k = (a >= 0x38 ? 2 : 0) + (a >> 2 & 1);
            at_[k] = static_cast<s32>((io_[i / 2] | u32(io_[i / 2 + 1]) << 16) << 4) >> 4;
            return;
        }
        case 0x100: case 0x104: case 0x108: case 0x10C: timer_[(a - 0x100) / 4].start = static_cast<u16>((timer_[(a - 0x100) / 4].start & ~mask) | (v & mask)); return;
        case 0x102: case 0x106: case 0x10A: case 0x10E: r = now & (a == 0x102 ? 0xC3 : 0xC7); timerOut((a - 0x100) / 4, r); return;
        case 0xBA: case 0xC6: case 0xD2: case 0xDE:
            r = now;
            if (!(was & 0x8000) && now & 0x8000) begin((a - 0xBA) / 12);
            else if (!(now & 0x8000)) { dma_[(a - 0xBA) / 12].on = false; owed_ &= ~(1u << (a - 0xBA) / 12); }
            return;
        case 0x128: // with nobody there, what's sent goes, and nothing comes
            r = now;
            if (now & 0x80 && (now & 0x3000) != 0x3000) { if ((now & 0x3000) == 0x2000 || now & 1) { r &= 0xFF7F; if ((now & 0x3000) == 0x2000) { io_[0x90] = io_[0x91] = io_[0x92] = io_[0x93] = 0xFFFF; } if (now & 0x4000) ask(7); } }
            return;
        case 0x130: return;
        case 0x132: r = now; keys(); return;
        case 0x202: r = static_cast<u16>(was & ~(v & mask)); return;
        case 0x204: r = now & 0x5FFF; waits(); return;
        case 0x208: r = now & 1; return;
        case 0x300:
            if (mask & 0xFF) r = static_cast<u16>(r | (v & 1));
            if (mask & 0xFF00) { if (v & 0x8000) { /* it sleeps, till a key: near enough to waiting */ } halted_ = true; }
            return;
        default: r = now; return;
    }
}

void Gba::keys() {
    const u32 how = io_[0x99];
    if (!(how & 0x4000)) return;
    const u32 held = ~u32(in(0x130)) & 0x3FF, want = how & 0x3FF;
    if (how & 0x8000 ? want && (held & want) == want : held & want) ask(12);
}

// ------------------------------------------------------------------ timers

static const u32 SLOWER[4] = {0, 6, 8, 10};
u16 Gba::now(u32 i) const {
    const Timer& t = timer_[i];
    if (!(t.how & 0x80) || (i && t.how & 4)) return t.count;
    return static_cast<u16>(t.count + (clock_ > t.since ? (clock_ - t.since) >> SLOWER[t.how & 3] : 0));
}
u64 Gba::due(u32 i) const {
    const Timer& t = timer_[i];
    if (!(t.how & 0x80) || (i && t.how & 4)) return ~u64(0);
    return t.since + (u64(0x10000 - t.count) << SLOWER[t.how & 3]);
}
void Gba::timerOut(u32 i, u16 how) {
    Timer& t = timer_[i];
    const bool was = t.how & 0x80;
    if (was) { const u32 s = SLOWER[t.how & 3]; if (i && t.how & 4) {} else { t.count = now(i); t.since = clock_ - ((clock_ - t.since) & ((1u << s) - 1)); } }
    t.how = how;
    if (!was && how & 0x80) { t.count = t.start; t.since = clock_ + 2; }
    plan();
}
void Gba::over(u32 i, u64 when) {
    Timer& t = timer_[i];
    t.count = t.start;
    t.since = when;
    if (t.how & 0x40) ask(3 + i);
    if (i < 2) for (u32 q = 0; q < 2; q++) if ((io_[0x41] >> (q ? 14 : 10) & 1) == i) {
        sound(when);
        Queue& u = queue_[q];
        if (u.n) { u.now = u.d[u.at]; u.at = (u.at + 1) & 31; u.n--; }
        if (u.n <= 16) feed(q);
    }
    if (i < 3 && timer_[i + 1].how & 4 && timer_[i + 1].how & 0x80 && ++timer_[i + 1].count == 0) over(i + 1, when);
}

// ------------------------------------------------------------------ DMA

void Gba::begin(u32 i) {
    Dma& d = dma_[i];
    const u32 b = 0x58 + i * 6;
    d.from = (io_[b] | u32(io_[b + 1]) << 16) & (i ? 0x0FFFFFFF : 0x07FFFFFF);
    d.to = (io_[b + 2] | u32(io_[b + 3]) << 16) & (i == 3 ? 0x0FFFFFFF : 0x07FFFFFF);
    d.count = io_[b + 4] & (i == 3 ? 0xFFFF : 0x3FFF);
    if (!d.count) d.count = i == 3 ? 0x10000 : 0x4000;
    d.on = true;
    if (!(io_[b + 5] >> 12 & 3)) owed_ |= 1u << i;
}
void Gba::want(u32 when) { for (u32 i = 0; i < 4; i++) if (dma_[i].on && (io_[0x5D + i * 6] >> 12 & 3) == when) owed_ |= 1u << i; }
void Gba::feed(u32 which) {
    for (u32 i = 1; i < 3; i++) if (dma_[i].on && (io_[0x5D + i * 6] >> 12 & 3) == 3 && dma_[i].to == (which ? 0x040000A4u : 0x040000A0u)) owed_ |= 1u << i;
}

void Gba::move(u32 i) {
    Dma& d = dma_[i];
    const u32 b = 0x58 + i * 6, how = io_[b + 5], when = how >> 12 & 3;
    const bool queue = when == 3 && (i == 1 || i == 2);
    const u32 bytes = how & 0x400 || queue ? 4 : 2, count = queue ? 4 : d.count;
    const auto by = [&](u32 k) { return k == 1 ? 0 - bytes : k == 2 ? 0u : bytes; };
    const u32 fromBy = d.from >= 0x08000000 && d.from < 0x0E000000 ? bytes : by(how >> 7 & 3), toBy = queue ? 0 : by(how >> 5 & 3);
    if (keeps_ == EEPROM && d.to >> 24 == 13) eepromIn(2, count);
    if (keeps_ == EEPROM && d.from >> 24 == 13 && !wide_) wide_ = 6;
    owed_ &= ~(1u << i);
    idle(2);
    depth_++;
    for (u32 n = 0; n < count; n++) {
        if (d.from >= 0x02000000) { const u32 v = load(d.from, bytes, n); latch_ = bytes == 2 ? (v & 0xFFFF) * 0x10001u : v; }
        store(d.to, bytes == 2 ? latch_ >> (d.to & 2) * 8 : latch_, bytes, n);
        d.from += fromBy;
        d.to += toBy;
        if (clock_ >= next_) events();
        // One that matters more goes first
        for (u32 k = 0; k < i; k++) if (owed_ >> k & 1) move(k);
        if (!d.on) break;
    }
    depth_--;
    if (how & 0x4000) ask(8 + i);
    if (how & 0x200 && when) {
        d.count = io_[b + 4] & (i == 3 ? 0xFFFF : 0x3FFF);
        if (!d.count) d.count = i == 3 ? 0x10000 : 0x4000;
        if ((how >> 5 & 3) == 3) d.to = (io_[b + 2] | u32(io_[b + 3]) << 16) & (i == 3 ? 0x0FFFFFFF : 0x07FFFFFF);
    } else { d.on = false; io_[b + 5] &= 0x7FFF; }
}

// ------------------------------------------------------------------ time

void Gba::plan() {
    next_ = line_ + (phase_ == 0 ? DRAWN : phase_ == 1 ? SEEN : LINE);
    for (u32 i = 0; i < 4; i++) next_ = std::min(next_, due(i));
}

void Gba::events() {
    for (u32 guard = 0; clock_ >= next_ && guard < 100000; guard++) {
        for (u32 i = 0; i < 4; i++) if (due(i) == next_) over(i, next_);
        if (const u64 edge = line_ + (phase_ == 0 ? DRAWN : phase_ == 1 ? SEEN : LINE); edge == next_) {
            u16& status = io_[2];
            if (phase_ == 0) {
                phase_ = 1;
                if (y_ < 160) { draw(y_); want(2); }
                if (dma_[3].on && (io_[0x6F] >> 12 & 3) == 3 && y_ >= 2 && y_ < 162) { owed_ |= 8; if (y_ == 161) io_[0x6F] &= 0xFDFF; }
            } else if (phase_ == 1) {
                phase_ = 2;
                status |= 2;
                if (status & 0x10) ask(1);
            } else {
                phase_ = 0;
                line_ += LINE;
                status &= 0xFFFD;
                if (++y_ == 228) y_ = 0;
                io_[3] = static_cast<u16>(y_);
                if (y_ == 160) { status |= 1; if (status & 8) ask(0); want(1); for (u32 k = 0; k < 4; k++) { const u32 r = (k > 1 ? 0x1C : 0x14) + (k & 1) * 2; at_[k] = static_cast<s32>((io_[r] | u32(io_[r + 1]) << 16) << 4) >> 4; } }
                if (y_ == 227) status &= 0xFFFE;
                if (y_ == status >> 8) { if (!(status & 4) && status & 0x20) ask(2); status |= 4; } else status &= 0xFFFB;
            }
        }
        plan();
    }
}

void Gba::sound(u64 to) {
    const u32 mix = io_[0x41];
    for (; heard_ + 16 <= to; heard_ += 16) {
        if (!(heard_ & 32767)) psg_.slow();
        int side[2] = {};
        if (psg_.on()) {
            psg_.tick();
            const u32 vol = psg_.read(0x24), where = psg_.read(0x25);
            for (int v = 0; v < 4; v++) { const int l = psg_.one(v); if (where >> (4 + v) & 1) side[0] += l; if (where >> v & 1) side[1] += l; }
            static const int PART[4] = {1, 2, 4, 0};
            side[0] = side[0] * static_cast<int>((vol >> 4 & 7) + 1) * PART[mix & 3] / 4;
            side[1] = side[1] * static_cast<int>((vol & 7) + 1) * PART[mix & 3] / 4;
            for (u32 q = 0; q < 2; q++) { const int s = queue_[q].now * (mix >> (2 + q) & 1 ? 4 : 2); if (mix >> (9 + q * 4) & 1) side[0] += s; if (mix >> (8 + q * 4) & 1) side[1] += s; }
        }
        const int bias = io_[0x44] & 0x3FE;
        for (int& s : side) s = std::min(1023, std::max(0, s + bias));
        mixer_.add((side[0] - 512) * 32, (side[1] - 512) * 32, audio_);
    }
}

void Gba::runFrame() {
    keys();
    const u64 end = ++frames_ * CLOCK / 60;
    while (clock_ < end) {
        while (owed_) { u32 i = 0; while (!(owed_ >> i & 1)) i++; move(i); if (clock_ >= next_) events(); }
        if (halted_) { if (asked()) halted_ = false; else { clock_ = std::max(clock_, std::min(next_, end)); } }
        else cpu_.step(io_[0x104] & 1 && asked());
        if (clock_ >= next_) events();
    }
    sound(clock_);
}

// ------------------------------------------------------------------ the picture

static u32 rgb(u32 c) { const auto w = [](u32 v) { return v << 3 | v >> 2; }; return w(c & 31) << 16 | w(c >> 5 & 31) << 8 | w(c >> 10 & 31); }
static constexpr u16 CLEAR = 0x8000;

void Gba::text(u32 i, u32 y, u16* o) {
    const u32 how = io_[4 + i], tiles = (how >> 2 & 3) * 0x4000, map = (how >> 8 & 31) * 0x800, size = how >> 14;
    const bool many = how & 0x80, blocks = how & 0x40;
    const u32 mx = blocks ? (io_[0x26] & 15) + 1 : 1, my = blocks ? (io_[0x26] >> 4 & 15) + 1 : 1;
    const u32 v = (y - y % my + (io_[9 + i * 2] & 511)) & (size & 2 ? 511 : 255), across = size & 1 ? 511 : 255, left = io_[8 + i * 2] & 511;
    const u16* const colours = reinterpret_cast<const u16*>(palette_);
    u32 last = ~0u; u16 e = 0; const u8* row = nullptr;
    for (u32 x = 0; x < 240; x++) {
        const u32 h = ((mx > 1 ? x - x % mx : x) + left) & across;
        if (h >> 3 != last) {
            last = h >> 3;
            const u32 part = (h >> 8) + (v >> 8) * (size == 3 ? 2 : 1);
            std::memcpy(&e, &video_[(map + part * 0x800 + (v >> 3 & 31) * 64 + (h >> 3 & 31) * 2) & 0xFFFF], 2);
            const u32 line = e & 0x800 ? 7 - (v & 7) : v & 7, at = tiles + (e & 1023) * (many ? 64 : 32) + line * (many ? 8 : 4);
            row = at < 0x10000 ? video_ + at : nullptr;
        }
        const u32 k = e & 0x400 ? 7 - (h & 7) : h & 7;
        const u32 c = !row ? 0 : many ? row[k] : row[k >> 1] >> (k & 1) * 4 & 15;
        o[x] = c ? colours[many ? c : c | (e >> 12) << 4] & 0x7FFF : CLEAR;
    }
}

void Gba::turned(u32 i, u16* o) {
    const u32 how = io_[4 + i], tiles = (how >> 2 & 3) * 0x4000, map = (how >> 8 & 31) * 0x800, size = 128u << (how >> 14);
    const bool wraps = how & 0x2000;
    const s32 dx = static_cast<int16_t>(io_[0x10 + (i - 2) * 8]), dy = static_cast<int16_t>(io_[0x12 + (i - 2) * 8]);
    s32 px = at_[(i - 2) * 2], py = at_[(i - 2) * 2 + 1];
    const u32 mx = how & 0x40 ? (io_[0x26] & 15) + 1 : 1;
    const u16* const colours = reinterpret_cast<const u16*>(palette_);
    for (u32 x = 0; x < 240; x++, px += dx, py += dy) {
        if (mx > 1 && x % mx) { o[x] = o[x - 1]; continue; }
        u32 h = static_cast<u32>(px >> 8), v = static_cast<u32>(py >> 8);
        o[x] = CLEAR;
        if (wraps) { h &= size - 1; v &= size - 1; } else if (h >= size || v >= size) continue;
        const u32 t = video_[(map + (v >> 3) * (size >> 3) + (h >> 3)) & 0xFFFF], at = tiles + t * 64 + (v & 7) * 8 + (h & 7);
        if (const u32 c = at < 0x10000 ? video_[at] : 0) o[x] = colours[c] & 0x7FFF;
    }
}

void Gba::bitmap(u32 mode, u16* o) {
    const s32 dx = static_cast<int16_t>(io_[0x10]), dy = static_cast<int16_t>(io_[0x12]);
    s32 px = at_[0], py = at_[1];
    const u32 w = mode == 5 ? 160 : 240, h = mode == 5 ? 128 : 160, page = mode > 3 && io_[0] & 0x10 ? 0xA000 : 0, mx = io_[6] & 0x40 ? (io_[0x26] & 15) + 1 : 1;
    const u16* const colours = reinterpret_cast<const u16*>(palette_);
    for (u32 x = 0; x < 240; x++, px += dx, py += dy) {
        if (mx > 1 && x % mx) { o[x] = o[x - 1]; continue; }
        const u32 a = static_cast<u32>(px >> 8), b = static_cast<u32>(py >> 8);
        o[x] = CLEAR;
        if (a >= w || b >= h) continue;
        if (mode == 4) { if (const u32 c = video_[page + b * 240 + a]) o[x] = colours[c] & 0x7FFF; }
        else { u16 c; std::memcpy(&c, &video_[page + (b * w + a) * 2], 2); o[x] = c & 0x7FFF; }
    }
}

void Gba::sprites(u32 y) {
    std::fill_n(obj_, 240, CLEAR);
    std::memset(rank_, 0xFF, sizeof rank_);
    std::memset(window_, 0, sizeof window_);
    const u16* const colours = reinterpret_cast<const u16*>(palette_ + 0x200);
    const bool flat = io_[0] & 0x40, bitmaps = (io_[0] & 7) > 2;
    int left = io_[0] & 0x20 ? 954 : 1210; // it only has so long
    for (u32 i = 0; i < 128 && left > 0; i++) {
        u16 a[3];
        std::memcpy(a, &oam_[i * 8], 6);
        const bool turns = a[0] & 0x100, twice = turns && a[0] & 0x200;
        if (!turns && a[0] & 0x200) continue;
        const u32 kind = a[0] >> 10 & 3, shape = a[0] >> 14, size = a[1] >> 14;
        if (kind == 3 || shape == 3) continue;
        static const u8 WIDE[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}}, HIGH[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};
        const int w = WIDE[shape][size], h = HIGH[shape][size], bw = twice ? w * 2 : w, bh = twice ? h * 2 : h;
        int row = static_cast<int>((y - (a[0] & 0xFF)) & 0xFF);
        if (row >= bh) continue;
        left -= turns ? 10 + bw * 2 : bw;
        int x0 = a[1] & 511; if (x0 >= 240) x0 -= 512;
        const bool many = a[0] & 0x2000, blocks = a[0] & 0x1000;
        const int mx = blocks ? (io_[0x26] >> 8 & 15) + 1 : 1, my = blocks ? (io_[0x26] >> 12) + 1 : 1;
        if (blocks) row = std::max(0, row - static_cast<int>(y) % my);
        const u32 tile = a[2] & 1023, bankOf = many ? 0 : (a[2] >> 12) * 16;
        const u8 rank = a[2] >> 10 & 3;
        if (bitmaps && tile < 512) continue;
        s32 pa = 256, pb = 0, pc = 0, pd = 256;
        if (turns) { const u32 g = (a[1] >> 9 & 31) * 32; const auto p = [&](u32 k) { int16_t v; std::memcpy(&v, &oam_[g + 6 + k * 8], 2); return static_cast<s32>(v); }; pa = p(0); pb = p(1); pc = p(2); pd = p(3); }
        for (int k = 0; k < bw; k++) {
            const int x = x0 + k;
            if (x < 0 || x >= 240) continue;
            const int kk = mx > 1 ? std::max(0, k - x % mx) : k;
            int u, v;
            if (turns) { const int cx = kk - bw / 2, cy = row - bh / 2; u = ((pa * cx + pb * cy) >> 8) + w / 2; v = ((pc * cx + pd * cy) >> 8) + h / 2; if (u < 0 || v < 0 || u >= w || v >= h) continue; }
            else { u = a[1] & 0x1000 ? w - 1 - kk : kk; v = a[1] & 0x2000 ? h - 1 - row : row; }
            const u32 uu = static_cast<u32>(u), vv = static_cast<u32>(v);
            const u32 t = tile + (vv >> 3) * (flat ? static_cast<u32>(w) >> 3 << many : 32) + ((uu >> 3) << many);
            const u32 at = 0x10000 + ((t & 1023) * 32 + (vv & 7) * (many ? 8 : 4) + (many ? uu & 7 : (uu & 7) >> 1)) % 0x8000;
            const u32 c = many ? video_[at] : video_[at] >> (uu & 1) * 4 & 15;
            if (kind == 2) { if (c) window_[x] = 1; continue; }
            if (rank >= (rank_[x] & 15)) continue;
            if (c) { obj_[x] = colours[c + bankOf] & 0x7FFF; rank_[x] = static_cast<u8>(rank | (kind == 1 ? 0x10 : 0)); }
        }
    }
}

bool Gba::within(u32 at, u32 bounds, u32 most) {
    const u32 a = bounds >> 8, b = bounds & 0xFF;
    (void)most;
    return a <= b ? at >= a && at < b : at >= a || at < b;
}

void Gba::mix(u32 y, const u16 (&back)[4][240], u32 shown) {
    const u32 d = io_[0], how = io_[0x28], a = std::min(16, io_[0x29] & 31), b = std::min(16, io_[0x29] >> 8 & 31), by = std::min(16, io_[0x2A] & 31), effect = how >> 6 & 3;
    u32 order[4], n = 0;
    for (u32 p = 0; p < 4; p++) for (u32 i = 0; i < 4; i++) if (shown >> i & 1 && (io_[4 + i] & 3u) == p) order[n++] = i;
    const bool windows = d & 0xE000, w0 = d & 0x2000 && within(y, io_[0x22], 160), w1 = d & 0x4000 && within(y, io_[0x23], 160);
    const u16 behind = reinterpret_cast<const u16*>(palette_)[0] & 0x7FFF;
    u32* const o = &frame_[y * 240];
    for (u32 x = 0; x < 240; x++) {
        u32 in = 0x3F;
        if (windows) in = w0 && within(x, io_[0x20], 240) ? io_[0x24] & 0x3F : w1 && within(x, io_[0x21], 240) ? io_[0x24] >> 8 & 0x3F : d & 0x8000 && window_[x] ? io_[0x25] >> 8 & 0x3F : io_[0x25] & 0x3F;
        // The one on top, and the one under it
        u32 top = 5, under = 5; u16 c = behind, e = behind;
        u32 found = 0;
        const bool obj = d & 0x1000 && in & 0x10 && obj_[x] != CLEAR;
        const u32 rank = rank_[x] & 3;
        bool placed = !obj;
        for (u32 k = 0; k <= n && found < 2; k++) {
            if (!placed && (k == n || (io_[4 + order[k]] & 3u) >= rank)) { placed = true; if (!found++) { top = 4; c = obj_[x]; } else { under = 4; e = obj_[x]; break; } }
            if (k == n) break;
            const u32 i = order[k];
            if (!(in >> i & 1) || back[i][x] == CLEAR) continue;
            if (!found++) { top = i; c = back[i][x]; } else if (found == 2) { under = i; e = back[i][x]; }
        }
        const bool clear = top == 4 && rank_[x] & 0x10;
        const auto each = [&](auto f) { u32 v = 0; for (u32 s = 0; s < 15; s += 5) v |= std::min<u32>(31, f(c >> s & 31u, e >> s & 31u)) << s; return v; };
        u32 v = c;
        if ((clear || (effect == 1 && how >> top & 1 && in & 0x20)) && how >> (8 + under) & 1 && !(top == under)) v = each([&](u32 p, u32 q) { return (p * a + q * b) >> 4; });
        else if (in & 0x20 && how >> top & 1 && effect == 2) v = each([&](u32 p, u32) { return p + ((31 - p) * by >> 4); });
        else if (in & 0x20 && how >> top & 1 && effect == 3) v = each([&](u32 p, u32) { return p - (p * by >> 4); });
        o[x] = rgb(v);
    }
}

void Gba::draw(u32 y) {
    const u32 d = io_[0], mode = d & 7;
    if (d & 0x80) std::fill_n(&frame_[y * 240], 240, 0xFFFFFFu);
    else {
        u16 back[4][240];
        u32 shown = 0;
        const u32 on = d >> 8 & 15;
        if (mode < 2) for (u32 i = 0; i < (mode ? 2u : 4u); i++) if (on >> i & 1) { text(i, y, back[i]); shown |= 1u << i; }
        if (mode == 1 && on & 4) { turned(2, back[2]); shown |= 4; }
        if (mode == 2) for (u32 i = 2; i < 4; i++) if (on >> i & 1) { turned(i, back[i]); shown |= 1u << i; }
        if (mode > 2 && mode < 6 && on & 4) { bitmap(mode, back[2]); shown |= 4; }
        if (d & 0x9000) sprites(y);
        mix(y, back, shown);
    }
    // Those that turn go on to their next line
    const u32 my = (io_[0x26] >> 4 & 15) + 1;
    (void)my;
    for (u32 k = 0; k < 2; k++) if (mode && (mode > 2 ? k == 0 : mode == 2 || k == 0)) { at_[k * 2] += static_cast<int16_t>(io_[0x11 + k * 8]); at_[k * 2 + 1] += static_cast<int16_t>(io_[0x13 + k * 8]); }
}

// ------------------------------------------------------------------ what's kept

u8 Gba::kept(u32 a) {
    a &= 0xFFFF;
    if (keeps_ == SRAM) return kept_[a & 0x7FFF];
    if (keeps_ != FLASH64 && keeps_ != FLASH128) return 0xFF;
    if (names_ && a < 2) return keeps_ == FLASH128 ? (a ? 0x09 : 0xC2) : (a ? 0x1B : 0x32);
    return kept_[half_ * 0x10000u + a];
}

void Gba::keep(u32 a, u8 v) {
    a &= 0xFFFF;
    if (keeps_ == SRAM) { kept_[a & 0x7FFF] = v; used_ = true; return; }
    if (keeps_ != FLASH64 && keeps_ != FLASH128) return;
    if (writes_) { kept_[half_ * 0x10000u + a] &= v; writes_ = false; used_ = true; return; }
    if (picks_) { if (!a) half_ = v & 1; picks_ = false; return; }
    if (flash_ == 0 && a == 0x5555 && v == 0xAA) { flash_ = 1; return; }
    if (flash_ == 1 && a == 0x2AAA && v == 0x55) { flash_ = 2; return; }
    if (flash_ == 2) {
        flash_ = 0;
        if (erases_ && v == 0x30) { std::memset(&kept_[half_ * 0x10000u + (a & 0xF000)], 0xFF, 0x1000); erases_ = false; used_ = true; return; }
        if (a != 0x5555) return;
        switch (v) {
            case 0x90: names_ = true; break;
            case 0xF0: names_ = false; break;
            case 0x80: erases_ = true; return;
            case 0x10: if (erases_) { std::memset(kept_, 0xFF, keeps_ == FLASH128 ? 0x20000 : 0x10000); used_ = true; } break;
            case 0xA0: writes_ = true; break;
            case 0xB0: if (keeps_ == FLASH128) picks_ = true; break;
            default: break;
        }
        erases_ = false;
        return;
    }
    flash_ = 0;
    if (v == 0xF0) names_ = false;
}

// A bit at a time. How many bits say where, six or fourteen, is only told by how many are sent
void Gba::eepromIn(u32 bit, u32 count) {
    if (bit == 2) { bits_ = count; bitsIn_ = 0; word_ = 0; if (count == 9 || count == 73) wide_ = 6; else if (count == 17 || count == 81) wide_ = 14; return; }
    if (!bits_ || !wide_) return;
    const u32 n = bitsIn_++;
    if (n == 0) { cell_ = 0; return; }
    if (n == 1) { cell_ = bit << 31; return; } // looking, or writing
    if (n < 2 + wide_) { cell_ = (cell_ & 0x80000000) | ((cell_ << 1 | bit) & 0x3FFF); if (n == 1 + wide_ && cell_ >> 31) bitsOut_ = 68; return; }
    if (cell_ >> 31) return;
    if (n < 66 + wide_) {
        word_ = word_ << 1 | bit;
        if (n == 65 + wide_) { for (u32 i = 0; i < 8; i++) kept_[(cell_ & 0x3FF) * 8 + i] = static_cast<u8>(word_ >> (56 - i * 8)); used_ = true; bitsOut_ = 0; }
    }
}
u32 Gba::eepromOut() {
    if (!bitsOut_) return 1;
    if (--bitsOut_ >= 64) return 0;
    const u32 i = 63 - bitsOut_;
    return kept_[(cell_ & 0x3FF) * 8 + i / 8] >> (7 - i % 8) & 1;
}

std::vector<u8> Gba::memory() const {
    if (!used_) return {};
    const size_t n = keeps_ == SRAM ? 0x8000 : keeps_ == FLASH64 ? 0x10000 : keeps_ == FLASH128 ? 0x20000 : wide_ == 6 ? 0x200 : 0x2000;
    return {kept_, kept_ + n};
}
void Gba::setMemory(const std::vector<u8>& d) {
    std::copy_n(d.begin(), std::min(d.size(), sizeof kept_), kept_);
    used_ = !d.empty();
    if (keeps_ == EEPROM && !d.empty()) wide_ = d.size() <= 0x200 ? 6 : 14;
}

// Seiko's clock: a command, and then the bytes it's to have or give, the lowest bit first
void Gba::clockByte() {
    const auto two = [](int v) { return static_cast<u8>(v / 10 << 4 | v % 10); };
    order_ = byte_;
    if ((order_ & 0xF0) != 0x60) { u8 r = 0; for (int i = 0; i < 8; i++) r |= static_cast<u8>((order_ >> i & 1) << (7 - i)); order_ = r; }
    const std::time_t t = std::time(nullptr);
    const std::tm* const l = std::localtime(&t);
    const std::tm n = l ? *l : std::tm();
    const u8 all[7] = {two(n.tm_year % 100), two(n.tm_mon + 1), two(n.tm_mday), two(n.tm_wday), two(n.tm_hour), two(n.tm_min), two(n.tm_sec % 60)};
    std::memset(answer_, 0, sizeof answer_);
    const u32 which = order_ >> 1 & 7;
    if (which == 1) answer_[0] = status_;
    else if (which == 2) std::memcpy(answer_, all, 7);
    else if (which == 3) std::memcpy(answer_, all + 4, 3);
    else if (which == 0) status_ = 0x40;
}
void Gba::clockPins() {
    const bool tick = pins_ & 1, chosen = pins_ & 4;
    if (!chosen) { step_ = 0; count_ = 0; byte_ = 0; return; }
    if (step_ == 0) { step_ = tick ? 1 : 0; if (tick) { count_ = 0; byte_ = 0; } return; }
    const bool was = step_ & 0x80;
    if (tick == !was) return;                // step_'s top bit is whether the clock was down
    step_ = static_cast<u8>((step_ & 0x7F) | (tick ? 0 : 0x80));
    const u32 part = step_ & 0x7F;
    if (part == 1) { // the command
        if (!tick) return;
        byte_ = static_cast<u8>(byte_ >> 1 | (pins_ >> 1 & 1) << 7);
        if (++count_ == 8) { clockByte(); count_ = 0; step_ = 2; }
    } else if (order_ & 1) {
        if (!tick) { pins_ = static_cast<u8>((pins_ & ~2) | (answer_[count_ >> 3 & 7] >> (count_ & 7) & 1) << 1); count_ = (count_ + 1) & 63; }
    } else if (tick) {
        byte_ = static_cast<u8>(byte_ >> 1 | (pins_ >> 1 & 1) << 7);
        if (++count_ == 8) { if ((order_ >> 1 & 7) == 1) status_ = byte_; count_ = 0; }
    }
}

// ------------------------------------------------------------------ the BIOS's calls

void Gba::divide(s32 a, s32 b) {
    const s64 q = b ? s64(a) / b : a < 0 ? -1 : 1, m = b ? s64(a) % b : a;
    cpu_.r[0] = static_cast<u32>(q); cpu_.r[1] = static_cast<u32>(m); cpu_.r[3] = static_cast<u32>(q < 0 ? -q : q);
}

void Gba::copy(bool fast) {
    u32 from = cpu_.r[0], to = cpu_.r[1];
    const u32 how = cpu_.r[2], bytes = fast || how & 0x04000000 ? 4 : 2;
    u32 n = how & 0x1FFFFF;
    if (fast) n = (n + 7) & ~7u;
    if (from < 0x4000) return;
    from &= ~(bytes - 1); to &= ~(bytes - 1);
    const bool same = how & 0x01000000;
    u32 v = same ? load(from, bytes, false) : 0;
    for (u32 i = 0; i < n; i++) {
        if (!same) { v = load(from, bytes, fast && i % 8); from += bytes; }
        store(to, v, bytes, fast && i % 8);
        to += bytes;
        if (!fast) idle(4);
        if (clock_ >= next_) events(); // interrupts wait, but time doesn't
        if (owed_) while (owed_) { u32 k = 0; while (!(owed_ >> k & 1)) k++; move(k); }
    }
}

void Gba::affine(bool objs) {
    u32 from = cpu_.r[0], to = cpu_.r[1];
    const u32 step = cpu_.r[3];
    for (u32 n = cpu_.r[2] & 0xFFFF; n--;) {
        const auto half = [&](u32 o) { return static_cast<int16_t>(load(from + o, 2, true)); };
        double ox = 0, oy = 0; s32 cx = 0, cy = 0; u32 o = 0;
        if (!objs) { ox = static_cast<s32>(load(from, 4, false)); oy = static_cast<s32>(load(from + 4, 4, true)); cx = half(8); cy = half(10); o = 12; }
        const s32 sx = half(o), sy = half(o + 2);
        const double a = (load(from + o + 4, 2, true) >> 8 & 0xFF) * 3.14159265358979 / 128;
        // From a table of sixty-fourths of a 256th, as theirs are
        const s32 s = static_cast<s32>(std::lround(std::sin(a) * 16384)), c = static_cast<s32>(std::lround(std::cos(a) * 16384));
        const s32 pa = sx * c >> 14, pb = -(sx * s >> 14), pc = sy * s >> 14, pd = sy * c >> 14;
        if (objs) { store(to, static_cast<u32>(pa), 2, false); store(to + step, static_cast<u32>(pb), 2, false); store(to + step * 2, static_cast<u32>(pc), 2, false); store(to + step * 3, static_cast<u32>(pd), 2, false); to += step * 4; from += 8; }
        else {
            store(to, static_cast<u32>(pa), 2, false); store(to + 2, static_cast<u32>(pb), 2, true); store(to + 4, static_cast<u32>(pc), 2, true); store(to + 6, static_cast<u32>(pd), 2, true);
            store(to + 8, static_cast<u32>(static_cast<s32>(ox) - pa * cx - pb * cy), 4, true); store(to + 12, static_cast<u32>(static_cast<s32>(oy) - pc * cx - pd * cy), 4, true);
            to += 16; from += 20;
        }
        idle(40);
    }
}

std::vector<u8> Gba::expand(u32 kind, u32 from) {
    const auto next = [&] { const u32 v = load(from, 1, true) & 0xFF; from++; return v; };
    const u32 head = load(from & ~3u, 4, false), size = head >> 8;
    std::vector<u8> o;
    o.reserve(size);
    from += 4;
    const u32 stop = from + 0x1000000;
    if (kind == 0) { // looking back at what's been
        while (o.size() < size && from < stop) {
            const u32 f = next();
            for (u32 i = 0; i < 8 && o.size() < size; i++) {
                if (!(f << i & 0x80)) { o.push_back(static_cast<u8>(next())); continue; }
                const u32 a = next(), b = next(), back = ((a & 15) << 8 | b) + 1;
                for (u32 n = (a >> 4) + 3; n-- && o.size() < size;) o.push_back(back <= o.size() ? o[o.size() - back] : 0);
            }
        }
    } else if (kind == 1) { // Huffman's
        const u32 bits = head & 15, tree = from, first = tree + 1;
        if (bits != 4 && bits != 8) return o;
        from = tree + ((next() + 1) << 1);
        u32 at = first, part = 0, filled = 0;
        while (o.size() < size && from < stop) {
            const u32 w = load(from, 4, true);
            from += 4;
            for (u32 i = 32; i-- && o.size() < size;) {
                const u32 node = load(at, 1, false) & 0xFF, bit = w >> i & 1, to = (at & ~1u) + (node & 63) * 2 + 2 + bit;
                if (!(node >> (7 - bit) & 1)) { at = to; continue; }
                part |= (load(to, 1, false) & ((1u << bits) - 1)) << filled;
                at = first;
                if ((filled += bits) == 8) { o.push_back(static_cast<u8>(part)); part = filled = 0; }
            }
        }
    } else if (kind == 2) { // runs
        while (o.size() < size && from < stop) {
            const u32 f = next();
            if (f & 0x80) { const u8 v = static_cast<u8>(next()); for (u32 n = (f & 127) + 3; n-- && o.size() < size;) o.push_back(v); }
            else for (u32 n = f + 1; n-- && o.size() < size;) o.push_back(static_cast<u8>(next()));
        }
    } else { // what each differs from the last by
        const u32 bytes = kind == 4 ? 2 : 1;
        u32 v = 0;
        for (u32 i = 0; i + bytes <= size; i += bytes) { v += bytes == 2 ? load(from, 2, true) & 0xFFFF : load(from, 1, true) & 0xFF; from += bytes; o.push_back(static_cast<u8>(v)); if (bytes == 2) o.push_back(static_cast<u8>(v >> 8)); }
    }
    return o;
}

void Gba::unpack(u32 kind) {
    const u32 what = kind == 0x11 || kind == 0x12 ? 0 : kind == 0x13 ? 1 : kind == 0x14 || kind == 0x15 ? 2 : kind == 0x18 ? 4 : 3;
    if (cpu_.r[0] < 0x4000) return;
    const std::vector<u8> o = expand(what, cpu_.r[0]);
    const u32 to = cpu_.r[1];
    if (kind == 0x13) for (u32 i = 0; i + 3 < o.size() + 3; i += 4) { u32 v = 0; for (u32 k = 0; k < 4 && i + k < o.size(); k++) v |= u32(o[i + k]) << k * 8; store(to + i, v, 4, true); }
    else if (kind == 0x12 || kind == 0x15 || kind == 0x17 || kind == 0x18) for (u32 i = 0; i < o.size(); i += 2) store(to + i, o[i] | (i + 1 < o.size() ? o[i + 1] << 8 : 0), 2, true);
    else for (u32 i = 0; i < o.size(); i++) store(to + i, o[i], 1, true);
    if (clock_ >= next_) events();
}

bool Gba::call(u32 n) {
    if (theirs_) return false;
    u32* const r = cpu_.r;
    said_ = 0xE3A02004;
    idle(30);
    switch (n) {
        case 0x00: { // starts again, from what's in memory
            const u32 to = fast_[0x7FFA] ? 0x02000000 : 0x08000000;
            std::memset(fast_ + 0x7E00, 0, 0x200);
            for (u32 i = 0; i < 13; i++) r[i] = 0;
            cpu_.setCpsr(Arm7::SYS);
            cpu_.setStack(Arm7::IRQ, 0x03007FA0); cpu_.setStack(Arm7::SVC, 0x03007FE0);
            r[13] = 0x03007F00; r[14] = 0;
            cpu_.jump(to, false);
            break;
        }
        case 0x01: {
            const u32 f = r[0];
            io_[0] = 0x80;
            if (f & 1) std::memset(work_, 0, sizeof work_);
            if (f & 2) std::memset(fast_, 0, 0x7E00);
            if (f & 4) std::memset(palette_, 0, sizeof palette_);
            if (f & 8) std::memset(video_, 0, sizeof video_);
            if (f & 16) std::memset(oam_, 0, sizeof oam_);
            if (f & 32) { for (u32 a = 0x120; a < 0x12C; a += 2) io_[a / 2] = 0; io_[0x9A] = 0x8000; }
            if (f & 64) { for (u32 a = 0x60; a < 0x84; a += 2) out(a, 0, 0xFFFF); out(0x84, 0, 0xFFFF); out(0x88, 0x200, 0xFFFF); }
            if (f & 128) { for (u32 a = 4; a < 0x60; a += 2) if (a != 6) out(a, a == 0x20 || a == 0x26 || a == 0x30 || a == 0x36 ? 0x100 : 0, 0xFFFF); for (u32 a = 0xB0; a < 0x110; a += 2) out(a, 0, 0xFFFF); io_[0x100] = 0; io_[0x101] = 0; io_[0x104] = 0; out(0x204, 0, 0xFFFF); }
            idle(100000);
            break;
        }
        case 0x02: case 0x03: halted_ = true; break;
        case 0x05: r[0] = r[1] = 1; [[fallthrough]];
        case 0x04: return false; // which has to be the processor's own work
        case 0x06: divide(static_cast<s32>(r[0]), static_cast<s32>(r[1])); idle(40); break;
        case 0x07: divide(static_cast<s32>(r[1]), static_cast<s32>(r[0])); idle(40); break;
        case 0x08: { u32 v = static_cast<u32>(std::sqrt(static_cast<double>(r[0]))); r[0] = v; idle(60); break; }
        case 0x09: case 0x0A: {
            // The sums that theirs does, so that the last digit's the same
            const auto arc = [](s32 t) { const s32 a = -((t * t) >> 14); s32 b = ((0xA9 * a) >> 14) + 0x390; for (s32 k : {0x91C, 0xFB6, 0x16AA, 0x2081, 0x3651, 0xA2F9}) b = ((b * a) >> 14) + k; return static_cast<s32>((s64(t) * b) >> 16); };
            if (n == 9) { r[0] = static_cast<u32>(arc(static_cast<int16_t>(r[0]))); break; }
            const s32 x = static_cast<int16_t>(r[0]), y = static_cast<int16_t>(r[1]);
            const auto over = [](s32 p, s32 q) { return static_cast<s32>((s64(p) << 14) / q); };
            u32 v;
            if (!y) v = x < 0 ? 0x8000 : 0;
            else if (!x) v = y < 0 ? 0xC000 : 0x4000;
            else if (std::abs(x) >= std::abs(y)) v = static_cast<u32>(arc(over(y, x)) + (x < 0 ? 0x8000 : y < 0 ? 0x10000 : 0));
            else v = static_cast<u32>((y < 0 ? 0xC000 : 0x4000) - arc(over(x, y)));
            r[0] = v & 0xFFFF;
            break;
        }
        case 0x0B: copy(false); break;
        case 0x0C: copy(true); break;
        case 0x0D: r[0] = 0xBAAE187F; break;
        case 0x0E: affine(false); break;
        case 0x0F: affine(true); break;
        case 0x10: { // bits made wider
            u32 from = r[0], to = r[1];
            const u32 info = r[2], len = load(info, 2, false) & 0xFFFF, w = load(info + 2, 1, true) & 0xFF, wide = load(info + 3, 1, true) & 0xFF, more = load(info + 4, 4, true);
            if (!w || w > 8 || !wide || wide > 32 || from < 0x4000) break;
            u32 v = 0, have = 0;
            for (u32 i = 0; i < len; i++) {
                const u32 d = load(from++, 1, true) & 0xFF;
                for (u32 b = 0; b < 8; b += w) {
                    u32 x = d >> b & ((1u << w) - 1);
                    if (x || more >> 31) x += more & 0x7FFFFFFF;
                    v |= x << have;
                    if ((have += wide) >= 32) { store(to, v, 4, true); to += 4; v = have = 0; }
                }
            }
            break;
        }
        case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: case 0x18: unpack(n); break;
        case 0x19: out(0x88, r[0] ? 0x200 : 0, 0xFFFF); break;
        case 0x1F: { // how fast a note is
            const double rate = load(r[0] + 4, 4, false);
            r[0] = static_cast<u32>(static_cast<u64>(rate / std::pow(2.0, (180.0 - r[1] - r[2] / 256.0) / 12.0)));
            break;
        }
        case 0x25: r[0] = 1; break; // no one to send it to
        default: break;
    }
    return true;
}

// ------------------------------------------------------------------ saved states

template <class S> void Gba::state(S& s) {
    cpu_.state(s); psg_.state(s); psg_.advanced(s); mixer_.state(s);
    s.block(work_, sizeof work_); s.block(fast_, sizeof fast_); s(palette_); s.block(video_, sizeof video_); s(oam_); s(io_);
    for (Timer& t : timer_) { s(t.start); s(t.how); s(t.count); s(t.since); }
    for (Dma& d : dma_) { s(d.from); s(d.to); s(d.count); s(d.on); }
    s(owed_); s(latch_); s(said_); s(halted_); s(clock_); s(frames_); s(line_); s(next_); s(heard_); s(y_); s(phase_); s(at_);
    s(credit_); s(ready_); s(where_);
    for (Queue& q : queue_) { s(q.d); s(q.at); s(q.n); s(q.now); }
    s.block(kept_, sizeof kept_); s(used_); s(flash_); s(half_); s(names_); s(erases_); s(writes_); s(picks_);
    s(bits_); s(bitsIn_); s(wide_); s(word_); s(cell_); s(bitsOut_);
    s(pins_); s(ways_); s(shows_); s(step_); s(count_); s(byte_); s(order_); s(answer_); s(status_);
}
void Gba::save(StateWriter& s) { s(theirs_); state(s); }
void Gba::load(StateReader& s) {
    bool theirs = theirs_;
    s(theirs);
    if (theirs != theirs_) { const bool was = theirs_; useBios(theirs); if (theirs_ != theirs) { useBios(was); s.must(false); } }
    state(s);
    const u32 credit = credit_, ready = ready_;
    waits();
    credit_ = credit; ready_ = std::min(ready, 8u);
    owed_ &= 15; half_ &= 1;
    for (Queue& q : queue_) { q.at &= 31; q.n = std::min(q.n, 32u); q.now = std::min(127, std::max(-128, q.now)); }
    for (u32 i = 0; i < 4; i++) { timer_[i].how &= 0xC7; s.must(timer_[i].since <= clock_ + 100 && (clock_ < timer_[i].since || clock_ - timer_[i].since < u64(1) << 32 || !(timer_[i].how & 0x80))); dma_[i].count = std::min(dma_[i].count, 0x10000u); }
    s.must(wide_ == 0 || wide_ == 6 || wide_ == 14);
    s.must(bitsOut_ <= 68 && y_ < 228 && phase_ < 3 && clock_ < u64(1) << 48 && frames_ < u64(1) << 40 && line_ <= clock_ && clock_ - line_ < u64(1) << 31);
    s.must(clock_ >= frames_ * CLOCK / 60 && clock_ < frames_ * CLOCK / 60 + (u64(1) << 31) && heard_ <= clock_ && heard_ + 16 > clock_ && !(heard_ & 15));
    if (s.ok()) plan();
}

} // namespace gpem
