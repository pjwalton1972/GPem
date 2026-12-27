// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sega's Mega Drive, which was the Genesis in America.  All its time is counted in its crystal's: seven
// to a cycle of the 68000, fifteen to one of the Z80.
#pragma once
#include "../console.h"
#include "m68000.h"
#include "megavdp.h"
#include "segavdp.h"
#include "ym2612.h"
#include "z80.h"

namespace gpem {

class MegaDrive : public Console, private Bus68k, private Z80Bus, private MegaVdp::Source {
public:
    explicit MegaDrive(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    int players() const override { return 2; }
    u32 has() const override { return LEFT | RIGHT | UP | DOWN | A | B | Y | START | (six_ ? X | L | R | SELECT : 0); }
    std::string names() const override { return six_ ? "Y A,B B,A C,L X,X Y,R Z,SELECT Mode" : "Y A,B B,A C"; }
    std::vector<u8> memory() const override;
    void setMemory(const std::vector<u8>& d) override;

private:
    // The 68000's
    uint8_t read8(uint32_t a) override;
    uint16_t read16(uint32_t a) override;
    void write8(uint32_t a, uint8_t v) override;
    void write16(uint32_t a, uint16_t v) override;
    int iack(int level) override { vdp_.taken(level); return AUTOVECTOR; }
    // The Z80's
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    uint8_t in(uint16_t) override { return 0xFF; }
    void out(uint16_t, uint8_t) override {}
    // The picture's
    u16 fetch(u32 a) override;

    u64 now() const { return clock_ + static_cast<u64>(cpu_.elapsed()) * 7; }
    void wait(u64 until) { if (const u64 n = now(); until > n) clock_ += until - n; }
    u8 port(u32 a);
    void portWrite(u32 a, u8 v);
    u8 pad(u32 n);
    u16 picture(u32 a);
    void pictureWrite(u32 a, u16 v);
    void board(u32 a, u8 v);
    void second(u64 to);        // the Z80
    void sound(u64 to);
    bool runs() const { return !held_ && !asked_; }
    u32 hz() const { return vdp_.pal ? 53203424 : 53693175; }
    void show();
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    template <class S> void state(S& s);

    M68000 cpu_{this};
    Z80 z80_{this};
    MegaVdp vdp_{*this};
    Ym2612 fm_;
    SegaSound tone_;
    Mixer mixer_{223722};
    bool overseas_ = true, six_ = false;
    u8 ram_[0x10000] = {}, ramZ_[0x2000] = {};
    std::vector<u8> kept_;               // from keptAt_ on, with both of each pair even if only one's there
    u32 keptAt_ = 0;
    bool used_ = false, keeping_ = false; // whether it's in the way of the cartridge
    u8 bank_[8] = {};
    u64 clock_ = 0, clockZ_ = 0, frames_ = 0, heard_ = 0, fmBusy_ = 0, dmaFrom_ = 0, dmaTo_ = 0, padAt_ = 0, fresh_ = 0;
    u32 fmBeat_ = 0;
    int fmSide_[2] = {};
    bool held_ = true, asked_ = false;   // the Z80: in reset, and off its bus
    u16 bankZ_ = 0;
    u8 data_[3] = {}, control_[3] = {}, padStep_ = 0; // steps: four bits each
    int level_ = 0;                      // of interrupt, as it was an instruction ago
};

} // namespace gpem
