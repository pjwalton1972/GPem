// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Bit Corporation Gamate (1990): 65C02 at 2.2 MHz, 1 KB of RAM, 16 KB for the screen, 160x150 in
// four greens, and the sound of an AY-3-8910. The hardware is as documented by Kevin Horton, Peter
// Trauner and the MAME team. Its start-up ROM is ours: see gamate_bios.s.
#pragma once
#include "../console.h"
#include "m6502.h"

namespace gpem {

class Gamate final : public Console, private Bus6502 {
public:
    explicit Gamate(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;

private:
    static constexpr u32 CLOCK = 2216500, LINE = 243, LINES = 150, STEP = 16;
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    void tick();
    void sound();
    void render(u32 y);
    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    M6502 cpu_{this};
    u8 ram_[0x400] = {}, screen_[0x4000] = {}; // the screen's two planes are side by side
    u64 clock_ = 0, frames_ = 0;
    u32 at_ = 0;                               // where in the screen's memory
    u8 mode_ = 0, plane_ = 0, scrollX_ = 0, scrollY_ = 0, low_ = 0, bank_ = 1;
    // The sound chip
    u8 reg_[16] = {};
    u32 tone_[3] = {}, noise_ = 0, shift_ = 1, envelope_ = 0;
    bool high_[3] = {}, held_ = true;
    u8 step_ = 0, turn_ = 0;
    Mixer mixer_{CLOCK / STEP};
};

} // namespace gpem
