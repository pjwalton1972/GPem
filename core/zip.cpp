// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "zip.h"
#include "cramfs.h"
#include <algorithm>
#include <fstream>

namespace gpem {

static u32 half(const u8* p) { return p[0] | p[1] << 8; }
static u32 word(const u8* p) { return half(p) | half(p + 2) << 16; }

ZipReader::ZipReader(const std::filesystem::path& file) : file_(file) {
    std::ifstream f(file, std::ios::binary | std::ios::ate);
    if (!f) return;
    const s64 size = static_cast<s64>(f.tellg());
    const auto get = [&](s64 at, size_t n) {
        std::vector<u8> d(at >= 0 && at + static_cast<s64>(n) <= size ? n : 0);
        if (!d.empty()) { f.clear(); f.seekg(at); if (!f.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(n))) d.clear(); }
        return d;
    };
    const s64 look = std::min<s64>(size, 65557); // the end record, which a comment may follow
    const std::vector<u8> tail = get(size - look, static_cast<size_t>(look));
    size_t end = tail.size() < 22 ? 0 : tail.size() - 21;
    while (end-- > 0) if (word(&tail[end]) == 0x06054B50) break;
    if (end >= tail.size()) return;
    const u32 length = word(&tail[end + 12]), start = word(&tail[end + 16]);
    if (length > 64u << 20) return;
    const std::vector<u8> d = get(start, length);
    for (size_t i = 0; i + 46 <= d.size() && word(&d[i]) == 0x02014B50 && entries_.size() < 100000;) {
        const u32 name = half(&d[i + 28]), skip = half(&d[i + 30]) + half(&d[i + 32]);
        if (i + 46 + name > d.size()) break;
        Entry e{std::string(d.begin() + static_cast<std::ptrdiff_t>(i) + 46, d.begin() + static_cast<std::ptrdiff_t>(i + 46 + name)), false, word(&d[i + 20]), word(&d[i + 24]), word(&d[i + 42]), static_cast<int>(half(&d[i + 10]))};
        const bool secret = half(&d[i + 8]) & 1;
        i += 46 + name + skip;
        std::replace(e.path.begin(), e.path.end(), '\\', '/');
        while (!e.path.empty() && e.path.back() == '/') { e.path.pop_back(); e.folder = true; }
        if (secret || e.path.empty() || e.path[0] == '/' || e.path.find('\0') != std::string::npos || ("/" + e.path + "/").find("/../") != std::string::npos || e.path.find("__MACOSX") != std::string::npos || e.size > 512u << 20) continue;
        entries_.push_back(std::move(e));
    }
}

std::vector<u8> ZipReader::read(const Entry& e) const {
    std::ifstream f(file_, std::ios::binary);
    u8 head[30];
    f.seekg(e.at);
    if (!f.read(reinterpret_cast<char*>(head), 30) || word(head) != 0x04034B50) return {};
    f.seekg(static_cast<std::streamoff>(e.at) + 30 + half(head + 26) + half(head + 28));
    std::vector<u8> in, out;
    for (u32 left = e.packed; left;) { // a bit at a time, as the size may be a lie
        const u32 k = std::min(left, 1u << 20);
        const size_t had = in.size();
        in.resize(had + k);
        if (!f.read(reinterpret_cast<char*>(&in[had]), k)) return {};
        left -= k;
    }
    if (e.method == 0) return in.size() == e.size ? in : std::vector<u8>{};
    if (e.method != 8) return {};
    out.reserve(std::min<size_t>(e.size, in.size() * 8));
    return inflate(in.data(), in.size(), out, e.size) && out.size() == e.size ? out : std::vector<u8>{};
}

} // namespace gpem
