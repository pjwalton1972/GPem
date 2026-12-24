// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// GPem desktop front end (SDL3).
#include "../core/cardimage.h"
#include "../core/gp32.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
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

struct App {
    std::unique_ptr<Gp32> gp = std::make_unique<Gp32>();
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
    bool paused = false;

    void say(std::string s) { message = std::move(s); messageUntil = SDL_GetTicks() + 4000; }
    void title() { SDL_SetWindowTitle(window, cardName.empty() ? "GPem" : ("GPem - " + cardName).c_str()); }

    void save() {
        spit(dir / "eeprom.bin", gp->eeprom());
        if (gp->card().present() && gp->card().dirty() && !cardFile.empty() && spit(cardFile, gp->card().image())) gp->card().clearDirty();
    }
    void restart() {
        const std::time_t t = std::time(nullptr);
        const std::tm* l = std::localtime(&t);
        const bool real = !original.empty() && (firmware == 2 || (firmware == 0 && gp->card().hasProtectedGame()));
        if (!real || !gp->loadFirmware(original)) gp->useOwnFirmware();
        gp->reset();
        if (l) gp->setTime(l->tm_year + 1900, l->tm_mon + 1, l->tm_mday, l->tm_hour, l->tm_min, l->tm_sec);
    }
    void open(const fs::path& p) {
        std::vector<u8> d = slurp(p);
        if (d.size() == 0x80000) {
            spit(dir / "firmware.bin", d);
            original = std::move(d);
            say("GamePark firmware installed");
            restart();
            return;
        }
        // The original image is never modified: changes go to a copy in GPem's own folder.
        std::string ext = p.extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        fs::path copy = dir / "cards" / p.filename();
        if (ext == ".fxe" || ext == ".gxb") { // a program: put it on a card of its own
            const std::u8string n = p.filename().u8string();
            d = makeCard({{"GAME/" + std::string(n.begin(), n.end()), std::move(d)}, {"AUTORUN.GPM", {}}});
            copy += ".smc";
        }
        std::error_code ec;
        const bool original = fs::equivalent(p, copy, ec);
        if (!original && fs::exists(copy, ec)) if (std::vector<u8> s = slurp(copy); s.size() == d.size()) d = std::move(s);
        save();
        if (!gp->card().load(std::move(d))) { say("Not a GP32 card, program or firmware"); return; }
        cardFile = copy;
        const std::u8string stem = p.stem().u8string();
        cardName.assign(stem.begin(), stem.end());
        title();
        say("Card inserted");
        restart();
    }
    void state(bool saving) { // one slot for each card
        if (cardName.empty()) return;
        const fs::path f = dir / "states" / utf8((cardName + ".state").c_str());
        if (saving) { say(spit(f, gp->saveState()) ? "State saved" : "Couldn't save the state"); return; }
        const std::vector<u8> d = slurp(f);
        if (d.empty()) { say("No state saved for this card"); return; }
        Gp32::Load r = gp->loadState(d);
        if (r == Gp32::Load::OtherFirmware) { // saved on the other one
            gp->useOwnFirmware();
            r = gp->loadState(d);
            if (r == Gp32::Load::OtherFirmware && gp->loadFirmware(original)) r = gp->loadState(d);
        }
        say(r == Gp32::Load::Done ? "State loaded" : r == Gp32::Load::Bad ? "That state is no good" : "That state needs another firmware");
    }
    static void SDLCALL picked(void* self, const char* const* files, int) {
        if (!files || !*files) return; // may arrive on another thread
        SDL_Event e;
        SDL_zero(e);
        e.type = static_cast<App*>(self)->fileEvent;
        e.user.data1 = SDL_strdup(*files);
        SDL_PushEvent(&e);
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
        };
        u32 b = 0;
        for (const auto& m : map) if (k[m.key] || (pad && SDL_GetGamepadButton(pad, m.pad))) b |= m.button;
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
        if (e.type == fileEvent) { open(utf8(static_cast<const char*>(e.user.data1))); SDL_free(e.user.data1); return true; }
        switch (e.type) {
            case SDL_EVENT_QUIT: return false;
            case SDL_EVENT_DROP_FILE: open(utf8(e.drop.data)); break;
            case SDL_EVENT_GAMEPAD_ADDED: if (!pad) pad = SDL_OpenGamepad(e.gdevice.which); break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = nullptr; }
                break;
            case SDL_EVENT_KEY_DOWN:
                if (e.key.repeat) break;
                switch (e.key.key) {
                    case SDLK_F1: choose(); break;
                    case SDLK_F5: save(); restart(); break;
                    case SDLK_F2: {
                        static const char* const names[] = {"Firmware: automatic", "Firmware: GPem's own", "Firmware: GamePark's"};
                        firmware = original.empty() ? 1 : (firmware + 1) % 3;
                        say(names[firmware]);
                        save();
                        restart();
                        break;
                    }
                    case SDLK_F6: state(true); break;
                    case SDLK_F7: state(false); break;
                    case SDLK_P: paused = !paused; if (paused) save(); break;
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
    void draw() {
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        SDL_UpdateTexture(screen, nullptr, gp->frame().data(), Gp32::WIDTH * 4);
        SDL_RenderTexture(renderer, screen, nullptr, nullptr);
        if (paused) text(136, 116, "PAUSED");
        if (SDL_GetTicks() < messageUntil) text(6, 228, message.c_str());
        SDL_RenderPresent(renderer);
    }
};

int main(int argc, char** argv) {
    SDL_SetAppMetadata("GPem", "0.1", "uk.gpem");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "GPem", SDL_GetError(), nullptr);
        return 1;
    }
    App app;
    if (!SDL_CreateWindowAndRenderer("GPem", 960, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &app.window, &app.renderer)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "GPem", SDL_GetError(), nullptr);
        return 1;
    }
    SDL_SetRenderLogicalPresentation(app.renderer, Gp32::WIDTH, Gp32::HEIGHT, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    app.screen = SDL_CreateTexture(app.renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, Gp32::WIDTH, Gp32::HEIGHT);
    SDL_SetTextureScaleMode(app.screen, SDL_SCALEMODE_NEAREST);
    app.fileEvent = SDL_RegisterEvents(1);
    const SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, int(Gp32::AUDIO_RATE)};
    app.sound = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (app.sound) SDL_ResumeAudioStreamDevice(app.sound);

    char* pref = SDL_GetPrefPath(nullptr, "GPem");
    app.dir = pref ? utf8(pref) : fs::path(".");
    SDL_free(pref);
    std::error_code ec;
    fs::create_directories(app.dir / "cards", ec);
    fs::create_directories(app.dir / "states", ec);
    if (std::vector<u8> e = slurp(app.dir / "eeprom.bin"); e.size() == app.gp->eeprom().size()) app.gp->eeprom() = e;
    app.original = slurp(app.dir / "firmware.bin");
    if (app.original.size() != 0x80000) app.original.clear();
    app.restart();
    int testFrames = -1; // --frames N: exit after N frames (automated check)
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--frames" && i + 1 < argc) testFrames = std::atoi(argv[++i]);
        else app.open(utf8(argv[i]));
    }

    const int target = int(Gp32::AUDIO_RATE) * 4 / 1000 * 50; // keep about 50 ms of sound queued
    Uint64 due = SDL_GetTicksNS(), lastSave = SDL_GetTicks();
    for (bool running = true; running;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) running = app.handle(e) && running;
        const bool fast = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_TAB];
        const Uint64 now = SDL_GetTicksNS();
        if (!app.paused && (fast || now >= due)) {
            app.gp->setButtons(app.buttons());
            for (int i = 0; i < (fast ? 4 : 1); i++) app.gp->runFrame();
            auto& a = app.gp->audio();
            const int queued = app.sound ? SDL_GetAudioStreamQueued(app.sound) : target;
            if (app.sound && !fast && queued < target * 4) SDL_PutAudioStreamData(app.sound, a.data(), int(a.size() * 2));
            a.clear();
            // Follow the sound card's clock: run slightly early or late to hold the queue steady.
            const Uint64 step = queued < target ? 16000000 : queued > target * 2 ? 17300000 : 16666667;
            due = now > due + 100000000 ? now + step : due + step;
            if (testFrames > 0 && --testFrames == 0) running = false;
        } else if (app.paused) {
            SDL_Delay(15);
            if (testFrames > 0 && --testFrames == 0) running = false;
        } else {
            SDL_DelayPrecise(std::min<Uint64>(due - now, 2000000));
            continue;
        }
        if (SDL_GetTicks() - lastSave > 30000) { app.save(); lastSave = SDL_GetTicks(); }
        app.draw();
    }
    app.save();
    SDL_Quit();
    return 0;
}
