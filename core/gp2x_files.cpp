// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gp2x_files.h"
#include <algorithm>
#include <ctime>
#include <fstream>
#include <iterator>

namespace gpem {
namespace fs = std::filesystem;

static void addFolder(Gp2x& g, const fs::path& folder, const std::string& at, bool original);

std::string cardPath(const fs::path& relative) {
    const std::u8string s = relative.generic_u8string();
    return "/mnt/sd/" + std::string(s.begin(), s.end());
}

void addFolder(Gp2x& g, const fs::path& folder) { addFolder(g, folder, "/mnt/sd/", true); }
void addSaves(Gp2x& g, const fs::path& saves) { addFolder(g, saves, "/mnt/sd/", false); }
void addLibraries(Gp2x& g, const fs::path& folder) { addFolder(g, folder, "/gpem/", true); }

static void addFolder(Gp2x& g, const fs::path& folder, const std::string& at, bool original) {
    std::error_code ec;
    int count = 0;
    for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e;
        if (it.depth() > 12) it.disable_recursion_pending();
        if (!it->is_regular_file(e) || it->is_symlink(e)) continue;
        const u64 size = it->file_size(e);
        if (e || size > 512u << 20) continue;
        const fs::path p = it->path();
        g.os().addFile(at + cardPath(p.lexically_relative(folder)).substr(8), static_cast<size_t>(size), [p] {
            std::ifstream f(p, std::ios::binary);
            return std::vector<u8>{std::istreambuf_iterator<char>(f), {}};
        }, original);
        if (++count >= 20000) break;
    }
}

// The program chose these names, so take only ones that stay in our folder on any system.
static bool safe(const std::string& path) {
    return std::all_of(path.begin(), path.end(), [](char c) { return static_cast<unsigned char>(c) >= 32 && c != '\\' && c != ':'; }) && ("/" + path + "/").find("/../") == std::string::npos;
}

bool saveChanges(Gp2x& g, const fs::path& saves) {
    bool ok = true;
    g.os().forEachFile("/mnt/sd", [&](const std::string& path, Node& n) {
        if (!n.changed) return;
        const std::string rel = path.substr(8);
        if (!safe(rel)) return;
        const fs::path to = saves / fs::path(std::u8string(rel.begin(), rel.end()));
        fs::path tmp = to;
        tmp += ".tmp"; // so that a crash can't leave half a save
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        const std::vector<u8>& d = n.bytes();
        { std::ofstream f(tmp, std::ios::binary); f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size())); if (!f) { ok = false; return; } }
        fs::rename(tmp, to, ec);
        if (ec) ok = false; else n.changed = false;
    });
    return ok;
}

s64 localTime() {
    const std::time_t t = std::time(nullptr);
    const std::tm* l = std::localtime(&t);
    if (!l) return static_cast<s64>(t);
    const s64 y = l->tm_year + 1900 - (l->tm_mon < 2), m = (l->tm_mon + 10) % 12, era = y / 400, yoe = y - era * 400;
    const s64 days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + (153 * m + 2) / 5 + l->tm_mday - 1 - 719468;
    return days * 86400 + l->tm_hour * 3600 + l->tm_min * 60 + l->tm_sec;
}

} // namespace gpem
