// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gamate.h"
#include "../state.h"

namespace gpem {

#include "gamate_bios.inc"

static std::vector<u8> whole(std::vector<u8> d) { // a power of two
    size_t n = 0x4000;
    while (n < d.size()) n *= 2;
    if (d.empty()) d.push_back(0xFF);
    const size_t had = d.size();
    d.resize(n);
    for (size_t i = had; i < n; i++) d[i] = d[i - had];
    return d;
}

bool Gamate::mine(const std::vector<u8>& d) { return d.size() >= 0x1000 && d.size() <= 0x100000 && !std::memcmp(&d[5], "COPYRIGHT BIT CORPORATION", 25); }

Gamate::Gamate(std::vector<u8> rom) : Console(160, 150, whole(std::move(rom))) {
    cpu_.cmos = cpu_.exact = true;
    reset();
}

void Gamate::reset() {
    std::memset(ram_, 0xFF, sizeof ram_);
    std::memset(screen_, 0, sizeof screen_);
    std::memset(reg_, 0, sizeof reg_);
    clock_ = frames_ = 0;
    at_ = 0;
    mode_ = plane_ = scrollX_ = scrollY_ = low_ = 0;
    bank_ = 1;
    for (int i = 0; i < 3; i++) { tone_[i] = 0; high_[i] = false; }
    noise_ = envelope_ = 0;
    shift_ = 1;
    held_ = true;
    step_ = turn_ = 0;
    cpu_.reset();
}

void Gamate::runFrame() {
    const u64 end = ++frames_ * CLOCK / 60;
    while (clock_ < end) cpu_.step();
}

void Gamate::tick() {
    clock_++;
    const u32 t = clock_ % 16384; // 135 times a second, and it doesn't wait for long
    if (t == 0) cpu_.irqLine = true; else if (t == 10) cpu_.irqLine = false;
    if (clock_ % LINE == 0) render(static_cast<u32>(clock_ / LINE % LINES));
    if (clock_ % STEP == 0) sound();
}

uint8_t Gamate::read(uint16_t a) {
    tick();
    if (a < 0x2000) return ram_[a & 0x3FF];
    if (a >= 0xE000) {
        constexpr u32 n = sizeof GAMATE_BIOS - 6;
        const u32 o = a & 0xFFF;
        return o >= 0xFFA ? GAMATE_BIOS[n + o - 0xFFA] : o < n ? GAMATE_BIOS[o] : 0xFF;
    }
    if (a >= 0xA000) return rom_[(bank_ * 0x4000u + (a & 0x1FFF) + (a >= 0xC000 ? 0x2000u : 0)) & (rom_.size() - 1)];
    if (a >= 0x6000) return rom_[(low_ * 0x4000u + a - 0x6000u) & (rom_.size() - 1)];
    switch (a >> 10) {
        case 0x10: return reg_[a & 15];
        case 0x11: {
            static const u32 order[8] = {UP, DOWN, LEFT, RIGHT, A, B, START, SELECT};
            u8 v = 0xFF;
            for (int i = 0; i < 8; i++) if (buttons_ & order[i]) v &= static_cast<u8>(~(1 << i));
            return v;
        }
        case 0x14: case 0x15:
            if ((a & 7) == 6) {
                const u8 v = screen_[at_ * 2 + plane_];
                at_ = (at_ + (mode_ & 0x40 ? 32 : 1)) & 0x1FFF;
                return v;
            }
            return 0;
        case 0x16: return (a & 0xFF00) == 0x5A00 ? 3 : 0; // there's a cartridge
        default: return 0;
    }
}

void Gamate::write(uint16_t a, uint8_t v) {
    tick();
    if (a < 0x2000) { ram_[a & 0x3FF] = v; return; }
    if (a >> 10 == 0x10) {
        reg_[a & 15] = v;
        if ((a & 15) == 13) { step_ = 0; turn_ = 0; held_ = false; envelope_ = 0; }
        return;
    }
    if (a == 0xC000) { if (rom_.size() > 0x8000) bank_ = v; return; }
    if (a == 0x8000) { if (rom_.size() > 0x10000) low_ = v; return; } // several games in one
    if (a < 0x5000 || a >= 0x5800) return;
    switch (a & 7) {
        case 1: mode_ = v; break;
        case 2: scrollX_ = v; break;
        case 3: scrollY_ = v; break;
        case 4: plane_ = v >> 7; at_ = (at_ & 0x1FE0) | (v & 31); break;
        case 5: at_ = (at_ & 31) | v << 5; break;
        case 7: screen_[at_ * 2 + plane_] = v; at_ = (at_ + (mode_ & 0x40 ? 32 : 1)) & 0x1FFF; break;
        default: break;
    }
}

void Gamate::render(u32 y) {
    static const u32 shades[4] = {0x6BA64A, 0x437A63, 0x255955, 0x12424C};
    u32 row, left = scrollX_;
    if (scrollY_ < 200) {
        row = (y + scrollY_) % 200;
        if ((mode_ & 0x20) && y < 16) { row = 0xD0 + y; left = 0; } // a part that stays still
    } else if (scrollY_ & 8) row = 0;
    else if (y <= (scrollY_ & 7u)) { row = 0xF8 + y + 7 - (scrollY_ & 7u); left = 0; }
    else row = y;
    u32* const out = &frame_[y * 160];
    for (u32 x = 0; x < 160; x++) {
        const u32 at = (left + x) & 255, i = (row * 32 + at / 8) * 2, bit = 7 - (at & 7);
        u32 c = (screen_[i & 0x3FFF] >> bit & 1u) | (screen_[(i + 1) & 0x3FFF] >> bit & 1u) << 1;
        if (mode_ & 0x10) c = c >> 1 | (c & 1) << 1;
        out[x] = shades[mode_ & 0x80 ? 0 : c];
    }
}

// An AY-3-8910 at half the processor's clock. It counts once every 8 of its own clocks: 16 of these.
void Gamate::sound() {
    static const int loud[16] = {0, 137, 200, 291, 431, 632, 897, 1470, 1758, 2794, 3943, 4998, 6485, 8265, 10252, 12600};
    for (u32 i = 0; i < 3; i++) if (++tone_[i] >= std::max(1u, reg_[i * 2] | (reg_[i * 2 + 1] & 15u) << 8)) { tone_[i] = 0; high_[i] = !high_[i]; }
    if (++noise_ >= std::max(1u, reg_[6] & 31u) * 2) { noise_ = 0; shift_ = shift_ >> 1 | ((shift_ ^ shift_ >> 3) & 1) << 16; }
    if (!held_ && ++envelope_ >= std::max(1u, reg_[11] | static_cast<u32>(reg_[12]) << 8) * 2) {
        envelope_ = 0;
        if (++step_ == 16) { // the end of a ramp: what next depends on its shape
            const u8 shape = reg_[13];
            step_ = 0;
            turn_ ^= 1;
            if (!(shape & 8) || (shape & 1)) held_ = true;
        }
    }
    int ramp;
    const u8 shape = reg_[13];
    if (held_) ramp = !(shape & 8) ? 0 : ((shape & 4) != 0) != ((shape & 2) != 0) ? 15 : 0;
    else { const bool up = ((shape & 4) != 0) != ((shape & 2) && turn_); ramp = up ? step_ : 15 - step_; }
    int v[3];
    for (int i = 0; i < 3; i++) {
        const bool on = (high_[i] || (reg_[7] >> i & 1)) && ((shift_ & 1) || (reg_[7] >> (i + 3) & 1));
        v[i] = on ? loud[reg_[8 + i] & 16 ? ramp : reg_[8 + i] & 15] : 0;
    }
    mixer_.add(v[0] + v[2] / 2, v[1] + v[2] / 2, audio_);
}

template <class S> void Gamate::state(S& s) {
    cpu_.state(s);
    s.block(ram_, sizeof ram_); s.block(screen_, sizeof screen_); s(reg_);
    s(clock_); s(frames_); s(at_); s(mode_); s(plane_); s(scrollX_); s(scrollY_); s(low_); s(bank_);
    s(tone_); s(noise_); s(shift_); s(envelope_);
    for (bool& b : high_) s(b);
    s(held_); s(step_); s(turn_);
    mixer_.state(s);
    if constexpr (std::is_same_v<S, StateReader>) // no further from the apps' frames than an instruction or two
        s.must(frames_ < u64(1) << 40 && clock_ + 1000 > frames_ * CLOCK / 60 && clock_ < frames_ * CLOCK / 60 + 1000 && at_ < 0x2000 && plane_ < 2 && step_ < 16 && turn_ < 2);
}

} // namespace gpem
