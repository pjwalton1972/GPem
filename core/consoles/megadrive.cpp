// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "megadrive.h"
#include "../state.h"

namespace gpem {

static bool named(const std::vector<u8>& d, size_t at) { return d.size() >= at + 0x200 && (!std::memcmp(&d[at + 0x100], "SEGA", 4) || !std::memcmp(&d[at + 0x101], "SEGA", 4)); }
// As the Super Magic Drive copied them: in blocks of 16 KB, the odd bytes and then the even ones
static bool shuffled(const std::vector<u8>& d) { return d.size() >= 0x4200 && d.size() % 0x4000 == 512 && !named(d, 512) && !named(d, 0) && ((d[8] == 0xAA && d[9] == 0xBB) || (d[512 + 0x2080] == 'S' && d[512 + 0x80] == 'E')); }

static std::vector<u8> tidy(std::vector<u8> d) {
    if (shuffled(d)) {
        std::vector<u8> o(d.size() - 512);
        for (size_t b = 0; b < o.size(); b += 0x4000) for (size_t i = 0; i < 0x2000; i++) { o[b + i * 2 + 1] = d[512 + b + i]; o[b + i * 2] = d[512 + b + 0x2000 + i]; }
        d = std::move(o);
    } else if (named(d, 512) && !named(d, 0)) d.erase(d.begin(), d.begin() + 512);
    if (d.size() > 0x2000000) d.resize(0x2000000);
    // It's seen over and over, up to 4 MB
    size_t n = 0x10000;
    while (n < d.size()) n *= 2;
    const size_t had = d.size();
    if (had > 0x400000) n = (had + 0x7FFFF) & ~size_t(0x7FFFF);
    d.resize(n, 0xFF);
    if (had && had <= n / 2) for (size_t i = n / 2; i < n; i++) d[i] = d[i - n / 2];
    return d;
}

bool MegaDrive::mine(const std::vector<u8>& d) { return named(d, 0) || named(d, 512) || (shuffled(d) && named(tidy(d), 0)); }

MegaDrive::MegaDrive(std::vector<u8> rom) : Console(320, 224, rom) {
    rom_ = tidy(std::move(rom_));
    if (named(rom_, 0)) {
        // Where it's for: letters, or in later ones a number
        bool japan = false, america = false, europe = false;
        for (u32 i = 0x1F0; i < 0x1F3; i++) {
            const u8 c = rom_[i];
            if (c == 'J') japan = true;
            else if (c == 'U') america = true;
            else if (c == 'E') europe = true;
            else if (i == 0x1F0 && ((c >= '1' && c <= '9') || (c >= 'A' && c <= 'F'))) { const int n = c <= '9' ? c - '0' : c - 'A' + 10; japan = n & 1; america = n & 4; europe = n & 8; }
        }
        vdp_.pal = europe && !america && !japan;
        overseas_ = !japan || america;
        for (u32 i = 0x190; i < 0x1A0; i++) six_ |= rom_[i] == '6';
        if (rom_[0x1B0] == 'R' && rom_[0x1B1] == 'A') {
            const auto at = [&](u32 i) { return static_cast<u32>(rom_[i] << 24 | rom_[i + 1] << 16 | rom_[i + 2] << 8 | rom_[i + 3]); };
            const u32 from = at(0x1B4) & ~1u, to = at(0x1B8) | 1;
            if (from >= 0x200000 && to < 0x400000 && to > from && to - from < 0x10000) { keptAt_ = from; kept_.resize(to - from + 1); }
        }
    }
    if (kept_.empty() && rom_.size() <= 0x200000) { keptAt_ = 0x200000; kept_.resize(0x10000); } // some don't say
    if (vdp_.pal) mixer_ = Mixer(221681);
    cpu_.tasReads = true;
    setMemory({});
    reset();
}

std::vector<u8> MegaDrive::memory() const { return used_ ? kept_ : std::vector<u8>(); }
void MegaDrive::setMemory(const std::vector<u8>& d) {
    std::fill(kept_.begin(), kept_.end(), u8(0xFF));
    std::copy_n(d.begin(), std::min(d.size(), kept_.size()), kept_.begin());
    used_ = !d.empty() && !kept_.empty();
}

void MegaDrive::reset() {
    std::memset(ram_, 0, sizeof ram_);
    std::memset(ramZ_, 0, sizeof ramZ_);
    for (u8 i = 0; i < 8; i++) bank_[i] = i;
    clock_ = clockZ_ = frames_ = heard_ = fmBusy_ = dmaFrom_ = dmaTo_ = padAt_ = fresh_ = 0;
    fmBeat_ = 0;
    fmSide_[0] = fmSide_[1] = level_ = 0;
    held_ = true;
    asked_ = false;
    bankZ_ = 0;
    padStep_ = 0;
    for (int i = 0; i < 3; i++) data_[i] = control_[i] = 0;
    keeping_ = !kept_.empty() && keptAt_ >= rom_.size();
    vdp_.reset();
    fm_.reset();
    tone_.reset();
    z80_ = Z80(static_cast<Z80Bus*>(this));
    cpu_.reset();
}

// ---------------------------------------------------------------------------------------------
// The 68000's memory

uint16_t MegaDrive::read16(uint32_t a) {
    if (a >= 0xE00000) return static_cast<u16>(ram_[a & 0xFFFE] << 8 | ram_[(a & 0xFFFE) + 1]);
    if (a < 0x400000) {
        if (keeping_ && a - keptAt_ < kept_.size()) return static_cast<u16>(kept_[a - keptAt_] << 8 | kept_[(a - keptAt_) | 1]);
        const u32 at = rom_.size() > 0x400000 ? bank_[a >> 19] << 19 | (a & 0x7FFFF) : a & static_cast<u32>(rom_.size() - 1);
        return at + 1 < rom_.size() ? static_cast<u16>(rom_[at] << 8 | rom_[at + 1]) : 0xFFFF;
    }
    if (a >= 0xC00000) return picture(a);
    const u8 v = read8(a);
    return static_cast<u16>((a & 0xFF0000) == 0xA00000 || (a >> 8) == 0xA100 ? v << 8 | v : v << 8 | 0xFF);
}

uint8_t MegaDrive::read8(uint32_t a) {
    if (a >= 0xE00000) return ram_[a & 0xFFFF];
    if (a < 0x400000 || a >= 0xC00000) { const u16 v = read16(a & ~1u); return static_cast<u8>(a & 1 ? v : v >> 8); }
    if ((a & 0xFF0000) == 0xA00000) { // the Z80's, if it's let go of it
        if (!asked_ || held_) return 0xFF;
        a &= 0x7FFF;
        if (a < 0x4000) return ramZ_[a & 0x1FFF];
        if (a < 0x6000) { sound(now()); return static_cast<u8>(fm_.flags() | (now() < fmBusy_ ? 0x80 : 0)); }
        return 0xFF;
    }
    if (a >> 8 == 0xA100) return port(a & 0xFF);
    if (a >> 8 == 0xA111) return a & 1 ? 0xFF : static_cast<u8>(0xFE | (asked_ && !held_ ? 0 : 1));
    return 0xFF;
}

void MegaDrive::write16(uint32_t a, uint16_t v) {
    if (a >= 0xE00000) { ram_[a & 0xFFFE] = static_cast<u8>(v >> 8); ram_[(a & 0xFFFE) + 1] = static_cast<u8>(v); return; }
    if (a >= 0xC00000) return pictureWrite(a, v);
    if (a < 0x400000 || a >> 8 == 0xA130) { write8(a, static_cast<u8>(v >> 8)); write8(a | 1, static_cast<u8>(v)); return; }
    write8(a >> 8 == 0xA100 ? a | 1 : a, static_cast<u8>(a >> 8 == 0xA100 ? v : v >> 8));
}

void MegaDrive::write8(uint32_t a, uint8_t v) {
    if (a >= 0xE00000) { ram_[a & 0xFFFF] = v; return; }
    if (a < 0x400000) {
        if (keeping_ && a - keptAt_ < kept_.size()) { used_ |= kept_[a - keptAt_] != v; kept_[a - keptAt_] = v; }
        return;
    }
    if (a >= 0xC00000) return pictureWrite(a, static_cast<u16>(v << 8 | v));
    if ((a & 0xFF0000) == 0xA00000) {
        if (!asked_ || held_) return;
        a &= 0x7FFF;
        if (a < 0x4000) ramZ_[a & 0x1FFF] = v;
        else if (a < 0x6000) { sound(now()); if (a & 1) { fm_.write(v); fmBusy_ = now() + 1344; } else fm_.address(a & 2, v); }
        else if (a < 0x6100) bankZ_ = static_cast<u16>(bankZ_ >> 1 | (v & 1) << 8);
        else if ((a & 0x7F11) == 0x7F11) { sound(now()); tone_.write(v); }
        return;
    }
    switch (a >> 8) {
        case 0xA100: portWrite(a & 0xFF, v); break;
        case 0xA111: if (!(a & 1)) { second(now()); asked_ = v & 1; } break;
        case 0xA112:
            if (a & 1) break;
            second(now());
            if (held_ && v & 1) z80_.reset();
            if (!(v & 1)) { sound(now()); fm_.reset(); }
            held_ = !(v & 1);
            break;
        case 0xA130: board(a, v); break;
        default: break;
    }
}

void MegaDrive::board(u32 a, u8 v) {
    if (!(a & 1) || a < 0xA130F1) return;
    if (a == 0xA130F1) keeping_ = v & 1 && !kept_.empty();
    else bank_[a >> 1 & 7] = v & 63;
}

u16 MegaDrive::fetch(u32 a) { return a >= 0xE00000 || a < 0x400000 ? read16(a) : 0xFFFF; }

u16 MegaDrive::picture(u32 a) {
    a &= 0x1F;
    if (a >= 0x10) return 0xFFFF;
    vdp_.run(now());
    if (a < 4) { u16 v; wait(vdp_.data(&v)); return v; }
    return a < 8 ? vdp_.status() : vdp_.counters();
}

void MegaDrive::pictureWrite(u32 a, u16 v) {
    a &= 0x1F;
    if (a >= 0x10) { if (a < 0x18) { sound(now()); tone_.write(static_cast<u8>(v)); } return; }
    if (a >= 8) return;
    vdp_.run(now());
    if (a < 4) return wait(vdp_.data(v));
    const int had = vdp_.level();
    const u64 from = now(), until = vdp_.control(v);
    if (until > from) { dmaFrom_ = from; dmaTo_ = until; wait(until); }
    if (vdp_.level() > had) fresh_ = 1; // it does one more instruction first
}

// ---------------------------------------------------------------------------------------------
// The pads

u8 MegaDrive::port(u32 a) {
    switch (a >> 1) {
        case 0: return static_cast<u8>((overseas_ ? 0x80 : 0) | (vdp_.pal ? 0x40 : 0) | 0x20);
        case 1: case 2: return pad((a >> 1) - 1);
        case 3: return static_cast<u8>((data_[2] & (control_[2] | 0x80)) | (0x7F & ~control_[2]));
        case 4: case 5: case 6: return control_[(a >> 1) - 4];
        case 7: case 10: case 13: return 0xFF;
        default: return 0;
    }
}

// Two halves, by a line that the game turns up and down; and one with six buttons shows the rest when that's been done three times
u8 MegaDrive::pad(u32 n) {
    const u8 fixed = data_[n] & (control_[n] | 0x80);
    if (n && !two_) return static_cast<u8>(fixed | (0x7F & ~control_[n]));
    if (now() - padAt_ > 80000) padStep_ = 0;
    const int step = padStep_ >> n * 4 & 15;
    const u32 held = n ? buttons2_ : buttons_;
    const bool up = control_[n] & 0x40 ? data_[n] & 0x40 : true;
    const auto on = [&](u32 b, int bit) { return held & b ? 0 : 1 << bit; };
    int v;
    if (up) {
        v = on(B, 4) | on(A, 5) | 0x40;
        v |= six_ && step == 3 ? on(R, 0) | on(X, 1) | on(L, 2) | on(SELECT, 3) : on(UP, 0) | on(DOWN, 1) | on(LEFT, 2) | on(RIGHT, 3);
    } else {
        v = on(Y, 4) | on(START, 5);
        if (!six_ || step < 3) v |= on(UP, 0) | on(DOWN, 1);
        else if (step == 4) v |= 15;
    }
    return static_cast<u8>(fixed | (v & ~control_[n] & 0x7F));
}

void MegaDrive::portWrite(u32 a, u8 v) {
    const u32 i = a >> 1;
    if (i < 1 || i > 6) return;
    const u32 n = (i - 1) % 3;
    const auto line = [&] { return control_[n] & 0x40 ? (data_[n] & 0x40) != 0 : true; };
    const bool had = line();
    if (i < 4) data_[n] = v; else control_[n] = v;
    if (n > 1 || had == line()) return;
    if (now() - padAt_ > 80000) padStep_ = 0;
    padAt_ = now();
    if (!had) return;
    const int step = padStep_ >> n * 4 & 15; // down
    padStep_ = static_cast<u8>((padStep_ & ~(15 << n * 4)) | (step >= 4 ? 1 : step + 1) << n * 4);
}

// ---------------------------------------------------------------------------------------------
// The Z80, and the sound

uint8_t MegaDrive::read(uint16_t a) {
    if (a < 0x4000) return ramZ_[a & 0x1FFF];
    if (a < 0x6000) { sound(clockZ_); return static_cast<u8>(fm_.flags() | (clockZ_ < fmBusy_ ? 0x80 : 0)); }
    if (a < 0x8000) return 0xFF;
    if (clockZ_ >= dmaFrom_ && clockZ_ < dmaTo_) clockZ_ = dmaTo_; // the bus is taken
    clockZ_ += 45;
    const u32 at = static_cast<u32>(bankZ_) << 15 | (a & 0x7FFF);
    return at < 0x400000 || at >= 0xE00000 ? read8(at) : 0xFF;
}

void MegaDrive::write(uint16_t a, uint8_t v) {
    if (a < 0x4000) ramZ_[a & 0x1FFF] = v;
    else if (a < 0x6000) { sound(clockZ_); if (a & 1) { fm_.write(v); fmBusy_ = clockZ_ + 1344; } else fm_.address(a & 2, v); }
    else if (a < 0x6100) bankZ_ = static_cast<u16>(bankZ_ >> 1 | (v & 1) << 8);
    else if (a < 0x8000) { if ((a & 0xFF11) == 0x7F11) { sound(clockZ_); tone_.write(v); } }
    else {
        if (clockZ_ >= dmaFrom_ && clockZ_ < dmaTo_) clockZ_ = dmaTo_;
        clockZ_ += 45;
        const u32 at = static_cast<u32>(bankZ_) << 15 | (a & 0x7FFF);
        if (at < 0x400000 || at >= 0xE00000) write8(at, v);
        else if ((at & 0xE0001D) == 0xC00011) { sound(clockZ_); tone_.write(v); }
    }
}

void MegaDrive::second(u64 to) {
    if (!runs()) { clockZ_ = std::max(clockZ_, to); return; }
    while (clockZ_ < to) {
        int n = 0;
        const u64 end = vdp_.pictureEnd();
        if (clockZ_ >= end && clockZ_ < end + MegaVdp::LINE && end) n = z80_.interrupt();
        if (!n) n = z80_.step();
        clockZ_ += static_cast<u64>(n) * 15;
        z80_.t = 0;
    }
}

void MegaDrive::sound(u64 to) {
    for (; heard_ + 240 <= to; heard_ += 240) {
        if ((fmBeat_ += 240) >= 1008) { fmBeat_ -= 1008; fm_.tick(fmSide_[0], fmSide_[1]); }
        int t[2];
        tone_.tick(t);
        mixer_.add(fmSide_[0] * 14 + t[0] * 67 / 256, fmSide_[1] * 14 + t[1] * 67 / 256, audio_);
    }
}

// ---------------------------------------------------------------------------------------------

void MegaDrive::show() {
    vdp_.done = false;
    const int h = static_cast<int>(vdp_.height()), fine = h > 240 ? 2 : 1, w = static_cast<int>(vdp_.width()) * fine; // so that its dots stay square
    if (w != width_ || h != height_) { width_ = w; height_ = h; frame_.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0); }
    for (u32 y = 0, at = 0; y < static_cast<u32>(h); y++) {
        const u16* const from = vdp_.line(y);
        const u32 had = vdp_.widthOf(y), across = static_cast<u32>(w);
        for (u32 x = 0; x < across; x++) frame_[at++] = MegaVdp::rgb(from[had == across ? x : x * had / across]);
    }
}

void MegaDrive::runFrame() {
    const u64 end = ++frames_ * hz() / 60;
    u64 rest = clock_ / 896 + 1; // its memory has to be seen to, every so often
    while (clock_ < end) {
        cpu_.setIpl(fresh_ ? 0 : level_);
        fresh_ = 0;
        const int n = cpu_.step();
        clock_ += static_cast<u64>(n) * 7;
        if (clock_ >= rest * 896) { clock_ += (clock_ / 896 + 1 - rest) * 14; rest = clock_ / 896 + 1; }
        if (clock_ >= vdp_.wake()) vdp_.run(clock_);
        level_ = vdp_.level();
        second(clock_);
        if (vdp_.done) show();
    }
    vdp_.run(clock_);
    level_ = vdp_.level();
    sound(clock_);
}

template <class S> void MegaDrive::state(S& s) {
    cpu_.state(s);
    vdp_.state(s);
    fm_.state(s);
    tone_.state(s);
    mixer_.state(s);
    Z80& z = z80_;
    s(z.A); s(z.F); s(z.BC); s(z.DE); s(z.HL); s(z.A_); s(z.F_); s(z.BC_); s(z.DE_); s(z.HL_); s(z.IX); s(z.IY); s(z.SP); s(z.PC); s(z.WZ); s(z.I); s(z.R); s(z.iff1); s(z.iff2); s(z.halted); s(z.im); s(z.eiDelay);
    s.block(ram_, sizeof ram_);
    s.block(ramZ_, sizeof ramZ_);
    s.block(kept_.data(), kept_.size());
    s(used_); s(keeping_); s(bank_); s(clock_); s(clockZ_); s(frames_); s(heard_); s(fmBusy_); s(dmaFrom_); s(dmaTo_); s(padAt_); s(fresh_); s(fmBeat_); s(fmSide_); s(held_); s(asked_); s(bankZ_); s(data_); s(control_); s(padStep_); s(level_);
    s(width_); s(height_);
}
void MegaDrive::save(StateWriter& s) { state(s); }
void MegaDrive::load(StateReader& s) {
    state(s);
    const u64 due = frames_ * hz() / 60, near = 60000000;
    s.must(frames_ < u64(1) << 40 && clock_ >= due && clock_ < due + near && heard_ <= clock_ + near && heard_ + near > clock_ && clockZ_ <= clock_ + near && clockZ_ + near > clock_);
    s.must(vdp_.wake() + near > clock_ && vdp_.wake() < clock_ + near && z80_.im < 3);
    if (!s.must(((width_ == 256 || width_ == 320) && (height_ == 224 || height_ == 240)) || ((width_ == 512 || width_ == 640) && (height_ == 448 || height_ == 480)))) { width_ = 320; height_ = 224; }
    if (kept_.empty()) keeping_ = used_ = false;
    fmBeat_ %= 1008; if ((padStep_ & 15) > 4 || padStep_ >> 4 > 4) padStep_ = 0; level_ &= 7; bankZ_ &= 0x1FF;
    for (u8& b : bank_) b &= 63;
    for (int& i : fmSide_) if (i > 2000 || i < -2000) i = 0;
    frame_.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_));
}

} // namespace gpem
