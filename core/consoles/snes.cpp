// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "snes.h"
#include "../state.h"
#include "ngpfont.h"

namespace gpem {

// ------------------------------------------------------------------ the cartridge

// Where its own description is says how it's laid out. How much each place looks like one
static int likely(const std::vector<u8>& d, size_t at, bool high) {
    if (d.size() < at + 0x40) return -100;
    const u8* const h = &d[at];
    int n = 0;
    const u32 check = h[0x1E] | h[0x1F] << 8, inverse = h[0x1C] | h[0x1D] << 8, start = h[0x3C] | h[0x3D] << 8;
    if (check + inverse == 0xFFFF && check) n += 8;
    if (start < 0x8000) return -50;
    const size_t code = (at & ~size_t(0x7FFF)) + (start & 0x7FFF);
    if (code < d.size()) { const u8 op = d[code]; if (op == 0x78 || op == 0x18 || op == 0x38 || op == 0x9C || op == 0x4C || op == 0x5C || op == 0xC2 || op == 0xE2) n += 6; else if (op == 0 || op == 0xFF || op == 0xCC) n -= 6; }
    const u8 map = h[0x15] & 0x2F;
    if (high ? map == 0x21 || map == 0x25 : map == 0x20 || map == 0x22 || map == 0x23) n += 4;
    if (h[0x17] >= 7 && h[0x17] <= 13) n += 2;
    if (h[0x18] < 9) n += 1;
    if (h[0x16] < 0x40 || h[0x16] >= 0xF0) n += 1;
    if (h[0x1A] == 0x33) n += 2;
    for (int i = 0; i < 21; i++) if (h[i] < 32 && h[i]) { n -= 3; break; }
    return n;
}
static std::vector<u8> tidy(std::vector<u8> d) {
    if (d.size() % 1024 == 512) d.erase(d.begin(), d.begin() + 512); // what a copier put there
    if (d.size() > 0x800000) d.resize(0x800000);
    d.resize(std::max<size_t>(0x8000, (d.size() + 0x1FFF) & ~size_t(0x1FFF)), 0xFF); // in whole pages
    return d;
}
bool Snes::mine(const std::vector<u8>& d) {
    if (d.size() < 0x8000) return false;
    const std::vector<u8> t = tidy(d);
    return std::max({likely(t, 0x7FC0, false), likely(t, 0xFFC0, true), likely(t, 0x40FFC0, true)}) >= 14;
}

Snes::Snes(std::vector<u8> rom) : Console(256, 224, tidy(std::move(rom))), fine_(512 * 478) {
    const int low = likely(rom_, 0x7FC0, false), high = likely(rom_, 0xFFC0, true), far = likely(rom_, 0x40FFC0, true) + 4;
    map_ = rom_.size() > 0x400000 && far > low && far > high ? EXHIROM : high > low ? HIROM : LOROM;
    const u8* const h = &rom_[map_ == EXHIROM ? 0x40FFC0 : map_ == HIROM ? 0xFFC0 : 0x7FC0];
    pal_ = h[0x19] >= 2 && h[0x19] <= 12;
    keeps_ = h[0x18] && h[0x18] < 9 ? 1024u << h[0x18] : 0;
    const u8 kind = h[0x16], mode = h[0x15];
    if ((kind & 15) >= 3) switch (kind >> 4) {
        case 0: lacks_ = "A DSP CHIP"; break;
        case 1: lacks_ = "THE SUPER FX CHIP"; break;
        case 2: lacks_ = "THE OBC1 CHIP"; break;
        case 3: lacks_ = "THE SA-1 CHIP"; break;
        case 4: lacks_ = "THE S-DD1 CHIP"; break;
        case 15: lacks_ = mode == 0x3A ? "THE SPC7110 CHIP" : "THE CX4 OR ST CHIP"; break;
        default: break;
    }
    if (std::max({low, high, far}) < 8) lacks_ = nullptr;
    std::memset(kept_, 0xFF, sizeof kept_);
    apu_.out = &audio_;
    layOut();
    reset();
}

// Those that aren't a power of two long have their last part again and again
u32 Snes::mirrored(u32 a) const {
    u32 size = static_cast<u32>(rom_.size()), base = 0, bit = 1u << 23;
    while (a >= size) {
        while (!(a & bit)) bit >>= 1;
        a -= bit;
        if (size > bit) { size -= bit; base += bit; }
        bit >>= 1;
    }
    return base + a;
}

void Snes::layOut() {
    for (u32 p = 0; p < 2048; p++) {
        const u32 bank = p >> 3, part = p & 7, b = bank & 0x7F;
        Page& g = page_[p];
        g = Page();
        if (bank == 0x7E || bank == 0x7F) { g = {WORK, (bank & 1) * 0x10000 + part * 0x2000}; continue; }
        if (b < 0x40 && part < 3) { g = part ? Page{IO, 0} : Page{WORK, 0}; continue; }
        const auto rom = [&](u32 a) { g = {ROM, mirrored(a)}; };
        if (map_ == LOROM) {
            if (keeps_ && b >= 0x70 && part < 4 && b < 0x7E + (bank >= 0x80 ? 2 : 0)) g = {KEPT, (b - 0x70) * 0x8000 + part * 0x2000};
            else if (part >= 4) rom(b * 0x8000 + (part - 4) * 0x2000);
            else if (b >= 0x40) rom(b * 0x8000 + part * 0x2000);
        } else {
            const u32 far = map_ == EXHIROM && bank < 0x80 ? 0x400000 : 0;
            if (b < 0x40 && part == 3) { if (keeps_ && b >= 0x20) g = {KEPT, (b - 0x20) * 0x2000}; else if (keeps_ && map_ == EXHIROM && bank >= 0x80) g = {KEPT, b * 0x2000}; }
            else rom(far + (b & 0x3F) * 0x10000 + part * 0x2000);
        }
    }
}

void Snes::reset() {
    for (u32 i = 0; i < sizeof work_; i++) work_[i] = 0x55;
    std::memset(vram_, 0, sizeof vram_); std::memset(cgram_, 0, sizeof cgram_); std::memset(oam_, 0, sizeof oam_); std::memset(r_, 0, sizeof r_);
    std::memset(across_, 0, sizeof across_); std::memset(down_, 0, sizeof down_);
    r_[0] = 0x80;
    latch_ = latch2_ = latch7_ = 0; m7h_ = m7v_ = 0; for (s32& m : m7_) m = 0;
    vramAt_ = vramSaid_ = oamAt_ = oamFrom_ = 0; oamLow_ = cgAt_ = cgLow_ = 0; cgSecond_ = false;
    std::memset(fixed_, 0, sizeof fixed_);
    hSeen_ = vSeen_ = 0; hSecond_ = vSecond_ = seenIt_ = tooMany_ = tooWide_ = over_ = finer_ = wasFine_ = odd_ = fast_ = false;
    bus_ = seen_ = 0; now_ = frames_ = 0; h_ = 186; v_ = 0; alarm_ = ~0u; owed_ = 0; part_ = 0;
    nmi_ = strobe_ = 0; port_ = mulA_ = 0xFF; divA_ = 0xFFFF; quotient_ = product_ = 0; hTime_ = vTime_ = 0x1FF;
    nmiFlag_ = irqFlag_ = blank_ = auto_ = false;
    std::memset(pad_, 0, sizeof pad_); std::memset(shift_, 0, sizeof shift_);
    for (Channel& c : ch_) c = Channel();
    lineWise_ = 0; workAt_ = 0;
    apu_.reset();
    plan();
    cpu_ = W65C816(this);
    cpu_.reset();
    if (lacks_) say();
}

void Snes::say() {
    std::fill(frame_.begin(), frame_.end(), 0x102048u);
    const auto line = [&](u32 y, const char* s) {
        u32 x = (256 - static_cast<u32>(std::strlen(s)) * 8) / 2;
        for (; *s; s++, x += 8) for (u32 r = 0; r < 8; r++) for (u32 c = 0; c < 8; c++) if (NGP_FONT[static_cast<u8>(*s) * 8 + r] << c & 128) frame_[(y + r) * 256 + x + c] = 0xFFFFFF;
    };
    line(88, "THIS GAME NEEDS"); line(104, lacks_); line(120, "WHICH ISN'T HERE YET");
}

// ------------------------------------------------------------------ memory

u32 Snes::speed(u32 a) const {
    const u32 bank = a >> 16 & 0x7F, at = a & 0xFFFF;
    if (bank >= 0x40 || at >= 0x8000) return a & 0x800000 && fast_ ? 6 : 8;
    if (at < 0x2000 || at >= 0x6000) return 8;
    return at >= 0x4000 && at < 0x4200 ? 12 : 6;
}

u8 Snes::look(u32 a) {
    const Page& g = page_[a >> 13 & 2047];
    switch (g.kind) {
        case ROM: return rom_[g.at + (a & 0x1FFF)];
        case WORK: return work_[g.at + (a & 0x1FFF)];
        case KEPT: return kept_[(g.at + (a & 0x1FFF)) & (keeps_ - 1)];
        case IO: return in(a & 0xFFFF);
        default: return bus_;
    }
}
void Snes::put(u32 a, u8 v) {
    const Page& g = page_[a >> 13 & 2047];
    if (g.kind == WORK) work_[g.at + (a & 0x1FFF)] = v;
    else if (g.kind == KEPT) { kept_[(g.at + (a & 0x1FFF)) & (keeps_ - 1)] = v; used_ = true; }
    else if (g.kind == IO) out(a & 0xFFFF, v);
}
uint8_t Snes::read(uint32_t a) { const u32 s = speed(a); pass(s - 4); bus_ = look(a); pass(4); return bus_; }
void Snes::write(uint32_t a, uint8_t v) { pass(speed(a)); bus_ = v; put(a, v); }

u8 Snes::in(u32 a) {
    if (a >= 0x2100 && a < 0x2140) return pictureIn(a & 63);
    if (a >= 0x2140 && a < 0x2180) { catchUp(); return apu_.port(a); }
    if (a == 0x2180) { const u8 v = work_[workAt_]; workAt_ = (workAt_ + 1) & 0x1FFFF; return v; }
    if (a == 0x4016 || a == 0x4017) {
        const u32 i = a & 1;
        u8 b = 1;
        if (strobe_ & 1) { pads(); b = pad_[i] >> 15; } else if (shift_[i] < 16) b = pad_[i] >> (15 - shift_[i]++) & 1;
        if (i && !two_) b = 0;
        return static_cast<u8>((i ? (bus_ & 0xE0) | 0x1C : bus_ & 0xFC) | b);
    }
    if (a >= 0x4300 && a < 0x4380) {
        const Channel& c = ch_[a >> 4 & 7];
        switch (a & 15) {
            case 0: return c.how; case 1: return c.to; case 2: return static_cast<u8>(c.from); case 3: return static_cast<u8>(c.from >> 8); case 4: return c.bank;
            case 5: return static_cast<u8>(c.count); case 6: return static_cast<u8>(c.count >> 8); case 7: return c.bank2; case 8: return static_cast<u8>(c.table); case 9: return static_cast<u8>(c.table >> 8);
            case 10: return c.left; case 11: case 15: return c.more; default: return bus_;
        }
    }
    switch (a) {
        case 0x4210: { const u8 v = static_cast<u8>((nmiFlag_ ? 0x80 : 0) | (bus_ & 0x70) | 2); nmiFlag_ = false; return v; }
        case 0x4211: { const u8 v = static_cast<u8>((irqFlag_ ? 0x80 : 0) | (bus_ & 0x7F)); irqFlag_ = false; cpu_.irqLine = false; return v; }
        case 0x4212: return static_cast<u8>((blank_ ? 0x80 : 0) | (h_ < 4 || h_ >= LAST ? 0x40 : 0) | (bus_ & 0x3E) | (auto_ ? 1 : 0));
        case 0x4213: return port_;
        case 0x4214: return static_cast<u8>(quotient_); case 0x4215: return static_cast<u8>(quotient_ >> 8);
        case 0x4216: return static_cast<u8>(product_); case 0x4217: return static_cast<u8>(product_ >> 8);
        case 0x4218: case 0x4219: case 0x421A: case 0x421B: case 0x421C: case 0x421D: case 0x421E: case 0x421F: { const u16 p = nmi_ & 1 ? pad_[(a - 0x4218) >> 1] : 0; return static_cast<u8>(a & 1 ? p >> 8 : p); }
        default: return bus_;
    }
}

void Snes::out(u32 a, u8 v) {
    if (a >= 0x2100 && a < 0x2140) { pictureOut(a & 63, v); return; }
    if (a >= 0x2140 && a < 0x2180) { catchUp(); apu_.setPort(a, v); return; }
    if (a >= 0x4300 && a < 0x4380) {
        Channel& c = ch_[a >> 4 & 7];
        const auto lo = [&](u16& w) { w = static_cast<u16>((w & 0xFF00) | v); }; const auto hi = [&](u16& w) { w = static_cast<u16>((w & 0xFF) | v << 8); };
        switch (a & 15) {
            case 0: c.how = v; break; case 1: c.to = v; break; case 2: lo(c.from); break; case 3: hi(c.from); break; case 4: c.bank = v; break; case 5: lo(c.count); break; case 6: hi(c.count); break;
            case 7: c.bank2 = v; break; case 8: lo(c.table); break; case 9: hi(c.table); break; case 10: c.left = v; break; case 11: case 15: c.more = v; break; default: break;
        }
        return;
    }
    switch (a) {
        case 0x2180: work_[workAt_] = v; workAt_ = (workAt_ + 1) & 0x1FFFF; break;
        case 0x2181: workAt_ = (workAt_ & 0x1FF00) | v; break;
        case 0x2182: workAt_ = (workAt_ & 0x100FF) | v << 8; break;
        case 0x2183: workAt_ = (workAt_ & 0xFFFF) | (v & 1) << 16; break;
        case 0x4016: if (strobe_ & 1 && !(v & 1)) { pads(); shift_[0] = shift_[1] = 0; } strobe_ = v; break;
        case 0x4200: {
            const bool was = nmi_ & 0x80;
            nmi_ = v;
            if (v & 0x80 && !was && nmiFlag_) cpu_.nmiPending = true;
            if (!(v & 0x30)) { irqFlag_ = false; cpu_.irqLine = false; }
            alarm(); plan();
            break;
        }
        case 0x4201: if (port_ & 0x80 && !(v & 0x80)) { hSeen_ = static_cast<u16>(h_ / 4); vSeen_ = static_cast<u16>(v_); seenIt_ = true; } port_ = v; break;
        case 0x4202: mulA_ = v; break;
        case 0x4203: product_ = static_cast<u16>(mulA_ * v); quotient_ = v; break;
        case 0x4204: divA_ = static_cast<u16>((divA_ & 0xFF00) | v); break;
        case 0x4205: divA_ = static_cast<u16>((divA_ & 0xFF) | v << 8); break;
        case 0x4206: quotient_ = v ? static_cast<u16>(divA_ / v) : 0xFFFF; product_ = v ? static_cast<u16>(divA_ % v) : divA_; break;
        case 0x4207: hTime_ = static_cast<u16>((hTime_ & 0x100) | v); alarm(); plan(); break;
        case 0x4208: hTime_ = static_cast<u16>((hTime_ & 0xFF) | (v & 1) << 8); alarm(); plan(); break;
        case 0x4209: vTime_ = static_cast<u16>((vTime_ & 0x100) | v); alarm(); plan(); break;
        case 0x420A: vTime_ = static_cast<u16>((vTime_ & 0xFF) | (v & 1) << 8); alarm(); plan(); break;
        case 0x420B: if (v) copy(v); break;
        case 0x420C: lineWise_ = v; break;
        case 0x420D: fast_ = v & 1; break;
        default: break;
    }
}

// ------------------------------------------------------------------ time

void Snes::catchUp() {
    const u32 c = clock();
    const u32 n = static_cast<u32>(owed_ / c); // what doesn't make a whole one of its cycles waits
    if (!n) return;
    owed_ -= u64(n) * c;
    apu_.run(n);
}

void Snes::pass(u32 n) {
    h_ += n; now_ += n; owed_ += u64(n) * Spc700::CLOCK;
    while (h_ >= next_) event();
}

void Snes::alarm() {
    const u32 how = nmi_ >> 4 & 3;
    alarm_ = ~0u;
    if (!how || (how & 2 && v_ != vTime_)) return;
    const u32 at = how & 1 ? hTime_ * 4u + 14 : 10;
    if (at < LINE && at > h_) alarm_ = at;
}

void Snes::plan() {
    static const u32 WHEN[4] = {538, LAST, 1104, LINE};
    next_ = std::min(alarm_, WHEN[part_]);
}

void Snes::event() {
    if (alarm_ <= h_) { alarm_ = ~0u; irqFlag_ = true; cpu_.irqLine = true; plan(); return; }
    switch (part_) {
        case 0: part_ = 1; plan(); pass(40); return; // its memory's refreshed
        case 1:
            part_ = 2;
            if (v_ >= 1 && v_ <= tall()) draw(v_);
            break;
        case 2:
            part_ = 3; plan();
            if (v_ <= tall()) blankCopy();
            return;
        default:
            part_ = 0;
            h_ -= LINE;
            catchUp();
            if (++v_ >= lines()) { v_ = 0; odd_ = !odd_; blank_ = false; nmiFlag_ = false; over_ = r_[0x33] & 4; tooMany_ = tooWide_ = false; wasFine_ = finer_; finer_ = false; alarm(); plan(); blankStart(); return; }
            if (v_ == tall() + 1) {
                blank_ = true;
                nmiFlag_ = true;
                if (nmi_ & 0x80) cpu_.nmiPending = true;
                if (!(r_[0] & 0x80)) oamAt_ = static_cast<u16>(oamFrom_ << 1);
                if (nmi_ & 1) { auto_ = true; pads(); shift_[0] = shift_[1] = 16; }
                // The picture's finished
                const bool fine = finer_ || r_[0x33] & 1;
                const int w = fine ? 512 : 256, t = static_cast<int>(fine ? tall() * 2 : tall());
                if (!lacks_) {
                    if (w != width_ || t != height_) { width_ = w; height_ = t; frame_.assign(static_cast<size_t>(w) * static_cast<size_t>(t), 0); }
                    static const std::vector<u8> BRIGHT = [] { std::vector<u8> b(512); for (u32 l = 0; l < 16; l++) for (u32 c = 0; c < 32; c++) b[l * 32 + c] = static_cast<u8>(l ? c * (l + 1) * 255 / (31 * 16) : 0); return b; }();
                    for (u32 y = 0, at = 0; y < static_cast<u32>(t); y++) {
                        const u32 row = fine ? y : y * 2;
                        const u8* const shade = &BRIGHT[light_[row] * 32u];
                        const u16* const from = &fine_[row * 512];
                        for (u32 x = 0; x < 512; x += fine ? 1 : 2) { const u32 c = from[x]; frame_[at++] = u32(shade[c & 31]) << 16 | u32(shade[c >> 5 & 31]) << 8 | shade[c >> 10 & 31]; }
                    }
                }
            }
            if (v_ == tall() + 4) auto_ = false;
            alarm();
            break;
    }
    plan();
}

void Snes::pads() {
    static const u32 ORDER[12] = {B, Y, SELECT, START, UP, DOWN, LEFT, RIGHT, A, X, L, R};
    for (u32 i = 0; i < 2; i++) { const u32 b = i ? (two_ ? buttons2_ : 0) : buttons_; pad_[i] = 0; for (u32 k = 0; k < 12; k++) if (b & ORDER[k]) pad_[i] |= static_cast<u16>(0x8000 >> k); }
}

static const u8 WHERE[8][4] = {{0, 0, 0, 0}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1}, {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1}};
void Snes::copy(u8 which) {
    pass(12);
    for (u32 i = 0; i < 8; i++) if (which >> i & 1) {
        Channel& c = ch_[i];
        pass(8);
        const u32 bank = u32(c.bank) << 16;
        u32 n = 0;
        do {
            const u32 there = 0x2100 | ((c.to + WHERE[c.how & 7][n++ & 3]) & 0xFF), here = bank | c.from;
            const u32 at = here & 0xFFFF; const bool own = !(bank & 0x400000) && ((at >= 0x2100 && at < 0x2200) || (at >= 0x4000 && at < 0x4400)); // it can't reach those from there
            pass(4);
            if (c.how & 0x80) { const u8 v = in(there); if (!own) put(here, v); bus_ = v; }
            else { const u8 v = own ? bus_ : look(here); bus_ = v; out(there, v); }
            pass(4);
            if (!(c.how & 8)) c.from = static_cast<u16>(c.from + (c.how & 0x10 ? -1 : 1));
        } while (--c.count && n < 0x20000);
    }
}

void Snes::blankStart() {
    if (!lineWise_) { for (Channel& c : ch_) c.on = false; return; }
    for (u32 i = 0; i < 8; i++) {
        Channel& c = ch_[i];
        c.on = c.moves = lineWise_ >> i & 1;
        if (!c.on) continue;
        c.table = c.from;
        c.left = look(u32(c.bank) << 16 | c.table++);
        pass(8);
        if (!c.left) c.on = false;
        if (c.how & 0x40) { c.count = look(u32(c.bank) << 16 | c.table++); c.count = static_cast<u16>(c.count | look(u32(c.bank) << 16 | c.table++) << 8); pass(16); }
    }
}
void Snes::blankCopy() {
    static const u8 LONG[8] = {1, 2, 2, 4, 4, 4, 2, 4};
    u32 spent = 0;
    for (u32 i = 0; i < 8; i++) {
        Channel& c = ch_[i];
        if (!c.on || !(lineWise_ >> i & 1)) continue;
        spent += 8;
        if (c.moves) for (u32 k = 0; k < LONG[c.how & 7]; k++) {
            const u32 there = 0x2100 | ((c.to + WHERE[c.how & 7][k]) & 0xFF), here = c.how & 0x40 ? u32(c.bank2) << 16 | c.count++ : u32(c.bank) << 16 | c.table++;
            if (c.how & 0x80) put(here, in(there)); else out(there, look(here));
            spent += 8;
        }
        c.left--;
        c.moves = c.left & 0x80;
        if (!(c.left & 0x7F)) {
            c.left = look(u32(c.bank) << 16 | c.table++);
            if (c.how & 0x40) { c.count = look(u32(c.bank) << 16 | c.table++); c.count = static_cast<u16>(c.count | look(u32(c.bank) << 16 | c.table++) << 8); spent += 16; }
            c.moves = true;
            if (!c.left) c.on = false;
        }
    }
    if (spent) pass(spent + 18);
}

void Snes::runFrame() {
    const u64 end = ++frames_ * clock() / 60;
    if (lacks_) { now_ = end; audio_.insert(audio_.end(), AUDIO_RATE / 60 * 2, 0); return; }
    while (now_ < end) {
        if (cpu_.stopped || (cpu_.waiting && !cpu_.irqLine && !cpu_.nmiPending)) pass(std::max(6u, std::min(next_ > h_ ? next_ - h_ : 6u, 200u)));
        else cpu_.step();
    }
    catchUp();
}

// ------------------------------------------------------------------ the picture's registers

static u16 shuffled(u16 a, u32 how) { // for pictures whose rows of tiles follow on
    switch (how) {
        case 1: return static_cast<u16>((a & 0xFF00) | (a & 0x1F) << 3 | (a >> 5 & 7));
        case 2: return static_cast<u16>((a & 0xFE00) | (a & 0x3F) << 3 | (a >> 6 & 7));
        case 3: return static_cast<u16>((a & 0xFC00) | (a & 0x7F) << 3 | (a >> 7 & 7));
        default: return a;
    }
}
static const u16 STEP[4] = {1, 32, 128, 128};

u8 Snes::pictureIn(u32 a) {
    const u16 word = vram_[shuffled(vramAt_, r_[0x15] >> 2 & 3) & 0x7FFF];
    switch (a) {
        case 0x34: case 0x35: case 0x36: return seen_ = static_cast<u8>((m7_[0] * static_cast<int8_t>(m7_[1] >> 8)) >> (a - 0x34) * 8);
        case 0x37: if (port_ & 0x80) { hSeen_ = static_cast<u16>(h_ / 4); vSeen_ = static_cast<u16>(v_); seenIt_ = true; } return bus_;
        case 0x38: { const u32 o = oamAt_ & 0x3FF; seen_ = oam_[o < 0x200 ? o : 0x200 + (o & 31)]; oamAt_ = (oamAt_ + 1) & 0x3FF; return seen_; }
        case 0x39: { const u8 v = static_cast<u8>(vramSaid_); if (!(r_[0x15] & 0x80)) { vramSaid_ = word; vramAt_ = static_cast<u16>(vramAt_ + STEP[r_[0x15] & 3]); } return seen_ = v; }
        case 0x3A: { const u8 v = static_cast<u8>(vramSaid_ >> 8); if (r_[0x15] & 0x80) { vramSaid_ = word; vramAt_ = static_cast<u16>(vramAt_ + STEP[r_[0x15] & 3]); } return seen_ = v; }
        case 0x3B: { const u16 c = cgram_[cgAt_]; if (cgSecond_) { seen_ = static_cast<u8>((seen_ & 0x80) | c >> 8); cgAt_++; } else seen_ = static_cast<u8>(c); cgSecond_ = !cgSecond_; return seen_; }
        case 0x3C: seen_ = hSecond_ ? static_cast<u8>((seen_ & 0xFE) | hSeen_ >> 8) : static_cast<u8>(hSeen_); hSecond_ = !hSecond_; return seen_;
        case 0x3D: seen_ = vSecond_ ? static_cast<u8>((seen_ & 0xFE) | vSeen_ >> 8) : static_cast<u8>(vSeen_); vSecond_ = !vSecond_; return seen_;
        case 0x3E: return seen_ = static_cast<u8>((tooWide_ ? 0x80 : 0) | (tooMany_ ? 0x40 : 0) | (seen_ & 0x10) | 1);
        case 0x3F: { const u8 v = static_cast<u8>((odd_ ? 0x80 : 0) | (seenIt_ ? 0x40 : 0) | (seen_ & 0x20) | (pal_ ? 0x10 : 0) | 3); hSecond_ = vSecond_ = false; if (port_ & 0x80) seenIt_ = false; return seen_ = v; }
        default: return bus_;
    }
}

void Snes::pictureOut(u32 a, u8 v) {
    r_[a] = v;
    const auto seven = [&] { const u16 w = static_cast<u16>(v << 8 | latch7_); latch7_ = v; return w; };
    const auto thirteen = [](u32 w) { return static_cast<s32>((w & 0x1FFF) ^ 0x1000) - 0x1000; };
    switch (a) {
        case 0x02: oamFrom_ = static_cast<u16>((oamFrom_ & 0x100) | v); oamAt_ = static_cast<u16>(oamFrom_ << 1); break;
        case 0x03: oamFrom_ = static_cast<u16>((oamFrom_ & 0xFF) | (v & 1) << 8); oamAt_ = static_cast<u16>(oamFrom_ << 1); break;
        case 0x04: {
            const u32 o = oamAt_ & 0x3FF;
            if (o >= 0x200) oam_[0x200 + (o & 31)] = v;
            else if (o & 1) { oam_[o - 1] = oamLow_; oam_[o] = v; }
            if (!(o & 1)) oamLow_ = v;
            oamAt_ = (oamAt_ + 1) & 0x3FF;
            break;
        }
        case 0x0D: { const u16 w = seven(); m7h_ = thirteen(w); [[fallthrough]]; }
        case 0x0F: case 0x11: case 0x13: { u16& s = across_[(a - 0x0D) / 2]; s = static_cast<u16>((v << 8 | (latch_ & ~7) | (latch2_ & 7)) & 0x3FF); latch_ = latch2_ = v; break; }
        case 0x0E: { const u16 w = seven(); m7v_ = thirteen(w); [[fallthrough]]; }
        case 0x10: case 0x12: case 0x14: down_[(a - 0x0E) / 2] = static_cast<u16>((v << 8 | latch_) & 0x3FF); latch_ = v; break;
        case 0x16: vramAt_ = static_cast<u16>((vramAt_ & 0xFF00) | v); vramSaid_ = vram_[shuffled(vramAt_, r_[0x15] >> 2 & 3) & 0x7FFF]; break;
        case 0x17: vramAt_ = static_cast<u16>((vramAt_ & 0xFF) | v << 8); vramSaid_ = vram_[shuffled(vramAt_, r_[0x15] >> 2 & 3) & 0x7FFF]; break;
        case 0x18: case 0x19: {
            u16& w = vram_[shuffled(vramAt_, r_[0x15] >> 2 & 3) & 0x7FFF];
            if (r_[0] & 0x80 || blank_ || v_ == 0) w = a & 1 ? static_cast<u16>((w & 0xFF) | v << 8) : static_cast<u16>((w & 0xFF00) | v); // not while it's drawing
            if ((a & 1) == (r_[0x15] >> 7)) vramAt_ = static_cast<u16>(vramAt_ + STEP[r_[0x15] & 3]);
            break;
        }
        case 0x1B: case 0x1C: case 0x1D: case 0x1E: m7_[a - 0x1B] = static_cast<int16_t>(seven()); break;
        case 0x1F: case 0x20: m7_[a - 0x1B] = thirteen(seven()); break;
        case 0x21: cgAt_ = v; cgSecond_ = false; break;
        case 0x22: if (cgSecond_) { cgram_[cgAt_++] = static_cast<u16>((v & 0x7F) << 8 | cgLow_); } else cgLow_ = v; cgSecond_ = !cgSecond_; break;
        case 0x32: for (u32 i = 0; i < 3; i++) if (v >> (5 + i) & 1) fixed_[i] = v & 31; break;
        default: break;
    }
}

// ------------------------------------------------------------------ the picture

static constexpr u16 CLEAR = 0x8000;

// One of the four fields, of 2, 4 or 8 bits a dot. Fine ones are 512 across, and take two tiles for each
void Snes::field(u32 i, u32 bits, u32 y, bool fine, Dots& d) {
    const u32 mode = r_[5] & 7, tiles = (r_[0x0B + i / 2] >> (i & 1) * 4 & 15u) << 12, big = r_[5] >> (4 + i) & 1;
    const u32 blocks = r_[6] >> i & 1 ? (r_[6] >> 4) + 1u : 1;
    if (blocks > 1) y = y - (y - 1) % blocks;
    const bool halves = fine && r_[0x33] & 1;
    if (halves) y = y * 2 + odd_;
    const u32 wide = fine ? 512 : 256, high = 8u << big, broad = fine ? 16 : high, words = bits * 4;
    const u32 base = mode == 0 ? i * 32 : 0;
    const bool direct = bits == 8 && r_[0x30] & 1;
    const bool offsets = mode == 2 || mode == 4 || mode == 6;
    u32 last = ~0u; u16 e = 0; u8 row[16] = {};
    const auto map = [&](u32 field, u32 tx, u32 ty) { const u32 w = r_[7 + field]; return vram_[(((w & 0xFCu) << 8) + (ty & 31) * 32 + (tx & 31) + (tx & 32 && w & 1 ? 0x400 : 0) + (ty & 32 && w & 2 ? (w & 1 ? 0x800 : 0x400) : 0)) & 0x7FFF]; };
    for (u32 x = 0; x < wide; x++) {
        const u32 xx = blocks > 1 ? x - x % (fine ? blocks * 2 : blocks) : x;
        u32 h = across_[i] * (fine ? 2u : 1u) + xx, v = down_[i] + y;
        if (offsets) { // the third field says where each column of this comes from
            const u32 lead = fine ? 16 : 8, column = (xx + (across_[i] * (fine ? 2u : 1u) & (lead - 1))) / lead;
            if (column) {
                const u32 bit = 0x2000u << i, tall3 = r_[5] & 0x40 ? 16 : 8;
                const u32 ox = ((column - 1) * 8 + (across_[2] & 0x3F8)) / tall3;
                const u16 a = map(2, ox, down_[2] / tall3), b = mode == 4 ? 0 : map(2, ox, (down_[2] + 8) / tall3);
                const bool vertical = mode == 4 && a & 0x8000;
                if (a & bit && !vertical) h = (fine ? 2 : 1) * (a & 0x3F8u) + (column * lead) + (h & (lead - 1)) - 0u;
                if (mode == 4 ? a & bit && vertical : b & bit) v = ((mode == 4 ? a : b) & 0x3FFu) + y;
            }
        }
        const u32 tx = h / broad, ty = v / high, key = (tx & 63) | (ty & 63) << 6 | (v % high) << 12 | (h % broad >> 3) << 16;
        if (key != last) {
            last = key;
            e = map(i, tx, ty);
            u32 t = e & 1023, line = v % high, part = h % broad >> 3;
            if (e & 0x8000) line = high - 1 - line;
            if (e & 0x4000 && broad == 16) part ^= 1;
            t = (t + part + (line >> 3) * 16) & 1023;
            const u32 at = tiles + t * words + (line & 7);
            u64 planes = 0;
            for (u32 p = 0; p < bits / 2; p++) planes |= u64(vram_[(at + p * 8) & 0x7FFF]) << (p * 16);
            for (u32 k = 0; k < 8; k++) { u32 c = 0; for (u32 p = 0; p < bits; p++) c |= static_cast<u32>(planes >> (p * 8 + 7 - k) & 1) << p; row[e & 0x4000 ? 7 - k : k] = static_cast<u8>(c); }
        }
        const u32 c = row[h & 7], pal = e >> 10 & 7;
        d.high[x] = e >> 13 & 1;
        if (!c) d.colour[x] = CLEAR;
        else if (direct) d.colour[x] = static_cast<u16>((c & 7) << 2 | (pal & 1) << 1 | (c & 0x38) << 4 | (pal & 2) << 5 | (c & 0xC0) << 7 | (pal & 4) << 10);
        else d.colour[x] = cgram_[(bits == 8 ? c : base + (pal << bits) + c) & 255];
    }
}

void Snes::seventh(u32 y, Dots& d, Dots& second) {
    const u32 how = r_[0x1A], blocks = r_[6] & 1 ? (r_[6] >> 4) + 1u : 1;
    if (blocks > 1) y = y - (y - 1) % blocks;
    if (how & 2) y = 255 - y;
    const auto clip = [](s32 v) { return v & 0x2000 ? v | ~1023 : v & 1023; };
    const s32 a = m7_[0], b = m7_[1], c = m7_[2], dd = m7_[3], cx = m7_[4], cy = m7_[5], hh = clip(m7h_ - cx), vv = clip(m7v_ - cy), yy = static_cast<s32>(y);
    s32 px = ((a * hh) & ~63) + ((b * vv) & ~63) + ((b * yy) & ~63) + (cx << 8), py = ((c * hh) & ~63) + ((dd * vv) & ~63) + ((dd * yy) & ~63) + (cy << 8);
    const bool direct = r_[0x30] & 1, extra = r_[0x33] & 0x40;
    u8 line[256];
    for (u32 i = 0; i < 256; i++) {
        const s32 x = static_cast<s32>(how & 1 ? 255 - i : i), qx = (px + a * x) >> 8, qy = (py + c * x) >> 8;
        const bool out = (qx | qy) & ~1023;
        u32 v = 0;
        if (!out || !(how & 0x80)) { const u32 t = vram_[(static_cast<u32>(qy) >> 3 & 127) * 128 + (static_cast<u32>(qx) >> 3 & 127)] & 0xFF; v = vram_[t * 64 + (static_cast<u32>(qy) & 7) * 8 + (static_cast<u32>(qx) & 7)] >> 8; }
        else if (how & 0x40) v = vram_[(static_cast<u32>(qy) & 7) * 8 + (static_cast<u32>(qx) & 7)] >> 8;
        line[i] = static_cast<u8>(v);
    }
    const u32 second7 = r_[6] & 2 && blocks == 1 ? 1 : blocks;
    (void)second7;
    for (u32 x = 0; x < 256; x++) {
        const u32 v = line[x - x % blocks];
        d.high[x] = 0;
        d.colour[x] = !v ? CLEAR : direct ? static_cast<u16>((v & 7) << 2 | (v & 0x38) << 4 | (v & 0xC0) << 7) : cgram_[v];
        if (extra) { const u32 w = v & 127; second.high[x] = v >> 7 & 1; second.colour[x] = w ? cgram_[w] : CLEAR; }
    }
}

void Snes::sprites(u32 y) {
    std::fill_n(obj_, 256, CLEAR);
    std::memset(objHigh_, 0, sizeof objHigh_);
    static const u8 WIDE[8][2] = {{8, 16}, {8, 32}, {8, 64}, {16, 32}, {16, 64}, {32, 64}, {16, 32}, {16, 32}}, HIGH[8][2] = {{8, 16}, {8, 32}, {8, 64}, {16, 32}, {16, 64}, {32, 64}, {32, 64}, {32, 32}};
    const u32 kind = r_[1] >> 5, base = (r_[1] & 7u) << 13, gap = ((r_[1] >> 3 & 3u) + 1) << 12, first = oamFrom_ & 0x100 || r_[3] & 0x80 ? (r_[3] & 0x80 ? oamAt_ >> 2 & 127 : 0) : 0;
    const u32 at = y - 1; // they're found a line before
    u8 found[32]; u32 n = 0;
    for (u32 k = 0; k < 128; k++) {
        const u32 i = (first + k) & 127, more = oam_[512 + i / 4] >> (i & 3) * 2;
        const int x = static_cast<int>(oam_[i * 4] | (more & 1) << 8) - (more & 1 ? 512 : 0), w = WIDE[kind][more >> 1 & 1];
        u32 h = HIGH[kind][more >> 1 & 1];
        if (r_[0x33] & 2) h /= 2;
        if (((at - oam_[i * 4 + 1]) & 255) >= h || (x <= -w && x != -256)) continue;
        if (n == 32) { tooMany_ = true; break; }
        found[n++] = static_cast<u8>(i);
    }
    // The last found is the first drawn, and those it's no time for are the first of them all
    u32 tiles = 0;
    struct Bit { int x; u16 at; u8 flip, colour, high; } bit[34];
    for (u32 k = n; k-- > 0;) {
        const u32 i = found[k], more = oam_[512 + i / 4] >> (i & 3) * 2;
        const u8* const o = &oam_[i * 4];
        const int x = static_cast<int>(o[0] | (more & 1) << 8) - (more & 1 ? 512 : 0);
        const u32 w = WIDE[kind][more >> 1 & 1], h = HIGH[kind][more >> 1 & 1];
        u32 row = (at - o[1]) & 255;
        if (r_[0x33] & 2) row = row * 2 + odd_;
        if (o[3] & 0x80) row = w == h ? h - 1 - row : row < w ? w - 1 - row : w * 3 - 1 - row; // the tall ones turn over in halves
        const u32 table = base + (o[3] & 1 ? gap : 0);
        for (u32 c = 0; c < w / 8; c++) {
            const int px = x + static_cast<int>(c * 8);
            if (px <= -8 || px > 255) { if (x != -256) continue; }
            if (tiles == 34) { tooWide_ = true; break; }
            const u32 col = o[3] & 0x40 ? w / 8 - 1 - c : c, t = (((o[2] & 0xF0u) + (row >> 3 << 4)) & 0xF0) | ((o[2] + col) & 15);
            bit[tiles++] = {px, static_cast<u16>((table + t * 16 + (row & 7)) & 0x7FFF), static_cast<u8>(o[3] & 0x40), static_cast<u8>(o[3] >> 1 & 7), static_cast<u8>(o[3] >> 4 & 3)};
        }
    }
    for (u32 k = 0; k < tiles; k++) {
        const Bit& b = bit[k];
        const u32 lo = vram_[b.at], hi = vram_[(b.at + 8) & 0x7FFF];
        for (u32 c = 0; c < 8; c++) {
            const int x = b.x + static_cast<int>(c);
            if (x < 0 || x > 255) continue;
            const u32 s = b.flip ? c : 7 - c, v = (lo >> s & 1) | (lo >> (s + 8) & 1) << 1 | (hi >> s & 1) << 2 | (hi >> (s + 8) & 1) << 3;
            if (v) { obj_[x] = cgram_[128 + b.colour * 16 + v]; objHigh_[x] = static_cast<u8>(b.high | (b.colour > 3 ? 4 : 0)); }
        }
    }
}

// Where each thing's kept from showing: the four fields, the sprites, and the sums between colours
void Snes::windows() {
    for (u32 i = 0; i < 6; i++) {
        const u32 how = r_[0x23 + i / 2] >> (i & 1) * 4 & 15, sum = i < 4 ? r_[0x2A] >> i * 2 & 3 : r_[0x2B] >> (i - 4) * 2 & 3;
        const bool one = how & 2, two = how & 8;
        if (!one && !two) { std::memset(hidden_[i], 0, 256); continue; }
        for (u32 x = 0; x < 256; x++) {
            const bool a = (x >= r_[0x26] && x <= r_[0x27]) != ((how & 1) != 0), b = (x >= r_[0x28] && x <= r_[0x29]) != ((how & 4) != 0);
            hidden_[i][x] = one && two ? (sum == 0 ? a || b : sum == 1 ? a && b : sum == 2 ? a != b : a == b) : one ? a : b;
        }
    }
}

void Snes::draw(u32 y) {
    const u32 mode = r_[5] & 7, light = r_[0] & 15;
    const bool fine = mode == 5 || mode == 6, pseudo = r_[0x33] & 8, split = r_[0x33] & 1;
    if (y == 1) finer_ = false;
    const u32 row = (y - 1) * 2 + (split && odd_ ? 1 : 0);
    u16* const o = &fine_[row * 512];
    light_[row] = static_cast<u8>(light);
    if (!split) light_[row + 1] = static_cast<u8>(light);
    if (fine || pseudo) finer_ = true;
    if (r_[0] & 0x80) { std::fill_n(o, 512, u16(0)); if (!split) std::fill_n(o + 512, 512, u16(0)); return; }
    static thread_local Dots d[4];
    static const u8 BITS[8][4] = {{2, 2, 2, 2}, {4, 4, 2, 0}, {4, 4, 0, 0}, {8, 4, 0, 0}, {8, 2, 0, 0}, {4, 2, 0, 0}, {4, 0, 0, 0}, {0, 0, 0, 0}};
    const u8 main = r_[0x2C], sub = r_[0x2D], any = main | sub;
    // How far in front each is: the fields, when they're marked and not, and the four kinds of sprite
    static const u8 FRONT[10][4][2] = {
        {{8, 11}, {7, 10}, {2, 5}, {1, 4}}, {{8, 11}, {7, 10}, {2, 5}, {0, 0}}, {{3, 7}, {1, 5}, {0, 0}, {0, 0}}, {{3, 7}, {1, 5}, {0, 0}, {0, 0}}, {{3, 7}, {1, 5}, {0, 0}, {0, 0}},
        {{3, 7}, {1, 5}, {0, 0}, {0, 0}}, {{3, 7}, {0, 0}, {0, 0}, {0, 0}}, {{3, 3}, {0, 0}, {0, 0}, {0, 0}}, {{8, 11}, {7, 10}, {2, 13}, {0, 0}}, {{3, 3}, {1, 5}, {0, 0}, {0, 0}}};
    static const u8 SPRITE[2][4] = {{3, 6, 9, 12}, {2, 4, 6, 8}};
    const bool extra = mode == 7 && r_[0x33] & 0x40;
    const u32 which = mode == 1 && r_[5] & 8 ? 8 : extra ? 9 : mode;
    u32 there = 0;
    if (mode == 7) { if (any & 3) { seventh(y, d[0], d[1]); there = extra ? 3 : 1; } }
    else for (u32 i = 0; i < 4; i++) if (BITS[mode][i] && any >> i & 1) { field(i, BITS[mode][i], y, fine, d[i]); there |= 1u << i; }
    if (any & 16) sprites(y);
    windows();
    const u8 pick = r_[0x30], sums = r_[0x31];
    const u16 fixed = static_cast<u16>(fixed_[0] | fixed_[1] << 5 | fixed_[2] << 10);
    struct Top { u16 c; u8 who; bool sums; };
    const auto front = [&](u32 x, u32 screen, u32 dot) {
        const u8 on = screen ? sub : main, masked = r_[0x2E + screen];
        Top t = {screen ? fixed : cgram_[0], 5, true};
        u32 best = 0;
        for (u32 i = 0; i < 4; i++) {
            if (!(on & there) || !((on & there) >> i & 1) || (masked >> i & 1 && hidden_[i][x])) continue;
            const u16 c = d[i].colour[dot];
            if (c == CLEAR) continue;
            const u32 z = FRONT[which][i][d[i].high[dot]];
            if (z > best) { best = z; t = {c, static_cast<u8>(i), true}; }
        }
        if (on & 16 && obj_[x] != CLEAR && !(masked & 16 && hidden_[4][x])) { const u32 z = SPRITE[mode > 1][objHigh_[x] & 3]; if (z > best) t = {obj_[x], 4, (objHigh_[x] & 4) != 0}; }
        return t;
    };
    const auto mixed = [&](u32 c, u32 e, bool half) {
        u32 r = 0;
        for (u32 s = 0; s < 15; s += 5) { const int a = c >> s & 31, b = e >> s & 31; int v = sums & 0x80 ? std::max(0, a - b) : a + b; if (half) v >>= 1; r |= static_cast<u32>(std::min(31, v)) << s; }
        return r;
    };
    const auto region = [&](u32 how, bool in) { return how == 3 || (how == 1 && !in) || (how == 2 && in); };
    for (u32 x = 0; x < 256; x++) {
        const bool in = hidden_[5][x];
        const Top m = front(x, 0, fine ? x * 2 + 1 : x);
        const bool needs = pick & 2 || fine || pseudo;
        const Top s = needs ? front(x, 1, fine ? x * 2 : x) : Top{fixed, 5, true};
        const bool black = region(pick >> 6, in), plain = region(pick >> 4 & 3, in) || !(sums >> m.who & 1) || !m.sums;
        u32 c = black ? 0 : m.c;
        if (!plain) { const bool other = pick & 2 && s.who != 5; c = mixed(c, other ? s.c : fixed, sums & 0x40 && !black && (other || !(pick & 2))); }
        o[x * 2 + 1] = static_cast<u16>(c);
        if (fine || pseudo) {
            // The dots between, from the other screen
            u32 e = black ? 0 : s.who == 5 ? (pick & 2 ? cgram_[0] : s.c) : s.c;
            if (s.who == 5) e = black ? 0 : fixed;
            if (!plain) e = mixed(e, pick & 2 ? m.c : fixed, sums & 0x40 && !black);
            o[x * 2] = static_cast<u16>(e);
        } else o[x * 2] = o[x * 2 + 1];
    }
    if (!split) std::copy_n(o, 512, o + 512);
}

// ------------------------------------------------------------------ what's kept

std::vector<u8> Snes::memory() const { return used_ && keeps_ ? std::vector<u8>(kept_, kept_ + keeps_) : std::vector<u8>(); }
void Snes::setMemory(const std::vector<u8>& d) { std::copy_n(d.begin(), std::min(d.size(), sizeof kept_), kept_); used_ = !d.empty(); }

template <class S> void Snes::state(S& s) {
    cpu_.state(s); apu_.state(s);
    s(fast_); s.block(work_, sizeof work_); s.block(kept_, sizeof kept_); s(used_); s(bus_); s(seen_); s(now_); s(frames_); s(h_); s(v_); s(alarm_); s(owed_); s(part_); s(odd_);
    s(nmi_); s(port_); s(mulA_); s(strobe_); s(divA_); s(quotient_); s(product_); s(hTime_); s(vTime_); s(nmiFlag_); s(irqFlag_); s(blank_); s(auto_); s(pad_); s(shift_);
    for (Channel& c : ch_) { s(c.how); s(c.to); s(c.bank); s(c.bank2); s(c.left); s(c.more); s(c.from); s(c.count); s(c.table); s(c.on); s(c.moves); }
    s(lineWise_); s(workAt_);
    s.block(reinterpret_cast<u8*>(vram_), sizeof vram_); s(cgram_); s(oam_); s(r_); s(across_); s(down_); s(latch_); s(latch2_); s(latch7_); s(m7_); s(m7h_); s(m7v_);
    s(vramAt_); s(vramSaid_); s(oamAt_); s(oamFrom_); s(oamLow_); s(cgAt_); s(cgLow_); s(cgSecond_); s(fixed_); s(hSeen_); s(vSeen_); s(hSecond_); s(vSecond_); s(seenIt_);
    s(tooMany_); s(tooWide_); s(over_); s(finer_); s(wasFine_);
    s(width_); s(height_); s(light_);
}
// The picture's kept as its odd dots and lines, and how the others differ from them: in most games they don't
static constexpr u32 QUARTER = 256 * 239;
void Snes::save(StateWriter& s) {
    state(s);
    std::vector<u16> p(QUARTER * 4);
    for (u32 y = 0, at = 0; y < 478; y += 2) for (u32 x = 0; x < 512; x += 2, at++) {
        const u16* const f = &fine_[y * 512 + x];
        p[at] = f[0]; p[QUARTER + at] = f[0] ^ f[1]; p[QUARTER * 2 + at] = f[0] ^ f[512]; p[QUARTER * 3 + at] = f[0] ^ f[513];
    }
    s.block(reinterpret_cast<u8*>(p.data()), p.size() * 2);
}
void Snes::load(StateReader& s) {
    const int w = width_, t = height_;
    state(s);
    std::vector<u16> p(QUARTER * 4);
    s.block(reinterpret_cast<u8*>(p.data()), p.size() * 2);
    for (u32 y = 0, at = 0; y < 478; y += 2) for (u32 x = 0; x < 512; x += 2, at++) {
        u16* const f = &fine_[y * 512 + x];
        f[0] = p[at] & 0x7FFF; f[1] = (p[at] ^ p[QUARTER + at]) & 0x7FFF; f[512] = (p[at] ^ p[QUARTER * 2 + at]) & 0x7FFF; f[513] = (p[at] ^ p[QUARTER * 3 + at]) & 0x7FFF;
    }
    for (u8& l : light_) l &= 15;
    const bool good = (width_ == 256 && (height_ == 224 || height_ == 239)) || (width_ == 512 && (height_ == 448 || height_ == 478));
    if (!s.must(good)) { width_ = w; height_ = t; }
    if (width_ != w || height_ != t) frame_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_), 0);
    workAt_ &= 0x1FFFF;
    for (u8& f : fixed_) f &= 31;
    for (u16& c : cgram_) c &= 0x7FFF;
    for (s32* m : {&m7_[0], &m7_[1], &m7_[2], &m7_[3]}) *m = static_cast<int16_t>(*m);
    for (s32* m : {&m7_[4], &m7_[5], &m7h_, &m7v_}) *m = std::min(4095, std::max(-4096, *m));
    s.must(part_ < 4 && v_ < lines() && h_ < LINE + 2000 && now_ < u64(1) << 48 && frames_ < u64(1) << 40 && owed_ < 1u << 26 && shift_[0] <= 16 && shift_[1] <= 16);
    s.must(now_ >= frames_ * clock() / 60 && now_ < frames_ * clock() / 60 + (1u << 26));
    if (alarm_ != ~0u && alarm_ > LINE) alarm_ = ~0u;
    part_ &= 3;
    plan();
}

} // namespace gpem
