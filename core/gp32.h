// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GamePark GP32: S3C2400X01 (ARM920T), 512 KB flash, 8 MB SDRAM, SmartMedia, 320x240 LCD.
#pragma once
#include "arm9.h"
#include "smartmedia.h"
#include <string>
#include <vector>

namespace gpem {

class Gp32 : public Bus {
public:
    enum Button : u32 {
        LEFT = 1, DOWN = 2, RIGHT = 4, UP = 8, L = 0x10, B = 0x20, A = 0x40, R = 0x80, START = 0x100, SELECT = 0x200
    };
    static constexpr int WIDTH = 320, HEIGHT = 240;
    static constexpr u32 AUDIO_RATE = 44100;

    Gp32();
    bool loadFirmware(const std::vector<u8>& rom); // 512 KB flash dump
    void useOwnFirmware();                         // GPem's, from firmware/: the default
    void reset();
    void runFrame(); // 1/60 s of console time

    // The whole console and its card. Loading needs the same firmware in place, and
    // changes nothing if the data is no good.
    enum class Load { Done, OtherFirmware, Bad };
    std::vector<u8> saveState();
    Load loadState(const std::vector<u8>& data);

    void setButtons(u32 pressed) { buttons_ = pressed; }
    void setTime(int year, int month, int day, int hour, int minute, int second);
    const std::vector<u32>& frame() const { return frame_; } // 0xRRGGBB, WIDTH x HEIGHT
    std::vector<int16_t>& audio() { return audio_; }          // interleaved stereo; caller clears
    SmartMedia& card() { return card_; }
    std::vector<u8>& eeprom() { return eeprom_; }
    // The serial ports. Port 0 is on the EXT socket, where the wireless link plugs in.
    void received(int port, const std::vector<u8>& bytes); // they arrive one by one, as fast as the port's set to go
    std::vector<u8> takeSent(int port) { std::vector<u8> b; b.swap(serial_[port].sent); return b; }
    u32 baud(int port) const; // 0 if it's not set up
    u32 restarts() const { return restarts_; } // goes up when it's reset, or a state is loaded
    Arm9& cpu() { return cpu_; }
    u32 fclk() const;
    std::string trace; // unimplemented accesses and serial output, for debugging

    u32 read(u32 pa, int bytes) override;
    void write(u32 pa, u32 value, int bytes) override;
    u8* hostPage(u32 pa, bool forWrite) override;
    CodeWatch* codeWatch() override { return &watch_; }
    u64 idleLimit() override;
    Timing timing(u32 pa) override;
    u32 memoryPages() const override { return 0x2200; } // 8 MB of RAM, then the flash

private:
    using Time = u64; // picoseconds
    static constexpr Time NEVER = ~Time(0), SECOND = 1000000000000ull;
    enum Irq { INT_TICK = 8, INT_TIMER0 = 10, INT_UERR = 15, INT_DMA0 = 17, INT_URXD0 = 23, INT_IIC = 27, INT_UTXD0 = 28 };
    struct Timer { bool on = false; Time next = NEVER, period = 0; };

    struct Serial {
        std::vector<u8> waiting, sent;    // outside the console: still to come, and gone
        std::vector<u8> in, out;          // in the chip's buffers, of 16 bytes
        Time inNext = NEVER, outNext = NEVER, idle = NEVER; // idle: when what's come is worth an interrupt, however little
        bool overrun = false;
    };
    u32 serialRead(int port, u32 r);
    void serialWrite(int port, u32 r, u32 v);
    void serialEvents(int port);
    Time byteTime(int port) const;

    template <class S> void state(S& s, int version = 3);
    u64 firmwareId() const;
    u32 readIo(u32 a);
    void writeIo(u32 a, u32 v, int bytes);
    // One slot per register: bits 24-20 pick the peripheral, bits 15-2 the register.
    static constexpr u32 ioIndex(u32 a) { return (a >> 20 & 31) << 14 | (a >> 2 & 0x3FFF); }
    u32& io(u32 a) { return io_[ioIndex(a)]; }
    u32 ioPeek(u32 a) const { return io_[ioIndex(a)]; }

    Time now() const;
    void reschedule() { cpu_.stop(); }
    void runUntil(Time t);
    void clockChanged();
    void processEvents();
    u32 hclk() const { return ioPeek(0x14800014) & 2 ? fclk() / 2 : fclk(); }
    u32 pclk() const { return ioPeek(0x14800014) & 1 ? hclk() / 2 : hclk(); }

    void request(int irq) { srcpnd_ |= 1u << irq; updateIrq(); }
    void updateIrq();
    Time timerPeriod(int n) const;
    void writeTcon(u32 old, u32 v);
    void timerExpired(int n);
    void dmaLoad(int ch);
    void dmaTransfer(int ch, bool all);
    void iisTick();
    void iisUpdate();
    void iicTransfer();
    void lcdUpdate();
    u32 lcdLine() const;
    u32 lcdDotPhase(Time& changes) const;
    void render();
    void cardPins();

    CodeWatch watch_; // before the CPU
    Arm9 cpu_;
    SmartMedia card_;
    std::vector<u8> rom_, ram_, eeprom_;
    std::vector<u32> io_;
    std::vector<bool> known_; // registers already written or reported
    std::vector<u32> frame_;
    std::vector<int16_t> audio_;
    u32 palette_[256] = {};
    u32 buttons_ = 0;

    Time time_ = 0, frameEnd_ = 0;
    u64 sliceCycles_ = 0;
    Time psPerCycle_ = 0, pollUntil_ = NEVER;

    u32 srcpnd_ = 0, intpnd_ = 0;
    Timer timer_[5], tick_;
    Serial serial_[2];
    u32 restarts_ = 0;
    Time iisNext_ = NEVER, iisPeriod_ = 0, iicNext_ = NEVER, vsyncNext_ = NEVER, lcdStart_ = 0, lineTime_ = 0;
    u32 lcdLines_ = 1, dotSync_ = 1, dotBack_ = 1, dotActive_ = 1, dots_ = 4;
    int iisHalf_ = 0;
    int16_t left_ = 0, right_ = 0;
    u64 audioPhase_ = 0;
    int iicIndex_ = 0;
    u32 iicAddress_ = 0;
    bool cle_ = false, ale_ = false, nwe_ = true, nre_ = true, nce_ = true;
    u8 cardData_ = 0;
    s64 clockOffset_ = 0;
};

} // namespace gpem
