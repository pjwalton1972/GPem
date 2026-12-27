; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Stands in for the ColecoVision's 8 KB BIOS, for programs that ask little of it.  It's written from what Coleco told
; programmers its calls do, and where.  It has the picture, controllers, timers, order of the sprites and random numbers.
; Its music and moving objects aren't here: with those, a program plays with no sound, or is told to say it needs Coleco's.
; Put together by coleco_bios.py, with SDCC's assembler, which adds the letters.
        .area CODE (ABS)
FONT    = 0x1500                ; from character 0x1D, and then the message's

ORDER   = 0x73C7
REG0    = 0x73C3
REG1    = 0x73C4
STATUS  = 0x73C5
SHARED  = 0x73C6                ; sprites are kept in memory, to be put in order
RANDOM  = 0x73C8
TIMERS  = 0x73D3
BLOCKS  = 0x73D5
SEEN    = 0x73D7                ; what the controllers last said, ten bytes
SPIN    = 0x73EB
RAW     = 0x73EE
TABLES  = 0x73F2                ; five places in the picture's memory

        .org 0
        ld sp, #0x73B9
        jp boot
        .org 0x08
        jp 0x800C
        .org 0x10
        jp 0x800F
        .org 0x18
        jp 0x8012
        .org 0x20
        jp 0x8015
        .org 0x28
        jp 0x8018
        .org 0x30
        jp 0x801B
        .org 0x38
        jp 0x801E
        .org 0x66
        jp 0x8021
        .db 60                  ; frames a second
        .dw FONT + 0x24 * 8     ; A
        .dw FONT + 0x13 * 8     ; 0

        .org 0x80
boot:   di
        im 1
        call quiet
        ld hl, #0x0033
        ld (RANDOM), hl
        xor a
        ld (SHARED), a
        ld (ORDER), a
        ld hl, (0x8000)
        ld de, #0xAA55
        or a
        sbc hl, de
        jr z, start             ; it does everything for itself
        ld hl, (0x8000)
        ld de, #0x55AA
        or a
        sbc hl, de
        ld hl, #nocart
        jp nz, say
        call mode1
        call letters
start:  ld hl, (0x800A)
        jp (hl)

; ------------------------------------------------------------------ the picture

wreg:   ld a, c                 ; b: which, c: what
        out (0xBF), a
        ld a, b
        or #0x80
        out (0xBF), a
        ld a, b
        cp #2
        ret nc
        ld hl, #REG0
        add a, l
        ld l, a
        ld (hl), c
        ret
rreg:   in a, (0xBF)
        ret

towrite: ld a, e                ; de: where
        out (0xBF), a
        ld a, d
        or #0x40
        out (0xBF), a
        ret

fill:   ld c, a                 ; hl: where, de: how many, a: of what
        ex de, hl
        call towrite
1$:     ld a, h
        or l
        ret z
        ld a, c
        out (0xBE), a
        dec hl
        jr 1$

wvram:  call towrite            ; hl: from, de: to, bc: how many
1$:     ld a, b
        or c
        ret z
        ld a, (hl)
        out (0xBE), a
        inc hl
        dec bc
        jr 1$

rvram:  ld a, e                 ; the other way
        out (0xBF), a
        ld a, d
        and #0x3F
        out (0xBF), a
1$:     ld a, b
        or c
        ret z
        in a, (0xBE)
        ld (hl), a
        inc hl
        dec bc
        jr 1$

; a: which table (sprites, their patterns, names, patterns, colours), hl: where it's to be
table:  ld c, a
        push hl
        add a, a
        ld e, a
        ld d, #0
        ld ix, #TABLES
        add ix, de
        ld 0(ix), l
        ld 1(ix), h
        ld a, (REG0)
        bit 1, a
        jr z, 2$
        ld a, c                 ; the large kind of picture has these two in only two places
        cp #3
        jr c, 2$
        ld a, h
        or l
        ld a, c
        ld bc, #0x0403
        jr z, 1$
        ld c, #7
1$:     cp #3
        jr z, 5$
        ld bc, #0x037F
        ld a, h
        or l
        jr z, 5$
4$:     ld c, #0xFF
        jr 5$
2$:     ld b, #0
        ld ix, #shifts
        add ix, bc
        ld b, 0(ix)
3$:     srl h
        rr l
        djnz 3$
        ld b, 5(ix)
        ld c, l
5$:     pop hl
        jp wreg
shifts: .db 7, 11, 10, 11, 6
        .db 5, 6, 2, 4, 3

; a: a table, de: the first in it, iy: how many. Gives de: where that is, bc: how many bytes. Keeps hl
span:   push hl
        ld c, a
        ld b, #0
        ld hl, #sizes
        add hl, bc
        ld b, (hl)
        cp #4
        jr nz, 1$
        ld a, (REG0)
        bit 1, a
        jr z, 1$
        ld b, #3
1$:     ld a, c
        push iy
        pop hl
        inc b
2$:     dec b
        jr z, 3$
        add hl, hl
        ex de, hl
        add hl, hl
        ex de, hl
        jr 2$
3$:     push hl
        add a, a
        ld c, a
        ld hl, #TABLES
        add hl, bc
        ld a, (hl)
        inc hl
        ld h, (hl)
        ld l, a
        add hl, de
        ex de, hl
        pop bc
        pop hl
        ret
sizes:  .db 2, 3, 0, 3, 0

put:    or a
        jr nz, 1$
        ld a, (SHARED)
        or a
        ld a, #0
        jr z, 1$
        push hl                 ; sprites, that go in memory for now
        ex de, hl
        add hl, hl
        add hl, hl
        ld de, (0x8002)
        add hl, de
        ex de, hl
        push iy
        pop hl
        add hl, hl
        add hl, hl
        ld b, h
        ld c, l
        pop hl
        ld a, b
        or c
        ret z
        ldir
        ret
1$:     call span
        jp wvram
get:    call span
        jp rvram

mode1:  ld bc, #0x0000
        call wreg
        ld bc, #0x0180
        call wreg
        ld a, #1
        ld hl, #0x3800
        call table
        ld a, #2
        ld hl, #0x1800
        call table
        xor a
        ld hl, #0x1B00
        call table
        ld a, #4
        ld hl, #0x2000
        call table
        ld a, #3
        ld hl, #0
        call table
        ld bc, #0x0700
        jp wreg

letters: ld a, #3
        ld hl, #FONT
        ld de, #0x1D
        ld iy, #0x60
        jp put

; a: how many. Each in its own place
inorder: or a
        ret z
        ld b, a
        ld hl, (0x8004)
        xor a
1$:     ld (hl), a
        inc hl
        inc a
        djnz 1$
        ret
; a: how many. Those in memory, in the order there
sprites: or a
        ret z
        ld b, a
        ld de, (TABLES)
        call towrite
        ld hl, (0x8004)
1$:     ld a, (hl)
        inc hl
        push hl
        ld l, a
        ld h, #0
        add hl, hl
        add hl, hl
        ld de, (0x8002)
        add hl, de
        push bc
        ld bc, #0x04BE
2$:     outi
        jr nz, 2$
        pop bc
        pop hl
        djnz 1$
        ret

; ------------------------------------------------------------------ the controllers

scan:   out (0xC0), a           ; how the four of them are: ones for what's held
        call wait
        in a, (0xFC)
        cpl
        ld (RAW), a
        in a, (0xFF)
        cpl
        ld (RAW + 2), a
        out (0x80), a
        call wait
        in a, (0xFC)
        cpl
        ld (RAW + 1), a
        in a, (0xFF)
        cpl
        ld (RAW + 3), a
wait:   ret

; h: which controller, l: 0 the stick, 1 the keys. Gives h: its fire button, l: which way or which key, e: how far it's spun
decode: ld a, h
        add a, a
        add a, l
        ld c, a
        ld b, #0
        ld a, l
        ld hl, #RAW
        push af
        push bc
        call scan
        pop bc
        add hl, bc
        pop af
        ld c, (hl)
        or a
        ld a, c
        jr nz, 1$
        and #15
        ld l, a
        ld a, c
        and #0x40
        ld h, a
        ld a, (SPIN)
        ld e, a
        ret
1$:     push bc
        call key
        pop bc
        ld l, a
        ld a, c
        and #0x40
        ld h, a
        ret
key:    cpl                     ; as the lines are
        and #15
        push hl
        ld hl, #keys
        add a, l
        ld l, a
        jr nc, 1$
        inc h
1$:     ld a, (hl)
        pop hl
        ret
keys:   .db 15, 8, 4, 5, 15, 7, 11, 2, 15, 10, 0, 9, 3, 1, 6, 15

; Both, into the program's own table; each thing once it's been the same twice
poll:   call scan
        ld ix, (0x8008)
        ld iy, #SEEN
        ld a, 0(ix)
        ld hl, #RAW
        push ix
        inc ix
        inc ix
        call one
        pop ix
        ld a, 1(ix)
        ld de, #7
        add ix, de
        ld hl, #RAW + 2
        ld iy, #SEEN + 5
one:    bit 7, a
        ret z
        ld d, a
        ld b, (hl)              ; the stick's half
        inc hl
        ld c, (hl)              ; the keys'
        bit 0, d
        jr z, 1$
        ld a, b
        and #0x40
        cp 0(iy)
        ld 0(iy), a
        jr nz, 1$
        ld 0(ix), a
1$:     bit 1, d
        jr z, 2$
        ld a, b
        and #15
        cp 1(iy)
        ld 1(iy), a
        jr nz, 2$
        ld 1(ix), a
2$:     bit 3, d
        jr z, 3$
        ld a, c
        and #0x40
        cp 2(iy)
        ld 2(iy), a
        jr nz, 3$
        ld 3(ix), a
3$:     bit 4, d
        ret z
        ld a, c
        call key
        cp 3(iy)
        ld 3(iy), a
        ret nz
        ld 4(ix), a
none:   ret

; ------------------------------------------------------------------ timers
; Three bytes each: how it is, then its count; or, for those that go round again, the count and what it starts from, which
; are in four bytes elsewhere if they're long
DONE    = 0x80
AGAIN   = 0x40
FREE    = 0x20
LAST    = 0x10
LONG    = 0x08

timers: ld (TIMERS), hl         ; de: where the long ones' go
        ld (hl), #FREE + LAST
        ld (BLOCKS), de
        ret

nth:    ld hl, (TIMERS)         ; a: which
        ld c, a
        ld b, #0
        add hl, bc
        add hl, bc
        add hl, bc
        ret

; hl: how long, a: whether it goes round again. Gives a: which it is
request: ex de, hl
        ld b, a
        ld c, #0
        ld hl, (TIMERS)
1$:     ld a, (hl)
        bit 5, a
        jr nz, 2$
        inc c
        inc hl
        inc hl
        inc hl
        bit 4, a
        jr z, 1$
        dec hl                  ; one more, after the last
        dec hl
        dec hl
        res 4, (hl)
        inc hl
        inc hl
        inc hl
        ld a, #LAST
2$:     and #LAST
        push bc
        ld c, a                 ; whether it's the last
        inc hl
        ld a, b
        or a
        jr z, 4$                ; once
        ld a, d
        or a
        jr nz, 3$
        ld (hl), e              ; round and round
        inc hl
        ld (hl), e
        dec hl
        ld a, c
        or #AGAIN
        jr 5$
3$:     dec hl                  ; and long. While it looks for a place, this one's free
        ld a, c
        or #FREE
        ld (hl), a
        inc hl
        push bc
        push hl
        call block
        ld b, h
        ld c, l
        ld (hl), e
        inc hl
        ld (hl), d
        inc hl
        ld (hl), e
        inc hl
        ld (hl), d
        pop hl
        ld (hl), c
        inc hl
        ld (hl), b
        dec hl
        pop bc
        ld a, c
        or #AGAIN + LONG
        jr 5$
4$:     ld (hl), e
        inc hl
        ld (hl), d
        dec hl
        ld a, c
5$:     dec hl
        ld (hl), a
        pop bc
        ld a, c
        ret

block:  push de                 ; four bytes that no other timer has
        ld de, (BLOCKS)
1$:     ld hl, (TIMERS)
2$:     ld a, (hl)
        ld b, a
        and #FREE + LONG
        cp #LONG
        inc hl
        jr nz, 3$
        ld a, (hl)
        inc hl
        cp e
        ld a, (hl)
        dec hl
        jr nz, 3$
        cp d
        jr z, 4$
3$:     inc hl
        inc hl
        bit 4, b
        jr z, 2$
        ex de, hl
        pop de
        ret
4$:     inc de
        inc de
        inc de
        inc de
        jr 1$

free:   call nth                ; a: which
        ld a, (hl)
        and #LAST
        or #FREE
        ld (hl), a
        ret

test:   call nth                ; a: which. Gives a: whether it's been
        ld a, (hl)
        bit 5, a
        jr nz, 1$
        bit 7, a
        jr z, 1$
        res 7, (hl)
        bit 6, a
        jr nz, 2$
        set 5, (hl)
2$:     ld a, #1
        or a
        ret
1$:     xor a
        ret

tick:   ld hl, (TIMERS)         ; every one of them, each frame
1$:     ld a, (hl)
        push af
        push hl
        call each
        pop hl
        inc hl
        inc hl
        inc hl
        pop af
        bit 4, a
        jr z, 1$
        ret
each:   bit 5, a
        ret nz
        ld d, h
        ld e, l
        inc hl
        bit 6, a
        jr nz, 2$
        bit 7, a
        ret nz
        ld c, (hl)              ; once
        inc hl
        ld b, (hl)
        dec bc
        ld (hl), b
        dec hl
        ld (hl), c
        ld a, b
        or c
        ret nz
1$:     ex de, hl
        set 7, (hl)
        ret
2$:     bit 3, a
        jr nz, 3$
        dec (hl)                ; round again
        ret nz
        inc hl
        ld a, (hl)
        dec hl
        ld (hl), a
        jr 1$
3$:     ld a, (hl)              ; and long
        inc hl
        ld h, (hl)
        ld l, a
        ld c, (hl)
        inc hl
        ld b, (hl)
        dec bc
        ld (hl), b
        dec hl
        ld (hl), c
        ld a, b
        or c
        ret nz
        push de
        ld d, h
        ld e, l
        inc hl
        inc hl
        ldi
        ldi
        pop de
        jr 1$

; ------------------------------------------------------------------ the rest

random: ld hl, (RANDOM)
        ld a, h
        or l
        jr nz, 1$
        ld l, #0x33
1$:     srl h
        rr l
        jr nc, 2$
        ld a, h
        xor #0xB4
        ld h, a
2$:     ld (RANDOM), hl
        ld a, l
        ret

quiet:  ld a, #0x9F
1$:     out (0xFF), a
        add a, #0x20
        jr nc, 1$
        ret

; What to choose from, for a program that's about to look at the keys itself
options: call mode1
        call letters
        ld hl, #choose
        jr show
needs:  ld hl, #lacks
say:    ld sp, #0x73B9
        push hl
        call mode1
        call letters
        pop hl
        call show
1$:     jr 1$

show:   push hl
        ld hl, #0x1800          ; spaces, white on blue
        ld de, #0x300
        ld a, #0x20
        call fill
        ld hl, #0x1B00
        ld de, #0x80
        ld a, #0xD0
        call fill
        ld hl, #0x2000
        ld de, #0x20
        ld a, #0xF4
        call fill
        ld bc, #0x0704
        call wreg
        pop hl
1$:     ld e, (hl)
        inc hl
        ld d, (hl)
        inc hl
        ld a, d
        or a
        jr z, 3$
        call towrite
2$:     ld a, (hl)
        inc hl
        or a
        jr z, 1$
        out (0xBE), a
        jr 2$
3$:     ld bc, #0x01C0
        jp wreg

nocart: .dw 0x1800 + 10 * 32 + 5
        .asciz "THIS CARTRIDGE ISN'T A"
        .dw 0x1800 + 12 * 32 + 8
        .asciz "COLECOVISION'S"
        .dw 0
lacks:  .dw 0x1800 + 7 * 32 + 6
        .asciz "THIS GAME NEEDS THE"
        .dw 0x1800 + 9 * 32 + 5
        .asciz "COLECOVISION'S OWN BIOS"
        .dw 0x1800 + 13 * 32 + 3
        .asciz "IT'S A FILE OF 8 KB, OFTEN"
        .dw 0x1800 + 15 * 32 + 2
        .asciz "CALLED COLECO.ROM.  OPEN IT"
        .dw 0x1800 + 17 * 32 + 3
        .asciz "AS YOU WOULD A GAME'S FILE"
        .dw 0
choose: .dw 0x1800 + 3 * 32 + 6
        .asciz "PRESS A KEY TO CHOOSE"
        .dw 0x1800 + 7 * 32 + 6
        .asciz "1  ONE PLAYER,  SKILL 1"
        .dw 0x1800 + 9 * 32 + 6
        .asciz "2  ONE PLAYER,  SKILL 2"
        .dw 0x1800 + 11 * 32 + 6
        .asciz "3  ONE PLAYER,  SKILL 3"
        .dw 0x1800 + 13 * 32 + 6
        .asciz "4  ONE PLAYER,  SKILL 4"
        .dw 0x1800 + 15 * 32 + 6
        .asciz "5  TWO PLAYERS, SKILL 1"
        .dw 0x1800 + 17 * 32 + 6
        .asciz "6  TWO PLAYERS, SKILL 2"
        .dw 0x1800 + 19 * 32 + 6
        .asciz "7  TWO PLAYERS, SKILL 3"
        .dw 0x1800 + 21 * 32 + 6
        .asciz "8  TWO PLAYERS, SKILL 4"
        .dw 0

        .org 0x1F61             ; where programs call them
        jp none                 ; the music's turn
        jp needs                ; from here, those whose arguments follow the call, which only Pascal's do; and moving objects
        jp needs
        jp needs                ; pictures turned over, round, or made larger
        jp needs
        jp needs
        jp needs
        jp scan
        jp decode
        jp options
        jp letters
        jp fill
        jp mode1
        jp none                 ; the spinner
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp needs
        jp table
        jp get
        jp put
        jp inorder
        jp sprites
        jp timers
        jp free
        jp request
        jp test
        jp tick
        jp quiet
        jp wreg
        jp rreg
        jp wvram
        jp rvram
        jp none                 ; writes that wait
        jp none
        jp poll
        jp quiet                ; music
        jp none
        jp none
        jp needs
        jp needs
        jp random
