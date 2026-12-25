// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Reads cramfs, the compressed, read-only disc images that some GP2X programs mount.
#pragma once
#include "arm9.h"
#include <functional>
#include <string>
#include <vector>

namespace gpem {

// Unpacks a zlib stream into at most `most` bytes. False if it's damaged.
bool inflate(const u8* p, size_t n, std::vector<u8>& out, size_t most); // the same, without zlib's wrapping
bool unzlib(const u8* p, size_t n, std::vector<u8>& out, size_t most);

// Calls `add` with everything in the image: its path, mode (as Linux has it), size, and how to
// read it. A folder comes before what's in it. False if it isn't a cramfs image.
struct CramFile { std::string path; u32 mode, size, offset; };
bool readCramfs(const std::vector<u8>& image, const std::function<void(const CramFile&)>& add);
std::vector<u8> cramData(const std::vector<u8>& image, const CramFile& f);

} // namespace gpem
