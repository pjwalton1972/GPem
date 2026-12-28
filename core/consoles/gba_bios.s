@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ The part of our Game Boy Advance BIOS that has to be the processor's own: passing on interrupts, and waiting for them.
@ The rest of its calls are carried out in gba.cpp.  arm-linux-gnueabi-as gba_bios.s -o b.o && arm-linux-gnueabi-objcopy -O binary b.o b.bin
        .arm
        b       .
        b       .
        b       wait
        b       .
        b       .
        b       .
        b       irq
        b       .
@ The game's own handler, whose address it has left at the end of memory
irq:    push    {r0-r3, r12, lr}
        mov     r0, #0x04000000
        adr     lr, 1f
        ldr     pc, [r0, #-4]
1:      pop     {r0-r3, r12, lr}
        subs    pc, lr, #4
@ r0: whether what's already happened doesn't count, r1: which interrupts.  The game's handler notes those that it's had
wait:   push    {r2-r4, lr}
        mrs     r4, spsr
        mov     r3, #0x04000000
        mov     r2, #1
        strb    r2, [r3, #0x208]
        cmp     r0, #0
        bne     3f
2:      bl      had
        bne     5f
        b       4f
3:      bl      had             @ which forgets them
4:      mov     r2, #0
        strb    r2, [r3, #0x301]
        msr     cpsr_c, #0x13   @ and here it comes
        nop
        nop
        msr     cpsr_c, #0x93
        b       2b
5:      msr     spsr_cf, r4
        pop     {r2-r4, lr}
        movs    pc, lr
had:    ldrh    r2, [r3, #-8]
        ands    r12, r2, r1
        eor     r2, r2, r12
        strh    r2, [r3, #-8]
        bx      lr
