; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the PC Engine: a black box for each thing that works, four shades, and a note.  The eighth box
; is for button I.  Built by build.sh, with cc65's assembler.
        .setcpu "HuC6280"
vdc     = $0000
vce     = $0400
frames  = $2000
rasters = $2001
ticks   = $2002
which   = $2003
pointer = $2004
buffer  = $2200

.macro  reg number, value       ; one of the picture's registers
        st0 #number
        st1 #<(value)
        st2 #>(value)
.endmacro

.segment "BANK1"
        .res $1FFF, $FF
        .byte $A1
.segment "BANK2"
        .res $1FFF, $FF
        .byte $A2
.segment "BANK3"
        .res $1FFF, $FF
        .byte $A3

.segment "CODE"
reset:  sei
        csh
        cld
        lda #$FF
        tam #1
        lda #$F8
        tam #2
        ldx #$FF
        txs
        stz $2000
        tii $2000, $2001, $1FFF - $100
        lda #7
        sta $1402
        ; the picture: 256 across, 240 down
        ldy #0
:       lda setup,y
        sta a:vdc
        lda setup+1,y
        sta a:vdc+2
        lda setup+2,y
        sta a:vdc+3
        iny
        iny
        iny
        cpy #(ended - setup)
        bne :-
        stz vce
        ; the screen, all of tile 256, which is empty
        reg 0, 0
        st0 #2
        ldx #4
        ldy #0
:       st1 #$00
        st2 #$01
        iny
        bne :-
        dex
        bne :-
        ; tiles 256 to 259, each of one colour, and a sprite after them
        reg 0, $1000
        st0 #2
        ldy #0
:       tya
        lsr
        lsr
        lsr
        and #15
        tax
        lda low,x
        sta a:vdc+2
        lda high,x
        sta a:vdc+3
        iny
        bne :-
        ; colours
        stz vce+2
        stz vce+3
        tia colours, vce+4, 8
        lda #1
        sta vce+3
        stz vce+2
        tia colours, vce+4, 8
        ; four shades, on the 18th row
        reg 0, 17*32
        st0 #2
        ldx #0
:       txa
        and #3
        sta a:vdc+2
        st2 #$01
        inx
        cpx #20
        bne :-
        ; the note
        stz $0800
        lda #$FF
        sta $0801
        stz $0804
        ldx #0
        lda #31
:       sta $0806
        inx
        cpx #16
        bne :-
        lda #0
:       sta $0806
        inx
        cpx #32
        bne :-
        lda #127
        sta $0802
        stz $0803
        lda #$FF
        sta $0805
        lda #$9F
        sta $0804
        stz which
        ; 0: banks
        lda #2
        tam #4
        lda $5FFF
        cmp #$A2
        bne :+
        lda #3
        tam #4
        lda $5FFF
        cmp #$A3
        bne :+
        jsr box
:       inc which
        ; 1: blocks: a copy, down and back
        tii reset, buffer, 64
        tdd buffer+63, buffer+127, 64
        ldy #63
:       lda buffer+64,y
        cmp reset,y
        bne :+
        dey
        bpl :-
        jsr box
:       inc which
        ; 2: the picture's memory reads back
        reg 0, $2000
        reg 2, $A55A
        reg 1, $2000
        st0 #2
        lda a:vdc+2
        cmp #$5A
        bne :+
        lda a:vdc+3
        cmp #$A5
        bne :+
        jsr box
:       inc which
        ; 3: the frame's interrupt
        lda a:vdc
        lda #5
        sta $1402
        cli
        reg 5, $00C8
        jsr wait
        jsr wait
        jsr box
        inc which
        ; 4: a line's
        reg 6, 64+100
        reg 5, $00CC
        jsr wait
        jsr wait
        lda rasters
        beq :+
        jsr box
:       inc which
        reg 5, $00C8
        ; 5: the timer's
        lda #3
        sta $0C00
        lda #1
        sta $0C01
        sta $1402
        jsr wait
        lda #5
        sta $1402
        stz $0C01
        lda ticks               ; 1.8 thousand a second: near enough thirty
        cmp #20
        bcc :+
        cmp #60
        bcs :+
        jsr box
:       inc which
        ; 6: a copy within the picture's memory, and its interrupt left off
        reg 0, $2100
        reg 2, $1234
        reg 15, 0
        reg 16, $2100
        reg 17, $2200
        reg 18, 0
        jsr wait
        reg 1, $2200
        st0 #2
        lda a:vdc+2
        ldx a:vdc+3
        cmp #$34
        bne :+
        cpx #$12
        bne :+
        jsr box
:       inc which
        ; how often it's been on, in the memory that's kept
        lda #$F7
        tam #4
        inc $4010
        bne :+
        inc $4011
:       ; 7: button I, while it's held
again:  jsr wait
        lda #1
        sta $1000
        lda #3
        sta $1000
        stz $1000
        pha
        pla
        lda $1000
        eor #1
        and #1
        jsr some
        lda #1                  ; and the second player's, in the ninth
        sta $1000
        stz $1000
        pha
        pla
        lda $1000
        eor #1
        and #1
        inc which
        jsr some
        dec which
        bra again

wait:   lda frames
:       cmp frames
        beq :-
        rts
box:    lda #1
some:   sei
        pha
        st0 #0
        lda which
        asl
        clc
        adc #64
        sta a:vdc+2
        st2 #0
        st0 #2
        pla
        sta a:vdc+2
        st2 #1
        cli
        rts
irq1:   pha
        lda a:vdc
        bit #$20
        beq :+
        inc frames
:       bit #$04
        beq :+
        inc rasters
:       pla
        rti
timer:  sta $1403
        inc ticks
        rti
none:   rti

low:    .byte 0, 0, $FF, 0, 0, 0, $FF, 0, 0, 0, 0, 0, 0, 0, 0, 0
high:   .byte 0, 0, 0, 0, $FF, 0, $FF, 0, 0, 0, 0, 0, 0, 0, 0, 0
colours: .word $1FF, 0, $092, $124
setup:  .byte 5, 0, 0, 6, 0, 0, 7, 0, 0, 8, 0, 0, 9, 0, 0, 10, 2, 2, 11, $1F, 4, 12, 2, $0F, 13, $EF, 0, 14, 3, 0, 15, 0, 0
ended:
.segment "VECTORS"
        .word none, irq1, timer, none, reset
