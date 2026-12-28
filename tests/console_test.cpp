// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Runs a cartridge.  console_test game [frames] [picture.ppm] [frame:BUTTON...]
//   Without a picture, it's one of ours in tests/consoles: checks the boxes that it draws, the
//   sound, and that a saved state carries on exactly as the first did.
#include "../core/console.h"
#include "../core/rewind.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iterator>
#include <map>
using namespace gpem;

static int bad = 0;
static void check(bool ok, const char* what) { if (!ok) { bad++; std::printf("WRONG: %s\n", what); } }

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream f(argv[1], std::ios::binary);
    const std::vector<u8> d((std::istreambuf_iterator<char>(f)), {});
    const ConsoleType* const t = consoleFor(argv[1], d);
    if (!t) { std::printf("not a cartridge\n"); return 1; }
    std::unique_ptr<Console> c = t->make(d);
    const int frames = argc > 2 ? std::atoi(argv[2]) : std::strcmp(t->name, "Game.com") ? 120 : 400; // its BIOS takes its time
    std::map<int, u32> press;
    static const std::map<std::string, u32> names = {{"LEFT", Console::LEFT}, {"RIGHT", Console::RIGHT}, {"UP", Console::UP}, {"DOWN", Console::DOWN}, {"A", Console::A}, {"B", Console::B}, {"START", Console::START}, {"SELECT", Console::SELECT}, {"L", Console::L}, {"R", Console::R}, {"X", Console::X}, {"Y", Console::Y}};
    for (int i = 4; i < argc; i++) if (const char* colon = std::strchr(argv[i], ':')) if (auto n = names.find(colon + 1); n != names.end()) press[std::atoi(argv[i])] = n->second;
    if (argc > 3) {
        int peak = 0;
        for (int i = 0; i < frames; i++) {
            u32 b = 0;
            for (const auto& [at, what] : press) if (i >= at && i < at + 8) b |= what;
            c->setButtons(b);
            c->runFrame();
            for (int16_t s : c->audio()) peak = std::max(peak, std::abs(s));
            c->audio().clear();
        }
        if (FILE* o = std::fopen(argv[3], "wb")) {
            std::fprintf(o, "P6 %d %d 255\n", c->width(), c->height());
            for (u32 p : c->frame()) { const u8 rgb[3] = {u8(p >> 16), u8(p >> 8), u8(p)}; std::fwrite(rgb, 1, 3, o); }
            std::fclose(o);
        }
        std::printf("%s, peak %d\n", t->name, peak);
        return 0;
    }

    const bool sg = !std::strcmp(t->name, "SG-1000"), coleco = !std::strcmp(t->name, "ColecoVision"), atari = !std::strcmp(t->name, "Atari 2600");
    check(consoleFor("x.bin", d, sg ? t->name : "") == t, "known by what's in it");
    c->setButtons(0);
    for (int i = 0; i < frames; i++) { c->audio().clear(); c->runFrame(); }
    const bool gamate = std::strcmp(t->name, "Watara Supervision") != 0, engine = !std::strcmp(t->name, "PC Engine"), nes = engine || sg || coleco || atari || !std::strcmp(t->name, "Super Nintendo") || !std::strcmp(t->name, "Mega Drive") || !std::strcmp(t->name, "NES"), master = nes || !std::strcmp(t->name, "Master System"), sega = master || !std::strcmp(t->name, "Game Gear"), boy = !std::strncmp(t->name, "Game Boy", 8) && (!t->name[8] || t->name[9] == 'C'), duck = boy || sega || !std::strcmp(t->name, "Mega Duck"), lynx = !std::strcmp(t->name, "Atari Lynx"), swan = !std::strncmp(t->name, "WonderSwan", 10), pocket = !std::strncmp(t->name, "Neo Geo Pocket", 14), mini = !std::strcmp(t->name, "Pokemon Mini"), com = !std::strcmp(t->name, "Game.com"), advance = !std::strcmp(t->name, "Game Boy Advance"); // the Duck's is set out as the Gamate's is
    const auto box = [&](int i, const Console* x = nullptr) { return (x ? x : c.get())->frame()[static_cast<size_t>((mini ? 12 : 16) * c->width() + i * (mini ? 8 : gamate ? 16 : 20) + 4)]; };
    const u32 black = sega || advance ? 0 : boy ? (t->name[8] ? 0 : 0x1F1F1F) : com ? 0x1B2A20 : mini ? 0x161E1A : lynx ? 0xFFFFFF : swan || (pocket && t->name[14]) ? 0 : pocket ? 0x111111 : gamate ? 0x12424C : 0x121212;
    for (int i = 0; i < 7; i++) check(box(i) == black, ("check " + std::to_string(i)).c_str());
    check(box(7) != black && !c->rumble(), "no button");
    // Four shades along the bottom
    std::map<u32, int> shades;
    for (int x = 0; x < std::min(160, c->width()); x++) shades[c->frame()[static_cast<size_t>((mini ? 60 : lynx ? 97 : 142) * c->width() + x)]]++;
    check(shades.size() == (mini ? 2 : 4), "four shades");
    // The note, on the left louder or alone
    c->audio().clear();
    for (int i = 0; i < 60; i++) c->runFrame();
    const std::vector<int16_t> a = c->audio();
    check(std::abs(static_cast<int>(a.size()) - 88200) < 20, "a second of sound");
    int rises = 0, peak[2] = {};
    for (size_t i = 2; i + 1 < a.size(); i += 2) {
        rises += a[i - (gamate ? 2 : 1)] <= 0 && a[i + (gamate ? 0 : 1)] > 0;
        for (size_t s = 0; s < 2; s++) peak[s] = std::max(peak[s], std::abs(a[i + s]));
    }
    std::printf("%s: %d Hz, peaks %d %d\n", t->name, rises, peak[0], peak[1]);
    check(std::abs(rises - (gamate && !duck && !lynx && !swan && !pocket && !mini && !com && !advance ? 877 : atari ? 873 : 880)) <= 3, "the note");
    check(mini || com || master ? peak[0] > (mini ? 7000 : 3000) && peak[1] == peak[0] : gamate ? peak[0] > (advance ? 1900 : pocket ? 2400 : 3000) && peak[1] == 0 : std::abs(peak[1] - peak[0] * 2) < 60 && peak[1] > 1000, "how loud, and on which side");
    // States
    const std::vector<u8> s = c->saveState();
    std::unique_ptr<Console> again = t->make(d);
    check(again->loadState(s) == Console::Load::Done, "loads");
    check(again->saveState() == s, "and is the same");
    c->audio().clear();
    for (Console* x : {c.get(), again.get()}) { x->setButtons(Console::A); for (int i = 0; i < 30; i++) x->runFrame(); }
    check(box(7) == black && c->rumble() == mini, "the A button");
    check(again->saveState() == c->saveState() && again->audio() == c->audio() && again->frame() == c->frame(), "carries on the same");
    check(c->players() == (master ? 2 : 1), "how many can play");
    if (master) {
        std::unique_ptr<Console> pair = t->make(d);
        const auto held = [&](u32 one, bool there, u32 two) { pair->setButtons(one); pair->setSecond(there, two); for (int i = 0; i < 10; i++) pair->runFrame(); return (box(7, pair.get()) == black ? 1 : 0) | (box(8, pair.get()) == black ? 2 : 0); };
        pair->setSecond(true, 0);
        for (int i = 0; i < frames; i++) pair->runFrame();
        check(held(0, true, 0) == 0 && held(Console::A, true, 0) == 1 && held(0, true, Console::A) == 2 && held(Console::A, true, Console::A) == 3 && held(0, true, Console::LEFT | Console::UP) == 0, "two players");
        if (!engine) check(held(Console::A, false, Console::A) == 1, "and one"); // its games see the first again, with no Multitap
    }
    if (coleco) { // each of the keys, on either pad: a box in the second row, or the third
        std::unique_ptr<Console> k = t->make(d);
        for (int i = 0; i < frames; i++) k->runFrame();
        for (u32 pad = 0; pad < 2; pad++) for (u32 key = 0; key <= 12; key++) {
            const u32 b = key < 12 ? Console::KEY0 << key : 0;
            k->setButtons(pad ? 0 : b); k->setSecond(true, pad ? b : 0);
            for (int i = 0; i < 10; i++) k->runFrame();
            u32 lit = 0;
            for (u32 row = 0; row < 2; row++) for (u32 i = 0; i < 12; i++) if (k->frame()[(48 + row * 32) * 256 + i * 16 + 20] == black) lit |= 1u << (row * 12 + i);
            check(lit == (key < 12 ? 1u << (pad * 12 + key) : 0), "the keys");
        }
    }
    check(c->touched() == com, "a touchscreen");
    if (com) {
        std::unique_ptr<Console> to = t->make(d);
        for (int i = 0; i < frames; i++) to->runFrame();
        check(box(7, to.get()) != black, "nothing touched");
        to->setTouch(5, 5);
        for (int i = 0; i < 30; i++) to->runFrame();
        check(box(7, to.get()) == black, "touched");
        to->setTouch(199, 159);
        for (int i = 0; i < 30; i++) to->runFrame();
        check(box(7, to.get()) != black, "somewhere else");
    }
    // What's kept with the power off
    if (swan || pocket || mini || com || boy || advance || (sega && !sg && !coleco && !atari)) {
        const std::vector<u8> kept = c->memory();
        const size_t at = pocket || engine ? 16 : com ? 0x1800 : 0; // after what says where it goes
        std::unique_ptr<Console> next = t->make(d);
        next->setMemory(kept);
        for (int i = 0; i < frames; i++) next->runFrame();
        const std::vector<u8> then = next->memory();
        check(kept.size() >= 128 && then.size() == kept.size() && u16(then[at] | then[at + 1] << 8) == u16(mini ? 0xFF01 : (kept[at] | kept[at + 1] << 8) + (com ? 256 : 1)), "kept for the next time");
        next->setMemory({}); next->setMemory(std::vector<u8>(7)); next->setMemory(std::vector<u8>(1 << 20));
        if (swan) {
            // The same on its end: all turned round
            std::vector<u8> tall = d;
            tall[tall.size() - 4] |= 1;
            std::unique_ptr<Console> up = t->make(tall), flat = t->make(d);
            for (int i = 0; i < frames; i++) { up->runFrame(); flat->runFrame(); }
            const int w = flat->width(), h = flat->height();
            bool same = up->width() == h && up->height() == w && !up->names().empty();
            for (int y = 0; same && y < h; y++) for (int x = 0; x < w; x++) same &= flat->frame()[static_cast<size_t>(y * w + x)] == up->frame()[static_cast<size_t>((w - 1 - x) * h + y)];
            check(same, "on its end");
        }
    } else check(c->memory().empty(), "nothing's kept");
    std::vector<u8> other = d;
    other[other.size() / 2] ^= 1;
    check(t->make(other)->loadState(s) == Console::Load::OtherGame, "not another game's");
    for (size_t i = 0; i < s.size(); i += 1 + s.size() / 200) { std::vector<u8> x = s; x[i] ^= 0x55; check(again->loadState(x) != Console::Load::Done, "damaged"); x.resize(i); check(again->loadState(x) != Console::Load::Done, "cut short"); }
    check(again->saveState() == c->saveState(), "and changes nothing then");
    // Rewinding: each comes back just as it was, and play goes on from there
    Rewind w;
    std::vector<std::vector<u8>> all;
    check(w.back().empty(), "nothing to go back to");
    for (int i = 0; i < 300; i++) {
        c->setButtons(i & 32 ? Console::A : 0);
        c->runFrame();
        if (w.due()) { all.push_back(c->saveState()); w.add(all.back()); }
    }
    check(all.size() == 100 && w.length() == 99, "one state in three frames");
    std::printf("rewind: %zu bytes a second\n", w.size() / 5);
    check(w.size() < all[0].size() * (lynx || swan || pocket || advance ? 20 : 10), "and they're small");
    for (size_t i = all.size(); i-- > 0;) if (const std::vector<u8> x = w.back(); x != all[i] || again->loadState(x) != Console::Load::Done) { check(false, "back"); break; }
    check(w.back() == all[0], "and stops at the first");
    const size_t most = lynx || advance ? 300000 : 20000;
    Rewind little(most);
    for (const auto& x : all) little.add(x);
    check(little.size() <= most && little.length() > 0 && little.back() == all.back(), "no more than it may keep");
    std::vector<u8> shorter(all[0].begin(), all[0].begin() + 1000); // states can change size
    Rewind odd;
    odd.add(shorter); odd.add(all[0]); odd.add(shorter);
    check(odd.back() == shorter && odd.back() == all[0] && odd.back() == shorter, "of any size");
    std::printf(bad ? "%d wrong\n" : "all checks passed\n", bad);
    return bad != 0;
}
