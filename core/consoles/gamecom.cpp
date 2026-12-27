// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gamecom.h"
#include "../cramfs.h"
#include "../state.h"

namespace gpem {

namespace {
enum : u32 {
    P0 = 0x14, P1, P2, P3, P3C = 0x23, MMU0 = 0x24, URTT = 0x2B, URTR, URTS, URTC, LCC = 0x30, LCH, LCV,
    DMC = 0x34, DMX1, DMY1, DMDX, DMDY, DMX2, DMY2, DMPL, DMBR, DMVP, SGC = 0x40, SGDA = 0x4E,
    TM0C = 0x50, TM0D, TM1C, TM1D, CLKT, WAVE = 0x60
};
constexpr u32 LEVEL[3] = {0x42, 0x44, 0x4A}, TIME[3] = {0x46, 0x48, 0x4C};
constexpr int MOST_EASE = 1 << 26;
constexpr u32 PICTURES = 59732155; // millionths of one a second
constexpr u32 IN_CARTRIDGE = 1 << 24, SPACE = 0x200000, INSIDE = 0x1000;
constexpr u32 SHADE[5] = {0x1B2A20, 0x40584A, 0x6E876C, 0x98AE8A, 0xC3D0AC};
constexpr u8 GREYS[4][4] = {{4, 3, 2, 0}, {4, 3, 1, 0}, {4, 3, 1, 0}, {4, 2, 1, 0}};

// COMplete's: see notices/licences/gamecom_bios.txt
constexpr u8 OPEN[] = {
#include "gamecom_bios.inc"
};
const std::vector<u8>& openBios() {
    static const std::vector<u8> d = [] { std::vector<u8> v; inflate(OPEN, sizeof OPEN, v, 0x41000); v.resize(0x41000); return v; }();
    return d;
}
}

bool GameCom::mine(const std::vector<u8>& d) {
    for (size_t at : {size_t(5), size_t(0x40005)}) if (d.size() >= at + 27 && !std::memcmp(&d[at], "TigerDMGC", 9)) return true;
    return false;
}

GameCom::GameCom(std::vector<u8> file) : Console(WIDE, HIGH, file) {
    if (!file.empty()) {
        rom_.assign(SPACE, 0xFF);
        const size_t at = file.size() == 0x1C0000 ? 0x40000 : 0, n = std::min<size_t>(file.size(), SPACE - at);
        std::copy(file.begin(), file.begin() + static_cast<std::ptrdiff_t>(n), rom_.begin() + static_cast<std::ptrdiff_t>(at));
        size_t whole = 0x2000;
        while (whole < n) whole *= 2;
        if (!at) for (size_t i = whole; i < SPACE; i++) rom_[i] = rom_[i - whole];
    }
    useBios(givenBios(NAME));
    reset();
}

void GameCom::useBios(bool tigers) {
    const std::vector<u8>* const own = tigers ? givenBios(NAME) : nullptr;
    tigers_ = own;
    bios_ = own ? own->data() : openBios().data();
}

void GameCom::reset() {
    if (start_ == 1 && !tigers_) std::memcpy(battery_ + 0x1FF0, settings_, 8);
    std::memset(ram_, 0, sizeof ram_);
    std::memset(vram_, 0, sizeof vram_);
    for (u32& b : bank_) b = 0;
    ram_[P0] = ram_[P1] = ram_[P2] = 0xFF;
    ram_[URTT] = 0xFF; ram_[URTS] = 0x42; ram_[0x5F] = 0x38;
    slot_ = false;
    owed_ = screen_ = busy_ = clock_ = sending_ = off_ = 0;
    for (Timer& t : timer_) t = Timer();
    for (Voice& v : voice_) v = Voice();
    noise_ = 0x7FFF; quiet_ = 0; was_ = ease_ = 0; wait_ = 0;
    cpu_.reset();
    std::fill(frame_.begin(), frame_.end(), SHADE[4]);
    // It asks whether to keep what's in its memory, every time, since it was only ever without power when its batteries were out
    const u8* const m = battery_ + 0x13FC;
    asks_ = m[0] == 0xAA && m[1] == 0xAA && m[2] == 0xAA && m[3] == 0xAA && battery_[0] >= 0xF0 ? 60 : 0;
    start_ = !rom_.empty();
    if (start_ && !tigers_) {
        // The open one has settings for this, among those that it keeps
        u8* const s = battery_ + 0x1FF0;
        if (s[0] != 'O' || s[1] != 'B') { std::memset(s, 0, 8); s[0] = 'O'; s[1] = 'B'; }
        std::memcpy(settings_, s, 8);
        s[2] = s[6] = 1; // the cartridge, and no introduction
    }
}
std::vector<u8> GameCom::memory() const {
    std::vector<u8> d(battery_, battery_ + sizeof battery_);
    if (start_ == 1 && !tigers_) std::copy(settings_, settings_ + 8, &d[0x1FF0]);
    return d;
}
void GameCom::setMemory(const std::vector<u8>& d) {
    if (d.size() != sizeof battery_) return;
    start_ = 0;
    std::copy(d.begin(), d.end(), battery_);
    reset();
}

// Starts the cartridge as if it had been chosen from the BIOS's menu, without waiting for that
void GameCom::hurry() {
    const u32 pc = cpu_.pc, window = (pc - 0x2000) >> 13;
    if (pc < 0x2000 || pc >= 0xA000) return;
    if (bank_[window] & IN_CARTRIDGE) { // it calls the cartridge to see what it is, and then it jumps
        if (cpu_.depth) return;
        if (++wait_ < 60000) return; // instructions of its own: it's playing
        start_ = 0;
        if (!tigers_ && battery_[0x1FF2] == 1 && battery_[0x1FF6] == 1) std::memcpy(battery_ + 0x1FF0, settings_, 8);
    } else if (tigers_ && window == 0 && bank_[0] == INSIDE + 0x4000) {
        if (start_ == 1 && pc == 0x2413) cpu_.pc = 0x2416; // where it would play its tune
        else if (start_ == 1 && pc == 0x241E) { ram_[0x168] = 4; cpu_.pc = 0x256B; start_ = 2; } // and wait for a touch
    }
}

// What's held down, of what the two ports are asking about: ten, and a 0 for each that is
u32 GameCom::pins() const {
    const u32 ask = ram_[P1] | ram_[P2] << 8, b = buttons_;
    u32 down = 0;
    if ((ask & 0xFFFC) == 0xFFFC) {
        if (b & Y) down |= 2;
        if (off_ > CLOCK && (b || touchX_ >= 0)) down |= 1; // its power button, which any will do for when it's off
    }
    if (!(ask & 0x8000)) {
        static constexpr u32 KEYS[10] = {UP, DOWN, LEFT, RIGHT, SELECT, START, L, A, B, X};
        for (int i = 0; i < 10; i++) if (b & KEYS[i]) down |= 1u << i;
        if (asks_ && asks_ < 12) down |= 0x80; // yes
    }
    if (touchX_ >= 0 && !(ask & 4u << touchX_ * 13 / WIDE)) down |= 1u << touchY_ * 10 / HIGH;
    return ~down & 0x3FF;
}

uint8_t GameCom::read(uint16_t a) {
    if (a >= 0xE000) return battery_[a - 0xE000];
    if (a >= 0xA000) return 0; // the picture can only be written
    if (a >= 0x2000) { const u32 b = bank_[(a - 0x2000) >> 13] + (a & 0x1FFF); return b & IN_CARTRIDGE ? rom_[b & (SPACE - 1)] : bios_[b]; }
    if (a >= 0x1000) return bios_[a - 0x1000];
    if (a >= 0x400) return 0;
    switch (a) {
        case P0: return u8(pins());
        case P1: return u8((ram_[P1] & 0xFC) | pins() >> 8);
        case P3: return ram_[P3C] & 8 ? ram_[P3] : ram_[P3] | 0x0C; // no cable
        case URTR: ram_[URTS] &= 0xFE; break;
        case LCV: return u8((ram_[LCV] & 0x7F) | (screen_ < CLOCK / 60 * 7 / 207 ? 0x80 : 0));
        case TM0D: return timer_[0].count;
        case TM1D: return timer_[1].count;
    }
    return ram_[a];
}

void GameCom::write(uint16_t a, uint8_t v) {
    if (a >= 0xE000) battery_[a - 0xE000] = v;
    else if (a >= 0xA000) vram_[a - 0xA000] = v;
    else if (a < 0x400) { if (a < 0x80) setIo(a, v); else ram_[a] = v; }
}
void GameCom::setIo(u32 a, u8 v) {
    switch (a) {
        case P3: slot_ = (v & 0xC0) == 0x40 && !rom_.empty(); break;
        case MMU0 + 1: case MMU0 + 2: case MMU0 + 3: case MMU0 + 4:
            if (v < 0x20) bank_[a - MMU0 - 1] = INSIDE + v * 0x2000u;
            else if (slot_) bank_[a - MMU0 - 1] = IN_CARTRIDGE | v * 0x2000u;
            break;
        case URTT:
            if (ram_[URTC] & 0x10 && ram_[URTS] & 2) { // to nobody: ten bits, each of 32 of the first timer's turns
                const Timer& t = timer_[0];
                sending_ = 1 + 320 * (t.how & 7 ? 512u << (t.how & 7) : 1u) * (t.limit ? t.limit : 256);
                ram_[URTS] &= 0xFD;
            }
            break;
        case DMBR: v &= 0x7F; break;
        case TM0C: case TM1C: { Timer& t = timer_[(a - TM0C) / 2]; t.how = v; t.part = 0; t.count = 0; break; }
        case TM0D: case TM1D: { Timer& t = timer_[(a - TM0D) / 2]; t.limit = v; t.count = 0; break; }
        case CLKT: clock_ = 0; if (!(v & 0x80)) v &= 0xC0; break;
        case SGDA: {
            // It creeps up to the middle before samples, and back after, so as not to thump. Nor will it here
            const int by = v - ram_[SGDA];
            if (quiet_ < 256 && (by == 1 || by == -1)) ease_ -= by * 65536;
            quiet_ = 0;
            break;
        }
    }
    ram_[a] = v;
}

void GameCom::copy() {
    const u8 how = ram_[DMC];
    const u32 row = ram_[LCH] & 0x20 ? 50 : 40, which = how >> 1 & 3;
    const u8* from = vram_ + (ram_[DMVP] & 1 ? 0x2000 : 0);
    u8* to = vram_ + (ram_[DMVP] & 2 ? 0x2000 : 0);
    u32 fromRow = row, toRow = row, mask = 0x1FFF;
    if (which == 1) {
        fromRow = 64; mask = 0x3FFF;
        const u32 b = ram_[DMBR];
        if (b < 16) from = bios_ + INSIDE + b * 0x4000; else if (slot_) from = &rom_[b * 0x4000 & (SPACE - 1)];
    } else if (which == 2) { fromRow = 64; from = battery_; }
    else if (which == 3) { toRow = 64; to = battery_; }
    const u32 wide = ram_[DMDX] + 1u, high = ram_[DMDY] + 1u, colours = ram_[DMPL];
    const int across = how & 8 ? -1 : 1, down = how & 0x10 ? -1 : 1;
    for (u32 y = 0; y < high; y++) {
        const u32 source = (ram_[DMY1] + y * static_cast<u32>(down)) * fromRow * 4 + ram_[DMX1];
        const u32 dest = (ram_[DMY2] + y) * toRow * 4 + ram_[DMX2];
        for (u32 x = 0; x < wide; x++) {
            const u32 s = source + x * static_cast<u32>(across), d = dest + x;
            const u32 p = from[s >> 2 & mask] >> ((~s & 3) * 2) & 3;
            if (!p && !(how & 1)) continue;
            u8& t = to[d >> 2 & 0x1FFF];
            const u32 k = (~d & 3) * 2;
            t = u8((t & ~(3u << k)) | (colours >> p * 2 & 3) << k);
        }
    }
    ram_[DMC] &= 0x7F;
    cpu_.ask(Sm8500::DMA);
    busy_ = std::min(busy_ + wide * high, CLOCK);
}

void GameCom::picture() {
    const u8 how = ram_[LCC];
    if (!(how & 0x80)) { std::fill(frame_.begin(), frame_.end(), SHADE[4]); return; }
    const u8* const greys = GREYS[how >> 4 & 3];
    const u8* p = vram_ + (how & 0x40 ? 0x2000 : 0);
    for (int x = 0; x < WIDE; x++) for (int y = 0; y < HIGH; y += 4, p++) for (int i = 0; i < 4; i++) {
        const int g = greys[*p >> (6 - i * 2) & 3];
        frame_[static_cast<size_t>((y + i) * WIDE + x)] = SHADE[how & 1 ? 4 - g : g];
    }
}

// Voices are -128 to 124, as samples are
int GameCom::heard() {
    const u8 on = ram_[SGC];
    if (!(on & 0x80)) return 0;
    if ((on & 0x0F) == 8) return (ram_[SGDA] - 128) * 32;
    int all = 0;
    for (int i = 0; i < 3; i++) {
        if (!(on & 1 << i)) continue;
        const u32 n = (ram_[TIME[i]] << 8 | ram_[TIME[i] + 1]) & 0xFFF;
        if (n < 2) continue;
        Voice& v = voice_[i];
        for (v.part += 16 * PART; v.part >= (n + 1) * WHOLE; v.part -= (n + 1) * WHOLE) {
            if (i < 2) v.step = (v.step + 1) & 31;
            else noise_ = u16(noise_ >> 1 | ((noise_ ^ noise_ >> 1) & 1) << 14);
        }
        const int nibble = i == 2 ? (noise_ & 1 ? 8 : 7) : ram_[WAVE + static_cast<u32>(i) * 16 + (v.step >> 1)] >> (v.step & 1) * 4 & 15;
        all += (nibble ^ 8) - 8 == 0 ? 0 : ((nibble ^ 8) - 8) * (ram_[LEVEL[i]] & 31) * 16;
    }
    return all;
}
void GameCom::sound() { // every 16 cycles
    const bool samples = (ram_[SGC] & 0x8F) == 0x88;
    int v = heard();
    if (samples != (was_ & 1)) ease_ += ((was_ >> 1) - v) / 32 * 65536;
    was_ = v * 2 + samples;
    v += static_cast<int>(static_cast<s64>(ease_) * 32 / 65536);
    ease_ = std::max(-MOST_EASE, std::min(MOST_EASE, ease_ - ease_ / 30000));
    mixer_.add(v, v, audio_);
}

void GameCom::pass(int cycles) {
    const u32 n = static_cast<u32>(cycles);
    owed_ += n;
    quiet_ += n;
    for (int i = 0; i < 2; i++) {
        Timer& t = timer_[i];
        if (!(t.how & 0x80)) continue;
        t.part += n * PART;
        const u32 turn = (t.how & 7 ? 512u << (t.how & 7) : 1u) * WHOLE;
        if (t.part < turn) continue;
        const u32 most = t.limit ? t.limit : 256, count = t.count + t.part / turn;
        t.part %= turn;
        if (count >= most) cpu_.ask(i ? Sm8500::TIMER1 : Sm8500::TIMER0);
        t.count = u8(count % most);
    }
    if (ram_[CLKT] & 0x80 && (clock_ += n) >= (ram_[CLKT] & 0x40 ? CLOCK * 60 : CLOCK)) {
        clock_ = 0;
        ram_[CLKT] = u8((ram_[CLKT] & 0xC0) | ((ram_[CLKT] + 1) & 0x3F));
        cpu_.ask(Sm8500::CLOCK);
    }
    if (sending_ && timer_[0].how & 0x80) {
        sending_ = sending_ > n ? sending_ - n : 0;
        if (!sending_) { ram_[URTS] |= 2; cpu_.ask(Sm8500::UART); }
    }
    off_ = ram_[LCC] & 0x80 ? 0 : std::min(off_ + n, CLOCK * 2);
    constexpr u32 A_PICTURE = static_cast<u32>(CLOCK * u64(1000000) / PICTURES);
    if ((screen_ += n) >= A_PICTURE) {
        screen_ -= A_PICTURE;
        picture();
        cpu_.ask(Sm8500::LCD);
    }
}

void GameCom::runFrame() {
    u32 heardTo = owed_ / 16;
    while (owed_ < CLOCK / 60) {
        if (start_) hurry();
        int n = cpu_.step();
        if (cpu_.halted && ram_[DMC] & 0x80) copy();
        // While a copy's going on it has half of the memory's time. What interrupts isn't kept waiting, or games would
        // lose the place in their samples
        if (busy_ && (cpu_.halted || !cpu_.depth)) {
            const u32 k = std::min(busy_, static_cast<u32>(n));
            busy_ -= k;
            if (!cpu_.halted) n += static_cast<int>(k);
        }
        pass(n);
        for (; heardTo < owed_ / 16; heardTo++) sound();
    }
    owed_ -= CLOCK / 60;
    if (asks_) asks_--;
}

template <class S> void GameCom::state(S& s) {
    s(tigers_);
    cpu_.state(s);
    s(ram_); s.block(vram_, sizeof vram_); s.block(battery_, sizeof battery_);
    s(bank_); s(slot_); s(owed_); s(screen_); s(busy_);
    for (Timer& t : timer_) { s(t.part); s(t.how); s(t.limit); s(t.count); }
    s(clock_); s(sending_); s(off_);
    for (Voice& v : voice_) { s(v.part); s(v.step); }
    s(noise_); s(quiet_); s(was_); s(ease_); s(wait_); s(start_); s(settings_); s(asks_);
    mixer_.state(s);
}
void GameCom::load(StateReader& s) {
    const bool on = tigers_;
    state(s);
    // It's from whichever BIOS it was on, if that's here
    if (tigers_ != on) { const bool was = tigers_; useBios(was); s.must(tigers_ == was); }
    if (rom_.empty()) slot_ = false;
    for (u32& b : bank_) b = b & IN_CARTRIDGE && !rom_.empty() ? IN_CARTRIDGE | (b & (SPACE - 0x2000)) : INSIDE + (b & IN_CARTRIDGE ? 0 : (b - INSIDE) & 0x3E000);
    s.must(owed_ < CLOCK && screen_ < CLOCK && busy_ <= CLOCK);
    for (Voice& v : voice_) { v.step &= 31; v.part %= 0x1000 * WHOLE; }
    for (Timer& t : timer_) t.part %= 65536 * WHOLE;
    ease_ = std::max(-MOST_EASE, std::min(MOST_EASE, ease_));
    was_ = std::max(-(1 << 17), std::min(1 << 17, was_));
}

} // namespace gpem
