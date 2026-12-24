// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Image layout and command set follow MAME's smartmed.cpp / nandflash.cpp
// (BSD-3-Clause, Raphael Nabet), reimplemented here.
#include "smartmedia.h"
#include <algorithm>
#include <cstring>

namespace gpem {

bool SmartMedia::load(std::vector<u8> image) {
    if (image.size() < HEADER || (image[0] != 0xEC && image[0] != 0x98)) return false;
    u32 pages, block = 32;
    switch (image[1]) {
        case 0xE3: pages = 0x2000; block = 16; break;  // 4 MB
        case 0xE6: pages = 0x4000; block = 16; break;  // 8 MB
        case 0x73: pages = 0x8000; break;              // 16 MB
        case 0x75: pages = 0x10000; break;             // 32 MB
        case 0x76: pages = 0x20000; break;             // 64 MB
        case 0x79: pages = 0x40000; break;             // 128 MB
        default: return false;
    }
    if (image.size() < HEADER + size_t(pages) * PAGE) return false;
    image_ = std::move(image);
    pages_ = pages;
    pagesPerBlock_ = block;
    rowCycles_ = pages > 0x10000 ? 3 : 2;
    makeUid();
    state_ = State::Idle;
    dirty_ = uidMode_ = uidRead_ = false;
    status_ = 0xC0;
    return true;
}

void SmartMedia::makeUid() {
    uid_.resize(272);
    for (int i = 0; i < 128; i++) { // eight copies of the ID, each followed by its complement
        uid_[i / 16 * 32 + i % 16] = image_[256 + i % 16];
        uid_[i / 16 * 32 + 16 + i % 16] = image_[256 + i % 16] ^ 0xFF;
    }
    std::memcpy(&uid_[256], &image_[272], 16);
}

void SmartMedia::stateLoaded() {
    if (!present()) return;
    makeUid();
    col_ = std::min(col_, PAGE - 1);
    dirty_ = true; // the saved card must follow
}

bool SmartMedia::hasProtectedGame() const {
    for (size_t p = HEADER; p + PAGE <= image_.size(); p += PAGE) {
        for (const u8* e = &image_[p]; e < &image_[p] + DATA; e += 32) { // as folder entries
            if (std::memcmp(e + 8, "GXE", 3) || (e[11] & 0xD8) || e[0] == 0xE5 || e[0] <= ' ') continue;
            bool name = true;
            for (int i = 0; i < 8; i++) name = name && e[i] >= ' ' && !(e[i] >= 'a' && e[i] <= 'z');
            if (name) return true;
        }
    }
    return false;
}

void SmartMedia::command(u8 v) {
    if (!present()) return;
    addr_ = 0;
    // An ID request lasts for its two parts, the second read as a spare area.
    if (uidRead_ && v != 0x50) uidMode_ = uidRead_ = false;
    switch (v) {
        case 0x00: area_ = 0; state_ = State::Read; break;
        case 0x01: area_ = 256; state_ = State::Read; break;
        case 0x50: area_ = DATA; state_ = State::Read; break;
        case 0x80: state_ = State::Program; std::memset(buffer_, 0xFF, PAGE); break;
        case 0x10:
            if (state_ == State::Program && row_ < pages_) {
                u8* p = page(row_);
                for (u32 i = 0; i < PAGE; i++) p[i] &= buffer_[i];
                dirty_ = true;
                status_ = 0xC0;
            } else {
                status_ = 0xC1;
            }
            state_ = State::Idle;
            break;
        case 0x60: state_ = State::Erase; row_ = 0; break;
        case 0xD0: {
            const u32 first = row_ & ~(pagesPerBlock_ - 1);
            if (state_ == State::Erase && first < pages_) {
                std::memset(page(first), 0xFF, size_t(pagesPerBlock_) * PAGE);
                dirty_ = true;
                status_ = 0xC0;
            } else {
                status_ = 0xC1;
            }
            state_ = State::Idle;
            break;
        }
        case 0x70: state_ = State::Status; break;
        case 0x90: state_ = State::Id; break;
        case 0x30: state_ = State::UidPrefix; break;
        case 0x65: uidMode_ = state_ == State::UidPrefix; uidRead_ = false; break;
        case 0xFF: state_ = State::Idle; area_ = 0; uidMode_ = uidRead_ = false; status_ = 0xC0; break;
        default: state_ = State::Idle; break;
    }
}

void SmartMedia::address(u8 v) {
    const u32 n = addr_++;
    switch (state_) {
        case State::Read:
        case State::Program:
            if (n == 0) {
                col_ = area_ == DATA ? (uidMode_ ? 256u : DATA) + (v & 15) : area_ + v;
                if (area_ == 256) area_ = 0; // the upper-half pointer lasts for one access
                row_ = 0;
            } else if (n <= rowCycles_) {
                row_ |= u32(v) << ((n - 1) * 8);
            }
            break;
        case State::Erase: if (n < rowCycles_) row_ |= u32(v) << (n * 8); break;
        case State::Id: if (n == 0) col_ = v; break;
        default: break;
    }
}

void SmartMedia::write(u8 v) {
    if (present() && state_ == State::Program && col_ < PAGE) buffer_[col_++] = v;
}

u8 SmartMedia::read() {
    if (!present()) return 0;
    switch (state_) {
        case State::Read: {
            uidRead_ = uidMode_;
            if (uidMode_) return col_ < uid_.size() ? uid_[col_++] : 0xFF;
            const u8 v = row_ < pages_ ? page(row_)[col_] : 0xFF;
            if (++col_ == PAGE) { col_ = area_ == DATA ? DATA : 0; row_++; }
            return v;
        }
        case State::Status: return status_;
        case State::Id: return col_ < 3 ? image_[col_++] : 0;
        default: return 0;
    }
}

} // namespace gpem
