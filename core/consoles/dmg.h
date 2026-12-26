// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Mega Duck, or Cougar Boy (1993): a Game Boy in all but where its registers are, how a few of them are
// laid out, and how it starts. So this is both; the Game Boy's side has no cartridge hardware yet, and is
// only for running test programs. The Duck's registers are as GBDK's authors found them on real ones.
#pragma once
#include "../console.h"
#include "dmgsound.h"
#include "sm83.h"

namespace gpem {

class Dmg final : public Console, private BusSm83 {
public:
    Dmg(std::vector<u8> rom, bool duck);
    static bool mine(const std::vector<u8>& d); // a Mega Duck cartridge, as far as can be told
    void reset() override;
    void runFrame() override;
    u8 peek(u16 a) const;       // for tests
    std::string printed;        // what's gone out of the link, for them too

private:
    static constexpr u32 CLOCK = 4194304;
    u8 read(u16 a) override;
    void write(u16 a, u8 v) override;
    void idle() override { tick(); }
    u8 interrupts() override { return enable_ & flags_ & 0x1F; }
    void taken(int which) override { flags_ &= static_cast<u8>(~(1 << which)); }
    void stopped() override { divider(0); }
    void tick();
    void divider(u16 to);
    void line();
    void screenCheck();
    u8 fromCart(u32 a) const;
    u8 get(u16 a) const;        // memory, with no time taken
    u8 port(u32 r);             // the Game Boy's numbers for them
    void setPort(u32 r, u8 v);
    int same(u32 r) const;      // the Duck's number for a register, as the Game Boy's; or -1
    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    Sm83 cpu_{this};
    DmgSound sound_;
    const bool duck_;
    u8 ram_[0x4000] = {}, screen_[0x2000] = {}, sprites_[0x100] = {}, high_[0x80] = {}, extra_[0x2000] = {};
    u64 clock_ = 0, frames_ = 0;
    u8 low_ = 0, bank_ = 1;     // of 32 KB, and of 16
    u8 enable_ = 0, flags_ = 0, pad_ = 0x30;
    u16 divider_ = 0;
    u8 timer_ = 0, timerFrom_ = 0, timerHow_ = 0;
    int reload_ = 0;
    u8 link_ = 0, linkHow_ = 0;
    int linkLeft_ = 0;
    // The screen
    u8 lcd_[12] = {};           // its registers, from 0x40
    int dot_ = 0, line_ = 0, windowLine_ = 0, mode_ = 0;
    bool wanted_ = false, skip_ = false; // it's asking for an interrupt; the first picture after switching on isn't shown
    int copyLeft_ = 0;
    u16 copyFrom_ = 0;
};

} // namespace gpem
