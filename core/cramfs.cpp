// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
#include "cramfs.h"
#include <algorithm>
#include <cstring>

namespace gpem {

// ---------------------------------------------------------------- inflate (RFC 1951)

namespace {
struct Bits {
    const u8* p;
    size_t n;
    u64 hold = 0;
    int have = 0;
    bool ok = true;
    void fill() { while (have <= 56 && n) { hold |= u64(*p++) << have; n--; have += 8; } }
    void drop(int k) { if (k > have) { ok = false; k = have; } hold >>= k; have -= k; }
    u32 take(int k) {
        if (have < k) fill();
        const u32 v = static_cast<u32>(hold) & ((1u << k) - 1);
        drop(k);
        return v;
    }
};
struct Codes {
    static constexpr int QUICK = 10; // codes this long or less are looked up whole
    u16 count[16] = {}, symbol[288] = {}, quick[1 << QUICK] = {}; // quick: symbol << 4 | length
    void make(const u8* length, int n) {
        std::fill(count, count + 16, u16(0));
        std::fill(quick, quick + (1 << QUICK), u16(0));
        for (int i = 0; i < n; i++) count[length[i]]++;
        count[0] = 0;
        u32 at[17] = {}, code[17] = {};
        for (int i = 1; i < 16; i++) { at[i + 1] = at[i] + count[i]; code[i + 1] = (code[i] + count[i]) << 1; }
        for (int i = 0; i < n; i++) if (const int len = length[i]) {
            symbol[at[len]++] = static_cast<u16>(i);
            const u32 c = code[len]++;
            if (len > QUICK || c >> len) continue;
            u32 r = 0;
            for (int b = 0; b < len; b++) r |= (c >> b & 1) << (len - 1 - b);
            for (; r < 1u << QUICK; r += 1u << len) quick[r] = static_cast<u16>(i << 4 | len);
        }
    }
    int read(Bits& b) const {
        if (b.have < 15) b.fill();
        if (const u16 q = quick[b.hold & ((1 << QUICK) - 1)]) { b.drop(q & 15); return q >> 4; }
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; len++) {
            code |= static_cast<int>(b.hold >> (len - 1) & 1);
            if (code - count[len] < first) { b.drop(len); return symbol[index + code - first]; }
            index += count[len];
            first = (first + count[len]) << 1;
            code <<= 1;
        }
        b.ok = false;
        return 0;
    }
};
}

bool inflate(const u8* p, size_t n, std::vector<u8>& out, size_t most) {
    static const u16 lengths[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const u16 distances[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const u8 order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    out.clear();
    Bits b{p, n};
    for (bool last = false; !last && b.ok;) {
        last = b.take(1);
        const u32 type = b.take(2);
        if (type == 0) {
            b.drop(b.have & 7); // to a whole byte, and hand back those not used
            b.p -= b.have / 8;
            b.n += static_cast<size_t>(b.have / 8);
            b.hold = 0;
            b.have = 0;
            if (b.n < 4) return false;
            const size_t k = b.p[0] | b.p[1] << 8;
            if ((k ^ 0xFFFF) != static_cast<size_t>(b.p[2] | b.p[3] << 8) || k > b.n - 4 || out.size() + k > most) return false;
            out.insert(out.end(), b.p + 4, b.p + 4 + k);
            b.p += 4 + k;
            b.n -= 4 + k;
            continue;
        }
        if (type == 3) return false;
        u8 len[320] = {};
        Codes literal, distance;
        if (type == 1) {
            for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            literal.make(len, 288);
            std::fill(len, len + 30, u8(5));
            distance.make(len, 30);
        } else {
            const int nl = static_cast<int>(b.take(5)) + 257, nd = static_cast<int>(b.take(5)) + 1, nc = static_cast<int>(b.take(4)) + 4;
            if (!b.ok || nl > 286 || nd > 30) return false;
            for (int i = 0; i < nc; i++) len[order[i]] = static_cast<u8>(b.take(3));
            Codes c;
            c.make(len, 19);
            std::fill(len, len + 320, u8(0));
            for (int i = 0; i < nl + nd && b.ok;) {
                const int s = c.read(b);
                if (s < 16) { len[i++] = static_cast<u8>(s); continue; }
                if (s == 16 && !i) return false;
                const u8 v = s == 16 ? len[i - 1] : 0;
                const int times = static_cast<int>(s == 16 ? 3 + b.take(2) : s == 17 ? 3 + b.take(3) : 11 + b.take(7));
                if (i + times > nl + nd) return false;
                std::fill(len + i, len + i + times, v);
                i += times;
            }
            literal.make(len, nl);
            distance.make(len + nl, nd);
        }
        while (b.ok) {
            const int s = literal.read(b);
            if (!b.ok || s == 256) break;
            if (s < 256) { if (out.size() >= most) return false; out.push_back(static_cast<u8>(s)); continue; }
            if (s > 285) return false;
            const int i = s - 257;
            const size_t k = lengths[i] + b.take(i < 8 || i == 28 ? 0 : (i - 4) / 4);
            const int d = distance.read(b);
            if (!b.ok || d > 29) return false;
            const size_t back = distances[d] + b.take(d < 2 ? 0 : (d - 2) / 2);
            if (!b.ok || back > out.size() || out.size() + k > most) return false;
            const size_t at = out.size();
            out.resize(at + k);
            for (size_t x = 0; x < k; x++) out[at + x] = out[at + x - back];
        }
    }
    return b.ok;
}

bool unzlib(const u8* p, size_t n, std::vector<u8>& out, size_t most) {
    out.clear();
    return n >= 2 && (p[0] & 15) == 8 && (p[0] << 8 | p[1]) % 31 == 0 && !(p[1] & 32) && inflate(p + 2, n - 2, out, most);
}

// ---------------------------------------------------------------- cramfs

static u32 word(const std::vector<u8>& d, size_t at) { u32 v = 0; if (at + 4 <= d.size()) std::memcpy(&v, &d[at], 4); return v; }

bool readCramfs(const std::vector<u8>& d, const std::function<void(const CramFile&)>& add) {
    size_t top = 0; // some start with room for a boot loader
    if (word(d, 0) != 0x28CD3D45) { top = 512; if (word(d, 512) != 0x28CD3D45) return false; }
    int left = 20000;
    const std::function<void(const std::string&, u32, u32, int)> folder = [&](const std::string& path, u32 at, u32 size, int depth) {
        if (depth > 12 || u64(at) + size > d.size()) return;
        for (u32 i = 0; i + 12 <= size && left-- > 0;) {
            const u32 a = word(d, at + i), b = word(d, at + i + 4), c = word(d, at + i + 8), length = (c & 63) * 4;
            if (!length || i + 12 + length > size) return;
            const char* s = reinterpret_cast<const char*>(&d[at + i + 12]);
            const std::string name(s, strnlen(s, length));
            i += 12 + length;
            if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos) continue;
            const CramFile f{path + name, a & 0xFFFF, b & 0xFFFFFF, (c >> 6) * 4};
            add(f);
            if ((f.mode & 0170000) == 0040000) folder(f.path + "/", f.offset, f.size, depth + 1);
        }
    };
    folder("", (word(d, top + 72) >> 6) * 4, word(d, top + 68) & 0xFFFFFF, 0);
    return true;
}

std::vector<u8> cramData(const std::vector<u8>& d, const CramFile& f) {
    constexpr u32 BLOCK = 4096;
    std::vector<u8> out, part;
    const u32 blocks = (f.size + BLOCK - 1) / BLOCK;
    u32 at = f.offset + blocks * 4;
    for (u32 i = 0; i < blocks; i++) {
        const u32 end = word(d, f.offset + i * 4), want = std::min(BLOCK, f.size - i * BLOCK);
        if (end < at || end > d.size()) break;
        if (end > at && unzlib(&d[at], end - at, part, BLOCK)) { part.resize(want); out.insert(out.end(), part.begin(), part.end()); }
        else out.resize(out.size() + want); // a block of nothing isn't stored
        at = end;
    }
    out.resize(f.size);
    return out;
}

} // namespace gpem
