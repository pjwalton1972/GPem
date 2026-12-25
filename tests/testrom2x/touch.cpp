// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Paints where the F200's touchscreen is touched. SELECT clears it, START ends.
// Built by gp2x/build/test.sh.
#include <SDL.h>
#include <iostream>
static SDL_Surface* s;
static void box(int x, int y, int w, int h, Uint32 c) { SDL_Rect r = {Sint16(x), Sint16(y), Uint16(w), Uint16(h)}; SDL_FillRect(s, &r, c); }
static void clear() {
    SDL_FillRect(s, 0, SDL_MapRGB(s->format, 16, 24, 48));
    const Uint32 grid = SDL_MapRGB(s->format, 40, 56, 96);
    for (int x = 0; x < 320; x += 40) box(x, 0, 1, 240, grid);
    for (int y = 0; y < 240; y += 40) box(0, y, 320, 1, grid);
}
int main(int argc, char**) {
    if (argc > 1) { std::cout << "Starting..." << std::endl; std::cerr << "Can't find DUKE3D.GRP" << std::endl; return 1; } // as a game with a file missing
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK) || !(s = SDL_SetVideoMode(320, 240, 16, SDL_SWSURFACE))) return 1;
    SDL_JoystickOpen(0);
    SDL_ShowCursor(0);
    clear();
    bool down = false;
    for (int hue = 0;; SDL_Delay(10)) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_MOUSEBUTTONDOWN) { down = true; std::cout << "down " << int(e.button.x) << ' ' << int(e.button.y) << std::endl; }
            if (e.type == SDL_MOUSEBUTTONUP) { down = false; std::cout << "up" << std::endl; }
            if (e.type == SDL_JOYBUTTONDOWN && e.jbutton.button == 9) clear();
            if (e.type == SDL_JOYBUTTONDOWN && e.jbutton.button == 8) { SDL_Quit(); return 0; }
        }
        int x, y;
        SDL_GetMouseState(&x, &y);
        if (down) box(x - 2, y - 2, 5, 5, SDL_MapRGB(s->format, 255, 128 + (hue & 127), hue++ * 3 & 255));
        SDL_Flip(s);
    }
}
