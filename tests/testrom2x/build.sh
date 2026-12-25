#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Needs clang and lld. Writes gpem-test.gpe and dual-test.gpe, GP2X programs.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
printf '.globl _start\n_start: mov r11, #0\n bl main\n mov r7, #1\n swi 0\n' > "$T/s.s"
F="--target=armv4t-none-linux-gnueabi -mcpu=arm920t -marm -mfloat-abi=soft"
clang $F -c "$T/s.s" -o "$T/s.o"
clang $F -O2 -ffreestanding -fno-builtin -Wall -Wextra -Wno-parentheses -Wno-unused-value -c test.c -o "$T/t.o"
ld.lld -static -e _start -Ttext=0x8094 "$T/s.o" "$T/t.o" -o gpem-test.gpe
llvm-strip gpem-test.gpe
clang $F -c second.s -o "$T/second.o"
clang $F -O2 -ffreestanding -fno-builtin -Wall -Wextra -Wno-parentheses -c dual.c -o "$T/d.o"
ld.lld -static -e _start -Ttext=0x8094 "$T/s.o" "$T/d.o" "$T/second.o" -o dual-test.gpe
llvm-strip dual-test.gpe
rm -r "$T"
ls -l *-test.gpe
