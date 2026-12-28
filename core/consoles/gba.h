// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Game Boy Advance (2001). It follows Martin Korth's GBATEK. Nintendo's BIOS isn't here, but it can be given; without
// it, its calls are carried out here, as GBATEK says what they do.
#pragma once
#include "../console.h"
#include "arm7.h"
#include "dmgsound.h"

namespace gpem {

class Gba : public Console, private Arm7Bus {
public:
    static constexpr const char* NAME = "Game Boy Advance";
    explicit Gba(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | L | R | START | SELECT; }
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;

private:
    static constexpr u32 CLOCK = 16777216, LINE = 1232, DRAWN = 960, SEEN = 1006;
    enum Keeps : u8 { NOTHING, SRAM, FLASH64, FLASH128, EEPROM };
    // The processor's
    u32 fetch(u32 a, bool thumb, bool next) override;
    u32 load(u32 a, u32 bytes, bool next) override;
    void store(u32 a, u32 v, u32 bytes, bool next) override;
    void idle(u32 n) override { spend(n); }
    bool call(u32 n) override;

    void spend(u32 n) { clock_ += n; if (ready_ < 8 && (credit_ += n) >= pace_) prefetch(); }
    void prefetch();
    u32 cost(u32 a, u32 bytes, bool next) const;
    void waits();
    u32 look(u32 a, u32 bytes);          // with no time passing
    void put(u32 a, u32 v, u32 bytes);
    u32 nobody(u32 a) const;
    u16 in(u32 a);
    void out(u32 a, u16 v, u16 mask);
    void soundOut(u32 a, u8 v);
    void events();
    void plan();
    void ask(u32 bit) { io_[0x101] = static_cast<u16>(io_[0x101] | 1u << bit); }
    bool asked() const { return io_[0x100] & io_[0x101] & 0x3FFF; }

    struct Timer { u16 start = 0, how = 0, count = 0; u64 since = 0; };
    u16 now(u32 i) const;
    u64 due(u32 i) const;
    void over(u32 i, u64 when);
    void timerOut(u32 i, u16 how);

    struct Dma { u32 from = 0, to = 0, count = 0; bool on = false; };
    void begin(u32 i);
    void want(u32 when);                 // blanks: 1 for a frame's, 2 for a line's
    void move(u32 i);
    void feed(u32 which);

    void draw(u32 y);
    void text(u32 i, u32 y, u16* o);
    void turned(u32 i, u16* o);
    void bitmap(u32 mode, u16* o);
    void sprites(u32 y);
    void mix(u32 y, const u16 (&back)[4][240], u32 shown);
    static bool within(u32 at, u32 bounds, u32 most);

    void sound(u64 to);
    void keys();

    u8 kept(u32 a);
    void keep(u32 a, u8 v);
    u32 eepromOut();
    void eepromIn(u32 bit, u32 left);
    void clockPins();
    void clockByte();

    // The BIOS's calls
    void divide(s32 a, s32 b);
    void copy(bool fast);
    void affine(bool sprites);
    void unpack(u32 kind);
    std::vector<u8> expand(u32 kind, u32 from);

    template <class S> void state(S& s);
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    void useBios(bool theirs);

    Arm7 cpu_{*this};
    DmgSound psg_;
    Mixer mixer_{CLOCK / 16};
    const u8* bios_ = nullptr;
    bool theirs_ = false;
    Keeps keeps_ = NOTHING;
    bool hasClock_ = false;
    u8 work_[0x40000] = {}, fast_[0x8000] = {}, video_[0x18000] = {}, oam_[0x400] = {};
    alignas(4) u8 palette_[0x400] = {};
    u16 io_[0x200] = {};
    Timer timer_[4];
    Dma dma_[4];
    u32 owed_ = 0;                       // the DMAs that are to go
    u32 latch_ = 0, said_ = 0;           // what the last DMA had, and what the BIOS last showed
    u32 depth_ = 0;
    bool halted_ = false, dark_ = false;
    u64 clock_ = 0, frames_ = 0, line_ = 0, next_ = 0, heard_ = 0;
    u32 y_ = 0;
    u8 phase_ = 0;                       // of a line
    s32 at_[4] = {};                     // where the two that turn have got to
    u32 cost_[2][16][2] = {};            // sixteen bits and thirty-two; first, and after
    u32 pace_ = 1, credit_ = 0, ready_ = 0, where_ = 0; // what's been fetched ahead
    bool ahead_ = false;
    // Two queues of samples
    struct Queue { int8_t d[32] = {}; u32 at = 0, n = 0; int now = 0; } queue_[2];
    // What's kept with the power off
    u8 kept_[0x20000] = {};
    bool used_ = false;
    u8 flash_ = 0, half_ = 0;            // how far through a command it is, and which half's seen
    bool names_ = false, erases_ = false, writes_ = false, picks_ = false;
    u32 bits_ = 0, bitsIn_ = 0, wide_ = 0; // the EEPROM's
    u64 word_ = 0;
    u32 cell_ = 0, bitsOut_ = 0;
    // The clock that's in some cartridges, on three wires
    u8 pins_ = 0, ways_ = 0, shows_ = 0;
    u8 step_ = 0, count_ = 0, byte_ = 0, order_ = 0, answer_[8] = {}, status_ = 0x40;
    u16 obj_[240] = {}; u8 rank_[240] = {}, window_[240] = {};
};

} // namespace gpem
