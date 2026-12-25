// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Reads files from a zip as they're wanted, so that it needn't be unpacked or held in memory.
#pragma once
#include "arm9.h"
#include <filesystem>
#include <string>
#include <vector>

namespace gpem {

class ZipReader {
public:
    struct Entry { std::string path; bool folder; u32 packed, size, at; int method; }; // path: with / between, and safe
    explicit ZipReader(const std::filesystem::path& file); // no entries if it's not a zip
    const std::vector<Entry>& entries() const { return entries_; }
    std::vector<u8> read(const Entry& e) const; // empty if it's damaged

private:
    std::filesystem::path file_;
    std::vector<Entry> entries_;
};

} // namespace gpem
