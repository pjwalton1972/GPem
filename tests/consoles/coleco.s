; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the ColecoVision, and the BIOS's calls that ours has: a black box for each thing that works, four colours, and
; a note.  The eighth box is for the right fire button, and the ninth for the second player's.  Under those are two rows
; of twelve, for the keys of each pad.  Built by build.sh, with SDCC's assembler.
        .area CODE (ABS)
NAMES   = 0x1800
FRAMES  = 0x7000
STATUS  = 0x7001
MAP     = 0x7010
LOCAL   = 0x7020
SORT    = 0x7060
TIMING  = 0x7080
BLOCKS  = 0x7090
WORK    = 0x70A0

SCAN    = 0x1F76
FILL    = 0x1F82
MODE1   = 0x1F85
TABLE   = 0x1FB8
GET     = 0x1FBB
PUT     = 0x1FBE
INORDER = 0x1FC1
SPRITES = 0x1FC4
TIMERS  = 0x1FC7
FREE    = 0x1FCA
REQUEST = 0x1FCD
TEST    = 0x1FD0
TICK    = 0x1FD3
REGISTER = 0x1FD9
WRITE   = 0x1FDF
READ    = 0x1FE2
POLL    = 0x1FEB
RANDOM  = 0x1FFD

        .org 0x8000
        .db 0xAA, 0x55
        .dw LOCAL, SORT, WORK, MAP, start
        reti
        .db 0
        reti
        .db 0
        reti
        .db 0
        reti
        .db 0
        reti
        .db 0
        reti
        .db 0
        reti
        .db 0
        jp frame
        .ascii "TEST/KILOBYTE CONSOLE/2026"

frame:  push af
        push bc
        push de
        push hl
        call TICK
        in a, (0xBF)
        ld (STATUS), a
        ld hl, #FRAMES
        inc (hl)
        pop hl
        pop de
        pop bc
        pop af
        retn

start:  ld hl, #TIMING
        ld de, #BLOCKS
        call TIMERS
        call MODE1
        ld hl, #0
        ld de, #0x4000
        xor a
        call FILL
        ld b, #5                ; characters 8, 16, 24, 32 and 40, all of the first colour of theirs
        ld hl, #0x40
1$:     push bc
        push hl
        ld de, #8
        ld a, #0xFF
        call FILL
        pop hl
        ld de, #0x40
        add hl, de
        pop bc
        djnz 1$
        ld a, #4
        ld hl, #colours
        ld de, #0
        ld iy, #6
        call PUT
        ld hl, #NAMES + 17 * 32
        ld de, #5 * 256 + 0
2$:     push de
        push hl
        ld hl, #four
        ld a, #2
        ld b, #0
        ld c, d
        ld iy, #4
        push hl
        ld h, #0
        ld l, d
        dec l
        add hl, hl
        add hl, hl
        ld de, #17 * 32
        add hl, de
        ex de, hl
        pop hl
        call PUT
        pop hl
        pop de
        dec d
        jr nz, 2$
        ld hl, #sound
        ld bc, #6 * 256 + 0xFF
        otir
        ld bc, #0x070F
        call REGISTER
        ld bc, #0x01C0
        call REGISTER
        ld e, #0
        ; 0: its memory is seen again and again
        ld a, #0x5A
        ld (0x6210), a
        ld a, (0x7E10)
        cp #0x5A
        .if MODULE
        jr nz, 20$
        call module
        .endif
        call z, box
20$:    inc e
        ; 1: the picture's reads back
        push de
        ld hl, #colours
        ld de, #0x1234
        ld bc, #6
        call WRITE
        ld hl, #WORK
        ld de, #0x1235
        ld bc, #5
        call READ
        ld hl, (WORK)
        ld de, (colours + 1)
        or a
        sbc hl, de
        ld hl, (WORK + 3)
        ld de, (colours + 4)
        jr nz, 3$
        sbc hl, de
3$:     pop de
        call z, box
        inc e
        ; 2: random numbers aren't the same
        push de
        call RANDOM
        push hl
        call RANDOM
        pop de
        or a
        sbc hl, de
        pop de
        call nz, box
        inc e
        ; 3: a frame's interrupt, and timers: one of 5 frames, one of 3 again and again, and one of 260 the same
        push de
        ld a, (STATUS)
        ld a, (0x73C4)
        or #0x20
        ld c, a
        ld b, #1
        call REGISTER
        ld b, #2                ; from the start of one
        call frames
        ld hl, #5
        xor a
        call REQUEST
        ld hl, #3
        ld a, #1
        call REQUEST
        ld hl, #260
        ld a, #1
        call REQUEST
        pop de
        cp #2
        jr nz, 6$
        ld b, #4
        call frames
        ld a, #0
        call TEST
        jr nz, 6$
        ld a, #1
        call TEST
        jr z, 6$
        ld a, #1
        call TEST
        jr nz, 6$
        ld b, #3
        call frames
        ld a, #0
        call TEST
        jr z, 6$
        ld a, #0
        call TEST
        jr nz, 6$
        ld a, #1
        call TEST
        jr z, 6$
        ld a, #2
        call TEST
        call z, box
        ld a, #1
        call FREE
6$:     inc e
        ; 4: six sprites on a line: too many, and the fifth of them is the one it says.  From memory, put in order
        push de
        ld hl, #sixof
        ld de, #LOCAL
        ld bc, #7 * 4
        ldir
        ld a, #7
        call INORDER
        ld a, #7
        call SPRITES
        ld hl, #0x3800
        ld de, #8
        ld a, #0xFF
        call FILL
        pop de
        call settle
        and #0x7F
        cp #0x44
        call z, box
        inc e
        ; 5: two, which meet, and are not the first two in memory
        ld hl, #0x0601          ; second, then the seventh, which is the end
        ld (SORT + 1), hl
        ld hl, #LOCAL + 5
        ld (hl), #5
        push de
        ld a, #3
        call SPRITES
        pop de
        call settle
        cp #0xA2
        call z, box
        inc e
        ; 6: and one, which doesn't; and the table reads back
        ld a, #6
        ld (SORT + 1), a
        push de
        ld a, #2
        call SPRITES
        ld a, #0
        ld de, #0
        ld hl, #WORK
        ld iy, #1
        ld bc, #0
        call GET
        pop de
        ld a, (WORK)
        cp #180
        jr nz, 7$
        call settle
        cp #0x81
        call z, box
7$:     inc e
        ; 7: what's held
        ld hl, #MAP
        ld (hl), #0x9B
        inc hl
        ld (hl), #0x9B
8$:     ld b, #1
        call frames
        push de
        call POLL
        pop de
        ld a, (MAP + 5)
        call held
        ld a, (MAP + 10)
        inc e
        call held
        dec e
        push de
        ld a, (MAP + 6)
        ld hl, #0x4000 + NAMES + 6 * 32 + 2
        call twelve
        ld a, (MAP + 11)
        ld hl, #0x4000 + NAMES + 10 * 32 + 2
        call twelve
        pop de
        jr 8$

        .if MODULE
; The module's memory in each of its places, apart from what's there without it; and its sound chip's registers
module: push de
        ld hl, #0x7300          ; what it's to leave alone
        ld (hl), #0x11
        ld a, #1
        out (0x53), a
        ld (hl), #0x22
        ld hl, #0x2000
        ld (hl), #0x33
        ld a, (0x7300)
        cp #0x22
        jr nz, 1$
        ld a, (hl)
        cp #0x33
        jr nz, 1$
        ld a, (0)               ; the BIOS, and then not
        ld e, a
        ld a, #0x0D
        out (0x7F), a
        ld a, #0x44
        ld (0), a
        ld a, (0)
        ld d, a
        ld a, #0x0F
        out (0x7F), a
        ld a, d
        cp #0x44
        jr nz, 1$
        ld a, (0)
        cp e
        jr nz, 1$
        xor a
        out (0x53), a
        ld a, (0x7300)
        cp #0x11
        jr nz, 1$
        ld a, #1                ; only four bits of this one are there
        out (0x50), a
        ld a, #0xF0
        out (0x51), a
        in a, (0x52)
        or a
        jr nz, 1$
        ld bc, #0x0051          ; and the note's from it
        ld hl, #notes
2$:     ld a, (hl)
        cp #0xFF
        jr z, 3$
        out (0x50), a
        inc hl
        ld a, (hl)
        out (0x51), a
        inc hl
        jr 2$
3$:     ld a, #0x9F
        out (0xFF), a
1$:     pop de
        ret
notes:  .db 0, 127, 1, 0, 7, 0x3E, 8, 15, 0xFF
        .endif

held:   ld c, #0
        and #0x40
        jr z, 1$
        inc c
1$:     jr boxc
twelve: ld e, a                 ; hl: where, a: which of them
        ld d, #0
        call at
1$:     ld c, #0
        ld a, d
        cp e
        jr nz, 2$
        inc c
2$:     call pair
        inc d
        ld a, d
        cp #12
        jr nz, 1$
        ret

frames: ld hl, #FRAMES          ; b: how many to wait
1$:     ld a, (hl)
2$:     cp (hl)
        jr z, 2$
        djnz 1$
        ret
settle: ld b, #3                ; frames later, what it says
        call frames
        ld a, (STATUS)
        ret
at:     ld a, l                 ; where to in the picture
        out (0xBF), a
        ld a, h
        out (0xBF), a
        ret
box:    ld c, #1                ; number e: two characters by two
boxc:   push hl
        ld a, (0x73C4)          ; not while a frame's interrupt could look at the status
        push af
        push bc
        ld b, #1
        and #0xDF
        ld c, a
        call REGISTER
        pop bc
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
        pop af
        push bc
        ld b, #1
        ld c, a
        call REGISTER
        pop bc
        pop hl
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

colours: .db 0xFF, 0x1F, 0xEF, 0x5F, 0x6F, 0xFF
four:   .db 8, 16, 24, 32
sound:  .db 0x80 | 127 % 16, 127 / 16, 0x90, 0xBF, 0xDF, 0xFF
sixof:  .db 180, 0, 0, 15, 180, 20, 0, 15, 180, 40, 0, 15, 180, 60, 0, 15, 180, 80, 0, 15, 180, 100, 0, 15, 0xD0, 0, 0, 0
