// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The ColecoVision: Texas Instruments' picture and sound chips, as the SG-1000 has, with a keypad on each controller.
// Opcode Games' Super Game Module is always plugged in, though nothing sees it unless it looks: 32 KB of memory, and General Instrument's sound chip.
// Its own BIOS isn't here, but it can be given; the one that's built in is ours, and small: see coleco_bios.s.
#pragma once
#include "../console.h"
#include "segavdp.h"
#include "z80.h"

namespace gpem {

// The AY-3-8910: three notes, noise, and a shape for how loud they are
class AySound {
public:
    void reset() { *this = AySound(); }
    void choose(u8 v) { which_ = v & 15; }
    void write(u8 v);
    u8 read() const { return reg_[which_]; }
    int tick(); // sixteen of the processor's cycles, which are eight of its own
    template <class S> void state(S& s) {
        s(reg_); s(which_); s(count_); s(high_); s(noiseCount_); s(shift_); s(shapeCount_); s(step_); s(half_);
        which_ &= 15; high_ &= 7;
        if (!shift_) shift_ = 1;
        if (step_ > 63) step_ = 0;
    }
private:
    u32 period(u32 i) const { return std::max(1u, reg_[i * 2] | reg_[i * 2 + 1] * 256u); }
    u32 loud() const; // where the shape has got to
    u8 reg_[16] = {};
    u8 which_ = 0, high_ = 0;
    u16 count_[3] = {}, noiseCount_ = 0;
    u32 shift_ = 1, shapeCount_ = 0;
    u8 step_ = 0;     // of the shape: sixteen in each part, and it's in the third or fourth ever after
    bool half_ = false;
};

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
    template <class S> void extra(S& s);
    void useBios(bool colecos);
    void looked(u32 a);
    void catchUp(u32 more = 0);
    void sound();
    u8 pad(u32 buttons) const;

    Z80 z80_{this};
    SegaVdp vdp_;
    SegaSound sound_;
    AySound ay_;
    Mixer mixer_{223722};
    Board board_ = PLAIN;
    const u8* bios_ = nullptr;
    bool colecos_ = false;     // it's the maker's own
    u8 ram_[0x400] = {};
    u8 bank_ = 0, op_ = 0;
    bool keys_ = false;        // the controllers say what their keys are, rather than the sticks
    bool module_ = false;      // whether anything's used the Super Game Module
    bool more_ = false, low_ = false; // and has its memory in place of what's from 0x2000, and of the BIOS
    u8 extra_[0x8000] = {};
    bool asking_ = false;      // the picture wants an interrupt, which it only gets as it begins to
    u64 clock_ = 0, frames_ = 0, heard_ = 0;
};

} // namespace gpem
