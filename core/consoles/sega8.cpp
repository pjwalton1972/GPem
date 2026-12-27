// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "sega8.h"
#include "../state.h"

namespace gpem {


// Most have Sega's mark, then a digit that says who it's for: 3 and 4 the Master System, in Japan and elsewhere, 5 to 7 the Game Gear
static int region(const std::vector<u8>& d) {
    for (size_t at : {0x7FF0u, 0x3FF0u, 0x1FF0u}) for (size_t extra : {size_t(0), d.size() % 0x4000 == 512 ? size_t(512) : 0})
        if (d.size() >= at + extra + 16 && !std::memcmp(&d[at + extra], "TMR SEGA", 8)) return d[at + extra + 15] >> 4;
    return -1;
}
bool Sega8::mineMaster(const std::vector<u8>& d) { const int r = region(d); return r >= 0 && r < 5; }
bool Sega8::mineGear(const std::vector<u8>& d) { return region(d) >= 5; }

static std::vector<u8> tidy(std::vector<u8> d) {
    if (d.size() % 0x4000 == 512) d.erase(d.begin(), d.begin() + 512); // what a copier put there
    if (d.size() > 0x400000) d.resize(0x400000);
    size_t n = 0x2000;
    while (n < d.size() && n < 0x8000) n *= 2;
    if (d.size() > 0x8000) n = (d.size() + 0x3FFF) & ~size_t(0x3FFF);
    d.resize(n, 0xFF);
    return d;
}

Sega8::Sega8(std::vector<u8> rom, Kind kind) : Console(kind == GEAR ? 160 : 256, kind == GEAR ? 144 : 192, tidy(std::move(rom))), kind_(kind) {
    if (kind == FIRST) { vdp_.first = sound_.first = japan_ = true; on(); return; }
    const std::vector<u8>& d = rom_;
    const int r = region(d);
    japan_ = kind == GEAR ? r == 5 : r == 3 || r < 0;
    // Codemasters' own mark: a sum, and what it comes to when it's taken from nothing
    const auto word = [&](size_t at) { return static_cast<u32>(d[at] | d[at + 1] << 8); };
    const bool codemasters = d.size() >= 0x8000 && word(0x7FE6) && word(0x7FE6) + word(0x7FE8) == 0x10000 && r < 0;
    // Otherwise, by where it writes: LD (nn),A
    u32 sega = 0, korean = 0, small = 0;
    for (size_t i = 0; i + 2 < d.size(); i++) if (d[i] == 0x32) {
        const u32 a = word(i + 1);
        sega += a >= 0xFFFC; korean += a == 0xA000; small += a < 4;
    }
    if (codemasters) board_ = CODEMASTERS;
    else if (r < 0 && d.size() > 0xC000 && korean > sega) board_ = KOREAN;
    else if (r < 0 && d.size() > 0xC000 && small > 2 && small > sega) board_ = KOREAN8;
    vdp_.pal = codemasters && kind == MASTER; // theirs were for Europe
    gear_ = kind == GEAR && !(r >= 0 && r < 5);
    unsure_ = kind == GEAR && !gear_;
    on();
}

void Sega8::reset() { on(); }

void Sega8::on() {
    vdp_.gear = gear_;
    vdp_.reset();
    sound_.reset();
    std::memset(ram_, kind_ == MASTER && japan_ ? 0xF0 : 0, sizeof ram_); // a few of the oldest hang on to what's there at first
    z80_ = Z80(this);
    if (kind_ != FIRST) { z80_.SP = 0xDFF0; z80_.im = 1; ram_[0] = 0xAB; } // as the BIOS leaves them
    else std::memset(kept_, 0, sizeof kept_);
    control_ = 0;
    for (u8 i = 0; i < 4; i++) bank_[i] = i;
    if (board_ == CODEMASTERS) bank_[2] = 0;
    if (board_ == KOREAN8) { bank_[0] = 4; bank_[1] = 5; }
    joy_ = 0xFF;
    dot_ = op_ = 0;
    std::memset(link_, 0, sizeof link_);
    paused_ = false;
    clock_ = frames_ = heard_ = 0;
    map();
    shape();
}

void Sega8::map() {
    const u32 banks = std::max<u32>(1, static_cast<u32>(rom_.size() / 0x4000)), size = static_cast<u32>(rom_.size());
    for (u32 i = 0; i < 6; i++) spare_[i] = nullptr;
    if (kind_ == FIRST) {
        // It has none of these, and up to 48 KB.  Smaller ones could have memory of their own after it; and those that
        // were made from MSX games, before the second half, where there'd be nothing in the file
        for (u32 i = 0; i < 6; i++) page_[i] = &rom_[(size > 0xC000 ? bank_[i / 2] * 0x4000u + i % 2 * 0x2000 : i * 0x2000u) % size];
        if (size <= 0x8000) for (u32 i = 4; i < 6; i++) page_[i] = spare_[i] = kept_;
        if (size > 0x4000 && size <= 0xC000 && std::all_of(&rom_[0x2000], &rom_[0x2000] + 0x2000, [&](u8 b) { return b == rom_[0x2000]; })) page_[1] = spare_[1] = &kept_[0x2000];
        return;
    }
    if (board_ == KOREAN8) { // 8 KB at a time
        static const u8 WHICH[6] = {0, 0, 2, 3, 0, 1};
        for (u32 i = 0; i < 6; i++) page_[i] = &rom_[(i < 2 ? i : bank_[WHICH[i]]) * 0x2000u % size];
        return;
    }
    const u32 more = board_ == SEGA ? (4 - (control_ & 3)) % 4 * 8 : 0; // which hardly anyone used
    for (u32 i = 0; i < 3; i++) for (u32 half = 0; half < 2; half++) {
        const u32 b = board_ == KOREAN && i < 2 ? i : (bank_[i] + more) & 0xFF;
        page_[i * 2 + half] = &rom_[(rom_.size() < 0x4000 ? 0 : b % banks * 0x4000 + half * 0x2000) % size];
    }
    if (board_ == SEGA && control_ & 8) for (u32 half = 0; half < 2; half++) page_[4 + half] = spare_[4 + half] = &kept_[(control_ & 4 ? 0x4000 : 0) + half * 0x2000];
    if (board_ == CODEMASTERS && control_ & 0x80) page_[5] = spare_[5] = kept_;
}

uint8_t Sega8::read(uint16_t a) {
    if (a >= 0xC000) return ram_[a & (kind_ == FIRST ? 0x3FF : 0x1FFF)];
    if (a < 0x400 && board_ == SEGA) return rom_[a]; // always there, for the interrupts
    return page_[a >> 13][a & 0x1FFF];
}

void Sega8::write(uint16_t a, uint8_t v) {
    if (a >= 0xC000) {
        if (kind_ == FIRST) {
            ram_[a & 0x3FF] = v;
            if (a >= 0xFFFD && rom_.size() > 0xC000) { bank_[a - 0xFFFD] = v; map(); } // some new ones are bigger than it could take
            return;
        }
        ram_[a & 0x1FFF] = v;
        if (a >= 0xFFFC && board_ == SEGA) {
            if (a == 0xFFFC) control_ = v; else bank_[a - 0xFFFD] = v;
            if (a == 0xFFFC && v & 8) used_ = true;
            map();
        }
        return;
    }
    if (u8* const p = spare_[a >> 13]) { p[a & 0x1FFF] = v; return; }
    if (board_ == CODEMASTERS && !(a & 0x3FFF)) {
        if (a == 0x4000) { control_ = v; used_ |= v >> 7; v &= 0x7F; }
        bank_[a >> 14] = v;
        map();
    } else if (board_ == KOREAN && a == 0xA000) { bank_[2] = v; map(); }
    else if (board_ == KOREAN8 && a < 4) { bank_[a] = v; map(); }
}

// ---------------------------------------------------------------------------------------------

// When in an IN or OUT the data goes across, which is later in the longer ones.  How these and the interrupts fall
// against the picture is as FluBBa's VDPTest finds it on the real thing, in thirds of a cycle.
void Sega8::catchUp(u32 more) {
    u32 at = 10;
    if (op_ == 0xED) { const u8 which = read(static_cast<u16>(z80_.PC - 1)); at = !(which & 0x80) ? 11 : which & 1 ? 15 : 12; }
    vdp_.run((clock_ + static_cast<u64>(z80_.t) + at) * 3 + 2 + more);
}

u8 Sega8::pads(u32 which) const {
    if (which) {
        u8 v = 0xFF;
        static const u32 rest[4] = {LEFT, RIGHT, B, A};
        if (!gear_) for (int i = 0; i < 4; i++) if (buttons2_ & rest[i]) v &= static_cast<u8>(~(1 << i));
        if (!japan_ && !gear_) { // what's put out on a pin can be read back; which is how they know where they are
            if (!(joy_ & 4) && !(joy_ & 0x40)) v &= 0xF7;
            if (!(joy_ & 2) && !(joy_ & 0x20)) v &= 0xBF;
            if (!(joy_ & 8) && !(joy_ & 0x80)) v &= 0x7F;
        }
        return v;
    }
    u8 v = 0xFF;
    static const u32 order[6] = {UP, DOWN, LEFT, RIGHT, B, A};
    for (int i = 0; i < 6; i++) if (buttons_ & order[i]) v &= static_cast<u8>(~(1 << i));
    if (!gear_) v &= static_cast<u8>(~((buttons2_ & UP ? 0x40 : 0) | (buttons2_ & DOWN ? 0x80 : 0)));
    if (!japan_ && !gear_ && !(joy_ & 1)) v = static_cast<u8>((v & ~0x20) | (joy_ & 0x10) << 1);
    return v;
}

uint8_t Sega8::in(uint16_t port) {
    const u32 p = port & 0xFF;
    if (p < 7 && unsure_ && frames_ < 600) gear_ = true; // only a Game Gear's own would look: it starts again as one
    switch (p >> 6) {
        case 0:
            if (!gear_ || p > 6) return 0xFF;
            if (p == 0) return static_cast<u8>((buttons_ & START ? 0 : 0x80) | (japan_ ? 0 : 0x40));
            return p == 1 ? link_[1] & 0x7F : p == 2 ? link_[2] : p == 4 ? 0xFF : p == 6 ? 0xFF : 0;
        case 1: if (kind_ == FIRST) return 0xFF; catchUp(16); return p & 1 ? dot_ : vdp_.lineCounter();
        case 2: catchUp(16); return p & 1 ? vdp_.status() : vdp_.data();
        default:
            if (gear_ && p != 0xC0 && p != 0xC1 && p != 0xDC && p != 0xDD) return 0xFF;
            return pads(p & 1);
    }
}

void Sega8::out(uint16_t port, uint8_t v) {
    const u32 p = port & 0xFF;
    if (p < 7 && unsure_ && frames_ < 600) gear_ = true;
    switch (p >> 6) {
        case 0:
            if (gear_ && p < 7) { if (p == 6) { sound(); sound_.sides(v); } link_[p] = v; }
            else if (p & 1 && kind_ != FIRST) {
                // A line that light guns use, going up, notes how far along the line it is
                const auto high = [](u8 j) { return static_cast<u8>((j | j << 4) & 0xA0); };
                if (high(v) & ~high(joy_)) { catchUp(); dot_ = vdp_.dotCounter(); }
                joy_ = v;
            }
            break;
        case 1: sound(); sound_.write(v); break;
        case 2: catchUp(); if (p & 1) vdp_.control(v); else vdp_.data(v); break;
        default: break;
    }
}

void Sega8::sound() {
    for (const u64 to = clock_ + static_cast<u64>(z80_.t); heard_ + 16 <= to; heard_ += 16) sound_.tick(audio_, mixer_);
}

void Sega8::shape() {
    const int w = gear_ ? 160 : 256, h = gear_ ? 144 : static_cast<int>(vdp_.height());
    if (w == width_ && h == height_) return;
    width_ = w; height_ = h;
    frame_.assign(static_cast<size_t>(w * h), 0);
}

void Sega8::runFrame() {
    const u64 end = ++frames_ * clock() / 60;
    const bool pause = buttons_ & START;
    if (pause && !paused_ && !gear_) z80_.nmi();
    paused_ = pause;
    while (clock_ + static_cast<u64>(z80_.t) < end) {
        if (!vdp_.interrupts() || !z80_.interrupt()) z80_.step();
        const u64 now = (clock_ + static_cast<u64>(z80_.t)) * 3 + 10;
        if (now < vdp_.wake()) continue;
        vdp_.run(now);
        if (!vdp_.done) continue;
        vdp_.done = false;
        shape();
        const u32 left = (SegaVdp::WIDTH - static_cast<u32>(width_)) / 2, top = (vdp_.height() - static_cast<u32>(height_)) / 2;
        for (u32 y = 0, at = 0; y < static_cast<u32>(height_); y++) for (u32 x = 0; x < static_cast<u32>(width_); x++) frame_[at++] = vdp_.dot(left + x, top + y);
    }
    sound();
    clock_ += static_cast<u64>(z80_.t);
    z80_.t = 0;
    if (unsure_ && gear_) { unsure_ = false; on(); }
}

// ---------------------------------------------------------------------------------------------

std::vector<u8> Sega8::memory() const { return used_ ? std::vector<u8>(kept_, kept_ + sizeof kept_) : std::vector<u8>(); }
void Sega8::setMemory(const std::vector<u8>& d) {
    if (kind_ == FIRST) return;
    std::copy_n(d.begin(), std::min(d.size(), sizeof kept_), kept_);
    used_ = !d.empty();
}

template <class S> void Sega8::state(S& s) {
    Z80& z = z80_;
    s(z.A); s(z.F); s(z.BC); s(z.DE); s(z.HL); s(z.A_); s(z.F_); s(z.BC_); s(z.DE_); s(z.HL_); s(z.IX); s(z.IY); s(z.SP); s(z.PC); s(z.WZ);
    s(z.I); s(z.R); s(z.iff1); s(z.iff2); s(z.halted); s(z.im); s(z.eiDelay);
    s(gear_); s(unsure_);
    vdp_.gear = gear_;
    vdp_.state(s);
    sound_.state(s);
    mixer_.state(s);
    s.block(ram_, sizeof ram_);
    s.block(kept_, sizeof kept_);
    s(used_); s(bank_); s(control_); s(joy_); s(dot_); s(op_); s(link_); s(paused_); s(clock_); s(frames_); s(heard_);
}
void Sega8::save(StateWriter& s) { state(s); }
void Sega8::load(StateReader& s) {
    state(s);
    z80_.t = 0;
    if (kind_ == FIRST) gear_ = unsure_ = used_ = false;
    s.must(z80_.im < 3 && frames_ < u64(1) << 40);
    // They keep in step, whatever's in it
    const u64 due = frames_ * clock() / 60;
    s.must(clock_ >= due && clock_ < due + 1000 && heard_ <= clock_ && heard_ + 16 > clock_ && vdp_.wake() > clock_ * 3 && vdp_.wake() <= clock_ * 3 + 2 * SegaVdp::LINE);
    map();
    shape();
}

} // namespace gpem
