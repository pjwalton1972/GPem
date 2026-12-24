// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// The menu: finds the programs on the card, shows them, and starts one.
#include "fw.h"
#include "font8x8_basic.h"

enum { MAX = 160, ROWS = 6, ROW_H = 32, TOP = 30 };
#define RGB(r, g, b) (u16)((r) << 11 | (g) << 6 | (b) << 1)
enum { GXE = 1, FXE, GXB };
typedef struct { Entry file; u8 kind, titled, folder; char title[29]; } Program;
static Program programs[MAX];
static char folders[24][40];
static int count, folder_count, autorun = -1;
static u16* screen;

static void box(int x, int y, int w, int h, u16 c) {
    for (int i = x; i < x + w; i++) {
        u16* p = screen + i * 240 + 240 - y - h;
        for (int j = 0; j < h; j++) p[j] = c;
    }
}
static void put(int x, int y, u16 c) { if (x >= 0 && x < 320 && y >= 0 && y < 240) screen[x * 240 + 239 - y] = c; }
static int text(int x, int y, const char* s, u16 c, int size) {
    for (; *s; s++, x += 8 * size) {
        const u8 ch = (u8)*s;
        const char* g = font8x8_basic[ch < 128 ? ch : '?'];
        for (int r = 0; r < 8 * size; r++) for (int b = 0; b < 8 * size; b++) if (g[r / size] >> (b / size) & 1) put(x + b, y + r, c);
    }
    return x;
}
static int length(const char* s) { int n = 0; while (s[n]) n++; return n; }
static int ends(const char* s, const char* e) {
    const int n = length(s), m = length(e);
    if (n < m) return 0;
    for (int i = 0; i < m; i++) if ((s[n - m + i] & ~32) != (e[i] & ~32)) return 0;
    return 1;
}
static void background(void) {
    for (int x = 0; x < 320; x++) for (int y = 0; y < 240; y++) screen[x * 240 + 239 - y] = RGB(2, 3 + y / 80, 7 + y / 40);
}
static void flip(void) {
    lcd_show(screen == (u16*)frame_address(1));
    wait_frame();
    screen = (u16*)frame_address(screen != (u16*)frame_address(1));
}
static void begin(void) { lcd_mode(16); lcd_show(0); screen = (u16*)frame_address(1); }

static u32 pressed(void) { // new presses, with repeat for the D-pad
    static u32 last = KEY_A | KEY_B | KEY_START;
    static int held;
    const u32 k = keys();
    u32 now = k & ~last;
    held = k && k == last ? held + 1 : 0;
    if (held > 24 && held % 6 == 0) now |= k & 15;
    last = k;
    return now;
}

void message(const char* title, const char* a, const char* b) {
    begin();
    for (int i = 0; i < 2; i++) {
        background();
        text(20, 60, title, RGB(31, 22, 7), 1);
        text(20, 84, a, RGB(31, 31, 31), 1);
        text(20, 100, b, RGB(22, 24, 28), 1);
        text(20, 180, "Press A", RGB(31, 31, 31), 1);
        flip();
    }
    while (keys()) {}
    while (!(keys() & (KEY_A | KEY_START))) {}
    while (keys()) {}
}

// Program names: titles are often Korean, which this font doesn't have; then the file's name is used.
static void name_program(Program* p, const u8* header) {
    int n = 0;
    p->titled = 1;
    if (header) while (n < 28 && header[n]) { if (header[n] < 32 || header[n] > 126) p->titled = 0; p->title[n] = (char)header[n]; n++; }
    p->title[n] = 0;
    if (!n || !p->titled) { memcpy(p->title, p->file.name, 13); p->titled = 0; }
}

static void scan(u32 cluster, int depth, const char* path) {
    if (folder_count == 24) return;
    const int here = folder_count++;
    int n = 0;
    while (path[n] && n < 39) { folders[here][n] = path[n]; n++; }
    folders[here][n] = 0;
    Folder f = {cluster, 0};
    Entry e;
    while (folder_next(&f, &e)) {
        if (e.folder) {
            if (depth < 3 && n + length(e.name) + 2 < 40) {
                char next[40];
                memcpy(next, folders[here], n);
                memcpy(next + n, e.name, length(e.name));
                next[n + length(e.name)] = '\\';
                next[n + length(e.name) + 1] = 0;
                scan(e.cluster, depth + 1, next);
            }
            continue;
        }
        const int kind = ends(e.name, ".FXE") ? FXE : ends(e.name, ".GXB") ? GXB : ends(e.name, ".GXE") ? GXE : 0;
        if (!kind || count == MAX) continue;
        Program* p = &programs[count++];
        p->file = e;
        p->kind = (u8)kind;
        p->folder = (u8)here;
        u8 h[48];
        if (kind == GXB || file_read(&e, 0, h, 48) != 48) name_program(p, 0);
        else name_program(p, h + 12);
    }
}

// The icon: 32 x 32, a byte a pixel (3-3-2 colour), columns from left to right, each from the bottom up.
static void icon(const Program* p, int x, int y) {
    static u8 icons[ROWS][1024];
    static const Program* loaded[ROWS];
    const int slot = (int)(p - programs) % ROWS;
    if (loaded[slot] != p) {
        memset(icons[slot], 0x49, 1024);
        if (p->kind != GXB) file_read(&p->file, p->kind == GXE ? 0x6C : 0x5C, icons[slot], 1024);
        loaded[slot] = p;
    }
    for (int i = 0; i < 1024; i++) {
        const u32 c = icons[slot][i];
        if (c == 0xFF && p->kind != GXB) continue;
        const u32 b = c & 3;
        put(x + i / 32, y + 31 - i % 32, RGB((c >> 5) << 2 | c >> 6, (c >> 2 & 7) << 2 | (c >> 3 & 3), b << 3 | b << 1 | b >> 1));
    }
}

// ---------------------------------------------------------------- starting programs

// A program's header: a branch, then where its code starts and ends, where its initialised
// data goes, the end of its cleared data and the start of it.
static void place(u32 image_end) {
    const u32* h = (const u32*)PROGRAM;
    const u32 code_end = h[2], data = h[3], clear_end = h[4], clear = h[5];
    if (h[1] != PROGRAM) return;
    if (data != code_end && clear > data && clear <= PROGRAM_END && code_end + (clear - data) <= image_end) memcpy((void*)data, (void*)code_end, clear - data);
    if (clear >= PROGRAM && clear_end > clear && clear_end <= PROGRAM_END) memset((void*)clear, 0, clear_end - clear);
}

static void go(const char* path) { // path: "gp:\\game\\NAME", where the program's own files are
    u32 r[5] = {(u32)path, (u32)length(path), 0, 0, 0};
    system_call(r, 0x0F);
    for (int i = 0; i < 2; i++) { box(0, 0, 320, 240, 0); flip(); }
    lcd_mode(8); // programs start with an 8-bit screen
    default_palette();
    memset((void*)FRAMES, 0, 0x4C000);
    set_clock(67500000, 0x25002, 2);
    lcd_mode(8);
    INTMSK = 0xFFFFFFFF;
    SRCPND = 0xFFFFFFFF;
    INTPND = 0xFFFFFFFF;
    flush_caches();
    start_program(PROGRAM);
}

// An .fxe in memory at `at` is unpacked to where it runs. Its data comes first, inverted, and
// is also the key to the code that follows.
static int unpack(u32 at, u32 size) {
    const u8* f = (const u8*)at;
    const u32 header = *(const u32*)(f + 8);
    if (header < 0x5C || header > 0x10000) return 0;
    const u32 code = *(const u32*)(f + header + 8), data = *(const u32*)(f + header + 12);
    const u32 from = header + 16;
    if (!code || !data || (size && from + data + code > size) || code >= PROGRAM_END - PROGRAM) return 0;
    const u8* key = f + from;
    const u8* in = key + data;
    u8* out = (u8*)PROGRAM;
    // The data must survive the code being written over it: keep it at the top of memory.
    u8* saved = (u8*)((PROGRAM_END - data) & ~3u);
    for (u32 i = data; i--;) saved[i] = key[i];
    for (u32 i = 0, k = 0; i < code; i++) { out[i] = in[i] ^ saved[k] ^ 0xFF; if (++k == data) k = 0; }
    const u32* h = (const u32*)PROGRAM;
    u32 end = PROGRAM + code;
    if (h[1] == PROGRAM && h[3] != h[2] && h[5] - h[3] == data && h[5] <= (u32)saved) {
        for (u32 i = 0; i < data; i++) ((u8*)h[3])[i] = saved[i] ^ 0xFF;
        end = h[2]; // already in place: nothing left to copy
    }
    memset(saved, 0, PROGRAM_END - (u32)saved);
    place(end);
    return 1;
}

int run_image(u32 at, u32 size, const char* path) {
    if (*(const u32*)at == 0x20657866) { if (!unpack(at, size)) return 0; } // "fxe "
    else {
        const u32* h = (const u32*)at;
        if (h[0] >> 24 != 0xEA && h[1] >> 24 == 0xEA) { size = h[0]; at += 4; h++; } // a size, then the program
        if (!size || size > PROGRAM_END - PROGRAM) size = h[1] == PROGRAM ? h[2] - PROGRAM + (h[5] > h[3] ? h[5] - h[3] : 0) : PROGRAM_END - at;
        if (at != PROGRAM) memcpy((void*)PROGRAM, (void*)at, size);
        place(PROGRAM + size);
    }
    go(path);
    return 1;
}

static void run(const Program* p) {
    char path[64] = "gp:\\";
    int n = 4;
    for (const char* s = folders[p->folder]; *s; s++) path[n++] = *s >= 'A' && *s <= 'Z' ? *s | 32 : *s;
    for (const char* s = p->file.name; *s && *s != '.'; s++) path[n++] = *s;
    path[n] = 0;
    if (p->kind == GXE) {
        message("This is a protected GamePark game.", "It needs an original GP32 firmware:", "open one in GPem, then this card.");
        return;
    }
    if (p->file.size > PROGRAM_END - PROGRAM - 0x10000) { message(p->title, "is too big for the GP32's memory.", ""); return; }
    memset((void*)PROGRAM, 0, PROGRAM_END - PROGRAM);
    if (file_read(&p->file, 0, (void*)PROGRAM, p->file.size) != p->file.size || !run_image(PROGRAM, p->file.size, path))
        message(p->title, "couldn't be read. The file may be", "damaged, or not a GP32 program.");
}

static void draw(int selected, int first, int card) {
    background();
    box(0, 0, 320, 22, RGB(3, 6, 12));
    text(8, 7, "GPem", RGB(31, 22, 7), 1);
    text(48, 7, "firmware", RGB(20, 23, 28), 1);
    if (!count) {
        text(40, 96, card ? "No programs on this card." : "No memory card.", RGB(31, 31, 31), 1);
        text(40, 116, card ? "Look for .fxe or .gxb files" : "Open a card, or a .fxe or .gxb", RGB(22, 24, 28), 1);
        text(40, 128, card ? "made for the GP32." : "file, from GPem's menu.", RGB(22, 24, 28), 1);
        return;
    }
    for (int i = 0; i < ROWS && first + i < count; i++) {
        const Program* p = &programs[first + i];
        const int y = TOP + i * (ROW_H + 2);
        if (first + i == selected) box(4, y - 1, 304, ROW_H + 2, RGB(6, 10, 20));
        icon(p, 8, y);
        text(50, y + 7, p->title, p->kind == GXE ? RGB(18, 19, 21) : RGB(31, 31, 31), 1);
        text(50, y + 19, p->kind == GXE ? "needs an original GP32 firmware" : p->file.name, RGB(17, 20, 26), 1);
    }
    if (count > ROWS) {
        const int h = ROWS * (ROW_H + 2), bar = h * ROWS / count < 8 ? 8 : h * ROWS / count;
        box(312, TOP, 3, h, RGB(5, 7, 12));
        box(312, TOP + (h - bar) * first / (count - ROWS), 3, bar, RGB(31, 22, 7));
    }
}

void menu(void) {
    const int again = RESTARTED == 0x47506D21;
    RESTARTED = 0;
    begin();
    int card = card_open();
    count = folder_count = 0;
    if (card) scan(0, 0, "");
    if (!again && card) { // a card made for one program says so in its root folder
        Folder f = {0, 0};
        Entry e;
        while (folder_next(&f, &e)) if (ends(e.name, "AUTORUN.GPM")) autorun = 0;
    }
    if (autorun == 0 && count == 1) run(&programs[0]);
    int selected = 0, first = 0, there = card_present();
    for (int redraw = 2;;) {
        if (redraw) { draw(selected, first, card); flip(); redraw--; } else wait_frame();
        if (card_present() != there) restart();
        const u32 k = pressed();
        int to = selected;
        if (k & KEY_UP) to--;
        if (k & KEY_DOWN) to++;
        if (k & (KEY_LEFT | KEY_L)) to -= ROWS;
        if (k & (KEY_RIGHT | KEY_R)) to += ROWS;
        if (count && to != selected) {
            if (to < 0) to = selected ? 0 : count - 1;
            if (to >= count) to = selected == count - 1 ? 0 : count - 1;
            selected = to;
            if (selected < first) first = selected;
            if (selected >= first + ROWS) first = selected - ROWS + 1;
            redraw = 2;
        }
        if (count && k & (KEY_A | KEY_START)) { run(&programs[selected]); begin(); redraw = 2; }
    }
}
