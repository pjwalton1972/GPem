// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// S3C2400 register layout and the GP32's pin wiring were checked against MAME's
// gp32.cpp (BSD-3-Clause, Tim Schuerewegen), reimplemented here.
#include "gp32.h"
#include "state.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace gpem {

static inline u32 bits(u32 v, int hi, int lo) { return v >> lo & ((2u << (hi - lo)) - 1); }

Gp32::Gp32()
    : cpu_(*this, Arm9::Model::ARM920T), rom_(0x80000, 0xFF), ram_(0x800000), eeprom_(0x2000, 0xFF),
      frame_(WIDTH * HEIGHT) {
    useOwnFirmware();
    setTime(2004, 1, 1, 12, 0, 0);
    reset();
}

bool Gp32::loadFirmware(const std::vector<u8>& rom) {
    if (rom.size() != rom_.size()) return false;
    rom_ = rom;
    cpu_.flushTlb();
    cpu_.forgetCode();
    return true;
}

void Gp32::useOwnFirmware() {
    static const u8 image[] = {
#include "firmware_image.inc"
    };
    std::fill(rom_.begin(), rom_.end(), 0xFF);
    std::memcpy(rom_.data(), image, sizeof image);
    cpu_.flushTlb();
    cpu_.forgetCode();
}

void Gp32::reset() {
    std::fill(ram_.begin(), ram_.end(), 0);
    io_.assign(32 << 14, 0);
    known_.assign(32 << 14, false);
    io(0x14400008) = 0xFFFFFFFF;                // INTMSK: everything masked
    io(0x14800004) = 0x5C080;                   // MPLLCON
    srcpnd_ = intpnd_ = 0;
    for (Timer& t : timer_) t = Timer();
    for (Serial& p : serial_) p = Serial();
    restarts_++;
    tick_ = Timer();
    iisNext_ = iicNext_ = vsyncNext_ = NEVER;
    cle_ = ale_ = false;
    nwe_ = nre_ = nce_ = true;
    cpu_.reset();
    clockChanged();
    sliceCycles_ = 0;
    psPerCycle_ = 0;
    updateIrq();
}

// ---------------------------------------------------------------- save states

static u64 hash(const u8* p, size_t n) {
    u64 h = 0xCBF29CE484222325u;
    for (; n >= 8; p += 8, n -= 8) { u64 w; std::memcpy(&w, p, 8); h = (h ^ w) * 0x100000001B3u; h ^= h >> 29; }
    while (n--) h = (h ^ *p++) * 0x100000001B3u;
    return h;
}

u64 Gp32::firmwareId() const { return hash(rom_.data(), rom_.size()); }

template <class S> void Gp32::state(S& s, int version) {
    cpu_.state(s);
    card_.state(s);
    s.block(ram_.data(), ram_.size());
    s.block(eeprom_.data(), eeprom_.size());
    s.block(reinterpret_cast<u8*>(io_.data()), io_.size() * sizeof(u32));
    s.block(reinterpret_cast<u8*>(frame_.data()), frame_.size() * sizeof(u32));
    s(palette_); s(time_); s(frameEnd_); s(sliceCycles_); s(psPerCycle_); s(pollUntil_);
    s(srcpnd_); s(intpnd_); s(iisNext_); s(iisPeriod_); s(iicNext_); s(vsyncNext_); s(lcdStart_); s(lineTime_);
    for (Timer* t : {&timer_[0], &timer_[1], &timer_[2], &timer_[3], &timer_[4], &tick_}) { s(t->on); s(t->next); s(t->period); }
    s(lcdLines_); s(dotSync_); s(dotBack_); s(dotActive_); s(dots_); s(iisHalf_); s(left_); s(right_); s(audioPhase_);
    s(iicIndex_); s(iicAddress_); s(cle_); s(ale_); s(nwe_); s(nre_); s(nce_); s(cardData_); s(clockOffset_);
    if (version < 3) { for (Serial& p : serial_) p = {}; return; }
    for (Serial& p : serial_) {
        s.list(p.waiting); s.list(p.in); s.list(p.out); s(p.inNext); s(p.outNext); s(p.idle); s(p.overrun);
        if constexpr (std::is_same_v<S, StateReader>) { p.sent.clear(); s.must(p.in.size() <= 16 && p.out.size() <= 17 && p.waiting.size() <= 1u << 20); }
    }
}

// Header: name, version, firmware, check on everything after the header.
static const char STATE_NAME[8] = {'G', 'P', 'e', 'm', 'S', 't', 'a', '3'};
static constexpr size_t STATE_HEADER = 24;

std::vector<u8> Gp32::saveState() {
    StateWriter w;
    w.out.reserve(26 << 20);
    w(STATE_NAME);
    w(firmwareId());
    w(u64(0));
    state(w);
    cpu_.cacheState(w);
    const u64 check = hash(w.out.data() + STATE_HEADER, w.out.size() - STATE_HEADER);
    std::memcpy(&w.out[16], &check, 8);
    return std::move(w.out);
}

Gp32::Load Gp32::loadState(const std::vector<u8>& d) {
    if (d.size() < STATE_HEADER || std::memcmp(d.data(), STATE_NAME, 7) || d[7] < '1' || d[7] > '3') return Load::Bad;
    u64 firmware, check;
    std::memcpy(&firmware, &d[8], 8);
    std::memcpy(&check, &d[16], 8);
    if (check != hash(d.data() + STATE_HEADER, d.size() - STATE_HEADER)) return Load::Bad;
    if (firmware != firmwareId()) return Load::OtherFirmware;
    const std::vector<u8> before = saveState();
    StateReader r(d.data() + STATE_HEADER, d.size() - STATE_HEADER);
    state(r, d[7] - '0');
    if (d[7] >= '2') { cpu_.cacheState(r); cpu_.checkCaches(); }
    else cpu_.forgetCaches(); // version 1 had none
    const bool good = r.finished();
    if (!good) { StateReader back(before.data() + STATE_HEADER, before.size() - STATE_HEADER); state(back); cpu_.cacheState(back); }
    clockChanged();
    cpu_.stateLoaded();
    cpu_.forgetCode();
    card_.stateLoaded();
    audio_.clear();
    restarts_++;
    return good ? Load::Done : Load::Bad;
}

// ---------------------------------------------------------------- time

u32 Gp32::fclk() const {
    const u32 pll = ioPeek(0x14800004);
    const u64 f = 12000000ull * (bits(pll, 19, 12) + 8) / ((bits(pll, 9, 4) + 2) << bits(pll, 1, 0));
    return static_cast<u32>(std::max<u64>(f, 1000000));
}

Gp32::Time Gp32::now() const { return time_ + (cpu_.cycles() - sliceCycles_) * psPerCycle_; }

void Gp32::clockChanged() { cpu_.setBusRatio(ioPeek(0x14800014) & 2 ? 2 : 1); }

void Gp32::runUntil(Time end) {
    while (time_ < end) {
        Time next = std::min({end, tick_.next, iisNext_, iicNext_, vsyncNext_});
        for (const Timer& t : timer_) next = std::min(next, t.next);
        for (const Serial& p : serial_) next = std::min({next, p.inNext, p.outNext, p.idle});
        if (next > time_) {
            psPerCycle_ = static_cast<Time>(double(SECOND) / fclk());
            sliceCycles_ = cpu_.cycles();
            cpu_.run((next - time_) / psPerCycle_ + 1);
            time_ = now();
            sliceCycles_ = cpu_.cycles();
        }
        processEvents();
    }
}

void Gp32::runFrame() {
    frameEnd_ += SECOND / 60;
    const size_t before = audio_.size();
    runUntil(frameEnd_);
    // Keep the stream continuous while the sound hardware is switched off.
    while (iisNext_ == NEVER && audio_.size() < before + AUDIO_RATE / 60 * 2) audio_.insert(audio_.end(), {0, 0});
}

void Gp32::processEvents() {
    for (int i = 0; i < 5; i++) if (timer_[i].next <= time_) timerExpired(i);
    if (tick_.next <= time_) { tick_.next += tick_.period; request(INT_TICK); }
    while (iisNext_ <= time_) { iisNext_ += iisPeriod_; iisTick(); }
    if (iicNext_ <= time_) { iicNext_ = NEVER; iicTransfer(); }
    for (int i = 0; i < 2; i++) serialEvents(i);
    if (vsyncNext_ <= time_) { render(); vsyncNext_ += lineTime_ * lcdLines_; }
}

void Gp32::setTime(int y, int mo, int d, int h, int mi, int s) {
    // Days since 1970-01-01 (Howard Hinnant's civil-date formula).
    y -= mo <= 2;
    const int era = y / 400, yoe = y - era * 400;
    const int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const s64 days = s64(era) * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    clockOffset_ = days * 86400 + h * 3600 + mi * 60 + s - s64(time_ / SECOND);
}

// ---------------------------------------------------------------- the serial ports

u32 Gp32::baud(int port) const {
    const u32 base = 0x15000000 + static_cast<u32>(port) * 0x4000;
    if (!(ioPeek(base + 4) & 15)) return 0;
    return pclk() / 16 / ((ioPeek(base + 0x28) & 0xFFFF) + 1);
}

Gp32::Time Gp32::byteTime(int port) const {
    const u32 base = 0x15000000 + static_cast<u32>(port) * 0x4000, line = ioPeek(base);
    const u32 halves = 2 + 2 * (5 + (line & 3)) + (line >> 5 & 1 ? 2 : 0) + (line >> 2 & 1 ? 4 : 2); // start, data, parity, stop
    return std::max<Time>(SECOND / 1000 / pclk() * 1000 * 16 * ((ioPeek(base + 0x28) & 0xFFFF) + 1) * halves / 2, SECOND / 1000000);
}

void Gp32::received(int port, const std::vector<u8>& bytes) {
    Serial& p = serial_[port];
    if (bytes.empty() || p.waiting.size() > 1u << 16) return;
    p.waiting.insert(p.waiting.end(), bytes.begin(), bytes.end());
    if (p.inNext == NEVER) p.inNext = time_ + byteTime(port);
}

u32 Gp32::serialRead(int port, u32 r) {
    Serial& p = serial_[port];
    const u32 base = 0x15000000 + static_cast<u32>(port) * 0x4000;
    switch (r) {
        case 0x10: return (p.in.empty() ? 0 : 1) | (p.out.size() < ((ioPeek(base + 8) & 1) ? 16u : 2u) ? 2 : 0) | (p.out.empty() ? 4 : 0);
        case 0x14: { const u32 v = p.overrun; p.overrun = false; return v; }
        case 0x18: return static_cast<u32>(std::min<size_t>(p.in.size(), 15) | std::min<size_t>(p.out.empty() ? 0 : p.out.size() - 1, 15) << 4 | (p.in.size() >= 16) << 8 | (p.out.size() >= 17) << 9);
        case 0x1C: return 1; // clear to send
        case 0x24: { if (p.in.empty()) return 0; const u8 b = p.in.front(); p.in.erase(p.in.begin()); return b; }
        default: return ioPeek(base + r);
    }
}

void Gp32::serialWrite(int port, u32 r, u32 v) {
    Serial& p = serial_[port];
    const u32 base = 0x15000000 + static_cast<u32>(port) * 0x4000;
    switch (r) {
        case 0x08:
            if (v & 2) { p.in.clear(); p.idle = NEVER; }
            if (v & 4) { p.out.clear(); p.outNext = NEVER; }
            io(base + r) = v & ~6u;
            break;
        case 0x20:
            trace += static_cast<char>(v);
            if (p.out.size() >= 17) return; // full: it's lost
            p.out.push_back(static_cast<u8>(v));
            if (p.outNext == NEVER) { p.outNext = now() + byteTime(port); reschedule(); }
            break;
        default: io(base + r) = v; break;
    }
}

void Gp32::serialEvents(int port) {
    Serial& p = serial_[port];
    const u32 base = 0x15000000 + static_cast<u32>(port) * 0x4000, con = ioPeek(base + 4), fifo = ioPeek(base + 8);
    if (p.outNext <= time_) {
        p.sent.push_back(p.out.front());
        if (p.sent.size() > 1u << 16) p.sent.clear(); // nobody's taking it
        p.out.erase(p.out.begin());
        p.outNext = p.out.empty() ? NEVER : p.outNext + byteTime(port);
        if ((con >> 2 & 3) == 1 && p.out.size() <= (fifo & 1 ? (fifo >> 6 & 3) * 4 : 0)) request(INT_UTXD0 + port);
    }
    if (p.inNext <= time_) {
        const u8 b = p.waiting.front();
        p.waiting.erase(p.waiting.begin());
        p.inNext = p.waiting.empty() ? NEVER : p.inNext + byteTime(port);
        if (!(con & 3)) return; // it isn't listening
        const size_t room = fifo & 1 ? 16 : 1;
        if (p.in.size() >= room) { p.overrun = true; if (con & 0x40) request(INT_UERR); }
        else p.in.push_back(b);
        if ((con & 3) == 1) {
            if (!(fifo & 1) || p.in.size() >= ((fifo >> 4 & 3) + 1) * 4) { request(INT_URXD0 + port); p.idle = NEVER; }
            else if (con & 0x80) p.idle = time_ + byteTime(port) * 3;
        }
    }
    if (p.idle <= time_) { p.idle = NEVER; if (!p.in.empty()) request(INT_URXD0 + port); }
}

// ---------------------------------------------------------------- memory map

// Bus clocks, from the settings GamePark's firmware gives the memory controller: 16-bit
// SDRAM needing 2 clocks each to close a row, open one and answer; 16-bit flash with 6 or so
// a halfword. The registers are on a bus at half the speed.
Bus::Timing Gp32::timing(u32 pa) {
    pa &= 0x1FFFFFFF;
    if (pa >> 25 == 0x0C >> 1) return {static_cast<int>(pa >> 10 & 0x1FFF), 8, 2, 3, 22};
    if (pa < 0x80000) return {static_cast<int>(0x2000 + (pa >> 10)), 12, 12, 12, 96};
    return {-1, 5, 5, 4, 1};
}

// Only 29 address lines leave the CPU, so everything repeats above 0x20000000.
u8* Gp32::hostPage(u32 pa, bool forWrite) {
    pa &= 0x1FFFFFFF;
    if (pa >> 25 == 0x0C >> 1) return &ram_[pa & 0x7FFC00];
    if (pa < 0x80000 && !forWrite) return &rom_[pa & ~0x3FFu];
    return nullptr;
}

u32 Gp32::read(u32 pa, int bytes) {
    pa &= 0x1FFFFFFF;
    u32 v = 0;
    if (pa >> 25 == 0x0C >> 1) std::memcpy(&v, &ram_[pa & 0x7FFFFF], bytes);
    else if (pa < 0x80000) std::memcpy(&v, &rom_[pa], bytes);
    else if (pa >> 25 == 0x14 >> 1) {
        v = readIo(pa & ~3u) >> (pa & 3) * 8;
        if (bytes < 4) v &= (1u << bytes * 8) - 1;
    }
    return v;
}

void Gp32::write(u32 pa, u32 v, int bytes) {
    pa &= 0x1FFFFFFF;
    if (pa >> 25 == 0x0C >> 1) { std::memcpy(&ram_[pa & 0x7FFFFF], &v, bytes); watch_.changed(pa & 0x7FFFFF, static_cast<size_t>(bytes)); }
    else if (pa >> 25 == 0x14 >> 1) writeIo(pa, v, bytes);
}

// Registers that change with time alone, not at one of our events, lower pollUntil_ when read.
u64 Gp32::idleLimit() {
    const Time until = pollUntil_, t = now();
    pollUntil_ = NEVER;
    if (until == NEVER) return ~u64(0);
    return until > t ? (until - t) / psPerCycle_ : 0;
}

static u32 bcd(u32 v) { return v / 10 << 4 | v % 10; }

u32 Gp32::readIo(u32 a) {
    if (a == 0x14A00010) {
        Time changes = 0;
        lcdDotPhase(changes);
        pollUntil_ = std::min(pollUntil_, changes);
    } else if (a == 0x14A00000) { // good until the next line starts
        if (vsyncNext_ != NEVER && lineTime_) {
            const Time left = (vsyncNext_ + lineTime_ - now() % lineTime_) % lineTime_;
            pollUntil_ = std::min(pollUntil_, now() + left);
        }
    } else if ((a >= 0x1510000C && a < 0x15100044) || a >> 12 == 0x15700) { // timer counts, clock
        pollUntil_ = 0;
    }
    switch (a) {
        case 0x14400000: return srcpnd_;
        case 0x14400010: return intpnd_;
        case 0x14400014: { u32 n = 0; while (n < 31 && !(intpnd_ >> n & 1)) n++; return intpnd_ ? n : 0; }
        case 0x14A00000: { // LCDCON1: LINECNT counts down through the visible lines
            const u32 lineval = bits(ioPeek(0x14A00004), 23, 14), line = lcdLine();
            return (ioPeek(a) & 0x3FFFF) | (line <= lineval ? lineval - line : 0) << 18;
        }
        case 0x14A00010: { // LCDCON5: VSTATUS and HSTATUS (sync, back porch, active, front porch)
            const u32 c2 = ioPeek(0x14A00004), active = bits(c2, 23, 14) + 1, line = lcdLine();
            const u32 vs = line < active ? 2 : line < active + bits(c2, 13, 6) + 1 ? 3
                         : line < active + bits(c2, 13, 6) + bits(c2, 5, 0) + 2 ? 0 : 1;
            Time changes = 0;
            return (ioPeek(a) & 0x1FFFF) | lcdDotPhase(changes) << 17 | vs << 19;
        }
        case 0x15400004: return ioPeek(a) & ~0xFu;              // IICSTAT: acknowledged, no errors
        case 0x15508000: return ioPeek(a) | 0x80;               // IISCON: transmit FIFO ready
        case 0x1560000C: return (ioPeek(a) & ~0xFFFFu) | cardData_ | (~buttons_ & 0xFF) << 8;
        case 0x15600024: // PDDAT: ready, nRE, nCE, not write protected
            return (ioPeek(a) & ~0x3C0u) | 0x240 | (nre_ ? 0x100 : 0) | (nce_ ? 0x80 : 0);
        case 0x15600030: // PEDAT: START/SELECT, CLE, ALE, nWE, card missing
            return (ioPeek(a) & ~0xFCu) | (~buttons_ >> 8 & 3) << 6 | (cle_ ? 0x20 : 0) | (ale_ ? 0x10 : 0) |
                   (nwe_ ? 8 : 0) | (card_.present() ? 0 : 4);
        case 0x15800000: return ioPeek(a) | 0x8000; // ADCCON: conversion finished
        case 0x15800004: return 0x3FF;              // ADCDAT: battery full
        default: break;
    }
    if (a >= 0x14A00400 && a < 0x14A00800) return palette_[a >> 2 & 0xFF];
    if (a >= 0x14600000 && a < 0x14600080) return ioPeek(a);
    if ((a & ~0x403Cu) == 0x15000000) return serialRead(a >> 14 & 1, a & 0x3C);
    if (a >= 0x15700070 && a <= 0x15700088) {
        const s64 t = clockOffset_ + s64(now() / SECOND), days = t / 86400, sec = t % 86400;
        const s64 z = days + 719468, era = z / 146097, doe = z - era * 146097;
        const s64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        const s64 mp = (5 * doy + 2) / 153, mon = mp < 10 ? mp + 3 : mp - 9, year = yoe + era * 400 + (mon <= 2);
        const u32 f[7] = {u32(sec % 60), u32(sec / 60 % 60), u32(sec / 3600), u32((days + 4) % 7 + 1),
                          u32(doy - (153 * mp + 2) / 5 + 1), u32(mon), u32(year % 100)};
        return bcd(f[(a - 0x15700070) / 4]);
    }
    if (a >= 0x15100000 && a < 0x15100044) {
        const u32 r = (a - 0x1510000C) / 4;
        const int n = a >= 0x1510003C ? 4 : int(r / 3);
        if (a >= 0x1510000C && (a == 0x15100040 || (n < 4 && r % 3 == 2))) { // TCNTOn
            const Timer& t = timer_[n];
            if (!t.on || !t.period) return 0;
            const u32 count = ioPeek(n == 4 ? 0x1510003C : 0x1510000C + n * 12) & 0xFFFF;
            const Time left = t.next > now() ? t.next - now() : 0;
            return static_cast<u32>(double(left) / double(t.period) * count);
        }
    }
    if (!known_[ioIndex(a)]) {
        known_[ioIndex(a)] = true;
        char s[64];
        std::snprintf(s, sizeof s, "read  %08x pc %08x\n", a, cpu_.reg(15));
        trace += s;
    }
    return ioPeek(a);
}

void Gp32::writeIo(u32 pa, u32 v, int bytes) {
    const u32 a = pa & ~3u;
    if (a == 0x15508010) { // IISFIF
        for (int i = 0; i < (bytes == 4 ? 2 : 1); i++, v >>= 16) (iisHalf_++ & 1 ? right_ : left_) = static_cast<int16_t>(v);
        return;
    }
    if ((a & ~0x403Cu) == 0x15000000) { serialWrite(a >> 14 & 1, a & 0x3C, bytes == 4 ? v : v & ((1u << bytes * 8) - 1)); return; }
    const u32 old = ioPeek(a);
    if (bytes < 4) {
        const u32 sh = (pa & 3) * 8, mask = ((1u << bytes * 8) - 1) << sh;
        v = (a == 0x14400000 || a == 0x14400010 ? 0 : old & ~mask) | (v << sh & mask);
    }
    switch (a) { // write-one-to-clear
        case 0x14400000: srcpnd_ &= ~v; updateIrq(); return;
        case 0x14400010: intpnd_ &= ~v; updateIrq(); return;
        default: break;
    }
    if (a >= 0x14A00400 && a < 0x14A00800) { palette_[a >> 2 & 0xFF] = v; return; }
    io(a) = v;
    known_[ioIndex(a)] = true;
    switch (a) {
        case 0x14400004: case 0x14400008: updateIrq(); break;
        case 0x14800004: case 0x14800014: clockChanged(); iisUpdate(); lcdUpdate(); reschedule(); break;
        case 0x14A00000: case 0x14A00004: case 0x14A00008: case 0x14A0000C:
            if ((a == 0x14A00000 ? (old ^ v) & 0x3FFFF : old ^ v)) { lcdUpdate(); reschedule(); }
            break;
        case 0x15100008: writeTcon(old, v); reschedule(); break;
        case 0x15400000: // IICCON: clearing the pending bit continues the transfer
            if (!(v & 0x10) && (ioPeek(0x15400004) & 0x20)) { iicNext_ = now() + SECOND / 20000; reschedule(); }
            break;
        case 0x15400004:
            if (v & 0x20) { iicIndex_ = 0; iicNext_ = now() + SECOND / 20000; } else iicNext_ = NEVER;
            reschedule();
            break;
        case 0x15508000: case 0x15508004: case 0x15508008: if (old != v) { iisUpdate(); reschedule(); } break;
        case 0x15600024: case 0x15600030: cardPins(); break;
        case 0x15700044: // TICNT
            tick_.on = v & 0x80;
            tick_.period = SECOND / 128 * ((v & 0x7F) + 1);
            tick_.next = tick_.on ? now() + tick_.period : NEVER;
            reschedule();
            break;
        default: break;
    }
    if (a >= 0x14600000 && a < 0x14600080 && (a & 0x1F) == 0x18) { // DMASKTRIG
        const int ch = a >> 5 & 3;
        if (v & 4) { io(a) = v & ~6u; return; }
        if ((v & 2) && !(old & 2)) dmaLoad(ch);
        if ((v & 3) == 3 && !(ioPeek(a - 0x10) & 1 << 23)) dmaTransfer(ch, true);
        io(a) &= ~1u;
    }
}

// ---------------------------------------------------------------- interrupts, timers

void Gp32::updateIrq() {
    const u32 mod = ioPeek(0x14400004), live = srcpnd_ & ~ioPeek(0x14400008);
    if (!intpnd_ && (live & ~mod)) { const u32 l = live & ~mod; intpnd_ = l & (0 - l); }
    cpu_.setIrq(intpnd_ != 0);
    cpu_.setFiq((live & mod) != 0);
}

Gp32::Time Gp32::timerPeriod(int n) const {
    const u32 cfg0 = ioPeek(0x15100000), mux = ioPeek(0x15100004) >> (n * 4) & 15;
    const u32 prescale = (n < 2 ? cfg0 : cfg0 >> 8) & 0xFF;
    const u32 count = ioPeek(n == 4 ? 0x1510003C : 0x1510000C + n * 12) & 0xFFFF;
    const double hz = double(pclk()) / (prescale + 1) / (2 << std::min(mux, 3u));
    return static_cast<Time>(double(SECOND) / hz * (count + 1));
}

void Gp32::writeTcon(u32 old, u32 v) {
    static const int shift[5] = {0, 8, 12, 16, 20};
    for (int i = 0; i < 5; i++) {
        const bool on = v >> shift[i] & 1;
        if (on && !(old >> shift[i] & 1)) {
            timer_[i].period = timerPeriod(i);
            timer_[i].next = now() + timer_[i].period;
        } else if (!on) {
            timer_[i].next = NEVER;
        }
        timer_[i].on = on;
    }
}

void Gp32::timerExpired(int n) {
    static const int reload[5] = {3, 11, 15, 19, 22}, start[5] = {0, 8, 12, 16, 20};
    if (ioPeek(0x15100008) >> reload[n] & 1) {
        timer_[n].period = timerPeriod(n);
        timer_[n].next += timer_[n].period;
    } else {
        timer_[n].on = false;
        timer_[n].next = NEVER;
        io(0x15100008) &= ~(1u << start[n]);
    }
    if (bits(ioPeek(0x15100004), 23, 20) == u32(n + 1)) {
        for (int ch : {0, 2, 3}) {
            const u32 con = ioPeek(0x14600008 + ch * 32);
            if ((ioPeek(0x14600018 + ch * 32) & 2) && (con & 1 << 23) && bits(con, 25, 24) == 3) dmaTransfer(ch, con & 1 << 26);
        }
    } else {
        request(INT_TIMER0 + n);
    }
}

// ---------------------------------------------------------------- DMA, audio

void Gp32::dmaLoad(int ch) {
    const u32 b = 0x14600000 + ch * 32;
    io(b + 0x0C) = ioPeek(b + 8) & 0xFFFFF;
    io(b + 0x10) = ioPeek(b) & 0x1FFFFFFF;
    io(b + 0x14) = ioPeek(b + 4) & 0x1FFFFFFF;
}

void Gp32::dmaTransfer(int ch, bool all) {
    const u32 b = 0x14600000 + ch * 32, con = ioPeek(b + 8);
    const int size = 1 << std::min(bits(con, 21, 20), 2u), units = con & 1 << 27 ? 4 : 1;
    const u32 srcStep = ioPeek(b) & 1 << 29 ? 0 : size, dstStep = ioPeek(b + 4) & 1 << 29 ? 0 : size;
    u32 tc = ioPeek(b + 0x0C) & 0xFFFFF, src = ioPeek(b + 0x10), dst = ioPeek(b + 0x14);
    while (tc) {
        for (int i = 0; i < units; i++) { write(dst, read(src, size), size); src += srcStep; dst += dstStep; }
        tc--;
        if (!all) break;
    }
    io(b + 0x0C) = tc;
    io(b + 0x10) = src;
    io(b + 0x14) = dst;
    if (tc) return;
    if (con & 1 << 22) io(b + 0x18) &= ~2u; else dmaLoad(ch); // bit 22 set = don't reload
    if (con & 1 << 28) request(INT_DMA0 + ch);
}

void Gp32::iisUpdate() {
    if (!(ioPeek(0x15508000) & 1)) { iisNext_ = NEVER; return; }
    const u32 divide = (bits(ioPeek(0x15508008), 9, 5) + 1) * (ioPeek(0x15508004) & 4 ? 384 : 256);
    iisPeriod_ = SECOND * divide / pclk(); // one stereo frame
    iisPeriod_ = std::max<Time>(iisPeriod_, SECOND / 200000);
    if (iisNext_ == NEVER) { iisNext_ = now() + iisPeriod_; iisHalf_ = 0; }
}

void Gp32::iisTick() {
    const u32 con = ioPeek(0x14600048);
    if ((con & 1 << 23) && bits(con, 25, 24) == 0) {
        // Fetch one stereo frame: two halfwords or one word.
        for (int got = 0; got < 4 && (ioPeek(0x14600058) & 2);) {
            dmaTransfer(2, false);
            got += (1 << std::min(bits(con, 21, 20), 2u)) * (con & 1 << 27 ? 4 : 1);
        }
    }
    audioPhase_ += iisPeriod_;
    while (audioPhase_ >= SECOND / AUDIO_RATE) {
        audioPhase_ -= SECOND / AUDIO_RATE;
        audio_.push_back(left_);
        audio_.push_back(right_);
    }
}

// ---------------------------------------------------------------- EEPROM on the IIC bus

void Gp32::iicTransfer() {
    u32& data = io(0x1540000C);
    const u32 mode = ioPeek(0x15400004) >> 6 & 3;
    if (mode == 3) { // transmit: device, address high, address low, data...
        const u32 v = data & 0xFF;
        if (iicIndex_ == 1) iicAddress_ = v << 8;
        else if (iicIndex_ == 2) iicAddress_ |= v;
        else if (iicIndex_ > 2) eeprom_[iicAddress_++ & 0x1FFF] = static_cast<u8>(v);
        iicIndex_++;
    } else if (mode == 2) {
        if (iicIndex_++ > 0) data = eeprom_[iicAddress_++ & 0x1FFF];
    }
    io(0x15400000) |= 0x10;
    if (ioPeek(0x15400000) & 0x20) request(INT_IIC);
}

// ---------------------------------------------------------------- SmartMedia pins

void Gp32::cardPins() {
    const u32 d = ioPeek(0x15600024), e = ioPeek(0x15600030);
    const bool nre = d & 0x100, nce = d & 0x80, nwe = e & 8;
    cle_ = e & 0x20;
    ale_ = e & 0x10;
    if (!nce) {
        if (nwe && !nwe_) { // latched on the rising edge
            const u8 v = static_cast<u8>(ioPeek(0x1560000C));
            if (cle_) card_.command(v); else if (ale_) card_.address(v); else card_.write(v);
        }
        if (!nre && nre_) cardData_ = card_.read();
    }
    nre_ = nre;
    nce_ = nce;
    nwe_ = nwe;
}

// ---------------------------------------------------------------- LCD

void Gp32::lcdUpdate() {
    const u32 c1 = ioPeek(0x14A00000), c2 = ioPeek(0x14A00004), c3 = ioPeek(0x14A00008), c4 = ioPeek(0x14A0000C);
    if (!(c1 & 1)) { vsyncNext_ = NEVER; return; }
    dotSync_ = bits(c4, 7, 0) + 1;
    dotBack_ = bits(c3, 25, 19) + 1;
    dotActive_ = bits(c3, 18, 8) + 1;
    dots_ = dotSync_ + dotBack_ + dotActive_ + bits(c3, 7, 0) + 1;
    const u32 active = bits(c2, 23, 14) + 1;
    lcdLines_ = active + bits(c2, 5, 0) + bits(c2, 31, 24) + bits(c2, 13, 6) + 3;
    lineTime_ = SECOND * dots_ * (bits(c1, 17, 8) + 1) * 2 / hclk();
    if (vsyncNext_ == NEVER) lcdStart_ = now();
    const Time frameTime = lineTime_ * lcdLines_;
    vsyncNext_ = now() - (now() - lcdStart_) % frameTime + lineTime_ * active;
    if (vsyncNext_ <= now()) vsyncNext_ += frameTime;
}

u32 Gp32::lcdLine() const {
    if (vsyncNext_ == NEVER || !lineTime_) return 0;
    const u32 active = bits(ioPeek(0x14A00004), 23, 14) + 1;
    const Time frameTime = lineTime_ * lcdLines_;
    // vsyncNext_ marks the end of the visible area
    const Time since = (now() + frameTime * 2 - vsyncNext_) % frameTime;
    return static_cast<u32>((since / lineTime_ + active) % lcdLines_);
}

// Which part of the line the display is in, and when that will change.
u32 Gp32::lcdDotPhase(Time& changes) const {
    if (vsyncNext_ == NEVER || !lineTime_) { changes = NEVER; return 0; }
    const Time t = now(), into = lineTime_ - (vsyncNext_ - t % lineTime_) % lineTime_, start = t - into % lineTime_;
    const Time ends[4] = {dotSync_, dotSync_ + dotBack_, dotSync_ + dotBack_ + dotActive_, dots_};
    for (u32 i = 0; i < 4; i++) {
        changes = start + lineTime_ * ends[i] / dots_;
        if (t < changes) return i;
    }
    return 3;
}

static u32 colour(u32 c) { // RRRRRGGGGGBBBBBI, the I bit is every channel's lowest
    const u32 i = c & 1;
    auto widen = [i](u32 v) { v = v << 1 | i; return v << 2 | v >> 4; };
    return widen(c >> 11 & 31) << 16 | widen(c >> 6 & 31) << 8 | widen(c >> 1 & 31);
}

void Gp32::render() {
    const u32 mode = bits(ioPeek(0x14A00000), 4, 1), con5 = ioPeek(0x14A00010);
    if (mode < 8 || mode > 12) return;
    const int bpp = 1 << (mode - 8);
    const u32 a1 = ioPeek(0x14A00014), a3 = ioPeek(0x14A0001C);
    const u32 stride = (bits(a3, 10, 0) + bits(a3, 21, 11)) * 2;
    u32 line = (a1 & 0x3FFFFFFF) << 1;
    // Position of pixel 0 within a word depends on the byte and halfword swap bits.
    const u32 byteFlip = con5 & 2 ? ((con5 & 1) ? 2 : 0) : (con5 & 1 ? 1 : 3);
    u32 pens[256];
    for (int i = 0; i < 256; i++) pens[i] = colour(palette_[i]);
    // The panel is mounted sideways: each LCD line is a screen column, bottom to top.
    for (int x = 0; x < WIDTH; x++, line += stride) {
        for (int p = 0; p < HEIGHT; p++) {
            u32 c;
            if (bpp == 16) {
                const u32 at = line + p * 2;
                u16 v;
                std::memcpy(&v, &ram_[(con5 & 1 ? at : at ^ 2) & 0x7FFFFE], 2);
                c = colour(v);
            } else {
                const u32 bit = p * bpp;
                const u8 v = ram_[((line + bit / 8) ^ byteFlip) & 0x7FFFFF];
                c = pens[v >> (8 - bpp - bit % 8) & ((1 << bpp) - 1)];
            }
            frame_[(HEIGHT - 1 - p) * WIDTH + x] = c;
        }
    }
}

} // namespace gpem
