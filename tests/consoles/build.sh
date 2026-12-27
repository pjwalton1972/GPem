#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Needs cc65, SDCC and NASM.
set -e
cd "$(dirname "$0")"
for t in supervision:sv gamate:gam; do
  n=${t%:*}
  ca65 $n.s -o /tmp/$n.o && ld65 -C $n.cfg /tmp/$n.o -o $n.${t#*:}
done
# and SDCC's assembler
sdasgb -o /tmp/megaduck.rel megaduck.s && sdldgb -n -i /tmp/megaduck.ihx /tmp/megaduck.rel && python3 - <<'PY'
d = bytearray(b"\xff" * 0x10000)
for l in open("/tmp/megaduck.ihx"):
    n, a = int(l[1:3], 16), int(l[3:7], 16)
    if l[7:9] == "00": d[a:a + n] = bytes.fromhex(l[9:9 + 2 * n])
for i in range(1, 4): d[i * 0x4000] = 0xA0 + i
open("megaduck.duck", "wb").write(d)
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
# The Neo Geo Pockets' and Pokemon Mini's and Game.com's have their own
python3 neogeopocket.py
python3 pokemonmini.py
python3 gamecom.py
rm -rf __pycache__
