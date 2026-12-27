// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The picture of the Game Boy, the Game Boy Color and the Mega Duck, a dot at a time: 160x144 from a background, a window
// over it, and sprites, ten to a line. Registers are numbered as the Game Boy's are. When each thing happens in a line follows
// what the Pan Docs say, and Lior Halphon's SameBoy.
#pragma once
#include "../arm9.h"
#include <algorithm>
#include <cstring>

namespace gpem {

class DmgScreen {
public:
    enum Reg { LCDC = 0, STAT, SCY, SCX, LY, LYC, DMA, BGP, OBP0, OBP1, WY, WX };
    void reset();
    void dots(int n) { was_ = now_; for (int i = 0; i < n; i++) { const u8 had = asked; dot(); if (i) late |= asked & ~had & 2; } } // of 4194304 a second. What it asks for comes at once, and programs see the rest a little later
    u8 read(int reg) const;
    void write(int reg, u8 v);
    bool on() const { return reg_[LCDC] & 0x80; }
    u8 mode() const { return on() ? was_.mode : 0; }
    // What the processor may get at just now
    bool memoryRead() const { return !on() || !was_.read; }
    bool memoryWrite() const { return !on() || !was_.write; }
    bool spritesRead() const { return !on() || !was_.spritesRead; }
    bool spritesWrite() const { return !on() || !was_.spritesWrite; }
    void place(int line, int dot);      // where it's got to as the console starts

    bool colour = false, plain = false; // a Game Boy Color; and one with a Game Boy's cartridge in
    bool fast = false;                  // the processor's at double speed
    bool byPlace = false;               // the leftmost sprite's in front, as on a Game Boy, not the first
    u8 memory[2][0x2000] = {}, sprites[0xA0] = {};
    u8 colours[2][64] = {};             // the background's, and the sprites'
    u8 asked = 0;                       // interrupts since this was last cleared: 1 the picture's done, 2 something else that was asked for
    u8 early = 0;                       // those of them that a program can't see for another cycle, though they'll interrupt it
    u8 late = 0;                        // and that a halted one takes a cycle more to notice
    bool blanked = false;               // the end of a line has just come
    bool shown = false;                 // and of a picture: it's in here
    u16 picture[160 * 144] = {};        // a Game Boy's shades, 0 to 3, or 15 bits of colour

    template <class S> void state(S& s) {
        s(reg_); s.block(memory[0], sizeof memory); s(sprites); s(colours); s(asked); s(early); s(late); s(blanked); s(shown); s(fast); s(byPlace);
        s(t_); s(line_); s(ask_); s(compare_); s(wanted_); s(same_); s(skip_); s(first_); s(now_); s(was_);
        s(near_); s(count_); s(ending_); s(windowSeen_); s(windowAt_); s(shades_); s(turn_);
        for (Pen& p : pens_) { s(p.at); s(p.next); s(p.step); s(p.wait); s(p.tile); s(p.tileHow); s(p.low); s(p.high); s(p.across); s(p.have); s(p.drawing); s(p.window); s(p.ahead); s(p.over); s(p.windowLine); }
        s.block(reinterpret_cast<u8*>(const_cast<u16*>(picture)), sizeof picture);
        if (t_ < 0 || t_ > 455) t_ = 0;
        if (line_ < 0 || line_ > 153) line_ = 0;
        count_ = std::min<u8>(count_, 10);
        for (Seen* v : {&now_, &was_}) v->mode &= 3;
        for (u8& n : near_) n = std::min<u8>(n, 39);
        for (Pen& p : pens_) {
            if (p.at < -16 || p.at > 160) p.at = 0;
            p.next = std::min<u8>(p.next, 10); p.have = std::min<u8>(p.have, 8); p.step = std::min<u8>(p.step, 6); p.wait = std::min<u8>(p.wait, 6);
            for (Dot& d : p.ahead) { d.pen &= 3; d.how &= 0x8F; }
            for (Dot& d : p.over) { d.pen &= 3; d.how &= 0x9F; }
        }
    }

private:
    struct Dot { u8 pen = 0, how = 0, from = 0; }; // how: as the attributes have it
    // What programs see of where it's got to
    struct Seen { u8 mode = 0, line = 0, same = 0, read = 0, write = 0, spritesRead = 0, spritesWrite = 0; } now_, was_;
    struct Pen;
    void dot();
    void check(bool early = true);
    void visible();
    void blank();
    void begin(Pen& p);
    void draw(Pen& p);
    void finish();
    void fetch(Pen& p);
    void sprite(Pen& p, int i);
    void put(Pen& p);
    u16 seen(int which, u32 palette, u32 pen) const { const u8* p = &colours[which][palette * 8 + pen * 2]; return u16((p[0] | p[1] << 8) & 0x7FFF); }

    u8 reg_[12] = {};
    int t_ = 0, line_ = 0;              // dots into the line
    int8_t ask_ = -1;                   // the mode that might interrupt
    int compare_ = 0;                   // the line that's compared with LYC, or -1
    bool wanted_ = false, same_ = false;
    bool skip_ = false, first_ = false; // the first picture after switching on isn't shown, and its first line is odd

    u8 near_[10] = {}, count_ = 0;      // this line's sprites, from the left
    // What draws a line. There are two: the first goes ahead and says when the line will be done, which programs hear of
    // before the last dots are out; the second's are the ones that are seen
    struct Pen {
        int at = 0;                     // the next dot to come out
        u8 next = 0, step = 0, wait = 0;
        u8 tile = 0, tileHow = 0, low = 0, high = 0, across = 0, have = 0;
        bool drawing = false, window = false;
        Dot ahead[8], over[8];          // dots of the background and of sprites that are ready
        int windowLine = -1;
        void drop() { for (int i = 0; i < 7; i++) { ahead[i] = ahead[i + 1]; over[i] = over[i + 1]; } over[7] = Dot(); have--; }
    } pens_[2];
    static constexpr int BEHIND = 7;
    u8 shades_[3] = {}, turn_ = 0;      // the palettes as the picture has them, a moment after they're changed
    u8 ending_ = 0;                     // dots till a program sees the end of a line
    bool windowSeen_ = false;
    int windowAt_ = 999;                // on this line
};

} // namespace gpem
