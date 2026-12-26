// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GamePark Holdings GP2X: MagicEyes MP2520F (ARM920T + ARM940T), 64 MB SDRAM, 320x240 LCD.
// It runs Linux; here the kernel's part is played by class Linux, so no firmware is needed.
#pragma once
#include "arm9.h"
#include "linux.h"
#include "video.h"
#include <array>
#include <string>
#include <vector>

namespace gpem {

class Gp2x : public Bus {
public:
    enum Button : u32 {
        UP = 1, LEFT = 2, DOWN = 4, RIGHT = 8, START = 0x10, SELECT = 0x20, L = 0x40, R = 0x80,
        A = 0x100, B = 0x200, X = 0x400, Y = 0x800, VOLUP = 0x1000, VOLDOWN = 0x2000, STICK = 0x4000
    };
    static constexpr int WIDTH = 320, HEIGHT = 240;
    static constexpr u32 AUDIO_RATE = 44100, RAM_SIZE = 64u << 20;
    static constexpr u32 FRAMEBUFFER = 0x03101000; // where the kernel puts /dev/fb0
    static constexpr u32 FRAMEBUFFER1 = 0x03381000; // and /dev/fb1

    Gp2x();
    void reset(); // power on, with nothing running
    // Files on the memory card go into os().card(); then run one.
    bool start(const std::string& path) { reset(); return linux_.start(path); }
    void runFrame(); // 1/60 s of console time

    void setButtons(u32 pressed) { buttons_ = pressed; }
    // The apps number the buttons as the GP32's, with these after them.
    enum Extra : u32 { PAD_X = 0x400, PAD_Y = 0x800, PAD_STICK = 0x1000, PAD_VOLUP = 0x2000, PAD_VOLDOWN = 0x4000 };
    static u32 fromPad(u32 b);
    // The F200's touchscreen, in pixels. A tap stays down until the program has had a chance to see it.
    void setTouch(bool down, int x = 0, int y = 0);
    bool usesTouch() const { return touchUsed_; } // the program has opened it (all that use SDL do)
    void setTime(s64 unixTime) { linux_.setTime(unixTime); }
    void backToMenu();
    const std::vector<u32>& frame() const { return frame_; } // 0xRRGGBB, WIDTH x HEIGHT
    std::vector<int16_t>& audio() { return audio_; }          // interleaved stereo; caller clears
    Linux& os() { return linux_; }
    Arm9& cpu() { return cpu_; }
    std::string trace; // anything not emulated, and what the program prints

    u32 read(u32 pa, int bytes) override;
    void write(u32 pa, u32 value, int bytes) override;
    u8* hostPage(u32 pa, bool forWrite) override;
    Timing timing(u32 pa) override;
    bool secondRunning() const { return second_.running; }
    Arm9& secondCpu() { return second_.cpu; }
    void useRecompiler(bool on) { cpu_.useRecompiler(on); second_.cpu.useRecompiler(on); }
    u32 memoryPages() const override { return RAM_SIZE >> 10; }
    bool softwareInterrupt(u32 number) override { return linux_.call(number); }
    bool undefinedInstruction(u32 op) override { return linux_.floatingPoint(op); }
    bool pageFault(u32 va, bool write) override { return linux_.pageFault(va, write); }
    // A loop that's only waiting may be waiting for the time, a button, or the other processor.
    u64 idleLimit() override { return 4000000 / psPerCycle_; }

    // Save states. The program's own files aren't in them: it has to be on the card already.
    enum class Load { Done, Bad, OtherFiles };
    std::vector<u8> saveState(); // empty if nothing's running
    Load loadState(const std::vector<u8>& d);

    // For Linux
    using Time = u64; // picoseconds
    static constexpr Time NEVER = ~Time(0), SECOND = 1000000000000ull;
    Time now() const { return time_ + (cpu_.cycles() - sliceCycles_) * psPerCycle_; }
    u8* ram() { return ram_.data(); }
    CodeWatch* codeWatch() override { return &watch_; }
    void wrote(size_t pa, size_t bytes) { watch_.changed(pa, bytes); } // after writing there directly
    // Pressure, x, y and nothing, in the units the chip gives. This is how to get pixels from
    // them, as tslib and SDL read it from /etc/pointercal; it also suits programs that take
    // 200 to 3950 as the edges.
    static constexpr const char* TOUCH_CALIBRATION = "5592 0 -1118400 0 -4194 16567440 65536";
    std::array<u16, 4> touchSample();
    void touchWanted() { touchUsed_ = true; }
    u32 buttonBits() const; // as /dev/GPIO gives them, 1 = pressed
    void setClock(u32 pll) { io(0x910) = static_cast<u16>(pll); clockChanged(); }
    const std::string& problem() const { return problem_; } // the last thing that went wrong
    // What the program printed: its last few lines, which often say why it stopped.
    std::string lastWords() const;
    std::string takeNotice(std::string* missing = nullptr) { if (missing) missing->swap(noticeAt_); noticeAt_.clear(); std::string s; s.swap(notice_); return s; } // why a program started from the menu didn't last, once
    std::string missingAt() const { return linux_.missing().empty() ? "" : linux_.missing().back(); } // where the last of them should be
    std::string missingFiles() const; // that it wanted, if it ended early: often why
    void printed(const char* p, size_t n) { printed_.append(p, n); if (printed_.size() > 8192) printed_.erase(0, printed_.size() - 4096); }
    const std::string& allPrinted() const { return printed_; }
    void failed(const std::string& s) { problem_ = s; note(s); }
    void note(const std::string& s) { if (trace.size() < 1 << 20) trace += s + "\n"; }

    // For video players
    Video& video() { return video_; }
    u16 display(u32 reg) { return io(reg); }
    void display(u32 reg, u32 v) { io(reg) = static_cast<u16>(v); }
    void videoAt(u16 high) { io(0x28A2) = io(0x28A6) = high; }
    void framebufferMessage(bool second, u32 kind, u32 value);

    // The sound driver's buffer: 16-bit stereo at rate Hz, played as time passes.
    struct Sound { u32 rate = 44100, volume = 100; std::vector<int16_t> queue; size_t at = 0; u64 phase = 0; Time made = 0; int16_t left = 0, right = 0; };
    Sound sound;
    void playUntilNow();
    size_t soundQueued() const { return (sound.queue.size() - sound.at) / 2; }

private:
    // The ARM940T sees the same memory and chips, but starting from a 16 MB bank of its own:
    // its address 0 is usually 32 MB up. It runs a program that the main one puts there.
    struct Second : Bus {
        explicit Second(Gp2x& m) : m(m), cpu(*this, Arm9::Model::ARM940T) {}
        u32 at(u32 a) const { return a + (bank << 24); }
        u32 read(u32 a, int bytes) override { return m.read(at(a), bytes); }
        void write(u32 a, u32 v, int bytes) override { m.write(at(a), v, bytes); }
        u8* hostPage(u32 a, bool w) override { return m.hostPage(at(a), w); }
        Timing timing(u32 a) override { return m.timing(at(a)); }
        u32 memoryPages() const override { return m.memoryPages(); }
        CodeWatch* codeWatch() override { return &m.watch_; }
        u64 idleLimit() override { return 4000000 / psPerCycle; }
        Gp2x& m;
        Arm9 cpu;
        u32 bank = 2;
        bool running = false;
        u64 psPerCycle = 5000, time = 0;
    };
    void controlSecond();
    void runSecond();
    void secondInterrupts();
    // Its interrupt controller, which only knows the doorbells here.
    u32 irq2Source_ = 0, irq2Fiq_ = 0, irq2Mask_ = ~0u;

    u16& io(u32 a) { return io_[(a & 0xFFFF) >> 1]; }
    u16 ioRead(u32 a);
    void ioWrite(u32 a, u16 v);
    void clockChanged();
    void runUntil(Time t);
    void render();
    void drawVideo(int region, u32* line, u32 y);
    void drawStill(int region, u32* line, u32 y);
    void blit();
    u32 fclk();
    template <class S> void state(S& s, int version = 4);
    bool sane() const; // whether a loaded state makes sense

    CodeWatch watch_; // before the CPUs
    std::vector<u8> ram_;
    std::vector<u16> io_;
    std::vector<bool> known_;
    std::vector<u32> frame_;
    std::vector<int16_t> audio_;
    u32 palette_[256] = {}, paletteAt_ = 0, blitter_[64] = {}, buttons_ = 0, tcountLatch_ = 0;
    std::vector<u32> blitFifo_;
    std::string problem_, printed_, notice_, noticeAt_;
    bool touchUsed_ = false, touching_ = false, touchLifted_ = false;
    int touchX_ = 0, touchY_ = 0, touchReads_ = 0, touchWait_ = 0;
    Time time_ = 0, psPerCycle_ = 5000, frameStart_ = 0;
    u64 sliceCycles_ = 0;
    Arm9 cpu_;
    Second second_{*this};
    Linux linux_;
    Video video_{*this};
};

} // namespace gpem
