// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Tiger Game.com (1997): a Sharp SM8521 at 5.5 MHz, 200x160 in four greys with a touchscreen over it, 16 KB for the picture
// and 8 KB that a battery keeps; and a chip that copies blocks of picture about, two voices of 32 steps, noise, and samples.
// Follows Sharp's manual, Wilbert Pol's and Robbbert's driver in MAME, and what the authors of COMplete and of the MiSTer core
// have measured since. Its BIOS has the menu that games are started from, and most of what they're made with: there's an open
// one here, COMplete's, and Tiger's own is used if it's been given.
#pragma once
#include "../console.h"
#include "sm8500.h"

namespace gpem {

class GameCom final : public Console, private Bus8500 {
public:
    static constexpr const char* NAME = "Game.com";
    explicit GameCom(std::vector<u8> file); // empty: no cartridge, just the console
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    u32 has() const override { return 0xFFF & ~R; }
    bool touched() const override { return true; }
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;
    bool tigers() const { return tigers_; } // whose BIOS it's on

private:
    static constexpr int WIDE = 200, HIGH = 160;
    static constexpr u32 CLOCK = 5529600, PART = 3125, WHOLE = 3456; // a cycle is PART WHOLEths of a tick of the 5 MHz that all but the processor go by
    struct Timer { u32 part = 0; u8 how = 0, limit = 0, count = 0; };
    struct Voice { u32 part = 0; u8 step = 0; };

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    void setIo(u32 a, u8 v);
    u32 pins() const;
    void useBios(bool tigers);
    void pass(int cycles);
    void copy();
    void picture();
    void sound();
    int heard();
    void hurry();

    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override;
    template <class S> void state(S& s);

    Sm8500 cpu_{this};
    const u8* bios_ = nullptr;     // 4 KB inside the processor, then 256 KB beside it
    bool tigers_ = false;
    u8 ram_[0x400] = {}, vram_[0x4000] = {}, battery_[0x2000] = {};
    u32 bank_[4] = {};             // where in the BIOS, or 1 << 24 and where in the cartridge
    bool slot_ = false;            // the cartridge is the one that new banks come from

    u32 owed_ = 0, screen_ = 0;    // cycles, towards 1/60 s; and towards the next picture
    u32 busy_ = 0;                 // how much longer a copy would still be taking
    Timer timer_[2];
    u32 clock_ = 0, sending_ = 0;
    u32 off_ = 0;                  // for how long the screen's been off

    Voice voice_[3];               // the last is noise
    u16 noise_ = 0x7FFF;
    u32 quiet_ = 0;                // cycles since the last sample was set
    int was_ = 0, ease_ = 0;       // takes the thump out of samples' beginnings and ends
    u32 wait_ = 0;

    u8 start_ = 0;                 // hurrying to the cartridge: and what to put back
    u8 settings_[8] = {};
    u8 asks_ = 0;                  // frames till a question's been answered
    Mixer mixer_{CLOCK / 16};
};

} // namespace gpem
