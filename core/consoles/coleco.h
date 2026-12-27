// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The ColecoVision: Texas Instruments' picture and sound chips, as the SG-1000 has, with a keypad on each controller.
// Its own BIOS isn't here, but it can be given; the one that's built in is ours, and small: see coleco_bios.s.
#pragma once
#include "../console.h"
#include "segavdp.h"
#include "z80.h"

namespace gpem {

class Coleco : public Console, private Z80Bus {
public:
    static constexpr const char* NAME = "ColecoVision";
    explicit Coleco(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    int players() const override { return 2; }
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | KEYS; }

private:
    enum Board : u8 { PLAIN, MEGACART, ACTIVISION }; // how a cartridge has more than 32 KB
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t port) override;
    void out(uint16_t port, uint8_t v) override;
    uint8_t fetchOpcode(uint16_t a) override { return op_ = read(a); }
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    template <class S> void state(S& s);
    void useBios(bool colecos);
    void looked(u32 a);
    void catchUp(u32 more = 0);
    void sound();
    u8 pad(u32 buttons) const;

    Z80 z80_{this};
    SegaVdp vdp_;
    SegaSound sound_;
    Mixer mixer_{223722};
    Board board_ = PLAIN;
    const u8* bios_ = nullptr;
    bool colecos_ = false;     // it's the maker's own
    u8 ram_[0x400] = {};
    u8 bank_ = 0, op_ = 0;
    bool keys_ = false;        // the controllers say what their keys are, rather than the sticks
    bool asking_ = false;      // the picture wants an interrupt, which it only gets as it begins to
    u64 clock_ = 0, frames_ = 0, heard_ = 0;
};

} // namespace gpem
