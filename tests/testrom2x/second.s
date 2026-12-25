@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ What the second processor runs in dual.c, copied to its address 0. It turns on memory
@ protection and caches, then waits for doorbells: 1 adds up numbers, 2 writes where it
@ isn't allowed to (which must be caught), 3 rings back.
.arch armv4t
.globl second, second_end
second:
    b reset
    b bad
    b bad
    b bad
    b abort
    b bad
    b irq
    b bad
bad: b bad
reset:
    mov r0, #0x3F               @ region 0: everything
    mcr p15, 0, r0, c6, c0, 0
    mcr p15, 0, r0, c6, c0, 1
    ldr r0, =0x00300017         @ region 1: 4 KB at 3 MB, which can only be read
    mcr p15, 0, r0, c6, c1, 0
    ldr r0, =0xBE00001F         @ region 2: the chips, 64 KB
    mcr p15, 0, r0, c6, c2, 0
    mov r0, #1
    mcr p15, 0, r0, c2, c0, 0
    mcr p15, 0, r0, c2, c0, 1
    mcr p15, 0, r0, c3, c0, 0
    mov r0, #0x3B               @ 3: all may write region 0 and 2; 2: region 1 is read-only for users
    mov r0, #0x33
    mcr p15, 0, r0, c5, c0, 0   @ region 1 gets no access at all
    mov r0, #3
    mcr p15, 0, r0, c5, c0, 1
    mrc p15, 0, r0, c1, c0, 0
    orr r0, r0, #0x1000
    orr r0, r0, #5
    mcr p15, 0, r0, c1, c0, 0
    msr cpsr_c, #0xD7           @ abort mode's stack
    ldr sp, =0x00090000
    msr cpsr_c, #0xD2           @ interrupt mode's stack
    ldr sp, =0x00080000
    msr cpsr_c, #0xD3
    ldr sp, =0x00070000
    msr cpsr_c, #0x53           @ interrupts on
sleep:
    mov r0, #0
    mcr p15, 0, r0, c7, c0, 4
    b sleep
abort:
    push {r0, r1}
    mov r1, #0x00100000
    ldr r0, =0xAB0B7ED
    str r0, [r1, #0x20]
    pop {r0, r1}
    subs pc, lr, #4             @ carry on after it
irq:
    sub lr, lr, #4
    push {r0-r5, lr}
    ldr r4, =0xBE003B00
    ldrh r5, [r4, #0x46]        @ which doorbells?
    strh r5, [r4, #0x46]        @ answered
    mov r1, #0x00100000         @ shared with the main processor
    tst r5, #1
    beq 1f
    ldr r2, [r1]                @ add up 1 to n
    mov r3, #0
0:  add r3, r3, r2
    subs r2, r2, #1
    bne 0b
    str r3, [r1, #4]
1:  tst r5, #2
    beq 1f
    mov r2, #0x00300000
    str r2, [r2]
1:  tst r5, #4
    beq 1f
    mov r2, #0x55
    strh r2, [r4, #0x06]        @ the main processor's doorbell 3
1:  ldr r2, [r1, #8]            @ how many times
    add r2, r2, #1
    str r2, [r1, #8]
    ldr r4, =0xBE004500
    mvn r0, #0
    str r0, [r4]
    str r0, [r4, #0x10]
    ldm sp!, {r0-r5, pc}^
.ltorg
second_end:
