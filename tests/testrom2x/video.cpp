// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Plays a short film with the console's video decoder and scaler, as its video players do.
// Built by gp2x/build/test.sh; the film, video.avi, is made by make_video.sh
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

int main() {
    const int cpu = open("/dev/dualcpu", O_RDWR), vpp = open("/dev/vpp", O_RDWR), fb = open("/dev/fb0", O_RDWR), mem = open("/dev/mem", O_RDWR);
    u8* const ram = (u8*)mmap(0, 0x01000000, PROT_READ | PROT_WRITE, MAP_SHARED, mem, 0x02000000);
    u16 screen[18] = {0};
    if (cpu < 0 || vpp < 0 || fb < 0 || ram == MAP_FAILED || ioctl(fb, 0x4619, screen) < 0) { std::puts("WRONG: it won't open"); return 1; } // turns the still picture off
    std::vector<u8> film(1 << 20);
    FILE* f = std::fopen("video.avi", "rb");
    if (!f) { std::puts("WRONG: no film"); return 1; }
    film.resize(std::fread(&film[0], 1, film.size(), f));
    std::fclose(f);

    const u16 W = 160, H = 128;
    u16 reply[16], init[16] = {1, 0, W, H, 900};
    int bad = ioctl(cpu, _IOW('d', 1, u16[16]), init) != 1 || read(cpu, reply, sizeof reply) <= 0 || reply[0] != 5;
    for (u16 i = 0; i < 4; i++) {
        u16 b[6] = {16, 1, i, u16(0x240 + i * 0x20), u16(0x244 + i * 0x20), u16(0x246 + i * 0x20)};
        bad += ioctl(cpu, _IOW('d', 2, u16[6]), b) != 1 || read(cpu, reply, sizeof reply) <= 0;
    }
    struct { u8 k[9]; u16 sw, sh, ss, dw, dh, ds; u32 odd, even, to; u16 o[3]; } scale = {{4, 0, 1, 0, 1, 0, 0, 0, 0}, W, H, W * 2, 320, 240, 640, 0, 0, 0x03700000, {0, 0, 0}};
    struct { u8 k[6]; u16 v[15]; u32 top, bottom; } show = {{0}, {320, 240, 320, 240, 640, 0, 0, 0, 0, 0, 0, 0, 320, 240, 240}, 0x03700000, 0x03700000};
    bad += ioctl(vpp, _IOW('v', 8, char[44]), &scale) < 0 || ioctl(vpp, _IOW('v', 16, char[44]), &show) < 0 || ioctl(vpp, _IO('v', 0x12)) < 0;

    int pictures = 0, failed = 0;
    for (size_t i = 0; i + 8 < film.size(); i++) {
        if (std::memcmp(&film[i], "00dc", 4)) continue;
        const u32 n = film[i + 4] | film[i + 5] << 8 | film[i + 6] << 16;
        if (n > film.size() - i - 8) break;
        std::memcpy(ram, &film[i + 8], n);
        std::memset(ram + n, 0, 2048);
        do {
            u16 go[8] = {2, 0, 0, 0, 0, 0, 0, 0x200};
            if (ioctl(cpu, _IOW('d', 3, u16[8]), go) != 1 || read(cpu, reply, sizeof reply) <= 0 || reply[0] != 17) { failed++; break; }
            for (int k = 0; k < reply[2]; k++) {
                while (ioctl(vpp, _IO('v', 0x0B))) usleep(1000);
                ioctl(vpp, _IOW('v', 1, u16[3]), &reply[4 + k * 4]);
                ioctl(vpp, _IOR('v', 0x0A, u8), 2);
                pictures++;
                usleep(40000);
            }
        } while (reply[1]);
        i += 7 + n;
    }
    std::printf("%d wrong, %d failed, %d pictures\n", bad, failed, pictures);
    std::fflush(stdout);
    for (;;) sleep(1);
}
