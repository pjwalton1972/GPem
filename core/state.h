// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Save states: one list of fields serves both saving and loading.
#pragma once
#include "arm9.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace gpem {

class StateWriter {
public:
    std::vector<u8> out;
    template <class T> void operator()(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const u8* p = reinterpret_cast<const u8*>(&v);
        out.insert(out.end(), p, p + sizeof v);
    }
    // Memory: chunks that are all one value take five bytes.
    void block(const u8* p, size_t n) {
        for (size_t at = 0; at < n; at += CHUNK) {
            const size_t k = std::min(CHUNK, n - at);
            const bool same = std::all_of(p + at, p + at + k, [&](u8 b) { return b == p[at]; });
            out.push_back(same);
            if (same) out.push_back(p[at]); else out.insert(out.end(), p + at, p + at + k);
        }
    }
    template <class T> void list(const std::vector<T>& v) { // or text
        static_assert(std::is_trivially_copyable_v<T>);
        (*this)(static_cast<u32>(v.size()));
        const u8* p = reinterpret_cast<const u8*>(v.data());
        out.insert(out.end(), p, p + v.size() * sizeof(T));
    }
    void list(const std::string& v) { (*this)(static_cast<u32>(v.size())); out.insert(out.end(), v.begin(), v.end()); }
    static constexpr size_t CHUNK = 4096;
};

class StateReader {
public:
    StateReader(const u8* p, size_t n) : p_(p), left_(n) {}
    bool ok() const { return ok_; }
    bool fail() { ok_ = false; return false; }
    // Something that must hold for the rest to make sense
    bool must(bool b) { if (!b) ok_ = false; return ok_; }
    template <class T> T get() { T v{}; (*this)(v); return v; }
    u32 count(u32 most) { const u32 n = get<u32>(); return must(n <= most) ? n : 0; }
    bool finished() const { return ok_ && left_ == 0; }
    template <class T> void operator()(T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        if (!take(sizeof v)) return;
        if constexpr (std::is_same_v<T, bool>) v = p_[-1] != 0; // it mustn't hold anything else
        else std::memcpy(&v, p_ - sizeof v, sizeof v);
    }
    void block(u8* p, size_t n) {
        for (size_t at = 0; at < n && ok_; at += StateWriter::CHUNK) {
            const size_t k = std::min(StateWriter::CHUNK, n - at);
            u8 same = 0;
            (*this)(same);
            if (same) { u8 v = 0; (*this)(v); std::memset(p + at, v, k); }
            else if (take(k)) std::memcpy(p + at, p_ - k, k);
        }
    }

    template <class T> void list(std::vector<T>& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        const size_t n = get<u32>();
        if (!must(n <= left_ / sizeof(T))) return;
        v.resize(n);
        if (n && take(n * sizeof(T))) std::memcpy(v.data(), p_ - n * sizeof(T), n * sizeof(T));
    }
    void list(std::string& v) {
        const size_t n = get<u32>();
        if (must(n <= left_) && take(n)) v.assign(reinterpret_cast<const char*>(p_ - n), n);
    }

private:
    bool take(size_t n) {
        if (n > left_) ok_ = false;
        if (!ok_) return false;
        p_ += n;
        left_ -= n;
        return true;
    }
    const u8* p_;
    size_t left_;
    bool ok_ = true;
};

} // namespace gpem
