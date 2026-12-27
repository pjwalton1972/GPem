; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the Master System, or the Game Gear if GEAR is 1: a black box for each thing that works, four
; shades, and a note (on the left, if there's a left).  The eighth box is for button 2.
        .area CODE (ABS)
SPARE   = 0xC100        ; counts frames
LINES   = 0xC101        ; and lines' interrupts
WHERE   = 0x3800 + GEAR * (3 * 64 + 6 * 2)

        .org 0
        di
        im 1
        ld sp, #0xDFF0
        jp start

        .org 0x38       ; every interrupt
        push af
        in a, (0xBF)
        rla
        jr nc, line
        ld a, (SPARE)
        inc a
        ld (SPARE), a
        pop af
        ei
        ret
line:   ld a, (LINES)
        inc a
        ld (LINES), a
        in a, (0x7E)
        ld (LINES + 1), a
        pop af
        ei
        ret

        .org 0x66
        retn

        .org 0x100
start:  xor a
        ld (SPARE), a
        ld (LINES), a
        ; the picture
        ld hl, #registers
        ld bc, #22 * 256 + 0xBF
        otir
        ld hl, #0x4000
        call at
        ld de, #0x4000
1$:     xor a
        out (0xBE), a
        dec de
        ld a, d
        or e
        jr nz, 1$
        ld hl, #0x4020  ; tiles 1 to 3, each all of one colour
        call at
        ld c, #1
2$:     ld b, #8
3$:     ld a, c
        and #1
        neg
        out (0xBE), a
        ld a, c
        rrca
        and #1
        neg
        out (0xBE), a
        xor a
        out (0xBE), a
        push af
        pop af
        out (0xBE), a
        djnz 3$
        inc c
        ld a, c
        cp #4
        jr nz, 2$
        ld hl, #0xC000
        call at
        ld hl, #colours
        ld bc, #8 * 256 + 0xBE
        otir
        ld hl, #0x7F00 ; no sprites
        call at
        ld a, #0xD0
        out (0xBE), a
        ; four shades, on the 18th row
        ld hl, #0x4000 + WHERE + 17 * 64
        call at
        ld b, #0
4$:     ld a, b
        and #3
        out (0xBE), a
        push af
        pop af
        xor a
        out (0xBE), a
        inc b
        ld a, b
        cp #20
        jr nz, 4$
        ; the note
        ld hl, #sound
        ld bc, #6 * 256 + 0x7F
        otir
.if GEAR
        ld a, #0x10
        out (6), a
.endif
        ld e, #0
        ; 0: a bank in the second slot
        ld a, #3
        ld (0xFFFE), a
        ld a, (0x7FEF)
        cp #0xA3
        call z, box
        inc e
        ; 1: and the third
        ld a, #2
        ld (0xFFFF), a
        ld a, (0xBFEF)
        cp #0xA2
        call z, box
        inc e
        ; 2: memory in the cartridge there, and a count of how often it's been on
        ld a, #8
        ld (0xFFFC), a
        ld hl, (0x8000)
        inc hl
        ld (0x8000), hl
        ld bc, #0x55AA
        ld (0x9FFE), bc
        ld hl, (0x9FFE)
        xor a
        ld (0xFFFC), a
        sbc hl, bc
        call z, box
        inc e
        ; 3: the picture's memory reads back
        ld hl, #0x5234
        call at
        ld a, #0x3C
        out (0xBE), a
        ld a, #0xC3
        out (0xBE), a
        ld hl, #0x1234
        call at
        in a, (0xBE)
        ld b, a
        nop
        in a, (0xBE)
        cp #0xC3
        jr nz, 5$
        ld a, b
        cp #0x3C
        call z, box
5$:     inc e
        ; 4: a frame's interrupt
        ei
        ld hl, #SPARE
        halt
        ld a, (hl)
        or a
        call nz, box
        inc e
        ; 5: a line's, on the right one
        ld hl, #0x8A60
        call at
        ld hl, #0x8014
        call at
6$:     halt
        ld a, (LINES)
        or a
        jr z, 6$
        ld hl, #0x8004
        call at
        ld a, (LINES + 1)
        cp #0x60
        call z, box
        inc e
        ; 6: it's one from outside Japan
.if GEAR
        in a, (0)
        and #0x40
        call nz, box
.else
        ld a, #0xF5
        out (0x3F), a
        in a, (0xDD)
        and #0xC0
        cp #0xC0
        jr nz, 7$
        ld a, #0x55
        out (0x3F), a
        in a, (0xDD)
        and #0xC0
        call z, box
7$:     ld a, #0xFF
        out (0x3F), a
.endif
        inc e
        ; 7: button 2, while it's held
8$:     halt
        in a, (0xDC)
        and #0x20
        ld c, #0
        jr nz, 9$
        inc c
9$:     call boxc
        in a, (0xDD)    ; and the second player's, in the ninth
        and #8
        ld c, #0
        jr nz, 10$
        inc c
10$:    inc e
        call boxc
        dec e
        jr 8$

at:     ld a, l         ; where to in the picture, or a register
        out (0xBF), a
        ld a, h
        out (0xBF), a
        ret
box:    ld c, #1        ; number e
boxc:   di
        push hl
        ld a, e
        add a, a
        add a, a
        add a, #<(WHERE + 2 * 64)
        ld l, a
        ld h, #>(0x4000 + WHERE + 2 * 64)
        call at
        ld a, c
        out (0xBE), a
        pop hl
        ei
        ret

registers:
        .db 0x04, 0x80, 0xE0, 0x81, 0xFF, 0x82, 0xFF, 0x83, 0xFF, 0x84, 0xFF, 0x85, 0xFB, 0x86, 0, 0x87, 0, 0x88, 0, 0x89, 0xFF, 0x8A
colours:
.if GEAR
        .dw 0xFFF, 0, 0x555, 0xAAA
.else
        .db 0x3F, 0, 0x15, 0x2A, 0, 0, 0, 0
.endif
sound:  .db 0x80 | 127 % 16, 127 / 16, 0x90, 0xBF, 0xDF, 0xFF
