// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The PC Engine's picture: Hudson's HuC6270, which finds the dots, and HuC6260, which colours them.
// Its time is in the 21.5 MHz clock that everything there comes from: 1365 to a line.
#pragma once
#include "../arm9.h"
#include <algorithm>
#include <vector>

namespace gpem {

class Huc6270 {
public:
    static constexpr u32 LINE = 1365, WIDEST = 512, TALLEST = 242;
    void reset();
    void run(u64 to);
    u64 wake() const { return now_ + (next_ > at_ ? next_ - at_ : 0); }
    bool interrupt() const { return status_ & 0x3F; }
    u8 read(u32 a);              // 0 to 3
    void write(u32 a, u8 v);
    u8 colourRead(u32 a);        // the HuC6260's, 0 to 7
    void colourWrite(u32 a, u8 v);
    bool done = false;           // a picture's finished: for whoever wants it to clear
    u32 width() const { return wide_; }
    u32 height() const { return tall_; }
    const u16* line(u32 y) const { return &dots_[y * WIDEST]; } // nine bits each: green, red, blue
    u32 widthOf(u32 y) const { return widths_[y]; }
    template <class S> void state(S& s) {
        s.block(reinterpret_cast<u8*>(vram_), sizeof vram_);
        s.block(reinterpret_cast<u8*>(dots_), sizeof dots_);
        s(sprites_); s(palette_); s(reg_); s(widths_);
        s(which_); s(status_); s(buffer_); s(latch_); s(colour_); s(control_); s(copyAt_); s(copySprites_); s(copied_);
        s(now_); s(at_); s(next_); s(step_); s(line_); s(shown_); s(raster_); s(y_); s(yNew_); s(x_); s(active_); s(burst_); s(wide_); s(tall_); s(done);
        which_ &= 31; colour_ &= 511; step_ &= 3;
        for (u16& p : palette_) p &= 511;
        for (u16& d : dots_) d &= 511;
        for (u16& w : widths_) if (w < 8 || w > WIDEST) w = 256;
        if (at_ >= LINE) at_ = 0;
        if (next_ > LINE) next_ = LINE;
        if (line_ > 262) line_ = 0;
        if (shown_ > TALLEST) shown_ = 0;
        size(wide_, tall_);
    }

private:
    static void size(u32& w, u32& h) { if (w < 256 || w > WIDEST) w = 256; if (h != 224 && h != 240) h = 240; }
    u32 divide() const { return (control_ & 3) == 0 ? 4 : (control_ & 3) == 1 ? 3 : 2; } // of the clock, for a dot
    u32 top() const { return (reg_[12] & 31) + (reg_[12] >> 8) + 3; } // where the picture starts
    u32 deep() const { return (reg_[13] & 511) + 1u; }
    void event();
    void plan();                 // when the next is
    void ask(u8 bit) { status_ |= bit; }
    void blank();
    void draw();
    void sprites(u16* out, u32 w);
    void copy();
    void store(u16 v);
    void put(u16 a, u16 v) { if (a < 0x8000) vram_[a] = v; }
    u16 get(u16 a) const { return a < 0x8000 ? vram_[a] : 0; }
    u32 more() const { static constexpr u32 BY[4] = {1, 32, 64, 128}; return BY[reg_[5] >> 11 & 3]; }

    u16 vram_[0x8000] = {}, sprites_[256] = {}, palette_[512] = {};
    u16 reg_[32] = {};
    u8 which_ = 0, status_ = 0;
    u16 buffer_ = 0;             // read ahead
    u8 latch_ = 0;               // half a word, waiting
    u16 colour_ = 0;
    u8 control_ = 0;
    u64 copyAt_ = 0;             // when a copy will be done, if one's going
    bool copySprites_ = false;
    u64 copied_ = 0;             // and the sprites' own
    u64 now_ = 0;
    u32 at_ = 0, next_ = LINE;
    u8 step_ = 0;
    u32 line_ = 0, shown_ = 0;
    u16 raster_ = 0, y_ = 0;
    bool yNew_ = false;
    u16 x_ = 0;
    bool active_ = false, burst_ = true;
    u32 wide_ = 256, tall_ = 240;
    u16 widths_[TALLEST] = {};
    u16 dots_[WIDEST * TALLEST] = {};
};

} // namespace gpem
