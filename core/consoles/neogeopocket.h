// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SNK Neo Geo Pocket (1998) and Neo Geo Pocket Color (1999): a TLCS-900/H at 6.144 MHz, a Z80 at half that for the
// sound, 160x152, two layers and 64 sprites, and cartridges of flash memory that games save in.
// Games ask its BIOS for things all the time. SNK's isn't used: what it does for them is done here.
// Follows MAME, and Mednafen as libretro has it, which was NeoPop.
#pragma once
#include "../console.h"
#include "tlcs900.h"
#include "z80.h"

namespace gpem {

class NeoGeoPocket final : public Console, private Bus900, private Z80Bus {
public:
    NeoGeoPocket(std::vector<u8> file, bool colour);
    static bool mine(const std::vector<u8>& d) { return good(d) && d[0x23] != 0x10; }
    static bool mineColour(const std::vector<u8>& d) { return good(d) && d[0x23] == 0x10; }
    void reset() override;
    void runFrame() override;
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | START; }
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;

private:
    static constexpr int WIDE = 160, HIGH = 152, LINE = 515;
    static constexpr u32 CLOCK = 6144000;
    enum Ask { ALARM, VBLANK, SOUND, T0, T1, T2, T3, LINK0, LINK1, D0, D1, D2, D3, ASKS };
    static bool good(const std::vector<u8>& d);

    // For the main processor
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    void software(int n) override;
    void trap(uint32_t at) override;
    u8 port(u32 a);
    void setPort(u32 a, u8 v);
    // For the Z80
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t) override { return 0; }
    void out(uint16_t, uint8_t) override { ring_ = false; }

    int step();
    void pass(int clocks);
    void ask(int which);
    bool take(); // an interrupt, if there's one to
    void move(int channel);
    void tick(int timer);
    void endLine();

    // Screen
    void drawLine();
    void pattern(int x, u32 cell, int row, int palette, int depth);
    u32 shade(u32 v) const { return ((v & 15) << 16 | (v >> 4 & 15) << 8 | (v >> 8 & 15)) * 17; }
    bool grey() const { return video_[0x7E2] & 0x80; }

    // Sound
    void chip(int side, u8 v);
    void sound();

    // The cartridge
    void flash(int chip, u32 a, u8 v);
    void block(int chip, u32 a, u32& start, u32& length) const;
    u8 kind(int chip) const;
    void put(u32 at, u8 v);
    void erase(int chip, u32 a);
    static s64 now(int part);

    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    bool colour_;
    Tlcs900 cpu_{this};
    Z80 z80_{this};
    std::vector<u8> cart_;          // as it is now
    std::vector<bool> touched_;     // each 256 bytes that games have written to
    std::vector<u8> bios_;
    u8 ram_[0x4000] = {}, video_[0x4000] = {}, io_[256] = {};
    u32 asked_ = 0;
    int over_ = 0, line_ = 0, across_ = 0;
    int ahead_ = 0, slow_ = 0, stolen_ = 0; // clocks of code that's been read before it's needed; that this instruction has waited for the screen; and that the DMA has had
    u32 scale_ = 0;                 // what the timers count
    u8 timer_[4] = {};
    bool flip_ = false;             // timer 3's output, which rings the Z80
    bool zOn_ = false, ring_ = false, chipOn_ = false;
    int zLeft_ = 0;
    u8 between_ = 0;                // the byte that both processors can see
    u8 step_[2] = {}, order_[2] = {}; // how far through a command each flash chip is
    u8 now_[0x40] = {}, back_ = 0, outside_ = 0; // the screen's settings, as this line has them

    int part_ = 0;                  // cycles towards the next step of sound
    int period_[4] = {}, wait_[4] = {};
    u8 loud_[2][4] = {}, chosen_[2] = {}, hiss_ = 0, high_ = 0;
    u16 noise_ = 0x4000;
    u8 dac_[2] = {0x80, 0x80};
    Mixer mixer_{CLOCK / 32};

    // While drawing
    u32* out_ = nullptr;
    u8 depth_[WIDE] = {};
};

} // namespace gpem
