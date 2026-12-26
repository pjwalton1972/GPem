// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Stands in for GamePark Holdings' libunicodefont, which many GP2X programs were linked with.
// Letters are 12 rows, the leftmost dot in the top bit; other scripts show as a box.
#include "font8x8_basic.h"
int GetFont(unsigned short code, unsigned short* data, int* height, int* width) {
    const int known = code >= 32 && code < 127;
    int y, x;
    *width = 8;
    *height = 12;
    for (y = 0; y < 12; y++) {
        unsigned short row = 0;
        if (!known) row = y == 2 || y == 9 ? 0x7E00 : y > 2 && y < 9 ? 0x4200 : 0;
        else if (y >= 2 && y < 10) for (x = 0; x < 8; x++) if (font8x8_basic[code][y - 2] >> x & 1) row |= 0x8000 >> x;
        data[y] = row;
    }
    return code < 32 ? -1 : 0;
}
