// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The picture of the Master System and Game Gear, and of the SG-1000, whose chip theirs grew from.  Drawn a dot at a time and only when something
// looks or changes.  Its time is in thirds of a processor cycle: two to a dot, 684 to a line.
#pragma once
#include "../arm9.h"

namespace gpem {

class SegaVdp {
public:
    static constexpr u32 LINE = 684, WIDTH = 256, MOST = 240;
    bool gear = false, pal = false; // whose colours, and how many lines
    bool first = false;             // the SG-1000's: Texas Instruments' TMS9918A
    void reset();
    void run(u64 to);          // up to then
    u64 wake() const { return now_ + (at_ < 4 ? 4 : LINE) - at_; } // when it next has something to say, if left alone
    bool interrupts() const { return (frameInt_ && reg_[1] & 0x20) || (lineInt_ && reg_[0] & 0x10); }
    u8 data();
    u8 status();
    void data(u8 v);
    void control(u8 v);
    u8 lineCounter() const;
    u8 dotCounter() const;
    u32 height() const { return tall_; }
    bool done = false;         // a picture's finished: for whoever wants it to clear
    u32 dot(u32 x, u32 y) const { const u32 c = dots_[y * WIDTH + x]; return (c >> 8) * 0x110000 | (c >> 4 & 15) * 0x1100 | (c & 15) * 0x11; } // of that; 0xRRGGBB
    template <class S> void state(S& s) {
        s(vram_); s(cram_); s(reg_); s(line_); s(at_); s(drawn_); s(met_); s(now_); s(address_); s(code_); s(second_); s(buffer_); s(low_);
        s(frameInt_); s(lineInt_); s(over_); s(hit_); s(late_); s(left_); s(scrollX_); s(scrollY_); s(tall_); s(sprites_); s(done);
        s.block(reinterpret_cast<u8*>(dots_), sizeof dots_);
        for (u32 i = 0; i < 32; i++) colour(i);
        if (line_ >= 313) line_ = 0;
        if (at_ >= LINE) at_ = 0;
        if (drawn_ > WIDTH) drawn_ = 0;
        if (met_ > WIDTH) met_ = 0;
        address_ &= 0x3FFF; code_ &= 3;
        if (tall_ != 192 && tall_ != 224 && tall_ != 240) tall_ = 192;
    }

private:
    static constexpr u32 FIRST = 60, MEET = 74; // when a line's first dot comes, and when it's known if two sprites have met there
    u32 lines() const { return pal ? 313 : 262; }
    bool four() const { return reg_[0] & 4 && !first; }
    u8 counted(u32 line) const; // what the counter says on a line
    void begin();              // a line
    void find();               // its sprites
    void findOld();
    void draw(u32 to);
    void meet(u32 to);         // notes if two sprites have
    u32 old(u32 x) const;      // a dot of the TMS9918's kinds of picture
    void colour(u32 i);
    u8 vram_[0x4000] = {}, cram_[64] = {}, reg_[16] = {};
    u16 colours_[32] = {};
    u32 line_ = 0, at_ = 0, drawn_ = 0, met_ = 0;
    u64 now_ = 0;
    u16 address_ = 0;
    u8 code_ = 0;
    bool second_ = false;
    u8 buffer_ = 0, low_ = 0;   // low: half of a Game Gear's colour; or on the TMS9918A, the last sprite it got to
    bool frameInt_ = false, lineInt_ = false, over_ = false, hit_ = false, late_ = false;
    u8 left_ = 0xFF;           // lines until it interrupts
    u8 scrollX_ = 0, scrollY_ = 0;
    u32 tall_ = 192;
    u8 sprites_[WIDTH] = {};   // this line's: a colour, with 0x80 if two meet
    u16 dots_[WIDTH * MOST] = {};
};

// The Texas Instruments sound chip, as Sega had it made
class SegaSound {
public:
    bool first = false; // as Texas Instruments made it, for the SG-1000
    void reset();
    void write(u8 v);
    void sides(u8 v) { sides_ = v; } // the Game Gear's: noise and three notes, on the left and right
    void tick(std::vector<int16_t>& out, class Mixer& mixer); // sixteen of the processor's cycles
    void tick(int (&side)[2]);
    template <class S> void state(S& s) {
        s(period_); s(volume_); s(count_); for (bool& h : high_) s(h); s(noise_); s(shift_); s(latch_); s(sides_);
        for (u16& p : period_) p &= 1023;
        for (u8& v : volume_) v &= 15;
        noise_ &= 7; latch_ &= 7;
    }
private:
    u16 period_[3] = {}, count_[4] = {};
    u8 volume_[4] = {};
    bool high_[4] = {};
    u8 noise_ = 0, latch_ = 0, sides_ = 0xFF;
    u16 shift_ = 0x8000;
};

} // namespace gpem
