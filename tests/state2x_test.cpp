// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A GP2X restored from a state must carry on exactly as the original did, and no state, however
// broken, may do harm. Args: folder, program in it, [frames to run first, how many broken states]
#include "../core/gp2x_files.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
using namespace gpem;
static std::vector<int16_t> run(Gp2x& g, int from, int to) {
    std::vector<int16_t> sound;
    for (int f = from; f < to; f++) {
        g.setButtons((f % 97) < 8 ? Gp2x::B : (f % 61) < 20 ? Gp2x::RIGHT : (f % 143) < 8 ? Gp2x::START : 0);
        g.setTouch((f % 50) < 10, f % 320, f % 240);
        g.runFrame();
        sound.insert(sound.end(), g.audio().begin(), g.audio().end());
        g.audio().clear();
    }
    return sound;
}
static u64 hash(const u8* p, size_t n) { // as gp2x_state.cpp has it
    u64 h = 0xCBF29CE484222325u;
    for (; n >= 8; p += 8, n -= 8) { u64 w; std::memcpy(&w, p, 8); h = (h ^ w) * 0x100000001B3u; h ^= h >> 29; }
    while (n--) h = (h ^ *p++) * 0x100000001B3u;
    return h;
}
// The program; or, with GPEM_MENU, the menu with all that's in the folder, and the first game started from it
static std::string add(Gp2x& g, char** argv, const std::filesystem::path& saves, Places& places) {
    if (const char* menu = std::getenv("GPEM_MENU")) { places = addMenu(g, menu, saves, findPrograms(argv[1])); return g.os().menu(); }
    return addProgram(g, std::filesystem::path(argv[1]) / argv[2], "", saves, places);
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const int first = argc > 3 ? std::atoi(argv[3]) : 100, broken = argc > 4 ? std::atoi(argv[4]) : 0;
    auto make = [&](bool files) {
        auto g = std::make_unique<Gp2x>();
        if (std::getenv("GPEM_INTERPRET")) g->useRecompiler(false);
        if (const char* libs = std::getenv("GPEM_LIBS")) addLibraries(*g, libs);
        if (files) { Places p; g->start(add(*g, argv, "", p)); }
        return g;
    };
    auto a = make(true), b = make(true), empty = make(false);
    run(*a, 0, first);
    const std::vector<u8> s = a->saveState();
    if (s.empty()) { std::printf("not running: %s\n", a->problem().c_str()); return 1; }
    const auto heard = run(*a, first, first + 150);
    if (b->loadState(s) != Gp2x::Load::Done) { std::puts("state refused"); return 1; }
    if (b->saveState() != s) { std::puts("changed by loading"); return 1; }
    const auto heardAgain = run(*b, first, first + 150);
    const std::vector<u8> x = a->saveState(), y = b->saveState();
    std::vector<u8> bad = s;
    bad[bad.size() / 2] ^= 1;
    if (b->loadState(bad) != Gp2x::Load::Bad || b->loadState({s.begin(), s.begin() + 5000}) != Gp2x::Load::Bad || b->saveState() != y) { std::puts("damaged state accepted"); return 1; }
    if (empty->loadState(s) != Gp2x::Load::OtherFiles) { std::puts("loaded without the program"); return 1; }
    const bool same = x == y && heard == heardAgain && a->frame() == b->frame();
    std::printf("%s, %zu KB\n", same ? "identical" : "DIFFERENT", s.size() / 1024);
    if (!same) { for (size_t i = 0, n = 0; i < std::min(x.size(), y.size()) && n < 10; i++) if (x[i] != y[i]) { std::printf(" %zu of %zu/%zu: %02x %02x\n", i, x.size(), y.size(), x[i], y[i]); n++; } return 1; }
    // In another session, with what the program has saved since in the way
    const auto saves = std::filesystem::temp_directory_path() / ("gpem-state-test-" + std::string(argv[2]));
    std::filesystem::remove_all(saves);
    auto later = std::make_unique<Gp2x>();
    if (std::getenv("GPEM_INTERPRET")) later->useRecompiler(false);
    if (const char* libs = std::getenv("GPEM_LIBS")) addLibraries(*later, libs);
    Places places;
    const std::string program = add(*later, argv, saves, places);
    const bool kept = saveChanges(*a, places);
    addSaves(*later, places);
    later->start(program);
    run(*later, 0, 30);
    if (!kept || later->loadState(s) != Gp2x::Load::Done || run(*later, first, first + 150) != heard || later->frame() != a->frame()) { std::puts("DIFFERENT in another session"); return 1; }
    std::filesystem::remove_all(saves);
    // With the check put right, so that what's wrong gets inside
    u32 seed = 12345;
    const auto rnd = [&] { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; };
    int loaded = 0;
    for (int i = 0; i < broken; i++) {
        bad = s;
        for (u32 k = 1 + rnd() % 4; k--;) {
            // Mostly in what comes first, which describes Linux
            const size_t at = 16 + rnd() % (rnd() % 4 ? std::min<size_t>(rnd() % 3 ? 40000 : 400000, s.size() - 16) : s.size() - 16);
            static const u8 often[] = {0, 1, 2, 0x7F, 0x80, 0xFF};
            bad[at] = rnd() % 2 ? often[rnd() % 6] : static_cast<u8>(rnd());
        }
        if (rnd() % 8 == 0) bad.resize(16 + rnd() % (s.size() - 16));
        const u64 check = hash(bad.data() + 16, bad.size() - 16);
        std::memcpy(&bad[8], &check, 8);
        if (b->loadState(bad) == Gp2x::Load::Done) { loaded++; run(*b, 0, 3); }
        if (i % 16 == 0 && b->loadState(s) != Gp2x::Load::Done) { std::puts("no longer loads a good one"); return 1; }
    }
    if (broken) std::printf("%d broken states: %d loaded all the same\n", broken, loaded);
}
