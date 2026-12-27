// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// NEC and Hudson's PC Engine, which was the TurboGrafx-16 in America: what's played from its HuCards.
#pragma once
#include "../console.h"
#include "huc6270.h"
#include "huc6280.h"

namespace gpem {

// Six voices, each a wave of 32 steps that programs draw
class EngineSound {
public:
    void reset();
    void write(u32 r, u8 v);
    void tick(std::vector<int16_t>& out, Mixer& mixer); // sixteen of its clocks: 32 of the processor's cycles
    template <class S> void state(S& s) {
        s(which_); s(all_); s(slow_); s(depth_);
        for (Voice& v : voice_) { s(v.period); s(v.control); s(v.sides); s(v.noise); s(v.wave); s(v.at); s(v.held); s(v.count); s(v.shift); s(v.beat); v.at &= 31; v.held &= 31; if (v.count < 0 || v.count > 0x20000) v.count = 0; if (v.beat < 0 || v.beat > 0x20000) v.beat = 0; for (u8& w : v.wave) w &= 31; }
        which_ &= 7;
    }
private:
    struct Voice { u16 period = 0; u8 control = 0, sides = 0, noise = 0, wave[32] = {}, at = 0, held = 0; int count = 0; u32 shift = 1; int beat = 0; } voice_[6];
    u8 which_ = 0, all_ = 0, slow_ = 0, depth_ = 0;
};

class PcEngine : public Console, private Huc6280::Bus {
public:
    explicit PcEngine(std::vector<u8> rom);
    static bool mine(const std::vector<u8>& d);
    void reset() override;
    void runFrame() override;
    int players() const override { return 2; }
    std::vector<u8> memory() const override { return used_ ? std::vector<u8>(kept_, kept_ + sizeof kept_) : std::vector<u8>(); }
    void setMemory(const std::vector<u8>& d) override;

private:
    u8 read(u32 a) override;
    void write(u32 a, u8 v) override;
    void idle() override { cycle(1); }
    u8 interrupts() override;
    void hurry(bool fast) override { fast_ = fast; }
    void cycle(int n) { clock_ += static_cast<u64>(n) * (fast_ ? 3 : 12); }
    u8 port(u32 a);
    void portWrite(u32 a, u8 v);
    void sound();
    void timer();
    u8 pad() const;
    void save(StateWriter& s) override;
    void load(StateReader& s) override;
    template <class S> void state(S& s);

    Huc6280 cpu_{*this};
    Huc6270 vdc_;
    EngineSound sound_;
    Mixer mixer_{223722};
    u8 bank(u32 b) const;        // which 8 KB of the cartridge
    std::vector<u8> more_;       // memory in the cartridge, which one of them has
    u8 ram_[0x2000] = {}, kept_[0x800] = {};
    bool used_ = false, america_ = false, big_ = false;
    bool fast_ = false;
    u64 clock_ = 0, frames_ = 0, heard_ = 0, timed_ = 0;
    u8 off_ = 0, reload_ = 0, count_ = 0, asked_ = 0, latch_ = 0, bus_ = 0xFF, page_ = 0;
    bool timing_ = false;
    u8 select_ = 0;                // the pads' two lines; and which one's next, above them
};

} // namespace gpem
