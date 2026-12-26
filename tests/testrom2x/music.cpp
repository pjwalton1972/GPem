// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Plays a tune, made here as a MIDI file, with SDL_mixer. Built by gp2x/build/test.sh
// With an argument it plays that file instead.
#include <SDL.h>
#include <SDL_mixer.h>
#include <cstdio>
#include <cstdlib>
#include <string>

static std::string number(unsigned v, int bytes) { std::string s; while (bytes--) s += char(v >> bytes * 8); return s; }
static std::string track, notes;
static void event(int wait, int a, int b, int c = -1) {
    if (wait > 127) track += char(0x80 | wait >> 7);
    track += char(wait & 127); track += char(a); track += char(b);
    if (c >= 0) track += char(c);
}

int main(int argc, char** argv) {
    std::string file = "tune.mid";
    if (argc > 1) file = argv[1];
    else {
        event(0, 0xC0, 0); event(0, 0xC1, 32); event(0, 0xC2, 48); // piano, bass, strings
        static const int tune[] = {60, 62, 64, 65, 67, 69, 71, 72}, bass[] = {36, 43, 41, 43};
        for (int i = 0; i < 16; i++) {
            const int n = tune[i & 7];
            event(0, 0x90, n, 100); event(0, 0x99, i & 1 ? 38 : 36, 100); event(0, 0x99, 42, 80);
            if (i % 2 == 0) event(0, 0x91, bass[i / 2 & 3], 100);
            if (i % 8 == 0) { event(0, 0x92, 60, 70); event(0, 0x92, 64, 70); event(0, 0x92, 67, 70); }
            event(48, 0x80, n, 0); event(0, 0x89, i & 1 ? 38 : 36, 0); event(0, 0x89, 42, 0);
            if (i % 2) event(0, 0x81, bass[i / 2 & 3], 0);
            if (i % 8 == 7) { event(0, 0x82, 60, 0); event(0, 0x82, 64, 0); event(0, 0x82, 67, 0); }
        }
        track += std::string("\0\xFF\x2F\0", 4);
        const std::string all = "MThd" + number(6, 4) + number(0, 2) + number(1, 2) + number(96, 2) + "MTrk" + number(track.size(), 4) + track;
        FILE* f = std::fopen(file.c_str(), "wb");
        std::fwrite(all.data(), 1, all.size(), f);
        std::fclose(f);
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) { std::printf("SDL: %s\n", SDL_GetError()); return 1; }
    SDL_SetVideoMode(320, 240, 16, SDL_SWSURFACE);
    const char* rate = std::getenv("RATE");
    if (Mix_OpenAudio(rate ? std::atoi(rate) : 22050, AUDIO_S16, 2, 1024)) { std::printf("mixer: %s\n", Mix_GetError()); return 1; }
    Mix_Music* m = Mix_LoadMUS(file.c_str());
    if (!m) { std::printf("no music: %s\n", Mix_GetError()); return 1; }
    Mix_PlayMusic(m, argc > 1 ? 0 : -1);
    std::puts("playing");
    std::fflush(stdout);
    for (;;) SDL_Delay(100);
}
