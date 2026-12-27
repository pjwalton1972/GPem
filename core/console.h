// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// What every console that takes cartridges looks like to the apps. To add one: write its class,
// and put it in the list in console.cpp.
#pragma once
#include "arm9.h"
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gpem {

class StateReader;
class StateWriter;

class Console {
public:
    // As the apps number the buttons. Consoles use the ones they have.
    enum Button : u32 {
        LEFT = 1, DOWN = 2, RIGHT = 4, UP = 8, L = 0x10, B = 0x20, A = 0x40, R = 0x80, START = 0x100, SELECT = 0x200, X = 0x400, Y = 0x800,
        KEY0 = 0x10000, KEYS = 0xFFF0000 // a keypad's: 0 to 9, * and #
    };
    static constexpr u32 AUDIO_RATE = 44100;
    virtual ~Console() = default;

    virtual void reset() = 0;      // power off and on
    virtual void runFrame() = 0;   // 1/60 s of console time, whatever its own screen does
    int width() const { return width_; }
    int height() const { return height_; }
    const std::vector<u32>& frame() const { return frame_; } // 0xRRGGBB, width x height
    std::vector<int16_t>& audio() { return audio_; }          // interleaved stereo; caller clears
    void setButtons(u32 pressed) { buttons_ = pressed; }
    // Some can have a second player. Without one there's nothing plugged in: some games only look when they start
    virtual int players() const { return 1; }
    void setSecond(bool there, u32 pressed) { two_ = there; buttons2_ = there ? pressed : 0; }
    virtual u32 has() const { return LEFT | RIGHT | UP | DOWN | A | B | START | SELECT; } // which buttons

    // If it's got a motor to shake with, and if that was on in the last frame
    virtual bool shakes() const { return false; }
    virtual bool rumble() const { return false; }

    // If its screen can be touched; and where it is now, in its dots, or -1
    virtual bool touched() const { return false; }
    void setTouch(int x, int y) { const bool on = x >= 0 && y >= 0; touchX_ = on ? std::min(x, width_ - 1) : -1; touchY_ = on ? std::min(y, height_ - 1) : -1; }

    // What it calls its buttons with this in it, where that isn't what's above: "L Option 1,START Pause". Empty: as its type has them.
    virtual std::string names() const { return ""; }

    // What's kept with the power off, in the cartridge or the console: empty if nothing is.
    virtual std::vector<u8> memory() const { return {}; }
    virtual void setMemory(const std::vector<u8>&) {} // before it's switched on; whatever fits

    // Save states hold everything but the cartridge, which must be the same one.
    enum class Load { Done, OtherGame, Bad };
    std::vector<u8> saveState();
    Load loadState(const std::vector<u8>& d); // changes nothing if it's no good

protected:
    Console(int w, int h, const std::vector<u8>& cartridge);
    virtual void save(StateWriter& s) = 0;
    virtual void load(StateReader& s) = 0; // and checks it all
    int width_, height_;
    std::vector<u32> frame_;
    std::vector<int16_t> audio_;
    std::vector<u8> rom_;
    u32 buttons_ = 0, buttons2_ = 0;
    bool two_ = false;
    int touchX_ = -1, touchY_ = -1;

private:
    u64 id_;
};

// Turns sound made at any rate into 44100 Hz stereo, averaging what falls in each sample, and
// takes out the steady part, as the capacitor before a speaker does.
class Mixer {
public:
    explicit Mixer(u32 rate) : rate_(rate) {}
    void add(int left, int right, std::vector<int16_t>& out) { // one step of the maker's
        left_ += left; right_ += right; count_++;
        if ((phase_ += Console::AUDIO_RATE) < rate_) return;
        phase_ -= rate_;
        for (int i = 0; i < 2; i++) {
            const s64 v = (i ? right_ : left_) * 256 / count_;
            level_[i] += (v - level_[i]) / 256;
            out.push_back(static_cast<int16_t>(std::min<s64>(32767, std::max<s64>(-32768, (v - level_[i]) / 256))));
        }
        left_ = right_ = 0;
        count_ = 0;
    }
    template <class S> void state(S& s) {
        s(phase_); s(left_); s(right_); s(count_); s(level_);
        if (count_ < 0 || count_ > static_cast<int>(rate_) || phase_ >= rate_) count_ = 0, phase_ = 0;
        for (s64* v : {&left_, &right_, &level_[0], &level_[1]}) if (*v > MOST || *v < -MOST) *v = 0; // from a damaged one
    }
private:
    static constexpr s64 MOST = s64(1) << 40;
    u32 rate_, phase_ = 0;
    s64 left_ = 0, right_ = 0, level_[2] = {};
    int count_ = 0;
};

struct ConsoleType {
    const char* name;       // "Gamate"
    const char* about;      // who made it, and when: "Bit Corporation, 1990"
    const char* bios;       // what it needs of the maker's, or why nothing: for people to read
    const char* buttons;    // what it calls them, as names() has it
    const char* extensions; // of its files, each with a space after: ".gam "
    bool (*mine)(const std::vector<u8>& d); // for files that could be anything's, such as .bin
    std::unique_ptr<Console> (*make)(std::vector<u8> d);
    const char* more = "";  // about the maker's own BIOS, if it can be given; for people to read
    bool alone = false;     // there's something to do with no cartridge in: make({})
};
const std::vector<ConsoleType>& consoleTypes();
// Which console a file is for, by its name, or if need be by what's in it. Null if none here.
// Likely is the name of the one that was chosen, if one was: it gets those that nothing else can place.
const ConsoleType* consoleFor(const std::string& name, const std::vector<u8>& d, const std::string& likely = "");
const ConsoleType* consoleFor(const std::string& name); // by its name alone: those that no other machine uses

// The makers' own BIOSes, which aren't ours to give: people can add theirs, and consoles made from then on use it
const char* giveBios(const std::vector<u8>& d);              // the console it's for, or empty if it's for none, or damaged
const std::vector<u8>* givenBios(const std::string& console); // all of it, in order; or null, if any's missing or it's not to be used
bool hasBios(const std::string& console);
void preferBios(const std::string& console, bool theirs);

} // namespace gpem
