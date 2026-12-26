// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "gp2x_files.h"
#include <algorithm>
#include <ctime>
#include <fstream>
#include <set>
#include <iterator>

namespace gpem {
namespace fs = std::filesystem;

std::string cardPath(const fs::path& relative) {
    const std::u8string s = relative.generic_u8string();
    return "/mnt/sd/" + std::string(s.begin(), s.end());
}


// Is this the top of a memory card, or of a pack made to be one?
bool usualAtTop(std::string name) {
    static const std::set<std::string> usual = {"roms", "games", "emulators", "interpreters", "tools", "autorun.gpu"};
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return usual.count(name) != 0;
}
static bool cardTop(const fs::path& p) {
    std::error_code ec;
    int found = 0, seen = 0;
    for (auto it = fs::directory_iterator(p, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::directory_iterator() && ++seen < 200; it.increment(ec)) {
        const std::u8string u = it->path().filename().u8string();
        found += usualAtTop(std::string(u.begin(), u.end()));
    }
    return found >= 3; // any one or two of them could be anywhere
}

fs::path packTop(const fs::path& folder) {
    fs::path p = folder;
    for (int up = 0; up < 4 && p.has_relative_path(); up++) if (cardTop(p = p.parent_path())) return p;
    return {};
}

// Zips are read as they are.
void addZip(Gp2x& g, const std::shared_ptr<ZipReader>& z, const std::string& at, const std::string& inside) {
    for (const ZipReader::Entry& e : z->entries()) {
        if (e.path.rfind(inside, 0) != 0) continue;
        const std::string to = at + e.path.substr(inside.size());
        if (e.folder) g.os().addFolder(to); else g.os().addFile(to, e.size, [z, e] { return z->read(e); }, true);
    }
}

std::string addProgram(Gp2x& g, const fs::path& program, const std::string& entry, const fs::path& saves, Places& places) {
    if (!entry.empty()) {
        addZip(g, std::make_shared<ZipReader>(program), "/mnt/sd/", "");
        places = {{"/mnt/sd/", saves}};
        addSaves(g, places);
        return "/mnt/sd/" + entry;
    }
    const fs::path file = fs::absolute(program), folder = file.parent_path(), top = packTop(folder);
    const std::string at = top.empty() ? "/mnt/sd/" : cardPath(folder.lexically_relative(top)) + "/";
    addFolder(g, folder, at, true); // first, as there's a limit to how many files there can be
    if (!top.empty()) addFolder(g, top, "/mnt/sd/", true, folder);
    places = {{at, saves}};
    if (at != "/mnt/sd/") places.push_back({"/mnt/sd/", saves / ".card"}); // what it changes outside its own folder
    addSaves(g, places);
    return at + cardPath(file.filename()).substr(8);
}

void addSaves(Gp2x& g, const Places& places) { for (const Place& p : places) addFolder(g, p.saves, p.at, false, p.saves / ".card"); }
void addLibraries(Gp2x& g, const fs::path& folder) { addFolder(g, folder, "/gpem/", true); }

void addInstruments(Gp2x& g, const fs::path& folder) {
    static const std::string home = "/usr/local/lib/timidity";
    addFolder(g, folder, home + "/", true);
    // The places that programs look
    g.os().addLink("/etc/timidity.cfg", home + "/timidity.cfg");
    g.os().addLink("/etc/timidity", home);
    g.os().addLink("/mnt/sd/timidity", home);
}

void addFolder(Gp2x& g, const fs::path& folder, const std::string& at, bool original, const fs::path& except, bool deep) {
    std::error_code ec;
    int count = 0;
    for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e;
        if (it.depth() > 12 || !deep) it.disable_recursion_pending();
        if (it->is_directory(e) && !it->is_symlink(e)) { // some matter even when they're empty
            if (it->path() == except) it.disable_recursion_pending();
            else if (original && deep) g.os().addFolder(at + cardPath(it->path().lexically_relative(folder)).substr(8));
            continue;
        }
        if (!it->is_regular_file(e) || it->is_symlink(e)) continue;
        const u64 size = it->file_size(e);
        if (e || size > 0x7FFFFFFFu) continue;
        const fs::path p = it->path();
        Node::Part part;
        if (size > 16u << 20) part = [p, f = std::make_shared<std::ifstream>()](u64 from, u8* to, size_t n) -> size_t {
            if (!f->is_open()) f->open(p, std::ios::binary);
            f->clear();
            f->seekg(static_cast<std::streamoff>(from));
            f->read(reinterpret_cast<char*>(to), static_cast<std::streamsize>(n));
            return static_cast<size_t>(std::max<std::streamsize>(f->gcount(), 0));
        };
        g.os().addFile(at + cardPath(p.lexically_relative(folder)).substr(8), static_cast<size_t>(size), [p] {
            std::ifstream f(p, std::ios::binary);
            return std::vector<u8>{std::istreambuf_iterator<char>(f), {}};
        }, original || size > 2u << 20, part); // a big one among the saves is a game's own, put there by hand: see outside()
        if (++count >= 20000) break;
    }
}

// The program chose these names, so take only ones that stay in our folder on any system.
static bool safe(const std::string& path) {
    return std::all_of(path.begin(), path.end(), [](char c) { return static_cast<unsigned char>(c) >= 32 && c != '\\' && c != ':'; }) && ("/" + path + "/").find("/../") == std::string::npos;
}

static const Place* nearest(const Places& places, const std::string& path) { // that it's inside
    const Place* in = nullptr;
    for (const Place& p : places) if (path.rfind(p.at, 0) == 0 && (!in || p.at.size() > in->at.size())) in = &p;
    return in;
}

fs::path outside(const Places& places, const std::string& path) {
    const Place* const in = nearest(places, path);
    if (!in || !safe(path)) return {};
    const std::string rel = path.substr(in->at.size());
    return in->saves / fs::path(std::u8string(rel.begin(), rel.end()));
}

bool saveChanges(Gp2x& g, const Places& places) {
    bool ok = true;
    g.os().forEachFile("/mnt/sd", [&](const std::string& path, Node& n) {
        if (!n.changed || n.mounted) return;
        const Place* const in = nearest(places, path);
        if (!in) return;
        const std::string rel = path.substr(in->at.size());
        if (!safe(rel)) return;
        const fs::path to = in->saves / fs::path(std::u8string(rel.begin(), rel.end()));
        fs::path tmp = to;
        tmp += ".tmp"; // so that a crash can't leave half a save
        std::error_code ec;
        fs::create_directories(to.parent_path(), ec);
        const std::vector<u8>& d = n.bytes();
        { std::ofstream f(tmp, std::ios::binary); f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size())); if (!f) { ok = false; return; } }
        fs::rename(tmp, to, ec);
        if (ec) ok = false; else n.changed = false;
    });
    for (const Place& p : places) if (!p.follow.empty()) { // what's been removed there goes from here too
        std::vector<fs::path> gone;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(p.saves / p.follow, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code e;
            if (it->is_regular_file(e) && !g.os().find(p.at + cardPath(it->path().lexically_relative(p.saves)).substr(8))) gone.push_back(it->path());
        }
        for (const fs::path& f : gone) fs::remove(f, ec);
    }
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
