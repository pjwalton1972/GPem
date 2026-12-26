// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "dmg.h"
#include "../state.h"

namespace gpem {

enum : u32 { LCDC = 0, STAT, SCY, SCX, LY, LYC, DMA, BGP, OBP0, OBP1, WY, WX };

static std::vector<u8> whole(std::vector<u8> d) {
    if (d.empty()) d.push_back(0xFF);
    if (d.size() % 0x4000) d.resize((d.size() / 0x4000 + 1) * 0x4000, 0xFF);
    return d;
}

bool Dmg::mine(const std::vector<u8>& d) { // there's no header, but it starts at the beginning, and most go straight off somewhere
    if (d.size() < 0x4000 || d.size() > 0x80000 || d.size() % 0x4000) return false;
    size_t at = 0;
    while (at < 8 && (d[at] == 0x00 || d[at] == 0xF3)) at++; // NOP, DI
    if (d[at] == 0x18) return d[at + 1] < 0x80;
    if (d[at] == 0xC3) return d[at + 2] < 0x40;
    return d[at] == 0x31 && d[at + 2] >= 0xC0; // the stack, in RAM
}

Dmg::Dmg(std::vector<u8> rom, bool duck) : Console(160, 144, whole(std::move(rom))), duck_(duck) {
    sound_.out = &audio_;
    reset();
}

void Dmg::reset() {
    std::memset(ram_, 0, sizeof ram_);
    std::memset(screen_, 0, sizeof screen_);
    std::memset(sprites_, 0, sizeof sprites_);
    std::memset(high_, 0, sizeof high_);
    std::memset(extra_, 0xFF, sizeof extra_);
    std::memset(lcd_, 0, sizeof lcd_);
    clock_ = frames_ = 0;
    low_ = 0;
    bank_ = 1;
    enable_ = flags_ = 0;
    pad_ = 0x30;
    divider_ = 0;
    timer_ = timerFrom_ = timerHow_ = link_ = linkHow_ = 0;
    reload_ = linkLeft_ = dot_ = line_ = windowLine_ = mode_ = copyLeft_ = 0;
    copyFrom_ = 0;
    wanted_ = skip_ = false;
    printed.clear();
    sound_.reset();
    cpu_.reset();
    std::fill(frame_.begin(), frame_.end(), duck_ ? 0x6BA64Au : 0xE0E0E0u);
    if (!duck_) { // as its start-up ROM leaves it
        cpu_.a = 1; cpu_.f = 0xB0; cpu_.c = 0x13; cpu_.e = 0xD8; cpu_.h = 1; cpu_.l = 0x4D;
        cpu_.pc = 0x100;
        divider_ = 0xABCC;
        flags_ = 1;
        sound_.write(0x26, 0x80);
        sound_.write(0x24, 0x77);
        sound_.write(0x25, 0xF3);
        lcd_[BGP] = 0xFC;
        setPort(0x40, 0x91);
        skip_ = false;
    }
}

void Dmg::runFrame() {
    const u64 end = ++frames_ * CLOCK / 60;
    while (clock_ < end) cpu_.step();
}

// ---------------------------------------------------------------- time

void Dmg::divider(u16 to) {
    const u16 fell = static_cast<u16>(divider_ & ~to);
    divider_ = to;
    if (fell & 0x1000) sound_.slow();
    static const u16 bit[4] = {0x200, 0x08, 0x20, 0x80};
    if ((timerHow_ & 4) && (fell & bit[timerHow_ & 3]) && !++timer_) reload_ = 2;
}

void Dmg::tick() { // four clocks
    clock_ += 4;
    if (reload_ && !--reload_) { timer_ = timerFrom_; flags_ |= 4; }
    divider(static_cast<u16>(divider_ + 4));
    if (linkLeft_ && (linkLeft_ -= 4) <= 0) { linkLeft_ = 0; link_ = 0xFF; linkHow_ &= 0x7F; flags_ |= 8; } // nobody's there
    if (copyLeft_) {
        const int i = 161 - copyLeft_--;
        if (i > 0 && i <= 160) sprites_[i - 1] = get(static_cast<u16>(copyFrom_ + i - 1));
    }
    if (lcd_[LCDC] & 0x80) {
        dot_ += 4;
        if (dot_ == 456) {
            dot_ = 0;
            if (++line_ == 154) { line_ = 0; windowLine_ = 0; skip_ = false; }
            if (line_ == 144) flags_ |= 1;
        }
        const int was = mode_;
        mode_ = line_ >= 144 ? 1 : dot_ < 80 ? 2 : dot_ < 252 + (lcd_[SCX] & 7) ? 3 : 0;
        if (line_ < 144 && mode_ == 0 && was == 3) line();
        screenCheck();
    }
    sound_.tick();
}

void Dmg::screenCheck() {
    lcd_[LY] = static_cast<u8>(line_ == 153 && dot_ >= 4 ? 0 : line_);
    const u8 how = lcd_[STAT];
    const bool wants = ((how & 0x40) && lcd_[LY] == lcd_[LYC]) || ((how & 0x20) && (mode_ == 2 || (line_ == 144 && dot_ == 0))) || ((how & 0x10) && mode_ == 1) || ((how & 0x08) && mode_ == 0);
    if (wants && !wanted_) flags_ |= 2;
    wanted_ = wants;
}

// ---------------------------------------------------------------- the picture

void Dmg::line() {
    static const u32 duck[4] = {0x6BA64A, 0x437A63, 0x255955, 0x12424C}, plain[4] = {0xE0E0E0, 0xA8A8A8, 0x585858, 0x101010};
    const u32* const shades = duck_ ? duck : plain;
    u32* const out = &frame_[static_cast<size_t>(line_) * 160];
    const u8 how = lcd_[LCDC];
    u8 dots[160] = {}; // before the palettes
    const auto tile = [&](u32 map, u32 x, u32 y) { // a dot of the background or the window
        const u8 n = screen_[map + (y / 8 & 31) * 32 + (x / 8 & 31)];
        const u32 at = (how & 0x10 ? n * 16u : static_cast<u32>(0x1000 + static_cast<int8_t>(n) * 16)) + (y & 7) * 2, bit = 7 - (x & 7);
        return static_cast<u8>((screen_[at] >> bit & 1) | (screen_[at + 1] >> bit & 1) << 1);
    };
    if (how & 1) {
        for (u32 x = 0; x < 160; x++) dots[x] = tile(how & 0x08 ? 0x1C00 : 0x1800, (x + lcd_[SCX]) & 255, (static_cast<u32>(line_) + lcd_[SCY]) & 255);
        if ((how & 0x20) && line_ >= lcd_[WY] && lcd_[WX] < 167) {
            for (int x = std::max(0, lcd_[WX] - 7); x < 160; x++) dots[x] = tile(how & 0x40 ? 0x1C00 : 0x1800, static_cast<u32>(x - (lcd_[WX] - 7)), static_cast<u32>(windowLine_));
            windowLine_++;
        }
    }
    u8 drawn[160]; // shades
    for (int x = 0; x < 160; x++) drawn[x] = how & 1 ? lcd_[BGP] >> dots[x] * 2 & 3 : 0;
    if (how & 2) {
        const int tall = how & 4 ? 16 : 8;
        int here[10], n = 0;
        for (int i = 0; i < 40 && n < 10; i++) { const int y = line_ - (sprites_[i * 4] - 16); if (y >= 0 && y < tall) here[n++] = i; }
        std::stable_sort(here, here + n, [&](int p, int q) { return sprites_[p * 4 + 1] < sprites_[q * 4 + 1]; }); // the leftmost is in front
        bool had[160] = {};
        for (int k = 0; k < n; k++) {
            const u8* const s = &sprites_[here[k] * 4];
            int y = line_ - (s[0] - 16);
            if (s[3] & 0x40) y = tall - 1 - y;
            const u32 at = (tall == 16 ? s[2] & 0xFEu : s[2]) * 16 + static_cast<u32>(y) * 2;
            for (int i = 0; i < 8; i++) {
                const int x = s[1] - 8 + i;
                if (x < 0 || x >= 160 || had[x]) continue;
                const int bit = s[3] & 0x20 ? i : 7 - i;
                const int v = (screen_[at] >> bit & 1) | (screen_[at + 1] >> bit & 1) << 1;
                if (!v) continue;
                had[x] = true; // even if it's behind, those after it don't show
                if ((s[3] & 0x80) && dots[x]) continue;
                drawn[x] = lcd_[s[3] & 0x10 ? OBP1 : OBP0] >> v * 2 & 3;
            }
        }
    }
    for (int x = 0; x < 160; x++) out[x] = shades[skip_ ? 0 : drawn[x]];
}

// ---------------------------------------------------------------- memory

u8 Dmg::fromCart(u32 a) const { return rom_[(a < 0x4000 ? low_ * 0x8000u + a : bank_ * 0x4000u + (a & 0x3FFF)) % rom_.size()]; }

u8 Dmg::get(u16 a) const {
    if (a < 0x8000) return fromCart(a);
    if (a < 0xA000) return screen_[a & 0x1FFF];
    if (a < 0xC000) return duck_ ? 0xFF : extra_[a & 0x1FFF];
    return ram_[a & (duck_ ? 0x3FFF : 0x1FFF)];
}
u8 Dmg::peek(u16 a) const { return get(a); }

u8 Dmg::read(u16 a) {
    tick();
    if (a < 0xFE00) return get(a);
    if (a < 0xFF00) return copyLeft_ > 0 && copyLeft_ <= 160 ? 0xFF : a < 0xFEA0 ? sprites_[a & 0xFF] : 0;
    if (a == 0xFFFF) return enable_;
    if (a >= 0xFF80) return high_[a & 0x7F];
    const int r = same(a & 0x7F);
    if (r < 0) return 0xFF;
    u8 v = port(static_cast<u32>(r));
    if (duck_) {
        if (r == 0x12 || r == 0x17 || r == 0x21 || r == 0x22) v = static_cast<u8>(v << 4 | v >> 4);
        else if (r == 0x1C) v = static_cast<u8>((v & 0x9F) | ((0x80 - (v & 0x60)) & 0x60));
        else if (r == 0x40) v = static_cast<u8>((v & 0xB0) | (v & 1) << 6 | (v >> 1 & 1) | (v >> 2 & 1) << 1 | (v >> 3 & 1) << 2 | (v >> 6 & 1) << 3);
    }
    return v;
}

void Dmg::write(u16 a, u8 v) {
    tick();
    if (a < 0x8000) { if (duck_ && a == 1) bank_ = v; return; }
    if (a < 0xA000) { screen_[a & 0x1FFF] = v; return; }
    if (a < 0xC000) {
        if (!duck_) extra_[a & 0x1FFF] = v;
        else if (a == 0xB000) { low_ = v; bank_ = static_cast<u8>(v * 2 + 1); }
        return;
    }
    if (a < 0xFE00) { ram_[a & (duck_ ? 0x3FFF : 0x1FFF)] = v; return; }
    if (a < 0xFF00) { if (a < 0xFEA0 && !(copyLeft_ > 0 && copyLeft_ <= 160)) sprites_[a & 0xFF] = v; return; }
    if (a == 0xFFFF) { enable_ = v; return; }
    if (a >= 0xFF80) { high_[a & 0x7F] = v; return; }
    const int r = same(a & 0x7F);
    if (r < 0) return;
    if (duck_) {
        if (r == 0x12 || r == 0x17 || r == 0x21 || r == 0x22) v = static_cast<u8>(v << 4 | v >> 4);
        else if (r == 0x1C) v = static_cast<u8>((v & 0x9F) | ((0x80 - (v & 0x60)) & 0x60)); // its volumes are the other way up
        else if (r == 0x40) v = static_cast<u8>((v & 0xB0) | (v >> 6 & 1) | (v & 1) << 1 | (v >> 1 & 1) << 2 | (v >> 2 & 1) << 3 | (v >> 3 & 1) << 6);
    }
    setPort(static_cast<u32>(r), v);
}

int Dmg::same(u32 r) const {
    if (!duck_ || r < 0x10) return static_cast<int>(r);
    static const int8_t screen[16] = {0x40, 0x41, 0x42, 0x43, 0x48, 0x49, 0x4A, 0x4B, 0x44, 0x45, 0x46, 0x47, -1, -1, -1, -1};
    static const int8_t sound[16] = {0x10, 0x12, 0x11, 0x13, 0x14, 0x16, -1, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1E, 0x1D, -1};
    static const int8_t rest[8] = {0x20, 0x22, 0x21, 0x23, 0x24, 0x26, 0x25, -1};
    return r < 0x20 ? screen[r & 15] : r < 0x30 ? sound[r & 15] : r < 0x40 ? static_cast<int>(r) : r < 0x48 ? rest[r & 7] : -1;
}

u8 Dmg::port(u32 r) {
    if (r >= 0x10 && r < 0x40) return sound_.read(r);
    switch (r) {
        case 0x00: {
            u8 v = 0x0F;
            const auto held = [&](u32 button, int bit) { if (buttons_ & button) v &= static_cast<u8>(~(1 << bit)); };
            if (!(pad_ & 0x10)) { held(RIGHT, 0); held(LEFT, 1); held(UP, 2); held(DOWN, 3); }
            if (!(pad_ & 0x20)) { held(A, 0); held(B, 1); held(SELECT, 2); held(START, 3); }
            return 0xC0 | pad_ | v;
        }
        case 0x01: return link_;
        case 0x02: return linkHow_ | 0x7E;
        case 0x04: return static_cast<u8>(divider_ >> 8);
        case 0x05: return timer_;
        case 0x06: return timerFrom_;
        case 0x07: return timerHow_ | 0xF8;
        case 0x0F: return flags_ | 0xE0;
        case 0x41: return static_cast<u8>(0x80 | (lcd_[STAT] & 0x78) | (lcd_[LY] == lcd_[LYC] ? 4 : 0) | (lcd_[LCDC] & 0x80 ? mode_ : 0));
        default: return r >= 0x40 && r < 0x4C ? lcd_[r - 0x40] : 0xFF;
    }
}

void Dmg::setPort(u32 r, u8 v) {
    if (r >= 0x10 && r < 0x40) { sound_.write(r, v); return; }
    switch (r) {
        case 0x00: pad_ = v & 0x30; break;
        case 0x01: link_ = v; break;
        case 0x02: linkHow_ = v & 0x81; if (v == 0x81) { linkLeft_ = 4096; if (printed.size() < 10000) printed += static_cast<char>(link_); } break;
        case 0x04: divider(0); break;
        case 0x05: if (reload_ != 1) { timer_ = v; reload_ = 0; } break;
        case 0x06: timerFrom_ = v; break;
        case 0x07: {
            static const u16 bit[4] = {0x200, 0x08, 0x20, 0x80};
            const bool was = (timerHow_ & 4) && (divider_ & bit[timerHow_ & 3]);
            timerHow_ = v & 7;
            if (was && !((timerHow_ & 4) && (divider_ & bit[timerHow_ & 3])) && !++timer_) reload_ = 2;
            break;
        }
        case 0x0F: flags_ = v & 0x1F; break;
        case 0x40:
            if ((lcd_[LCDC] ^ v) & 0x80) {
                dot_ = line_ = windowLine_ = 0;
                mode_ = 0;
                lcd_[LY] = 0;
                if (v & 0x80) skip_ = true;
                else { std::fill(frame_.begin(), frame_.end(), duck_ ? 0x6BA64Au : 0xE0E0E0u); wanted_ = false; }
            }
            lcd_[LCDC] = v;
            break;
        case 0x41: lcd_[STAT] = v & 0x78; if (lcd_[LCDC] & 0x80) screenCheck(); break;
        case 0x44: break;
        case 0x45: lcd_[LYC] = v; if (lcd_[LCDC] & 0x80) screenCheck(); break;
        case 0x46: lcd_[DMA] = v; copyFrom_ = static_cast<u16>((v >= 0xFE ? v - 0x20 : v) << 8); copyLeft_ = 162; break;
        default: if (r > 0x41 && r < 0x4C) lcd_[r - 0x40] = v; break;
    }
}

template <class S> void Dmg::state(S& s) {
    cpu_.state(s);
    sound_.state(s);
    s.block(ram_, sizeof ram_); s.block(screen_, sizeof screen_); s(sprites_); s(high_); s.block(extra_, sizeof extra_);
    s(clock_); s(frames_); s(low_); s(bank_); s(enable_); s(flags_); s(pad_); s(divider_); s(timer_); s(timerFrom_); s(timerHow_); s(reload_);
    s(link_); s(linkHow_); s(linkLeft_); s(lcd_); s(dot_); s(line_); s(windowLine_); s(mode_); s(wanted_); s(skip_); s(copyLeft_); s(copyFrom_);
    if constexpr (std::is_same_v<S, StateReader>)
        s.must(frames_ < u64(1) << 40 && clock_ + 1000 > frames_ * CLOCK / 60 && clock_ < frames_ * CLOCK / 60 + 1000 && dot_ >= 0 && dot_ < 456 && dot_ % 4 == 0 && line_ >= 0 && line_ < 154 && windowLine_ >= 0 && windowLine_ < 256 &&
            mode_ >= 0 && mode_ < 4 && copyLeft_ >= 0 && copyLeft_ <= 162 && reload_ >= 0 && reload_ <= 2 && linkLeft_ >= 0 && linkLeft_ <= 4096 && copyFrom_ < 0xFE00);
}

} // namespace gpem
