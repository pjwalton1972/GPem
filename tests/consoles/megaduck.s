; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the Mega Duck. A box for each check along the top: black for right, lighter for wrong.
; Made by build.sh, with SDCC's assembler; the banks' own marks are added there.
LCDC  = 0xFF10
STAT  = 0xFF11
OBP0  = 0xFF14
LY    = 0xFF18
LYC   = 0xFF19
DMA   = 0xFF1A
BGP   = 0xFF1B
frames = 0xC000
timers = 0xC001
lines  = 0xC002
where  = 0xC003
right  = 0xC010         ; 8 of them
        .area _DUCK (ABS)
        .org 0x0000
        di
        jp start
        .org 0x0040
        jp vblank
        .org 0x0048
        jp lcd
        .org 0x0050
        jp timer
        .org 0x0100
start:  ld sp,#0xDFF0
        xor a
        ldh (0x10),a    ; screen off
        ld hl,#0xC000
        ld bc,#0x0100
1$:     xor a
        ld (hl+),a
        dec bc
        ld a,b
        or c
        jr nz,1$
        ld hl,#0x8000   ; and its memory clear
        ld bc,#0x2000
2$:     xor a
        ld (hl+),a
        dec bc
        ld a,b
        or c
        jr nz,2$
        ; tiles 0 to 3: the four shades
        ld hl,#0x8010
        ld b,#8
3$:     ld a,#0xFF
        ld (hl+),a
        xor a
        ld (hl+),a
        dec b
        jr nz,3$
        ld b,#8
4$:     xor a
        ld (hl+),a
        ld a,#0xFF
        ld (hl+),a
        dec b
        jr nz,4$
        ld b,#16
        ld a,#0xFF
5$:     ld (hl+),a
        dec b
        jr nz,5$
        ld hl,#0x9800+17*32 ; along the bottom
        ld b,#20
6$:     ld a,b
        and #3
        ld (hl+),a
        dec b
        jr nz,6$
        ld a,#0xE4
        ldh (0x1B),a
        ldh (0x14),a
        ; 0: banks at 4000
        ld hl,#right
        ld a,#2
        ld (0x0001),a
        ld a,(0x4000)
        cp #0xA2
        jr nz,b0
        ld a,#3
        ld (0x0001),a
        ld a,(0x4000)
        cp #0xA3
        jr nz,b0
        inc (hl)
b0:     ; 1: and the whole 32 KB at once, from a routine in RAM
        ld hl,#moved
        ld de,#0xC800
        ld b,#moved_end-moved
7$:     ld a,(hl+)
        ld (de),a
        inc de
        dec b
        jr nz,7$
        call 0xC800
        cp #0xA3
        jr nz,b1
        ld a,(0x4000)
        cp #0xA1
        jr nz,b1
        ld hl,#right+1
        inc (hl)
b1:     ; 2: a picture's end: the interrupt comes at line 144
        ld a,#0xD0      ; screen and background on, tiles from 8000
        ldh (0x10),a
        ld a,#1
        ldh (0xFF),a
        xor a
        ldh (0x0F),a
        ei
8$:     ld a,(frames)
        cp #2
        jr c,8$
        ld a,(where)
        cp #144
        jr nz,b2
        ld hl,#right+2
        inc (hl)
b2:     ; 3: the timer
        ld a,#0xF0
        ldh (0x06),a
        ldh (0x05),a
        ld a,#5         ; 262 kHz
        ldh (0x07),a
        ld a,#5
        ldh (0xFF),a
9$:     ld a,(timers)
        cp #3
        jr c,9$
        ld a,#1
        ldh (0xFF),a
        ld hl,#right+3
        inc (hl)
        ; 4: an interrupt at a line
        ld a,#77
        ldh (0x19),a
        ld a,#0x40
        ldh (0x11),a
        xor a
        ldh (0x0F),a
        ld a,#3
        ldh (0xFF),a
        xor a
        ld (lines),a
10$:    ld a,(lines)
        or a
        jr z,10$
        cp #77
        jr nz,b4
        ld hl,#right+4
        inc (hl)
b4:     ld a,#1
        ldh (0xFF),a
        ; 5: sprites copied in one go
        ld hl,#0xC100
        xor a
11$:    ld (hl),a
        inc l
        inc a
        jr nz,11$
        ld hl,#copy
        ld de,#0xFF80
        ld b,#copy_end-copy
12$:    ld a,(hl+)
        ld (de),a
        inc de
        dec b
        jr nz,12$
        di
13$:    ldh a,(0x18)
        cp #145
        jr nz,13$
        call 0xFF80
        ld a,(0xFE00)
        or a
        jr nz,b5
        ld a,(0xFE9F)
        cp #0x9F
        jr nz,b5
        ld hl,#right+5
        inc (hl)
b5:     ei
        ; 6: registers that are laid out its own way read back as they were written
        ld a,#0x80
        ldh (0x45),a
        ld a,#0x5F
        ldh (0x42),a
        ldh a,(0x42)
        cp #0x5F
        jr nz,b6
        ld a,#0x20
        ldh (0x2C),a
        ldh a,(0x2C)
        cp #0xBF
        jr nz,b6
        ldh a,(0x10)
        cp #0xD0
        jr nz,b6
        ld hl,#right+6
        inc (hl)
b6:     ; a tone on the left: 131072 / 149 = 880 Hz, half and half
        ld a,#0x70
        ldh (0x44),a
        ld a,#0x10
        ldh (0x46),a
        ld a,#0x80
        ldh (0x22),a
        ld a,#0x0F      ; full volume: the other way round from a Game Boy's F0
        ldh (0x21),a
        ld a,#0x6B
        ldh (0x23),a
        ld a,#0x87
        ldh (0x24),a
loop:   halt
        nop
        ld a,#0x10      ; 7: the A button
        ldh (0x00),a
        ldh a,(0x00)
        ldh a,(0x00)
        and #0x0F
        cp #0x0E
        ld a,#0
        jr nz,14$
        inc a
14$:    ld (right+7),a
        ld de,#right
        ld hl,#0x9820   ; a box is a tile wide and two tall
15$:    ld a,(de)
        add a
        inc a           ; 3 or 1
        ld (hl),a
        push hl
        ld bc,#32
        add hl,bc
        ld (hl),a
        pop hl
        inc hl
        inc hl
        inc de
        ld a,e
        cp #0x18
        jr nz,15$
        jr loop
vblank: push af
        ldh a,(0x18)
        ld (where),a
        ld a,(frames)
        inc a
        ld (frames),a
        pop af
        reti
timer:  push af
        ld a,(timers)
        inc a
        ld (timers),a
        pop af
        reti
lcd:    push af
        ldh a,(0x18)
        ld (lines),a
        pop af
        reti
moved:  ld a,#1
        ld (0xB000),a
        ld a,(0x4000)   ; the fourth 16 KB
        ld b,a
        xor a
        ld (0xB000),a
        ld a,b
        ret
moved_end:
copy:   ld a,#0xC1
        ldh (0x1A),a
        ld a,#40
16$:    dec a
        jr nz,16$
        ret
copy_end:
