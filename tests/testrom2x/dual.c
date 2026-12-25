// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A GP2X program for automated tests: the second processor (see second.s), and the display's
// layers. It shows color bars in video region A (its bottom part mirrored), a smaller region B
// over them, and still windows: solid, see-through by color, and half see-through.
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
extern const u32 second[], second_end[];
static int sys(int n, int a, int b, int c) {
    register int r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c, r7 __asm__("r7") = n;
    __asm__ volatile("swi 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory", "lr");
    return r0;
}
void* memset(void* p, int v, u32 n) { char* c = p; while (n--) *c++ = (char)v; return p; }
void* memcpy(void* p, const void* q, u32 n) { char* c = p; const char* d = q; while (n--) *c++ = *d++; return p; }
static int bad;
static void say(const char* s) { int n = 0; while (s[n]) n++; sys(4, 1, (int)s, n); }
static void check(int ok, const char* what) { if (!ok) { bad++; say("FAILED: "); say(what); say("\n"); } }
static void* map(int fd, u32 at, u32 size) { u32 a[6] = {0, size, 3, 1, (u32)fd, at}; return (void*)sys(90, (int)a, 0, 0); }
static volatile u16* io;
static void nap(void) { u32 t[2] = {0, 1000000}; sys(162, (int)t, 0, 0); }
static int answered(int job) { for (int i = 0; i < 100000; i++) if (!(io[0x3B46 / 2] >> (job - 1) & 1)) return 1; return 0; }

int main(void) {
    const int mem = sys(5, (int)"/dev/mem", 2, 0);
    io = map(mem, 0xC0000000, 0x10000);
    volatile u32* io32 = (volatile u32*)io;
    u8* up = map(mem, 0x02000000, 0x2000000);
    volatile u32* shared = (volatile u32*)(up + 0x100000);
    // the second processor
    io[0x3B48 / 2] = 0x82;
    io[0x904 / 2] &= ~1;
    memcpy(up, second, (u32)(second_end - second) * 4);
    for (int i = 0; i < 16; i++) shared[i] = 0;
    *(u32*)(up + 0x300000) = 0x1234;
    io[0x3B40 / 2] = 0;
    io[0x3B42 / 2] = 1;
    io[0x3B46 / 2] = 0xFFFF;
    io32[0x4504 / 4] = 0;
    io32[0x4508 / 4] = ~(1u << 26);
    io32[0x4500 / 4] = io32[0x4510 / 4] = ~0u;
    io[0x904 / 2] |= 1;
    io[0x3B48 / 2] = 0x02;
    nap();
    shared[0] = 1000;
    io[0x3B20 / 2] = 1;
    nap();
    check(answered(1) && shared[1] == 500500 && shared[2] == 1, "second processor, first job");
    shared[0] = 20000;
    io[0x3B20 / 2] = 1;
    nap();
    check(answered(1) && shared[1] == 200010000 && shared[2] == 2, "second processor, second job");
    io[0x3B22 / 2] = 1;
    nap();
    check(shared[8] == 0xAB0B7ED && *(volatile u32*)(up + 0x300000) == 0x1234 && shared[2] == 3, "memory protection");
    io[0x3B24 / 2] = 1;
    nap();
    check((io[0x3B44 / 2] & 8) && io[0x3B06 / 2] == 0x55, "doorbell back");
    io[0x3B44 / 2] = 8;
    check(!(io[0x3B44 / 2] & 8), "doorbell cleared");
    io[0x3B48 / 2] = 0x82;
    shared[1] = 0;
    io[0x3B20 / 2] = 1;
    nap();
    check(shared[1] == 0, "held in reset");
    say(bad ? "some checks failed\n" : "all checks passed\n");

    // the picture: 160x120 color bars, Y U Y V, doubled in size
    static const u8 bars[8][3] = {{235, 128, 128}, {210, 16, 146}, {170, 166, 16}, {145, 54, 34}, {106, 202, 222}, {81, 90, 240}, {41, 240, 110}, {16, 128, 128}};
    u8 *a = up + 0x800000, *b = up + 0x900000;
    for (int y = 0; y < 120; y++) for (int x = 0; x < 160; x += 2) {
        const u8* c = bars[x / 20];
        u8* p = a + (y * 160 + x) * 2;
        p[0] = p[2] = c[0]; p[1] = c[1]; p[3] = c[2];
        p = b + (y * 160 + x) * 2;
        p[0] = p[2] = (u8)(16 + y + x / 2); p[1] = 128; p[3] = 128;
    }
    u16* still = (u16*)(up + 0xA00000);
    for (int i = 0; i < 320 * 240; i++) still[i] = (i % 320 / 8 + i / 320 / 8) & 1 ? 0xF81F : 0x07E0; // magenta and green squares
#define R(r, v) io[(r) / 2] = (u16)(v)
#define ADDRESS(r, at) R(r, (at) & 0xFFFF), R((r) + 2, (at) >> 16)
    // region A: the whole width; a top half, and a bottom half the other way round
    R(0x2882, 0x10 | 2); R(0x2884, 0x400);
    R(0x2886, 512); R(0x2888, 512); ADDRESS(0x288A, 80); ADDRESS(0x288E, 80); R(0x2892, 160); R(0x2894, 160);
    R(0x2896, 0); R(0x2898, 319); R(0x289A, 0); R(0x289C, 119); R(0x289E, 239);
    ADDRESS(0x28A4, 0x02800000); ADDRESS(0x28AC, 0x02800000);
    // region B, at its own size, in front
    R(0x28B0, 1024); ADDRESS(0x28B4, 160); R(0x28BC, 160); R(0x28C0, 80); R(0x28C2, 239); R(0x28C4, 60); R(0x28C6, 179); ADDRESS(0x28CE, 0x02900000);
    // stills: three windows on one picture
    ADDRESS(0x2912, 0x02A00000);
    R(0x28DC, 0 | 1 << 2 | 2 << 4); R(0x28DE, 8 << 8); R(0x2902, 0x00FF); R(0x2904, 0xFF);
    R(0x28E2, 8); R(0x28E4, 55); R(0x28E6, 8); R(0x28E8, 39);
    R(0x28EA, 88); R(0x28EC, 151); R(0x28EE, 72); R(0x28F0, 119);
    R(0x28F2, 240); R(0x28F4, 311); R(0x28F6, 200); R(0x28F8, 231);
    R(0x28DA, 0x4AA | 1 | 4 | 0x10);
    R(0x2880, 0x1000 | 3 | 0x1C);
    for (;;) nap();
}
