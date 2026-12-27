#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Our own test cartridge for the Game.com: checks things, and draws a box for each that's right, side by side. Then one for
# the A button or a touch at the top left, four shades, and an 880 Hz note. It counts its starts in what's kept. Assembled
# by hand, as the Neo Geo Pocket's is.
from neogeopocket import Code

LT, OV, Z, ALWAYS, NZ = 7, 4, 6, 8, 14
IE0, IR0, P0, P1, P2, MMU3, LCC, DMC = 0x10, 0x12, 0x14, 0x15, 0x16, 0x27, 0x30, 0x34
SGC, LEVEL, TIME, TM0C, TM0D, TM1C, WAVE, SEEN = 0x40, 0x42, 0x47, 0x50, 0x51, 0x52, 0x60, 0x90
PAIR = {0: 0, 8: 1, 2: 2, 10: 3, 4: 4, 12: 5, 6: 6, 14: 7}

class Main(Code):
    def big(self, v): # a word: the high half first
        if isinstance(v, str): self.later.append((len(self.d), v, 2, "big")); v = 0
        self.b(v >> 8, v)
    def mov(self, r, v): self.b(0x58, v, r)
    def pair(self, r, v): self.b(0x78 + PAIR[r]); self.big(v)
    def cp(self, r, v): self.b(0x50, v, r)
    def cp16(self, r, v): self.b(0x68, r); self.big(v)
    def get16(self, r, a): self.b(0x3A, 0x80 | PAIR[r] << 3); self.big(a)
    def put16(self, a, r): self.b(0x3B, 0x80 | PAIR[r] << 3); self.big(a)
    def get(self, r, a): self.b(0x38, 0x80 | r << 3); self.big(a)
    def br(self, cc, n): self.to(0xD0 + cc, n)
    def call(self, n): self.b(0x49); self.big(n)
    def copy(self, how, x1, y1, wide, high, x2, y2, colours, page=0x10): # the first of each two is down the screen
        for i, v in enumerate((x1, y1, wide - 1, high - 1, x2, y2, colours, page, 0)): self.mov(DMC + 1 + i, v)
        self.mov(DMC, 0x80 | how); self.call("copy")
    def box(self, i): self.copy(3, 0, 128, 16, 12, 16, 16 * i, 0xC0); self.name("n%d" % i)
    def done(self):
        for at, n, size, after in self.later:
            v = self.names[n] - (self.at + after if after not in (None, "big") else 0)
            self.d[at:at + size] = (v & (1 << 8 * size) - 1).to_bytes(size, "big" if after == "big" else "little")
        return bytes(self.d)

c = Main(0x4000)
c.b(0x02, 0x20, 0x40, 0x20, 3, *b"TigerDMGC", 0, 0, 0, *b"TESTER   ", 0, 0, 0xA5, 0, 0, 0)
# The BIOS calls this with what it wants: 0 is to start
c.cp(2, 0); c.br(Z, "start"); c.b(0x00, 0, 0xF8)
c.name("copy"); c.mov(IE0, 0x80); c.b(0xF1, 0xFF, 0xA7, IR0); c.mov(IE0, 0); c.b(0xF8)   # halt till it's done
c.name("picture"); c.b(0xA0, IR0); c.name("wait"); c.b(0x80, IR0, 0xFD, 0xF8)             # the next one
c.name("timer"); c.b(0x08, SEEN, 0xF8)
c.name("words"); c.big(0x5A5A); c.big(0x1234)
c.name("start"); c.b(0xFE); c.mov(IE0, 0); c.mov(IE0 + 1, 0); c.mov(TM1C, 0)
c.mov(LCC, 0xB0); c.mov(LCC + 1, 7); c.copy(3, 0, 128, 160, 200, 0, 0, 0)
# 0: sums, and one in decimal
c.b(0xC1, 57, 0x4D, 43, 0, 0x5D, 10, 0); c.cp16(0, 245); c.br(NZ, "n0")
c.b(0xC2, 0x38, 0x51, 0x47, 2, 0x0C, 2); c.cp(2, 0x85); c.br(NZ, "n0"); c.box(0)
# 1: words
c.pair(4, "words"); c.b(0x3A, 0x74, 0x3A, 0x74); c.cp16(6, 0x1234); c.br(NZ, "n1")        # movw rr6,(rr4)+
c.b(0x69, 6, 0x6D, 0xCC); c.br(OV, "over"); c.br(ALWAYS, "n1"); c.name("over"); c.cp16(6, 0x8000); c.br(NZ, "n1"); c.box(1)
# 2 and 3: pictures; and an interrupt, a hundred a second
c.call("picture"); c.call("picture"); c.box(2)
c.mov(SEEN, 0); c.pair(4, "timer"); c.put16(0x106, 4); c.mov(0xA9, 0x20); c.mov(TM0D, 49); c.mov(TM0C, 0x81)
c.mov(IE0, 0x40); c.b(0xFD, 0xC3, 6); c.name("six"); c.call("picture"); c.to(0x73, "six"); c.b(0xFE)
c.mov(IE0, 0); c.mov(TM0C, 0); c.b(0x52, 9, SEEN); c.cp(SEEN, 3); c.br(LT, "ten"); c.br(ALWAYS, "n3"); c.name("ten"); c.box(3)
# 4: the picture can't be read but by copying it
c.get(1, 0xA004); c.cp(1, 0); c.br(NZ, "n4")
c.copy(7, 16, 0, 16, 1, 0, 100, 0xE4); c.get16(6, 0xF900); c.cp16(6, 0xFFFF); c.br(NZ, "n4"); c.box(4)
# 5: a number that's kept
c.get16(6, 0xF800); c.b(0x18, 6); c.put16(0xF800, 6); c.get16(0, 0xF800); c.b(0x60, 6, 0); c.br(NZ, "n5"); c.box(5)
# 6: the rest of the cartridge
c.mov(MMU3, 0x21); c.get(1, 0x7000); c.cp(1, 0x77); c.br(NZ, "n6"); c.mov(MMU3, 0x23); c.get(1, 0x7000); c.cp(1, 0x88); c.br(NZ, "n6"); c.box(6)
# The shades, and the note
for i in range(4): c.copy(3, 0, 128, 16, 40, 136, 40 * i, i << 6)
for i in range(16): c.mov(WAVE + i, 0x77 if i < 8 else 0x88)
c.mov(LEVEL, 31); c.mov(TIME - 1, 0); c.mov(TIME, 177); c.mov(SGC, 0x81)
# 7: the A button, or a touch
c.name("keys"); c.mov(P1, 0xFF); c.mov(P2, 0x7F); c.b(0x87, P0, 9); c.mov(P1, 0xFB); c.mov(P2, 0xFF); c.b(0x88, P0); at = len(c.d); c.b(0)
c.d[at] = 0; c.copy(3, 0, 128, 16, 12, 16, 112, 0xC0); far = len(c.d); c.b(0x98); c.big("keys")
c.d[at] = len(c.d) - at - 1; c.copy(3, 0, 128, 16, 12, 16, 112, 0x40); c.b(0x98); c.big("keys")
d = bytearray(c.done()); assert len(d) < 0x2000
d += b"\xFF" * (0x8000 - len(d))
d[0x3000], d[0x7000] = 0x77, 0x88
if __name__ == "__main__": open("gamecom.tgc", "wb").write(d)
