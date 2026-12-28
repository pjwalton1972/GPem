// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Super Nintendo (1990). It follows Anomie's documents, Martin Korth's fullsnes, and the SNESdev wiki.
#pragma once
#include "../console.h"
#include "spc700.h"
#include "w65c816.h"

namespace gpem {

class Snes : public Console, private Bus65816 {
public:
    static constexpr const char* NAME = "Super Nintendo";
    explicit Snes(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    int players() const override { return 2; }
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | X | Y | L | R | START | SELECT; }
    std::string names() const override { return "X X,Y Y,A A,B B"; } // which puts them where its own were
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;

private:
    static constexpr u32 LINE = 1364, LAST = 1096; // when a line's been drawn
    enum Map : u8 { LOROM, HIROM, EXHIROM };
    struct Page { u8 kind = 0; u32 at = 0; };      // nothing, the cartridge, what's kept, the registers, or the console's memory
    enum { NOTHING, ROM, KEPT, IO, WORK };
    uint8_t read(uint32_t a) override;
    void write(uint32_t a, uint8_t v) override;
    void idle() override { pass(6); }
    void layOut();
    u32 mirrored(u32 a) const;
    u32 speed(u32 a) const;
    u8 look(u32 a);
    void put(u32 a, u8 v);
    u8 in(u32 a);
    void out(u32 a, u8 v);
    u8 pictureIn(u32 a);
    void pictureOut(u32 a, u8 v);

    void pass(u32 clocks);
    void event();
    void plan();
    void alarm();                                  // when on this line it's to interrupt
    void catchUp();
    void copy(u8 which);
    void blankStart();                             // the tables of what's to change each line
    void blankCopy();
    void pads();
    u32 lines() const { return pal_ ? 312 : 262; }
    u32 tall() const { return over_ ? 239 : 224; }
    u32 clock() const { return pal_ ? 21281370 : 21477272; }

    struct Dots { u16 colour[512]; u8 high[512]; }; // high: whether it's marked to be in front
    void draw(u32 y);
    void field(u32 i, u32 bits, u32 y, bool fine, Dots& d);
    void seventh(u32 y, Dots& d, Dots& second);
    void sprites(u32 y);
    void windows();
    void say();                                    // what it lacks

    template <class S> void state(S& s);
    void save(StateWriter& s) override;
    void load(StateReader& s) override;

    W65C816 cpu_{this};
    Spc700 apu_;
    Map map_ = LOROM;
    bool pal_ = false, fast_ = false;
    const char* lacks_ = nullptr;
    u32 keeps_ = 0;                                // how much is kept with the power off
    Page page_[2048];                              // 8 KB each
    u8 work_[0x20000] = {}, kept_[0x40000] = {};
    bool used_ = false;
    u8 bus_ = 0, seen_ = 0;                        // the last thing on it, and on the picture's
    u64 now_ = 0, frames_ = 0, owed_ = 0;
    u32 h_ = 0, v_ = 0, next_ = 0, alarm_ = ~0u;
    u8 part_ = 0;
    bool odd_ = false;                             // which of a picture's two halves
    // The registers on the processor's side
    u8 nmi_ = 0, port_ = 0xFF, mulA_ = 0xFF, strobe_ = 0; u16 divA_ = 0xFFFF, quotient_ = 0, product_ = 0;
    u16 hTime_ = 0x1FF, vTime_ = 0x1FF;
    bool nmiFlag_ = false, irqFlag_ = false, blank_ = false, auto_ = false;
    u16 pad_[4] = {}; u8 shift_[2] = {};
    struct Channel { u8 how = 0xFF, to = 0xFF, bank = 0xFF, bank2 = 0xFF, left = 0xFF, more = 0xFF; u16 from = 0xFFFF, count = 0xFFFF, table = 0xFFFF; bool on = false, moves = false; } ch_[8];
    u8 lineWise_ = 0;
    u32 workAt_ = 0;
    // And the picture's
    u16 vram_[0x8000] = {}, cgram_[256] = {}; u8 oam_[544] = {};
    u8 r_[64] = {};
    u16 across_[4] = {}, down_[4] = {}; u8 latch_ = 0, latch2_ = 0, latch7_ = 0;
    s32 m7_[6] = {}, m7h_ = 0, m7v_ = 0;           // a, b, c, d and the middle
    u16 vramAt_ = 0, vramSaid_ = 0, oamAt_ = 0, oamFrom_ = 0; u8 oamLow_ = 0, cgAt_ = 0, cgLow_ = 0; bool cgSecond_ = false;
    u8 fixed_[3] = {};
    u16 hSeen_ = 0, vSeen_ = 0; bool hSecond_ = false, vSecond_ = false, seenIt_ = false;
    bool tooMany_ = false, tooWide_ = false, over_ = false;
    bool finer_ = false, wasFine_ = false;         // this picture has lines of 512, or two halves
    // What a line's made in
    u16 obj_[256] = {}; u8 objHigh_[256] = {};
    bool hidden_[6][256] = {};
    std::vector<u16> fine_;                        // 512 by 478
    u8 light_[478] = {};                           // how bright each line is
};

} // namespace gpem
