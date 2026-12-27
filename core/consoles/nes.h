// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Nintendo's Entertainment System, and the Famicom that it was in Japan.
#pragma once
#include "../console.h"
#include "m6502.h"
#include "nesapu.h"
#include "nescart.h"
#include "nesppu.h"

namespace gpem {

class Nes : public Console, private Bus6502 {
public:
    explicit Nes(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d) { return NesCart::known(d); }
    void reset() override;
    void runFrame() override;
    int players() const override { return 2; }
    std::vector<u8> memory() const override { return cart_.memory(); }
    void setMemory(const std::vector<u8>& d) override { cart_.setMemory(d); }
    u8 look(u16 a) { return a < 0x2000 ? ram_[a & 0x7FF] : cart_.read(a, 0); } // for tests
    u8 screen(u32 a) { return cart_.picture(static_cast<u16>(0x2000 + a), NesCart::PROGRAM); }
    void press();                // the button on the front

private:
    static constexpr int TOP = 8; // lines that a television doesn't show
    uint8_t read(uint16_t a) override;
    void write(uint16_t a, uint8_t v) override;
    u8 access(u16 a);
    void hold();                 // the buttons as they are
    void before(bool get);       // the parts of a cycle each side of when the data's there
    void after();
    void stolen(u16 a);          // cycles that the processor's kept waiting for, as memory's moved
    u32 clock() const { return cart_.pal() ? 1662607 : 1789773; }
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    template <class S> void state(S& s);

    M6502 cpu_{this};
    NesCart cart_;
    NesPpu ppu_{cart_};
    NesApu apu_;
    Mixer mixer_;
    u8 ram_[0x800] = {};
    u8 bus_ = 0;
    u64 cycle_ = 0, frames_ = 0, due_ = 0;
    u8 fifth_ = 0;               // of a PAL one, which has 16 dots to 5 cycles
    bool nmi_ = false;
    bool copy_ = false;          // sprites are waiting to be copied, from
    u8 from_ = 0;
    u8 pad_[2] = {}, strobe_ = 0, next_ = 0; // next: what's been written, until it's time to go out
    u64 padAt_[2] = {};
    bool resetting_ = false;
};

} // namespace gpem
