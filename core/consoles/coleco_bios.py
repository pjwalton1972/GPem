#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes coleco_bios.inc from coleco_bios.s, with SDCC's assembler, and the letters in ngpfont.h, which are Daniel Hepper's
# font8x8, in the public domain.
import os, re, subprocess, tempfile
here = os.path.dirname(os.path.abspath(__file__))
with tempfile.TemporaryDirectory() as t:
    subprocess.run(["sdasz80", "-o", t + "/b.rel", here + "/coleco_bios.s"], check=True)
    subprocess.run(["sdldz80", "-n", "-i", t + "/b.ihx", t + "/b.rel"], check=True, stdout=subprocess.DEVNULL)
    d, used = bytearray(b"\xff" * 0x2000), set()
    for l in open(t + "/b.ihx"):
        n, a = int(l[1:3], 16), int(l[3:7], 16)
        if l[7:9] == "00":
            assert not used & set(range(a, a + n)), hex(a)
            used |= set(range(a, a + n))
            d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
font = bytes(int(x, 16) for x in re.findall(r"0x([0-9A-F]{2}),", open(here + "/ngpfont.h").read()))
letters = bytes(24) + font[0x20 * 8:0x7D * 8]
assert len(font) == 0x800 and len(letters) == 0x300 and not used & set(range(0x1500, 0x1800))
d[0x1500:0x1800] = letters
assert d[0x1F61:0x1F64] != b"\xff\xff\xff" and max(used) == 0x1FFF
with open(here + "/coleco_bios.inc", "w") as f:
    f.write("// Made from coleco_bios.s by coleco_bios.py: all 8 KB\nstatic const u8 COLECO_BIOS[0x2000] = {\n")
    for i in range(0, len(d), 16): f.write("    " + ", ".join("0x%02X" % b for b in d[i:i + 16]) + ",\n")
    f.write("};\n")
print("last byte of code", hex(max(a for a in used if a < 0x1F00)))
