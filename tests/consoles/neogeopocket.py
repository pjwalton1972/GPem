#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Our own test cartridges for the Neo Geo Pocket and its Color: check things, and draw a box for each that's right. Then
# the A button's, four shades, and an 880 Hz note on the left. They count their starts in what the cartridge keeps.
# There's no assembler for its processor that's easily had, so this has the few instructions that it needs.
import sys

class Code:
    def __init__(self, at):
        self.at, self.d, self.names, self.later = at, bytearray(), {}, []
    def here(self): return self.at + len(self.d)
    def name(self, n): self.names[n] = self.here()
    def b(self, *v):
        for x in v: self.d.append(x & 0xFF)
    def n(self, v, size):
        if isinstance(v, str): self.later.append((len(self.d), v, size, None)); v = 0
        self.d += (v & (1 << 8 * size) - 1).to_bytes(size, "little")
    def to(self, op, n): # a short jump
        self.b(op); self.later.append((len(self.d), n, 1, len(self.d) + 1)); self.b(0)
    def done(self):
        for at, n, size, after in self.later:
            v = self.names[n] - (self.at + after if after else 0)
            self.d[at:at + size] = (v & (1 << 8 * size) - 1).to_bytes(size, "little")
        return bytes(self.d)

NE, EQ, LT, GE, GT, ALWAYS = 0x6E, 0x66, 0x67, 0x6F, 0x6B, 0x68
BYTE = {"W": 0, "A": 1, "B": 2, "C": 3, "D": 4, "E": 5, "H": 6, "L": 7}
WORD = {"WA": 0, "BC": 1, "DE": 2, "HL": 3, "IX": 4, "IY": 5, "IZ": 6}

class Main(Code):
    def ld8(self, r, v): self.b(0x20 + BYTE[r], v)
    def ld16(self, r, v): self.b(0x30 + WORD[r]); self.n(v, 2)
    def ld32(self, r, v): self.b(0x40 + WORD[r]); self.n(v, 4)
    def store8(self, a, r): self.b(0xF2); self.n(a, 3); self.b(0x40 + BYTE[r])
    def store16(self, a, r): self.b(0xF2); self.n(a, 3); self.b(0x50 + WORD[r])
    def store32(self, a, r): self.b(0xF2); self.n(a, 3); self.b(0x60 + WORD[r])
    def put8(self, a, v): self.b(0xF2); self.n(a, 3); self.b(0x00, v)
    def put16(self, a, v): self.b(0xF2); self.n(a, 3); self.b(0x02); self.n(v, 2)
    def load8(self, r, a): self.b(0xC2); self.n(a, 3); self.b(0x20 + BYTE[r])
    def load16(self, r, a): self.b(0xD2); self.n(a, 3); self.b(0x20 + WORD[r])
    def same8(self, a, v): self.b(0xC2); self.n(a, 3); self.b(0x3F, v)
    def same16(self, a, v): self.b(0xD2); self.n(a, 3); self.b(0x3F); self.n(v, 2)
    def cp16(self, r, v): self.b(0xD8 + WORD[r], 0xCF); self.n(v, 2)
    def cp8(self, r, v): self.b(0xC8 + BYTE[r], 0xCF, v)
    def more8(self, a): self.b(0xC2); self.n(a, 3); self.b(0x61)
    def copy(self, to, start, words): # LDIRW
        self.ld32("DE", to); self.ld32("HL", start); self.ld16("BC", words); self.b(0x93, 0x11)
    def bank8(self, code, v): self.b(0xC7, code, 0x03, v)
    def bank16(self, code, v): self.b(0xD7, code, 0x03); self.n(v, 2)
    def bank32(self, code, v): self.b(0xE7, code, 0x03); self.n(v, 4)
    def bios(self, n): self.bank8(0x31, n); self.b(0xF9)
    def level(self, which, how): self.bank8(0x34, which); self.bank8(0x35, how); self.bios(4)

def header(start, colour, title):
    return b"COPYRIGHT BY SNK CORPORATION" + start.to_bytes(4, "little") + bytes([0, 0, 1, 0x10 if colour else 0]) + title.encode().ljust(12) + bytes(16)

def z80(): # sets the note, says that it has, and rings
    c = Code(0)
    c.b(0x21); c.n("notes", 2)              # ld hl,notes
    c.b(0x06, 6)                            # ld b,6
    c.name("each")
    c.b(0x7E, 0x23, 0x32, 0x01, 0x40)       # ld a,(hl) / inc hl / ld (4001),a: the left
    c.b(0x7E, 0x23, 0x32, 0x00, 0x40)       # and the right
    c.to(0x10, "each")                      # djnz each
    c.b(0x3E, 0x5A, 0x32, 0x00, 0x80)       # ld a,5A / ld (8000),a
    c.b(0x32, 0x00, 0xC0)                   # ld (C000),a
    c.name("on"); c.b(0x76); c.to(0x18, "on") # halt / jr on
    c.name("notes")
    c.b(0x8D, 0x9F, 0x06, 0x9F, 0x90, 0x9F, 0xBF, 0xBF, 0xDF, 0xDF, 0xFF, 0xFF) # 109, and only the first, on the left
    d = c.done()
    return d + bytes(len(d) & 1)

BOXES, SEEN = 0x9000 + 2 * 64, 0x5000       # what the interrupts have done: vertical blanks, timers, the Z80
def test(colour):
    c = Main(0x200040)
    box = lambda i: c.put16(BOXES + i * 4, 0x1F0)
    c.b(0x06, 7)                            # di
    for i in range(0, 8, 2): c.put16(SEEN + i, 0)
    c.ld32("DE", 0x9000); c.ld16("BC", 0x800); c.ld16("WA", 0x1FF)
    c.name("clear"); c.b(0xF5, 0xE9, 0x50); c.b(0xD9, 0x69, 0xD9, 0xCF, 0, 0); c.to(NE, "clear") # ld (xde+),wa / dec 1,bc / cp bc,0
    c.copy(0xBF00, "tiles", 32)
    if colour: c.copy(0x8280, "colours", 4); c.copy(0x83E0, "colours", 1)
    else:
        for i, v in enumerate((0, 2, 5, 7)): c.put8(0x8108 + i, v)
        c.put8(0x8118, 0x80)
    for n, at in (("blank", 5), ("sound", 6), ("timer", 7)): c.ld32("WA", n); c.store32(0x6FB8 + at * 4, "WA")
    c.put8(0x22, 10); c.put8(0x24, 0); c.put8(0x20, 0x81) # timer 0 counts ten lines
    c.level(2, 4); c.level(1, 4)
    c.b(0x06, 0)                            # ei
    # 0: sums
    c.ld16("WA", 1234); c.ld16("BC", 56); c.b(0xD9, 0x40)            # mul xwa,bc
    c.ld16("BC", 57); c.b(0xD9, 0x50)                                # div xwa,bc
    c.b(0xE8, 0xCF); c.n(20 << 16 | 1212, 4); c.to(NE, "n0"); box(0) # cp xwa,...
    c.name("n0")
    # 1: memory, a word at an odd place, and the letters that the BIOS gives
    c.put16(0x5101, 0xA55A); c.same8(0x5102, 0xA5); c.to(NE, "n1")
    c.bank8(0x30, 3); c.bios(5)                                      # font: colour 3 on 0
    c.same16(0xA000 + 0x2D * 16 + 6, 0xFFF0); c.to(NE, "n1"); box(1)
    c.name("n1")
    c.copy(0xBF00, "tiles", 32)
    # 2 and 3: interrupts, one a picture and one every ten lines
    c.name("one"); c.b(0x05); c.same8(SEEN, 2); c.to(LT, "one"); c.put8(SEEN + 2, 0)
    c.name("wait"); c.b(0x05); c.same8(SEEN, 5); c.to(LT, "wait"); box(2)
    c.load8("A", SEEN + 2); c.cp8("A", 44); c.to(LT, "n3"); c.cp8("A", 47); c.to(GT, "n3"); box(3) # three pictures of 152
    c.name("n3")
    # 4: the line it's on
    c.load8("C", 0x8009); c.name("next"); c.load8("A", 0x8009); c.b(0xCB, 0xF1); c.to(EQ, "next"); box(4) # cp a,c
    # 5: what the cartridge keeps: a number that goes up each time
    c.load16("IX", 0x210000); c.b(0xDC, 0x61)                        # inc 1,ix
    c.store16(0x5200, "IX")
    c.bank8(0x30, 0); c.bank8(0x35, 1); c.bios(8)                    # erase
    c.same16(0x210000, 0xFFFF); c.to(NE, "n5")
    c.bank8(0x30, 0); c.bank16(0x34, 1); c.bank32(0x3C, 0x5200); c.bank32(0x38, 0x10000); c.bios(6) # write
    c.load16("WA", 0x210000); c.b(0xDC, 0xF0); c.to(NE, "n5"); box(5) # cp wa,ix
    c.name("n5")
    # 6: the Z80
    c.put8(0xBC, 0); c.put8(0xB9, 0xAA); c.copy(0x7000, "z80", len(z80()) // 2)
    c.put8(0xB8, 0x55); c.put8(0xB9, 0x55)
    c.name("rung"); c.same8(SEEN + 4, 0); c.to(EQ, "rung"); c.same8(0xBC, 0x5A); c.to(NE, "n6"); box(6)
    c.name("n6")
    # The shades
    c.copy(0x9000 + 17 * 64, "shades", 20)
    # 7: the A button
    c.name("keys"); c.b(0x05); c.ld16("WA", 0x1F1); c.b(0xF2); c.n(0x6F82, 3); c.b(0xCC); c.to(EQ, "up"); c.ld16("WA", 0x1F0) # bit 4,(6F82)
    c.name("up"); c.store16(BOXES + 28, "WA"); c.to(ALWAYS, "keys")
    for n, at in (("blank", 0), ("timer", 2), ("sound", 4)): c.name(n); c.more8(SEEN + at); c.b(0x07) # reti
    c.name("tiles")
    for v in (0xFFFF, 0x5555, 0xAAAA, 0): [c.n(v, 2) for _ in range(8)]
    c.name("colours"); [c.n(v, 2) for v in (0xFFF, 0x4AF, 0xA24, 0x000)]
    c.name("shades"); [c.n(0x1F0 + (3 - i & 3), 2) for i in range(20)]
    c.name("z80"); c.d += z80()
    d = header(0x200040, colour, "KILOBYTE") + c.done()
    return d + b"\xFF" * (0x10000 - len(d))

if __name__ == "__main__":
    open("neogeopocket.ngp", "wb").write(test(False))
    open("neogeopocket.ngc", "wb").write(test(True))
