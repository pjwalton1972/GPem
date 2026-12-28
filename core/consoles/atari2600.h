// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Atari 2600 (1977): a 6507, 128 bytes of memory, and the TIA, which has no memory for a picture: programs make each
// line as it's drawn. So everything here goes a dot at a time. How the TIA's counters start, move and are put off is as
// Andrew Towers described it, and as the Stella team have found since.
#pragma once
#include "../console.h"
#include "m6502.h"
#include <cstring>

namespace gpem {

class Tia {
public:
    static constexpr u32 LINE = 228, MOST = 320;
    void reset();
    void tick();               // a dot
    void write(u32 a, u8 v);
    u8 read(u32 a) const;      // what's met what: the top two bits
    void sound(int& level) const { level = (voice_[0].out + voice_[1].out) * 500; }
    bool waits = false;        // the processor's to stop till the next line
    bool dumps = false, latches = false, blank = false; // of the controllers' lines; and the picture's off
    u32 across = 0, line = 0;  // dots and lines so far
    bool done = false;         // a picture's finished, of this many lines
    u32 lines = 0;
    const u8* row(u32 y) const { return seen_[y]; } // of the last whole one
    // The picture for a saved state: what there is of this one, and then what's left of the last, so that it changes little
    template <class S> void picture(S& s) {
        std::vector<u8> p(sizeof dots_);
        const size_t so = std::min<size_t>(line + 1, MOST) * 160;
        std::memcpy(p.data(), dots_, so);
        std::memcpy(p.data() + so, seen_[0] + so, sizeof dots_ - so);
        for (size_t at = 0; at < p.size(); at += 160) { struct Row { u8 d[160]; } r; std::memcpy(r.d, &p[at], 160); s(r); std::memcpy(&p[at], r.d, 160); } // all the same size
        const size_t now = std::min<size_t>(line + 1, MOST) * 160;
        std::memcpy(dots_, p.data(), now);
        std::memset(dots_[0] + now, 0, sizeof dots_ - now);
        std::memcpy(seen_[0] + now, p.data() + now, sizeof dots_ - now);
        for (auto& r : dots_) for (u8& d : r) d &= 127;
    }
    template <class S> void state(S& s) {
        s(waits); s(dumps); s(latches); s(blank); s(across); s(line); s(done); s(lines); s(now_); s(later_); s(laters_); s(colour_); s(field_); s(fieldBits_); s(control_);
        for (Moving& m : move_) { s(m.at); s(m.how); s(m.shown); s(m.part); s(m.moves); s(m.steps); s(m.copies); s(m.wide); s(m.divide); s(m.on); s(m.was); s(m.delay); s(m.flip); s(m.locked); s(m.bit); s(m.drawing); }
        s(met_); s(late_); s(moving_); s(moved_); s(sync_); s(vsyncAt_);
        for (Voice& v : voice_) { s(v.control); s(v.pitch); s(v.volume); s(v.divide); s(v.noise); s(v.pulse); s(v.go); s(v.hold); s(v.bit); s(v.feed); s(v.out); }
        for (Moving& m : move_) { m.at %= 160; if (!m.divide) m.divide = 1; m.copies &= 7; m.how &= 7; if (m.shown > 8) m.shown = 0; }
        for (Voice& v : voice_) v.out &= 15;
        for (Moving& m : move_) m.part = std::max(-8, std::min(64, m.part));
        if (across >= LINE) across = 0;
        if (line >= MOST) line = 0;
        lines %= MOST + 1;
        laters_ %= 9;
        for (Later& l : later_) l.a &= 63;
    }
private:
    struct Later { u8 a, v; u8 left; };
    enum { P0, P1, M0, M1, BALL };
    struct Moving {            // a player, missile or the ball
        u8 at = 0;             // its counter, of 160
        u8 how = 0;            // which it is
        int part = 0;          // of what it's drawing
        u8 shown = 8;          // which bit of it, or 8
        bool moves = false; u8 steps = 8;
        u8 copies = 0, wide = 1, divide = 1;
        u8 on = 0, was = 0;    // its bits, and what they were before
        bool delay = false, flip = false, locked = false, bit = false;
        bool drawing = false;
    };
    struct Voice { u8 control = 0, pitch = 0, volume = 0, divide = 0, noise = 0, pulse = 0; bool go = false, hold = false, bit = false, feed = false; int out = 0; };
    void set(u32 a, u8 v);
    void step(Moving& m);
    void first(Voice& v);
    void second(Voice& v);
    void field();
    u32 placed() const { return across >= 68u + (late_ ? 8 : 0) ? 157 : across >= 73 ? 158 : 159; }
    Moving move_[5];
    Voice voice_[2];
    Later later_[8] = {};
    u8 laters_ = 0;
    u64 now_ = 0;
    u8 colour_[4] = {}, field_[3] = {}, control_ = 0;
    u32 fieldBits_ = 0;
    u16 met_ = 0;              // fifteen pairs
    bool late_ = false;        // this line's first eight dots are lost, as they are when things are moved
    bool moving_ = false; u8 moved_ = 0;
    bool sync_ = false; u32 vsyncAt_ = 0;
    u8 dots_[MOST][160] = {}, seen_[MOST][160] = {};
};

class Atari2600 : public Console, private Bus6502 {
public:
    static constexpr const char* NAME = "Atari 2600";
    explicit Atari2600(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    int players() const override { return 2; }
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | L | R | X | START | SELECT; }

private:
    enum Board : u8 { PLAIN, F8, F6, F4, F0, EF, E0, E7, FE, FA, UA, TV3F, TV3E, CV, DPC };
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    template <class S> void state(S& s);
    Board guess() const;
    void pass();               // a cycle
    u8 cart(u32 a);
    void poke(u32 a, u8 v);
    bool hot(u32 a);           // whether looking there changes what's in; and does so
    u8 dpcRead(u32 a);
    void dpcWrite(u32 a, u8 v);
    void dpcTick();
    u8 timer(bool flag);
    u8 paddle(u32 i) const;
    void show();
    void tune() { if (mixed_ != speed()) { mixed_ = speed(); mixer_ = Mixer(mixed_ / 8); } }
    u32 mixed_ = 0;
    u32 speed() const { return pal_ ? 1182298 : 1193182; }

    M6502 cpu_{this};
    Tia tia_;
    Mixer mixer_{149147};
    Board board_ = PLAIN;
    bool extra_ = false;       // Atari's Superchip: 128 bytes more
    bool paddles_ = false, pal_ = false;
    u8 ram_[128] = {}, more_[0x8000] = {};
    u8 bank_[4] = {}, on_ = 0; // on: the last thing on the bus
    u8 port_[4] = {};          // two of them, and which way they go
    u8 count_ = 0; u32 every_ = 1024, left_ = 1024; bool past_ = false, flag_ = false;
    u8 switches_ = 3;          // the two for how hard it is, which stay as they're put
    u32 held_ = 0;
    int turned_[4] = {};       // the paddles, and how long since they were let go
    u32 since_ = 0;
    bool pressed_[2] = {};
    bool next_ = false;        // on the FE board, the bus is about to say which part's wanted
    struct { u8 top[8], bottom[8], flag[8]; u16 count[8]; bool music[3]; u8 random; u32 part; } dpc_ = {};
    u64 clock_ = 0, frames_ = 0;
    u32 long_ = 0;             // pictures lately that were as long as Europe's
};

} // namespace gpem
