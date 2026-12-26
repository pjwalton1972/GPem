// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Watara Supervision (1992): 65C02 at 4 MHz, 8 KB of RAM, 8 KB for the screen, 160x160 in four
// greys. The hardware is as documented by Kevin Horton, Peter Trauner and the MAME team.
#pragma once
#include "../console.h"
#include "m6502.h"

namespace gpem {

class Supervision final : public Console, private Bus6502 {
public:
    explicit Supervision(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;

private:
    static constexpr u32 CLOCK = 4000000, FRAME = 65536, STEP = 16; // STEP: clocks to each step of the sound
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    void tick();
    void interrupts();
    void sound();
    void render();
    u8 cartridge(u32 bank, u32 a) const { return rom_[(bank * 0x4000 + (a & 0x3FFF)) % rom_.size()]; }
    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    M6502 cpu_{this};
    u8 ram_[0x2000] = {}, screen_[0x2000] = {}, reg_[0x40] = {};
    u64 clock_ = 0, frames_ = 0; // frames: of the apps' sort
    u32 timer_ = 0;
    bool timerDone_ = false, dmaDone_ = false;
    struct Tone { u32 at = 0; int left = 0; } tone_[2]; // left: frames still to sound for
    struct { u32 at = 0; int left = 0; u16 shift = 1; } noise_;
    struct { u32 at = 0, clocks = 0; bool on = false; } dma_;
    Mixer mixer_{CLOCK / STEP};
};

} // namespace gpem
