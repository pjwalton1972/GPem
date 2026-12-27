// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "dmgscreen.h"

namespace gpem {

void DmgScreen::reset() {
    const bool c = colour, p = plain;
    *this = DmgScreen();
    colour = c;
    plain = p;
    byPlace = !c || p;
    if (c) std::memset(colours[0], 0xFF, sizeof colours[0]);
}

void DmgScreen::place(int line, int dot) {
    line_ = line;
    t_ = dot;
    now_.line = static_cast<u8>(line == 153 ? 0 : line);
    compare_ = now_.line;
    now_.mode = 1;
    ask_ = 1;
    skip_ = false;
    check();
    asked = early = late = 0;
    was_ = now_;
}

void DmgScreen::check(bool soon) {
    if (!on()) return;
    const u8 how = reg_[STAT];
    if (compare_ >= 0) same_ = compare_ == reg_[LYC];
    else if (!colour) same_ = false;
    now_.same = same_;
    const bool wants = ((how & 0x40) && same_) || ((how & 0x20) && ask_ == 2) || ((how & 0x10) && ask_ == 1) || ((how & 0x08) && ask_ == 0);
    if (wants && !wanted_) { asked |= 2; if (soon) early |= 2; }
    wanted_ = wants;
}

u8 DmgScreen::read(int r) const {
    if (r == STAT) return static_cast<u8>(0x80 | (reg_[STAT] & 0x78) | (was_.same ? 4 : 0) | mode());
    if (r == LY) return was_.line;
    return reg_[r];
}
void DmgScreen::write(int r, u8 v) {
    switch (r) {
        case LCDC:
            if ((reg_[LCDC] ^ v) & 0x80) {
                reg_[LCDC] = v;
                t_ = line_ = 0;
                now_.mode = 0;
                ending_ = 0;
                ask_ = -1;
                now_.line = 0;
                for (Pen& p : pens_) p = Pen();
                windowSeen_ = false;
                now_.read = now_.write = now_.spritesRead = now_.spritesWrite = 0;
                if (v & 0x80) { skip_ = first_ = true; t_ = 12; compare_ = 0; count_ = 0; check(); }
                else { wanted_ = same_ && (reg_[STAT] & 0x40); for (u16& p : picture) p = colour ? 0x7FFF : 0; shown = true; }
                was_ = now_;
                return;
            }
            reg_[LCDC] = v;
            return;
        case STAT:
            if (!colour && on()) { const int8_t was = ask_; reg_[STAT] = 0x78; if (ask_ == 3) ask_ = -1; check(); ask_ = was; } // for a moment it's as if all were asked for
            reg_[STAT] = v & 0x78;
            check();
            return;
        case LY: return;
        case LYC: reg_[LYC] = v; if (on()) { check(); was_.same = now_.same; } return;
        case BGP: case OBP0: case OBP1:
            if (on()) { if (!colour) shades_[r - BGP] |= v; turn_ = 2; } else shades_[r - BGP] = v; // the old and the new both, for a dot
            reg_[r] = v;
            return;
        default: reg_[r] = v;
    }
}

void DmgScreen::dot() {
    if (!on()) return;
    if (turn_ && !--turn_) for (int i = 0; i < 3; i++) shades_[i] = reg_[BGP + i];
    if (ending_ && !--ending_) finish();
    if (line_ < 144) visible(); else blank();
    if ((reg_[LCDC] & 0x20) && line_ < 144 && reg_[WY] == line_) windowSeen_ = true;
    if (++t_ == 456) {
        t_ = 0;
        if (++line_ == 154) { line_ = 0; windowSeen_ = false; for (Pen& p : pens_) p.windowLine = -1; skip_ = false; }
    }
}

void DmgScreen::blank() {
    if (t_ == 3) {
        now_.line = static_cast<u8>(line_);
        compare_ = -1;
        if (line_ == 144 && colour && !wanted_ && (reg_[STAT] & 0x20)) { asked |= 2; early |= 2; }
    } else if (t_ == 4 && line_ < 153) {
        compare_ = line_;
        if (line_ == 144) {
            now_.mode = 1;
            ask_ = -1;
            if (!skip_) shown = true;
        }
    } else if (t_ == 8 && line_ == 144) {
        if (!colour && !wanted_ && (reg_[STAT] & 0x20)) asked |= 2;
        ask_ = 1;
        asked |= 1;
        check(false);
        return;
    } else if (line_ == 153) {
        if (t_ == 6) { compare_ = 153; if (!colour) now_.line = 0; }
        else if (t_ == 8) { now_.line = 0; compare_ = colour ? 153 : -1; }
        else if (t_ == 12) compare_ = 0;
        else return;
    } else return;
    check();
}

void DmgScreen::begin(Pen& p) {
    const int lines = p.windowLine;
    p = Pen();
    p.windowLine = lines;
    p.drawing = true;
    p.at = -8 - (reg_[SCX] & 7);
    p.have = 8;
    draw(p);
}

void DmgScreen::visible() {
    if (pens_[1].drawing) draw(pens_[1]);
    if (t_ == 88 + BEHIND) begin(pens_[1]);
    if (pens_[0].drawing) { draw(pens_[0]); return; }
    if (t_ > 88) return;
    switch (t_) {
        case 0: now_.spritesWrite = colour && !fast; return;
        case 3:
            now_.line = static_cast<u8>(line_);
            now_.spritesRead = true;
            compare_ = line_ ? -1 : 0;
            if (line_) { ask_ = 2; now_.mode = 0; } else if (!colour) now_.mode = 0;
            check();
            return;
        case 4:
            if (first_) return;
            now_.mode = 2;
            now_.spritesWrite = true;
            compare_ = line_;
            if (line_) ask_ = 2;
            check();
            ask_ = -1;
            check();
            count_ = 0;
            break;
        case 8: if (!line_ && !first_) { ask_ = 2; check(false); ask_ = -1; check(); } break;
        case 80:
            if (!first_) { now_.read = !colour; now_.spritesWrite = colour; }
            break;
        case 84:
            now_.read = now_.write = now_.spritesRead = now_.spritesWrite = 1;
            now_.mode = 3;
            ask_ = 3;
            check();
            return;
        case 88:
            first_ = false;
            windowAt_ = 999;
            std::stable_sort(near_, near_ + count_, [&](u8 p, u8 q) { return sprites[p * 4 + 1] < sprites[q * 4 + 1]; });
            begin(pens_[0]);
            return;
    }
    if (t_ >= 4 && t_ < 84 && !(t_ & 1) && !first_ && count_ < 10) { // two dots for each of the forty
        const int i = (t_ - 4) / 2, y = line_ - (sprites[i * 4] - 16);
        if (y >= 0 && y < (reg_[LCDC] & 4 ? 16 : 8)) near_[count_++] = static_cast<u8>(i);
    }
}

// What gets the background's tiles, in the time that the dots before take to come out
void DmgScreen::fetch(Pen& p) {
    const u8 how = reg_[LCDC];
    const u32 y = p.window ? static_cast<u32>(p.windowLine) : static_cast<u32>(line_ + reg_[SCY]) & 255;
    const auto part = [&](u32 half) {
        const u32 at = (how & 0x10 ? p.tile * 16u : static_cast<u32>(0x1000 + static_cast<int8_t>(p.tile) * 16)) + ((p.tileHow & 0x40 ? ~y : y) & 7) * 2;
        return memory[p.tileHow >> 3 & 1][at + half];
    };
    switch (p.step) {
        case 1: {
            const u32 x = p.window ? p.across : (reg_[SCX] / 8u + p.across) & 31, map = how & (p.window ? 0x40 : 0x08) ? 0x1C00 : 0x1800;
            p.tile = memory[0][map + (y / 8 & 31) * 32 + (x & 31)];
            p.tileHow = colour && !plain ? memory[1][map + (y / 8 & 31) * 32 + (x & 31)] : 0;
            break;
        }
        case 3: p.low = part(0); break;
        case 5: p.high = part(1); break;
    }
    if (p.step < 6) p.step++;
}

void DmgScreen::sprite(Pen& p, int i) {
    const u8* const s = &sprites[i * 4];
    const bool tall = reg_[LCDC] & 4;
    u32 y = static_cast<u32>(line_ - (s[0] - 16)) & (tall ? 15 : 7);
    if (s[3] & 0x40) y ^= tall ? 15 : 7;
    const u32 at = (tall ? s[2] & 0xFEu : s[2]) * 16 + y * 2;
    const u8* const m = memory[colour && !plain ? s[3] >> 3 & 1 : 0];
    for (int k = 0; k < 8; k++) {
        const int bit = s[3] & 0x20 ? k : 7 - k;
        const u8 pen = static_cast<u8>((m[at] >> bit & 1) | (m[at + 1] >> bit & 1) << 1);
        if (pen && (!p.over[k].pen || (!byPlace && i < p.over[k].from))) p.over[k] = {pen, static_cast<u8>(s[3] & 0x97), static_cast<u8>(i)};
    }
}

void DmgScreen::put(Pen& p) {
    Dot b = p.ahead[0];
    const Dot o = p.over[0];
    p.drop();
    if (p.at < 0) return;
    u16& to = picture[line_ * 160 + p.at];
    const u8 how = reg_[LCDC];
    bool front = o.pen && (how & 2);
    if (!colour || plain) {
        if (!(how & 1)) b.pen = 0;
        if (front && (o.how & 0x80) && b.pen) front = false;
        const u32 shade = front ? shades_[o.how & 0x10 ? 2 : 1] >> o.pen * 2 & 3 : how & 1 ? shades_[0] >> b.pen * 2 & 3 : 0;
        to = colour ? seen(front, front && o.how & 0x10, shade) : static_cast<u16>(shade);
    } else {
        if (front && (how & 1) && ((o.how | b.how) & 0x80) && b.pen) front = false;
        to = front ? seen(1, o.how & 7, o.pen) : seen(0, b.how & 7, b.pen);
    }
}

void DmgScreen::finish() {
    now_.mode = now_.read = now_.write = now_.spritesRead = now_.spritesWrite = 0;
    blanked = true;
}

void DmgScreen::draw(Pen& p) {
    if (p.at == 160) {
        p.drawing = false;
        if (&p == &pens_[1]) return;
        ask_ = 0;
        check();
        if (fast) ending_ = 1; else finish();
        return;
    }
    // The first settles where the window starts, and the second does the same there
    if (!p.window && (&p == &pens_[1] ? p.at == windowAt_ : (reg_[LCDC] & 0x20) && windowSeen_ && p.at == reg_[WX] - 7)) {
        if (&p == &pens_[0]) windowAt_ = p.at;
        p.window = true;
        p.windowLine++;
        p.have = p.step = p.across = 0;
    } else if (p.window && !(reg_[LCDC] & 0x20)) p.window = false;
    if (!p.have && p.step == 6) {
        for (int i = 0; i < 8; i++) {
            const int bit = p.tileHow & 0x20 ? i : 7 - i;
            p.ahead[i] = {static_cast<u8>((p.low >> bit & 1) | (p.high >> bit & 1) << 1), static_cast<u8>(p.tileHow & 0x87), 0};
        }
        p.have = 8;
        p.step = 0;
        p.across++;
    }
    // A sprite here holds everything up while it's fetched
    while (p.next < count_ && sprites[near_[p.next] * 4 + 1] < p.at + 8) p.next++;
    if (p.next < count_ && sprites[near_[p.next] * 4 + 1] == p.at + 8 && ((reg_[LCDC] & 2) || (colour && !plain))) {
        if (!p.wait && (p.step < 5 || !p.have)) { fetch(p); return; }
        if (p.step == 5) fetch(p);
        if (++p.wait < 6) return;
        p.wait = 0;
        sprite(p, near_[p.next++]);
        return;
    }
    if (p.have) { if (&p == &pens_[1]) put(p); else p.drop(); p.at++; }
    fetch(p);
}

} // namespace gpem
