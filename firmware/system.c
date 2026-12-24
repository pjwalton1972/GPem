// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Hardware set-up and the calls (SWIs) that GP32 programs make to the firmware.
// Written from the calls' published names and their observed behaviour.
#include "fw.h"

u32 irq_handlers[32];
static u32 lcd_bpp, surface, flip_mode;
static u32 path_length, args_length;

void* memcpy(void* d, const void* s, u32 n) {
    u8* a = d; const u8* b = s;
    if (!(((u32)a | (u32)b) & 3)) for (; n >= 4; n -= 4, a += 4, b += 4) *(volatile u32*)a = *(const u32*)b;
    while (n--) *(volatile u8*)a++ = *b++;
    return d;
}
void* memset(void* d, int v, u32 n) {
    u8* a = d;
    const u32 w = (v & 0xFF) * 0x01010101u;
    if (!((u32)a & 3)) for (; n >= 4; n -= 4, a += 4) *(volatile u32*)a = w;
    while (n--) *(volatile u8*)a++ = (u8)v;
    return d;
}
void __aeabi_memcpy(void* d, const void* s, u32 n) { memcpy(d, s, n); }
void __aeabi_memcpy4(void* d, const void* s, u32 n) { memcpy(d, s, n); }
void __aeabi_memclr(void* d, u32 n) { memset(d, 0, n); }
void __aeabi_memclr4(void* d, u32 n) { memset(d, 0, n); }

void set_clock(u32 mclk, u32 pll, u32 mode) {
    MPLLCON = pll;
    CLKDIVN = mode & 3;
    CLOCKS[0] = mclk;
    CLOCKS[1] = mode & 2 ? mclk / 2 : mclk;
    CLOCKS[2] = mode & 1 ? CLOCKS[1] / 2 : CLOCKS[1];
}

void ports_reset(void) {
    GPIO(0x08) = 0x5555;      // port B: card data out, buttons in
    GPIO(0x20) = 0x000150AA;  // port D
    GPIO(0x24) = 0x3C0;
    GPIO(0x2C) = 0x00540560;  // port E: card control and volume chip out
    GPIO(0x30) = 0x6C8;
    GPIO(0x34) = 0xE00;
}

u32 keys(void) { return ~(GPIO(0x0C) >> 8 & 0xFF | (GPIO(0x30) >> 6 & 3) << 8) & 0x3FF; }

// ---------------------------------------------------------------- display

static u32 frame_bytes(void) { return 320 * 240 / 8 * lcd_bpp; }
static int frame_count(void) { return lcd_bpp == 16 ? 2 : 4; }
u32 frame_address(int n) { return FRAMES + n * (frame_bytes() + 0x3F0); }

void lcd_show(int n) {
    const u32 a = frame_address(n);
    LCD(5) = a >> 22 << 21 | (a & 0x3FFFFF) >> 1;
    LCD(6) = ((a + frame_bytes()) & 0x3FFFFF) >> 1;
    LCD(7) = 15 * lcd_bpp;
    surface = n;
}

void lcd_mode(u32 bpp) {
    if (bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8) bpp = 16;
    lcd_bpp = bpp;
    u32 mode = 8;
    for (u32 b = bpp; b > 1; b >>= 1) mode++;
    u32 divide = CLOCKS[1] / (83385 * 2 * 70); // about 70 Hz
    if (divide < 2) divide = 2;
    LCD(0) = 0;
    LCD(1) = 1 << 24 | 319 << 14 | 2 << 6 | 1;
    LCD(2) = 6 << 19 | 239 << 8 | 2;
    LCD(3) = 4;
    LCD(4) = 0x700 | (bpp == 16 ? 1 : 2);
    lcd_show(0);
    LCD(0) = (divide - 1) << 8 | 3 << 5 | mode << 1 | 1;
}

void wait_frame(void) {
    while (LCD(0) >> 18) {}
    while (!(LCD(0) >> 18)) {}
}

static u32 lcd_call(u32* r) {
    switch (r[2]) {
        case 0: lcd_mode(r[0]); return frame_count();
        case 1: { // surface: buffer, bits a pixel, width, height, origin x, y, origin
            if (r[1] >= (u32)frame_count()) return 2;
            u32* s = (u32*)r[0];
            s[0] = s[6] = frame_address(r[1]);
            s[1] = lcd_bpp; s[2] = 320; s[3] = 240; s[4] = s[5] = 0;
            return 0;
        }
        case 2: flip_mode = r[0]; return r[0];
        case 3: LCD(0) |= 1; return r[0];
        case 4: LCD(0) &= ~1u; return r[0];
        case 5: return LCD(0) & 1 ? 0xC0 : 0;
        case 6: return frame_address(surface);
        case 7: { // panel information
            u32* s = (u32*)r[0];
            s[0] = 0x01000003 | lcd_bpp << 16 | (32 / lcd_bpp - (lcd_bpp == 1 ? 2 : lcd_bpp == 16 ? 0 : 1) * (lcd_bpp < 8)) << 8;
            s[1] = frame_bytes();
            for (int i = 0; i < 4; i++) s[2 + i] = i < frame_count() ? frame_address(i) : 0;
            s[6] = (u32)PALETTE;
            s[7] = (u32)PAL_SHADOW;
            return r[0];
        }
        default: return r[0];
    }
}

// The colours programs start with: 3 bits of red, 3 of green, 2 of blue.
void default_palette(void) {
    static const u8 three[8] = {0, 4, 9, 13, 18, 22, 27, 31}, two[4] = {0, 10, 20, 31};
    for (u32 i = 0; i < 256; i++) PALETTE[i] = PAL_SHADOW[i] = three[i >> 5] << 11 | three[i >> 2 & 7] << 6 | two[i & 3] << 1;
}

// 1 and 2 show the palette that programs keep at GET_BASE 2. The others move the colours on
// show one step: 3 up to a palette, 4 down to black, 6 either way. The result is how many
// colours still have to move, so 0 means finished.
static u32 palette_call(const u32* r) {
    const u32 op = r[0];
    const u32* to = (const u32*)(op == 5 ? r[3] : r[1]);
    if (op == 1 || op == 2) { for (int i = 0; i < 256; i++) PALETTE[i] = PAL_SHADOW[i]; return op; }
    if (op < 3 || op > 6) return op;
    if (op != 4 && !to) to = PAL_SHADOW;
    u32 moving = 0;
    for (int i = 0; i < 256; i++) {
        const u32 have = PALETTE[i], want = op == 4 ? 0 : to[i];
        u32 now = 0;
        for (int s = 1; s <= 11; s += 5) {
            u32 c = have >> s & 31;
            const u32 t = want >> s & 31;
            if (c < t) c++; else if (c > t && op != 3 && op != 5) c--;
            now |= c << s;
        }
        PALETTE[i] = now;
        if (now != (want & 0xFFFE) && now != have) moving++;
    }
    return moving;
}

// ---------------------------------------------------------------- interrupts, timers, sound

static void install(u32 n, u32 handler) {
    if (n > 31) return;
    irq_handlers[n] = handler;
    INTMSK &= ~(1u << n);
}
static void uninstall(u32 n) {
    if (n > 31) return;
    INTMSK |= 1u << n;
    irq_handlers[n] = 0;
}

// Command: 0 stops everything; 1 set up, 2 start, 4 pause, 8 stop. Then the timer,
// its handler, the counting frequency and the interrupts wanted each second.
static void timer_call(const u32* t) {
    static const u8 start[5] = {0, 8, 12, 16, 20}, reload[5] = {3, 11, 15, 19, 22}, manual[5] = {1, 9, 13, 17, 21};
    const u32 op = t[0], n = t[1];
    if (!op) {
        TCON = 0;
        TCFG0 = 0x6300;
        TCFG1 = 0;
        return;
    }
    if (n > 4) return;
    if (op & 1) {
        const u32 mux = n < 2 ? 2 : 3; // divide by 8, or 16
        const u32 source = CLOCKS[2] / (n < 2 ? 8 : 16);
        TCON &= ~(1u << start[n]);
        TCFG1 = (TCFG1 & ~(15u << n * 4)) | mux << n * 4;
        if (n == 0 || (n == 1 && !(TCFG0 & 0xFF))) { // timers 0 and 1 share a prescaler
            u32 p = t[3] ? source / t[3] : 1;
            if (p < 1) p = 1;
            if (p > 256) p = 256;
            TCFG0 = (TCFG0 & ~0xFFu) | (p - 1);
        }
        u32 count = t[4] ? t[3] / t[4] : 1;
        if (count < 1) count = 1;
        if (count > 0xFFFF) count = 0xFFFF;
        TCNTB(n) = count;
        if (n < 4) TCMPB(n) = 0;
        TCON = (TCON & ~(15u << start[n])) | 1u << manual[n] | 1u << reload[n];
        install(10 + n, t[2]);
    }
    if (op & 2) TCON = (TCON & ~(1u << manual[n])) | 1u << start[n];
    if (op & 12) TCON &= ~(1u << start[n]);
    if (op & 8) INTMSK |= 1u << (10 + n);
}

#define IISCON REG(0x15508000)
#define IISMOD REG(0x15508004)
#define IISPSR REG(0x15508008)
#define IISFCON REG(0x1550800C)
#define DMA2(o) REG(0x14600040 + (o))
enum { INT_DMA2 = 19 };

// Commands are flags; then address mode, address, handler, bytes and sample rate.
static u32 sound_call(const u32* t) {
    const u32 op = t[0];
    u32 result = 1;
    if (op & 0x3000) { // to the starting state, or stopped
        DMA2(0x18) = 0;
        IISCON = 0x8E;
        IISFCON = 0;
        IISMOD = 0x89;     // transmit, 16 bits, 256 clocks a frame
        DMA2(0x04) = 1u << 29 | 0x15508010;
        DMA2(0x08) = 0x50900000;
    }
    if (op & 0x8000) { // rate and handler
        u32 divide = (CLOCKS[2] / 256 + t[5] / 2) / (t[5] ? t[5] : 22050);
        if (divide < 1) divide = 1;
        if (divide > 32) divide = 32;
        IISMOD = 0x89;
        IISPSR = (divide - 1) << 5 | (divide - 1);
        IISFCON = 0xA00;
        IISCON = 0xAE;
        DMA2(0x04) = 1u << 29 | 0x15508010;
        if (!(DMA2(0x08) & 1 << 23)) DMA2(0x08) = 0x50900000;
        install(INT_DMA2, t[3]);
        result = CLOCKS[2] / 256 / divide;
    }
    if (op & 0x140) DMA2(0) = t[2] & 0x1FFFFFFF;
    if (op & 0x80) DMA2(0x08) = (DMA2(0x08) & 0xFFF00000) | (t[4] / 2 & 0xFFFFF);
    if (op & 0x10) DMA2(0x08) &= ~(1u << 22);
    if (op & 0x20) DMA2(0x08) |= 1u << 22;
    if (op & 0x4004) IISCON = 0xA7;
    if (op & 0x4001) { DMA2(0x18) = 0; DMA2(0x18) = 2; }
    if (op & 0x0002) DMA2(0x18) = 0;
    if (op & 0x0008) IISCON &= ~1u;
    if (op & 0x0400) { INTMSK |= 1u << INT_DMA2; result = 0; }
    if (op & 0x0800) { INTMSK &= ~(1u << INT_DMA2); result = 0; }
    return result;
}

// ---------------------------------------------------------------- the calls

static u32 base_call(u32* r) {
    switch (r[0]) {
        case 0: return 0x0C7B1400;
        case 1: return 0x0C7B2800;
        case 2: *(u32*)r[1] = (u32)PALETTE; *(u32*)r[2] = (u32)PAL_SHADOW; return 2;
        case 3: memcpy((void*)r[1], card_pins, 52); return r[1] + 48;
        case 4: return (u32)CLOCKS;
        case 5: return PROGRAM_END;
        case 6: return 0x0C7B0398;
        case 7: return 0x8000;
        case 8: r[1] = 0x1014; return 0x20;   // versions: hardware, firmware
        default: return 0;
    }
}

static u32 path_call(u32* r) {
    switch (r[4]) {
        case 0:
            path_length = r[1] > 255 ? 255 : r[1];
            memcpy(APP_PATH, (void*)r[0], path_length);
            APP_PATH[path_length] = 0;
            return path_length;
        case 1: if (r[0]) *(u32*)r[0] = path_length; return (u32)APP_PATH;
        case 2:
            args_length = r[0] > 255 ? 255 : r[0];
            memcpy(APP_ARGS, (void*)r[1], args_length);
            APP_ARGS[args_length] = 0;
            return 1;
        case 3: if (r[0]) *(char*)r[0] = 0; if (r[1]) *(char*)r[1] = 0; return 0; // no user details
        default: return r[0];
    }
}

void system_call(u32* r, u32 n) {
    switch (n) {
        case 0x02: case 0x03: flush_caches(); break; // all memory is always open here
        case 0x04: restart();
        case 0x05: r[0] = run_image(r[0], 0, (const char*)r[1]); break;
        case 0x07: ports_reset(); break;
        case 0x08: r[0] = lcd_call(r); break;
        case 0x09: install(r[0], r[1]); break;
        case 0x0A: uninstall(r[0]); break;
        case 0x0B: r[0] = base_call(r); break;
        case 0x0D: { const u32* c = (const u32*)r[0]; set_clock(c[0], c[1], c[2]); break; }
        case 0x0E: ((u32*)r[0])[0] = SOUND_BUFFERS; ((u32*)r[0])[1] = r[2] = SOUND_BUFFERS + r[1]; break;
        case 0x0F: r[0] = path_call(r); break;
        case 0x10:
            if (r[0] == 0) { r[0] = 0x1560000C; r[1] = 0x15600030; }
            else if (r[0] == 1) r[0] = 0xFFFFFC00 | (r[1] >> 8 & 0xFF) | (r[2] >> 6 & 3) << 8;
            break;
        case 0x11: r[0] = card_present(); break;
        case 0x12: r[0] = 0; break; // USB: never connected
        case 0x13: timer_call((const u32*)r[0]); break;
        case 0x14: r[0] = sound_call((const u32*)r[0]); break;
        case 0x16: r[0] = palette_call(r); break;
        default: break;
    }
}

// ---------------------------------------------------------------- start

static void map_memory(void) {
    for (u32 m = 0; m < 4096; m++) {
        u32 flags = 0; // a fault: catches programs that have gone wrong
        if (m == 0 || (m >= 0x0C0 && m < 0x0C8)) flags = 0xC1E;                // flash, RAM: cached
        else if (m >= 0x140 && m < 0x15B) flags = 0xC12;                       // registers
        TABLE[m] = flags ? m << 20 | flags : 0;
    }
    set_mmu(TABLE);
}

void restart(void) {
    RESTARTED = 0x47506D21; // back to the menu, rather than starting the same program again
    INTMSK = 0xFFFFFFFF;
    reboot();
}

void crashed(u32 kind, u32 at) {
    static const char* const why[] = {"it ran into data that isn't code", "it jumped outside memory", "it used memory that isn't there"};
    static char where[] = "at 00000000";
    static char text[12];
    memcpy(text, where, 12);
    for (int i = 0; i < 8; i++) text[3 + i] = "0123456789ABCDEF"[at >> (28 - i * 4) & 15];
    INTMSK = 0xFFFFFFFF;
    set_clock(67500000, 0x25002, 2);
    message("The program stopped:", why[kind], text);
    RESTARTED = 0x47506D21;
}

void firmware_main(void) {
    INTMSK = 0xFFFFFFFF;
    INTMOD = 0;
    TCON = 0;
    DMA2(0x18) = 0;
    REG(0x14600018) = REG(0x14600038) = REG(0x14600078) = 0;
    IISCON = 0;
    SRCPND = 0xFFFFFFFF;
    INTPND = 0xFFFFFFFF;
    ports_reset();
    set_clock(132000000, 0x3A011, 3);
    map_memory();
    extern const u8 flip_code[], flip_code_end[];
    memcpy((void*)0x0C7B1400, flip_code, flip_code_end - flip_code);
    menu();
}
