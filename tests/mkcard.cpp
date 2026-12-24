// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// mkcard out.smc CARD/PATH.FXE=file ... : makes a card image from files.
#include "../core/cardimage.h"
#include <cstdio>
#include <fstream>
#include <iterator>
using namespace gpem;
int main(int argc, char** argv) {
    std::vector<CardFile> files;
    for (int i = 2; i < argc; i++) {
        const std::string s = argv[i]; const size_t e = s.find('=');
        std::ifstream f(s.substr(e + 1), std::ios::binary);
        if (e == std::string::npos || !f) { std::fprintf(stderr, "can't read %s\n", argv[i]); return 1; }
        files.push_back({s.substr(0, e), {std::istreambuf_iterator<char>(f), {}}});
    }
    const std::vector<u8> c = argc > 1 ? makeCard(files) : std::vector<u8>();
    if (c.empty()) return 1;
    std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<const char*>(c.data()), std::streamsize(c.size()));
}
