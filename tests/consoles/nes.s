; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the NES, on an MMC3 board with a battery: a black box for each thing that works, four shades,
; and a note.  The eighth box is for A.  Built by build.sh, with cc65's assembler.
frames = $10
lines  = $11
which  = $12
buttons = $13

.segment "HEADER"
        .byte "NES", $1A, 4, 1, $42, 0, 0, 0, 0, 0, 0, 0, 0, 0
.segment "BANK0"
        .res $1FFF, $FF
        .byte $A0
.segment "BANK1"
        .res $1FFF, $FF
        .byte $A1
.segment "BANK2"
        .res $1FFF, $FF
        .byte $A2
.segment "BANK3"
        .res $1FFF, $FF
        .byte $A3
.segment "BANK4"
        .res $1FFF, $FF
        .byte $A4
.segment "BANK5"
        .res $1FFF, $FF
        .byte $A5
.segment "BANK6"
        .res $1FFF, $FF
        .byte $A6

.segment "CODE"
reset:  sei
        cld
        ldx #$FF
        txs
        inx
        stx $2000
        stx $2001
        stx $4010
        stx frames
        stx lines
        stx $E000
        lda #$40
        sta $4017
:       bit $2002
        bpl :-
:       bit $2002
        bpl :-
        ldx #5              ; the picture's banks, in order
:       stx $8000
        lda chrs,x
        sta $8001
        dex
        bpl :-
        lda #$20            ; clear the screen
        sta $2006
        lda #0
        sta $2006
        ldx #8
        tay
:       sta $2007
        iny
        bne :-
        dex
        bne :-
        lda #$3F            ; colours
        sta $2006
        stx $2006
:       lda colours,x
        sta $2007
        inx
        cpx #32
        bne :-
        lda #$22            ; four shades, on the 19th row
        sta $2006
        lda #$40
        sta $2006
        ldx #0
:       txa
        and #3
        sta $2007
        inx
        cpx #32
        bne :-
        ; a sprite, over the second shade; and the rest out of the way
        ldx #0
        lda #$FF
:       sta $0200,x
        inx
        bne :-
        lda #146
        sta $0200
        lda #1
        sta $0201
        lda #0
        sta $0202
        lda #8
        sta $0203
        ; the note, on both
        lda #3
        sta $4015
        lda #$BF
        sta $4000
        sta $4004
        lda #8
        sta $4001
        sta $4005
        lda #126
        sta $4002
        sta $4006
        lda #0
        sta $4003
        sta $4007
        sta which
        ; 0 and 1: banks
        lda #6
        sta $8000
        lda #2
        sta $8001
        lda $9FFF
        cmp #$A2
        bne :+
        jsr box
:       inc which
        lda #7
        sta $8000
        lda #5
        sta $8001
        lda $BFFF
        cmp #$A5
        bne :+
        jsr box
:       inc which
        ; 2: the cartridge's memory, and a count of how often it's been on
        lda #$80
        sta $A001
        inc $6000
        bne :+
        inc $6001
:       lda #$5A
        sta $7FFF
        lda #$A5
        sta $7FFE
        lda $7FFF
        cmp #$5A
        bne :+
        jsr box
:       inc which
        ; 3: the picture's memory reads back, one behind
        lda #$27
        sta $2006
        lda #$00
        sta $2006
        lda #$3C
        sta $2007
        lda #$27
        sta $2006
        lda #$00
        sta $2006
        lda $2007
        lda $2007
        cmp #$3C
        bne :+
        jsr box
:       inc which
        ; 4: the frame's interrupt
        lda #$88            ; sprites from the other half, which is how the board counts lines
        sta $2000
        lda #$1E
        sta $2001
        jsr wait
        jsr wait
        lda frames
        beq :+
        jsr box
:       inc which
        ; 5: the cartridge's, after so many lines, before the sprite
        jsr wait
        lda #100
        sta $C000
        sta $C001
        sta $E000
        sta $E001
        cli
:       bit $2002           ; until the last frame's hit is forgotten
        bvs :-
:       bit $2002
        bvs :+
        lda frames
        cmp #20
        bcs done
        jmp :-
:       lda lines           ; hit: it should have come by now
        beq done
        jsr wait
        jsr box
        inc which
        ; 6: and that's a hit
        jsr wait
        jsr box
done:   sei
        sta $E000
        lda #7
        sta which
        ; 7: A, while it's held
again:  jsr wait
        lda #1
        sta $4016
        lsr
        sta $4016
        lda $4016
        and #1
        jsr some
        lda $4017           ; and the second player's, in the ninth
        and #1
        inc which
        jsr some
        dec which
        jmp again

wait:   lda frames          ; for the picture to be over
:       cmp frames
        beq :-
        rts
box:    lda #1
some:   pha
        lda #$20
        sta $2006
        lda which
        asl
        clc
        adc #$60
        sta $2006
        pla
        sta $2007
        lda #0
        sta $2005
        sta $2005
        rts
nmi:    pha
        inc frames
        lda #2
        sta $4014
        lda #0
        sta $2005
        sta $2005
        pla
        rti
irq:    pha
        inc lines
        sta $E000
        pla
        rti
chrs:   .byte 0, 2, 4, 5, 6, 7
colours:
        .repeat 8
        .byte $30, $0F, $00, $10
        .endrepeat
.segment "VECTORS"
        .word nmi, reset, irq
.segment "CHR"
        .res 16, 0
        .res 8, $FF
        .res 8, 0
        .res 8, 0
        .res 8, $FF
        .res 16, $FF
        .res $1000 - 64 + 16, 0
        .res 16, $FF
        .res $1000 - 32, 0
