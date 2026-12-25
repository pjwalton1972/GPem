// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A GP2X program of GPem's own, for automated tests. It uses no library: it checks files,
// processes, pipes, signals, memory, time and floating point, then shows a gradient with a
// box moved by the stick, a light for each button, and plays a tone.
typedef unsigned int u32;
typedef unsigned short u16;
static int sys(int n, int a, int b, int c, int d) {
    register int r0 __asm__("r0") = a, r1 __asm__("r1") = b, r2 __asm__("r2") = c, r3 __asm__("r3") = d, r7 __asm__("r7") = n;
    __asm__ volatile("swi 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r7) : "memory", "lr");
    return r0;
}
#define S(n, a, b, c) sys(n, (int)(a), (int)(b), (int)(c), 0)
void* memset(void* p, int v, u32 n) { char* c = p; while (n--) *c++ = (char)v; return p; }
static int length(const char* s) { int n = 0; while (s[n]) n++; return n; }
static void say(const char* s) { S(4, 1, s, length(s)); }
static int bad;
static void check(int ok, const char* what) { if (!ok) { bad++; say("FAILED: "); say(what); say("\n"); } }
static void* map(int fd, u32 at, u32 size) {
    u32 a[6] = {0, size, 3, fd < 0 ? 0x22 : 1, (u32)fd, at};
    return (void*)S(90, a, 0, 0);
}
static volatile int caught;
static void handler(int s) { caught = s; }

int main(void) {
    char b[64];
    // files, folders and names in any case
    S(39, "test dir", 0755, 0);
    int f = S(5, "test dir/Save.DAT", 0x242, 0644);
    check(f >= 0 && S(4, f, "hello card", 10) == 10 && S(19, f, 6, 0) == 6 && S(3, f, b, 64) == 4 && b[0] == 'c', "write and read back");
    S(6, f, 0, 0);
    f = S(5, "TEST DIR/save.dat", 0, 0);
    check(f >= 0 && S(3, f, b, 64) == 10 && b[4] == 'o', "names in another case");
    S(6, f, 0, 0);
    check(S(5, "not here", 0, 0) == -2, "a missing file");
    // a child writes down a pipe, in its own copy of memory
    int p[2];
    volatile int mine = 1;
    S(42, p, 0, 0);
    int pid = S(2, 0, 0, 0);
    if (!pid) { mine = 2; S(4, p[1], "ping", 4); S(1, 7, 0, 0); }
    int status = 0;
    check(S(3, p[0], b, 64) == 4 && b[1] == 'i' && mine == 1, "pipe from a child");
    check(S(114, pid, &status, 0) == pid && status == 7 << 8, "wait for the child");
    // signals
    u32 act[5] = {(u32)handler, 0, 0, 0, 0};
    sys(174, 10, (int)act, 0, 8);
    S(37, S(20, 0, 0, 0), 10, 0);
    S(20, 0, 0, 0);
    check(caught == 10, "signal");
    // memory
    char* m = map(-1, 0, 0x300000);
    m[0] = 1; m[0x2FFFFF] = 2;
    check(m[0] == 1 && m[0x100000] == 0 && S(91, m, 0x300000, 0) == 0, "memory");
    // time
    u32 t0[2], t1[2], nap[2] = {0, 50000000};
    S(78, t0, 0, 0); S(162, nap, 0, 0); S(78, t1, 0, 0);
    const int us = (int)(t1[0] - t0[0]) * 1000000 + (int)(t1[1] - t0[1]);
    check(us >= 50000 && us <= 61000, "sleep");
    // the floating-point instructions: 2 / 3 as a whole number of thousandths, and 1 < 2
    int v, less;
    __asm__("mov r1, #2\n mov r2, #3\n"
            ".word 0xEE001190\n"
            ".word 0xEE012190\n"                 // flt f0, r1; flt f1, r2
            ".word 0xEE402181\n"                                           // dvf f2, f0, f1
            "mov r1, #1000\n" ".word 0xEE031190\n"
            ".word 0xEE122183\n"  // muf f2, f2, f3
            "sub sp, sp, #12\n" ".word 0xED8DA100\n"        // stfd f2, [sp]
            ".word 0xED9DC100\n"                             // ldfd f4, [sp]
            "add sp, sp, #12\n" ".word 0xEE101114\n"                             // fix r1, f4
            "mov %0, r1\n" ".word 0xEE90F111\n"                                  // cmf f0, f1
            "mov %1, #0\n movmi %1, #1\n" : "=r"(v), "=r"(less) : : "r1", "r2", "cc", "memory");
    check(v == 667, "floating point");
    check(less == 1, "floating-point compare");
    say(bad ? "some checks failed\n" : "all checks passed\n");

    int mem = S(5, "/dev/mem", 2, 0), dsp = S(5, "/dev/dsp", 1, 0);
    volatile u16* io = map(mem, 0xC0000000, 0x10000);
    u16* fb = map(mem, 0x03101000, 320 * 240 * 2);
    int rate = 44100, bits = 16, stereo = 1, frag = 4 << 16 | 11;
    S(54, dsp, 0xC004500A, &frag); S(54, dsp, 0xC0045005, &bits); S(54, dsp, 0xC0045003, &stereo); S(54, dsp, 0xC0045002, &rate);
    static short tone[735 * 2];
    for (int i = 0; i < 735; i++) tone[i * 2] = tone[i * 2 + 1] = i % 49 < 24 ? 6000 : -6000;
#define BACK(x, y) (u16)(((x) / 10) << 11 | ((y) / 8) << 6 | (31 - (x) / 10))
    for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) fb[y * 320 + x] = BACK(x, y);
    int px = 150, py = 110;
    for (;;) {
        S(4, dsp, tone, sizeof tone); // waits for room, which keeps time
        u32 k = (u32)~((io[0x1184 / 2] & 0xFF00) | (io[0x1198 / 2] & 0xFF) | (u32)io[0x1186 / 2] << 16);
        for (int y = 0; y < 20; y++) for (int x = 0; x < 20; x++) fb[(py + y) * 320 + px + x] = BACK(px + x, py + y);
        if ((k & 0x0E) && px > 2) px -= 2;
        if ((k & 0xE0) && px < 298) px += 2;
        if ((k & 0x83) && py > 2) py -= 2;
        if ((k & 0x38) && py < 190) py += 2;
        for (int y = 0; y < 20; y++) for (int x = 0; x < 20; x++) fb[(py + y) * 320 + px + x] = 0xFFFF;
        for (int i = 0; i < 8; i++) for (int y = 0; y < 14; y++) for (int x = 0; x < 28; x++)
            fb[(218 + y) * 320 + 12 + i * 38 + x] = k >> (8 + i) & 1 ? 0xFFE0 : 0x18E3;
    }
}
