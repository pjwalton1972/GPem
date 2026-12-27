// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The Nintendo Game Boy (1989) and Game Boy Color (1998), and the Mega Duck, or Cougar Boy (1993), which is a Game Boy in all
// but where its registers are, how a few of them are laid out, and how it starts. The Game Boys follow the Pan Docs, and tests
// that Shay Green, Joonas Javanainen, Matt Currie and Sindre Aamås ran on real ones; the Duck's registers are as GBDK's
// authors found them. Their start-up ROMs only show a name and check the cartridge, so games start as they leave things.
#pragma once
#include "../console.h"
#include "dmgscreen.h"
#include "dmgsound.h"
#include "gbcart.h"
#include "sm83.h"

namespace gpem {

class Dmg final : public Console, private BusSm83 {
public:
    enum Kind : u8 { DUCK, GAMEBOY, COLOUR };
    Dmg(std::vector<u8> rom, Kind kind);
    static bool mine(const std::vector<u8>& d);       // a Mega Duck cartridge, as far as can be told
    static bool mineGameBoy(const std::vector<u8>& d);
    static bool mineColour(const std::vector<u8>& d); // made for a Color, or for both
    static bool onlyColour(const std::vector<u8>& d) { return mineColour(d) && (d[0x143] & 0x40); }
    void reset() override;
    void runFrame() override;
    bool shakes() const override { return cart_.shakes(); }
    bool rumble() const override { return shook_; }
    std::vector<u8> memory() const override { return kind_ == DUCK ? std::vector<u8>() : cart_.memory(); }
    void setMemory(const std::vector<u8>& d) override { if (kind_ != DUCK) cart_.setMemory(d); }
    // For tests
    u8 peek(u16 a) const { return get(a); }
    const Sm83& cpu() const { return cpu_; }
    const u16* dots() const { return screen_.picture; }
    std::string printed;                              // what's gone out of the link

private:
    static constexpr u32 CLOCK = 4194304;
    u8 read(u16 a) override;
    void write(u16 a, u8 v) override;
    void idle() override { tick(); }
    u8 interrupts() override { return enable_ & flags_ & 0x1F; }
    void taken(int which) override { flags_ &= static_cast<u8>(~(1 << which)); }
    void stopped() override;
    bool slowToWake() override { return slow_ & enable_; }
    void tick();
    void divider(u16 to);
    void copy();
    bool copying() const { return copyLeft_ && (copyLeft_ <= 160 || copyAgain_); }
    void show();
    u8 get(u16 a) const;        // memory, with no time taken
    u8 port(u32 r);             // the Game Boy's numbers for them
    void setPort(u32 r, u8 v);
    u8 colourPort(u32 r) const;
    void setColourPort(u32 r, u8 v);
    int same(u32 r) const;      // the Duck's number for a register, as the Game Boy's; or -1
    void save(StateWriter& s) override { state(s); }
    void load(StateReader& s) override { state(s); }
    template <class S> void state(S& s);

    Sm83 cpu_{this};
    DmgSound sound_;
    DmgScreen screen_;
    GbCart cart_;
    const Kind kind_;
    bool duck_, colour_, both_; // colour_: a Color, with a game that knows it; both_: a Color, whatever the game
    u8 ram_[0x8000] = {}, high_[0x80] = {};
    u64 clock_ = 0, frames_ = 0;
    u8 low_ = 0, bank_ = 1;     // the Duck's: of 32 KB, and of 16
    u8 enable_ = 0, flags_ = 0, pad_ = 0x30;
    u16 divider_ = 0;
    u8 timer_ = 0, timerFrom_ = 0, timerHow_ = 0;
    int reload_ = 0;
    u8 link_ = 0, linkHow_ = 0;
    int linkLeft_ = 0;
    int copyLeft_ = 0;
    u16 copyFrom_ = 0;
    u8 slow_ = 0;
    u8 recent_ = 0;             // what the picture asked for in this cycle
    bool copyAgain_ = false;    // begun while another was going, which carries on for a moment
    // The Color's
    bool fast_ = false, half_ = false, ready_ = false;
    u8 screenBank_ = 0, ramBank_ = 1, index_[2] = {}, odd_[4] = {}, light_ = 0;
    u16 from_ = 0, to_ = 0;     // for the picture's memory
    u8 blocks_ = 0x7F;          // to go, less one; and 0x80 when there's nothing to do
    bool due_ = false;
    bool shook_ = false;
};

} // namespace gpem
