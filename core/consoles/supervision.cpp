// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "supervision.h"
#include "../state.h"

namespace gpem {

// Registers, from 0x2000
enum : u32 { WIDTH = 0x00, XPOS = 0x02, YPOS = 0x03, TONE0 = 0x10, TONE1 = 0x14, DMA = 0x18, PAD = 0x20, LINK = 0x21, LINK_WAY = 0x22, TIMER = 0x23, TIMER_OFF = 0x24, DMA_OFF = 0x25, SYSTEM = 0x26, IRQ = 0x27, NOISE = 0x28 };

static std::vector<u8> whole(std::vector<u8> d) { // in 16 KB banks, and at least the two that show at once
    if (d.empty()) d.push_back(0xFF);
    if (d.size() % 0x4000) d.resize((d.size() / 0x4000 + 1) * 0x4000, 0xFF);
    if (d.size() == 0x4000) d.insert(d.end(), d.begin(), d.begin() + 0x4000);
    return d;
}

bool Supervision::mine(const std::vector<u8>& d) { // the vectors, at the end, must lead into the cartridge
    if (d.size() < 0x4000 || d.size() > 0x80000 || d.size() % 0x4000) return false;
    const size_t e = d.size();
    const auto good = [&](size_t at) { return (d[at + 1] >= 0x80 && (d[at] | d[at + 1] << 8) < 0xFFFA); };
    return good(e - 6) && good(e - 4) && good(e - 2);
}

Supervision::Supervision(std::vector<u8> rom) : Console(160, 160, whole(std::move(rom))) {
    cpu_.cmos = cpu_.exact = true;
    reset();
}

void Supervision::reset() {
    std::memset(ram_, 0, sizeof ram_);
    std::memset(screen_, 0, sizeof screen_);
    std::memset(reg_, 0, sizeof reg_);
    clock_ = frames_ = 0;
    timer_ = 0;
    timerDone_ = dmaDone_ = false;
    for (Tone& t : tone_) t = {};
    noise_ = {};
    noise_.shift = 1;
    dma_ = {};
    cpu_.reset();
}

void Supervision::runFrame() {
    const u64 end = ++frames_ * CLOCK / 60;
    while (clock_ < end) cpu_.step();
}

void Supervision::interrupts() { cpu_.irqLine = (timerDone_ && (reg_[SYSTEM] & 2)) || (dmaDone_ && (reg_[SYSTEM] & 4)); }

void Supervision::tick() {
    clock_++;
    if (timer_ && !--timer_) { timerDone_ = true; interrupts(); }
    if (clock_ % STEP == 0) sound();
    if (clock_ % FRAME == 0) {
        render();
        for (Tone& t : tone_) if (t.left) t.left--;
        if (noise_.left) noise_.left--;
        if (reg_[SYSTEM] & 1) cpu_.nmi();
    }
}

uint8_t Supervision::read(uint16_t a) {
    tick();
    if (a < 0x2000) return ram_[a];
    if (a < 0x4000) {
        const u32 r = a & 0x3F;
        switch (r) {
            case PAD: {
                static const u32 order[8] = {Console::RIGHT, Console::LEFT, DOWN, UP, B, A, SELECT, START};
                u8 v = 0xFF;
                for (int i = 0; i < 8; i++) if (buttons_ & order[i]) v &= static_cast<u8>(~(1 << i));
                return v;
            }
            case LINK: return static_cast<u8>((reg_[r] & 0xF0) | (reg_[LINK_WAY] & 0x0F));
            case TIMER_OFF: timerDone_ = false; interrupts(); return 0;
            case DMA_OFF: dmaDone_ = false; interrupts(); return 0;
            case IRQ: return static_cast<u8>((reg_[r] & 0xFC) | (timerDone_ ? 1 : 0) | (dmaDone_ ? 2 : 0));
            default: return reg_[r];
        }
    }
    if (a < 0x6000) return screen_[a & 0x1FFF];
    if (a < 0x8000) return 0xFF;
    return a < 0xC000 ? cartridge(reg_[SYSTEM] >> 5, a) : cartridge(static_cast<u32>(rom_.size() / 0x4000 - 1), a);
}

void Supervision::write(uint16_t a, uint8_t v) {
    tick();
    if (a < 0x2000) { ram_[a] = v; return; }
    if (a >= 0x4000) { if (a < 0x6000) screen_[a & 0x1FFF] = v; return; }
    const u32 r = a & 0x3F;
    reg_[r] = v;
    switch (r) {
        case TONE0: case TONE0 + 1: tone_[0].at = 0; break;
        case TONE1: case TONE1 + 1: tone_[1].at = 0; break;
        case TONE0 + 3: tone_[0].left = v + 1; break;
        case TONE1 + 3: tone_[1].left = v + 1; break;
        case NOISE + 1: noise_.left = v + 1; break;
        case NOISE + 2: noise_.shift = 1; noise_.at = 0; break;
        case DMA + 4: dma_ = {0, 0, (v & 0x80) != 0}; break;
        case TIMER: timer_ = (v ? v : 256u) * (reg_[SYSTEM] & 0x10 ? 16384 : 256); break;
        case SYSTEM: interrupts(); break;
        default: break;
    }
}

void Supervision::sound() {
    int side[2] = {}; // right, left
    for (u32 i = 0; i < 2; i++) {
        const u8* const r = reg_ + TONE0 + i * 4;
        const u32 period = (r[0] | (r[1] & 7u) << 8) * 32;
        if (!period) continue;
        Tone& t = tone_[i];
        static const u32 duty[4] = {28, 24, 16, 9}; // thirty-seconds
        if (((r[2] & 0x40) || t.left) && t.at <= period * duty[r[2] >> 4 & 3] / 32) side[i] += (r[2] & 15) * 256;
        t.at += STEP;
        if (t.at >= period) t.at = (t.at - period) % period;
    }
    const u8* const n = reg_ + NOISE;
    if ((n[2] & 0x10) && ((n[2] & 2) || noise_.left)) {
        const u32 top = n[2] & 1 ? 0x2000 : 0x40;
        const int v = noise_.shift & top ? (n[0] & 15) * 256 : 0;
        if (n[2] & 4) side[0] += v;
        if (n[2] & 8) side[1] += v;
        noise_.at += STEP;
        if (noise_.at >= 256u * (1 + (n[0] >> 4))) {
            noise_.at = 0;
            const bool in = ((noise_.shift & top) != 0) != ((noise_.shift & top >> 1) != 0);
            noise_.shift = static_cast<u16>(noise_.shift << 1 | (in ? 1 : 0));
        }
    }
    if (dma_.on) { // four-bit samples, two to a byte, from RAM or any bank of the cartridge
        const u8* const d = reg_ + DMA;
        const u32 a = ((d[0] | d[1] << 8) + dma_.at / 2) & 0xFFFF;
        const u8 b = a < 0x2000 ? ram_[a] : a >= 0x8000 ? (a < 0xC000 ? cartridge(d[3] >> 4 & 7, a) : cartridge(static_cast<u32>(rom_.size() / 0x4000 - 1), a)) : 0;
        const int v = (dma_.at & 1 ? b & 15 : b >> 4) * 256;
        if (d[3] & 4) side[0] += v;
        if (d[3] & 8) side[1] += v;
        dma_.clocks += STEP;
        if (dma_.clocks >= 256u * (1 + (d[3] & 3))) {
            dma_.clocks = 0;
            if (++dma_.at >= (d[2] ? d[2] : 256u) * 32) { dma_.on = false; dmaDone_ = true; interrupts(); }
        }
    }
    mixer_.add(side[1], side[0], audio_);
}

void Supervision::render() {
    static const u32 shades[4] = {0xE0E0E0, 0xB9B9B9, 0x545454, 0x121212};
    if (!(reg_[SYSTEM] & 8)) { std::fill(frame_.begin(), frame_.end(), shades[0]); return; }
    u32 line = reg_[XPOS] / 4u + reg_[YPOS] * 0x30u;
    const u32 fine = reg_[XPOS] & 3u, wide = std::min<u32>(160, reg_[WIDTH] | 3u); // the last four dots or so may be off
    for (u32 y = 0; y < 160; y++) {
        for (u32 x = 0; x < 160; x++) {
            const u32 at = x + fine;
            frame_[y * 160 + x] = shades[x < wide ? screen_[(line + at / 4) & 0x1FFF] >> (at & 3) * 2 & 3 : 0];
        }
        line += 0x30;
        if (line >= 0x1FE0) line = 0; // it wraps early
    }
}

template <class S> void Supervision::state(S& s) {
    cpu_.state(s);
    s.block(ram_, sizeof ram_); s.block(screen_, sizeof screen_); s(reg_);
    s(clock_); s(frames_); s(timer_); s(timerDone_); s(dmaDone_);
    for (Tone& t : tone_) { s(t.at); s(t.left); }
    s(noise_.at); s(noise_.left); s(noise_.shift); s(dma_.at); s(dma_.clocks); s(dma_.on);
    mixer_.state(s);
    if constexpr (std::is_same_v<S, StateReader>) // no further from the apps' frames than an instruction or two
        s.must(frames_ < u64(1) << 40 && clock_ + 1000 > frames_ * CLOCK / 60 && clock_ < frames_ * CLOCK / 60 + 1000 && tone_[0].left >= 0 && tone_[1].left >= 0 && noise_.left >= 0 && noise_.at < 1u << 20 && dma_.at < 1u << 20 && dma_.clocks < 1u << 20 && tone_[0].at < 1u << 20 && tone_[1].at < 1u << 20);
}

} // namespace gpem
