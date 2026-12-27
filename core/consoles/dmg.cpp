// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "dmg.h"
#include "../state.h"

namespace gpem {

static std::vector<u8> whole(std::vector<u8> d) {
    if (d.size() % 0x4000 == 0x200) d.erase(d.begin(), d.begin() + 0x200); // from a copier, which put something first
    if (d.empty()) d.push_back(0xFF);
    if (d.size() % 0x4000) d.resize((d.size() / 0x4000 + 1) * 0x4000, 0xFF);
    if (d.size() < 0x8000) d.resize(0x8000, 0xFF);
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

bool Dmg::mineGameBoy(const std::vector<u8>& d) { // its header adds up
    if (d.size() < 0x8000 || d.size() > 0x800000) return false;
    u8 sum = 0;
    for (size_t i = 0x134; i < 0x14D; i++) sum = static_cast<u8>(sum - d[i] - 1);
    return sum == d[0x14D] && (d[0x100] == 0xC3 || d[0x101] == 0xC3 || d[0x100] == 0x18 || d[0x101] == 0x18);
}
bool Dmg::mineColour(const std::vector<u8>& d) { return mineGameBoy(d) && (d[0x143] & 0x80); }

Dmg::Dmg(std::vector<u8> rom, Kind kind) : Console(160, 144, whole(std::move(rom))), kind_(kind) {
    duck_ = kind == DUCK;
    both_ = kind == COLOUR;
    colour_ = both_ && (rom_[0x143] & 0x80);
    sound_.out = &audio_;
    sound_.colour = both_;
    screen_.colour = both_;
    screen_.plain = both_ && !colour_;
    if (!duck_) cart_.open(rom_);
    reset();
}

void Dmg::reset() {
    std::memset(ram_, 0, sizeof ram_);
    std::memset(high_, 0, sizeof high_);
    clock_ = frames_ = 0;
    low_ = 0;
    bank_ = 1;
    enable_ = flags_ = 0;
    pad_ = 0x30;
    divider_ = 0;
    timer_ = timerFrom_ = timerHow_ = link_ = linkHow_ = 0;
    reload_ = linkLeft_ = copyLeft_ = 0;
    copyAgain_ = false;
    recent_ = slow_ = 0;
    copyFrom_ = 0;
    fast_ = half_ = ready_ = due_ = shook_ = false;
    screenBank_ = light_ = 0; ramBank_ = 1;
    index_[0] = both_ ? 0x88 : 0; index_[1] = both_ ? 0x90 : 0;
    for (u8& v : odd_) v = 0;
    from_ = to_ = 0; blocks_ = 0xFF;
    printed.clear();
    sound_.reset();
    screen_.reset();
    cart_.reset();
    cpu_.reset();
    show();
    if (duck_) return;
    // As its start-up ROM leaves it
    cpu_.pc = 0x100;
    if (colour_) { cpu_.a = 0x11; cpu_.f = 0x80; cpu_.d = 0xFF; cpu_.e = 0x56; cpu_.l = 0x0D; }
    else if (both_) { cpu_.a = 0x11; cpu_.f = 0x80; cpu_.e = 0x08; cpu_.l = 0x7C; }
    else { cpu_.a = 1; cpu_.f = 0xB0; cpu_.c = 0x13; cpu_.e = 0xD8; cpu_.h = 1; cpu_.l = 0x4D; }
    divider_ = colour_ ? 0x1E9C : both_ ? 0x2674 : 0xABC8;
    flags_ = 1;
    pad_ = both_ ? 0x30 : 0;
    for (const auto& [r, v] : {std::pair<u32, u8>{0x26, 0x80}, {0x11, 0x80}, {0x12, 0xF3}, {0x24, 0x77}, {0x25, 0xF3}, {0x13, 0xC1}, {0x14, 0x87}}) sound_.write(r, v);
    sound_.fade(); // its chime has died away
    screen_.write(DmgScreen::BGP, 0xFC);
    if (screen_.plain) for (int i = 0; i < 2; i++) for (int p = 0; p < 2; p++) for (int k = 0; k < 4; k++) { const int g = (3 - k) * 31 / 3, c = g | g << 5 | g << 10; screen_.colours[i][p * 8 + k * 2] = static_cast<u8>(c); screen_.colours[i][p * 8 + k * 2 + 1] = static_cast<u8>(c >> 8); }
    screen_.write(DmgScreen::LCDC, 0x91);
    if (colour_) screen_.place(144, 168); else if (both_) screen_.place(146, 4); else screen_.place(153, 400);
    if (!both_) screen_.write(DmgScreen::DMA, 0xFF);
    // The maker's name is still in the picture's memory, and some games use it
    for (u32 i = 0; i < 48; i++) for (u32 k = 0; k < 2; k++) {
        const u32 n = k ? rom_[0x104 + i] & 15u : rom_[0x104 + i] >> 4;
        u8 wide = 0;
        for (int b = 0; b < 4; b++) if (n >> b & 1) wide = static_cast<u8>(wide | 3 << b * 2);
        screen_.memory[0][0x10 + i * 8 + k * 4] = screen_.memory[0][0x12 + i * 8 + k * 4] = wide;
    }
    static const u8 mark[8] = {0x3C, 0x42, 0xB9, 0xA5, 0xB9, 0xA5, 0x42, 0x3C};
    for (u32 i = 0; i < 8; i++) screen_.memory[0][0x190 + i * 2] = mark[i];
    if (!colour_) screen_.memory[0][0x1910] = 0x19;
    if (!both_) for (u32 i = 0; i < 12; i++) { screen_.memory[0][0x1904 + i] = static_cast<u8>(i + 1); screen_.memory[0][0x1924 + i] = static_cast<u8>(i + 13); }
    screen_.shown = false;
}

void Dmg::runFrame() {
    const u64 end = ++frames_ * CLOCK / 60;
    shook_ = false;
    while (clock_ < end) {
        if (due_ && !cpu_.halted) copy();
        cpu_.step();
    }
}

void Dmg::show() {
    static const u32 duck[4] = {0x6BA64A, 0x437A63, 0x255955, 0x12424C}, plain[4] = {0xC4CFA1, 0x8B956D, 0x4D533C, 0x1F1F1F};
    const u32* const shades = duck_ ? duck : plain;
    if (!both_) { for (size_t i = 0; i < frame_.size(); i++) frame_[i] = shades[screen_.picture[i] & 3]; return; }
    static const std::vector<u32> seen = [] { // its screen's colours ran into each other, and none was very bright
        std::vector<u32> v(0x8000);
        for (u32 c = 0; c < 0x8000; c++) {
            const u32 r = c & 31, g = c >> 5 & 31, b = c >> 10;
            v[c] = std::min(960u, r * 26 + g * 4 + b * 2) >> 2 << 16 | std::min(960u, g * 24 + b * 8) >> 2 << 8 | std::min(960u, r * 6 + g * 4 + b * 22) >> 2;
        }
        return v;
    }();
    for (size_t i = 0; i < frame_.size(); i++) frame_[i] = seen[screen_.picture[i] & 0x7FFF];
}

// ---------------------------------------------------------------- time

static constexpr u16 TIMER_BIT[4] = {0x200, 0x08, 0x20, 0x80};

void Dmg::divider(u16 to) {
    const u16 fell = static_cast<u16>(divider_ & ~to);
    divider_ = to;
    if (fell & (fast_ ? 0x2000 : 0x1000)) sound_.slow();
    if ((timerHow_ & 4) && (fell & TIMER_BIT[timerHow_ & 3]) && !++timer_) reload_ = 1;
}

void Dmg::tick() { // a cycle of the processor's: four clocks, or two at double speed
    const int n = fast_ ? 2 : 4;
    clock_ += static_cast<u32>(n);
    if (reload_ == 1) { timer_ = timerFrom_; flags_ |= 4; reload_ = 2; } else reload_ = 0; // a cycle after it runs over
    divider(static_cast<u16>(divider_ + 4));
    if (linkLeft_ && (linkLeft_ -= 4) <= 0) { linkLeft_ = 0; link_ = 0xFF; linkHow_ &= 0x7F; flags_ |= 8; } // nobody's there
    if (copyLeft_) {
        const int i = 161 - copyLeft_--;
        if (copyLeft_ <= 160) copyAgain_ = false;
        if (i > 0 && i <= 160) screen_.sprites[i - 1] = get(static_cast<u16>(copyFrom_ + i - 1));
    }
    if (screen_.on()) {
        screen_.dots(n);
        flags_ |= screen_.asked;
        recent_ = screen_.early;
        slow_ = screen_.late;
        screen_.asked = screen_.early = screen_.late = 0;
        if (screen_.blanked) { screen_.blanked = false; if (!(blocks_ & 0x80)) due_ = true; }
        if (screen_.shown) { screen_.shown = false; show(); }
    }
    cart_.pass(static_cast<u32>(n));
    shook_ |= cart_.shaking();
    if (!fast_ || (half_ = !half_)) sound_.tick();
}

void Dmg::stopped() {
    divider(0);
    if (!colour_ || !ready_) return;
    ready_ = false;
    fast_ = !fast_;
    screen_.fast = fast_;
    for (int i = 0; i < 2050; i++) tick();
}

// Sixteen bytes to the picture's memory, with the processor kept waiting
void Dmg::copy() {
    due_ = false;
    if (!fast_) tick(); else { tick(); tick(); }
    for (int i = 0; i < 16; i++) {
        if (!(i & 1) || fast_) tick();
        const u8 v = from_ >= 0x8000 && from_ < 0xA000 ? 0xFF : get(from_);
        if (screen_.memoryWrite()) screen_.memory[screenBank_][to_ & 0x1FFF] = v;
        from_++;
        to_ = static_cast<u16>((to_ + 1) & 0x1FFF);
    }
    blocks_ = blocks_ & 0x7F ? static_cast<u8>(blocks_ - 1) : 0xFF;
}

// ---------------------------------------------------------------- memory

u8 Dmg::get(u16 a) const {
    if (a < 0x8000) return duck_ ? rom_[(a < 0x4000 ? low_ * 0x8000u + a : bank_ * 0x4000u + (a & 0x3FFF)) % rom_.size()] : rom_[(a < 0x4000 ? cart_.low() + a : cart_.place(a)) % rom_.size()];
    if (a < 0xA000) return screen_.memory[screenBank_][a & 0x1FFF];
    if (a < 0xC000) return duck_ ? 0xFF : cart_.readRam(a);
    if (duck_) return ram_[a & 0x3FFF];
    return ram_[a & 0x1000 ? (ramBank_ ? ramBank_ : 1) * 0x1000u + (a & 0xFFF) : a & 0xFFFu];
}

u8 Dmg::read(u16 a) {
    tick();
    if (a >= 0x8000 && a < 0xA000 && !screen_.memoryRead()) return 0xFF;
    if (a < 0xFE00) return get(a);
    if (a < 0xFF00) return copying() || !screen_.spritesRead() ? 0xFF : a < 0xFEA0 ? screen_.sprites[a & 0xFF] : both_ ? static_cast<u8>((a & 0xF0) | (a >> 4 & 15)) : 0;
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
    if (a < 0x8000) { if (!duck_) cart_.write(a, v); else if (a == 1) bank_ = v; return; }
    if (a < 0xA000) { if (screen_.memoryWrite()) screen_.memory[screenBank_][a & 0x1FFF] = v; return; }
    if (a < 0xC000) {
        if (!duck_) cart_.writeRam(a, v);
        else if (a == 0xB000) { low_ = v; bank_ = static_cast<u8>(v * 2 + 1); }
        return;
    }
    if (a < 0xFE00) { ram_[duck_ ? a & 0x3FFFu : a & 0x1000 ? (ramBank_ ? ramBank_ : 1) * 0x1000u + (a & 0xFFF) : a & 0xFFFu] = v; return; }
    if (a < 0xFF00) { if (a < 0xFEA0 && screen_.spritesWrite() && !copying()) screen_.sprites[a & 0xFF] = v; return; }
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
    if (r >= 0x40 && r < 0x4C) return screen_.read(static_cast<int>(r - 0x40));
    switch (r) {
        case 0x00: {
            u8 v = 0x0F;
            const auto held = [&](u32 button, int bit) { if (buttons_ & button) v &= static_cast<u8>(~(1 << bit)); };
            if (!(pad_ & 0x10)) { held(RIGHT, 0); held(LEFT, 1); held(UP, 2); held(DOWN, 3); }
            if (!(pad_ & 0x20)) { held(A, 0); held(B, 1); held(SELECT, 2); held(START, 3); }
            return 0xC0 | pad_ | v;
        }
        case 0x01: return link_;
        case 0x02: return linkHow_ | (colour_ ? 0x7C : 0x7E);
        case 0x04: return static_cast<u8>(divider_ >> 8);
        case 0x05: return timer_;
        case 0x06: return timerFrom_;
        case 0x07: return timerHow_ | 0xF8;
        case 0x0F: return static_cast<u8>((flags_ & ~recent_) | 0xE0);
        default: return both_ ? colourPort(r) : 0xFF;
    }
}

void Dmg::setPort(u32 r, u8 v) {
    if (r >= 0x10 && r < 0x40) { sound_.write(r, v); return; }
    switch (r) {
        case 0x00: pad_ = v & 0x30; break;
        case 0x01: link_ = v; break;
        case 0x02:
            linkHow_ = v & (colour_ ? 0x83 : 0x81);
            linkLeft_ = 0;
            if ((v & 0x81) == 0x81) { // eight bits, in time with the divider
                const int bit = colour_ && (v & 2) ? 16 : 512;
                linkLeft_ = bit * 8 - ((divider_ + 4) & (bit - 1) & ~3);
                if (printed.size() < 10000) printed += static_cast<char>(link_);
            }
            break;
        case 0x04: divider(0); break;
        case 0x05: if (reload_ != 2) { timer_ = v; reload_ = 0; } break;
        case 0x06: timerFrom_ = v; if (reload_ == 2) timer_ = v; break;
        case 0x07: {
            const bool was = (timerHow_ & 4) && (divider_ & TIMER_BIT[timerHow_ & 3]);
            timerHow_ = v & 7;
            if (was && !((timerHow_ & 4) && (divider_ & TIMER_BIT[timerHow_ & 3])) && !++timer_) { timer_ = timerFrom_; flags_ |= 4; }
            break;
        }
        case 0x0F: flags_ = (v & 0x1F) | recent_; break;
        case 0x46: screen_.write(DmgScreen::DMA, v); copyFrom_ = static_cast<u16>((v >= (both_ ? 0xE0 : 0xFE) ? v - 0x20 : v) << 8); copyAgain_ = copyLeft_ > 0 && copyLeft_ <= 160; copyLeft_ = 162; break;
        default:
            if (r >= 0x40 && r < 0x4C) {
                screen_.write(static_cast<int>(r - 0x40), v);
                flags_ |= screen_.asked;
                screen_.asked = screen_.early = screen_.late = 0;
                if (screen_.shown) { screen_.shown = false; show(); }
                if (r == 0x40 && !(v & 0x80) && !(blocks_ & 0x80)) due_ = true;
            } else if (both_) setColourPort(r, v);
    }
}

u8 Dmg::colourPort(u32 r) const {
    switch (r) {
        case 0x4D: return colour_ ? static_cast<u8>(fast_ << 7 | 0x7E | ready_) : 0xFF;
        case 0x4F: return 0xFE | screenBank_;
        case 0x55: return colour_ ? blocks_ : 0xFF;
        case 0x56: return colour_ ? light_ | 0x3E : 0xFF;
        case 0x68: case 0x6A: return index_[(r - 0x68) / 2] | 0x40;
        case 0x69: case 0x6B: return colour_ && screen_.memoryRead() ? screen_.colours[(r - 0x68) / 2][index_[(r - 0x68) / 2] & 63] : 0xFF;
        case 0x6C: return colour_ ? 0xFE | screen_.byPlace : 0xFF;
        case 0x70: return colour_ ? 0xF8 | ramBank_ : 0xFF;
        case 0x72: case 0x73: return odd_[r - 0x72];
        case 0x74: return colour_ ? odd_[2] : 0xFF;
        case 0x75: return odd_[3] | 0x8F;
        case 0x76: case 0x77: return sound_.level(static_cast<int>(r - 0x76) * 2);
        default: return 0xFF;
    }
}
void Dmg::setColourPort(u32 r, u8 v) {
    if (!colour_ && r != 0x72 && r != 0x73 && r != 0x75) return;
    switch (r) {
        case 0x4D: ready_ = v & 1; break;
        case 0x4F: screenBank_ = v & 1; break;
        case 0x51: from_ = static_cast<u16>((from_ & 0xF0) | v << 8); break;
        case 0x52: from_ = static_cast<u16>((from_ & 0xFF00) | (v & 0xF0)); break;
        case 0x53: to_ = static_cast<u16>((to_ & 0xF0) | (v & 0x1F) << 8); break;
        case 0x54: to_ = static_cast<u16>((to_ & 0x1F00) | (v & 0xF0)); break;
        case 0x55:
            if (v & 0x80) { blocks_ = v & 0x7F; if (!screen_.on() || screen_.mode() == 0) due_ = true; } // sixteen bytes after each line
            else if (!(blocks_ & 0x80)) { blocks_ |= 0x80; due_ = false; }
            else { blocks_ = v; do copy(); while (blocks_ != 0xFF); }
            break;
        case 0x56: light_ = v & 0xC1; break;
        case 0x68: case 0x6A: index_[(r - 0x68) / 2] = v & 0xBF; break;
        case 0x69: case 0x6B: {
            u8& i = index_[(r - 0x68) / 2];
            if (screen_.memoryWrite()) screen_.colours[(r - 0x68) / 2][i & 63] = v;
            if (i & 0x80) i = static_cast<u8>(0x80 | ((i + 1) & 63));
            break;
        }
        case 0x6C: screen_.byPlace = v & 1; break;
        case 0x70: ramBank_ = v & 7; break;
        case 0x72: case 0x73: case 0x74: odd_[r - 0x72] = v; break;
        case 0x75: odd_[3] = v & 0x70; break;
    }
}

template <class S> void Dmg::state(S& s) {
    cpu_.state(s);
    sound_.state(s);
    screen_.state(s);
    if (!duck_) cart_.state(s);
    s.block(ram_, sizeof ram_); s(high_);
    s(clock_); s(frames_); s(low_); s(bank_); s(enable_); s(flags_); s(pad_); s(divider_); s(timer_); s(timerFrom_); s(timerHow_); s(reload_);
    s(link_); s(linkHow_); s(linkLeft_); s(copyLeft_); s(copyFrom_); s(copyAgain_); s(recent_); s(slow_);
    s(fast_); s(half_); s(ready_); s(screenBank_); s(ramBank_); s(index_); s(odd_); s(light_); s(from_); s(to_); s(blocks_); s(due_); s(shook_);
    if constexpr (std::is_same_v<S, StateReader>) {
        s.must(frames_ < u64(1) << 40 && clock_ + 50000 > frames_ * CLOCK / 60 && clock_ < frames_ * CLOCK / 60 + 600000 &&
            copyLeft_ >= 0 && copyLeft_ <= 162 && reload_ >= 0 && reload_ <= 2 && linkLeft_ >= 0 && linkLeft_ <= 4096 && copyFrom_ < 0xFE00);
        screenBank_ &= 1; ramBank_ &= 7;
    }
}

} // namespace gpem
