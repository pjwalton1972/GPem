// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sega's Master System and Game Gear, and the SG-1000 before them.
#pragma once
#include "../console.h"
#include "segavdp.h"
#include "z80.h"

namespace gpem {

class Sega8 : public Console, private Z80Bus {
public:
    enum Kind { MASTER, GEAR, FIRST };
    Sega8(std::vector<u8> rom, Kind kind);
    static bool mineMaster(const std::vector<u8>& d);
    static bool mineGear(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    int players() const override { return kind_ == GEAR ? 1 : 2; }
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | START; }
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;
    u8 peek(u16 a) { return read(a); }

private:
    enum Board : u8 { SEGA, CODEMASTERS, KOREAN, KOREAN8 }; // how a cartridge has more than 48 KB
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    uint8_t fetchOpcode(uint16_t a) override { return op_ = read(a); }
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    template <class S> void state(S& s);
    void on();
    void map();
    void shape();
    void catchUp(u32 more = 0);
    void sound();
    u32 clock() const { return vdp_.pal ? 3546895 : 3579545; }
    u8 pads(u32 which) const;

    Z80 z80_{this};
    SegaVdp vdp_;
    SegaSound sound_;
    Mixer mixer_{223722};
    Kind kind_;
    Board board_ = SEGA;
    bool japan_ = false, unsure_ = false; // whether it could be for a Game Gear after all
    bool gear_ = false;                   // behaving as a Game Gear, rather than as a Master System
    u8 ram_[0x2000] = {}, kept_[0x8000] = {};
    bool used_ = false;                   // if there's something to keep
    u8 bank_[4] = {}, control_ = 0;
    u8 joy_ = 0xFF, dot_ = 0, op_ = 0;
    u8 link_[7] = {};
    bool paused_ = false;
    u64 clock_ = 0, frames_ = 0, heard_ = 0;
    const u8* page_[6] = {};              // 8 KB each
    u8* spare_[6] = {};                   // and if they can be written
};

} // namespace gpem
