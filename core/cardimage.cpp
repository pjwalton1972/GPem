// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cardimage.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <memory>

namespace gpem {

std::string shortName(const std::string& name) {
    const size_t dot = name.rfind('.');
    auto clean = [](const std::string& s, size_t max) {
        std::string o;
        for (unsigned char c : s) {
            if (o.size() == max) break;
            if (std::isalnum(c) && c < 128) o += static_cast<char>(std::toupper(c));
            else if (c == '_' || c == '-') o += static_cast<char>(c);
        }
        return o;
    };
    std::string base = clean(name.substr(0, dot), 8);
    if (base.empty()) base = "FILE";
    const std::string ext = dot == std::string::npos ? "" : clean(name.substr(dot + 1), 3);
    return ext.empty() ? base : base + "." + ext;
}

namespace {

u32 parity(u32 v) { v ^= v >> 16; v ^= v >> 8; v ^= v >> 4; return 0x6996 >> (v & 15) & 1; }

struct Node {
    std::string name;
    const std::vector<u8>* data = nullptr; // null for a folder
    std::map<std::string, std::unique_ptr<Node>> children;
    u32 cluster = 0;
};

void put16(u8* p, u32 v) { p[0] = u8(v); p[1] = u8(v >> 8); }
void put32(u8* p, u32 v) { put16(p, v); put16(p + 2, v >> 16); }

// SmartMedia's Hamming code over 256 bytes.
void ecc(const u8* d, u8* out) {
    u32 column = 0, line = 0, lineInverse = 0;
    for (u32 i = 0; i < 256; i++) {
        const u32 v = d[i];
        const u32 odd = parity(v);
        column ^= u32(parity(v & 0x55)) | parity(v & 0xAA) << 1 | parity(v & 0x33) << 2 |
                  parity(v & 0xCC) << 3 | parity(v & 0x0F) << 4 | parity(v & 0xF0) << 5;
        if (odd) { line ^= i; lineInverse ^= ~i & 0xFF; }
    }
    u32 pairs = 0; // LP15 LP14 ... LP1 LP0
    for (int b = 0; b < 8; b++) pairs |= (line >> b & 1) << (b * 2 + 1) | (lineInverse >> b & 1) << (b * 2);
    out[0] = u8(~pairs);
    out[1] = u8(~(pairs >> 8));
    out[2] = u8(~(column << 2));
}

struct Builder {
    u32 id, sectors, heads, perTrack, clusterSectors, start;
    std::vector<u8> disk, fat;
    u32 fatSectors = 0, clusters = 0, next = 2;
    bool fat16 = false;

    u8* cluster(u32 c) { return &disk[size_t(start + 1 + fatSectors * 2 + 16 + (c - 2) * clusterSectors) * 512]; }
    void link(u32 c, u32 v) {
        if (fat16) { put16(&fat[c * 2], v); return; }
        u8* p = &fat[c * 3 / 2];
        if (c & 1) { p[0] = u8((p[0] & 0x0F) | v << 4); p[1] = u8(v >> 4); }
        else { p[0] = u8(v); p[1] = u8((p[1] & 0xF0) | (v >> 8 & 15)); }
    }
    // Contiguous clusters for `bytes`; 0 if the card is full.
    u32 allocate(size_t bytes) {
        const u32 n = std::max<u32>(1, u32((bytes + clusterSectors * 512 - 1) / (clusterSectors * 512)));
        if (next + n > clusters + 2) return 0;
        const u32 first = next;
        for (u32 i = 0; i < n; i++) link(first + i, i + 1 < n ? first + i + 1 : 0xFFFF);
        next += n;
        return first;
    }
    static void entry(u8* e, const std::string& name, bool folder, u32 cluster, u32 size) {
        std::memset(e, ' ', 11);
        if (name[0] == '.') std::memcpy(e, name.data(), name.size());
        else {
            const size_t dot = name.find('.');
            std::memcpy(e, name.data(), std::min(name.size(), dot));
            if (dot != std::string::npos) std::memcpy(e + 8, name.data() + dot + 1, name.size() - dot - 1);
        }
        std::memset(e + 11, 0, 21);
        e[11] = folder ? 0x10 : 0x20;
        put16(e + 24, (2004 - 1980) << 9 | 1 << 5 | 1); // 1 January 2004
        put16(e + 26, cluster);
        put32(e + 28, size);
    }
    bool place(Node& n) {
        if (n.data) {
            if (n.data->empty()) return true;
            n.cluster = allocate(n.data->size());
            if (!n.cluster) return false;
            std::memcpy(cluster(n.cluster), n.data->data(), n.data->size());
            return true;
        }
        n.cluster = allocate((n.children.size() + 3) * 32);
        if (!n.cluster) return false;
        for (auto& [k, c] : n.children) if (!place(*c)) return false;
        return true;
    }
    void list(Node& n, u8* at, u32 self, u32 parent) {
        if (self) { entry(at, ".", true, self, 0); entry(at + 32, "..", true, parent, 0); at += 64; }
        for (auto& [k, c] : n.children) {
            entry(at, c->name, !c->data, c->cluster, c->data ? u32(c->data->size()) : 0);
            at += 32;
            if (!c->data) list(*c, cluster(c->cluster), c->cluster, self);
        }
    }

    bool build(Node& root) {
        disk.assign(size_t(sectors) * 512, 0);
        const u32 total = sectors - start;
        fat16 = total / clusterSectors > 4084;
        // FAT size, large enough for every cluster
        const u32 guess = total / clusterSectors + 2;
        fatSectors = ((fat16 ? guess * 2 : guess * 3 / 2 + 1) + 511) / 512;
        clusters = (total - 1 - fatSectors * 2 - 16) / clusterSectors;
        fat.assign(size_t(fatSectors) * 512, 0);
        link(0, 0xFFF8);
        link(1, 0xFFFF);
        if (root.children.size() > 256) return false;
        for (auto& [k, c] : root.children) if (!place(*c)) return false;
        list(root, &disk[size_t(start + 1 + fatSectors * 2) * 512], 0, 0);

        u8* m = disk.data(); // partition table
        u8* p = m + 446;
        auto chs = [this](u8* q, u32 lba) {
            const u32 cyl = lba / (heads * perTrack);
            q[0] = u8(lba / perTrack % heads);
            q[1] = u8((lba % perTrack + 1) | (cyl >> 2 & 0xC0));
            q[2] = u8(cyl);
        };
        p[0] = 0x80;
        chs(p + 1, start);
        p[4] = fat16 ? (total < 65536 ? 4 : 6) : 1;
        chs(p + 5, sectors - 1);
        put32(p + 8, start);
        put32(p + 12, total);
        m[510] = 0x55; m[511] = 0xAA;

        u8* b = &disk[size_t(start) * 512]; // boot sector
        b[0] = 0xE9;
        std::memcpy(b + 3, "GPem 1.0", 8);
        put16(b + 11, 512);
        b[13] = u8(clusterSectors);
        put16(b + 14, 1);
        b[16] = 2;
        put16(b + 17, 256);
        put16(b + 19, total < 65536 ? total : 0);
        b[21] = 0xF8;
        put16(b + 22, fatSectors);
        put16(b + 24, perTrack);
        put16(b + 26, heads);
        put32(b + 28, start);
        put32(b + 32, total < 65536 ? 0 : total);
        b[36] = 0x80;
        b[38] = 0x29;
        put32(b + 39, 0x47503332);
        std::memcpy(b + 43, "GPEM       ", 11);
        std::memcpy(b + 54, fat16 ? "FAT16   " : "FAT12   ", 8);
        b[510] = 0x55; b[511] = 0xAA;
        for (u32 i = 0; i < 2; i++) std::memcpy(&disk[size_t(start + 1 + i * fatSectors) * 512], fat.data(), fat.size());
        return true;
    }

    std::vector<u8> image() const {
        const u32 blocks = sectors / 32 * 1024 / 1000; // 1000 logical blocks in each zone of 1024
        std::vector<u8> out(1024 + size_t(blocks) * 32 * 528, 0xFF);
        std::memset(out.data(), 0, 1024);
        out[0] = 0xEC; out[1] = u8(id); out[2] = 0xA5;
        static const char serial[17] = "GPem virtual SMC"; // the card's unique ID
        std::memcpy(&out[256], serial, 16);
        std::memset(&out[272], 0xFF, 16);
        auto page = [&out](u32 block, u32 n) { return &out[1024 + (size_t(block) * 32 + n) * 528]; };
        auto spare = [](u8* q, u32 address) {
            u8* s = q + 512;
            s[6] = s[11] = u8(address >> 8);
            s[7] = s[12] = u8(address);
            u8 e[3];
            ecc(q, e); std::memcpy(s + 13, e, 3);
            ecc(q + 256, e); std::memcpy(s + 8, e, 3);
        };
        // Block 0: card information structure, as the SmartMedia format lays down.
        static const u8 cis[] = {0x01, 0x03, 0xD9, 0x01, 0xFF, 0x18, 0x02, 0xDF, 0x01, 0x20};
        u8* c = page(0, 0);
        std::memset(c, 0, 512);
        std::memcpy(c, cis, sizeof cis);
        std::memcpy(c + 256, cis, sizeof cis);
        spare(c, 0);
        for (u32 l = 0; l < sectors / 32; l++) {
            const u32 zone = l / 1000, n = l % 1000, block = zone * 1024 + n + (zone ? 0 : 2);
            u32 address = 0x1000 | n << 1;
            address |= u32(parity(address));
            const u8* from = &disk[size_t(l) * 32 * 512];
            for (u32 i = 0; i < 32; i++) {
                u8* q = page(block, i);
                std::memcpy(q, from + i * 512, 512);
                spare(q, address);
            }
        }
        return out;
    }
};

} // namespace

std::vector<u8> makeCard(const std::vector<CardFile>& files) {
    Node root;
    for (const char* folder : {"GAME", "GPMM", "GPETC", "GPSYS"}) {
        auto n = std::make_unique<Node>();
        n->name = folder;
        root.children[folder] = std::move(n);
    }
    for (const CardFile& f : files) {
        Node* at = &root;
        size_t from = 0;
        for (;;) {
            const size_t slash = f.path.find('/', from);
            const std::string name = shortName(f.path.substr(from, slash - from));
            auto& child = at->children[name];
            if (!child) { child = std::make_unique<Node>(); child->name = name; if (slash == std::string::npos) child->data = &f.data; }
            if (slash == std::string::npos) break;
            if (child->data) return {}; // a file where a folder is needed
            at = child.get();
            from = slash + 1;
        }
    }
    // id, sectors, heads, sectors a track, sectors a cluster, first sector of the partition
    static const u32 sizes[][6] = {{0x73, 32000, 4, 16, 32, 41}, {0x75, 64000, 8, 16, 32, 35},
                                   {0x76, 128000, 8, 32, 32, 55}, {0x79, 256000, 16, 32, 32, 47}};
    for (const auto& s : sizes) {
        Builder b{s[0], s[1], s[2], s[3], s[4], s[5], {}, {}};
        if (b.build(root)) return b.image();
    }
    return {};
}

} // namespace gpem
