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
    printed_.clear();
    touchUsed_ = touching_ = touchLifted_ = false;
    trace.clear();
    time_ = frameStart_ = 0;
    // As the kernel leaves things: 200 MHz, and a 16-bit screen on /dev/fb0.
    io(0x910) = 0x4904;
    io(0x1836) = 0x2330; // which chip this is
    io(0x904) = 0xFFFE;  // the second processor isn't clocked,
    io(0x3B48) = 0x0082; // and is held in reset
    irq2Source_ = irq2Fiq_ = 0;
    irq2Mask_ = ~0u;
    blitFifo_.clear();
    second_.running = false;
    second_.bank = 2;
    second_.time = 0;
    second_.cpu.reset();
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
    video_.reset();
    linux_.reset();
}

std::string Gp2x::lastWords() const {
    std::vector<std::string> lines(1);
    for (const char c : printed_ + "\n") {
        if (c == '\n' || c == '\r') { if (lines.back().find_first_not_of(' ') != std::string::npos) lines.emplace_back(); else lines.back().clear(); }
        else if (lines.back().size() < 120) lines.back() += c == '\t' ? ' ' : c >= 32 && c < 127 ? c : '?';
    }
    lines.pop_back();
    // SDL says these every time, and they never matter.
    std::erase_if(lines, [](const std::string& l) { return l.find("touchscreen calibration") != std::string::npos || l.rfind("SDL_GP2X: ", 0) == 0 || l.rfind("SDL_SYS_", 0) == 0; });
    std::string s;
    for (size_t i = lines.size() > 6 ? lines.size() - 6 : 0; i < lines.size(); i++) s += (s.empty() ? "" : "\n") + lines[i];
    return s;
}

std::string Gp2x::missingFiles() const {
    std::string s;
    if (now() - linux_.launched() < 20 * SECOND) for (const std::string& f : linux_.missing()) s += (s.empty() ? "" : ", ") + f.substr(f.rfind('/') + 1);
    return s;
}

// The program has ended: start the menu again, on a console as it is at switch-on.
void Gp2x::backToMenu() {
    if (!problem_.empty()) notice_ = problem_;
    else if (now() - linux_.launched() < 3 * SECOND && !missingFiles().empty()) { notice_ = "It couldn't find: " + missingFiles(); noticeAt_ = missingAt(); }
    linux_.passTime();
    const std::string said = std::move(trace);
    start(linux_.menu());
    trace = said + trace;
}

u32 Gp2x::fclk() {
    const u32 v = io(0x910);
    return static_cast<u32>(u64(CRYSTAL) * ((v >> 8) + 8) / (((v >> 2 & 0x3F) + 2) << (v & 3)));
}

void Gp2x::clockChanged() {
    time_ = now();
    sliceCycles_ = cpu_.cycles();
    // Each processor divides the fast clock for itself.
    const u32 f = std::max(fclk(), 1000000u), divide = io(0x91C);
    psPerCycle_ = SECOND / (f / ((divide & 7) + 1));
    second_.psPerCycle = SECOND / (f / ((divide >> 6 & 7) + 1));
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
    if (pa < RAM_SIZE) { std::memcpy(&ram_[pa], &v, static_cast<size_t>(bytes)); watch_.changed(pa, static_cast<size_t>(bytes)); return; }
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

void Gp2x::setTouch(bool down, int x, int y) {
    if (down) {
        if (!touching_) touchReads_ = 0;
        touching_ = true;
        touchLifted_ = false;
        touchX_ = std::clamp(x, 0, WIDTH - 1);
        touchY_ = std::clamp(y, 0, HEIGHT - 1);
    } else if (touching_ && !touchLifted_) {
        touchLifted_ = true;
        touchWait_ = 15;
    }
}

std::array<u16, 4> Gp2x::touchSample() {
    if (!touching_) return {};
    touchReads_++;
    // The middle of the pixel; y counts up from the bottom.
    return {0xB400, static_cast<u16>(200 + (touchX_ * 2 + 1) * 3750 / 640), static_cast<u16>(200 + (479 - touchY_ * 2) * 3750 / 480), 0};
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
        case 0x4500: return static_cast<u16>(irq2Source_);
        case 0x4502: return static_cast<u16>(irq2Source_ >> 16);
        case 0x4510: case 0x4512: { // the one being asked for: the lowest
            const u32 on = irq2Source_ & ~irq2Mask_, one = on & (~on + 1);
            return static_cast<u16>(a & 2 ? one >> 16 : one);
        }
        case 0x4514: { const u32 on = irq2Source_ & ~irq2Mask_; u32 n = 0; while (on && !(on >> n & 1)) n++; return static_cast<u16>(n); }
        case 0x2958: return static_cast<u16>(paletteAt_ >> 1);
        default: return io(a);
    }
}

void Gp2x::ioWrite(u32 a, u16 v) {
    if (a >> 6 == 0x3B00 >> 6 || a >> 4 == 0x3B40 >> 4) { // the processors' doorbells
        if (a < 0x3B40) { // 16 each: writing one rings it on the other side
            io(a) = v;
            io(a < 0x3B20 ? 0x3B44 : 0x3B46) |= static_cast<u16>(1 << (a >> 1 & 15));
        } else if (a == 0x3B44 || a == 0x3B46) io(a) &= static_cast<u16>(~v); // answered
        else io(a) = v;
        if (a == 0x3B48) controlSecond();
        secondInterrupts();
        if (second_.running) cpu_.stop(); // let it see that now
        return;
    }
    if (a >> 5 == 0x4500 >> 5) {
        const u32 shift = (a & 2) * 8, part = static_cast<u32>(v) << shift, keep = ~(0xFFFFu << shift);
        if ((a & ~3u) == 0x4500) irq2Source_ &= ~part;
        else if ((a & ~3u) == 0x4504) irq2Fiq_ = (irq2Fiq_ & keep) | part;
        else if ((a & ~3u) == 0x4508) irq2Mask_ = (irq2Mask_ & keep) | part;
        secondInterrupts();
        return;
    }
    if (a == 0x2846) { io(a) = static_cast<u16>((v & ~3u) | (io(a) & 3 & ~v)); return; } // the flags are cleared by writing them
    io(a) = v;
    switch (a) {
        case 0x0904: controlSecond(); break;
        case 0x091C: case 0x0910: clockChanged(); break;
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
    const u32 dx = ctl & 0x100 ? 1 : ~0u, dy = ctl & 0x200 ? 1 : ~0u; // forwards or backwards, wrapping
    const u32 key = ctl >> 16, mask = dbpp == 16 ? 0xFFFF : 0xFF;
    for (u32 y = 0; y < h; y++) {
        for (u32 x = 0; x < w; x++) {
            const u32 dbit = blitter_[1] * 8 + dfirst + dy * y * blitter_[2] * 8 + dx * x * static_cast<u32>(dbpp);
            const u32 da = dbit >> 3;
            if (da + 1 >= RAM_SIZE) continue;
            u32 s = 0, p = 0, d = ram_[da];
            if (dbpp == 16) d |= static_cast<u32>(ram_[da + 1]) << 8;
            if (useSrc) {
                if (video) {
                    const u32 sbit = blitter_[4] * 8 + sfirst + dy * y * blitter_[5] * 8 + dx * x * static_cast<u32>(sbpp), sa = sbit >> 3;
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
            watch_.changed(da, static_cast<size_t>(dbpp / 8));
        }
    }
    blitFifo_.clear();
    blitter_[13] &= ~1u;
}

// ---------------------------------------------------------------- picture

static u32 rgb(int y, int u, int v) {
    // ITU-R 601, with black at 16 and white at 235
    const int c = 298 * (y - 16) + 128, d = u - 128, e = v - 128;
    auto clip = [](int x) { return static_cast<u32>(std::clamp(x >> 8, 0, 255)); };
    return clip(c + 409 * e) << 16 | clip(c - 100 * d - 208 * e) << 8 | clip(c + 516 * d);
}

// The two video regions, A and B, show Y U Y V pixels, scaled. Each may be split into a top
// and a bottom, with a picture each.
void Gp2x::drawVideo(int region, u32* line, u32 y) {
    const u32 r = region ? 0x28B0 : 0x2886, effect = io(0x2882) >> (region ? 5 : 0);
    const u32 x0 = io(r + 0x10), x1 = std::min<u32>(io(r + 0x12), WIDTH - 1);
    u32 top = io(r + 0x14), last = io(r + 0x16);
    bool bottom = false;
    if (y > last && (effect & 0x10)) { bottom = true; top = last + 1; last = io(r + 0x18); }
    if (y < top || y > last || x0 > x1) return;
    const u32 b = bottom ? 1 : 0;
    const u32 hscale = io(r + b * 2), vscale = io(r + 4 + b * 4) | static_cast<u32>(io(r + 6 + b * 4)) << 16, width = io(r + 12 + b * 2);
    const u32 base = (io(r + 0x1E + b * 8) | static_cast<u32>(io(r + 0x20 + b * 8)) << 16) & ~3u; // whole pairs of pixels
    const bool flipX = effect & (bottom ? 2 : 8), flipY = effect & (bottom ? 1 : 4);
    const u32 row = flipY ? last - y : y - top, start = base + (width ? static_cast<u32>(u64(row) * vscale / width) * width * 2 : 0);
    for (u32 x = x0; x <= x1; x++) {
        const u32 sx = (flipX ? x1 - x : x - x0) * hscale >> 10, at = start + (sx & ~1u) * 2;
        if (at > RAM_SIZE - 4 || at < start) continue;
        const u8* p = &ram_[at];
        line[x] = rgb(p[(sx & 1) * 2], p[1], p[3]);
    }
}

// The still picture: one plane that up to four windows, and a fifth of the whole screen, look
// on to. Each window is solid, or lets what's under it show through one color or all over.
void Gp2x::drawStill(int region, u32* out, u32 y) {
    u32 x0 = 0, x1 = WIDTH - 1;
    if (region < 4) {
        const u32 w = 0x28E2 + static_cast<u32>(region) * 8;
        if (y < io(w + 4) || y > io(w + 6)) return;
        x0 = io(w);
        x1 = std::min<u32>(io(w + 2), WIDTH - 1);
    }
    const u32 mode = io(0x28DC) >> region * 2 & 3, alpha = (io(0x28DE) | static_cast<u32>(io(0x28E0)) << 12) >> region * 4 & 15;
    const u32 bpp = io(0x28DA) >> 9 & 3, pitch = io(0x290C), hscale = io(0x2906);
    // The vertical step is in bytes, and always lands on the start of a line. The scaler is
    // one unit: with no change across, there's none down either.
    const u32 vscale = hscale == 1024 ? pitch : io(0x2908) | static_cast<u32>(io(0x290A)) << 16;
    const u32 line = (io(0x2912) | static_cast<u32>(io(0x2914)) << 16) + (pitch ? static_cast<u32>(u64(y) * vscale / pitch) * pitch : 0);
    const u32 keyMask = bpp == 2 ? 0xF8FCF8 : 0xFFFFFF, key = (static_cast<u32>(io(0x2904) & 0xFF) << 16 | io(0x2902)) & keyMask;
    for (u32 x = x0; x <= x1; x++) {
        const u32 sx = x * hscale >> 10, at = line + (bpp == 0 ? sx / 2 : bpp == 1 ? sx : bpp == 2 ? sx * 2 : sx * 3);
        u32 c = 0;
        if (at <= RAM_SIZE - 4) {
            const u8* p = &ram_[at];
            if (bpp == 0) c = palette_[p[0] >> (sx & 1) * 4 & 15];
            else if (bpp == 1) c = palette_[p[0]];
            else if (bpp == 2) {
                const u32 v = p[0] | static_cast<u32>(p[1]) << 8, r = v >> 11, g = v >> 5 & 63, b = v & 31;
                c = (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
            } else c = p[0] | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16;
        }
        if (mode == 1 && (c & keyMask) == key) continue;
        if (mode == 2) {
            const u32 under = out[x], n = 15 - alpha;
            c = (((c & 0xFF00FF) * alpha + (under & 0xFF00FF) * n + 0x080008) / 15 & 0xFF00FF) | (((c >> 8 & 0xFF) * alpha + (under >> 8 & 0xFF) * n + 7) / 15 & 0xFF) << 8;
        }
        out[x] = c;
    }
}

// What /dev/fb0 and fb1 can be told besides the usual
void Gp2x::framebufferMessage(bool second, u32 kind, u32 value) {
    const auto mix = [&](u32 mode, u32 alpha) { io(0x28DC) = static_cast<u16>((io(0x28DC) & ~3) | mode); io(0x28DE) = static_cast<u16>((io(0x28DE) & ~15) | (alpha & 15)); };
    const u32 at = second ? FRAMEBUFFER1 : FRAMEBUFFER;
    switch (kind) {
        case 0: io(0x2880) &= ~4; io(0x28DA) &= ~1; break; // off
        case 1:                                            // on
            mix(0, 8);
            io(0x28DA) |= 1;
            io(0x2906) = 1024; io(0x2908) = 640; io(0x290A) = 0; io(0x290C) = 640;
            io(0x28E2) = 0; io(0x28E4) = WIDTH - 1; io(0x28E6) = 0; io(0x28E8) = HEIGHT - 1;
            io(0x290E) = io(0x2912) = static_cast<u16>(at);
            io(0x2910) = io(0x2914) = static_cast<u16>(at >> 16);
            io(0x2880) |= 4;
            break;
        case 4: io(0x2902) = 0xCCCC; io(0x2904) = 0xCC; mix(1, 15); break; // what's under shows through this grey
        case 20: mix(2, value); break;
        case 21: mix(1, 15); break;
        default: break;
    }
}

void Gp2x::render() {
    const u32 layers = io(0x2880), stills = io(0x28DA);
    std::fill(frame_.begin(), frame_.end(), 0u);
    const int under = io(0x2884) & 0x400 ? 0 : 1; // which video region is behind the other
    for (u32 y = 0; y < HEIGHT; y++) {
        u32* line = &frame_[y * WIDTH];
        if (layers >> under & 1) drawVideo(under, line, y);
        if (layers >> (under ^ 1) & 1) drawVideo(under ^ 1, line, y);
        for (int i = 4; i >= 0; i--) if ((layers >> (i + 2) & 1) && (stills >> i * 2 & 1)) drawStill(i, line, y);
        if (layers & 0x200) { // the pointer: two bits a dot
            const u32 size = io(0x291E) & 0x7F, top = io(0x2922), left = io(0x2920);
            if (y < top || y >= top + size || size > 64) continue;
            const u32 at = (io(0x2930) | static_cast<u32>(io(0x2932)) << 16) + (y - top) * size / 4;
            const u32 front = static_cast<u32>(io(0x2924) & 0xFF) << 16 | (io(0x2924) & 0xFF00) | (io(0x2926) & 0xFF);
            const u32 back = static_cast<u32>(io(0x2928) & 0xFF) << 16 | (io(0x2928) & 0xFF00) | (io(0x292A) & 0xFF);
            for (u32 x = 0; x < size && left + x < WIDTH; x++) if (at + x / 4 < RAM_SIZE) {
                const u32 v = ram_[at + x / 4] >> (x & 3) * 2 & 3;
                if (v < 2) line[left + x] = v ? front : back; // 2 shows what's under it, 3 inverts it
                else if (v == 3) line[left + x] ^= 0xFFFFFF;
            }
        }
    }
}

// ---------------------------------------------------------------- the second processor

void Gp2x::controlSecond() {
    const u32 control = io(0x3B48), bank = control & 0x7F;
    if (bank != second_.bank) { second_.bank = bank; second_.cpu.flushTlb(); }
    const bool on = !(control & 0x80) && (io(0x904) & 1);
    if (control & 0x80) second_.cpu.reset(); // held at its first instruction
    if (on && !second_.running) second_.time = now();
    second_.running = on;
    if (on) cpu_.stop(); // so that it starts right away
}

void Gp2x::secondInterrupts() {
    if (io(0x3B46) && (io(0x3B42) & 1)) irq2Source_ |= 1u << 26;
    const u32 on = irq2Source_ & ~irq2Mask_;
    second_.cpu.setIrq(on & ~irq2Fiq_);
    second_.cpu.setFiq(on & irq2Fiq_);
}

// Brings it up to the main processor's time.
void Gp2x::runSecond() {
    const Time t = now();
    if (!second_.running) return;
    while (second_.running && second_.time < t) {
        const u64 before = second_.cpu.cycles();
        second_.cpu.run((t - second_.time) / second_.psPerCycle + 1);
        const u64 ran = second_.cpu.cycles() - before;
        if (!ran) break;
        second_.time += ran * second_.psPerCycle;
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
        // With both processors going, they take turns too short for either to notice.
        if (second_.running && !(second_.cpu.halted() && !io(0x3B46))) until = std::min(end, now() + 20000000);
        if (linux_.schedule(until)) { // a program is ready: it may run until then
            const Time n = now();
            cpu_.run(until > n ? (until - n) / psPerCycle_ + 1 : 1);
            linux_.stopped();
        } else {
            time_ = std::max(now(), until); // everything is waiting
            sliceCycles_ = cpu_.cycles();
        }
        runSecond();
    }
}

void Gp2x::runFrame() {
    io(0x2846) |= 2; // vertical sync
    if (io(0x2846) & 0x20) { irq2Source_ |= 1; secondInterrupts(); }
    runUntil(frameStart_ + SECOND / 60);
    frameStart_ += SECOND / 60;
    playUntilNow();
    video_.frame();
    render();
    // SDL needs to see a touch twice before it believes it.
    if (touchLifted_ && (touchReads_ >= 3 || !--touchWait_)) touching_ = touchLifted_ = false;
    if (linux_.menuDue()) backToMenu();
}

} // namespace gpem
