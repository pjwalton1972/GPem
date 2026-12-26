// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// Checks the Lynx. A box for each check along the top: white for right, red for wrong.
// That it runs at all checks the start-up: cc65 gives it a signed loader, as games have.
#include <lynx.h>
#include <tgi.h>
#include <6502.h>
#define S(a) (*(volatile unsigned char*)(0xFC00 + (a)))
#define M(a) (*(volatile unsigned char*)(0xFD00 + (a)))
static unsigned char ok[8], i, t, n;
static unsigned char line[] = {2, 0x80, 0};                                    // one dot, of pen 1
static unsigned char scb[] = {0x04, 0x90, 0x03, 0, 0, 0, 0, 150, 0, 60, 0, 0, 1, 0, 1, 0x07, 0, 0, 0, 0, 0, 0, 0, 0xEE, 0xEE};
static unsigned char hits[8160 + 4];

static unsigned char draw(unsigned char number) { // returns what was under it
    scb[2] = number;
    scb[5] = (unsigned)line; scb[6] = (unsigned)line >> 8;
    S(0x24) = 23; S(0x25) = 0;
    S(0x0A) = (unsigned)hits; S(0x0B) = (unsigned)hits >> 8;
    S(0x10) = (unsigned)scb; S(0x11) = (unsigned)scb >> 8;
    S(0x90) = 1;
    S(0x91) = 5;
    M(0x90) = 0;
    while (S(0x92) & 1) M(0x91) = 0;
    M(0x90) = 0;
    return scb[23];
}

void main(void) {
    // 0: 1234 x 5678 = 06260060
    S(0x92) = 0;
    S(0x52) = 0x78; S(0x53) = 0x56; S(0x54) = 0x34; S(0x55) = 0x12;
    while (S(0x92) & 0x80) ;
    ok[0] = S(0x60) == 0x60 && S(0x61) == 0x00 && S(0x62) == 0x26 && S(0x63) == 0x06;
    // 1: signed, and added up: 1000 - 5 x 3
    S(0x92) = 0xC0;
    S(0x6C) = 0xE8; S(0x6D) = 3; S(0x6E) = 0; S(0x6F) = 0;
    S(0x52) = 0xFB; S(0x53) = 0xFF; S(0x54) = 3; S(0x55) = 0;
    while (S(0x92) & 0x80) ;
    ok[1] = S(0x60) == 0xF1 && S(0x63) == 0xFF && S(0x6C) == 0xD9 && S(0x6D) == 3 && S(0x6E) == 0;
    S(0x92) = 0;
    // 2: 100000 / 7 = 14285, and 5 left
    S(0x56) = 7; S(0x57) = 0;
    S(0x60) = 0xA0; S(0x61) = 0x86; S(0x62) = 1; S(0x63) = 0;
    while (S(0x92) & 0x80) ;
    ok[2] = S(0x52) == 0xCD && S(0x53) == 0x37 && S(0x54) == 0 && S(0x6C) == 5;
    // 3: a timer that runs once
    SEI();
    M(0x18) = 99; M(0x1A) = 99; M(0x19) = 0x48; M(0x19) = 0x08;
    t = M(0x1B) & 8;
    for (n = 0; n < 100 && !(M(0x1B) & 8); n++) ;
    ok[3] = !t && n > 1 && n < 100 && !M(0x1A);
    // 4: the link hears itself
    M(0x10) = 1; M(0x11) = 0x18;
    M(0x8D);
    M(0x8D) = 0x5A;
    t = M(0x8C) & 0x40;
    for (n = 0; n < 200 && !(M(0x8C) & 0x40); n++) ;
    ok[4] = !t && n < 200 && M(0x8D) == 0x5A;
    // 5: sprites know what they hit
    draw(3);
    t = draw(5);
    ok[5] = t == 3 && draw(1) == 5;
    // 6: the sound's own registers
    M(0x23) = 0; M(0x27) = 0; M(0x21) = 1; M(0x20) = 0xC0;
    ok[6] = M(0x20) == 0xC0 && M(0x21) == 1 && M(0x88) == 1;

    tgi_install(tgi_static_stddrv);
    tgi_init();
    CLI();
    // A note on the left: 250000 / 142 / 2 = 880 Hz
    M(0x50) = 0x01;
    M(0x20) = 0x40;
    M(0x24) = 141;
    M(0x25) = 0x1A;
    while (1) {
        while (tgi_busy()) ;
        ok[7] = S(0xB0) == 1; // 7: the A button
        tgi_clear();
        for (i = 0; i < 8; i++) {
            tgi_setcolor(ok[i] ? COLOR_WHITE : COLOR_RED);
            tgi_bar(i * 16, 8, i * 16 + 7, 23);
        }
        for (i = 1; i < 4; i++) { tgi_setcolor(i == 1 ? COLOR_WHITE : i == 2 ? COLOR_YELLOW : COLOR_GREEN); tgi_bar(i * 30, 92, i * 30 + 29, 101); }
        tgi_updatedisplay();
    }
}
