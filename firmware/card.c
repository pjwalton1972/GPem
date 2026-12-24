// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Reads FAT12 and FAT16 disks from a SmartMedia card.
#include "fw.h"

static u32 blocks, pages_per_block, long_address;
static u16 block_map[8][1000]; // logical block to physical, for each 16 MB zone
static u32 fat_at, root_at, root_entries, data_at, cluster_sectors, fat16;
static u32 cached = 0xFFFFFFFF, fat_cached = 0xFFFFFFFF;
static u32 sector[128], fat_sector[128];

static inline void out(u32 v) {
    GPIO(0x0C) = v;
    const u32 e = GPIO(0x30);
    GPIO(0x30) = e & ~8u;
    GPIO(0x30) = e | 8;
}
static void command(u32 v) {
    GPIO(0x08) = 0x5555;
    GPIO(0x30) |= 0x20;
    out(v);
    GPIO(0x30) &= ~0x20u;
}
static void address(u32 column, u32 row) {
    GPIO(0x30) |= 0x10;
    out(column);
    out(row & 0xFF);
    out(row >> 8 & 0xFF);
    if (long_address) out(row >> 16);
    GPIO(0x30) &= ~0x10u;
    GPIO(0x08) = 0;
    while (!(GPIO(0x24) & 0x200)) {}
}
static void in(u8* to, u32 n) {
    const u32 d = GPIO(0x24);
    while (n--) {
        GPIO(0x24) = d & ~0x100u;
        *to++ = (u8)GPIO(0x0C);
        GPIO(0x24) = d | 0x100;
    }
}
static void select(int on) { if (on) GPIO(0x24) = (GPIO(0x24) | 0x100) & ~0x80u; else GPIO(0x24) |= 0x80; }

int card_present(void) { return !(GPIO(0x30) & 4); }

static void read_page(u32 page, void* to) {
    select(1);
    command(0x00);
    address(0, page);
    in(to, 512);
    select(0);
}

static int read_sector(u32 lba, void* to) {
    const u32 l = lba / pages_per_block, zone = l / 1000;
    const u16 b = zone < 8 ? block_map[zone][l % 1000] : 0xFFFF;
    if (b == 0xFFFF) { memset(to, 0xFF, 512); return 0; }
    read_page((zone * 1024 + b) * pages_per_block + lba % pages_per_block, to);
    return 1;
}

static const u8* get_sector(u32 lba) {
    if (cached != lba) { read_sector(lba, sector); cached = lba; }
    return (const u8*)sector;
}

static u32 word16(const u8* p) { return p[0] | p[1] << 8; }
static u32 word32(const u8* p) { return word16(p) | word16(p + 2) << 16; }

int card_open(void) {
    if (!card_present()) return 0;
    u8 id[2];
    select(1);
    command(0xFF);
    command(0x90);
    GPIO(0x30) |= 0x10;
    out(0);
    GPIO(0x30) &= ~0x10u;
    GPIO(0x08) = 0;
    in(id, 2);
    select(0);
    pages_per_block = 32;
    switch (id[1]) {
        case 0xE3: blocks = 512; pages_per_block = 16; break;
        case 0xE6: blocks = 1024; pages_per_block = 16; break;
        case 0x73: blocks = 1024; break;
        case 0x75: blocks = 2048; break;
        case 0x76: blocks = 4096; break;
        case 0x79: blocks = 8192; break;
        default: return 0;
    }
    long_address = blocks > 2048;
    memset(block_map, 0xFF, sizeof block_map);
    for (u32 b = 0; b < blocks; b++) {
        u8 s[8];
        select(1);
        command(0x50);
        address(0, b * pages_per_block);
        in(s, 8);
        select(0);
        const u32 a = s[6] << 8 | s[7];
        if (s[5] != 0xFF || a >> 12 != 1) continue; // bad, empty, or not data
        const u32 l = a >> 1 & 0x3FF;
        if (l < 1000 && block_map[b / 1024][l] == 0xFFFF) block_map[b / 1024][l] = b & 1023;
    }
    cached = fat_cached = 0xFFFFFFFF;
    const u8* p = get_sector(0);
    if (p[510] != 0x55 || p[511] != 0xAA) return 0;
    const u32 start = p[446 + 4] ? word32(p + 446 + 8) : 0;
    p = get_sector(start);
    if (word16(p + 11) != 512 || !p[13]) return 0;
    cluster_sectors = p[13];
    fat_at = start + word16(p + 14);
    root_at = fat_at + p[16] * word16(p + 22);
    root_entries = word16(p + 17);
    data_at = root_at + (root_entries * 32 + 511) / 512;
    u32 total = word16(p + 19);
    if (!total) total = word32(p + 32);
    fat16 = (total - (data_at - start)) / cluster_sectors > 4084;
    return 1;
}

static u8 fat_byte(u32 n) {
    const u32 s = fat_at + n / 512;
    if (fat_cached != s) { read_sector(s, fat_sector); fat_cached = s; }
    return ((u8*)fat_sector)[n % 512];
}
static u32 next_cluster(u32 c) {
    if (fat16) { const u32 v = fat_byte(c * 2) | fat_byte(c * 2 + 1) << 8; return v >= 0xFFF0 ? 0 : v; }
    const u32 at = c * 3 / 2, v = fat_byte(at) | fat_byte(at + 1) << 8, n = c & 1 ? v >> 4 : v & 0xFFF;
    return n >= 0xFF0 ? 0 : n;
}

int folder_next(Folder* f, Entry* e) {
    for (;;) {
        u32 lba;
        if (!f->cluster) {
            if (f->index >= root_entries) return 0;
            lba = root_at + f->index / 16;
        } else {
            const u32 per = cluster_sectors * 16;
            if (f->index == per) {
                f->cluster = next_cluster(f->cluster);
                f->index = 0;
                if (f->cluster < 2) return 0;
            }
            lba = data_at + (f->cluster - 2) * cluster_sectors + f->index / 16;
        }
        const u8* p = get_sector(lba) + f->index % 16 * 32;
        f->index++;
        if (!p[0]) return 0;
        if (p[0] == 0xE5 || p[0] == '.' || p[11] & 8) continue; // deleted, links, labels and long names
        char* o = e->name;
        for (int i = 0; i < 8 && p[i] != ' '; i++) *o++ = (char)p[i];
        if (p[8] != ' ') *o++ = '.';
        for (int i = 8; i < 11 && p[i] != ' '; i++) *o++ = (char)p[i];
        *o = 0;
        e->folder = p[11] >> 4 & 1;
        e->cluster = word16(p + 26);
        e->size = word32(p + 28);
        return 1;
    }
}

u32 file_read(const Entry* e, u32 from, void* to, u32 bytes) {
    if (from >= e->size) return 0;
    if (bytes > e->size - from) bytes = e->size - from;
    const u32 size = cluster_sectors * 512;
    u32 c = e->cluster, done = 0;
    for (u32 skip = from / size; skip && c; skip--) c = next_cluster(c);
    while (done < bytes && c >= 2) {
        const u32 at = (from + done) % size, inside = at % 512;
        const u32 lba = data_at + (c - 2) * cluster_sectors + at / 512;
        u32 n = 512 - inside;
        if (n > bytes - done) n = bytes - done;
        u8* d = (u8*)to + done;
        if (n == 512) read_sector(lba, d); else memcpy(d, get_sector(lba) + inside, n);
        done += n;
        if (at + n == size) c = next_cluster(c);
    }
    return done;
}
