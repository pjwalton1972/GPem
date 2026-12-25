// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Translates ARM and Thumb code to the host's own. Included only by arm9.cpp.
//
// It matches the interpreter clock for clock, so either can be checked against the other.
// The guest's registers, flags and remaining clocks stay in host registers all the time.
// Each instruction is translated only for its usual case: memory that's in the emulated
// cache, say. For anything else the host's registers are put back in the Arm9 and the
// interpreter carries out that one instruction from the start.
#pragma once
#include "arm9.h"
#include <unordered_map>

namespace gpem {

#ifndef GPEM_JIT

struct Jit {
    static std::unique_ptr<Jit> make(Arm9&, CodeWatch&) { return nullptr; }
    void forget() {}
    bool watching(u32) const { return false; }
    bool changed(size_t, size_t, size_t) { return false; }
    void writable(size_t) {}
};

#else

struct Jit {
    static std::unique_ptr<Jit> make(Arm9& c, CodeWatch& w);
    ~Jit();
    // Runs a while; at least one instruction. The caller has dealt with interrupts.
    void advance();
    void forget();
    bool watching(u32 page) const { return watch_.has[page]; }
    // Memory has changed. Returns whether this CPU still has code from that page.
    bool changed(size_t page, size_t from, size_t to);
    void writable(size_t page); // look again at how it may be written

private:
    // What the interpreter needs to take over one instruction, and what to do afterwards.
    struct Site {
        u32 va, op;
        u16 before, after, rest; // clocks: used up to it, used after it, and at most still to go
        u8 size;
        bool line, end;          // look for it in the cache first; it ends the block
    };
    struct Block {
        u32 key = 0;             // address, and 1 for Thumb
        u32* code = nullptr;
        u32* gone = nullptr;     // where to go instead, once it's been dropped
    };
    struct Jump { u64 key = ~u64(0); const u32* code = nullptr; };
    struct Page {
        std::vector<Block> blocks;
        u8 words[32] = {};       // which have been translated
        u16 drops = 0;
    };
    struct Id {
        const u8* at; const u8* lines; u32 key, cost;
        bool operator==(const Id&) const = default;
    };
    struct IdHash {
        size_t operator()(const Id& i) const { return (reinterpret_cast<size_t>(i.at) * 31 + i.key) * 0x9E3779B97F4A7C15ull ^ i.cost ^ reinterpret_cast<size_t>(i.lines) >> 5; }
    };
    static constexpr u32 JUMPS = 4096, MAX_SITES = 1 << 19;
    static constexpr size_t CODE_WORDS = 6u << 20, ROOM = 1u << 14; // 24 MB
    static constexpr int MOST = 64;      // instructions in a block
    static constexpr u16 GIVE_UP = 64;   // drops of a page, after which it's left to the interpreter

    Jit(Arm9& c, CodeWatch& w, u32* code) : c_(c), watch_(w), code_(code), at_(code), pages_(w.has.size()) {}

    static u64 takeOver(Jit* j, u32 site);
    static u64 fetchLine(Arm9* c, u8* line, u32 fill);
    const u32* find();
    const u32* translate(const Id& id);
    bool thunks();
    void drop(size_t page);
    void unmapWrites(size_t page);
    void writing(bool on) const;
    static void ready(u32* from, u32* to);
    u64 epoch() const { return u64(c_.epoch_) << 1 | (c_.privileged() ? 1 : 0); }

    Arm9& c_;
    CodeWatch& watch_;
    u32 *code_, *at_, *start_ = nullptr; // start_: after the thunks
    // The thunks
    u32 *enter_ = nullptr, *slow_ = nullptr, *leave_ = nullptr, *dispatch_ = nullptr, *miss_ = nullptr;
    std::vector<Page> pages_;
    struct Entry { const u32* code = nullptr; size_t page = 0; };
    std::unordered_map<Id, Entry, IdHash> blocks_;
    std::vector<Site> sites_;
    std::vector<u32*> links_;            // branches that can go straight to another block, once there is one
    u64 linkKey_ = ~u64(0);              // where the last one that couldn't was going,
    u32 link_ = 0;                       // and which it was
    u32 generation_ = 0;                 // counts drops
    u8 warm_[4096] = {};
    struct { u64 epoch = 0; Jump jump[JUMPS]; } jumps_;
    friend struct Translator;
};

#endif

} // namespace gpem
