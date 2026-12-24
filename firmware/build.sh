#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the firmware with clang and lld, and writes it as core/firmware_image.inc for GPem to
# include, plus gpem-firmware.rom, a full 512 KB flash image.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
F="--target=armv4t-none-eabi -mcpu=arm920t -marm -mfloat-abi=soft"
clang $F -c start.S -o "$T/start.o"
for f in system card menu; do
    clang $F -Os -std=c11 -ffreestanding -fno-builtin -Wall -Wextra -Wno-parentheses -Wno-shift-op-parentheses -Wno-bitwise-op-parentheses -c $f.c -o "$T/$f.o"
done
ld.lld -T link.ld "$T"/*.o -o "$T/fw.elf"
llvm-objcopy -O binary -j .text "$T/fw.elf" "$T/code.bin"
llvm-objcopy -O binary -j .data "$T/fw.elf" "$T/data.bin"
cat "$T/code.bin" "$T/data.bin" > "$T/fw.bin"
python3 - "$T/fw.bin" <<'PY'
import sys
d = open(sys.argv[1], "rb").read()
open("gpem-firmware.rom", "wb").write(d + b"\xff" * (0x80000 - len(d)))
with open("../core/firmware_image.inc", "w") as f:
    f.write("// Made by firmware/build.sh from the source beside it: don't edit.\n")
    for i in range(0, len(d), 24): f.write(",".join(str(b) for b in d[i:i + 24]) + ",\n")
print(len(d), "bytes")
PY
[ -z "$KEEP" ] || cp "$T/fw.elf" "$KEEP"
rm -r "$T"
