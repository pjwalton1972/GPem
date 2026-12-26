// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Bandai WonderSwan (1999) and WonderSwan Color (2000): a V30MZ at 3.072 MHz, 224x144, two layers and 128
// sprites, four voices, and games that are played with the console flat or on its end.
// Follows the WStech document, MAME, and Mednafen as libretro has it, checked with Fredrik Ahlström's test
// programs, which were run on real ones. Its start-up ROM isn't used: we begin as it leaves things.
#pragma once
#include "../console.h"
#include "v30mz.h"

namespace gpem {

class WonderSwan final : public Console, private BusV30 {
public:
    WonderSwan(std::vector<u8> file, bool colour);
    static bool mine(const std::vector<u8>& d) { return good(d) && !(label(d).colour & 1); }
    static bool mineColour(const std::vector<u8>& d) { return good(d) && label(d).colour & 1; } // it won't start in the first one
    void reset() override;
    void runFrame() override;
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | L | R | X | Y | START; }
    std::string names() const override;
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;
    u8 peek(u16 a) const { return ram_[a]; } // for tests

private:
    static constexpr u32 CLOCK = 3072000;
    static constexpr int WIDE = 224, HIGH = 144;
    struct Label { u8 colour = 0, save = 0, ways = 0, clock = 0; };
    static bool good(const std::vector<u8>& d);
    static Label label(const std::vector<u8>& d);
    static std::vector<u8> whole(std::vector<u8> d); // to a power of two

    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    uint8_t vector() override;
    void pass(int cycles);
    void ask(int which) { asked_ |= static_cast<u8>(1 << which) & io_[0xB2]; look(); }
    void look(); // whether there's an interrupt to tell the processor of
    bool full() const { return colour_ && io_[0x60] & 0x80; } // in its colour mode
    u8 keys() const;

    // Screen
    void beginLine();
    static bool count(u16& now, u16 from, u8 how);
    void drawLine();
    void layer(u8* line, u8* front, int map, u8 sx, u8 sy, const u8* where);
    void tile(u8 (&dots)[8], u32 number, int row, bool bank, bool flipX, bool flipY) const;
    u32 shade(u8 dot) const;

    // Sound
    void sound();
    void soundDma();
    void feed(u8 v);
    int hyper(u8 v) const;
    void copy();

    // The chips that keep things, of 16-bit words
    struct Keeper {
        u16 command = 0, input = 0, output = 0;
        bool done = false, unlocked = false, locked = false; // locked: the owner's details
        int busy = 0;
        u8 in(int port, bool cart) const;
        void out(int port, u8 v, std::vector<u8>& words, bool cart);
    };
    // The clock
    void clockOut(u8 v);
    void clockData(u8 v);
    u8 clockIn();
    u8* clockNext();
    void clockRead();
    void clockSet();
    void clockTick();
    static s64 now();

    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    Label label_;
    bool colour_, upright_;         // on its end
    V30MZ cpu_{this, false};
    u8 ram_[0x10000] = {}, io_[256] = {};
    std::vector<u8> cart_, owner_;  // what the cartridge keeps, and the console
    std::vector<u8> ownerFirst_;
    u8 bank_[4] = {};
    int cycle_ = 0, line_ = 0;      // of the line, and which
    int owed_ = 0, over_ = 0;       // cycles that copying has taken, and that the last frame ran on for
    u8 asked_ = 0, held_ = 0, lastKeys_ = 0; // interrupts, those lines that stay up, and the buttons last seen
    u16 hTimer_ = 0, vTimer_ = 0;
    u8 sprites_[512] = {};
    int spriteCount_ = 0;
    int sending_ = 0;               // cycles until a byte has gone
    bool sendFull_ = false;

    int phase_[4] = {};             // cycles until a voice moves on
    u8 place_[4] = {};
    u16 noise_ = 0;
    int sweep_ = 0;
    int left_ = 0, right_ = 0;
    u32 dmaFrom_ = 0, dmaLeft_ = 0, dmaFirst_ = 0, dmaLength_ = 0;
    int dmaWait_ = 0, hyperWait_ = 0;
    u8 hyperIn_[2] = {};
    int hyperOut_[2] = {};
    bool hyperSide_ = false;
    Mixer mixer_{96000};

    Keeper mine_, theirs_;          // the console's, and the cartridge's
    s64 clock_ = 0, clockAhead_ = 0; // seconds, and how far from the device's own
    int second_ = 0, clockAt_ = 0, clockBusy_ = 0;
    u8 clockHow_ = 0, clockByte_ = 0, clockStatus_ = 0x40, clockRegs_[7] = {}, alarm_[2] = {};
    bool clockOn_ = false, clockReady_ = false, minute_ = false;
};

} // namespace gpem
