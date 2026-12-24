// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#pragma once
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define REG(a) (*(volatile u32*)(a))
#define SRCPND REG(0x14400000)
#define INTMOD REG(0x14400004)
#define INTMSK REG(0x14400008)
#define INTPND REG(0x14400010)
#define MPLLCON REG(0x14800004)
#define CLKDIVN REG(0x14800014)
#define LCD(n) REG(0x14A00000 + (n) * 4) // LCDCON1-5, LCDSADDR1-3
#define PALETTE ((volatile u32*)0x14A00400)
#define TCFG0 REG(0x15100000)
#define TCFG1 REG(0x15100004)
#define TCON REG(0x15100008)
#define TCNTB(n) REG(0x1510000C + (n) * 12)
#define TCMPB(n) REG(0x15100010 + (n) * 12)
#define GPIO(o) REG(0x15600000 + (o))

// Memory, laid out as programs expect to find it
#define PROGRAM 0x0C000000u
#define PROGRAM_END 0x0C79C000u // the program's memory stops at the translation table
#define TABLE ((u32*)0x0C79C000)
#define CLOCKS ((u32*)0x0C7B0000) // MCLK, HCLK, PCLK
#define RESTARTED REG(0x0C7B03F0)
#define PAL_SHADOW ((u32*)0x0C7B0800)
#define APP_PATH ((char*)0x0C7B0C00)
#define APP_ARGS ((char*)0x0C7B0D00)
#define SOUND_BUFFERS 0x0C7B3800u
#define FRAMES 0x0C7B4000u

enum { KEY_LEFT = 1, KEY_DOWN = 2, KEY_RIGHT = 4, KEY_UP = 8, KEY_L = 16, KEY_B = 32, KEY_A = 64, KEY_R = 128, KEY_START = 256, KEY_SELECT = 512 };

void* memcpy(void*, const void*, u32);
void* memset(void*, int, u32);

// start.S
void set_mmu(u32* table);
void flush_caches(void);
void reboot(void) __attribute__((noreturn));
void start_program(u32 entry) __attribute__((noreturn));
void system_call(u32* r, u32 n);
extern const u32 card_pins[13];

// system.c
extern u32 irq_handlers[32];
void set_clock(u32 mclk, u32 pll, u32 mode);
void ports_reset(void);
u32 keys(void);
void lcd_mode(u32 bpp);
void lcd_show(int frame);
void default_palette(void);
u32 frame_address(int n);
void wait_frame(void);
void restart(void) __attribute__((noreturn));

// card.c
typedef struct { char name[13]; u8 folder; u32 cluster, size; } Entry;
typedef struct { u32 cluster, index; } Folder; // cluster 0 = the root
int card_present(void);
int card_open(void);                       // 0 if there is no readable card
int folder_next(Folder* f, Entry* e);      // 0 at the end
u32 file_read(const Entry* e, u32 from, void* to, u32 bytes);

// menu.c
void menu(void) __attribute__((noreturn));
int run_image(u32 at, u32 size, const char* path); // returns only on failure
void message(const char* title, const char* a, const char* b);
