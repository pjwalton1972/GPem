// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs the console without a window. Usage:
//   headless firmware.bin|- card.smc|program.gxb|- outprefix [frame:buttons ...] [frame:shot ...]
// "120:A" presses A at frame 120 for 6 frames; "300:shot" writes outprefix-300.ppm.
#include "../core/cardimage.h"
#include "../core/gp32.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
using namespace gpem;
static std::vector<u8> slurp(const char* p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    auto gp = std::make_unique<Gp32>();
    if (std::strcmp(argv[1], "-") && !gp->loadFirmware(slurp(argv[1]))) { std::puts("bad firmware"); return 1; }
    std::vector<u8> card = slurp(argv[2]);
    const std::string file = argv[2];
    if (file.size() > 4 && (file.ends_with(".gxb") || file.ends_with(".fxe")))
        card = makeCard({{"GAME/PROGRAM" + file.substr(file.size() - 4), card}, {"AUTORUN.GPM", {}}});
    if (std::strcmp(argv[2], "-") && !gp->card().load(card)) { std::puts("bad card"); return 1; }
    static const std::map<std::string, u32> names = {{"LEFT",1},{"DOWN",2},{"RIGHT",4},{"UP",8},{"L",16},{"B",32},{"A",64},{"R",128},{"START",256},{"SELECT",512}};
    std::multimap<int, u32> down; std::map<int, bool> shots; int last = 0;
    for (int i = 4; i < argc; i++) {
        const std::string s = argv[i]; const size_t c = s.find(':');
        const int f = std::atoi(s.c_str()); last = std::max(last, f + 1);
        if (s.substr(c + 1) == "shot") shots[f] = true; else down.insert({f, names.at(s.substr(c + 1))});
    }
    if (std::getenv("GPEM_INTERPRET")) gp->cpu().useRecompiler(false);
    const bool hashes = std::getenv("GPEM_HASHES"); // to compare the recompiler with the interpreter
    const auto t0 = std::chrono::steady_clock::now();
    size_t samples = 0; int peak = 0;
    for (int f = 0; f < last; f++) {
        u32 b = 0;
        for (auto& [at, k] : down) if (f >= at && f < at + 6) b |= k;
        gp->setButtons(b);
        gp->runFrame();
        if (hashes) {
            u64 h = 14695981039346656037ull;
            auto mix = [&](u64 v) { h = (h ^ v) * 1099511628211ull; h ^= h >> 29; };
            for (u32 a = 0; a < 0x800000; a += 1024) for (u32 i = 0; i < 1024; i += 8) { u64 v; std::memcpy(&v, gp->hostPage(0x0C000000 + a, false) + i, 8); mix(v); }
            const u64 memory = h;
            for (int i = 0; i < 16; i++) mix(gp->cpu().reg(i));
            mix(gp->cpu().cpsr());
            std::printf("%d %016llx %016llx %llu 0\n", f, (unsigned long long)memory, (unsigned long long)h, (unsigned long long)gp->cpu().cycles());
        }
        for (int16_t v : gp->audio()) peak = std::max(peak, std::abs(int(v)));
        samples += gp->audio().size() / 2; gp->audio().clear();
        if (shots.count(f)) {
            std::ofstream o(std::string(argv[3]) + "-" + std::to_string(f) + ".ppm", std::ios::binary);
            o << "P6\n320 240\n255\n";
            for (u32 c : gp->frame()) { o.put(char(c >> 16)); o.put(char(c >> 8)); o.put(char(c)); }
        }
    }
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("pc %08x cpsr %08x fclk %u MHz, %llu Minstr, %.1f s console in %.2f s, audio %zu frames peak %d\n",
        gp->cpu().reg(15), gp->cpu().cpsr(), gp->fclk() / 1000000, (unsigned long long)gp->cpu().cycles() / 1000000, last / 60.0, s, samples, peak);
    std::fputs(gp->trace.substr(0, 3000).c_str(), stdout);
}
