// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Sets up GMenu2X, the GP2X's menu here: puts the programs on the card, and links to them in
// the section each belongs in. The links are the user's from then on, to change or remove.
#include "gp2x_files.h"
#include <algorithm>
#include <map>
#include <set>

namespace gpem {
namespace fs = std::filesystem;

static std::string lower(std::string s) { for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
static std::string text(const fs::path& p) { const std::u8string s = p.generic_u8string(); return {s.begin(), s.end()}; }
static std::string nameOf(const std::string& path) { return path.substr(path.rfind('/') + 1); }
static std::string stem(const std::string& name) { return name.substr(0, name.rfind('.')); }

bool isProgram(const std::string& name) {
    const std::string n = lower(nameOf(name));
    if (("/" + lower(name)).find("/scripts/") != std::string::npos) return false; // other menus' own
    return n.ends_with(".gpe") || (n.ends_with(".gpu") && n != "autorun.gpu");
}

static const char* const GAMES = "games";
static const char* const EMULATORS = "emulators";
static const char* const ENGINES = "interpreters";
static const char* const TOOLS = "applications";

// Programs whose file names don't say enough. An empty title means it's no use in a menu.
struct Known { const char* title; const char* about; const char* section; };
static const std::map<std::string, Known>& known() {
    static const std::map<std::string, Known> k = {
        {"animatch", {"Animatch", "Match three animals", GAMES}}, {"blix2x", {"Blix2x", "Slide the blocks", GAMES}}, {"chess2x", {"Chess2x", "Chess", GAMES}},
        {"doukutsu", {"Cave Story", "Doukutsu Monogatari", GAMES}}, {"drill2x", {"Drill2x", "Dig before the air runs out", GAMES}}, {"egoboo", {"Egoboo", "3D dungeon crawler", GAMES}},
        {"egoboo_safe", {"", "", GAMES}}, {"cpu_speed", {"", "", TOOLS}}, {"mame_vm", {"", "", EMULATORS}}, {"flobopuyo", {"FloboPuyo", "Falling blobs", GAMES}},
        {"freecell", {"Freecell", "Card game", GAMES}}, {"frozen2x", {"Frozen Bubble", "Bubble shooter", GAMES}}, {"gamenwatch", {"Game n Watch", "Handheld LCD game", GAMES}},
        {"ghostpix", {"Ghostpix", "Picture puzzles", GAMES}}, {"gpfrontier", {"Frontier", "Space trading and flight", GAMES}}, {"heroes", {"Heroes", "Snakes that leave trails", GAMES}},
        {"jumpnbump", {"Jump n Bump", "Rabbits, to be bounced on", GAMES}}, {"nethack", {"NetHack", "Dungeon crawler", GAMES}}, {"noiz2sa", {"Noiz2sa", "Abstract shooter", GAMES}},
        {"noiz2sa_insane", {"Noiz2sa fast", "Abstract shooter, at an insane speed", GAMES}}, {"ruckman", {"Ruck-Man", "Maze chase", GAMES}}, {"snake2x", {"Snake2x", "Snake", GAMES}},
        {"sokoban", {"Sokoban", "Push the boxes", GAMES}}, {"solitaire2x", {"Solitaire2x", "Card game", GAMES}}, {"spout", {"Spout", "Dig upwards with your exhaust", GAMES}},
        {"sqdef", {"Sqdef", "Tower defence", GAMES}}, {"squaresliding", {"Squaresliding", "Number puzzle", GAMES}}, {"stris", {"S-Tris 2", "Falling blocks", GAMES}},
        {"supertux", {"SuperTux", "Platform game", GAMES}}, {"thruster", {"Thruster", "Steer through the gaps", GAMES}}, {"tilematch", {"Tilematch", "Match three tiles", GAMES}},
        {"vektar", {"Vektar", "Shooter", GAMES}}, {"barrage", {"Barrage", "Shooting gallery", GAMES}},
        {"quake", {"Quake", "Needs id1/pak0.pak", ENGINES}}, {"lcdletterbox", {"", "", ENGINES}}, {"tvletterbox", {"", "", ENGINES}}, {"ntsc", {"", "", ENGINES}}, {"pal", {"", "", ENGINES}}, {"widescreen", {"", "", ENGINES}},
        {"beat2x", {"Beat2x", "Dance to the music, with your thumbs", ENGINES}}, {"duke3d", {"Duke Nukem 3D", "Needs duke3d.grp", ENGINES}}, {"hexen2x", {"Hexen", "Needs hexen.wad", ENGINES}},
        {"hexen2x_wad1.0", {"Hexen demo", "Needs the demo's hexen.wad", ENGINES}}, {"openbor", {"OpenBOR", "Beat 'em ups", ENGINES}}, {"openjazzgp2x", {"OpenJazz", "Needs Jazz Jackrabbit's files", ENGINES}},
        {"prboom", {"PrBoom", "Doom: needs a WAD", ENGINES}}, {"another", {"Another World", "Needs the game's files", ENGINES}}, {"rott", {"Rise of the Triad", "Needs darkwar.wad", ENGINES}},
        {"rottshare", {"ROTT demo", "Rise of the Triad: needs huntbgin.wad", ENGINES}}, {"scummvm", {"ScummVM", "Point and click adventures", ENGINES}},
        {"gp2x2600", {"Atari 2600", "GP2X-2600", EMULATORS}}, {"gp2x7800", {"Atari 7800", "GP2X-7800", EMULATORS}}, {"uae4all", {"Amiga", "UAE4ALL: needs kick.rom", EMULATORS}}, {"uae4all-tweak", {"Amiga (fast)", "UAE4ALL at 266 MHz: needs kick.rom", EMULATORS}},
        {"outcast", {"Atari ST", "OutcaST: needs a TOS ROM", EMULATORS}}, {"gp2xcolem", {"ColecoVision", "GP2X-Colem", EMULATORS}}, {"cps2run", {"CPS-2 arcade", "CPS2EMU", EMULATORS}}, {"fbacapex", {"FBA2x arcade", "Final Burn Alpha", EMULATORS}},
        {"gnuboy2x", {"Gnuboy2x", "Game Boy", EMULATORS}}, {"lemonboy2x", {"Lemonboy2x", "Game Boy", EMULATORS}}, {"gpsp", {"gpSP", "Game Boy Advance: needs gba_bios.bin", EMULATORS}}, {"mame", {"MAME", "Arcade", EMULATORS}},
        {"picodrive", {"PicoDrive", "Mega Drive and Mega-CD", EMULATORS}}, {"gp2xmsx", {"MSX", "GP2X-MSX", EMULATORS}}, {"rage2x", {"Neo Geo", "GnGeo2x, with Rage2x", EMULATORS}}, {"gpfce", {"GPFCE", "NES", EMULATORS}},
        {"psx4all", {"PSX4ALL", "PlayStation", EMULATORS}}, {"pocketsnes", {"PocketSNES", "Super Nintendo", EMULATORS}}, {"pocketsnes_fast", {"PocketSNES fast", "Super Nintendo", EMULATORS}},
        {"psnes_compatible", {"PSNES 7", "Super Nintendo, the most compatible", EMULATORS}}, {"psnes_fast", {"PSNES 7 fast", "Super Nintendo", EMULATORS}}, {"squidgesnes", {"SquidgeSNES", "Super Nintendo", EMULATORS}},
        {"battest", {"Battery test", "With something to look at", TOOLS}}, {"gmu", {"Gmu", "Music player", TOOLS}}, {"gmu-configuration", {"Gmu setup", "Music player's settings", TOOLS}}, {"gp2xmb", {"GP2XMB", "Another menu", TOOLS}},
        {"gipiix", {"Gipiix", "Another menu", TOOLS}}, {"gmenu2x", {"", "", TOOLS}}, {"gp2xwrite", {"GP2X Write", "Text editor", TOOLS}}, {"mp2x", {"Mp2x", "Video player", TOOLS}}, {"oldplay", {"Oldplay", "Plays old computers' music", TOOLS}},
        {"pdfview", {"PDF viewer", "", TOOLS}}, {"pocketflash", {"PocketFlash", "Flash player", TOOLS}}, {"termula2x", {"Termula2x", "Terminal", TOOLS}}};
    return k;
}

static std::string sectionOf(const std::string& path) { // by the folders it's in, then by name
    const std::string p = "/" + lower(path);
    for (const auto& [in, section] : std::initializer_list<std::pair<const char*, const char*>>{{"/emulators/", EMULATORS}, {"/emulator/", EMULATORS}, {"/emus/", EMULATORS}, {"/interpreters/", ENGINES}, {"/games/", GAMES}, {"/tools/", TOOLS}, {"/applications/", TOOLS}, {"/apps/", TOOLS}, {"/utilities/", TOOLS}})
        if (p.find(in) != std::string::npos) return section;
    const std::string n = stem(nameOf(p));
    if (const auto k = known().find(n); k != known().end()) return k->second.section;
    const auto has = [&](std::initializer_list<const char*> parts) { return std::any_of(parts.begin(), parts.end(), [&](const char* x) { return n.find(x) != std::string::npos; }); };
    if (has({"snes", "nes2x", "gpfce", "gnuboy", "gameboy", "gngeo", "mame", "fba", "pico", "drmd", "uae", "msx", "psx", "vice", "x64", "spectrum", "fuse", "zx", "cpc", "atari", "2600", "7800", "lynx", "handy", "race", "wonder", "gg2x", "smsgg", "sms", "coleco", "pce", "hugo", "beeb", "oric", "dosbox", "emu", "st2x", "hatari", "castaway", "thom", "intv", "odyssey", "vectrex", "vecx", "neocd", "gpsp"})) return EMULATORS;
    if (has({"doom", "duke", "quake", "hexen", "heretic", "wolf", "scumm", "openbor", "rott", "dosdoom", "exult", "sarien", "frotz", "descent"})) return ENGINES;
    return p.ends_with(".gpu") || has({"menu", "player", "view", "read", "explor", "config", "setup", "test", "clock", "speed", "tool", "comm", "edit", "calc"}) ? TOOLS : GAMES;
}

// GMenu2X finds a picture that's named as the program is. Otherwise, one beside it that's icon-sized.
static std::string iconOf(Gp2x& g, const std::string& at) {
    const std::string folder = at.substr(0, at.rfind('/'));
    if (g.os().find(folder + "/" + stem(nameOf(at)) + ".png")) return "";
    std::string icon;
    if (const NodePtr n = g.os().find(folder)) for (const auto& [name, c] : n->children) {
        if (c->kind != Node::FILE || !lower(name).ends_with(".png") || c->length() < 24 || c->length() > 16384) continue;
        const std::vector<u8>& d = c->bytes(); // width and height come first
        if (d.size() < 24 || d[16] || d[17] || d[18] || d[20] || d[21] || d[22] || d[19] < 24 || d[19] > 32 || d[23] < 24 || d[23] > 32) continue;
        if (!icon.empty()) return ""; // which one?
        icon = folder + "/" + name;
    }
    return icon;
}

static std::string titleOf(const std::string& path) {
    static const std::set<std::string> vague = {"start", "run", "game", "main", "launch", "play", "gp2x", "test"};
    std::string t = stem(nameOf(path));
    const size_t folder = path.rfind('/');
    if (vague.count(lower(t)) && folder != std::string::npos && folder > 0) t = nameOf(path.substr(0, folder));
    for (char& c : t) if (c == '_' || c == '=') c = ' ';
    if (!t.empty()) t[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(t[0])));
    return t;
}

// Folders where things land for no reason but convenience: a program in one goes by itself,
// with only the files beside it.
static bool dump(const fs::path& folder, const fs::path& ours) {
    const std::string n = lower(text(folder.filename()));
    return folder == ours || n == "download" || n == "downloads" || n == "documents" || n == "desktop" || n == "0" || std::distance(folder.begin(), folder.end()) < 4;
}

Places addMenu(Gp2x& g, const fs::path& menu, const fs::path& saves, const std::vector<Found>& programs) {
    Places places;
    struct Program { std::string at, from; u64 size; }; // from: its path as it was found, to sort it by
    std::vector<Program> on;
    std::set<std::string> used = {"gmenu2x", "roms"};
    bool top = false; // something is at the top of the card
    const auto place = [&](std::string name) { // a folder of its own
        if (name.empty()) name = "gp2x";
        std::string n = name;
        for (int i = 2; !used.insert(lower(n)).second; i++) n = name + "-" + std::to_string(i);
        return "/mnt/sd/" + n + "/";
    };
    std::map<fs::path, std::vector<Found>> zips;
    std::map<fs::path, std::vector<fs::path>> folders;
    for (const Found& f : programs) if (f.entry.empty()) folders[f.file.parent_path()].push_back(f.file); else zips[f.file].push_back(f);

    // What's mounted where: packs first, as the first of them gets the top of the card
    std::map<fs::path, std::string> mounted;
    std::map<fs::path, fs::path> packs;
    for (const auto& [folder, files] : folders) if (const fs::path p = packTop(folder); !p.empty()) packs[folder] = p;
    for (const auto& [folder, p] : packs) if (!mounted.count(p)) {
        mounted[p] = top ? place(text(p.filename())) : "/mnt/sd/";
        if (!top) { std::error_code ec; for (const auto& e : fs::directory_iterator(p, ec)) used.insert(lower(text(e.path().filename()))); }
        top = true;
        addFolder(g, p, mounted[p], true);
    }
    for (const auto& [file, inside] : zips) {
        const auto z = std::make_shared<ZipReader>(file);
        if (z->entries().empty()) continue;
        std::string wrap = z->entries()[0].path.substr(0, z->entries()[0].path.find('/')) + "/"; // one folder round it all
        for (const auto& e : z->entries()) if ((e.path + "/").rfind(wrap, 0) != 0 || (e.path + "/" == wrap && !e.folder)) { wrap.clear(); break; }
        std::set<std::string> first;
        for (const auto& e : z->entries()) if (e.path.size() > wrap.size()) first.insert(e.path.substr(wrap.size(), e.path.find('/', wrap.size()) - wrap.size()));
        const std::string name = stem(text(file.filename()));
        const bool pack = !top && std::count_if(first.begin(), first.end(), usualAtTop) >= 3;
        const std::string at = pack ? "/mnt/sd/" : place(name);
        if (pack) { top = true; for (const std::string& f : first) used.insert(lower(f)); }
        addZip(g, z, at, wrap);
        const fs::path keep = saves / fs::path(std::u8string(name.begin(), name.end()));
        places.push_back({at, wrap.empty() ? keep : keep / fs::path(std::u8string(wrap.begin(), wrap.end() - 1))}); // as when it's opened by itself
        for (const Found& f : inside) for (const auto& e : z->entries()) if (e.path == f.entry) on.push_back({at + e.path.substr(wrap.size()), name + "/" + e.path, e.size});
    }
    for (const auto& [folder, files] : folders) { // in order, so a folder comes before those in it
        std::string at;
        for (fs::path p = folder; p.has_relative_path(); p = p.parent_path()) if (const auto m = mounted.find(p); m != mounted.end()) { at = p == folder ? m->second : m->second + cardPath(folder.lexically_relative(p)).substr(8) + "/"; break; }
        const bool alone = at.empty() && dump(folder, saves.parent_path());
        if (at.empty()) {
            at = place(text(folder.filename()));
            addFolder(g, folder, at, true, {}, !alone);
            if (!alone) mounted[folder] = at;
        }
        if (std::none_of(places.begin(), places.end(), [&](const Place& p) { return p.at == at; })) places.push_back({at, saves / folder.filename()});
        for (const fs::path& f : files) { std::error_code ec; on.push_back({at + text(f.filename()), text(folder.parent_path().filename() / folder.filename()) + "/" + text(f.filename()), fs::file_size(f, ec)}); }
    }
    const std::string home = "/mnt/sd/gmenu2x/";
    addFolder(g, menu, home, true);
    places.push_back({home, saves / "GMenu2X", "sections"});
    if (std::none_of(places.begin(), places.end(), [](const Place& p) { return p.at == "/mnt/sd/"; })) places.push_back({"/mnt/sd/", saves / "GMenu2X" / ".card"});
    addSaves(g, places);

    // Links to what it hasn't seen before
    const auto write = [&](const std::string& path, const std::string& s) { g.os().addFile(path, std::vector<u8>(s.begin(), s.end()))->changed = true; };
    std::string seen;
    if (const NodePtr n = g.os().find(home + ".seen")) seen.assign(n->bytes().begin(), n->bytes().end());
    const std::string before = seen;
    for (const char* s : {TOOLS, EMULATORS, GAMES, "settings"}) g.os().addFolder(home + "sections/" + s);
    std::sort(on.begin(), on.end(), [](const Program& a, const Program& b) { return a.at.size() != b.at.size() ? a.at.size() < b.at.size() : a.at < b.at; });
    // The 3D games were slow going at 200 MHz, the more so with music, and this is what people did
    // about it. Links that have a speed set keep it.
    static const std::set<std::string> heavy = {"duke3d", "quake", "prboom", "hexen2x", "hexen2x_wad1.0", "rott", "rottshare"};
    std::set<std::pair<std::string, u64>> had; // the same program twice over, say in its zip and out of it
    for (const Program& p : on) {
        const std::string file = lower(stem(nameOf(p.at)));
        if (!had.insert({file, p.size}).second) continue;
        if (("\n" + seen).find("\n" + p.at + "\n") != std::string::npos) {
            if (!heavy.count(file)) continue;
            if (const NodePtr n = g.os().find(home + "sections/" + sectionOf(p.from) + "/" + known().at(file).title); n && n->kind == Node::FILE) {
                std::string s(n->bytes().begin(), n->bytes().end());
                if (s.find("exec=" + p.at + "\n") != std::string::npos && s.find("clock=") == std::string::npos) { s += "clock=266\n"; n->toWrite().assign(s.begin(), s.end()); }
            }
            continue;
        }
        seen += p.at + "\n";
        const auto k = known().find(file);
        const std::string title = k != known().end() ? k->second.title : titleOf(p.from), about = k != known().end() ? k->second.about : "";
        if (title.empty()) continue;
        const std::string icon = iconOf(g, p.at);
        const std::string in = home + "sections/" + sectionOf(p.from) + "/";
        std::string link = in + title;
        std::replace(link.begin() + static_cast<std::ptrdiff_t>(in.size()), link.end(), '/', '-');
        for (int i = 2; g.os().find(link); i++) link = in + title + " " + std::to_string(i);
        write(link, "title=" + link.substr(in.size()) + "\n" + (about.empty() ? "" : "description=" + about + "\n") + (icon.empty() ? "" : "icon=" + icon + "\n") + "exec=" + p.at + "\n" + (heavy.count(file) ? "clock=266\n" : ""));
    }
    if (seen != before) write(home + ".seen", seen);
    if (!g.os().find(home + "gmenu2x.conf")) write(home + "gmenu2x.conf", "saveSelection=1\nsection=2\nglobalVolume=100\n"); // section: the games
    g.os().setMenu(home + "gmenu2x");
    return places;
}

std::vector<Found> findPrograms(const fs::path& folder) {
    std::vector<Found> found;
    std::error_code ec;
    int left = 200000;
    for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator() && left-- > 0; it.increment(ec)) {
        std::error_code e;
        const std::string name = text(it->path().filename());
        if (it.depth() > 8 || name[0] == '.') { if (it->is_directory(e)) it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(e)) continue;
        if (isProgram(text(it->path()))) found.push_back({fs::absolute(it->path()), ""});
        else if (lower(name).ends_with(".zip")) {
            const ZipReader zip(it->path());
            for (const auto& z : zip.entries()) if (!z.folder && isProgram(z.path)) found.push_back({fs::absolute(it->path()), z.path});
        }
    }
    return found;
}

} // namespace gpem
