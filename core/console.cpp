// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "console.h"
#include "consoles/atari2600.h"
#include "consoles/coleco.h"
#include "consoles/dmg.h"
#include "consoles/gamate.h"
#include "consoles/gamecom.h"
#include "consoles/gba.h"
#include "consoles/lynx.h"
#include "consoles/megadrive.h"
#include "consoles/neogeopocket.h"
#include "consoles/nes.h"
#include "consoles/pcengine.h"
#include "consoles/pokemonmini.h"
#include "consoles/sega8.h"
#include "consoles/snes.h"
#include "consoles/supervision.h"
#include "consoles/wonderswan.h"
#include "state.h"
#include <cctype>
#include <map>

namespace gpem {

const std::vector<ConsoleType>& consoleTypes() {
    static const char* const FLAT = "X Y1,R Y2,Y Y3,L Y4"; // a WonderSwan's, unless it's on its end
    static const char* const COLOUR = "Game Boy Color";
    static const std::vector<ConsoleType> all = {
        {Coleco::NAME, "Coleco, 1982", "Built in: Kilobyte Console has its own, which is enough for homebrew", "A Fire R,B Fire L", ".col ", Coleco::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Coleco>(std::move(d)); },
            "Most of the games that were sold need Coleco's: a file of 8 KB, often called coleco.rom. Choose it with Open game"},
        {"SG-1000", "Sega, 1983", "None: this console never had one", "A 2,B 1,START Pause", ".sg ", [](const std::vector<u8>&) { return false; }, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Sega8>(std::move(d), Sega8::FIRST); }}, // nothing in them says so
        {"NES", "Nintendo, 1985", "None: this console never had one", "", ".nes ", Nes::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Nes>(std::move(d)); }},
        {"Master System", "Sega, 1986", "None needed: games start without it", "A 2,B 1,START Pause", ".sms ", Sega8::mineMaster, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Sega8>(std::move(d), Sega8::MASTER); }},
        {"PC Engine", "NEC, 1987", "None: only its CD drive has one", "A I,B II,START Run", ".pce ", PcEngine::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<PcEngine>(std::move(d)); }},
        {"Mega Drive", "Sega, 1988", "None needed: games start without it", "SELECT Mode", ".md .gen .smd ", MegaDrive::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<MegaDrive>(std::move(d)); }},
        {"Atari Lynx", "Atari, 1989", "Built in: Kilobyte Console has its own", "L Option 1,R Option 2,START Pause", ".lnx .lyx .o ", Lynx::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Lynx>(std::move(d)); }},
        {"Game Boy", "Nintendo, 1989", "None needed: games start without it", "", ".gb ", Dmg::mineGameBoy, [](std::vector<u8> d) -> std::unique_ptr<Console> { const bool c = Dmg::onlyColour(d); return std::make_unique<Dmg>(std::move(d), c ? Dmg::COLOUR : Dmg::GAMEBOY); }},
        {Snes::NAME, "Nintendo, 1990", "Built in: Kilobyte Console does its job", "", ".sfc .fig .swc ", Snes::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Snes>(std::move(d)); }},
        {"Gamate", "Bit Corporation, 1990", "Built in: Kilobyte Console has its own", "", ".gam ", Gamate::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Gamate>(std::move(d)); }},
        {"Game Gear", "Sega, 1990", "None needed: games start without it", "A 2,B 1", ".gg ", Sega8::mineGear, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Sega8>(std::move(d), Sega8::GEAR); }},
        {"Watara Supervision", "Watara, 1992", "None: this console never had one", "", ".sv ", Supervision::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Supervision>(std::move(d)); }},
        {"Mega Duck", "Creatronic, 1993", "None: this console never had one", "", ".duck .md1 .md2 ", Dmg::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Dmg>(std::move(d), Dmg::DUCK); }},
        {GameCom::NAME, "Tiger, 1997", "Built in: COMplete's open BIOS", "X C,Y D,START Pause,SELECT Menu,L Sound", ".tgc ", GameCom::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<GameCom>(std::move(d)); },
            "Tiger's own can be used too, if you have it: two .bin files, of 4 KB and 256 KB. Choose each with Open game", true},
        {"Neo Geo Pocket", "SNK, 1998", "Built in: Kilobyte Console has its own", "START Option", ".ngp ", NeoGeoPocket::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<NeoGeoPocket>(std::move(d), false); }},
        {COLOUR, "Nintendo, 1998", "None needed: games start without it", "", ".gbc .cgb ", Dmg::mineColour, [](std::vector<u8> d) -> std::unique_ptr<Console> { const bool c = Dmg::mineColour(d); return std::make_unique<Dmg>(std::move(d), c ? Dmg::COLOUR : Dmg::GAMEBOY); }},
        {"WonderSwan", "Bandai, 1999", "None needed: games start without it", FLAT, ".ws ", WonderSwan::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<WonderSwan>(std::move(d), false); }},
        {"Neo Geo Pocket Color", "SNK, 1999", "Built in: Kilobyte Console has its own", "START Option", ".ngc .ngpc ", NeoGeoPocket::mineColour, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<NeoGeoPocket>(std::move(d), true); }},
        {"WonderSwan Color", "Bandai, 2000", "None needed: games start without it", FLAT, ".wsc ", WonderSwan::mineColour, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<WonderSwan>(std::move(d), true); }},
        {Gba::NAME, "Nintendo, 2001", "Built in: Kilobyte Console has its own", "", ".gba .agb ", Gba::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Gba>(std::move(d)); },
            "Nintendo's own can be used too, if you have it: a file of 16 KB, often called gba_bios.bin. Choose it with Open game"},
        {"Pokemon Mini", "Nintendo, 2001", "Built in: FreeBIOS, by Team Pokeme", "R C,L Shake,START Power", ".min ", PokemonMini::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<PokemonMini>(std::move(d)); }},
        // Last, as there's the least to know its by
        {Atari2600::NAME, "Atari, 1977", "None: this console never had one", "A Fire,B Fire,START Reset,SELECT Select,L Hard 1,R Hard 2,X Paddles", ".a26 ", Atari2600::mine, [](std::vector<u8> d) -> std::unique_ptr<Console> { return std::make_unique<Atari2600>(std::move(d)); }},
    };
    return all;
}

namespace {
struct Part { const char* console; size_t size; u32 crc; };
constexpr Part PARTS[] = {{GameCom::NAME, 0x1000, 0xA0CEC361}, {GameCom::NAME, 0x40000, 0xE235A589}, {Coleco::NAME, 0x2000, 0x3AA93EF3}, {Gba::NAME, 0x4000, 0x81977335}}; // in the order that they go
struct Given { std::map<size_t, std::vector<u8>> parts; std::vector<u8> all; bool wanted = true; };
std::map<std::string, Given>& given() { static std::map<std::string, Given> g; return g; }
u32 crc32(const std::vector<u8>& d) {
    u32 c = ~0u;
    for (u8 b : d) { c ^= b; for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0); }
    return ~c;
}
}
const char* giveBios(const std::vector<u8>& d) {
    for (size_t i = 0; i < std::size(PARTS); i++) {
        if (d.size() != PARTS[i].size || crc32(d) != PARTS[i].crc) continue;
        Given& g = given()[PARTS[i].console];
        if (!g.all.empty()) return PARTS[i].console; // it's here, and may be in use
        g.parts[i] = d;
        size_t wants = 0;
        for (const Part& p : PARTS) wants += p.console == PARTS[i].console;
        if (g.parts.size() == wants) for (const auto& [n, p] : g.parts) g.all.insert(g.all.end(), p.begin(), p.end());
        return PARTS[i].console;
    }
    return "";
}
bool hasBios(const std::string& console) { return !given()[console].all.empty(); }
const std::vector<u8>* givenBios(const std::string& console) { const Given& g = given()[console]; return g.wanted && !g.all.empty() ? &g.all : nullptr; }
void preferBios(const std::string& console, bool theirs) { given()[console].wanted = theirs; }

static std::string extension(const std::string& name) {
    const size_t dot = name.rfind('.');
    std::string e = dot == std::string::npos ? "" : name.substr(dot);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}
const ConsoleType* consoleFor(const std::string& name) {
    const std::string e = extension(name);
    if (e == ".md") for (const char* note : {"README.md", "readme.md", "Readme.md", "CHANGELOG.md", "LICENSE.md"}) if (const size_t n = std::strlen(note); name.size() >= n && !name.compare(name.size() - n, n, note)) return nullptr; // that's for people to read
    if (e.size() > 1) for (const ConsoleType& t : consoleTypes()) if (std::string(t.extensions).find(e + " ") != std::string::npos) return &t;
    return nullptr;
}
const ConsoleType* consoleFor(const std::string& name, const std::vector<u8>& d, const std::string& likely) {
    if (d.empty()) return nullptr;
    if (const ConsoleType* t = consoleFor(name)) {
        // Many of the Game Boy's are in colour on a Color, and the name doesn't say. They're for that, unless it's the Game Boy that was asked for
        if (std::string(t->name) == "Game Boy" && Dmg::mineColour(d) && (likely != t->name || Dmg::onlyColour(d))) for (const ConsoleType& c : consoleTypes()) if (c.mine == Dmg::mineColour) return &c;
        return t;
    }
    if (const std::string e = extension(name); e != ".bin" && e != ".rom" && e != ".smc") return nullptr;
    const ConsoleType* guess = nullptr;
    for (const ConsoleType& t : consoleTypes()) if (t.name == likely) { if (t.mine(d)) return &t; guess = &t; }
    if (Dmg::mineColour(d)) for (const ConsoleType& t : consoleTypes()) if (t.mine == Dmg::mineColour) return &t;
    for (const ConsoleType& t : consoleTypes()) if (t.mine(d)) return &t;
    return guess;
}

static u64 hash(const u8* p, size_t n) {
    u64 h = 0xCBF29CE484222325u;
    for (; n >= 8; p += 8, n -= 8) { u64 w; std::memcpy(&w, p, 8); h = (h ^ w) * 0x100000001B3u; h ^= h >> 29; }
    while (n--) h = (h ^ *p++) * 0x100000001B3u;
    return h;
}

Console::Console(int w, int h, const std::vector<u8>& cartridge) : width_(w), height_(h), frame_(static_cast<size_t>(w) * static_cast<size_t>(h)), rom_(cartridge), id_(hash(cartridge.data(), cartridge.size())) {}

// Header: name and version, the cartridge, and a check on what follows.
static const char NAME[8] = {'K', 'C', 'o', 'n', 'S', 't', 'a', '1'};
static constexpr size_t HEADER = 24;

std::vector<u8> Console::saveState() {
    StateWriter w;
    w(NAME);
    w(id_);
    w(u64(0));
    save(w);
    w.block(reinterpret_cast<const u8*>(frame_.data()), frame_.size() * sizeof(u32));
    const u64 check = hash(w.out.data() + HEADER, w.out.size() - HEADER);
    std::memcpy(&w.out[16], &check, 8);
    return std::move(w.out);
}

Console::Load Console::loadState(const std::vector<u8>& d) {
    if (d.size() < HEADER || std::memcmp(d.data(), NAME, 8)) return Load::Bad;
    u64 id, check;
    std::memcpy(&id, &d[8], 8);
    std::memcpy(&check, &d[16], 8);
    if (check != hash(d.data() + HEADER, d.size() - HEADER)) return Load::Bad;
    if (id != id_) return Load::OtherGame;
    const std::vector<u8> before = saveState();
    const auto read = [&](const std::vector<u8>& from) {
        StateReader r(from.data() + HEADER, from.size() - HEADER);
        load(r);
        r.block(reinterpret_cast<u8*>(frame_.data()), frame_.size() * sizeof(u32));
        return r.finished();
    };
    const bool good = read(d);
    if (!good) read(before);
    audio_.clear();
    return good ? Load::Done : Load::Bad;
}

} // namespace gpem
