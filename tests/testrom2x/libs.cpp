// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Checks the shared libraries: C++, floating-point results, threads, zlib, settings and SDL.
// The screen turns green if all's well, red if not. Built by gp2x/build/test.sh.
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_mixer.h>
#include <SDL_ttf.h>
#include <cstring>
#include <iostream>
#include <math.h>
#include <pthread.h>
#include <sstream>
#include <stdexcept>
#include <stdlib.h>
#include <string>
#include <vector>
#include <zlib.h>
extern "C" int GetFont(unsigned short, unsigned short*, int*, int*);
extern "C" int INI_Open(const char*);
extern "C" void INI_Close(void);
extern "C" void INI_WriteInt(const char*, const char*, int);
extern "C" int INI_ReadInt(const char*, const char*, int);
static int bad;
static void check(bool ok, const char* what) { if (!ok) { bad++; std::cout << "FAILED: " << what << std::endl; } }
static bool near(double a, double b) { return fabs(a - b) < 1e-6; }
static int counter;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void* work(void*) { for (int i = 0; i < 20000; i++) { pthread_mutex_lock(&lock); counter++; pthread_mutex_unlock(&lock); } return 0; }
static int sdlWork(void* p) { SDL_Delay(20); *static_cast<int*>(p) = 7; return 3; }

int main(int, char**) {
    volatile double one = 1, two = 2;
    check(near(sin(one), 0.8414709848) && near(pow(two, 0.5), 1.4142135624) && near(atof("2.5"), 2.5) && near(strtod("-1e3", 0), -1000) && near(sqrtf(two), sqrt(two)), "maths");
    std::ostringstream o;
    o << 3.25 << ' ' << std::string("x");
    std::istringstream in("6.5");
    double d = 0;
    in >> d;
    check(o.str() == "3.25 x" && near(d, 6.5), "streams");
    int caught = 0;
    try { std::vector<int>().at(3); } catch (const std::exception&) { caught = 1; }
    check(caught, "exceptions");
    pthread_t t[2];
    for (int i = 0; i < 2; i++) pthread_create(&t[i], 0, work, 0);
    for (int i = 0; i < 2; i++) pthread_join(t[i], 0);
    check(counter == 40000, "threads");
    const char text[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaabbbbbbbbbbbbbbbbbbbbbbbb";
    Bytef z[200], back[200];
    uLongf n = sizeof z, m = sizeof back;
    check(compress(z, &n, (const Bytef*)text, sizeof text) == Z_OK && n < 40 && uncompress(back, &m, z, n) == Z_OK && !memcmp(back, text, sizeof text), "zlib");
    unsigned short rows[12];
    int h = 0, w = 0;
    check(GetFont('A', rows, &h, &w) == 0 && h == 12 && w == 8, "font");
    INI_Open("test.ini"); INI_WriteInt("one", "n", 42); INI_WriteInt("two", "n", 5); INI_WriteInt("one", "k", 6); INI_Close();
    INI_Open("test.ini");
    check(INI_ReadInt("one", "n", 0) == 42 && INI_ReadInt("two", "n", 0) == 5 && INI_ReadInt("one", "k", 0) == 6 && INI_ReadInt("two", "m", 9) == 9, "settings");
    INI_Close();
    check(TTF_Init() == 0, "TTF");
    check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK) == 0, "SDL");
    SDL_Joystick* pad = SDL_JoystickOpen(0);
    check(pad != 0, "joystick");
    int got = 0, result = 0;
    SDL_Thread* s = SDL_CreateThread(sdlWork, &got);
    SDL_WaitThread(s, &result);
    check(got == 7 && result == 3, "SDL threads");
    check(Mix_OpenAudio(22050, AUDIO_S16, 2, 512) == 0, "mixer");
    static const char* xpm[] = {"2 1 2 1", "a c #ff0000", "b c #0000ff", "ab"};
    SDL_Surface* p = IMG_ReadXPMFromArray(const_cast<char**>(xpm));
    check(p && p->w == 2, "image");
    SDL_Surface* screen = SDL_SetVideoMode(320, 240, 16, SDL_SWSURFACE);
    SDL_ShowCursor(0);
    check(screen != 0, "video");
    std::cout << (bad ? "some checks failed" : "all checks passed") << std::endl;
    for (;;) {
        SDL_FillRect(screen, 0, SDL_MapRGB(screen->format, bad ? 200 : 0, bad ? 0 : 160, 0));
        SDL_Flip(screen);
        SDL_Delay(20);
        SDL_Event e;
        while (SDL_PollEvent(&e)) if (e.type == SDL_JOYBUTTONDOWN) { Mix_CloseAudio(); SDL_Quit(); return 0; }
    }
}
