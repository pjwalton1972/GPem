// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A GP2X program that keeps the processor busy with the kinds of thing games do. It never ends.
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
typedef unsigned short u16;
typedef unsigned int u32;
static u16 sprite[32 * 32], back[320 * 240];
static u32 table[256], words[4096];
static int byValue(const void* a, const void* b) { u32 x = *(const u32*)a, y = *(const u32*)b; return x < y ? -1 : x > y; }
static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
static u16 half(u16 a, u16 b) { return ((a & 0xF7DE) >> 1) + ((b & 0xF7DE) >> 1); }
int main(void) {
    int f = open("/dev/fb0", O_RDWR), i, x, y, n;
    u16* fb = mmap(0, 320 * 240 * 2, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0);
    u32 seed = 1, crc = 0;
    int angle = 0;
    for (i = 0; i < 32 * 32; i++) sprite[i] = i % 7 ? i * 77 : 0;
    for (i = 0; i < 256; i++) { u32 c = i; for (n = 0; n < 8; n++) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0); table[i] = c; }
    for (;;) {
        for (i = 0; i < 320 * 240; i++) back[i] = (i + angle) >> 3;                            // a background
        for (n = 0; n < 100; n++) {                                                           // sprites, some see-through
            int px = (n * 37 + angle) % 288, py = (n * 53 + angle / 2) % 208;
            for (y = 0; y < 32; y++) for (x = 0; x < 32; x++) {
                u16 c = sprite[y * 32 + x], *d = &back[(py + y) * 320 + px + x];
                if (c) *d = n & 1 ? c : half(c, *d);
            }
        }
        for (y = 0; y < 100; y++) {                                                           // a turning picture
            int u = angle * y, v = angle * 3;
            for (x = 0; x < 100; x++, u += 60000, v += angle) back[(y + 70) * 320 + x + 110] ^= sprite[(v >> 11 & 31 << 5) | (u >> 16 & 31)];
        }
        for (i = 0; i < 4096; i++) words[i] = seed = seed * 1103515245 + 12345;
        for (i = 0; i < 16384; i++) crc = crc >> 8 ^ table[(crc ^ ((unsigned char*)words)[i]) & 255];
        qsort(words, 1024, 4, byValue);
        words[0] += fib(16) + crc;
        memcpy(fb, back, sizeof back);
        angle++;
    }
}
