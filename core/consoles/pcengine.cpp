// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "pcengine.h"
#include "../state.h"
#include <cmath>

namespace gpem {

void EngineSound::reset() { which_ = all_ = slow_ = depth_ = 0; for (Voice& v : voice_) v = {}; }

void EngineSound::write(u32 r, u8 v) {
    if (r == 0) { which_ = v & 7; return; }
    if (r == 1) { all_ = v; return; }
    if (r == 8) { slow_ = v; return; }
    if (r == 9) { depth_ = v; return; }
    if (which_ > 5) return;
    Voice& w = voice_[which_];
    switch (r) {
        case 2: w.period = static_cast<u16>((w.period & 0xF00) | v); break;
        case 3: w.period = static_cast<u16>((w.period & 0xFF) | (v & 15) << 8); break;
        case 4: if (w.control & 0x40 && !(v & 0x40)) w.at = 0; w.control = v; break;
        case 5: w.sides = v; break;
        case 6:
            if (w.control & 0x40) w.held = v & 31;
            else if (!(w.control & 0x80)) { w.wave[w.at] = v & 31; w.at = (w.at + 1) & 31; }
            break;
        case 7: if (which_ > 3) w.noise = v; break;
        default: break;
    }
}

void EngineSound::tick(std::vector<int16_t>& out, Mixer& mixer) {
    static const struct Table { int at[94]; Table() { for (int i = 0; i < 94; i++) at[i] = i > 60 ? 0 : static_cast<int>(330 * std::pow(10.0, -1.5 / 20 * i)); } } level; // 1.5 dB each
    int side[2] = {};
    const bool swing = depth_ & 3 && !(depth_ & 0x80); // the second voice bends the first, and isn't heard
    for (int i = 0; i < 6; i++) {
        Voice& w = voice_[i];
        if (!(w.control & 0x80)) continue;
        int now;
        if (w.control & 0x40) now = w.held;
        else if (i > 3 && w.noise & 0x80) {
            const int every = ((w.noise & 31) ^ 31) * 64;
            for (w.beat -= 16; w.beat <= 0; w.beat += every ? every : 32) w.shift = w.shift >> 1 | ((w.shift ^ w.shift >> 1 ^ w.shift >> 11 ^ w.shift >> 12 ^ w.shift >> 17) & 1) << 17;
            now = w.shift & 1 ? 31 : 0;
        } else {
            int period = w.period ? w.period : 0x1000;
            if (i == 0 && swing) { period = (period + ((voice_[1].wave[voice_[1].at] - 16) << ((depth_ & 3) - 1) * 2)) & 0xFFF; if (!period) period = 0x1000; }
            if (i == 1 && swing) period *= slow_ ? slow_ : 256;
            period = period > 0x1FFFF ? 0x1FFFF : period;
            if (period < 8) { w.at = (w.at + 16 / period) & 31; now = 16; } // too high to hear
            else { for (w.count -= 16; w.count <= 0; w.count += period) w.at = (w.at + 1) & 31; now = w.wave[w.at]; }
        }
        if (i == 1 && swing) continue;
        const int soft = 31 - (w.control & 31);
        side[0] += (now - 16) * level.at[soft + 2 * (15 - (w.sides >> 4)) + 2 * (15 - (all_ >> 4))];
        side[1] += (now - 16) * level.at[soft + 2 * (15 - (w.sides & 15)) + 2 * (15 - (all_ & 15))];
    }
    mixer.add(side[0], side[1], out);
}

// ---------------------------------------------------------------------------------------------

static u8 turned(u8 v) { v = static_cast<u8>(v >> 4 | v << 4); v = static_cast<u8>((v & 0xCC) >> 2 | (v & 0x33) << 2); return static_cast<u8>((v & 0xAA) >> 1 | (v & 0x55) << 1); }
static size_t start(const std::vector<u8>& d) { return d.size() % 0x2000 == 512 ? 512 : 0; } // after what a copier put there
// Programs start in the last page of the first bank. America's cards have their data lines the other way about, and so do some copies of them
static bool backwards(const std::vector<u8>& d, size_t at) { return d.size() >= at + 0x2000 && d[at + 0x1FFF] < 0xE0 && turned(d[at + 0x1FFF]) >= 0xE0; }

bool PcEngine::mine(const std::vector<u8>& d) {
    const size_t at = start(d);
    if (d.size() < at + 0x2000 || d.size() > 0x280200 || (d.size() - at) % 0x2000) return false;
    const bool back = backwards(d, at);
    const auto byte = [&](u32 i) { const u8 v = d[at + (i & 0x1FFF)]; return back ? turned(v) : v; };
    const u32 pc = byte(0x1FFE) | byte(0x1FFF) << 8;
    if (pc < 0xE000 || pc > 0xFFF0) return false;
    // There's no mark, but they all begin by saying which memory's where: TAM
    for (u32 i = 0; i < 24; i++) if (byte(pc + i) == 0x53) return true;
    return false;
}

static std::vector<u8> tidy(std::vector<u8> d) {
    const size_t at = start(d);
    const bool back = backwards(d, at);
    d.erase(d.begin(), d.begin() + static_cast<ptrdiff_t>(at));
    if (back) for (u8& b : d) b = turned(b);
    if (d.size() > 0x280000) d.resize(0x280000);
    d.resize(std::max<size_t>(0x2000, (d.size() + 0x1FFF) & ~size_t(0x1FFF)), 0xFF);
    return d;
}

PcEngine::PcEngine(std::vector<u8> rom) : Console(256, 240, rom) {
    const bool back = backwards(rom_, start(rom_));
    rom_ = tidy(std::move(rom_));
    // America's games look at which they're in, and stop if it's Japan's
    america_ = back;
    for (size_t i = 0; !america_ && i + 6 < rom_.size(); i++) america_ = rom_[i] == 0xAD && rom_[i + 1] == 0 && rom_[i + 2] == 0x10 && rom_[i + 3] == 0x29 && rom_[i + 4] == 0x40 && rom_[i + 5] == 0xF0;
    static const char POPULOUS[] = "POPULOUS";
    if (rom_.size() == 0x80000 && std::search(rom_.begin(), rom_.begin() + 0x2000, POPULOUS, POPULOUS + 8) != rom_.begin() + 0x2000) more_.assign(0x8000, 0);
    big_ = rom_.size() > 0x100000;
    setMemory({});
    reset();
}

void PcEngine::setMemory(const std::vector<u8>& d) {
    static const u8 MARK[8] = {'H', 'U', 'B', 'M', 0, 0x88, 0x10, 0x80}; // as the machine leaves it, with nothing in
    std::memset(kept_, 0, sizeof kept_);
    std::memcpy(kept_, MARK, sizeof MARK);
    std::copy_n(d.begin(), std::min(d.size(), sizeof kept_), kept_);
    used_ = !d.empty();
}

void PcEngine::reset() {
    std::memset(ram_, 0, sizeof ram_);
    std::fill(more_.begin(), more_.end(), u8(0));
    clock_ = frames_ = heard_ = timed_ = 0;
    off_ = reload_ = count_ = asked_ = latch_ = page_ = select_ = 0;
    bus_ = 0xFF;
    timing_ = false;
    vdc_.reset();
    sound_.reset();
    cpu_.reset();
    heard_ = clock_;
}

u8 PcEngine::bank(u32 b) const {
    const u32 n = static_cast<u32>(rom_.size() / 0x2000);
    if (big_ && b >= 0x40) return 0;                                     // found by whoever asks
    if (n == 0x30) return static_cast<u8>(b & 0x40 ? 0x20 + (b & 15) : b & 31); // 384 KB
    if (n == 0x28) return static_cast<u8>(b & 0x40 ? 0x20 + (b & 7) : b & 31);  // 320
    if (n == 0x60) return static_cast<u8>(b & 0x40 ? 0x40 + (b & 31) : b);      // 768
    return static_cast<u8>(b % n);
}

u8 PcEngine::read(u32 a) {
    cycle(1);
    const u32 b = a >> 13;
    if (b < 0x80) {
        if (!more_.empty() && b >= 0x40 && b < 0x44) return more_[a & 0x7FFF];
        if (big_ && b >= 0x40) return rom_[(0x80000 + page_ * 0x80000u + (a & 0x7FFFF)) % rom_.size()];
        return rom_[bank(b) * 0x2000u + (a & 0x1FFF)];
    }
    if (b >= 0xF8 && b < 0xFC) return ram_[a & 0x1FFF];
    if (b == 0xF7) return a & 0x1800 ? 0xFF : kept_[a & 0x7FF];
    return b == 0xFF ? port(a & 0x1FFF) : 0xFF;
}

void PcEngine::write(u32 a, u8 v) {
    cycle(1);
    const u32 b = a >> 13;
    if (b >= 0xF8 && b < 0xFC) ram_[a & 0x1FFF] = v;
    else if (b == 0xFF) portWrite(a & 0x1FFF, v);
    else if (b == 0xF7) { if (!(a & 0x1800)) { used_ |= kept_[a & 0x7FF] != v; kept_[a & 0x7FF] = v; } }
    else if (!more_.empty() && b >= 0x40 && b < 0x44) more_[a & 0x7FFF] = v;
    else if (big_ && (a & 0x1FFC) == 0x1FF0 && b < 0x40) page_ = a & 3;
}

u8 PcEngine::pad() const {
    if (select_ & 2) return 0;
    // Two are plugged into a Multitap, which goes on to the next each time that the first of these lines rises
    const u32 which = two_ ? select_ >> 4 : 0, held = which == 0 ? buttons_ : which == 1 ? buttons2_ : 0;
    static const u32 way[4] = {UP, RIGHT, DOWN, LEFT}, button[4] = {A, B, SELECT, START};
    u8 v = 15;
    for (int i = 0; i < 4; i++) if (held & (select_ & 1 ? way : button)[i]) v &= static_cast<u8>(~(1 << i));
    return v;
}

u8 PcEngine::port(u32 a) {
    switch (a >> 10) {
        case 0: cycle(1); vdc_.run(clock_); return vdc_.read(a);
        case 1: cycle(1); vdc_.run(clock_); return vdc_.colourRead(a);
        case 2: return bus_;
        case 3: timer(); return bus_ = static_cast<u8>((bus_ & 0x80) | count_);
        case 4: return bus_ = static_cast<u8>(pad() | 0x30 | (america_ ? 0 : 0x40) | 0x80);
        case 5:
            if ((a & 3) == 2) return bus_ = static_cast<u8>((bus_ & 0xF8) | off_);
            if ((a & 3) == 3) { timer(); return bus_ = static_cast<u8>((bus_ & 0xF8) | (asked_ & 4) | (vdc_.interrupt() ? 2 : 0)); }
            return bus_;
        default: return 0xFF;
    }
}

void PcEngine::portWrite(u32 a, u8 v) {
    switch (a >> 10) {
        case 0: cycle(1); vdc_.run(clock_); vdc_.write(a, v); return;
        case 1: cycle(1); vdc_.run(clock_); vdc_.colourWrite(a, v); return;
        case 2: bus_ = v; sound(); sound_.write(a & 15, v); return;
        case 3:
            bus_ = v;
            timer();
            if (!(a & 1)) reload_ = v & 0x7F;
            else { if (v & 1 && !timing_) { count_ = reload_; timed_ = clock_; } timing_ = v & 1; }
            return;
        case 4: {
            bus_ = v;
            u8 which = select_ >> 4;
            if (v & 1 && v & 2 && !(select_ & 2)) which = 0;
            else if (v & 1 && !(select_ & 1) && which < 5) which++;
            select_ = static_cast<u8>((v & 3) | which << 4);
            return;
        }
        case 5:
            bus_ = v;
            if ((a & 3) == 2) off_ = v & 7;
            else if ((a & 3) == 3) { timer(); asked_ &= static_cast<u8>(~4); }
            return;
        default: return;
    }
}

void PcEngine::timer() { // a step each 1024 of the processor's faster cycles
    if (!timing_) { timed_ = clock_; return; }
    while (clock_ - timed_ >= 3072) {
        timed_ += 3072;
        if (count_) count_--; else { count_ = reload_; asked_ |= 4; }
    }
}

u8 PcEngine::interrupts() {
    if (clock_ >= vdc_.wake()) vdc_.run(clock_);
    if (timing_ && clock_ - timed_ >= 3072) timer();
    return static_cast<u8>((asked_ | (vdc_.interrupt() ? 2 : 0)) & ~off_);
}

void PcEngine::sound() { for (; heard_ + 96 <= clock_; heard_ += 96) sound_.tick(audio_, mixer_); }

void PcEngine::runFrame() {
    const u64 end = ++frames_ * 21477273 / 60;
    while (clock_ < end) {
        cpu_.step();
        if (!vdc_.done) continue;
        vdc_.done = false;
        const u32 w = vdc_.width(), h = vdc_.height();
        const bool fine = w > 400; // dots too narrow to be shown square
        const int tall = static_cast<int>(fine ? h * 2 : h);
        if (static_cast<int>(w) != width_ || tall != height_) { width_ = static_cast<int>(w); height_ = tall; frame_.assign(static_cast<size_t>(w) * static_cast<size_t>(tall), 0); }
        for (u32 y = 0, at = 0; y < static_cast<u32>(tall); y++) {
            const u32 row = fine ? y / 2 : y, had = vdc_.widthOf(row);
            const u16* const from = vdc_.line(row);
            for (u32 x = 0; x < w; x++) {
                const u32 c = from[had == w ? x : x * had / w];
                frame_[at++] = (c >> 3 & 7) * 0x49 / 2 << 16 | (c >> 6) * 0x49 / 2 << 8 | (c & 7) * 0x49 / 2;
            }
        }
    }
    sound();
    timer();
    vdc_.run(clock_);
}

template <class S> void PcEngine::state(S& s) {
    cpu_.state(s);
    vdc_.state(s);
    sound_.state(s);
    mixer_.state(s);
    s.block(ram_, sizeof ram_);
    s.block(kept_, sizeof kept_);
    if (!more_.empty()) s.block(more_.data(), more_.size());
    s(used_); s(fast_); s(clock_); s(frames_); s(heard_); s(timed_); s(off_); s(reload_); s(count_); s(asked_); s(latch_); s(bus_); s(page_); s(timing_); s(select_);
    s(width_); s(height_);
}
void PcEngine::save(StateWriter& s) { state(s); }
void PcEngine::load(StateReader& s) {
    state(s);
    const u64 due = frames_ * 21477273 / 60;
    s.must(frames_ < u64(1) << 40 && clock_ >= due && clock_ < due + 40000000 && heard_ <= clock_ && heard_ + 96 > clock_ && timed_ <= clock_ && timed_ + 60000000 > clock_);
    s.must(vdc_.wake() + 10000 > clock_ && vdc_.wake() < clock_ + 10000);
    if (!s.must(width_ >= 256 && width_ <= 512 && width_ % 8 == 0 && height_ >= 224 && height_ <= 480)) { width_ = 256; height_ = 240; }
    page_ &= 3; off_ &= 7; asked_ &= 7;
    frame_.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_));
}

} // namespace gpem
