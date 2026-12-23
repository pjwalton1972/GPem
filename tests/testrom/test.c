// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A 512 KB "firmware" of GPem's own, for automated tests: a colour gradient, a box
// moved by the D-pad, a light for each button and a tone from the sound hardware.
// Build: tests/testrom/build.sh
typedef unsigned int u32;
typedef unsigned short u16;
#define R(a) (*(volatile u32*)(a))
#define FB ((u16*)0x0C700000)
#define TONE ((u16*)0x0C600000)
static void put(int x, int y, u16 c) { FB[x * 240 + 239 - y] = c; }
static void box(int x, int y, int w, int h, u16 c) { for (int i = 0; i < w; i++) for (int j = 0; j < h; j++) put(x + i, y + j, c); }
static u16 back(int x, int y) { return (u16)((x / 10) << 11 | (y / 8) << 6 | (31 - x / 10) << 1); }
void main_(void) {
    for (int x = 0; x < 320; x++) for (int y = 0; y < 240; y++) put(x, y, back(x, y));
    R(0x14A00014) = 0x0C700000 >> 1;
    R(0x14A0001C) = 240;
    R(0x14A00004) = 1 << 24 | 319 << 14 | 2 << 6 | 1;
    R(0x14A00008) = 6 << 19 | 239 << 8 | 2;
    R(0x14A0000C) = 4;
    R(0x14A00010) = 1;                       // first pixel in the low halfword
    R(0x14A00000) = 11 << 8 | 3 << 5 | 12 << 1 | 1;
    for (int i = 0; i < 200; i++) TONE[i] = (i / 2) % 50 < 25 ? 6000 : (u16)-6000;
    R(0x15508004) = 0;                       // 256 clocks a frame
    R(0x15508008) = 20 << 5;
    R(0x14600040) = (u32)TONE;
    R(0x14600044) = 1 << 29 | 0x15508010;
    R(0x14600048) = 1 << 23 | 1 << 20 | 200; // halfwords, paced by IIS, reloading
    R(0x14600058) = 2;
    R(0x15508000) = 0x21;
    int px = 150, py = 110;
    for (;;) {
        while (R(0x14A00000) >> 18) {}
        while (!(R(0x14A00000) >> 18)) {}
        const u32 b = ~(R(0x1560000C) >> 8 & 0xFF | (R(0x15600030) >> 6 & 3) << 8) & 0x3FF;
        for (int i = 0; i < 20; i++) for (int j = 0; j < 20; j++) put(px + i, py + j, back(px + i, py + j));
        if ((b & 1) && px > 2) px -= 2;
        if ((b & 4) && px < 298) px += 2;
        if ((b & 8) && py > 2) py -= 2;
        if ((b & 2) && py < 190) py += 2;
        box(px, py, 20, 20, 0xFFFF);
        for (int i = 0; i < 10; i++) box(12 + i * 30, 218, 24, 14, b >> i & 1 ? 0xFFC1 : 0x18C6);
    }
}
