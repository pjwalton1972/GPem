// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SmartMedia card: a small-page NAND flash chip plus its 128-bit unique ID.
#pragma once
#include "arm9.h"
#include <string>
#include <vector>

namespace gpem {

class SmartMedia {
public:
    // Accepts a .smc image (1 KB header + pages with spare areas). False if not recognised.
    bool load(std::vector<u8> image);
    void eject() { image_.clear(); }
    bool present() const { return !image_.empty(); }
    bool dirty() const { return dirty_; }
    void clearDirty() { dirty_ = false; }
    void markDirty() { dirty_ = true; }
    // The image including any writes, ready to be saved.
    const std::vector<u8>& image() const { return image_; }

    // Whether a protected GamePark game (.GXE) is on it: those need an original firmware.
    bool hasProtectedGame() const;

    // Everything on the card is part of a state, so that a game never finds it changed underneath.
    template <class S> void state(S& s) {
        u32 size = static_cast<u32>(image_.size());
        s(size);
        if (size != image_.size()) image_.resize(size <= HEADER + size_t(0x40000) * PAGE ? size : 0);
        s.block(image_.data(), image_.size());
        s(buffer_); s(pages_); s(pagesPerBlock_); s(rowCycles_); s(state_);
        s(area_); s(col_); s(row_); s(addr_); s(uidMode_); s(uidRead_); s(status_);
    }
    void stateLoaded();

    void command(u8 v);
    void address(u8 v);
    void write(u8 v);
    u8 read();

private:
    enum class State { Idle, Read, Program, Erase, Status, Id, UidPrefix };
    static constexpr u32 HEADER = 1024, PAGE = 528, DATA = 512;
    void makeUid();
    u8* page(u32 n) { return &image_[HEADER + size_t(n) * PAGE]; }

    std::vector<u8> image_, uid_;
    u8 buffer_[PAGE] = {};
    u32 pages_ = 0, pagesPerBlock_ = 32, rowCycles_ = 2;
    State state_ = State::Idle;
    u32 area_ = 0, col_ = 0, row_ = 0, addr_ = 0;
    bool uidMode_ = false, uidRead_ = false, dirty_ = false;
    u8 status_ = 0xC0;
};

} // namespace gpem
