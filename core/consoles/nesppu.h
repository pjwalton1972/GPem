// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The NES's picture, a dot at a time, with every fetch where the real one makes it: some cartridges
// count them, and programs change things in the middle of a line.
#pragma once
#include "../arm9.h"
#include <cstring>

namespace gpem {

class NesCart;

class NesPpu {
public:
    static constexpr u32 WIDTH = 256, HEIGHT = 240;
    explicit NesPpu(NesCart& cart) : cart_(cart) {}
    bool pal = false;
    void reset();
    void dot();                 // on by one
    u8 read(u32 r);             // 0 to 7
    void write(u32 r, u8 v);
    bool nmi() const { return blank_ && ctrl_ & 0x80; }
    bool done = false;          // a picture's finished: for whoever wants it to clear
    const u16* picture() const { return dots_; }  // each a colour, and the three emphasis bits above it
    static const u32* colours(); // all 512 of those; 0xRRGGBB
    u32 line() const { return line_; }
    template <class S> void state(S& s) {
        s(ctrl_); s(mask_); s(shown_); s(earlier_); s(settle_); s(blank_); s(over_); s(hit_); s(soon_);
        s(v_); s(t_); s(fine_); s(second_); s(wait_); s(next_);
        s(line_); s(dot_); s(odd_); s(clock_); s(buffer_); s(bus_); s(busAt_);
        s(name_); s(attribute_); s(low_); s(high_); s(shift_); s(address_);
        s(oam_); s(second2_); s(oamAt_); s(oamBus_); s(put_); s(copying_); s(full_); s(spare_); s(wrapped_); s(zeroNext_); s(zeroNow_);
        s(units_); s(count_); s(sprites_); s(palette_); s(done);
        s.block(reinterpret_cast<u8*>(dots_), sizeof dots_);
        v_ &= 0x7FFF; t_ &= 0x7FFF; fine_ &= 7; address_ &= 0x3FFF;
        if (line_ >= 312) line_ = 0;
        if (dot_ > 340) dot_ = 0;
        put_ &= 31; copying_ &= 3; spare_ &= 3;
        if (count_ > 8) count_ = 0;
        for (u8& p : palette_) p &= 63;
        for (u16& d : dots_) d &= 511;
    }

private:
    u32 last() const { return pal ? 311 : 261; }
    bool drawing() const { return shown_ & 0x18; }
    bool busy() const { return drawing() && (line_ < 240 || line_ == last()); }
    void start();
    void work(bool seen);
    void fetch();               // for the tiles
    void evaluate();
    void sprites();
    void line();                // sprites into this line's dots
    void pixel();
    void nextX() { if ((v_ & 31) == 31) v_ = static_cast<u16>((v_ & ~31) ^ 0x400); else v_++; }
    void nextY();
    void turn();                // after the program's looked at 2007
    void put(u32 a);            // an address on the bus
    u8 get(int kind);
    void refresh(u8 v, u8 bits);
    u8 decayed();

    NesCart& cart_;
    u8 ctrl_ = 0, mask_ = 0, shown_ = 0, earlier_ = 0, settle_ = 0; // shown: the mask, a dot later; and earlier, one later still
    bool blank_ = false, over_ = false, hit_ = false, soon_ = false;
    u16 v_ = 0, t_ = 0;
    u8 fine_ = 0;
    bool second_ = false;
    u8 wait_ = 0;               // dots until next_ is where it draws from
    u16 next_ = 0;
    u32 line_ = 0, dot_ = 0;
    bool odd_ = false;
    u64 clock_ = 0;
    u8 buffer_ = 0, bus_ = 0;
    u64 busAt_[8] = {};         // when each bit of what's left on the bus was put there
    u8 name_ = 0, attribute_ = 0, low_ = 0, high_ = 0;
    u64 shift_ = 0;             // sixteen dots: two bits of pattern and two of colour, each in its own sixteen
    u16 address_ = 0;
    u8 oam_[256] = {}, second2_[32] = {}, oamAt_ = 0, oamBus_ = 0;
    u8 put_ = 0, copying_ = 0, spare_ = 0;
    bool full_ = false, wrapped_ = false, zeroNext_ = false, zeroNow_ = false;
    struct Unit { u8 x = 0, how = 0, low = 0, high = 0; } units_[8];
    u8 count_ = 0;
    u8 sprites_[WIDTH] = {};    // a colour, 0x20 if it's behind, 0x40 if it's the first
    u8 palette_[32] = {};
    u16 dots_[WIDTH * HEIGHT] = {};
};

} // namespace gpem
