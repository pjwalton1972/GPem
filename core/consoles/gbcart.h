// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What's in a Game Boy's cartridge besides the game: chips that choose which part of it shows, memory that a battery keeps,
// a clock, and a motor. As the Pan Docs have them.
#pragma once
#include "../arm9.h"
#include "../state.h"

namespace gpem {

class GbCart {
public:
    void open(const std::vector<u8>& rom); // sets it out for what its header says
    void reset();
    u32 place(u16 a) const { return a < 0x4000 ? low_ : high_ | (a & 0x3FFFu); } // in the game, for 0 to 7FFF; low_ is added to below 4000
    u32 low() const { return low_; }
    void write(u16 a, u8 v);
    u8 readRam(u16 a) const;
    void writeRam(u16 a, u8 v);
    void pass(u32 clocks) { if (clock_ && (part_ += clocks) >= SECOND) { part_ -= SECOND; second(); } }
    bool shakes() const { return shakes_; }
    bool shaking() const { return shakes_ && motor_; }
    std::vector<u8> memory() const;        // as other emulators keep it: the clock goes after the memory
    void setMemory(const std::vector<u8>& d);

    template <class S> void state(S& s) {
        s.list(ram_);
        s(enabled_); s(mode_); s(one_); s(two_); s(ramBank_); s(motor_); s(now_); s(latched_); s(latch_); s(part_);
        if constexpr (std::is_same_v<S, StateReader>) { s.must(ram_.size() == size_ && part_ < SECOND); ram_.resize(size_); map(); }
    }

private:
    enum Kind : u8 { PLAIN, MBC1, MBC2, MMM01, MBC3, MBC5, HUC1, HUC3 };
    static constexpr u32 SECOND = 4194304;
    void map();
    void second();
    Kind kind_ = PLAIN;
    bool battery_ = false, clock_ = false, shakes_ = false, many_ = false; // many: several games on an MBC1
    u32 mask_ = 1, low_ = 0, high_ = 0x4000; // the game's banks, less one
    size_t size_ = 0;
    std::vector<u8> ram_;
    bool enabled_ = false, motor_ = false;
    u8 mode_ = 0, two_ = 0, ramBank_ = 0, latch_ = 0xFF;
    u16 one_ = 1;
    u8 now_[5] = {}, latched_[5] = {};     // seconds, minutes, hours, days and what's over
    u32 part_ = 0;
};

} // namespace gpem
