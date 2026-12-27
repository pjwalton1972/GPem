; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the SG-1000: a black box for each thing that works, four colours, and a note.  The eighth box is
; for button 2, and the ninth for the second player's.  Built by build.sh, with SDCC's assembler.
        .area CODE (ABS)
FRAMES  = 0xC000
STATUS  = 0xC001
NAMES   = 0x3800

        .org 0
        di
        im 1
        ld sp, #0xC400
        jp start

        .org 0x38
        push af
        in a, (0xBF)
        ld (STATUS), a
        ld a, (FRAMES)
        inc a
        ld (FRAMES), a
        pop af
        ei
        ret

        .org 0x66
        retn

        .org 0x100
start:  ld hl, #registers
        ld bc, #16 * 256 + 0xBF
        otir
        ld hl, #0x4000          ; all of it cleared
        call at
        ld de, #0x4000
1$:     xor a
        out (0xBE), a
        dec de
        ld a, d
        or e
        jr nz, 1$
        ld b, #5                ; characters 8, 16, 24, 32 and 40, all of the first colour of theirs
        ld hl, #0x4040
2$:     call at
        ld c, #8
3$:     ld a, #0xFF
        out (0xBE), a
        dec c
        jr nz, 3$
        ld de, #0x40
        add hl, de
        djnz 2$
        ld hl, #0x4000 + 0x2000 ; those colours
        call at
        ld hl, #colours
        ld bc, #6 * 256 + 0xBE
4$:     outi
        jr nz, 4$
        ld hl, #0x4000 + NAMES + 17 * 32 ; four, on the 18th row
        call at
        ld b, #20
        ld a, #8
5$:     out (0xBE), a
        add a, #8
        cp #40
        jr nz, 6$
        ld a, #8
6$:     djnz 5$
        ld hl, #sound
        ld bc, #6 * 256 + 0x7F
        otir
        ld e, #0
        ; 0: its memory is seen again and again
        ld a, #0x5A
        ld (0xC210), a
        ld a, (0xFE10)
        cp #0x5A
        call z, box
        inc e
        ; 1: memory in the cartridge
        ld bc, #0x55AA
        ld (0x9FFE), bc
        ld hl, (0x9FFE)
        or a
        sbc hl, bc
        call z, box
        inc e
        ; 2: the picture's reads back
        ld hl, #0x5234
        call at
        ld a, #0x3C
        out (0xBE), a
        push af
        pop af
        ld a, #0xC3
        out (0xBE), a
        ld hl, #0x1234
        call at
        in a, (0xBE)
        ld b, a
        push af
        pop af
        in a, (0xBE)
        cp #0xC3
        jr nz, 7$
        ld a, b
        cp #0x3C
        call z, box
7$:     inc e
        ; 3: a frame's interrupt
        ei
        ld hl, #FRAMES
        halt
        ld a, (hl)
        or a
        call nz, box
        inc e
        ; 4: six sprites on a line: too many, and the fifth of them is the one it says
        di
        ld hl, #0x4000 + 0x3F00
        call at
        ld b, #6
        ld c, #0
8$:     ld a, #180
        out (0xBE), a
        push af
        pop af
        ld a, c
        out (0xBE), a
        add a, #20
        ld c, a
        ld a, #40
        out (0xBE), a
        push af
        pop af
        ld a, #15               ; white, on white
        out (0xBE), a
        djnz 8$
        ld a, #0xD0
        out (0xBE), a
        call two
        and #0x7F
        cp #0x44
        call z, box
        inc e
        ; 5: two, which meet
        ld hl, #0x4000 + 0x3F05
        call at
        ld a, #4
        out (0xBE), a
        ld hl, #0x4000 + 0x3F08
        call at
        ld a, #0xD0
        out (0xBE), a
        call two
        cp #0xA2                ; and it got as far as the third
        call z, box
        inc e
        ; 6: and one, which doesn't
        ld hl, #0x4000 + 0x3F04
        call at
        ld a, #0xD0
        out (0xBE), a
        call two
        cp #0x81
        call z, box
        inc e
        ; 7: button 2, while it's held
9$:     halt
        in a, (0xDC)
        and #0x20
        ld c, #0
        jr nz, 10$
        inc c
10$:    call boxc
        in a, (0xDD)
        and #8
        ld c, #0
        jr nz, 11$
        inc c
11$:    inc e
        call boxc
        dec e
        jr 9$

two:    ei                      ; frames later, what it says
        halt
        halt
        halt
        di
        ld a, (STATUS)
        ret
at:     ld a, l                 ; where to in the picture
        out (0xBF), a
        ld a, h
        out (0xBF), a
        ret
box:    ld c, #1                ; number e: two characters by two
boxc:   di
        push hl
        ld a, e
        add a, a
        add a, #<(NAMES + 2 * 32)
        ld l, a
        ld h, #>(0x4000 + NAMES + 2 * 32)
        call at
        call pair
        ld a, l
        add a, #32
        ld l, a
        call at
        call pair
        pop hl
        ei
        ret
pair:   ld a, c
        add a, a
        add a, a
        add a, a
        out (0xBE), a
        push af
        pop af
        nop
        out (0xBE), a
        ret

registers:
        .db 0, 0x80, 0xE0, 0x81, NAMES / 0x400, 0x82, 0x80, 0x83, 0, 0x84, 0x7E, 0x85, 0, 0x86, 0x0F, 0x87
colours: .db 0xFF, 0x1F, 0xEF, 0x5F, 0x6F, 0xFF
sound:  .db 0x80 | 127 % 16, 127 / 16, 0x90, 0xBF, 0xDF, 0xFF
