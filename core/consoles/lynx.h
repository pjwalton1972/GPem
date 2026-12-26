// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Atari Lynx (1989): a 65SC02 at up to 4 MHz, 64 KB of RAM, 160x102 in 16 colours of 4096, and two chips:
// Suzy, which draws sprites of any size and does sums, and Mikey, which has the timers, the sound and the screen.
// The hardware is as Epyx and Atari documented it, with what Keith Wilkins' Handy and MAME's authors found since.
// Its 512-byte start-up ROM is ours: see boot().
#pragma once
#include "../console.h"
#include "m6502.h"

namespace gpem {

class Lynx final : public Console, private Bus6502 {
public:
    explicit Lynx(std::vector<u8> file);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | L | R | START; } // L and R are its option buttons, and Start is Pause
    u8 peek(u16 a) const { return ram_[a]; } // for tests

private:
    static constexpr u32 CLOCK = 16000000;
    struct Cart { std::vector<u8> bank[4]; u32 page[2] = {}; int turn = 0; bool halves = false, bare = false; }; // bank: 0, 1, and their second halves
    static Cart open(const std::vector<u8>& file);
    Lynx(const std::vector<u8>& file, Cart cart);

    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    void pass(u32 clocks);
    void microsecond();
    void ask(int which) { flags_ |= static_cast<u8>(1 << which); cpu_.irqLine = true; }

    // The start-up ROM
    void boot(u16 at);
    void loader();

    // Mikey
    u8 mikey(u32 r);
    void setMikey(u32 r, u8 v);
    struct Timer { u8 from = 0, how = 0, count = 0; bool done = false, out = false; };
    bool count(Timer& t, bool linked);
    void serial();
    void line();
    void voice(int i);

    // Suzy
    u8 suzy(u32 r);
    void setSuzy(u32 r, u8 v);
    u8 cartByte(int bank);
    void multiply();
    void divide();
    void sprites();
    void sprite(u16 at);
    void dot(int x, int y, int pen);
    u32 bits(int n);
    int startLine();
    bool pen(int& p); // the next on the line; false at its end
    u8 mem(u16 a) { work_++; return ram_[a]; }
    u16 mem16(u16 a) { const u8 lo = mem(a); return static_cast<u16>(lo | mem(static_cast<u16>(a + 1)) << 8); }

    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    Cart cart_;
    M6502 cpu_{this};
    u8 ram_[0x10000] = {};
    u64 clock_ = 0, frames_ = 0;
    u32 part_ = 0;              // clocks into this microsecond
    u32 micro_ = 0;
    u8 map_ = 0;                // which of the chips and the ROM are out of the way
    u8 last_ = 0;               // the page last used
    bool asleep_ = false;
    u32 owed_ = 0;              // clocks that the screen has kept the processor waiting
    u32 busy_ = 0;              // how much longer Suzy will want, in clocks

    u8 flags_ = 0;              // interrupts
    Timer timer_[12];           // 8 to 11 are the voices'
    struct Voice { int8_t volume = 0; u8 feedback = 0; int out = 0; u16 shift = 0; } voice_[4];
    u8 loud_[4] = {}, pan_ = 0, off_ = 0;
    u8 ways_ = 0, port_ = 0, power_ = 0, display_ = 0;
    u16 screen_ = 0, from_ = 0; // where the picture is, and where in it the next line is
    u8 green_[16] = {}, blueRed_[16] = {};
    bool rest_ = false;
    u8 linkHow_ = 0, linkOut_ = 0, linkIn_ = 0;
    int linkLeft_ = 0, linkBits_ = 0;
    bool linkReady_ = false;
    u8 block_ = 0;              // of the cartridge
    u32 at_ = 0;                // and where in it

    u16 word_[64] = {};         // Suzy's, from 0x00 to 0x7F
    bool negative_[2] = {}, overflow_ = false;
    u8 system_ = 0, enabled_ = 0, go_ = 0;
    u8 pens_[16] = {};

    // While drawing
    int work_ = 0;              // memory used
    u32 bitsHeld_ = 0, bitsLeft_ = 0;
    int bitsIn_ = 0, repeat_ = 0, kind_ = 0, depth_ = 1, colour_ = 0, type_ = 0, number_ = 0, hit_ = 0, lastByte_ = -1;
    u16 data_ = 0;
    bool collide_ = false, seen_ = false;

    Mixer mixer_{250000};
};

} // namespace gpem
