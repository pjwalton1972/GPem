#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Our own test cartridge for the Pokemon Mini: checks things, and draws a box for each that's right, side by side. Then the
# A button's, a pattern, and an 880 Hz note. It counts its starts in what's kept. Assembled by hand, as the Neo Geo Pocket's is.
from neogeopocket import Code

class Main(Code):
    def port(self, a, v): self.b(0xDD, a, v)                      # ld [br:a],v
    def on(self, a, v): self.b(0xD9, a, v)                        # or
    def off(self, a, v): self.b(0xD8, a, ~v)                      # and
    def jump(self, op, n):                                        # short, from its last byte
        self.b(op); self.later.append((len(self.d), n, 1, len(self.d))); self.b(0)
    def far(self, op, n):
        self.b(op); self.later.append((len(self.d), n, 2, len(self.d) + 1)); self.b(0, 0)
    def call(self, n): self.far(0xF2, n)

C, NC, Z, NZ, ALWAYS = 0xE4, 0xE5, 0xE6, 0xE7, 0xF1
MAP, SEEN = 0x1360, 0x1600                                        # what the interrupts have done: pictures, and timer 1

c = Main(0x2100)
c.b(*b"MN")
for i in range(27): # where the BIOS sends each interrupt
    c.far(0xF3, {0: "start", 2: "drawn", 5: "timer"}.get(i, "drawn")); c.b(0, 0, 0)
c.d += bytes(0xD0 - len(c.d))
box = lambda i: (c.b(0xB0, 1, 0xCE, 0xD4), c.n(MAP + 12 + i, 2))  # ld a,1 / ld [..],a
c.name("start")
c.b(0x9F, 0xC0, 0xB4, 0x20, 0xCF, 0x6E, 0x00, 0x20)               # no interrupts, br=20, sp=2000
c.b(0xC6); c.n(MAP, 2); c.b(0xB1, 192); c.name("clear"); c.b(0xB6, 0, 0x92); c.jump(0xF5, "clear")
c.b(0xC4, 0, 0, 0xBC); c.n(SEEN, 2)
c.b(0xB0); c.n("tiles", 1); c.b(0x78, 0x82); c.port(0x83, 0); c.later.append((len(c.d) - 1, "tiles high", 1, None)); c.port(0x84, 0)
c.port(0x85, 0); c.port(0x86, 0); c.port(0x80, 0x0A); c.port(0x81, 0x09)   # a map, one picture in two
c.port(0x18, 0x0D); c.port(0x19, 0x20); c.port(0x32, 155); c.port(0x33, 0); c.port(0x30, 0x86) # timer 1 at 100 Hz
c.port(0x20, 0x88); c.port(0x23, 0x48); c.b(0x9C, 0x3F)
# 0: sums
c.b(0xB0, 57, 0xB2, 43, 0xCE, 0xD8, 0xB0, 10, 0xCE, 0xD9, 0xD5, 245, 1); c.jump(NZ, "n0"); box(0) # mlt, div, cp hl
c.name("n0")
# 1: in decimal, and a word at an odd place
c.b(0x9D, 0x10, 0xB0, 0x38, 0x02, 0x47, 0x9C, 0xEF, 0x32, 0x85); c.jump(NZ, "n1")
c.b(0xC5, 0x5A, 0xA5, 0xBD, 0x11, 0x16, 0xCE, 0xD0, 0x12, 0x16, 0x32, 0xA5); c.jump(NZ, "n1"); box(1)
c.name("n1")
# 2 and 3: interrupts, one a picture and a hundred a second
c.b(0xC5); c.n(SEEN, 2)
c.name("one"); c.b(0xCE, 0xAE, 0x45, 0x32, 2); c.jump(C, "one"); c.b(0xB0, 0, 0xCE, 0xD4); c.n(SEEN + 1, 2)
c.name("four"); c.b(0xCE, 0xAE, 0x45, 0x32, 6); c.jump(C, "four"); box(2)
c.b(0xCE, 0xD0); c.n(SEEN + 1, 2); c.b(0x32, 10); c.jump(C, "n3"); c.b(0x32, 13); c.jump(NC, "n3"); box(3)
c.name("n3")
# 4: the picture's counter
c.b(0x4C, 0x8A); c.name("next"); c.b(0x44, 0x8A, 0x31); c.jump(Z, "next"); box(4)
# 5: a number that's kept
c.port(0x61, 0x0C); c.port(0x60, 0x0C)
def number(): c.call("where"); c.call("begin"); c.b(0xB0, 0xA1); c.call("send"); c.call("get"); c.call("stop")
number(); c.b(0x80, 0xCF, 0xB0)                                    # inc a / push a
c.call("where"); c.b(0xCF, 0xB4, 0xCF, 0xB0); c.call("send"); c.call("stop")
number(); c.b(0xCF, 0xB5, 0x31); c.jump(NZ, "n5"); box(5)   # pop b / cp a,b
c.name("n5")
# 6: two of the BIOS's calls: choosing how often it draws, and which that is
c.b(0xB0, 3, 0xFC, 0x7E, 0xB0, 0, 0xFC, 0x80, 0x32, 3); c.jump(NZ, "n6"); box(6)
c.name("n6"); c.port(0x81, 0x09)
# The pattern, and the note
c.b(0xC6); c.n(MAP + 84, 2); c.b(0xB1, 12); c.name("pattern"); c.b(0xB6, 2, 0x92); c.jump(0xF5, "pattern")
c.port(0x1C, 0x08); c.port(0x1D, 0); c.port(0x4A, 2272 & 255); c.port(0x4B, 2272 >> 8); c.port(0x4C, 1136 & 255); c.port(0x4D, 1136 >> 8)
c.port(0x48, 0x86); c.port(0x70, 0); c.port(0x71, 3)
# 7: the A button; and it shakes while it's held
c.on(0x60, 0x10)
c.name("keys"); c.b(0xCE, 0xAE, 0xDC, 0x52, 1); c.jump(Z, "down")
c.off(0x61, 0x10); c.b(0xB0, 2); c.jump(ALWAYS, "show"); c.name("down"); c.on(0x61, 0x10); c.b(0xB0, 1); c.name("show"); c.b(0xCE, 0xD4); c.n(MAP + 19, 2); c.jump(ALWAYS, "keys")

c.name("drawn"); c.b(0xA1, 0xC5); c.n(SEEN, 2); c.b(0x86, 0xA9); c.port(0x27, 0x40); c.b(0xF9)      # inc [hl] / rete
c.name("timer"); c.b(0xA1, 0xC5); c.n(SEEN + 1, 2); c.b(0x86, 0xA9); c.port(0x27, 0x08); c.b(0xF9)
# The two wires of the EEPROM
c.name("begin"); c.on(0x61, 4); c.on(0x61, 8); c.off(0x61, 4); c.off(0x61, 8); c.b(0xF8)
c.name("stop"); c.off(0x61, 4); c.on(0x61, 8); c.on(0x61, 4); c.b(0xF8)
c.name("where"); c.call("begin"); c.b(0xB0, 0xA0); c.call("send"); c.b(0xB0, 0); c.call("send"); c.b(0xB0, 0); c.call("send"); c.b(0xF8)
c.name("send"); c.b(0xB1, 8); c.name("bit"); c.off(0x61, 4); c.b(0xCE, 0x94); c.jump(NC, "low"); c.on(0x61, 4)  # rlc a
c.name("low"); c.on(0x61, 8); c.off(0x61, 8); c.jump(0xF5, "bit"); c.off(0x60, 4); c.on(0x61, 8); c.off(0x61, 8); c.on(0x60, 4); c.b(0xF8)
c.name("get"); c.off(0x60, 4); c.b(0xB1, 8); c.name("in"); c.on(0x61, 8); c.b(0xCE, 0x84, 0xDC, 0x61, 4); c.jump(Z, "none"); c.b(0x80) # sll a
c.name("none"); c.off(0x61, 8); c.jump(0xF5, "in"); c.on(0x61, 4); c.on(0x60, 4); c.on(0x61, 8); c.off(0x61, 8); c.b(0xF8)
while len(c.d) & 7: c.b(0)
c.name("tiles"); c.names["tiles high"] = c.here() >> 8
c.b(*[0] * 8, *[255] * 8, *[0xAA, 0x55] * 4)
d = bytes(0x2100) + c.done()
if __name__ == "__main__": open("pokemonmini.min", "wb").write(d + b"\xFF" * (0x4000 - len(d)))
