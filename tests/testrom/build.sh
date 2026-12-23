#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Needs clang and lld. Writes gpem-test.rom, a full 512 KB flash image.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
printf '.arm\n.globl _start\n_start: mov sp, #0x0C000000\n add sp, sp, #0x500000\n b main_\n' > $T/s.s
F="--target=armv4t-none-eabi -mcpu=arm920t -marm -mfloat-abi=soft"
clang $F -c $T/s.s -o $T/s.o
clang $F -O2 -ffreestanding -fno-builtin -Wno-parentheses -c test.c -o $T/t.o
ld.lld --image-base=0 -Ttext=0 --section-start=.rodata=0x8000 -e _start $T/s.o $T/t.o -o $T/x
llvm-objcopy -O binary --pad-to=0x80000 --gap-fill=0xFF $T/x gpem-test.rom
rm -r $T
ls -l gpem-test.rom
