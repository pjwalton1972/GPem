// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What's in an NES cartridge: its memories, and the chip that swaps them about, of which there were
// a great many.  They're known by the numbers that Marat Fayzullin's iNES began.
#pragma once
#include "../arm9.h"
#include <vector>

namespace gpem {

class NesCart {
public:
    enum { NAME, ATTRIBUTE, TILE, SPRITE, PROGRAM }; // what the picture's reading it for
    static bool known(const std::vector<u8>& file);  // if it's one of these at all
    explicit NesCart(const std::vector<u8>& file);
    bool pal() const { return pal_; }
    bool battery() const { return battery_; }
    int board() const { return board_; }
    bool works() const { return works_; }            // if its board's one of those here
    void reset();
    u8 read(u16 a, u8 bus);      // 0x4020 on
    void write(u16 a, u8 v);
    void clock();                // each of the processor's cycles
    bool interrupt() const { return irq_; }
    int sound() const { return sound_; }
    std::vector<u8> memory() const;
    void setMemory(const std::vector<u8>& d);
    // The picture's side
    void address(u16 a) { if (counts_ && ((a & 0x1000) != 0) != high_) edge(); }
    u8 picture(u16 a, int kind) { return special_ ? odd(a, kind) : a < 0x2000 ? page_[a >> 10][a & 0x3FF] : name_[a >> 10 & 3][a & 0x3FF]; }
    void paint(u16 a, u8 v);
    void dot(u32 line, u32 dot, u32 last) { if (board_ == 5) follow(line, dot, last); }
    void mode(u8 ctrl, u8 mask) { ctrl_ = ctrl; mask_ = mask; }
    template <class S> void state(S& s) {
        s(reg_); s(vram_); s(extra_);
        s.block(ram_.data(), ram_.size());
        s.block(chrRam_.data(), chrRam_.size());
        s(irq_); s(on_); s(again_); s(high_); s(byCycle_); s(count_); s(latch_); s(scale_); s(control_); s(lowAt_); s(clock_); s(wrote_); s(toggle_);
        s(line_); s(inFrame_); s(pending_); s(tile_); s(seen_); s(ctrl_); s(mask_); s(twin_);
        for (Voice& v : voice_) { s(v.at); s(v.count); s(v.period); s(v.level); s(v.how); s(v.on); }
        s(soundAt_); s(turn_); s(sound_);
        for (Voice& v : voice_) { v.at &= 0xFFFFFF; v.level &= 0xFF; }
        turn_ %= 120; soundAt_ &= 0xFF; tile_ &= 0x3FF;
        sound_ = sound_ > 32767 || sound_ < -32768 ? 0 : sound_;
    }
    void map();                  // which bits of the memories are where, from the registers

private:
    void edge();
    void count3();
    void vrcCount();
    void vrcControl(u8 v);
    void ear();                  // its own sound, if it has any
    void serial(u16 a, u8 v);
    u8 odd(u16 a, int kind);
    void follow(u32 line, u32 dot, u32 last);
    u8 five(u16 a, u8 bus);
    void fiveWrite(u16 a, u8 v);
    void prg8(u32 slot, int bank, bool ram = false);
    void prg16(u32 slot, int bank) { prg8(slot * 2, bank * 2); prg8(slot * 2 + 1, bank * 2 + 1); }
    void prg32(int bank) { prg16(0, bank * 2); prg16(1, bank * 2 + 1); }
    void chr1(u32 slot, u32 bank, bool ram = false);
    void chr2(u32 slot, u32 bank) { chr1(slot * 2, bank * 2); chr1(slot * 2 + 1, bank * 2 + 1); }
    void chr4(u32 slot, u32 bank) { chr2(slot * 2, bank * 2); chr2(slot * 2 + 1, bank * 2 + 1); }
    void chr8(u32 bank) { chr4(0, bank * 2); chr4(1, bank * 2 + 1); }
    enum Mirror { UPRIGHT, FLAT, FIRST, SECOND }; // vertical, horizontal, and one of the two
    void mirror(u32 how);

    std::vector<u8> prg_, chr_, chrRam_, ram_;
    int board_ = 0, sub_ = 0;
    bool pal_ = false, battery_ = false, works_ = true, four_ = false, upright_ = false;
    bool counts_ = false, special_ = false, ticks_ = false, sings_ = false;
    u8 none_[0x400] = {};
    const u8* page_[8] = {};
    u8* paint_[8] = {};          // and if they can be written
    const u8* name_[4] = {};
    u8* names_[4] = {};
    const u8* prgAt_[4] = {};
    u8* prgRam_[4] = {};
    u8* low_ = nullptr;          // at 0x6000
    const u8* lowRom_ = nullptr;
    bool keep_ = false;          // that can't be written now

    u16 reg_[64] = {};
    u8 vram_[0x1000] = {}, extra_[0x400] = {};
    bool irq_ = false, on_ = false, again_ = false, high_ = false, byCycle_ = false;
    u16 count_ = 0, latch_ = 0;
    int scale_ = 0;
    u8 control_ = 0;
    u64 lowAt_ = 0, clock_ = 0, wrote_ = 0;
    bool toggle_ = false;
    u8 line_ = 0;
    bool inFrame_ = false, pending_ = false;
    u16 tile_ = 0;
    u64 seen_ = 0;
    u8 ctrl_ = 0, mask_ = 0;
    bool twin_ = false;          // which of two sets of banks was last written
    struct Voice { u32 at = 0; u16 count = 0, period = 0; u8 level = 0, how = 0; bool on = false; } voice_[8];
    u8 soundAt_ = 0, turn_ = 0;
    int sound_ = 0;
};

} // namespace gpem
