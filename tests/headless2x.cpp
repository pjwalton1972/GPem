// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a GP2X program with no window. Args: folder, program in it, output prefix, frame:key...
// where key is a button, "shot", or touch-x-y.
#include "../core/gp2x_files.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
using namespace gpem;
namespace fs = std::filesystem;
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    auto g = std::make_unique<Gp2x>();
    const fs::path root = argv[1];
    const fs::path saves = std::getenv("GPEM_SAVES") ? std::getenv("GPEM_SAVES") : "";
    Places places;
    std::string program;
    if (const char* menu = std::getenv("GPEM_MENU")) { places = addMenu(*g, menu, saves, findPrograms(root)); program = g->os().menu(); } // with all that's in the folder
    else if (root.extension() == ".zip") program = addProgram(*g, root, argv[2], saves, places);
    else program = addProgram(*g, root / argv[2], "", saves, places);
    if (const char* libs = std::getenv("GPEM_LIBS")) addLibraries(*g, libs);
    else if (fs::exists("gp2x/lib")) addLibraries(*g, "gp2x/lib");
    if (const fs::path i = std::getenv("GPEM_INSTRUMENTS") ? std::getenv("GPEM_INSTRUMENTS") : "gp2x/share/timidity"; fs::exists(i)) addInstruments(*g, i);
    static const std::map<std::string, u32> names = {{"UP",1},{"LEFT",2},{"DOWN",4},{"RIGHT",8},{"START",16},{"SELECT",32},{"L",64},{"R",128},{"A",256},{"B",512},{"X",1024},{"Y",2048},{"STICK",0x4000}};
    std::multimap<int, u32> down;
    std::set<int> shots;
    std::map<int, std::pair<int, int>> touches; // for 8 frames, or until the next
    int last = 0;
    for (int i = 4; i < argc; i++) {
        const std::string s = argv[i], k = s.substr(s.find(':') + 1);
        const int f = std::atoi(s.c_str());
        last = std::max(last, f + 1);
        int x, y;
        if (std::sscanf(k.c_str(), "touch-%d-%d", &x, &y) == 2) touches[f] = {x, y};
        else if (k == "shot") shots.insert(f); else down.insert({f, names.at(k)});
    }
    if (std::getenv("GPEM_INTERPRET")) g->useRecompiler(false);
    const bool hashes = std::getenv("GPEM_HASHES"); // to compare the recompiler with the interpreter
    if (const char* t = std::getenv("GPEM_TIME")) g->setTime(std::atoll(t));
    const bool started = g->start(program);
    const auto t0 = std::chrono::steady_clock::now();
    size_t samples = 0;
    int peak = 0;
    std::ofstream wav(std::string(argv[3]) + ".raw", std::ios::binary);
    for (int f = 0; f < last && started; f++) {
        u32 b = 0;
        for (auto& [at, k] : down) if (f >= at && f < at + 8) b |= k;
        g->setButtons(b);
        if (const auto t = touches.upper_bound(f); t != touches.begin() && f < std::prev(t)->first + 8) g->setTouch(true, std::prev(t)->second.first, std::prev(t)->second.second);
        else g->setTouch(false);
        g->runFrame();
        if (hashes) {
            u64 h = 14695981039346656037ull;
            auto mix = [&](u64 v) { h = (h ^ v) * 1099511628211ull; h ^= h >> 29; };
            for (size_t i = 0; i < Gp2x::RAM_SIZE; i += 8) { u64 v; std::memcpy(&v, g->ram() + i, 8); mix(v); }
            const u64 memory = h;
            for (Arm9* c : {&g->cpu(), &g->secondCpu()}) { for (int i = 0; i < 16; i++) mix(c->reg(i)); mix(c->cpsr()); mix(c->cycles()); }
            std::printf("%d %016llx %016llx %llu %llu\n", f, (unsigned long long)memory, (unsigned long long)h, (unsigned long long)g->cpu().cycles(), (unsigned long long)g->secondCpu().cycles());
        }
        for (int16_t v : g->audio()) peak = std::max(peak, std::abs(int(v)));
        samples += g->audio().size() / 2;
        wav.write(reinterpret_cast<const char*>(g->audio().data()), std::streamsize(g->audio().size() * 2));
        g->audio().clear();
        if (shots.count(f)) {
            std::ofstream o(std::string(argv[3]) + "-" + std::to_string(f) + ".ppm", std::ios::binary);
            o << "P6\n320 240\n255\n";
            for (u32 c : g->frame()) { o.put(char(c >> 16)); o.put(char(c >> 8)); o.put(char(c)); }
        }
    }
    if (!saves.empty()) saveChanges(*g, places);
    if (const std::string n = g->takeNotice(); !n.empty()) std::printf("notice: %s\n", n.c_str());
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%s, %.1f s console in %.2f s, audio %zu frames peak %d\n", !started ? "didn't start" : g->os().running() ? "running" : "ended", last / 60.0, s, samples, peak);
    if (std::getenv("GPEM_LAST_WORDS")) std::printf("missing files: %s\nlast words:\n%s\n", g->missingFiles().c_str(), g->lastWords().c_str());
    std::fputs(g->trace.substr(0, 4000).c_str(), stdout);
    return !started;
}
