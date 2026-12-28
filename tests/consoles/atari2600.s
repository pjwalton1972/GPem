; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the Atari 2600: a black box for each thing that works, four colours, and a note.  The eighth box is for the
; button, and the ninth for the second player's.  Built by build.sh, with cc65's assembler.
VSYNC = $00
VBLANK = $01
WSYNC = $02
NUSIZ0 = $04
COLUP0 = $06
COLUPF = $08
COLUBK = $09
CTRLPF = $0A
PF0 = $0D
PF1 = $0E
PF2 = $0F
RESP0 = $10
RESBL = $14
AUDC0 = $15
AUDF0 = $17
AUDV0 = $19
GRP0 = $1B
ENABL = $1F
HMP0 = $20
HMBL = $24
HMOVE = $2A
HMCLR = $2B
CXCLR = $2C
CXP0FB = $02
INPT4 = $0C
INPT5 = $0D
SWCHA = $280
SWCHB = $282
INTIM = $284
TIMINT = $285
TIM8T = $295
good = $80              ; which boxes: three bytes, as the playfield has them
spare = $90

        .segment "FIRST"        ; the first of two parts, that only says which it is
        .res $80, 0
mark:   .byte $5A
        .segment "FIRSTEND"
        .res 8, 0
        .byte 0, 0, 0, 0
        .word $F000, $F000

        .segment "CODE"
start:  sei
        cld
        ldx #$FF
        txs
        inx
        txa
clear:  sta $00,x
        inx
        bne clear
        lda #$F6                ; nothing's come up from the last time
        ; 0: its memory's seen as the stack too
        lda #$5A
        sta spare
        lda $0190
        cmp #$5A
        bne :+
        lda good
        ora #$10
        sta good
:       ; 1: a timer, of eights: after 10 of them it's past
        lda #10
        sta TIM8T
        lda INTIM
        cmp #9
        bne no1
        ldx #10
:       dex
        bne :-
        bit TIMINT
        bmi no1
        lda INTIM
        beq no1
        ldx #20
:       dex
        bne :-
        bit TIMINT
        bpl no1
        lda good
        ora #$40
        sta good
no1:    ; 2: the ball, moved one to the right, is on the player's one dot
        lda #$80
        sta GRP0
        lda #2
        sta ENABL
        lda #0
        sta VBLANK
        sta WSYNC
        sta RESP0
        sta RESBL
        lda #$F0
        sta HMBL
        jsr moved
        sta CXCLR
        sta WSYNC
        sta WSYNC
        bit CXP0FB
        bvc :+
        lda good+1
        ora #$80
        sta good+1
:       ; 3: and one to the left it isn't
        lda #$10
        sta HMBL
        jsr moved
        sta CXCLR
        sta WSYNC
        sta WSYNC
        bit CXP0FB
        bvs :+
        lda good+1
        ora #$20
        sta good+1
:       ; 4: the playfield is, when it's the leftmost of it
        lda #$10
        sta PF0
        sta CXCLR
        sta WSYNC
        sta WSYNC
        bit CXP0FB
        bpl :+
        lda good+1
        ora #$08
        sta good+1
:       lda #0
        sta PF0
        sta GRP0
        sta ENABL
        ; 5: the switches, with none of them pressed
        lda SWCHB
        and #$0B
        cmp #$0B
        bne :+
        lda SWCHA
        cmp #$FF
        bne :+
        lda good+1
        ora #$02
        sta good+1
:       ; 6: the other part of the cartridge
        ldx #end - from
:       lda from,x
        sta $A0,x
        dex
        bpl :-
        jsr $A0
        cmp #$5A
        bne :+
        lda good+2
        ora #$01
        sta good+2
:       lda #4
        sta AUDC0
        lda #17
        sta AUDF0
        lda #15
        sta AUDV0

frame:  lda #2
        sta VBLANK
        sta VSYNC
        sta WSYNC
        sta WSYNC
        sta WSYNC
        lda #0
        sta VSYNC
        lda good+2              ; 7: the buttons
        and #$01
        bit INPT4
        bmi :+
        ora #$04
:       bit INPT5
        bmi :+
        ora #$10
:       sta good+2
        ldx #30
        jsr wait
        lda #0
        sta VBLANK
        sta COLUPF
        lda #$0E
        sta COLUBK
        lda good
        sta PF0
        lda good+1
        sta PF1
        lda good+2
        sta PF2
        ldx #20
        jsr wait
        lda #0
        sta PF0
        sta PF1
        sta PF2
        ldx #100
        jsr wait
        ldy #20
bars:   sta WSYNC
        lda #$0E
        sta COLUBK
        lda #$44
        ldx #$88
        nop
        nop
        nop
        nop
        nop
        nop
        sta COLUBK
        nop
        nop
        stx COLUBK
        lda #$C6
        nop
        sta COLUBK
        nop
        nop
        nop
        lda #$0E
        sta COLUBK
        dey
        bne bars
        ldx #50
        jsr wait
        lda #2
        sta VBLANK
        ldx #35
        jsr wait
        jmp frame

moved:  sta WSYNC
        sta HMOVE
        sta WSYNC
        sta HMCLR
        rts
wait:   sta WSYNC
        dex
        bne wait
        rts
from:   bit $FFF8
        lda $F080
        bit $FFF9
        rts
end:
        .segment "END"
        .res 8, 0
        .byte 0, 0, 0, 0
        .word start, start
