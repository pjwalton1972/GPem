#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Needs clang and lld. Writes gpem-test.gxb, a GP32 program.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
cat > "$T/s.s" <<'S'
    .arm
    .globl _start
_start:
    b   1f
    .word _start, __end, __end, __end, __end, __end, 0x44450011, 0x44450011
1:  mov sp, #0x0C000000
    add sp, sp, #0x500000
    b   main_
S
F="--target=armv4t-none-eabi -mcpu=arm920t -marm -mfloat-abi=soft"
clang $F -c "$T/s.s" -o "$T/s.o"
clang $F -O2 -ffreestanding -fno-builtin -Wno-parentheses -c test.c -o "$T/t.o"
printf 'SECTIONS { . = 0x0C000000; .text : { *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); __end = .; } /DISCARD/ : { *(.ARM.*) *(.comment) *(.note*) } }' > "$T/l.ld"
ld.lld -T "$T/l.ld" -e _start "$T/s.o" "$T/t.o" -o "$T/x"
llvm-objcopy -O binary "$T/x" gpem-test.gxb
rm -r "$T"
ls -l gpem-test.gxb
