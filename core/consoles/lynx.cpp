// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "lynx.h"
#include "../state.h"

namespace gpem {

// Suzy's words, by their addresses
enum : u32 {
    TILTACUM = 0x02, HOFF = 0x04, VOFF = 0x06, VIDBAS = 0x08, COLLBAS = 0x0A, SCBNEXT = 0x10, SPRDLINE = 0x12, HPOS = 0x14, VPOS = 0x16,
    HSIZE = 0x18, VSIZE = 0x1A, STRETCH = 0x1C, TILT = 0x1E, COLLOFF = 0x24, VSIZACUM = 0x26, HSIZOFF = 0x28, VSIZOFF = 0x2A, SCBADR = 0x2C,
    MATHCD = 0x52, MATHAB = 0x54, MATHNP = 0x56, MATHGH = 0x60, MATHEF = 0x62, MATHLM = 0x6C, MATHJK = 0x6E
};
#define W(r) word_[(r) >> 1]

// ---------------------------------------------------------------- the cartridge

static bool isLnx(const std::vector<u8>& d) { return d.size() > 64 && !std::memcmp(d.data(), "LYNX", 4); }
static bool isBare(const std::vector<u8>& d) { return d.size() > 10 && !std::memcmp(&d[6], "BS93", 4); } // a program with no cartridge

bool Lynx::mine(const std::vector<u8>& d) { return isLnx(d) || isBare(d); }

Lynx::Cart Lynx::open(const std::vector<u8>& d) {
    Cart c;
    if (isBare(d)) { c.bare = true; c.bank[0] = d; return c; }
    size_t at = 0;
    if (isLnx(d)) {
        c.page[0] = d[4] | d[5] << 8;
        c.page[1] = d[6] | d[7] << 8;
        c.turn = d[58] == 1 || d[58] == 2 ? d[58] : 0;
        c.halves = d[59] & 1;
        at = 64;
    } else {
        c.page[0] = 0x100;
        while (c.page[0] < 0x800 && c.page[0] * 256 < d.size()) c.page[0] *= 2;
    }
    for (u32& p : c.page) { u32 n = p ? 0x100 : 0; while (n && n < p && n < 0x800) n *= 2; p = n; }
    if (!c.page[0]) c.page[0] = 0x100;
    for (int i = 0; i < (c.halves ? 4 : 2); i++) {
        const size_t n = static_cast<size_t>(c.page[i & 1]) * 256;
        c.bank[i].assign(n, 0xFF);
        const size_t have = std::min(n, d.size() - std::min(d.size(), at));
        std::copy_n(d.begin() + static_cast<std::ptrdiff_t>(at), have, c.bank[i].begin());
        at += have;
    }
    return c;
}

u8 Lynx::cartByte(int i) {
    const u32 page = cart_.page[i];
    const std::vector<u8>& b = cart_.bank[i + (cart_.halves && (ways_ & 0x10) && (port_ & 0x10) ? 2 : 0)];
    const u8 v = b.empty() || !page ? 0xFF : b[(block_ * page + (at_ & (page - 1))) % b.size()];
    if (!(power_ & 1)) at_ = (at_ + 1) & 0x7FF;
    return v;
}

Lynx::Lynx(std::vector<u8> file) : Lynx(file, open(file)) {}
Lynx::Lynx(const std::vector<u8>& file, Cart cart) : Console(cart.turn ? 102 : 160, cart.turn ? 160 : 102, file), cart_(std::move(cart)) {
    cpu_.cmos = cpu_.exact = true;
    reset();
}

// ---------------------------------------------------------------- starting up

void Lynx::reset() {
    std::memset(ram_, 0, sizeof ram_);
    clock_ = frames_ = 0;
    part_ = micro_ = 0;
    map_ = last_ = 0;
    asleep_ = false;
    busy_ = owed_ = 0;
    flags_ = 0;
    for (Timer& t : timer_) t = {};
    for (Voice& v : voice_) v = {};
    std::memset(loud_, 0, sizeof loud_);
    pan_ = off_ = ways_ = port_ = display_ = 0;
    power_ = 2;
    screen_ = from_ = 0;
    std::memset(green_, 0, sizeof green_);
    std::memset(blueRed_, 0, sizeof blueRed_);
    rest_ = linkReady_ = false;
    linkHow_ = linkOut_ = linkIn_ = 0;
    linkLeft_ = linkBits_ = 0;
    block_ = 0;
    at_ = 0;
    std::memset(word_, 0, sizeof word_);
    negative_[0] = negative_[1] = overflow_ = false;
    system_ = enabled_ = go_ = 0;
    for (u32 i = 0; i < 16; i++) pens_[i] = static_cast<u8>(i);
    std::fill(frame_.begin(), frame_.end(), 0u);
    // A picture, 75 times a second, as the start-up ROM leaves it for programs to change
    timer_[0].from = 0x9E; timer_[0].how = 0x18;
    timer_[2].from = 0x68; timer_[2].how = 0x1F;
    display_ = 0x0D;
    enabled_ = 1;
    word_[HSIZOFF >> 1] = word_[VSIZOFF >> 1] = 0x7F;
    for (u32 r : {MATHCD, MATHAB, MATHNP, MATHGH, MATHEF, MATHLM, MATHJK}) word_[r >> 1] = 0xFFFF; // as they come on; Stun Runner minds
    cpu_.reset();
}

// Where programs, and the processor, go into the start-up ROM
void Lynx::boot(u16 at) {
    if (at == 0xFF80 || at == 0xFE19) {
        std::memset(ram_, 0, sizeof ram_);
        if (cart_.bare) { // straight into memory
            const std::vector<u8>& d = cart_.bank[0];
            const u32 to = static_cast<u32>(d[2] << 8 | d[3]);
            for (size_t i = 10; i < d.size() && to + i - 10 < sizeof ram_; i++) ram_[to + i - 10] = d[i];
            cpu_.PC = static_cast<u16>(to);
            return;
        }
        ram_[6] = 2;
        block_ = 0;
        at_ = 0;
        loader();
    } else if (at == 0xFE4A) loader();
    else { // FE00: chooses the block in A
        block_ = cpu_.A;
        at_ = 0;
        cpu_.S++;
        cpu_.PC = ram_[0x100 | cpu_.S];
        cpu_.S++;
        cpu_.PC = static_cast<u16>((cpu_.PC | ram_[0x100 | cpu_.S] << 8) + 1);
    }
}

// The first thing on every cartridge is signed, and is only a program again once it's cubed, to a modulus
// that's the same in every Lynx. It goes where addresses 5 and 6 say, and is run.
void Lynx::loader() {
    constexpr int N = 51;
    static const u8 modulus[N] = {0x35, 0xB5, 0xA3, 0x94, 0x28, 0x06, 0xD8, 0xA2, 0x26, 0x95, 0xD7, 0x71, 0xB2, 0x3C, 0xFD, 0x56, 0x1C, 0x4A, 0x19, 0xB6, 0xA3, 0xB0, 0x26, 0x00, 0x36, 0x5A,
        0x30, 0x6E, 0x3C, 0x4D, 0x63, 0x38, 0x1B, 0xD4, 0x1C, 0x13, 0x64, 0x89, 0x36, 0x4C, 0xF2, 0xBA, 0x2A, 0x58, 0xF4, 0xFE, 0xE1, 0xFD, 0xAC, 0x7E, 0x79};
    struct Number { // the highest byte first, with one spare
        u8 b[N + 1] = {};
        void add(const Number& o) { for (int i = N, c = 0; i >= 0; i--) { c += b[i] + o.b[i]; b[i] = static_cast<u8>(c); c >>= 8; } }
        void less(const Number& o) { if (std::memcmp(b, o.b, sizeof b) < 0) return; for (int i = N, c = 0; i >= 0; i--) { c = b[i] - o.b[i] - c; b[i] = static_cast<u8>(c); c = c < 0; } }
    };
    Number m;
    std::memcpy(m.b + 1, modulus, N);
    const auto times = [&](const Number& x, const Number& y) {
        Number r;
        for (int i = 0; i < (N + 1) * 8; i++) {
            r.add(Number(r));
            r.less(m);
            if (y.b[i / 8] >> (7 - i % 8) & 1) { r.add(x); r.less(m); }
        }
        return r;
    };
    power_ = 2;
    u16 to = static_cast<u16>(ram_[5] | ram_[6] << 8);
    u8 sum = 0;
    for (int blocks = 256 - cartByte(0); blocks > 0 && blocks <= 5; blocks--) {
        Number x;
        for (int i = N; i > 0; i--) x.b[i] = cartByte(0); // it's the other way round there
        while (std::memcmp(x.b, m.b, sizeof x.b) >= 0) x.less(m);
        const Number cube = times(x, times(x, x));
        for (int i = N; i > 1; i--) ram_[to++] = sum = static_cast<u8>(sum + cube.b[i]);
    }
    pass(CLOCK / 10); // it takes a while
    cpu_.PC = 0x0200;
}

// ---------------------------------------------------------------- time

void Lynx::runFrame() {
    const u64 end = ++frames_ * CLOCK / 60;
    while (clock_ < end) {
        if (asleep_) { // until Suzy's done, or there's an interrupt
            const u32 n = std::min<u32>(busy_, 16);
            busy_ -= n;
            pass(std::max(n, 1u));
            if (!busy_ || flags_) asleep_ = false;
            continue;
        }
        if (cpu_.PC >= 0xFE00 && !(map_ & 4) && (cpu_.PC == 0xFF80 || cpu_.PC == 0xFE00 || cpu_.PC == 0xFE19 || cpu_.PC == 0xFE4A)) { boot(cpu_.PC); continue; }
        cpu_.step();
    }
}

void Lynx::pass(u32 n) {
    clock_ += n;
    part_ += n;
    while (part_ >= 16) { part_ -= 16; microsecond(); }
}

// Whether it runs out
bool Lynx::count(Timer& t, bool linked) {
    t.out = false;
    if (!(t.how & 8) || (t.done && !(t.how & 0x10))) return false;
    if ((t.how & 7) == 7 ? !linked : (micro_ & ((1u << (t.how & 7)) - 1)) != 0) return false;
    if (t.count) { t.count--; return false; }
    t.count = t.how & 0x10 ? t.from : 0;
    t.done = !(t.how & 0x40);
    return t.out = true;
}

void Lynx::microsecond() {
    micro_++;
    // One drives the next: 0, 2, 4; and 1, 3, 5, 7, then the voices, and back to 1
    if (count(timer_[0], false)) {
        if (timer_[0].how & 0x80) ask(0);
        line();
    }
    if (count(timer_[2], timer_[0].out)) {
        if (timer_[2].how & 0x80) ask(2);
    }
    if (count(timer_[4], timer_[2].out)) serial();
    const bool round = timer_[11].out;
    if (count(timer_[1], round) && (timer_[1].how & 0x80)) ask(1);
    if (count(timer_[3], timer_[1].out) && (timer_[3].how & 0x80)) ask(3);
    if (count(timer_[5], timer_[3].out) && (timer_[5].how & 0x80)) ask(5);
    if (count(timer_[7], timer_[5].out) && (timer_[7].how & 0x80)) ask(7);
    if (count(timer_[6], false) && (timer_[6].how & 0x80)) ask(6);
    for (int i = 0; i < 4; i++) if (count(timer_[8 + i], timer_[i ? 7 + i : 7].out)) voice(i);

    if (micro_ & 3) return;
    int left = 0, right = 0;
    for (int i = 0; i < 4; i++) {
        const int v = voice_[i].out;
        if (!(off_ >> (4 + i) & 1)) left += v * (pan_ >> (4 + i) & 1 ? loud_[i] >> 4 : 15);
        if (!(off_ >> i & 1)) right += v * (pan_ >> i & 1 ? loud_[i] & 15 : 15);
    }
    mixer_.add(left * 4, right * 4, audio_);
}

void Lynx::voice(int i) {
    Voice& v = voice_[i];
    const u8 how = timer_[8 + i].how;
    const u32 taps = (v.feedback & 0x3Fu) | (v.feedback & 0xC0u) << 4 | (how & 0x80u);
    u32 x = v.shift & taps;
    x ^= x >> 8; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1;
    v.shift = static_cast<u16>((v.shift << 1 & 0xFFE) | (~x & 1));
    if (how & 0x20) v.out = std::clamp(v.out + (v.shift & 1 ? v.volume : -v.volume), -128, 127);
    else v.out = std::clamp<int>(v.shift & 1 ? v.volume : -v.volume, -128, 127);
}

void Lynx::line() {
    const u8 n = timer_[2].count; // it hasn't gone down yet
    if (n == 103) rest_ = true;
    if (n == 102) from_ = static_cast<u16>((screen_ & 0xFFFC) + (display_ & 2 ? 3 : 0));
    if (n == 101) rest_ = false;
    if (n > 101) return;
    const int y = 101 - n;
    u32 shades[16];
    for (int i = 0; i < 16; i++) shades[i] = display_ & 1 ? (blueRed_[i] & 15u) * 0x110000 | (green_[i] & 15u) * 0x1100 | (blueRed_[i] >> 4) * 0x11u : 0;
    const auto put = [&](int x, u32 c) {
        if (!cart_.turn) frame_[static_cast<size_t>(y * 160 + x)] = c;
        else if (cart_.turn == 1) frame_[static_cast<size_t>(x * 102 + 101 - y)] = c; // its left is up
        else frame_[static_cast<size_t>((159 - x) * 102 + y)] = c;
    };
    for (int x = 0; x < 160; x += 2) {
        const u8 b = ram_[from_];
        if (display_ & 2) { from_--; put(x, shades[b & 15]); put(x + 1, shades[b >> 4]); }
        else { from_++; put(x, shades[b >> 4]); put(x + 1, shades[b & 15]); }
    }
    if (display_ & 1) owed_ = std::min(owed_ + 80 * 4, 640u); // the processor waits while it's read
}

void Lynx::serial() { // eight of these to a bit
    if (linkLeft_ && ++linkBits_ >= 8) {
        linkBits_ = 0;
        if (!--linkLeft_) { linkIn_ = linkOut_; linkReady_ = true; } // it hears itself
    }
    if (((linkHow_ & 0x80) && !linkLeft_) || ((linkHow_ & 0x40) && linkReady_)) ask(4);
}

// ---------------------------------------------------------------- memory

uint8_t Lynx::read(uint16_t a) {
    const u8 page = static_cast<u8>(a >> 8);
    const u32 waited = owed_;
    owed_ = 0;
    pass(waited + (page == last_ && !(map_ & 0x80) ? 4 : 5));
    last_ = page;
    if (a < 0xFC00) return ram_[a];
    if (page == 0xFC && !(map_ & 1)) return suzy(a & 0xFF);
    if (page == 0xFD && !(map_ & 2)) return mikey(a & 0xFF);
    if (a == 0xFFF9) return map_;
    if (a >= 0xFFFA && !(map_ & 8)) { static const u8 vectors[6] = {0x00, 0x30, 0x80, 0xFF, 0x80, 0xFE}; return vectors[a - 0xFFFA]; }
    if (page >= 0xFE && a < 0xFFF8 && !(map_ & 4)) return a == 0xFE80 ? 0x40 : 0; // an RTI, for interrupts
    return ram_[a];
}

void Lynx::write(uint16_t a, uint8_t v) {
    const u8 page = static_cast<u8>(a >> 8);
    const u32 waited = owed_;
    owed_ = 0;
    pass(waited + (page == last_ && !(map_ & 0x80) ? 4 : 5));
    last_ = page;
    if (page == 0xFC && !(map_ & 1)) { setSuzy(a & 0xFF, v); return; }
    if (page == 0xFD && !(map_ & 2)) { setMikey(a & 0xFF, v); return; }
    if (a == 0xFFF9) { map_ = v; return; }
    ram_[a] = v;
}

// ---------------------------------------------------------------- Mikey

u8 Lynx::mikey(u32 r) {
    if (r < 0x20) {
        const Timer& t = timer_[r >> 2];
        switch (r & 3) { case 0: return t.from; case 1: return t.how; case 2: return t.count; default: return static_cast<u8>((t.done ? 8 : 0) | (t.out ? 1 : 0)); }
    }
    if (r < 0x40) {
        const int i = r >> 3 & 3;
        const Voice& v = voice_[i];
        const Timer& t = timer_[8 + i];
        switch (r & 7) {
            case 0: return static_cast<u8>(v.volume);
            case 1: return v.feedback;
            case 2: return static_cast<u8>(v.out);
            case 3: return static_cast<u8>(v.shift);
            case 4: return t.from;
            case 5: return t.how;
            case 6: return t.count;
            default: return static_cast<u8>((v.shift >> 4 & 0xF0) | (t.done ? 8 : 0) | (t.out ? 1 : 0));
        }
    }
    if (r < 0x44) return loud_[r & 3];
    if (r >= 0xA0 && r < 0xB0) return green_[r & 15];
    if (r >= 0xB0 && r < 0xC0) return blueRed_[r & 15];
    switch (r) {
        case 0x44: return pan_;
        case 0x50: return off_;
        case 0x80: case 0x81: return flags_;
        case 0x84: case 0x85: return 0;
        case 0x86: return 0x80;
        case 0x88: return 1;
        case 0x8B: {
            u8 v = ways_ & 1 ? port_ & 1 : 1;                                      // it has power
            v |= ways_ & 2 & port_;
            v |= ways_ & 4 & port_;                                                // nothing in the link's socket
            if (ways_ & 8) v |= (port_ & 8) && rest_ ? 0 : 8;
            v |= port_ & 0x10;
            return v;
        }
        case 0x8C: return static_cast<u8>((linkLeft_ ? 0 : 0xA0) | (linkReady_ ? 0x40 : 0));
        case 0x8D: linkReady_ = false; return linkIn_;
        default: return 0xFF;
    }
}

void Lynx::setMikey(u32 r, u8 v) {
    const auto set = [&](Timer& t, u32 what) {
        if (what == 0) t.from = v;
        else if (what == 1) { t.how = v; if (v & 0x40) t.done = false; }
        else if (what == 2) t.count = v;
        else t.done = v & 8;
    };
    if (r < 0x20) { set(timer_[r >> 2], r & 3); return; }
    if (r < 0x40) {
        const int i = r >> 3 & 3;
        Voice& x = voice_[i];
        switch (r & 7) {
            case 0: x.volume = static_cast<int8_t>(v); break;
            case 1: x.feedback = v; break;
            case 2: x.out = static_cast<int8_t>(v); break;
            case 3: x.shift = static_cast<u16>((x.shift & 0xF00) | v); break;
            case 7: x.shift = static_cast<u16>((x.shift & 0xFF) | (v & 0xF0) << 4); set(timer_[8 + i], 3); break;
            default: set(timer_[8 + i], (r & 7) - 4); break;
        }
        return;
    }
    if (r < 0x44) { loud_[r & 3] = v; return; }
    if (r >= 0xA0 && r < 0xB0) { green_[r & 15] = v; return; }
    if (r >= 0xB0 && r < 0xC0) { blueRed_[r & 15] = v; return; }
    switch (r) {
        case 0x44: pan_ = v; break;
        case 0x50: off_ = v; break;
        case 0x80: flags_ &= static_cast<u8>(~v); cpu_.irqLine = flags_ != 0; break;
        case 0x81: flags_ |= v; cpu_.irqLine = flags_ != 0; break;
        case 0x87:
            if ((v & 1) && !(power_ & 1)) block_ = static_cast<u8>(block_ << 1 | (port_ >> 1 & 1)); // a bit of the block's number at a time
            if (v & 1) at_ = 0;
            power_ = v;
            break;
        case 0x8A: ways_ = v; break;
        case 0x8B: port_ = v; break;
        case 0x8C: linkHow_ = v; break;
        case 0x8D: linkOut_ = v; linkLeft_ = 11; linkBits_ = 0; break;
        case 0x91: // the processor stands aside, and Suzy can draw
            if (go_ & 1) { go_ &= 0xFE; if (enabled_ & 1) sprites(); }
            asleep_ = busy_ != 0;
            break;
        case 0x92: display_ = v; break;
        case 0x94: screen_ = static_cast<u16>((screen_ & 0xFF00) | v); break;
        case 0x95: screen_ = static_cast<u16>((screen_ & 0xFF) | v << 8); break;
        default: break;
    }
}

// ---------------------------------------------------------------- Suzy

u8 Lynx::suzy(u32 r) {
    if (r < 0x80) return static_cast<u8>(r & 1 ? word_[r >> 1] >> 8 : word_[r >> 1]);
    switch (r) {
        case 0x88: return 1;
        case 0x92: return static_cast<u8>((overflow_ ? 0x40 : 0) | (system_ & 0x18) | (busy_ || (go_ & 1) ? 1 : 0));
        case 0xB0: {
            u32 b = buttons_;
            const auto is = [&](u32 x) { return (b & x) != 0; };
            bool up = is(UP), down = is(DOWN), left = is(LEFT), right = is(RIGHT);
            if (cart_.turn == 1) { const bool t = up; up = right; right = down; down = left; left = t; }
            else if (cart_.turn == 2) { const bool t = up; up = left; left = down; down = right; right = t; }
            if (system_ & 8) { std::swap(up, down); std::swap(left, right); } // held the other way round
            return static_cast<u8>((up ? 0x80 : 0) | (down ? 0x40 : 0) | (left ? 0x20 : 0) | (right ? 0x10 : 0) | (is(L) ? 8 : 0) | (is(R) ? 4 : 0) | (is(B) ? 2 : 0) | (is(A) ? 1 : 0));
        }
        case 0xB1: return buttons_ & START ? 1 : 0;
        case 0xB2: return cartByte(0);
        case 0xB3: return cartByte(1);
        default: return 0xFF;
    }
}

void Lynx::setSuzy(u32 r, u8 v) {
    if (r < 0x80) {
        u16& w = word_[r >> 1];
        w = r & 1 ? static_cast<u16>((w & 0xFF) | v << 8) : v; // the low half clears the high
        const auto sign = [&](int which) { // it takes 0 for negative, and 8000 for positive
            negative_[which] = false;
            if ((system_ & 0x80) && (static_cast<u16>(w - 1) & 0x8000)) { w = static_cast<u16>(-w); negative_[which] = true; }
        };
        switch (r) {
            case MATHCD: negative_[1] = false; break;
            case MATHCD + 1: sign(1); break;
            case MATHAB + 1: sign(0); multiply(); break;
            case MATHEF + 1: divide(); break;
            case MATHLM: overflow_ = false; break;
            default: break;
        }
        return;
    }
    if (r == 0x90) enabled_ = v;
    else if (r == 0x91) go_ = v;
    else if (r == 0x92) system_ = v;
}

void Lynx::multiply() {
    u32 r = static_cast<u32>(W(MATHAB)) * W(MATHCD);
    if ((system_ & 0x80) && negative_[0] != negative_[1]) r = 0 - r;
    W(MATHGH) = static_cast<u16>(r);
    W(MATHEF) = static_cast<u16>(r >> 16);
    overflow_ = false;
    if (system_ & 0x40) {
        const u32 was = W(MATHLM) | static_cast<u32>(W(MATHJK)) << 16, now = was + r;
        overflow_ = now < was;
        W(MATHLM) = static_cast<u16>(now);
        W(MATHJK) = static_cast<u16>(now >> 16);
    }
    pass(44);
}

void Lynx::divide() {
    const u32 a = W(MATHGH) | static_cast<u32>(W(MATHEF)) << 16, b = W(MATHNP);
    const u32 q = b ? a / b : 0xFFFFFFFFu, left = b ? a % b : 0;
    overflow_ = !b;
    W(MATHCD) = static_cast<u16>(q);
    W(MATHAB) = static_cast<u16>(q >> 16);
    W(MATHLM) = static_cast<u16>(left);
    W(MATHJK) = 0;
    pass(176);
}

// The next bits of a line of a sprite; nothing past its end
u32 Lynx::bits(int n) {
    if (bitsLeft_ <= static_cast<u32>(n)) return 0;
    while (bitsIn_ < n) { bitsHeld_ = bitsHeld_ << 8 | mem(data_++); bitsIn_ += 8; }
    bitsLeft_ -= static_cast<u32>(n);
    bitsIn_ -= n;
    return bitsHeld_ >> bitsIn_ & ((1u << n) - 1);
}

int Lynx::startLine() { // returns how far on the next one is
    data_ = W(SPRDLINE);
    const int n = mem(data_++);
    bitsHeld_ = 0;
    bitsIn_ = 0;
    bitsLeft_ = n > 1 ? static_cast<u32>(n - 1) * 8 : 0;
    repeat_ = kind_ == 2 ? static_cast<int>(bitsLeft_) / depth_ : 0;
    return n;
}

bool Lynx::pen(int& p) { // kinds: 0 a run of one colour, 1 dots one by one, 2 the same for the whole line
    if (!repeat_) {
        if (kind_ == 2) return false;
        kind_ = bits(1) ? 1 : 0;
        repeat_ = static_cast<int>(bits(4)) + 1;
        if (kind_ == 0) {
            if (repeat_ == 1) { repeat_ = 0; return false; }
            colour_ = pens_[bits(depth_)];
        }
    }
    repeat_--;
    if (kind_) {
        const u32 n = bits(depth_);
        if (kind_ == 2 && !repeat_ && !n) return false; // a last 0 is only filling
        colour_ = pens_[n];
    }
    p = colour_;
    return true;
}

void Lynx::dot(int x, int y, int p) {
    // Types: 0 background, 1 that without collisions, 2 boundary and shadow, 3 boundary, 4 normal, 5 without collisions, 6 exclusive-or, 7 shadow
    if (type_ > 1 && !p) return;
    const u16 at = static_cast<u16>(y * 80 + x / 2);
    const int up = x & 1 ? 0 : 4;
    if (at != lastByte_) { work_ += 2; lastByte_ = at; }
    if (p != 15 || (type_ != 2 && type_ != 3)) {
        u8& d = ram_[static_cast<u16>(W(VIDBAS) + at)];
        const int v = type_ == 6 ? (d >> up & 15) ^ p : p;
        d = static_cast<u8>((d & (0xF0 >> up)) | v << up);
    }
    if (!collide_ || type_ == 1 || type_ == 5 || (p == 14 && type_ != 3 && type_ != 4)) return;
    u8& c = ram_[static_cast<u16>(W(COLLBAS) + at)];
    if (type_) hit_ = std::max(hit_, c >> up & 15);
    c = static_cast<u8>((c & (0xF0 >> up)) | number_ << up);
    if (!(x & 1)) work_ += 2;
}

void Lynx::sprites() {
    work_ = 0;
    for (int n = 0; n < 4096 && (W(SCBNEXT) & 0xFF00) && work_ < 4000000; n++) sprite(W(SCBNEXT)); // some lists go round for ever
    busy_ = static_cast<u32>(work_) * 4;
}

void Lynx::sprite(u16 at) {
    W(SCBADR) = at;
    const u8 how = mem(at), way = mem(static_cast<u16>(at + 1)), coll = mem(static_cast<u16>(at + 2));
    W(SCBNEXT) = mem16(static_cast<u16>(at + 3));
    if (way & 4) return; // to be skipped
    at = static_cast<u16>(at + 5);
    const auto next = [&] { const u16 v = mem16(at); at = static_cast<u16>(at + 2); return v; };
    W(SPRDLINE) = next();
    W(HPOS) = next();
    W(VPOS) = next();
    const int sizes = way >> 4 & 3;
    if (sizes) { W(HSIZE) = next(); W(VSIZE) = next(); }
    if (sizes > 1) W(STRETCH) = next();
    if (sizes > 2) W(TILT) = next();
    if (!(way & 8)) for (int i = 0; i < 8; i++) { const u8 v = mem(at++); pens_[i * 2] = v >> 4; pens_[i * 2 + 1] = v & 15; }

    type_ = how & 7;
    depth_ = (how >> 6) + 1;
    collide_ = !(coll & 0x20) && !(system_ & 0x20);
    number_ = coll & 15;
    hit_ = 0;
    seen_ = false;
    // Quarters go down-right, up-right, up-left, down-left, from whichever is first
    int quarter = way & 1 ? (way & 2 ? 2 : 3) : (way & 2 ? 1 : 0);
    int firstX = 0, firstY = 0;
    bool more = true;
    for (int q = 0; q < 4 && more; q++, quarter = (quarter + 1) & 3) {
        int dx = quarter < 2 ? 1 : -1, dy = quarter == 0 || quarter == 3 ? 1 : -1;
        if (how & 0x10) dy = -dy;
        if (how & 0x20) dx = -dx;
        if (!q) { firstX = dx; firstY = dy; }
        int y = static_cast<int16_t>(W(VPOS)) - static_cast<int16_t>(W(VOFF)) + (dy != firstY ? dy : 0); // they mustn't share a line
        W(TILTACUM) = 0;
        W(VSIZACUM) = dy == 1 ? W(VSIZOFF) : 0;
        for (;;) {
            kind_ = way & 0x80 ? 2 : 0;
            const int on = startLine();
            if (on < 2) { W(SPRDLINE) = static_cast<u16>(W(SPRDLINE) + on); more = on == 1; break; }
            W(VSIZACUM) = static_cast<u16>(W(VSIZACUM) + W(VSIZE));
            const int tall = W(VSIZACUM) >> 8;
            W(VSIZACUM) &= 0xFF;
            for (int i = 0; i < tall && (dy == 1 ? y < 102 : y >= 0); i++, y += dy) {
                if (y >= 0 && y < 102) {
                    W(HPOS) = static_cast<u16>(W(HPOS) + (static_cast<int16_t>(W(TILTACUM)) >> 8));
                    W(TILTACUM) &= 0xFF;
                    int x = static_cast<int16_t>(W(HPOS)) - static_cast<int16_t>(W(HOFF)) + (dx != firstX ? dx : 0);
                    u32 wide = W(HSIZOFF);
                    kind_ = way & 0x80 ? 2 : 0;
                    startLine();
                    lastByte_ = -1;
                    for (int p; (dx == 1 ? x < 160 : x >= 0) && pen(p);) {
                        wide += W(HSIZE);
                        int k = static_cast<int>(wide >> 8 & 0xFF);
                        if (const int before = std::min(k, dx == 1 ? -x : x - 159); before > 0) { x += before * dx; k -= before; }
                        for (; k > 0 && x >= 0 && x < 160; k--, x += dx) { dot(x, y, p); seen_ = true; }
                        wide &= 0xFF;
                    }
                }
                if (sizes > 1) W(HSIZE) = static_cast<u16>(W(HSIZE) + W(STRETCH));
                if (sizes > 2) W(TILTACUM) = static_cast<u16>(W(TILTACUM) + W(TILT));
            }
            if (system_ & 0x10) W(VSIZE) = static_cast<u16>(W(VSIZE) + W(STRETCH) * static_cast<u32>(tall));
            W(SPRDLINE) = static_cast<u16>(W(SPRDLINE) + on);
            if (work_ > 4000000) { more = false; break; }
        }
    }
    u8& note = ram_[static_cast<u16>(W(SCBADR) + W(COLLOFF))]; // what it hit, for the program
    if (collide_ && type_ > 1 && type_ != 5) { note = static_cast<u8>(hit_); work_++; }
    if (go_ & 4) { note = static_cast<u8>((note & 0x7F) | (seen_ ? 0 : 0x80)); work_ += 2; }
}

template <class S> void Lynx::state(S& s) {
    cpu_.state(s);
    s.block(ram_, sizeof ram_);
    s(clock_); s(frames_); s(part_); s(micro_); s(map_); s(last_); s(asleep_); s(busy_); s(owed_); s(flags_);
    for (Timer& t : timer_) { s(t.from); s(t.how); s(t.count); s(t.done); s(t.out); }
    for (Voice& v : voice_) { s(v.volume); s(v.feedback); s(v.out); s(v.shift); }
    s(loud_); s(pan_); s(off_); s(ways_); s(port_); s(power_); s(display_); s(screen_); s(from_); s(green_); s(blueRed_); s(rest_);
    s(linkHow_); s(linkOut_); s(linkIn_); s(linkLeft_); s(linkBits_); s(linkReady_); s(block_); s(at_);
    s(word_); s(negative_[0]); s(negative_[1]); s(overflow_); s(system_); s(enabled_); s(go_); s(pens_);
    mixer_.state(s);
    if constexpr (std::is_same_v<S, StateReader>) {
        for (u8& p : pens_) p &= 15;
        for (Voice& v : voice_) v.out = std::clamp(v.out, -128, 127);
        s.must(frames_ < u64(1) << 40 && clock_ + 1000 > frames_ * CLOCK / 60 && clock_ < frames_ * CLOCK / 60 + CLOCK / 8 && part_ < 16 && at_ < 0x800 && busy_ < 1u << 26 && owed_ <= 640 && linkLeft_ >= 0 && linkLeft_ <= 11 && linkBits_ >= 0 && linkBits_ < 8);
    }
}
#undef W

} // namespace gpem
