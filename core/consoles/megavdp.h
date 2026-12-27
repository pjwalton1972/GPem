// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The picture of the Mega Drive.  A line is 210 slots, or 171 when the picture's 256 dots across, and
// in each it can get at its memory once: for the picture, or for whoever's writing.  Its time is that of
// the crystal: 3420 to a line.
#pragma once
#include "../arm9.h"

namespace gpem {

class MegaVdp {
public:
    static constexpr u32 LINE = 3420, WIDTH = 320, MOST = 480;
    struct Source { virtual ~Source() = default; virtual u16 fetch(u32 a) = 0; }; // where DMA reads from
    explicit MegaVdp(Source& s) : source_(s) {}
    bool pal = false;
    void reset();
    void run(u64 to);
    u64 wake() const;           // when it might next interrupt
    int level() const { return (frameInt_ && reg_[1] & 0x20) ? 6 : (lineInt_ && reg_[0] & 0x10) ? 4 : 0; }
    void taken(int level) { if (level == 6) frameInt_ = false; else lineInt_ = false; }
    u64 pictureEnd() const { return ended_; } // when the last picture did, which is when the Z80 is told

    // Those that can make the processor wait say until when; run() to now first
    u64 data(u16 v);
    u64 control(u16 v);
    u64 data(u16* v);
    u16 status();
    u16 counters() const;

    bool done = false;          // a picture's finished: for whoever wants it to clear
    u32 height() const { return doubled() ? tall() * 2 : tall(); }
    u32 width() const { return wide_ ? 320 : 256; }
    u32 widthOf(u32 y) const { return widths_[y]; }
    const u16* line(u32 y) const { return dots_ + y * WIDTH; }
    static u32 rgb(u16 c);      // of what's in those

    template <class S> void state(S& s) {
        s.block(vram_, sizeof vram_); s(cram_); s(vsram_); s(reg_); s(sat_); s(from_); s(line_); s(slot_); s(wide_); s(address_); s(code_); s(second_);
        for (Entry& e : fifo_) { s(e.value); s(e.address); s(e.code); }
        s(head_); s(count_); s(half_); s(dma_); s(filling_); s(copied_); s(want_); s(buffer_); s(frameInt_); s(lineInt_); s(over_); s(hit_); s(full_); s(odd_); s(left_); s(ended_);
        s(lineA_); s(lineB_); s(sprites_); s(index_); s(composed_); s(coloured_); s(scroll_); s(done); s(widths_);
        s.block(reinterpret_cast<u8*>(dots_), sizeof dots_);
        if (line_ >= lines()) line_ = 0;
        if (slot_ >= slots()) slot_ = 0;
        head_ &= 3; if (count_ > 4) count_ = 0;
        if (composed_ > WIDTH) composed_ = 0;
        if (coloured_ > WIDTH) coloured_ = 0;
        for (u16& w : widths_) if (w != 256 && w != 320) w = 320;
        for (u8& i : index_) i &= 0xFF;
    }

private:
    struct Entry { u16 value, address; u8 code; };
    u32 lines() const { return pal ? 313 : 262; }
    u32 slots() const { return wide_ ? 210 : 171; }
    u32 tall() const { return reg_[1] & 8 ? 240 : 224; }
    bool doubled() const { return (reg_[12] & 6) == 6; }
    bool shown() const { return reg_[1] & 0x40; }
    bool resting() const { return line_ >= tall() || !shown(); } // nothing's being drawn, so the slots are free
    u64 time() const;           // of the slot that's next
    u64 step();                 // does it, and says when it was
    void begin();               // a line
    void access();              // a slot that's free
    void store(const Entry& e);
    void byte(u32 a, u8 v);
    void counted();             // one less for DMA to do
    void fetch(u32 pair);       // sixteen dots of each layer
    void compose(u32 column);
    void colour(u32 to);
    void sprites();
    u16 word(u32 a) const { return static_cast<u16>(vram_[a & 0xFFFE] << 8 | vram_[(a & 0xFFFE) + 1]); }
    void cells(u8* to, u16 name, u32 row) const; // eight dots
    u32 hslot() const;

    Source& source_;
    u8 vram_[0x10000] = {};
    u16 cram_[64] = {}, vsram_[40] = {};
    u8 reg_[32] = {}, sat_[640] = {};
    u64 from_ = 0;              // when this line began
    u32 line_ = 0, slot_ = 0;
    bool wide_ = false;
    u16 address_ = 0;
    u8 code_ = 0;
    bool second_ = false;
    Entry fifo_[4] = {};
    u8 head_ = 0, count_ = 0;
    bool half_ = false, dma_ = false, filling_ = false, copied_ = false, want_ = false;
    u16 buffer_ = 0;
    bool frameInt_ = false, lineInt_ = false, over_ = false, hit_ = false, full_ = false, odd_ = false;
    u8 left_ = 0;               // lines until it interrupts
    u64 ended_ = 0;
    u8 lineA_[16 + WIDTH + 32] = {}, lineB_[16 + WIDTH + 32] = {}, sprites_[WIDTH] = {}, index_[WIDTH] = {};
    u32 composed_ = 0, coloured_ = 0;
    u16 scroll_[2] = {};
    u16 widths_[MOST] = {};
    u16 dots_[WIDTH * MOST] = {}; // colours, and whether in shadow (512) or lit (1024)
};

} // namespace gpem
