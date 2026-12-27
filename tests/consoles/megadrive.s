| SPDX-License-Identifier: GPL-3.0-or-later
| Copyright (C) 2026 Pete Walton
| Checks the Mega Drive: a black box for each thing that works, four shades, and a note.  The eighth box
| is for button C.  Built by build.sh, with GNU's assembler.
        .equ data, 0xC00000
        .equ control, 0xC00004
        .equ frames, 0xFF0000
        .equ rasters, 0xFF0002
        .equ which, 0xFF0004
        .equ buffer, 0xFF0100
        .equ fm, 0xA04000
        .text
        .long 0xFFFE00, start
        .rept 26
        .long wrong
        .endr
        .long raster, wrong, frame, wrong
        .rept 32
        .long wrong
        .endr
        .ascii "SEGA MEGA DRIVE "
        .ascii "(C)PETE 2026.DEC"
        .ascii "KILOBYTE CONSOLE TEST                           "
        .ascii "KILOBYTE CONSOLE TEST                           "
        .ascii "GM 00000000-00"
        .word 0
        .ascii "J               "
        .long 0, 0x1FFFF, 0xFF0000, 0xFFFFFF
        .byte 'R', 'A', 0xE0, 0x20
        .long 0x200000, 0x200FFF
        .ascii "            "
        .ascii "                                        "
        .ascii "JUE             "

wrong:  bra     wrong
frame:  addq.w  #1, frames
        rte
raster: addq.w  #1, rasters
        rte

start:  move.w  #0x2700, %sr
        lea     0xFFFE00, %sp
        lea     0xFF0000, %a0
        move.w  #0x3F00, %d0
1:      clr.l   (%a0)+
        dbra    %d0, 1b
        tst.w   control
        lea     setup(%pc), %a0
        moveq   #18, %d0
1:      move.w  (%a0)+, control
        dbra    %d0, 1b
        | all its memory cleared, by itself
        move.w  #0x8F01, control
        move.l  #0x93FF94FF, control
        move.w  #0x9780, control
        move.l  #0x40000080, control
        clr.w   data
1:      move.w  control, %d0
        btst    #1, %d0
        bne     1b
        move.w  #0x8F02, control
        | colours: white, and four shades
        move.l  #0xC0000000, control
        lea     colours(%pc), %a0
        moveq   #7, %d0
1:      move.w  (%a0)+, data
        dbra    %d0, 1b
        | tiles 1 to 4, each of one colour
        move.l  #0x40200000, control
        move.l  #0x11111111, %d1
        moveq   #3, %d2
2:      moveq   #7, %d0
1:      move.l  %d1, data
        dbra    %d0, 1b
        add.l   #0x11111111, %d1
        dbra    %d2, 2b
        | the shades, on the 18th row
        move.l  #0x48800003, control
        moveq   #19, %d0
        moveq   #0, %d1
1:      move.w  %d1, %d2
        and.w   #3, %d2
        addq.w  #1, %d2
        move.w  %d2, data
        addq.w  #1, %d1
        dbra    %d0, 1b

        clr.w   which
        | 0: written and read back
        move.l  #0x50000000, control
        move.l  #0x12345678, data
        move.l  #0x10000000, control
        cmp.l   #0x12345678, data
        bne     1f
        bsr     box
1:      addq.w  #1, which
        | 1: DMA from the cartridge
        move.w  #0x8154, control        | off, so that it's quick
        move.l  #0x94009340, control
        move.l  #start, %d0
        lsr.l   #1, %d0
        move.w  #0x9500, %d1
        move.b  %d0, %d1
        move.w  %d1, control
        lsr.l   #8, %d0
        move.w  #0x9600, %d1
        move.b  %d0, %d1
        move.w  %d1, control
        move.w  #0x9700, control
        move.l  #0x51000080, control
        move.l  #0x11000000, control
        lea     start(%pc), %a0
        moveq   #63, %d0
2:      move.w  data, %d1
        cmp.w   (%a0)+, %d1
        bne     1f
        dbra    %d0, 2b
        bsr     box
1:      addq.w  #1, which
        | 2: fill
        move.w  #0x8F01, control
        move.l  #0x94009320, control
        move.w  #0x9780, control
        move.l  #0x52000080, control
        move.w  #0xA5C3, data
2:      move.w  control, %d0
        btst    #1, %d0
        bne     2b
        move.w  #0x8F02, control
        move.l  #0x12000000, control
        move.l  data, %d0
        cmp.l   #0xA5C3A5A5, %d0
        bne     1f
        move.l  #0x12200000, control
        cmp.w   #0x00A5, data           | the last, by itself
        bne     1f
        bsr     box
1:      addq.w  #1, which
        | 3: copy
        move.w  #0x8F01, control
        move.l  #0x94009340, control
        move.l  #0x96119500, control
        move.w  #0x97C0, control
        move.l  #0x130000C0, control
2:      move.w  control, %d0
        btst    #1, %d0
        bne     2b
        move.w  #0x8F02, control
        move.l  #0x13000000, control
        lea     start(%pc), %a0
        moveq   #31, %d0
2:      move.w  data, %d1
        cmp.w   (%a0)+, %d1
        bne     1f
        dbra    %d0, 2b
        bsr     box
1:      addq.w  #1, which
        | 4: interrupts: one a frame, and one in four lines
        move.w  #0x8174, control
        move.w  #0x2300, %sr
        move.w  frames, %d0
2:      cmp.w   frames, %d0
        beq     2b
        clr.w   rasters
        addq.w  #1, %d0
2:      cmp.w   frames, %d0
        beq     2b
        move.w  #0x2700, %sr
        cmp.w   #56, rasters
        bne     1f
        bsr     box
1:      addq.w  #1, which
        | 5: the Z80 has a sum to do
        move.w  #0x100, 0xA11100
        move.w  #0x100, 0xA11200
2:      btst    #0, 0xA11100
        bne     2b
        lea     program(%pc), %a0
        lea     0xA00000, %a1
        moveq   #(ended - program - 1), %d0
2:      move.b  (%a0)+, (%a1)+
        dbra    %d0, 2b
        move.w  #0, 0xA11200
        moveq   #40, %d0
2:      dbra    %d0, 2b
        move.w  #0x100, 0xA11200
        move.w  #0, 0xA11100
        move.w  #2000, %d0
2:      dbra    %d0, 2b
        move.w  #0x100, 0xA11100
2:      btst    #0, 0xA11100
        bne     2b
        move.b  0xA00100, %d0
        cmp.b   #55, %d0
        bne     1f
        move.b  0xA00101, %d0           | and has read the cartridge
        cmp.b   #0x53, %d0
        bne     1f
        bsr     box
1:      addq.w  #1, which
        | 6: the sound chip's timer: 100 samples, of 1008 cycles
        lea     fm, %a1
        move.w  #0x24E7, %d0
        bsr     poke
        move.w  #0x2500, %d0
        bsr     poke
        move.w  #0x2715, %d0
        bsr     poke
        moveq   #0, %d1
2:      addq.w  #1, %d1
        btst    #0, (%a1)               | 26 cycles a turn
        beq     2b
        cmp.w   #530, %d1
        bcs     1f
        cmp.w   #570, %d1
        bhi     1f
        bsr     box
1:      addq.w  #1, which

        | how often it's been switched on
        move.b  #1, 0xA130F1
        moveq   #0, %d0
        move.b  0x200001, %d0
        lsl.w   #8, %d0
        move.b  0x200000, %d0
        addq.w  #1, %d0
        move.b  %d0, 0x200000
        lsr.w   #8, %d0
        move.b  %d0, 0x200001

        | the note
        lea     note(%pc), %a0
        moveq   #((sung - note) / 2 - 1), %d3
1:      move.w  (%a0)+, %d0
        bsr     poke
        dbra    %d3, 1b
        | and the pad, for ever
        move.b  #0x40, 0xA10009
        move.b  #0x40, 0xA10003
        move.b  #0x40, 0xA1000B
        move.b  #0x40, 0xA10005
        move.w  #0x2300, %sr
2:      move.w  frames, %d0
1:      cmp.w   frames, %d0
        beq     1b
        moveq   #0, %d4
        btst    #5, 0xA10003
        bne     1f
        moveq   #1, %d4
1:      bsr     fill
        moveq   #0, %d4                 | and the second player's, in the ninth
        btst    #5, 0xA10005
        bne     1f
        moveq   #1, %d4
1:      addq.w  #1, which
        bsr     fill
        subq.w  #1, which
        bra     2b

poke:   btst    #7, (%a1)
        bne     poke
        move.w  %d0, %d2
        lsr.w   #8, %d2
        move.b  %d2, (%a1)
        nop
        move.b  %d0, 1(%a1)
        rts

box:    moveq   #1, %d4
fill:   moveq   #0, %d0                 | two tiles by two, on the third row and the fourth
        move.w  which, %d0
        lsl.w   #2, %d0
        add.w   #0x4100, %d0
        swap    %d0
        move.w  #3, %d0
        move.l  %d0, control
        move.w  %d4, data
        move.w  %d4, data
        add.l   #0x00800000, %d0
        move.l  %d0, control
        move.w  %d4, data
        move.w  %d4, data
        rts

setup:  .word 0x8014, 0x8174, 0x8230, 0x8338, 0x8407, 0x8578, 0x8600, 0x8700, 0x8800, 0x8900, 0x8A03, 0x8B00, 0x8C81, 0x8D3F, 0x8E00, 0x8F02, 0x9001, 0x9100, 0x9200
colours: .word 0xEEE, 0x000, 0x444, 0x888, 0xAAA, 0, 0, 0
note:   .word 0x2700, 0x2200, 0x2B00
        .word 0x3001, 0x3401, 0x3801, 0x3C01, 0x407F, 0x447F, 0x487F, 0x4C00
        .word 0x5C1F, 0x6C00, 0x7C00, 0x8C0F, 0x9C00, 0xB007, 0xB4C0
        .word 0xA42C, 0xA039, 0x2880    | block 5, 1081: 880 Hz
sung:
program: .byte 0x31, 0x00, 0x20         | ld sp, 2000h
        .byte 0x21, 0x00, 0x60          | ld hl, 6000h
        .byte 0x06, 9                   | ld b, 9
        .byte 0x36, 0                   | ld (hl), 0: the first of the cartridge
        .byte 0x10, 0xFC                | djnz
        .byte 0x3A, 0x00, 0x81          | ld a, (8100h)
        .byte 0x32, 0x01, 0x01          | ld (101h), a
        .byte 0x06, 10                  | ld b, 10
        .byte 0xAF                      | xor a
        .byte 0x80                      | add a, b
        .byte 0x10, 0xFD                | djnz
        .byte 0x32, 0x00, 0x01          | ld (100h), a
        .byte 0x18, 0xFE                | jr
ended:
        .balign 0x20000, 0xFF
