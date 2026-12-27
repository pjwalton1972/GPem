// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "nes.h"
#include "../state.h"

namespace gpem {

Nes::Nes(std::vector<u8> rom) : Console(256, 240 - 2 * TOP, rom), cart_(rom_), mixer_(cart_.pal() ? 1662607 : 1789773) {
    ppu_.pal = apu_.pal = cart_.pal();
    cpu_.exact = true;
    cpu_.decimal = false;
    reset();
}

void Nes::reset() {
    std::memset(ram_, 0, sizeof ram_);
    bus_ = 0;
    cycle_ = frames_ = due_ = 0;
    fifth_ = 0;
    nmi_ = copy_ = false;
    from_ = strobe_ = next_ = 0;
    std::memset(pad_, 0, sizeof pad_);
    std::memset(padAt_, 0, sizeof padAt_);
    cart_.reset();
    ppu_.reset();
    apu_.reset(true);
    cpu_.reset();
}

void Nes::press() {
    apu_.reset(false);
    const u8 s = static_cast<u8>(cpu_.S - 3), a = cpu_.A, x = cpu_.X, y = cpu_.Y, p = cpu_.P;
    cpu_.reset();
    cpu_.S = s; cpu_.A = a; cpu_.X = x; cpu_.Y = y; cpu_.P = p | M6502::FI;
}

void Nes::before(bool) {
    cycle_++;
    if (strobe_ != next_ && cycle_ & 1) { strobe_ = next_; if (strobe_ & 1) hold(); }
    cart_.clock();
    apu_.tick();
    ppu_.dot(); ppu_.dot();
    if (cart_.pal() && ++fifth_ == 5) { fifth_ = 0; ppu_.dot(); }
}

void Nes::after() {
    ppu_.dot();
    const bool n = ppu_.nmi();
    if (n && !nmi_) cpu_.nmi();
    nmi_ = n;
    cpu_.irqLine = apu_.interrupt() || cart_.interrupt();
    const int s = apu_.level() + cart_.sound();
    mixer_.add(s, s, audio_);
}

void Nes::hold() {
    static const u32 order[8] = {A, B, SELECT, START, UP, DOWN, LEFT, RIGHT};
    pad_[0] = pad_[1] = 0;
    padAt_[0] = padAt_[1] = 0;
    for (int i = 0; i < 8; i++) { if (buttons_ & order[i]) pad_[0] |= static_cast<u8>(1 << i); if (buttons2_ & order[i]) pad_[1] |= static_cast<u8>(1 << i); }
}

u8 Nes::access(u16 a) {
    if (a < 0x2000) return bus_ = ram_[a & 0x7FF];
    if (a < 0x4000) return bus_ = ppu_.read(a & 7);
    if (a >= 0x4020) return bus_ = cart_.read(a, bus_);
    if (a == 0x4015) return static_cast<u8>(apu_.status() | (bus_ & 0x20)); // which doesn't go outside
    if (a == 0x4016 || a == 0x4017) {
        const u32 n = a & 1;
        if (strobe_ & 1) hold();
        else if (padAt_[n] && padAt_[n] + 1 != cycle_) pad_[n] = static_cast<u8>(pad_[n] >> 1 | 0x80); // two together count as one
        padAt_[n] = strobe_ & 1 ? 0 : cycle_;
        const u8 v = static_cast<u8>((bus_ & 0xE0) | (pad_[n] & 1));
        return bus_ = v;
    }
    return bus_;
}

uint8_t Nes::read(uint16_t a) {
    if (copy_ || apu_.wants()) stolen(a);
    before(true);
    const u8 v = access(a);
    after();
    return v;
}

void Nes::write(uint16_t a, uint8_t v) {
    before(false);
    bus_ = v;
    if (a < 0x2000) ram_[a & 0x7FF] = v;
    else if (a < 0x4000) ppu_.write(a & 7, v);
    else if (a >= 0x4020) cart_.write(a, v);
    else if (a == 0x4014) { copy_ = true; from_ = v; }
    else if (a == 0x4016) next_ = v;
    else apu_.write(a & 31, v);
    after();
}

// Sprites to copy, and samples to play: these use the processor's own bus, and it waits.  Cycles are
// turn about for reading and writing; a sample also wants one to spare.
void Nes::stolen(u16 a) {
    const auto wait = [&] { before(true); access(a); after(); cpu_.stalled(); };
    wait(); // it stops
    bool spare = apu_.wants();   // for a sample: one to stop on, and another
    bool halted = apu_.wants(), have = false;
    u32 n = 0;
    u8 v = 0;
    while (copy_ || apu_.wants()) {
        const bool get = cycle_ & 1; // the next one's for reading
        if (apu_.wants() && !halted) { halted = true; spare = true; if (!copy_) { wait(); continue; } }
        else if (spare) { spare = false; if (!copy_) { wait(); continue; } }
        else if (apu_.wants() && halted && get) {
            before(true);
            const u16 at = apu_.where();
            apu_.give(bus_ = cart_.read(at, bus_));
            halted = false;
            after();
            cpu_.stalled();
            continue;
        }
        if (!copy_) { wait(); continue; }
        if (get) { before(true); const u16 at = static_cast<u16>(from_ << 8 | n); v = at >= 0x4000 && at < 0x4020 && (a < 0x4000 || a >= 0x4020) ? bus_ : access(at); have = true; after(); cpu_.stalled(); }
        else if (have) {
            before(false);
            ppu_.write(4, bus_ = v);
            after();
            cpu_.stalled();
            have = false;
            if (++n == 256) copy_ = false;
        } else wait();
    }
}

void Nes::runFrame() {
    due_ = ++frames_ * clock() / 60;
    while (cycle_ < due_) {
        cpu_.step();
        if (!ppu_.done) continue;
        ppu_.done = false;
        const u16* const p = ppu_.picture() + TOP * NesPpu::WIDTH;
        const u32* const colours = NesPpu::colours();
        for (size_t i = 0; i < frame_.size(); i++) frame_[i] = colours[p[i]];
    }
}

template <class S> void Nes::state(S& s) {
    cpu_.state(s);
    cart_.state(s);
    ppu_.state(s);
    apu_.state(s);
    mixer_.state(s);
    s(ram_); s(bus_); s(cycle_); s(frames_); s(fifth_); s(nmi_); s(copy_); s(from_); s(pad_); s(strobe_); s(next_); s(padAt_);
}
void Nes::save(StateWriter& s) { state(s); }
void Nes::load(StateReader& s) {
    state(s);
    const u64 due = frames_ * clock() / 60;
    s.must(frames_ < u64(1) << 40 && cycle_ >= due && cycle_ < due + 2000 && fifth_ < 5);
    cart_.map();
}

} // namespace gpem
