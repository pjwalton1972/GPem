// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Finds where the recompiler first goes wrong. Build with -DGPEM_TRACE, run recompiler_test, or
// another test with and without GPEM_INTERPRET=1, with GPEM_TRACE=name. Then give this name.recompiler
// and name.interpreter.
#include <cstdint>
#include <cstdio>
#include <cstring>
struct Row { uint32_t v[20]; };
static bool next(FILE* f, Row& r) { return std::fread(&r, sizeof r, 1, f) == 1; }
static uint64_t when(const Row& r) { return r.v[0] | uint64_t(r.v[1] & 0x7FFFFFFF) << 32; }
static void show(const char* s, const Row& r) {
    std::printf("%s cpu%d clock %llu pc %08x cpsr %08x\n  ", s, r.v[1] >> 31, (unsigned long long)when(r), r.v[2], r.v[3]);
    for (int i = 0; i < 16; i++) std::printf(" %08x", r.v[4 + i]);
    std::puts("");
}
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    FILE *a = std::fopen(argv[1], "rb"), *b = std::fopen(argv[2], "rb");
    Row x, y, good{}, path[24] = {};
    long long rows = 0;
    int at = 0;
    while (next(a, x)) {
        at = 0;
        if (rows && !std::memcmp(&x, &good, 80)) continue;
        for (;;) {
            if (!next(b, y)) { std::printf("same for %lld rows\n", rows); return 0; }
            path[at++ % 24] = y;
            if (y.v[1] >> 31 == x.v[1] >> 31 && when(y) >= when(x)) break;
        }
        if (std::memcmp(&x, &y, 80)) {
            std::printf("differs after %lld rows\n", rows);
            show("last same  ", good); show("recompiler ", x); show("interpreter", y);
            std::puts("the interpreter's way there:");
            for (int i = at > 24 ? at - 24 : 0; i < at; i++) show(" ", path[i % 24]);
            return 1;
        }
        good = x; rows++;
    }
    std::printf("same for %lld rows\n", rows);
}
