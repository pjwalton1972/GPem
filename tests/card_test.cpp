// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// SmartMedia: identify, erase, program, read back, spare area and unique ID.
#include "../core/cardimage.h"
#include "../core/smartmedia.h"
#include <cstdio>
#include <cstdlib>
using namespace gpem;
#define CHECK(x) do { if (!(x)) { std::printf("failed: %s (line %d)\n", #x, __LINE__); return 1; } } while (0)
static void address(SmartMedia& c, int col, int page) { c.address(u8(col)); c.address(u8(page)); c.address(u8(page >> 8)); }
int main() {
    std::vector<u8> img(1024 + 0x8000 * 528, 0xFF);
    img[0] = 0xEC; img[1] = 0x73; img[2] = 0xA5;
    for (int i = 0; i < 16; i++) img[256 + i] = u8(i * 7);
    SmartMedia c;
    CHECK(!c.load(std::vector<u8>(100)));
    CHECK(c.load(img));
    c.command(0x90); c.address(0);
    CHECK(c.read() == 0xEC && c.read() == 0x73);
    const int page = 0x1234;
    c.command(0x80); address(c, 0, page);
    for (int i = 0; i < 528; i++) c.write(u8(i * 3));
    c.command(0x10); c.command(0x70);
    CHECK((c.read() & 0x41) == 0x40);
    CHECK(c.dirty());
    c.command(0x00); address(c, 0, page);
    for (int i = 0; i < 528; i++) CHECK(c.read() == u8(i * 3));
    CHECK(c.read() == 0xFF); // carries on into the next page
    c.command(0x01); address(c, 4, page);
    CHECK(c.read() == u8(260 * 3));
    c.command(0x50); address(c, 5, page);
    CHECK(c.read() == u8(517 * 3));
    c.command(0x50); c.command(0x80); address(c, 2, page + 1); // program just the spare area
    c.write(0x55); c.command(0x10);
    c.command(0x50); address(c, 2, page + 1);
    CHECK(c.read() == 0x55);
    CHECK(c.image()[1024 + size_t(page) * 528 + 1] == 3);
    c.command(0x60); c.address(u8(page)); c.address(page >> 8); c.command(0xD0);
    c.command(0x00); address(c, 0, page);
    CHECK(c.read() == 0xFF);
    c.command(0xFF); c.command(0x30); c.command(0x65); c.command(0x00); address(c, 0, 0);
    for (int i = 0; i < 16; i++) CHECK(c.read() == u8(i * 7));
    CHECK(c.read() == 0xFF);
    c.command(0x01); address(c, 4, page + 2); // and then ordinary reads work again
    CHECK(c.read() == 0xFF);
    c.command(0x50); c.command(0x80); address(c, 2, page + 1); c.write(0x5A); c.command(0x10);
    c.command(0x50); address(c, 2, page + 1);
    CHECK(c.read() == 0x5A);

    // Built cards: readable, sized to fit, and refused when nothing is big enough
    const std::vector<u8> one = makeCard({{"GAME/HELLO.GXB", std::vector<u8>(5000, 7)}});
    CHECK(one.size() == img.size() && c.load(one) && !c.hasProtectedGame());
    CHECK(makeCard({{"A.DAT", std::vector<u8>(20 << 20)}})[1] == 0x75);
    CHECK(makeCard({{"A.DAT", std::vector<u8>(130 << 20)}}).empty());
    CHECK(c.load(makeCard({{"GAME/GAME.GXE", std::vector<u8>(100)}})) && c.hasProtectedGame());
    CHECK(shortName("My Long Game (v1.2).fxe") == "MYLONGGA.FXE");
    std::puts("card tests passed");
}
