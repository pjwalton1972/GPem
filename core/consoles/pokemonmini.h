// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Nintendo Pokémon Mini (2001): an S1C88 at 4 MHz, 4 KB, 96x64 in black and white, 72 times a second, with a chip that
// draws a map and 24 sprites, a buzzer, a motor that shakes it, a sensor that knows when you do, and somewhere to save.
// Follows the documents that Team Pokemé and others worked out, JustBurn's PokeMini and Bryon Vandiver's minimon.
#pragma once
#include "../console.h"
#include "s1c88.h"

namespace gpem {

class PokemonMini final : public Console, private Bus88 {
public:
    explicit PokemonMini(std::vector<u8> file);
    static bool mine(const std::vector<u8>& d) { return d.size() > 0x21D0 && d[0x2100] == 'M' && d[0x2101] == 'N'; }
    void reset() override;
    void runFrame() override;
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | R | L | START; }
    bool shakes() const override { return true; }
    bool rumble() const override { return shook_; }
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;

private:
    static constexpr int WIDE = 96, HIGH = 64;
    enum Ask { COPIED = 3, DRAWN = 4, TIMER2 = 5, TIMER1 = 7, TIMER3 = 9, PIVOT = 10, HZ32 = 11, HZ8, HZ2, HZ1, SHAKE = 16, KEYS = 0x1C };
    struct Timer { u8 flags[2] = {}; u16 preset = 0xFFFF, pivot = 0, count = 0xFFFF; };

    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    u8 port(u32 a);
    void setPort(u32 a, u8 v);
    void ask(int which);
    bool take();
    void tick(); // four clocks
    void count(int timer, int half);
    void clockTimer(int timer, bool crystal, u32 now);
    void picture();
    void draw();
    void refresh();
    void lcdCommand(u8 v);
    void lcdWrite(u8 v);
    void lines(); // to the EEPROM
    void setTime();

    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    S1c88 cpu_{this};
    u32 mask_;
    u8 ram_[0x1000] = {}, io_[256] = {};
    u8 bus_ = 0;                  // what was last on it, for places with nothing there
    u8 priority_[3] = {}, enabled_[4] = {}, asked_[4] = {};
    u32 owed_ = 0, slow_ = 0;     // towards the next picture's worth of cycles; and the next tick of the 32768 Hz crystal
    int stalled_ = 0;

    Timer timer_[3];
    u32 fast_ = 0, crystal_ = 0;  // what they count
    u16 hz256_ = 0;
    u32 seconds_ = 0, part_ = 0;

    int line_ = 1, across_ = 0;   // the picture chip's counter
    u8 turn_ = 0, at_[2] = {};    // which picture of how many it draws, and how far over the map it looks

    u8 lcd_[9][132] = {}, seen_[WIDE * HIGH] = {}; // and the last four pictures, a bit each
    u8 page_ = 0, column_ = 0, latch_ = 0, contrast_ = 0x1F, first_ = 0;
    bool contrastNext_ = false, backwards_ = false, upsideDown_ = false, allOn_ = false, inverse_ = false, on_ = false, holding_ = false;

    std::vector<u8> eeprom_;
    bool shook_ = false, shaking_ = false; // in the last frame, and in this one
    bool data_ = true, clock_ = true, reply_ = true; // the two wires, and whether the EEPROM lets go of the data one
    u8 mode_ = 0, shift_ = 0;
    int bit_ = 0;
    u16 address_ = 0;

    u16 keys_ = 0;
    Mixer mixer_{1000000};
};

} // namespace gpem
