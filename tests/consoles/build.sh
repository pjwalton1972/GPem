#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Needs cc65, SDCC, NASM and GNU's binutils for the 68000 and ARM.
set -e
cd "$(dirname "$0")"
for t in supervision:sv gamate:gam nes:nes pcengine:pce atari2600:a26 snes:sfc; do
  n=${t%:*}
  ca65 $n.s -o /tmp/$n.o && ld65 -C $n.cfg /tmp/$n.o -o $n.${t#*:}
done
python3 - <<'PY'
d = bytearray(open("snes.sfc", "rb").read())
d[0x7FDC:0x7FE0] = bytes([255, 255, 0, 0])
n = sum(d) & 0xFFFF
d[0x7FDC:0x7FE0] = (n ^ 0xFFFF).to_bytes(2, "little") + n.to_bytes(2, "little")
open("snes.sfc", "wb").write(d)
PY
# and SDCC's assembler
sdasgb -o /tmp/megaduck.rel megaduck.s && sdldgb -n -i /tmp/megaduck.ihx /tmp/megaduck.rel && python3 - <<'PY'
d = bytearray(b"\xff" * 0x10000)
for l in open("/tmp/megaduck.ihx"):
    n, a = int(l[1:3], 16), int(l[3:7], 16)
    if l[7:9] == "00": d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
for i in range(1, 4): d[i * 0x4000] = 0xA0 + i
open("megaduck.duck", "wb").write(d)
PY
for c in 0 1; do
  (echo "COLOUR = $c"; cat gameboy.s) > /tmp/gameboy.s
  sdasgb -o /tmp/gameboy.rel /tmp/gameboy.s && sdldgb -n -i /tmp/gameboy.ihx /tmp/gameboy.rel && python3 - $c <<'PY'
import sys
c = int(sys.argv[1])
d = bytearray(b"\xff" * 0x10000)
for l in open("/tmp/gameboy.ihx"):
    n, a = int(l[1:3], 16), int(l[3:7], 16)
    if l[7:9] == "00": d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
for i in range(1, 4): d[i * 0x4000] = 0xA0 + i
d[0x104:0x134] = bytes(48) # where the maker's name would be, which isn't ours to copy
d[0x13A:0x14D] = bytes([0] * 9 + [0xC0 * c, 0, 0, 0, 0x1B, 1, 3, 1, 0x33, 0])
d[0x14D] = -sum(d[0x134:0x14D]) - 25 & 255
d[0x14E:0x150] = (sum(d) - d[0x14E] - d[0x14F] & 0xFFFF).to_bytes(2, "big")
open("gameboy.gbc" if c else "gameboy.gb", "wb").write(d)
PY
done
for g in 0 1; do
  (echo "GEAR = $g"; cat sega.s) > /tmp/sega.s
  sdasz80 -o /tmp/sega.rel /tmp/sega.s && sdldz80 -n -i /tmp/sega.ihx /tmp/sega.rel && python3 - $g <<'PY'
import sys
g = int(sys.argv[1])
d = bytearray(b"\xff" * 0x10000)
for l in open("/tmp/sega.ihx"):
    n, a = int(l[1:3], 16), int(l[3:7], 16)
    if l[7:9] == "00": d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
for i in range(1, 4): d[i * 0x4000 + 0x3FEF] = 0xA0 + i
s = sum(d[:0x7FF0]) + sum(d[0x8000:]) & 0xFFFF
d[0x7FF0:0x8000] = b"TMR SEGA\0\0" + s.to_bytes(2, "little") + bytes([0, 0, 0, 0x7E if g else 0x4E])
open("sega.gg" if g else "sega.sms", "wb").write(d)
PY
done
for m in 0 1; do
  (echo "MODULE = $m"; cat coleco.s) > /tmp/coleco.s
  sdasz80 -o /tmp/coleco.rel /tmp/coleco.s && sdldz80 -n -i /tmp/coleco.ihx /tmp/coleco.rel && python3 - $m <<'PY'
import sys
d = bytearray(b"\xff" * 0x4000)
for l in open("/tmp/coleco.ihx"):
    n, a = int(l[1:3], 16), int(l[3:7], 16) - 0x8000
    if l[7:9] == "00": d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
open("supergame.col" if sys.argv[1] == "1" else "coleco.col", "wb").write(d)
PY
done
sdasz80 -o /tmp/sg1000.rel sg1000.s && sdldz80 -n -i /tmp/sg1000.ihx /tmp/sg1000.rel && python3 - <<'PY'
d = bytearray(b"\xff" * 0x4000)
for l in open("/tmp/sg1000.ihx"):
    n, a = int(l[1:3], 16), int(l[3:7], 16)
    if l[7:9] == "00": d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
open("sg1000.sg", "wb").write(d)
PY
# and cc65's C, for the Lynx
cl65 -t lynx -O -o lynx.lnx lynx.c && rm -f lynx.o
# and NASM, for the WonderSwans
nasm -o wonderswan.ws wonderswan.asm && nasm -DCOLOUR -o wonderswan.wsc wonderswan.asm && python3 - <<'PY'
for n in ("wonderswan.ws", "wonderswan.wsc"):
    d = bytearray(open(n, "rb").read())
    d[-2:] = (sum(d[:-2]) & 0xFFFF).to_bytes(2, "little")
    open(n, "wb").write(d)
PY
m68k-linux-gnu-as -m68000 -o /tmp/megadrive.o megadrive.s && m68k-linux-gnu-ld -Ttext 0 -e 0 --oformat binary -o megadrive.md /tmp/megadrive.o
arm-linux-gnueabi-as -mcpu=arm7tdmi -o /tmp/advance.o advance.s && arm-linux-gnueabi-ld -Ttext 0x08000000 -e 0x08000000 -o /tmp/advance.elf /tmp/advance.o && arm-linux-gnueabi-objcopy -O binary -j .text /tmp/advance.elf /tmp/advance.gba && python3 - <<'PY'
d = bytearray(open("/tmp/advance.gba", "rb").read())
d[0xBD] = -(0x19 + sum(d[0xA0:0xBD])) & 255
open("advance.gba", "wb").write(d + bytes(-len(d) % 4096))
PY
# The Neo Geo Pockets' and Pokemon Mini's and Game.com's have their own
python3 neogeopocket.py
python3 pokemonmini.py
python3 gamecom.py
rm -rf __pycache__
