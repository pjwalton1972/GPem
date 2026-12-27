// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "coleco.h"
#include "../state.h"

namespace gpem {

#include "coleco_bios.inc"

static constexpr u32 CLOCK = 3579545;

static bool marked(const std::vector<u8>& d, size_t at) { return d.size() >= at + 0x24 && ((d[at] == 0xAA && d[at + 1] == 0x55) || (d[at] == 0x55 && d[at + 1] == 0xAA)) && d[at + 11] >= 0x80; }
bool Coleco::mine(const std::vector<u8>& d) { return marked(d, 0) || (d.size() > 0x8000 && d.size() % 0x4000 == 0 && marked(d, d.size() - 0x4000)); }

static std::vector<u8> tidy(std::vector<u8> d) {
    if (d.size() > 0x100000) d.resize(0x100000);
    size_t n = 0x8000;
    while (n < d.size()) n *= 2;
    d.resize(n, 0xFF);
    return d;
}

Coleco::Coleco(std::vector<u8> rom) : Console(256, 192, tidy(std::move(rom))) {
    vdp_.first = sound_.first = true;
    // Those that are bigger start in their last 16 KB, but for Activision's, which start in the first
    if (rom_.size() > 0x8000) board_ = rom_.size() == 0x10000 && marked(rom_, 0) && !marked(rom_, 0xC000) ? ACTIVISION : MEGACART;
    useBios(givenBios(NAME));
    reset();
}

void Coleco::useBios(bool colecos) {
    const std::vector<u8>* const own = colecos ? givenBios(NAME) : nullptr;
    colecos_ = own;
    bios_ = own ? own->data() : COLECO_BIOS;
}

void Coleco::reset() {
    vdp_.reset();
    sound_.reset();
    std::memset(ram_, 0, sizeof ram_);
    z80_ = Z80(this);
    bank_ = board_ == ACTIVISION ? 1 : 0;
    op_ = 0;
    keys_ = asking_ = false;
    clock_ = frames_ = heard_ = 0;
}

// Looking at the last few places in it is how a cartridge changes which part's there
void Coleco::looked(u32 a) {
    if (board_ == MEGACART && a >= 0xFFC0) bank_ = static_cast<u8>(a & (rom_.size() / 0x4000 - 1));
    if (board_ == ACTIVISION && a >= 0xFF90 && a < 0xFFC0 && !(a & 15)) bank_ = a >> 4 & 3;
}

uint8_t Coleco::read(uint16_t a) {
    if (a < 0x2000) return bios_[a];
    if (a < 0x6000) return 0xFF; // what plugs in at the front goes here
    if (a < 0x8000) return ram_[a & 0x3FF];
    if (board_ == PLAIN) return rom_[a & 0x7FFF];
    looked(a);
    const size_t part = a >= 0xC000 ? bank_ : board_ == ACTIVISION ? 0 : rom_.size() / 0x4000 - 1;
    return rom_[part * 0x4000 + (a & 0x3FFF)];
}

void Coleco::write(uint16_t a, uint8_t v) {
    if (a >= 0x6000 && a < 0x8000) ram_[a & 0x3FF] = v;
    else if (a >= 0x8000) looked(a);
}

// ---------------------------------------------------------------------------------------------

// As the SG-1000's: see sega8.cpp
void Coleco::catchUp(u32 more) {
    u32 at = 10;
    if (op_ == 0xED) { const u8 which = read(static_cast<u16>(z80_.PC - 1)); at = !(which & 0x80) ? 11 : which & 1 ? 15 : 12; }
    vdp_.run((clock_ + static_cast<u64>(z80_.t) + at) * 3 + 2 + more);
}

// Four lines and a button: for the stick and the left one, or for whichever key, and the right
u8 Coleco::pad(u32 b) const {
    u8 v = 0x7F;
    if (!keys_) {
        static const u32 ways[4] = {UP, RIGHT, DOWN, LEFT};
        for (int i = 0; i < 4; i++) if (b & ways[i]) v &= static_cast<u8>(~(1 << i));
        return b & B ? v & ~0x40 : v;
    }
    static const u8 LINES[12] = {0xA, 0xD, 7, 0xC, 2, 3, 0xE, 5, 1, 0xB, 9, 6}; // 0 to 9, * and #
    for (u32 i = 0; i < 12; i++) if (b & KEY0 << i) v &= static_cast<u8>(0xF0 | LINES[i]);
    return b & A ? v & ~0x40 : v;
}

uint8_t Coleco::in(uint16_t port) {
    switch (port >> 5 & 7) {
        case 5: catchUp(16); return port & 1 ? vdp_.status() : vdp_.data();
        case 7: return port & 2 ? pad(two_ ? buttons2_ : 0) : pad(buttons_);
        default: return 0xFF;
    }
}

void Coleco::out(uint16_t port, uint8_t v) {
    switch (port >> 5 & 7) {
        case 4: keys_ = true; break;
        case 5: catchUp(); if (port & 1) vdp_.control(v); else vdp_.data(v); break;
        case 6: keys_ = false; break;
        case 7: sound(); sound_.write(v); break;
        default: break;
    }
}

void Coleco::sound() {
    for (const u64 to = clock_ + static_cast<u64>(z80_.t); heard_ + 16 <= to; heard_ += 16) sound_.tick(audio_, mixer_);
}

void Coleco::runFrame() {
    const u64 end = ++frames_ * CLOCK / 60;
    while (clock_ + static_cast<u64>(z80_.t) < end) {
        const u32 before = z80_.m1Count;
        z80_.step();
        const bool asks = vdp_.interrupts();
        if (asks && !asking_) z80_.nmi();
        asking_ = asks;
        z80_.t += static_cast<int>(z80_.m1Count - before); // it's made to wait each time it fetches
        const u64 now = (clock_ + static_cast<u64>(z80_.t)) * 3 + 10;
        if (now < vdp_.wake()) continue;
        vdp_.run(now);
        if (!vdp_.done) continue;
        vdp_.done = false;
        for (u32 y = 0, at = 0; y < 192; y++) for (u32 x = 0; x < 256; x++) frame_[at++] = vdp_.dot(x, y);
    }
    sound();
    clock_ += static_cast<u64>(z80_.t);
    z80_.t = 0;
}

// ---------------------------------------------------------------------------------------------

template <class S> void Coleco::state(S& s) {
    Z80& z = z80_;
    s(z.A); s(z.F); s(z.BC); s(z.DE); s(z.HL); s(z.A_); s(z.F_); s(z.BC_); s(z.DE_); s(z.HL_); s(z.IX); s(z.IY); s(z.SP); s(z.PC); s(z.WZ);
    s(z.I); s(z.R); s(z.iff1); s(z.iff2); s(z.halted); s(z.im); s(z.eiDelay);
    vdp_.state(s);
    sound_.state(s);
    mixer_.state(s);
    s.block(ram_, sizeof ram_);
    s(bank_); s(op_); s(keys_); s(asking_); s(clock_); s(frames_); s(heard_);
}
void Coleco::save(StateWriter& s) { s(colecos_); state(s); }
void Coleco::load(StateReader& s) {
    bool colecos = colecos_;
    s(colecos);
    if (colecos != colecos_) { const bool was = colecos_; useBios(colecos); if (colecos_ != colecos) { useBios(was); s.must(false); } }
    state(s);
    z80_.t = 0;
    s.must(z80_.im < 3 && frames_ < u64(1) << 40);
    // One that was left on ours saying that it needs Coleco's starts afresh, now that it's here
    if (!colecos_ && givenBios(NAME) && z80_.PC < 0x1FFF && bios_[z80_.PC] == 0x18 && bios_[z80_.PC + 1] == 0xFE) s.must(false);
    s.must(bank_ < (board_ == PLAIN ? 1 : rom_.size() / 0x4000));
    const u64 due = frames_ * CLOCK / 60;
    s.must(clock_ >= due && clock_ < due + 1000 && heard_ <= clock_ && heard_ + 16 > clock_ && vdp_.wake() > clock_ * 3 && vdp_.wake() <= clock_ * 3 + 2 * SegaVdp::LINE);
}

} // namespace gpem
