// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gp2x.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace gpem {

static constexpr u32 CRYSTAL = 7372800;

Gp2x::Gp2x() : ram_(RAM_SIZE), io_(0x8000), known_(0x8000), frame_(WIDTH * HEIGHT), cpu_(*this, Arm9::Model::ARM920T), linux_(*this) { reset(); }

void Gp2x::reset() {
    std::fill(ram_.begin(), ram_.end(), u8(0));
    std::fill(io_.begin(), io_.end(), u16(0));
    std::fill(frame_.begin(), frame_.end(), 0u);
    std::memset(palette_, 0, sizeof palette_);
    std::memset(blitter_, 0, sizeof blitter_);
    paletteAt_ = 0;
    sound = {};
    problem_.clear();
    trace.clear();
    time_ = frameStart_ = 0;
    // As the kernel leaves things: 200 MHz, and a 16-bit screen on /dev/fb0.
    io(0x910) = 0x4904;
    io(0x2816) = WIDTH - 1;
    io(0x2818) = HEIGHT - 1;
    io(0x2880) = 0x0004;
    io(0x28DA) = 0x04AB;
    io(0x28E4) = WIDTH - 1;
    io(0x28E8) = HEIGHT - 1;
    io(0x2906) = 1024;
    io(0x2908) = io(0x290C) = WIDTH * 2;
    io(0x290E) = io(0x2912) = FRAMEBUFFER & 0xFFFF;
    io(0x2910) = io(0x2914) = FRAMEBUFFER >> 16;
    cpu_.reset();
    sliceCycles_ = 0;
    clockChanged();
    linux_.reset();
}

u32 Gp2x::fclk() {
    const u32 v = io(0x910);
    return static_cast<u32>(u64(CRYSTAL) * ((v >> 8) + 8) / (((v >> 2 & 0x3F) + 2) << (v & 3)));
}

void Gp2x::clockChanged() {
    time_ = now();
    sliceCycles_ = cpu_.cycles();
    psPerCycle_ = SECOND / std::max(fclk(), 1000000u);
    cpu_.setBusRatio(1);
    cpu_.stop();
}

// ---------------------------------------------------------------- memory

u8* Gp2x::hostPage(u32 pa, bool) { return pa < RAM_SIZE ? &ram_[pa & ~0x3FFu] : nullptr; }

// CPU clocks at 200 MHz. SDRAM is 16 bits wide at half that speed; these are estimates.
Bus::Timing Gp2x::timing(u32 pa) {
    if (pa < RAM_SIZE) return {static_cast<int>(pa >> 10), 18, 4, 6, 44};
    return {-1, 20, 20, 10, 1};
}

u32 Gp2x::read(u32 pa, int bytes) {
    u32 v = 0;
    if (pa < RAM_SIZE) { std::memcpy(&v, &ram_[pa], static_cast<size_t>(bytes)); return v; }
    if (pa >> 16 == 0xC000) {
        if (bytes == 4) return ioRead(pa & 0xFFFC) | static_cast<u32>(ioRead((pa & 0xFFFC) | 2)) << 16;
        v = ioRead(pa & 0xFFFE);
        return bytes == 1 ? v >> (pa & 1) * 8 & 0xFF : v;
    }
    if (pa >> 8 == 0xE00200) {
        const u32 r = pa >> 2 & 63;
        return r == 13 ? blitter_[13] & ~1u : r == 14 ? 16 : blitter_[r]; // never busy, always room
    }
    return 0;
}

void Gp2x::write(u32 pa, u32 v, int bytes) {
    if (pa < RAM_SIZE) { std::memcpy(&ram_[pa], &v, static_cast<size_t>(bytes)); return; }
    if (pa >> 16 == 0xC000) {
        ioWrite(pa & 0xFFFE, static_cast<u16>(v));
        if (bytes == 4) ioWrite((pa & 0xFFFE) + 2, static_cast<u16>(v >> 16));
        return;
    }
    if (pa >> 8 == 0xE00200) {
        const u32 r = pa >> 2 & 63;
        if (r == 15 && blitFifo_.size() < 1u << 21) blitFifo_.push_back(v);
        blitter_[r] = v;
        if (r == 13 && (v & 1)) blit();
        else if (r == 15) blit(); // carries on when there's enough
    }
}

u32 Gp2x::fromPad(u32 b) {
    return (b & 8 ? UP : 0u) | (b & 1 ? LEFT : 0u) | (b & 2 ? DOWN : 0u) | (b & 4 ? RIGHT : 0u) | (b & 0x100 ? START : 0u) | (b & 0x200 ? SELECT : 0u) |
           (b & 0x10 ? L : 0u) | (b & 0x80 ? R : 0u) | (b & 0x40 ? A : 0u) | (b & 0x20 ? B : 0u) | (b & PAD_X ? X : 0u) | (b & PAD_Y ? Y : 0u) |
           (b & PAD_STICK ? STICK : 0u) | (b & PAD_VOLUP ? VOLUP : 0u) | (b & PAD_VOLDOWN ? VOLDOWN : 0u);
}

u32 Gp2x::buttonBits() const {
    // The stick has eight switches; a diagonal closes just its own.
    static const u8 stick[16] = {0, 1, 4, 2, 0x10, 0, 8, 4, 0x40, 0x80, 0, 1, 0x20, 0x40, 0x10, 0};
    const u32 b = buttons_;
    return stick[b & 15] | (b & START) << 4 | (b & SELECT) << 4 | (b & (L | R)) << 4 | (b & (A | B | X | Y)) << 4 |
           (b & VOLUP) << 4 | (b & VOLDOWN) << 4 | (b & STICK) << 4;
}

u16 Gp2x::ioRead(u32 a) {
    switch (a) {
        case 0x0902: return 0;                // clocks are steady
        case 0x0912: return io(0x910);
        case 0x0A00: tcountLatch_ = static_cast<u32>(now() / SECOND * CRYSTAL + now() % SECOND / 1000 * CRYSTAL / 1000000000ull); return static_cast<u16>(tcountLatch_);
        case 0x0A02: return static_cast<u16>(tcountLatch_ >> 16);
        case 0x1182: { // bit 4 is the screen's vertical sync, low while it lasts; bit 5 its horizontal
            const u64 line = (now() - frameStart_) % (SECOND / 60) * 60 * 262 / (SECOND / 1000) ; // thousandths of a line
            return static_cast<u16>((io(a) & ~0x30u) | (line / 1000 >= 4 ? 0x10 : 0) | (line % 1000 >= 80 ? 0x20 : 0));
        }
        case 0x1184: return static_cast<u16>(~buttonBits() | 0xFF);
        case 0x1186: { const u32 b = buttonBits(); return static_cast<u16>(~((b >> 16 & 1) << 7 | (b >> 17 & 1) << 6 | (b >> 18 & 1) << 11)); }
        case 0x1198: return static_cast<u16>(~(buttonBits() & 0xFF));
        case 0x2958: return static_cast<u16>(paletteAt_ >> 1);
        default: return io(a);
    }
}

void Gp2x::ioWrite(u32 a, u16 v) {
    io(a) = v;
    switch (a) {
        case 0x0910: clockChanged(); break;
        case 0x2958: paletteAt_ = v * 2u; break;
        case 0x295A: { // green and blue, then red
            u32& c = palette_[paletteAt_ >> 1 & 255];
            c = paletteAt_ & 1 ? (c & 0xFFFF) | (v & 0xFFu) << 16 : (c & 0xFF0000) | v;
            paletteAt_ = (paletteAt_ + 1) & 511;
            break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------- 2D graphics

static u32 rop3(u32 code, u32 pat, u32 src, u32 dst) {
    u32 r = 0;
    for (u32 i = 0; i < 8; i++) if (code >> i & 1) r |= (i & 4 ? pat : ~pat) & (i & 2 ? src : ~src) & (i & 1 ? dst : ~dst);
    return r;
}

void Gp2x::blit() {
    if (!(blitter_[13] & 1)) return;
    const u32 dctl = blitter_[0], sctl = blitter_[3], pctl = blitter_[8], ctl = blitter_[12];
    const u32 w = blitter_[11] & 0x7FF, h = blitter_[11] >> 16 & 0x7FF;
    const int dbpp = dctl & 0x20 ? 16 : 8, sbpp = sctl & 0x40 ? 1 : sctl & 0x20 ? 16 : 8;
    const int pbpp = pctl & 0x10 ? 1 : pctl & 8 ? 16 : 8;
    const bool useSrc = sctl & 0x80, video = sctl & 0x100, usePat = pctl & 0x20;
    const u32 rop = ctl & 0xFF, sfirst = sctl & 0x1F, dfirst = dctl & 0x1F, yoff = pctl & 7;
    size_t row = 0;
    if (useSrc && !video) { // the CPU feeds the pixels in, a whole number of words for each line
        row = (sfirst + w * static_cast<u32>(sbpp) + 31) / 32;
        if (blitFifo_.size() < row * h) return;
    }
    const int dx = ctl & 0x100 ? 1 : -1, dy = ctl & 0x200 ? 1 : -1;
    const u32 key = ctl >> 16, mask = dbpp == 16 ? 0xFFFF : 0xFF;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            const u32 dbit = blitter_[1] * 8 + dfirst + static_cast<u32>(dy * int(y * blitter_[2]) * 8 + dx * int(x) * dbpp);
            const u32 da = dbit >> 3;
            if (da + 1 >= RAM_SIZE) continue;
            u32 s = 0, p = 0, d = ram_[da];
            if (dbpp == 16) d |= static_cast<u32>(ram_[da + 1]) << 8;
            if (useSrc) {
                if (video) {
                    const u32 sbit = blitter_[4] * 8 + sfirst + static_cast<u32>(dy * int(y * blitter_[5]) * 8 + dx * int(x) * sbpp), sa = sbit >> 3;
                    if (sa + 1 < RAM_SIZE) s = sbpp == 1 ? ram_[sa] >> (sbit & 7) & 1 : sbpp == 8 ? ram_[sa] : ram_[sa] | static_cast<u32>(ram_[sa + 1]) << 8;
                } else {
                    const u32 sbit = sfirst + x * static_cast<u32>(sbpp);
                    s = blitFifo_[y * row + (sbit >> 5)] >> (sbit & 31) & ((1u << sbpp) - 1);
                }
                if ((ctl & 0x800) && sbpp != 1 && s == key) continue;
                if (sbpp == 1) { if ((ctl & 0x800) && !s) continue; s = s ? blitter_[6] : blitter_[7]; }
            }
            if (usePat) {
                const u32 px = x & 7, py = (y + yoff) & 7;
                if (pbpp == 1) p = blitter_[32 + (py >> 2)] >> ((py & 3) * 8 + px) & 1 ? blitter_[9] : blitter_[10];
                else if (pbpp == 8) p = blitter_[32 + py * 2 + (px >> 2)] >> (px & 3) * 8;
                else p = blitter_[32 + ((py * 4 + (px >> 1)) & 31)] >> (px & 1) * 16;
            }
            const u32 r = rop3(rop, p, s, d) & mask;
            ram_[da] = static_cast<u8>(r);
            if (dbpp == 16) ram_[da + 1] = static_cast<u8>(r >> 8);
        }
    }
    blitFifo_.clear();
    blitter_[13] &= ~1u;
}

// ---------------------------------------------------------------- picture

void Gp2x::render() {
    if (!(io(0x2880) & 0x7C)) { std::fill(frame_.begin(), frame_.end(), 0u); return; }
    const u32 base = io(0x2912) | static_cast<u32>(io(0x2914)) << 16, bpp = io(0x28DA) >> 9 & 3;
    const u32 pitch = io(0x290C), vscale = io(0x2908) | static_cast<u32>(io(0x290A)) << 16, hscale = io(0x2906);
    for (u32 y = 0; y < HEIGHT; y++) {
        // The vertical step is in bytes, and always lands on the start of a line.
        const u32 line = base + (pitch ? static_cast<u32>(u64(y) * vscale / pitch) * pitch : 0);
        for (u32 x = 0; x < WIDTH; x++) {
            const u32 sx = x * hscale >> 10, at = line + (bpp == 0 ? sx / 2 : bpp == 1 ? sx : bpp == 2 ? sx * 2 : sx * 3);
            u32 c = 0;
            if (at + 4 <= RAM_SIZE) {
                const u8* p = &ram_[at];
                if (bpp == 0) c = palette_[p[0] >> (sx & 1) * 4 & 15];
                else if (bpp == 1) c = palette_[p[0]];
                else if (bpp == 2) {
                    const u32 v = p[0] | static_cast<u32>(p[1]) << 8, r = v >> 11, g = v >> 5 & 63, b = v & 31;
                    c = (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
                } else c = p[0] | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16;
            }
            frame_[y * WIDTH + x] = c;
        }
    }
}

// ---------------------------------------------------------------- sound

void Gp2x::playUntilNow() {
    const Time step = SECOND / AUDIO_RATE;
    const Time t = now();
    for (; sound.made + step <= t; sound.made += step) {
        for (sound.phase += sound.rate; sound.phase >= AUDIO_RATE; sound.phase -= AUDIO_RATE) {
            if (sound.at + 1 < sound.queue.size()) { sound.left = sound.queue[sound.at]; sound.right = sound.queue[sound.at + 1]; sound.at += 2; }
            else sound.left = sound.right = 0;
        }
        audio_.push_back(static_cast<int16_t>(sound.left * int(sound.volume) / 100));
        audio_.push_back(static_cast<int16_t>(sound.right * int(sound.volume) / 100));
    }
    if (sound.at > 16384) { sound.queue.erase(sound.queue.begin(), sound.queue.begin() + static_cast<std::ptrdiff_t>(sound.at)); sound.at = 0; }
}

// ---------------------------------------------------------------- running

void Gp2x::runUntil(Time end) {
    while (now() < end) {
        Time until = end;
        if (linux_.schedule(until)) { // a program is ready: it may run until then
            const Time n = now();
            cpu_.run(until > n ? (until - n) / psPerCycle_ + 1 : 1);
            linux_.stopped();
        } else {
            time_ = std::max(now(), until); // everything is waiting
            sliceCycles_ = cpu_.cycles();
        }
    }
}

void Gp2x::runFrame() {
    runUntil(frameStart_ + SECOND / 60);
    frameStart_ += SECOND / 60;
    playUntilNow();
    render();
}

} // namespace gpem
