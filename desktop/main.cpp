// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Kilobyte Console desktop front end (SDL3).
#include "../core/cardimage.h"
#include "../core/console.h"
#include "../core/gp2x_files.h"
#include "../core/gp32.h"
#include "../core/radio.h"
#include "../core/rewind.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <miniz.h>
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace gpem;
namespace fs = std::filesystem;

static fs::path utf8(const char* s) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s))); }
static std::vector<u8> slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static bool spit(const fs::path& p, const std::vector<u8>& d) {
    // Write beside the target first so a crash can't leave half a save.
    fs::path tmp = p;
    tmp += ".tmp";
    { std::ofstream f(tmp, std::ios::binary); f.write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size())); if (!f) return false; }
    std::error_code ec;
    fs::rename(tmp, p, ec);
    return !ec;
}

static const unsigned char ICON[] = {
#include "icon/icon.inc"
};

static std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// The files in a zip that could matter to any of the consoles.
class Zip {
public:
    struct Entry { mz_uint index; std::string path, name; u64 size; };
    std::vector<Entry> entries;

    explicit Zip(std::vector<u8> d) : data_(std::move(d)) {
        std::memset(&z_, 0, sizeof z_);
        open_ = mz_zip_reader_init_mem(&z_, data_.data(), data_.size(), 0);
        for (mz_uint i = 0; open_ && i < mz_zip_reader_get_num_files(&z_); i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&z_, i, &st) || st.m_is_directory) continue;
            std::string path = st.m_filename;
            std::replace(path.begin(), path.end(), '\\', '/');
            const std::string name = path.substr(path.rfind('/') + 1); // the name alone, so nothing lands outside our folder
            if (name.empty() || name[0] == '.' || path.find("__MACOSX") != std::string::npos || ("/" + path).find("/../") != std::string::npos) continue;
            entries.push_back({i, path, name, st.m_uncomp_size});
        }
    }
    ~Zip() { if (open_) mz_zip_reader_end(&z_); }
    Zip(const Zip&) = delete;
    Zip& operator=(const Zip&) = delete;

    std::vector<u8> read(const Entry& e) {
        if (e.size > 256u << 20) return {}; // no card is that big
        std::vector<u8> d(static_cast<size_t>(e.size));
        if (!d.empty() && !mz_zip_reader_extract_to_mem(&z_, e.index, d.data(), d.size(), 0)) d.clear();
        return d;
    }
    static bool isGp2x(const std::string& name) { const std::string u = upper(name); return u.ends_with(".GPE") || (u.ends_with(".GPU") && !u.ends_with("AUTORUN.GPU")); }
    static bool isProgram(const std::string& name) { const std::string u = upper(name); return u.ends_with(".FXE") || u.ends_with(".GXB"); }
    static bool maybeCart(const Entry& e) { return upper(e.name).ends_with(".BIN") && e.size >= 4096 && e.size < 0x80000; } // what's in it will tell
    static bool usable(const Entry& e) { return consoleFor(e.name) || maybeCart(e) || isProgram(e.name) || isGp2x(e.name) || upper(e.name).ends_with(".SMC") || (upper(e.name).ends_with(".BIN") && e.size == 0x80000); }

    // A card with everything on it: programs often need the files that came with them.
    // A zip laid out like a card keeps its folders; anything else goes in GAME.
    std::vector<u8> card() {
        std::string wrap = entries.empty() ? "" : top(entries[0].path); // one folder around it all is just how it was zipped
        u64 total = 0;
        for (const Entry& e : entries) { if (top(e.path) != wrap) wrap.clear(); total += e.size; }
        if (total > 128u << 20) return {};
        size_t skip = wrap.empty() || cardFolder(wrap) ? 0 : wrap.size() + 1;
        bool asCard = false;
        for (const Entry& e : entries) asCard |= cardFolder(top(e.path.substr(skip)));
        std::vector<CardFile> files = {{"AUTORUN.GPM", {}}};
        for (const Entry& e : entries) files.push_back({(asCard ? "" : "GAME/") + e.path.substr(skip), read(e)});
        return makeCard(files);
    }

private:
    static std::string top(const std::string& p) { const size_t s = p.find('/'); return s == std::string::npos ? "" : p.substr(0, s); }
    static bool cardFolder(const std::string& f) { const std::string u = upper(f); return u == "GAME" || u == "GPMM" || u == "GPETC" || u == "GPSYS" || u == "MP3"; }
    std::vector<u8> data_;
    mz_zip_archive z_;
    bool open_ = false;
};

struct App {
    std::unique_ptr<Gp32> gp = std::make_unique<Gp32>();
    Radio radio;                         // the GP32's wireless link
    std::unique_ptr<Gp2x> x2;            // the GP2X, while one of its programs is in
    std::unique_ptr<Console> cart;       // any of the consoles that take cartridges, while one's in
    const ConsoleType* cartType = nullptr;
    Rewind past;                         // of the cartridge's play
    bool rewinding = false, fast = false, carry = true;
    int slot = 1, frames = 0;
    u32 padWas = 0, padUsed = 0;         // for the shortcuts
    Uint64 selectAt = 0, tapUntil = 0;
    bool selectUsed = false, selectSent = false;
    std::string x2Program; // its place on the card
    Places x2Places;
    Uint32 folderEvent = 0;
    bool x2Over = false;
    std::string gp32Name;                // what's in the GP32 meanwhile
    bool recompile = true;
    bool touching = false, tapped = false; // the mouse on the GP2X's touchscreen
    float touchX = 0, touchY = 0;
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* screen = nullptr;
    SDL_AudioStream* sound = nullptr;
    SDL_Gamepad* pad = nullptr;
    Uint32 fileEvent = 0;
    fs::path dir, cardFile;
    std::string cardName, message;
    Uint64 messageUntil = 0;
    std::vector<u8> original; // a GamePark firmware dump, if there is one
    int firmware = 0;         // 0 whichever suits the card, 1 GPem's own, 2 the original
    bool paused = false, help = false;
    std::shared_ptr<Zip> zip;            // while choosing which of its files to open
    std::vector<Zip::Entry> choices;
    std::string zipName;
    fs::path zipFile;
    int choice = 0;

    void say(std::string s) { message = std::move(s); messageUntil = SDL_GetTicks() + 4000; }
    bool stopped() const { return paused || !choices.empty(); }
    void title() { SDL_SetWindowTitle(window, cardName.empty() ? "Kilobyte Console" : ("Kilobyte Console - " + cardName).c_str()); }

    // The game's own name for its states: the first slot has no number, as when there was only one
    fs::path stateFile(const std::string& which) const {
        return dir / "states" / utf8((cardName + (cart ? std::string(".") + cartType->name : x2 ? ".gp2x" : "") + which + ".state").c_str());
    }
    fs::path slotFile() const { return stateFile(slot == 1 ? "" : "." + std::to_string(slot)); }
    // Where a game was left is kept, to carry on from when it's next opened: once, so a crash can't bring back anything
    // older than the game's own saves.
    void keepPlace() {
        if (!carry || cardName.empty() || (x2 && (x2Over || x2Program == x2->os().menu()))) return;
        spit(stateFile(".left"), cart ? cart->saveState() : x2 ? x2->saveState() : gp->saveState());
    }
    void carryOn(const fs::path& changes = {}) { // changes: a file of the game's own, which must be older
        if (!carry || cardName.empty()) return;
        const fs::path f = stateFile(".left");
        std::error_code ec;
        if (!fs::exists(f, ec)) return;
        const bool ok = changes.empty() || !fs::exists(changes, ec) || fs::last_write_time(changes, ec) <= fs::last_write_time(f, ec);
        if (ok && loadFrom(f)) say("Carried on. F5 starts it again");
        fs::remove(f, ec);
    }

    void save() {
        if (x2) { if (!saveChanges(*x2, x2Places)) say("Couldn't write the saves"); return; }
        spit(dir / "eeprom.bin", gp->eeprom());
        if (gp->card().present() && gp->card().dirty() && !cardFile.empty() && spit(cardFile, gp->card().image())) gp->card().clearDirty();
    }
    // name is its folder's or zip's; add puts its files on the card, and says where the program is.
    void openGp2x(const std::string& name, const std::function<std::string(Gp2x&, Places&)>& add) {
        save();
        keepPlace();
        if (!x2 && !cart) gp32Name = cardName;
        cart.reset();
        x2 = std::make_unique<Gp2x>();
        if (!recompile) x2->useRecompiler(false);
        if (!base().empty()) addLibraries(*x2, base() / "lib");
        x2Program = add(*x2, x2Places);
        if (!base().empty()) addInstruments(*x2, base() / "share" / "timidity");
        cardName = name;
        help = false;
        title();
        restart();
        if (!x2Over && x2Program != x2->os().menu()) carryOn();
    }
    static fs::path base() { const char* b = SDL_GetBasePath(); return b ? utf8(b) / "gp2x" : fs::path(); } // what comes with GPem for the GP2X
    // The GP2X's menu, with the programs in the folder chosen for them.
    void openMenu(bool ask) {
        const std::vector<u8> kept = slurp(dir / "gp2x-folder.txt");
        const fs::path folder = utf8(std::string(kept.begin(), kept.end()).c_str());
        std::error_code ec;
        if (ask || kept.empty() || !fs::is_directory(folder, ec)) { SDL_ShowOpenFolderDialog(pickedFolder, this, window, nullptr, false); return; }
        const std::vector<Found> found = findPrograms(folder);
        zip.reset();
        choices.clear();
        openGp2x("GP2X", [&](Gp2x& g, Places& places) { places = addMenu(g, base() / "share" / "menu", dir / "gp2x", found); return g.os().menu(); });
        if (found.empty()) say("No GP2X programs there: Shift+F9");
    }
    static void SDLCALL pickedFolder(void* self, const char* const* files, int) {
        if (!files || !*files) return;
        SDL_Event e{};
        e.type = static_cast<App*>(self)->folderEvent;
        e.user.data1 = SDL_strdup(*files);
        SDL_PushEvent(&e);
    }
    std::string ending() const { // why the GP2X program stopped, in a line
        if (const std::string m = x2->missingFiles(); x2->problem().empty() && !m.empty()) return ("Missing " + m).substr(0, 38);
        const std::string words = x2->lastWords(), last = words.substr(words.rfind('\n') + 1);
        return !x2->problem().empty() ? x2->problem().substr(0, 38) : !last.empty() ? last.substr(0, 38) : "It has finished. F5 starts it again";
    }
    void toGp32() {
        if (!x2 && !cart) return;
        save();
        keepPlace();
        x2.reset();
        cart.reset();
        cardName = gp32Name;
        title();
        restart();
    }
    void restart() {
        past.clear();
        if (cart) { cart->reset(); return; }
        if (x2) {
            save();
            x2->setTime(localTime());
            x2Over = !x2->start(x2Program);
            if (x2Over) say(x2->problem().empty() ? "Couldn't start that program" : x2->problem().substr(0, 38));
            return;
        }
        const std::time_t t = std::time(nullptr);
        const std::tm* l = std::localtime(&t);
        const bool real = !original.empty() && (firmware == 2 || (firmware == 0 && gp->card().hasProtectedGame()));
        if (!real || !gp->loadFirmware(original)) gp->useOwnFirmware();
        gp->reset();
        if (l) gp->setTime(l->tm_year + 1900, l->tm_mon + 1, l->tm_mday, l->tm_hour, l->tm_min, l->tm_sec);
    }
    void open(const fs::path& p) {
        if (Zip::isGp2x(p.filename().string())) { // it needs the files around it
            const std::u8string f = fs::absolute(p).parent_path().filename().u8string();
            const std::string name = f.empty() ? "gp2x" : std::string(f.begin(), f.end());
            zip.reset();
            choices.clear();
            openGp2x(name, [&](Gp2x& g, Places& places) { return addProgram(g, p, "", dir / "gp2x" / utf8(name.c_str()), places); });
            return;
        }
        zipFile = fs::absolute(p);
        std::vector<u8> d = slurp(p);
        zip.reset();
        choices.clear();
        const std::u8string n = p.filename().u8string();
        const std::string name(n.begin(), n.end());
        if (!upper(name).ends_with(".ZIP")) { insert(name, std::move(d), false, p); return; }
        zip = std::make_shared<Zip>(std::move(d));
        zipName = name.substr(0, name.size() - 4);
        for (const Zip::Entry& e : zip->entries) if (Zip::usable(e)) choices.push_back(e);
        std::sort(choices.begin(), choices.end(), [](const auto& a, const auto& b) { return upper(a.name) < upper(b.name); });
        if (std::any_of(choices.begin(), choices.end(), [](const auto& c) { return Zip::isGp2x(c.name); })) std::erase_if(choices, [](const auto& c) { return !Zip::isGp2x(c.name); });
        if (!std::all_of(choices.begin(), choices.end(), Zip::maybeCart)) std::erase_if(choices, Zip::maybeCart);
        choice = 0;
        if (choices.empty()) { zip.reset(); say("Nothing in that zip for these consoles"); }
        else if (choices.size() == 1) take();
    }
    void take() { // the chosen file in the zip
        const Zip::Entry e = choices[static_cast<size_t>(choice)];
        const std::shared_ptr<Zip> z = std::move(zip);
        choices.clear();
        if (Zip::isGp2x(e.name)) {
            openGp2x(zipName, [&](Gp2x& g, Places& places) { return addProgram(g, zipFile, e.path, dir / "gp2x" / utf8(zipName.c_str()), places); });
            return;
        }
        const bool program = Zip::isProgram(e.name);
        insert(e.name, program ? z->card() : z->read(e), program, {});
    }
    // d is a card, a program or a firmware; or made already, a card with the program on it.
    void insert(const std::string& name, std::vector<u8> d, bool made, const fs::path& from) {
        if (const ConsoleType* const t = Zip::isProgram(name) ? nullptr : consoleFor(name, d)) {
            save();
            keepPlace();
            past.clear();
            if (!x2 && !cart) gp32Name = cardName;
            cart = t->make(std::move(d));
            cartType = t;
            x2.reset();
            cardName = name.substr(0, name.rfind('.'));
            help = false;
            title();
            say(t->name);
            carryOn();
            return;
        }
        if (d.size() == 0x80000 && !Zip::isProgram(name)) {
            save();
            x2.reset();
            cart.reset();
            spit(dir / "firmware.bin", d);
            original = std::move(d);
            say("GamePark firmware installed");
            save();
            restart();
            return;
        }
        // The original is never modified: changes go to a copy in GPem's own folder.
        fs::path copy = dir / "cards" / utf8(name.c_str());
        if (Zip::isProgram(name)) { // it goes on a card of its own
            if (!made) d = makeCard({{"GAME/" + name, std::move(d)}, {"AUTORUN.GPM", {}}});
            copy += ".smc";
        }
        save(); // before reading the copy, which may be of the card that's in now
        std::error_code ec;
        const bool same = !from.empty() && fs::equivalent(from, copy, ec);
        if (!same && fs::exists(copy, ec)) if (std::vector<u8> s = slurp(copy); s.size() == d.size()) d = std::move(s);
        keepPlace();
        if (!gp->card().load(std::move(d))) { say("Not for any of these consoles"); std::error_code gone; fs::remove(stateFile(".left"), gone); return; }
        x2.reset();
        cart.reset();
        cardFile = copy;
        cardName = name.substr(0, name.rfind('.'));
        help = false;
        title();
        say("Card inserted");
        restart();
        carryOn(copy);
    }
    bool loadFrom(const fs::path& f) { // and says why not
        const std::vector<u8> d = slurp(f);
        if (cart) {
            const Console::Load r = cart->loadState(d);
            if (r != Console::Load::Done) say(r == Console::Load::Bad ? "That state is no good" : "That's another version of the game");
            return r == Console::Load::Done;
        }
        if (x2) {
            const Gp2x::Load r = x2->loadState(d);
            if (r == Gp2x::Load::Done) x2Over = false; else say(r == Gp2x::Load::Bad ? "That state is no good" : "The program's files have changed");
            return r == Gp2x::Load::Done;
        }
        Gp32::Load r = gp->loadState(d);
        if (r == Gp32::Load::OtherFirmware) { // saved on the other one
            gp->useOwnFirmware();
            r = gp->loadState(d);
            if (r == Gp32::Load::OtherFirmware && gp->loadFirmware(original)) r = gp->loadState(d);
        }
        if (r != Gp32::Load::Done) say(r == Gp32::Load::Bad ? "That state is no good" : "That state needs another firmware");
        return r == Gp32::Load::Done;
    }
    void state(bool saving) {
        if (cardName.empty()) return;
        const fs::path f = slotFile();
        std::error_code ec;
        const std::string n = std::to_string(slot);
        if (saving) {
            const std::vector<u8> d = cart ? cart->saveState() : x2 ? x2->saveState() : gp->saveState();
            say(!d.empty() && spit(f, d) ? "Saved in slot " + n : "Couldn't save the state");
        } else if (!fs::exists(f, ec)) say("Slot " + n + " is empty");
        else if (loadFrom(f)) say("Loaded slot " + n);
    }
    void changeSlot(int by) {
        slot = (slot - 1 + by + 5) % 5 + 1;
        std::error_code ec;
        say("Slot " + std::to_string(slot) + (cardName.empty() || fs::exists(slotFile(), ec) ? "" : ", empty"));
    }

    // The same shortcuts for every console, all with Select held on the gamepad; no other button is one by itself.
    // Select goes to the game once it's clear that it's meant for it. Returns the pad's buttons that a shortcut has taken.
    enum : u32 { P_START = 1, P_R1 = 2, P_L1 = 4, P_LEFT = 8, P_RIGHT = 16, P_R2 = 32, P_L2 = 64, P_SELECT = 128, P_OTHER = 256 };
    void shortcuts() {
        u32 now = 0;
        if (pad) {
            static const struct { SDL_GamepadButton b; u32 bit; } map[] = {{SDL_GAMEPAD_BUTTON_START, P_START}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, P_R1}, {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, P_L1},
                {SDL_GAMEPAD_BUTTON_DPAD_LEFT, P_LEFT}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, P_RIGHT}, {SDL_GAMEPAD_BUTTON_BACK, P_SELECT}, {SDL_GAMEPAD_BUTTON_SOUTH, P_OTHER}, {SDL_GAMEPAD_BUTTON_EAST, P_OTHER},
                {SDL_GAMEPAD_BUTTON_WEST, P_OTHER}, {SDL_GAMEPAD_BUTTON_NORTH, P_OTHER}, {SDL_GAMEPAD_BUTTON_DPAD_UP, P_OTHER}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, P_OTHER}};
            for (const auto& m : map) if (SDL_GetGamepadButton(pad, m.b)) now |= m.bit;
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 14000) now |= P_R2;
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 14000) now |= P_L2;
        }
        const u32 pressed = now & ~padWas;
        const Uint64 t = SDL_GetTicks();
        padUsed &= now;
        if (pressed & P_SELECT) { selectAt = t; selectUsed = selectSent = false; tapUntil = 0; }
        if (now & P_SELECT) {
            if (const u32 hit = pressed & (P_START | P_R1 | P_L1 | P_LEFT | P_RIGHT | P_R2 | P_L2); hit && choices.empty()) {
                padUsed |= hit;
                selectUsed = true;
                if (hit & P_START) help = !help;
                if (hit & P_R1) state(true);
                if (hit & P_L1) state(false);
                if (hit & P_LEFT) changeSlot(-1);
                if (hit & P_RIGHT) changeSlot(1);
            }
            selectSent = !selectUsed && (selectSent || (pressed & P_OTHER) || t - selectAt > 300);
        } else if (padWas & P_SELECT) { // just let go
            if (!selectUsed && !selectSent) tapUntil = t + 80;
            selectSent = false;
        }
        padWas = now;
        const bool* const k = SDL_GetKeyboardState(nullptr);
        const bool held = now & P_SELECT;
        fast = k[SDL_SCANCODE_TAB] || (k[SDL_SCANCODE_SPACE] && !x2) || (held && (padUsed & P_R2)); // the GP2X has Space for its stick
        const bool was = rewinding;
        rewinding = k[SDL_SCANCODE_R] || (held && (padUsed & P_L2));
        if (rewinding && !was && !cart) say("Only cartridges can rewind");
        rewinding = rewinding && cart;
    }
    bool padTaken(SDL_GamepadButton b) const {
        return b == SDL_GAMEPAD_BUTTON_BACK ? !(selectSent || SDL_GetTicks() < tapUntil) : (b == SDL_GAMEPAD_BUTTON_START && (padUsed & P_START)) || (b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER && (padUsed & P_R1)) ||
            (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER && (padUsed & P_L1)) || (b == SDL_GAMEPAD_BUTTON_DPAD_LEFT && (padUsed & P_LEFT)) || (b == SDL_GAMEPAD_BUTTON_DPAD_RIGHT && (padUsed & P_RIGHT));
    }
    static void SDLCALL picked(void* self, const char* const* files, int) {
        if (!files || !*files) return; // may arrive on another thread
        SDL_Event e;
        SDL_zero(e);
        e.type = static_cast<App*>(self)->fileEvent;
        e.user.data1 = SDL_strdup(*files);
        SDL_PushEvent(&e);
    }
    void choosing(int move, bool ok, bool cancel) {
        const int n = static_cast<int>(choices.size());
        choice = (choice + move + n) % n;
        if (cancel) { choices.clear(); zip.reset(); }
        else if (ok) take();
    }
    void choose() { SDL_ShowOpenFileDialog(picked, this, window, nullptr, 0, nullptr, false); }

    u32 buttons() const {
        const bool* k = SDL_GetKeyboardState(nullptr);
        static const struct { SDL_Scancode key; SDL_GamepadButton pad; u32 button; } map[] = {
            {SDL_SCANCODE_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT, Gp32::LEFT},
            {SDL_SCANCODE_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Gp32::RIGHT},
            {SDL_SCANCODE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP, Gp32::UP},
            {SDL_SCANCODE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN, Gp32::DOWN},
            {SDL_SCANCODE_X, SDL_GAMEPAD_BUTTON_EAST, Gp32::A},
            {SDL_SCANCODE_Z, SDL_GAMEPAD_BUTTON_SOUTH, Gp32::B},
            {SDL_SCANCODE_A, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, Gp32::L},
            {SDL_SCANCODE_S, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, Gp32::R},
            {SDL_SCANCODE_RETURN, SDL_GAMEPAD_BUTTON_START, Gp32::START},
            {SDL_SCANCODE_BACKSPACE, SDL_GAMEPAD_BUTTON_BACK, Gp32::SELECT},
            {SDL_SCANCODE_C, SDL_GAMEPAD_BUTTON_WEST, Gp2x::PAD_X}, // the rest are the GP2X's
            {SDL_SCANCODE_V, SDL_GAMEPAD_BUTTON_NORTH, Gp2x::PAD_Y},
            {SDL_SCANCODE_SPACE, SDL_GAMEPAD_BUTTON_LEFT_STICK, Gp2x::PAD_STICK},
            {SDL_SCANCODE_EQUALS, SDL_GAMEPAD_BUTTON_MISC1, Gp2x::PAD_VOLUP},
            {SDL_SCANCODE_MINUS, SDL_GAMEPAD_BUTTON_RIGHT_STICK, Gp2x::PAD_VOLDOWN},
        };
        u32 b = 0;
        for (const auto& m : map) if (k[m.key] || (pad && SDL_GetGamepadButton(pad, m.pad) && !padTaken(m.pad))) b |= m.button;
        if (SDL_GetTicks() < tapUntil) b |= Gp32::SELECT;
        if (pad) {
            const int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
            if (x < -14000) b |= Gp32::LEFT;
            if (x > 14000) b |= Gp32::RIGHT;
            if (y < -14000) b |= Gp32::UP;
            if (y > 14000) b |= Gp32::DOWN;
        }
        return b;
    }

    bool handle(const SDL_Event& e) {
        if (e.type == folderEvent) {
            const std::string f = static_cast<const char*>(e.user.data1);
            SDL_free(e.user.data1);
            spit(dir / "gp2x-folder.txt", std::vector<u8>(f.begin(), f.end()));
            openMenu(false);
            return true;
        }
        if (e.type == fileEvent) { open(utf8(static_cast<const char*>(e.user.data1))); SDL_free(e.user.data1); return true; }
        switch (e.type) {
            case SDL_EVENT_QUIT: return false;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_MOTION: {
                SDL_Event at = e;
                SDL_ConvertEventToRenderCoordinates(renderer, &at);
                const bool press = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
                const float x = press ? at.button.x : at.motion.x, y = press ? at.button.y : at.motion.y;
                if (press && e.button.button == SDL_BUTTON_LEFT && x2 && !stopped() && !help && x >= 0 && x < 320 && y >= 0 && y < 240) touching = tapped = true;
                if (touching) { touchX = x; touchY = y; }
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: if (e.button.button == SDL_BUTTON_LEFT) touching = false; break;
            case SDL_EVENT_DROP_FILE: open(utf8(e.drop.data)); break;
            case SDL_EVENT_GAMEPAD_ADDED: if (!pad) pad = SDL_OpenGamepad(e.gdevice.which); break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = nullptr; }
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (choices.empty()) break;
                choosing((e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) - (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP),
                    e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || e.gbutton.button == SDL_GAMEPAD_BUTTON_START, e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST);
                break;
            case SDL_EVENT_KEY_DOWN:
                if (!choices.empty()) {
                    const SDL_Keycode k = e.key.key;
                    choosing((k == SDLK_DOWN) - (k == SDLK_UP), !e.key.repeat && (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_X), k == SDLK_ESCAPE);
                    break;
                }
                if (e.key.repeat) break;
                switch (e.key.key) {
                    case SDLK_F1: choose(); break;
                    case SDLK_F3: toGp32(); break;
                    case SDLK_F9: openMenu(e.key.mod & SDL_KMOD_SHIFT); break;
                    case SDLK_F5: save(); restart(); break;
                    case SDLK_F10: {
                        if (x2 || cart) break; // they need none
                        static const char* const names[] = {"Firmware: automatic", "Firmware: GPem's own", "Firmware: GamePark's"};
                        firmware = original.empty() ? 1 : (firmware + 1) % 3;
                        say(names[firmware]);
                        save();
                        restart();
                        break;
                    }
                    // As RetroArch has them
                    case SDLK_F2: state(true); break;
                    case SDLK_F4: state(false); break;
                    case SDLK_F6: changeSlot(-1); break;
                    case SDLK_F7: changeSlot(1); break;
                    case SDLK_P: paused = !paused; if (paused) save(); break;
                    case SDLK_H: help = !help; break;
                    case SDLK_ESCAPE: SDL_SetWindowFullscreen(window, false); break;
                    case SDLK_F11: SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)); break;
                    default: break;
                }
                break;
            default: break;
        }
        return true;
    }

    void text(float x, float y, const char* s) {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderDebugText(renderer, x + 1, y + 1, s);
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_RenderDebugText(renderer, x, y, s);
    }
    // By name; or, where two are the same, the end of its path.
    std::string label(size_t i) const {
        const Zip::Entry& e = choices[i];
        if (std::count_if(choices.begin(), choices.end(), [&](const auto& c) { return c.name == e.name; }) < 2) return e.name.substr(0, 33);
        return e.path.size() <= 33 ? e.path : ".." + e.path.substr(e.path.size() - 31);
    }
    void shade() {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, 10, 16, 34, 225);
        SDL_RenderFillRect(renderer, nullptr);
    }
    void draw(const char* shot = nullptr) {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        const int w = cart ? cart->width() : Gp32::WIDTH, h = cart ? cart->height() : Gp32::HEIGHT;
        if (!screen || screen->w != w || screen->h != h) {
            if (screen) SDL_DestroyTexture(screen);
            screen = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
            SDL_SetTextureScaleMode(screen, cart ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_NEAREST); // for any size, evenly
        }
        SDL_UpdateTexture(screen, nullptr, (cart ? cart->frame() : x2 ? x2->frame() : gp->frame()).data(), w * 4);
        // As large as fits, in its own shape
        const float k = std::min(320.f / static_cast<float>(w), 240.f / static_cast<float>(h)), dw = static_cast<float>(w) * k, dh = static_cast<float>(h) * k;
        const SDL_FRect at = {(320 - dw) / 2, (240 - dh) / 2, dw, dh};
        SDL_RenderTexture(renderer, screen, nullptr, &at);
        if (!choices.empty()) {
            shade();
            text(24, 14, "Which one? Up, Down, Enter");
            const int n = static_cast<int>(choices.size()), first = std::clamp(choice - 9, 0, std::max(0, n - 19));
            for (int i = first; i < std::min(n, first + 19); i++) text(24, 32.f + 10.f * static_cast<float>(i - first), ((i == choice ? "> " : "  ") + label(static_cast<size_t>(i))).c_str());
        } else if (help) {
            shade();
            static const char* const lines[] = {"Drop a game here, or press F1", "Arrows     D-pad", "X  Z       A  B    C  V    X  Y", "A  S       L  R    Enter   Start", "Backspace  Select  Space   Stick",
                "F1   open a game, program or zip", "F2   save state    F4   load it", "F6   slot down     F7   slot up", "R    rewind        Tab  fast", "F5   reset         P    pause", "F3   to the GP32   F9   the GP2X", "F10  the GP32's firmware",
                "F11  full screen   H    this", "", "Gamepad, with Select held:", "R1 L1  save, load    <  >  slot", "R2 L2  fast, rewind  Start  this"};
            for (int i = 0; i < 17; i++) text(28, 14.f + 12.f * static_cast<float>(i), lines[i]);
        } else if (paused) text(136, 116, "PAUSED");
        if (SDL_GetTicks() < messageUntil) text(6, 228, message.c_str());
        if (shot) if (SDL_Surface* s = SDL_RenderReadPixels(renderer, nullptr)) { SDL_SavePNG(s, shot); SDL_DestroySurface(s); }
        SDL_RenderPresent(renderer);
    }
};

int main(int argc, char** argv) {
    SDL_SetAppMetadata("Kilobyte Console", "0.3", "uk.kilobyte.console");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Kilobyte Console", SDL_GetError(), nullptr);
        return 1;
    }
    App app;
    if (!SDL_CreateWindowAndRenderer("Kilobyte Console", 960, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &app.window, &app.renderer)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Kilobyte Console", SDL_GetError(), nullptr);
        return 1;
    }
    SDL_SetRenderLogicalPresentation(app.renderer, Gp32::WIDTH, Gp32::HEIGHT, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    if (SDL_Surface* icon = SDL_LoadPNG_IO(SDL_IOFromConstMem(ICON, sizeof ICON), true)) { SDL_SetWindowIcon(app.window, icon); SDL_DestroySurface(icon); }
    app.fileEvent = SDL_RegisterEvents(1);
    app.folderEvent = SDL_RegisterEvents(1);
    const SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, int(Gp32::AUDIO_RATE)};
    app.sound = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (app.sound) SDL_ResumeAudioStreamDevice(app.sound);

    char* pref = SDL_GetPrefPath(nullptr, "Kilobyte Console"); // which makes it
    app.dir = pref ? utf8(pref) : fs::path(".");
    const bool kept = pref != nullptr;
    SDL_free(pref);
    std::error_code ec;
    if (kept) { // This was GPem at first, with a folder of that name: carry on with it.
        const fs::path here = app.dir.has_filename() ? app.dir : app.dir.parent_path(), old = here.parent_path() / "GPem";
        if (fs::is_empty(here, ec) && fs::is_directory(old, ec) && fs::remove(here, ec)) { fs::rename(old, here, ec); fs::create_directories(here, ec); }
    }
    fs::create_directories(app.dir / "cards", ec);
    fs::create_directories(app.dir / "states", ec);
    if (std::vector<u8> e = slurp(app.dir / "eeprom.bin"); e.size() == app.gp->eeprom().size()) app.gp->eeprom() = e;
    app.original = slurp(app.dir / "firmware.bin");
    if (app.original.size() != 0x80000) app.original.clear();
    app.restart();
    app.help = true; // until there's a card
    int testFrames = -1; // --frames N: exit after N frames (automated check)
    const char* shot = nullptr; // --shot F: and leave a picture of the last one
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--frames" && i + 1 < argc) { testFrames = std::atoi(argv[++i]); app.carry = false; }
        else if (std::string(argv[i]) == "--shot" && i + 1 < argc) shot = argv[++i];
        else if (std::string(argv[i]) == "--menu" && i + 1 < argc) { const std::string f = argv[++i]; spit(app.dir / "gp2x-folder.txt", std::vector<u8>(f.begin(), f.end())); app.openMenu(false); }
        else if (std::string(argv[i]) == "--interpret") { app.recompile = false; app.gp->cpu().useRecompiler(false); }
        else app.open(utf8(argv[i]));
    }

    const int target = int(Gp32::AUDIO_RATE) * 4 / 1000 * 50; // keep about 50 ms of sound queued
    Uint64 due = SDL_GetTicksNS(), lastSave = SDL_GetTicks();
    for (bool running = true; running;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) running = app.handle(e) && running;
        app.shortcuts();
        const bool fast = app.fast && !app.rewinding;
        const Uint64 now = SDL_GetTicksNS();
        if (!app.stopped() && (fast || now >= due)) {
            for (int i = 0; i < (fast ? 4 : 1); i++) {
                if (app.rewinding) {
                    if (++app.frames % 2 == 0) if (const std::vector<u8> was = app.past.back(); !was.empty()) app.cart->loadState(was);
                    app.cart->audio().assign(Console::AUDIO_RATE / 60 * 2, 0); // no sound, but it keeps the time
                }
                else if (app.cart) {
                    app.cart->setButtons(app.buttons());
                    app.cart->runFrame();
                    if (app.past.due()) app.past.add(app.cart->saveState());
                }
                else if (app.x2) { app.x2->setTouch(app.touching || app.tapped, int(app.touchX), int(app.touchY)); app.tapped = false; app.x2->setButtons(Gp2x::fromPad(app.buttons())); app.x2->runFrame(); }
                else { app.gp->setButtons(app.buttons()); app.gp->runFrame(); app.radio.exchange(*app.gp); }
            }
            if (app.x2 || app.cart) app.radio.leave(); else if (const std::string m = app.radio.takeNews(); !m.empty()) app.say(m);
            if (app.x2) if (std::string m = app.x2->takeNotice(); !m.empty()) app.say(m.replace(0, m.rfind("It couldn't find: ", 0) == 0 ? 18 : 0, m.rfind("It couldn't find: ", 0) == 0 ? "Missing " : "").substr(0, 38));
            if (app.x2 && !app.x2Over && !app.x2->os().running()) {
                app.x2Over = true;
                app.say(app.ending());
            }
            auto& a = app.cart ? app.cart->audio() : app.x2 ? app.x2->audio() : app.gp->audio();
            const int queued = app.sound ? SDL_GetAudioStreamQueued(app.sound) : target;
            if (app.sound && !fast && queued < target * 4) SDL_PutAudioStreamData(app.sound, a.data(), int(a.size() * 2));
            a.clear();
            // Follow the sound card's clock: run slightly early or late to hold the queue steady.
            const Uint64 step = queued < target ? 16000000 : queued > target * 2 ? 17300000 : 16666667;
            due = now > due + 100000000 ? now + step : due + step;
            if (testFrames > 0 && --testFrames == 0) running = false;
        } else if (app.stopped()) {
            SDL_Delay(15);
            if (testFrames > 0 && --testFrames == 0) running = false;
        } else {
            SDL_DelayPrecise(std::min<Uint64>(due - now, 2000000));
            continue;
        }
        if (SDL_GetTicks() - lastSave > 30000) { app.save(); lastSave = SDL_GetTicks(); }
        app.draw(running ? nullptr : shot);
    }
    app.save();
    app.keepPlace();
    SDL_Quit();
    return 0;
}
