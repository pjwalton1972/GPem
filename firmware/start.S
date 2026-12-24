@ SPDX-License-Identifier: GPL-3.0-or-later
@ Copyright (C) 2026 Pete Walton
@ GPem firmware: exception vectors, mode stacks, call and interrupt entry.
    .syntax unified
    .arch armv4t
    .arm
    .section .vectors, "ax"
    .global _start
_start:
    b       reset
    b       crash_undefined
    b       swi_entry
    b       crash_prefetch
    b       crash_data
    b       .
    b       irq_entry
    b       fiq_entry
    .ascii  "GPem firmware 1 "

    .text
reset:
    msr     cpsr_c, #0xD3
    mov     r0, #0x70                   @ MMU, caches off
    mcr     p15, 0, r0, c1, c0, 0
    mov     r0, #0
    mcr     p15, 0, r0, c7, c7, 0
    mcr     p15, 0, r0, c8, c7, 0
    ldr     r1, =stacks
    ldmia   r1!, {r2-r6}
    msr     cpsr_c, #0xD1
    mov     sp, r2
    msr     cpsr_c, #0xD2
    mov     sp, r3
    msr     cpsr_c, #0xD7
    mov     sp, r4
    msr     cpsr_c, #0xDB
    mov     sp, r5
    msr     cpsr_c, #0xD3
    mov     sp, r6
    ldr     r0, =__data_start
    ldr     r1, =__data_end
    ldr     r2, =__data_from
1:  cmp     r0, r1
    ldrlo   r3, [r2], #4
    strlo   r3, [r0], #4
    blo     1b
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:  cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b
    bl      firmware_main
    b       reset
stacks: .word 0x0C7AD400, 0x0C7AE800, 0x0C7ACC00, 0x0C7AC800, 0x0C7AFF00
    .ltorg

@ Software interrupts: every register but the results is preserved.
swi_entry:
    stmfd   sp!, {r0-r12, lr}
    mrs     r2, spsr
    stmfd   sp!, {r2, r3}
    tst     r2, #0x20
    ldrhne  r1, [lr, #-2]
    andne   r1, r1, #0xFF
    ldreq   r1, [lr, #-4]
    biceq   r1, r1, #0xFF000000
    add     r0, sp, #8
    bl      system_call
    ldmfd   sp!, {r2, r3}
    msr     spsr_cxsf, r2
    ldmfd   sp!, {r0-r12, lr}
    movs    pc, lr

@ Interrupts: acknowledge, then enter the program's handler exactly as the CPU would have.
irq_entry:
    sub     sp, sp, #4
    stmfd   sp!, {r0-r3}
    mov     r0, #0x14000000
    orr     r0, r0, #0x00400000
    ldr     r1, [r0, #0x14]             @ INTOFFSET
    mov     r2, #1
    mov     r2, r2, lsl r1
    str     r2, [r0]                    @ SRCPND
    str     r2, [r0, #0x10]             @ INTPND
    ldr     r3, =irq_handlers
    ldr     r3, [r3, r1, lsl #2]
    cmp     r1, #10
    beq     tick
    cmp     r3, #0
    beq     1f
    str     r3, [sp, #16]
    ldmfd   sp!, {r0-r3, pc}
1:
leave:
    ldmfd   sp!, {r0-r3}
    add     sp, sp, #4
fiq_entry:
    subs    pc, lr, #4

@ Timer 0 is the firmware's own: it counts milliseconds, and calls the program's
@ handler as an ordinary function.
tick:
    stmfd   sp!, {r12, lr}
    ldr     r1, =0x0C7B0398
    ldr     r0, [r1]
    add     r0, r0, #1
    str     r0, [r1]
    cmp     r3, #0
    movne   lr, pc
    bxne    r3
    ldmfd   sp!, {r12, lr}
    b       leave

crash_undefined:
    mov     r0, #0
    sub     r1, lr, #4
    b       1f
crash_prefetch:
    mov     r0, #1
    sub     r1, lr, #4
    b       1f
crash_data:
    mov     r0, #2
    sub     r1, lr, #8
1:  msr     cpsr_c, #0xD3
    ldr     sp, =0x0C7AFF00
    bl      crashed
    b       reset

    .global reboot
reboot:
    mov     pc, #0

    .global set_mmu
set_mmu:                                @ r0 translation table
    mcr     p15, 0, r0, c2, c0, 0
    mvn     r1, #0
    mcr     p15, 0, r1, c3, c0, 0       @ all domains open
    mov     r1, #0
    mcr     p15, 0, r1, c7, c7, 0
    mcr     p15, 0, r1, c8, c7, 0
    ldr     r1, =0xC000107D
    mcr     p15, 0, r1, c1, c0, 0
    mov     r0, r0
    mov     r0, r0
    bx      lr

    .global flush_caches
flush_caches:                           @ write back the data cache, then empty both
    mov     r1, #0
1:  mov     r0, #0
2:  orr     r2, r1, r0
    mcr     p15, 0, r2, c7, c14, 2
    add     r0, r0, #0x20
    cmp     r0, #0x100
    bne     2b
    add     r1, r1, #0x04000000
    cmp     r1, #0
    bne     1b
    mcr     p15, 0, r1, c7, c10, 4
    mcr     p15, 0, r1, c7, c5, 0
    bx      lr

@ start_program(entry, code to run before): everything at rest, then jump. A program that
@ returns comes back to the firmware.
    .global start_program
start_program:
    ldr     sp, =0x0C7AFF00
    msr     cpsr_c, #0xD3
    mov     r12, r0
    mov     r1, r0
    mov     r2, #0
    mov     r3, #0
    ldr     lr, =program_returned
    bx      r12
    .global program_returned
program_returned:
    bl      restart
    b       .

@ Pin functions that programs use to drive the memory card (GET_BASE 3).
    .global card_pins
card_pins:
    .word   pin_write, pin_read, pin_ready, pin_in, pin_out, pin_ale1, pin_ale0
    .word   pin_cle1, pin_cle0, pin_on, pin_off, pin_none, pin_none

    .macro  gpio r
    mov     \r, #0x15000000
    orr     \r, \r, #0x00600000
    .endm
    .macro  pin name, port, op, mask
\name:
    gpio    r1
    ldr     r0, [r1, #\port]
    \op     r0, r0, #\mask
    str     r0, [r1, #\port]
    bx      lr
    .endm
pin_write:
    stmfd   sp!, {r2, r3}
    gpio    r1
    ldr     r2, [r1, #0x0C]
    bic     r2, r2, #0xFF
    and     r3, r0, #0xFF
    orr     r2, r2, r3
    str     r2, [r1, #0x0C]
    ldr     r2, [r1, #0x30]
    bic     r2, r2, #0x08
    str     r2, [r1, #0x30]
    orr     r2, r2, #0x08
    str     r2, [r1, #0x30]
    ldmfd   sp!, {r2, r3}
    bx      lr
pin_read:
    stmfd   sp!, {r2}
    gpio    r1
    ldr     r2, [r1, #0x24]
    bic     r2, r2, #0x100
    str     r2, [r1, #0x24]
    ldr     r0, [r1, #0x0C]
    and     r0, r0, #0xFF
    orr     r2, r2, #0x100
    str     r2, [r1, #0x24]
    ldmfd   sp!, {r2}
    bx      lr
pin_ready:
    gpio    r1
1:  ldr     r0, [r1, #0x24]
    tst     r0, #0x200
    beq     1b
    bx      lr
pin_in:
    gpio    r1
    ldr     r0, [r1, #0x08]
    mov     r0, r0, lsr #16
    mov     r0, r0, lsl #16
    str     r0, [r1, #0x08]
    bx      lr
pin_out:
    gpio    r1
    ldr     r0, =0x5555
    str     r0, [r1, #0x08]
    bx      lr
    pin     pin_ale1, 0x30, orr, 0x10
    pin     pin_ale0, 0x30, bic, 0x10
    pin     pin_cle1, 0x30, orr, 0x20
    pin     pin_cle0, 0x30, bic, 0x20
    pin     pin_on,   0x24, bic, 0x80
    pin     pin_off,  0x24, orr, 0x80
pin_none:
    bx      lr
    .ltorg

@ flip(surface): shows a drawing surface from the next frame. Programs call it at the address
@ GET_BASE 0 gives, so it is copied there; it must not depend on where it is.
    .global flip_code, flip_code_end
flip_code:
    stmfd   sp!, {r1-r4, lr}
    mov     r1, #0x14000000
    orr     r1, r1, #0x00A00000
    ldmia   r0, {r2, r3}                @ buffer, bits a pixel
1:  ldr     r0, [r1]                    @ wait for the bottom of the picture
    movs    r0, r0, lsr #18
    bne     1b
    mov     r0, r2, lsr #22             @ bank and offset, in halfwords
    mov     r0, r0, lsl #21
    mov     r4, r2, lsl #10
    orr     r0, r0, r4, lsr #11
    str     r0, [r1, #0x14]
    mov     r4, #9600                   @ and the end: 320 x 240 / 8 bytes for each bit
    mla     r3, r4, r3, r2
    mov     r3, r3, lsl #10
    mov     r3, r3, lsr #11
    str     r3, [r1, #0x18]
    ldmfd   sp!, {r1-r4, lr}
    bx      lr
flip_code_end:

@ The compiler's helpers.
    .global __aeabi_uidiv, __aeabi_uidivmod, __aeabi_idiv
__aeabi_uidiv:
__aeabi_uidivmod:                       @ r0 = r0 / r1, r1 = remainder
    mov     r2, r1
    mov     r3, #0
    cmp     r2, #0
    bxeq    lr
    mov     r12, #1
1:  cmp     r2, #0x80000000
    cmplo   r2, r0
    movlo   r2, r2, lsl #1
    movlo   r12, r12, lsl #1
    blo     1b
2:  cmp     r0, r2
    subhs   r0, r0, r2
    orrhs   r3, r3, r12
    mov     r2, r2, lsr #1
    movs    r12, r12, lsr #1
    bne     2b
    mov     r1, r0
    mov     r0, r3
    bx      lr
__aeabi_idiv:
    stmfd   sp!, {r4, lr}
    eor     r4, r0, r1
    cmp     r0, #0
    rsblt   r0, r0, #0
    cmp     r1, #0
    rsblt   r1, r1, #0
    bl      __aeabi_uidiv
    cmp     r4, #0
    rsblt   r0, r0, #0
    ldmfd   sp!, {r4, lr}
    bx      lr
