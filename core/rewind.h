// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The last minute or so of play, to run back through: a save state every few frames, each kept
// as what differs from the one after it.
#pragma once
#include "arm9.h"
#include <algorithm>
#include <cstring>
#include <deque>
#include <vector>

namespace gpem {

class Rewind {
public:
    static constexpr int EVERY = 3;                // frames between states
    explicit Rewind(size_t most = 48u << 20) : most_(most) {}
    void clear() { past_.clear(); latest_.clear(); size_ = 0; wait_ = 0; }
    bool due() { if (wait_-- > 0) return false; wait_ = EVERY - 1; return true; } // ask once a frame
    void add(std::vector<u8> state) {
        if (!latest_.empty()) {
            past_.push_back(difference(latest_, state));
            size_ += past_.back().size();
            while (size_ > most_ || past_.size() > 60 * 60 / EVERY) { size_ -= past_.front().size(); past_.pop_front(); }
        }
        latest_ = std::move(state);
    }
    // The latest, and then the ones before it, the oldest again and again at the end. Empty if there's none.
    std::vector<u8> back() {
        const std::vector<u8> now = latest_;
        if (!past_.empty()) {
            latest_ = apply(past_.back(), latest_);
            size_ -= past_.back().size();
            past_.pop_back();
        }
        wait_ = EVERY - 1;
        return now;
    }
    size_t length() const { return past_.size(); }
    size_t size() const { return size_; }

private:
    using Bytes = std::vector<u8>;
    static void put(Bytes& o, u32 v) { while (v >= 128) { o.push_back(static_cast<u8>(v | 128)); v >>= 7; } o.push_back(static_cast<u8>(v)); }
    static u32 get(const Bytes& d, size_t& at) { u32 v = 0; for (int s = 0; at < d.size(); s += 7) { const u8 b = d[at++]; v |= (b & 127u) << s; if (b < 128) break; } return v; }
    // How to make old from its successor: its size, then runs of (how many are the same, how many aren't, those)
    static Bytes difference(const Bytes& old, const Bytes& next) {
        Bytes o;
        put(o, static_cast<u32>(old.size()));
        const size_t n = std::min(old.size(), next.size());
        for (size_t at = 0; at < old.size();) {
            const size_t from = at;
            while (at + 8 <= n && !std::memcmp(&old[at], &next[at], 8)) at += 8;
            while (at < n && old[at] == next[at]) at++;
            const size_t differs = at;
            for (size_t same = 0; at < old.size() && same < 4; at++) same = at < n && old[at] == next[at] ? same + 1 : 0; // short matches aren't worth it
            put(o, static_cast<u32>(differs - from));
            put(o, static_cast<u32>(at - differs));
            o.insert(o.end(), old.begin() + static_cast<std::ptrdiff_t>(differs), old.begin() + static_cast<std::ptrdiff_t>(at));
        }
        o.shrink_to_fit();
        return o;
    }
    static Bytes apply(const Bytes& d, const Bytes& next) {
        size_t at = 0;
        Bytes old = next;
        old.resize(get(d, at));
        for (size_t to = 0; at < d.size();) {
            to += get(d, at);
            const size_t k = get(d, at);
            std::memcpy(old.data() + to, d.data() + at, k);
            to += k;
            at += k;
        }
        return old;
    }
    std::deque<Bytes> past_;
    Bytes latest_;
    size_t size_ = 0, most_;
    int wait_ = 0;
};

} // namespace gpem
