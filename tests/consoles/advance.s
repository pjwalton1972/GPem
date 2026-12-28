@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ Checks the Game Boy Advance, and the calls of its BIOS: a black box for each thing that works, four colours, and a note
@ on the left.  The eighth box is for the A button.  Built by build.sh, with GNU's binutils.
        .arm
        .text
        b       start
        .space  0xA0 - 4                @ where the maker's name would be, which isn't ours to copy
        .ascii  "KILOBYTETEST"
        .ascii  "AKBE00"
        .byte   0x96, 0, 0
        .space  9
        .byte   0, 0, 0                 @ build.sh puts the check here
        .space  0xC0 - 0xBF
        .align  2
        .ascii  "SRAM_V113"
        .align  2
irq:    mov     r0, #0x04000000
        add     r0, r0, #0x200
        ldrh    r1, [r0, #2]
        strh    r1, [r0, #2]
        ldr     r2, =0x03007FF8
        ldrh    r3, [r2]
        orr     r3, r3, r1
        strh    r3, [r2]
        ldr     r2, =0x03000000
        ldr     r3, [r2]
        add     r3, r3, #1
        str     r3, [r2]
        bx      lr

start:  mov     r11, #0x04000000
        ldr     r0, =0x0403             @ a bitmap, all white
        strh    r0, [r11]
        ldr     r0, =white
        mov     r1, #0x06000000
        ldr     r2, =0x01000000 + 240 * 160 / 2
        swi     0x0C0000
        mov     r10, #0                 @ which box
        @ 0: its memory's seen again and again
        mov     r0, #0x02000000
        ldr     r1, =0x12345678
        str     r1, [r0, #0x10]
        add     r2, r0, #0x00FC0000
        ldr     r3, [r2, #0x10]
        cmp     r1, r3
        bleq    box
        add     r10, r10, #1
        @ 1: dividing, and square roots
        ldr     r0, =-1234567
        mov     r1, #1000
        swi     0x060000
        ldr     r4, =-1234
        cmp     r0, r4
        ldreq   r4, =-567
        cmpeq   r1, r4
        ldreq   r4, =1234
        cmpeq   r3, r4
        bne     1f
        ldr     r0, =1000000
        swi     0x080000
        cmp     r0, #1000
        bleq    box
1:      add     r10, r10, #1
        @ 2: something made smaller by looking back
        ldr     r0, =squashed
        mov     r1, #0x02000000
        swi     0x110000
        mov     r1, #0x02000000
        ldr     r0, [r1]
        ldr     r2, =0x43424143
        cmp     r0, r2
        ldreq   r0, [r1, #8]
        ldreq   r2, =0x42414342
        cmpeq   r0, r2
        bleq    box
        add     r10, r10, #1
        @ 3: waiting for the screen, three times
        ldr     r0, =irq
        ldr     r1, =0x03007FFC
        str     r0, [r1]
        mov     r0, #8
        strh    r0, [r11, #4]
        add     r2, r11, #0x200
        mov     r0, #1
        strh    r0, [r2]
        strh    r0, [r2, #8]
        ldr     r4, =0x03000000
        mov     r5, #0
        str     r5, [r4]
        swi     0x050000
        swi     0x050000
        swi     0x050000
        ldr     r0, [r4]
        cmp     r0, #3
        bleq    box
        add     r10, r10, #1
        @ 4: memory copied by itself, backwards
        ldr     r0, =abcd
        ldmia   r0, {r2-r5}
        mov     r1, #0x02000000
        add     r0, r1, #0x200
        stmia   r0, {r2-r5}
        add     r0, r0, #12
        str     r0, [r11, #0xD4]
        add     r1, r1, #0x100
        str     r1, [r11, #0xD8]
        ldr     r2, =0x84800004
        str     r2, [r11, #0xDC]
        ldmia   r1, {r2-r5}
        ldr     r0, =abcd
        ldmia   r0, {r6-r9}
        cmp     r2, r9
        cmpeq   r3, r8
        cmpeq   r4, r7
        cmpeq   r5, r6
        bleq    box
        add     r10, r10, #1
        @ 5: one timer that counts another's rounds
        add     r2, r11, #0x100
        ldr     r0, =0x00800000 + 0x10000 - 256
        ldr     r1, =0x00840000
        str     r1, [r2, #4]
        str     r0, [r2]
        ldr     r3, =2560
1:      subs    r3, r3, #1
        bne     1b
        ldrh    r0, [r2, #4]
        cmp     r0, #20
        blhi    box
        add     r10, r10, #1
        @ 6: the short instructions, there and back
        adr     r0, short + 1
        mov     lr, pc
        bx      r0
        cmp     r0, #42
        bleq    box
        add     r10, r10, #1
        @ What's kept goes up by one each time
        mov     r0, #0x0E000000
        ldrb    r1, [r0]
        ldrb    r2, [r0, #1]
        orr     r1, r1, r2, lsl #8
        add     r1, r1, #1
        strb    r1, [r0]
        mov     r1, r1, lsr #8
        strb    r1, [r0, #1]
        @ Four colours
        ldr     r0, =0x06000000 + 136 * 480
        mov     r1, #12
2:      mov     r2, #0
3:      and     r3, r2, #96
        ldr     r4, =colours
        mov     r3, r3, lsr #4
        ldrh    r3, [r4, r3]
        strh    r3, [r0], #2
        add     r2, r2, #1
        cmp     r2, #240
        bne     3b
        subs    r1, r1, #1
        bne     2b
        @ and a note
        mov     r0, #0x80
        strh    r0, [r11, #0x84]
        ldr     r0, =0x2077
        strh    r0, [r11, #0x80]
        mov     r0, #2
        strh    r0, [r11, #0x82]
        ldr     r0, =0xF080
        strh    r0, [r11, #0x68]
        ldr     r0, =0x8000 + 2048 - 149
        strh    r0, [r11, #0x6C]
4:      swi     0x050000                @ 7: the button
        ldr     r0, =0x04000130
        ldrh    r0, [r0]
        tst     r0, #1
        ldrne   r1, =0x7FFF
        moveq   r1, #0
        bl      paint
        b       4b

box:    mov     r1, #0
paint:  mov     r3, #0x06000000         @ number r10, in r1
        add     r3, r3, #16 * 480
        add     r3, r3, r10, lsl #5
        mov     r2, #12
1:      mov     r0, #12
2:      strh    r1, [r3], #2
        subs    r0, r0, #1
        bne     2b
        add     r3, r3, #480 - 24
        subs    r2, r2, #1
        bne     1b
        bx      lr
        .thumb
short:  push    {r4, lr}
        mov     r0, #6
        mov     r4, #7
        mul     r0, r4
        pop     {r4}
        pop     {r1}
        bx      r1
        .arm
        .align  2
white:  .word   0x7FFF7FFF
abcd:   .word   1, 2, 3, 4
squashed: .word 0x00000C10              @ twelve bytes: CABC, and again
        .byte   0x08, 'C', 'A', 'B', 'C', 0x50, 0x02, 0, 0, 0, 0, 0
colours: .hword 0x001F, 0x03E0, 0x7C00, 0x4210
        .pool
