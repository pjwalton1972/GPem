; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the Super Nintendo: a black box for each thing that works, four shades, and a note.  The eighth box
; is for button A, and the ninth for the second player's.  Built by build.sh, with cc65's assembler.
        .setcpu "65816"
        .smart -
which   = $00                   ; which box, as a place in the map
nmis    = $02
MAP     = $0400

.macro  set where, value
        lda #value
        sta where
.endmacro

.segment "CODE"
reset:  sei
        clc
        xce
        rep #$38                ; everything wide, and no decimals
        .a16
        .i16
        ldx #$1FFF
        txs
        lda #0
        tcd
        sep #$20
        .a8
        phk
        plb
        stz $4200
        stz $420C
        set $2100, $80
        ldx #$0032              ; the picture's registers, all nothing
:       stz $2101,x
        stz $2101,x
        dex
        bne :-
        stz $2101
        stz nmis
        set $2105, 0            ; four pictures of four colours; we use the first
        set $2107, $04
        set $210B, $01
        set $212C, $01
        set $2130, $30
        ; its colours
        stz $2121
        ldx #0
:       lda colours,x
        sta $2122
        inx
        cpx #8
        bne :-
        ; the map, all of tile 0
        set $2115, $80
        ldx #MAP
        stx $2116
        ldx #$0400
:       stz $2118
        stz $2119
        dex
        bne :-
        ; four tiles, by DMA
        ldx #$1000
        stx $2116
        ldx #tiles
        jsr dma
        ldx #MAP + 2 * 32
        stx which

        ; 0: its memory's in three places
        set $7E0110, $5A
        stz $2183
        ldx #$0111
        stx $2181
        set $2180, $A5
        ldx $0110
        cpx #$A55A
        bne :+
        jsr box
:       jsr next
        ; 1: multiplying and dividing
        set $4202, 200
        set $4203, 201
        nop
        nop
        nop
        nop
        ldx $4216
        cpx #40200
        bne :+
        ldx #50000
        stx $4204
        set $4206, 123
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        ldx $4214
        cpx #406
        bne :+
        ldx $4216
        cpx #62
        bne :+
        jsr box
:       jsr next
        ; 2: what the DMA put there
        ldx #$1008
        stx $2116
        ldx $2139
        ldx $2139               ; the one after what's been fetched
        cpx #$00FF
        bne :+
        jsr box
:       jsr next
        ; 3: told of three pictures' ends
        set $4200, $80
:       lda nmis
        cmp #3
        bcc :-
        stz $4200
        jsr box
        jsr next
        ; 4: something changed part of the way down by itself
        stz $211B
        set $211B, 1
        stz $4300
        set $4301, $1C
        ldx #downwards
        stx $4302
        stz $4304
:       lda $4212
        bpl :-                  ; starting in the blank
        set $420C, 1
:       lda $4212
        bmi :-
        ldx #60
        jsr toLine
        ldx $2135
        cpx #3
        php
        ldx #160
        jsr toLine
        ldx $2135
        plp
        bne :+
        cpx #5
        bne :+
        jsr box
:       stz $420C
        jsr next
        ; 5: the other processor's there, and has our program
        jsr sound
        set $2140, $55
        ldx #0
:       lda $2140
        cmp #$AA
        beq :+
        dex
        bne :-
        bra :++
:       jsr box
:       jsr next
        ; 6: an alarm for one line, and which line it was
        ldx #100
        stx $4209
        lda $4211
        set $4200, $20
:       lda $4211
        bpl :-
        lda $2137
        lda $213F
        lda $213D
        cmp #100
        bne :+
        jsr box
:       stz $4200
        ; what's kept goes up by one each time
        rep #$20
        .a16
        lda $700000
        inc a
        sta $700000
        ; four shades
        ldx #MAP + 17 * 32
        stx $2116
        ldy #0
:       tya
        and #31
        tax
        sep #$20
        .a8
        lda shades,x
        sta $2118
        stz $2119
        rep #$20
        .a16
        iny
        cpy #64
        bne :-
        sep #$20
        .a8
        set $4200, $81
        set $2100, $0F
forever:
        wai
        bra forever

; Waits for line X
toLine: stx $04
:       lda $2137
        lda $213F
        lda $213D
        xba
        lda $213D
        and #1
        xba
        rep #$20
        .a16
        cmp $04
        sep #$20
        .a8
        bne :-
        rts

box:    ldx which
        stx $2116
        ldx #1
        stx $2118
        rts
next:   ldx which
        inx
        inx
        stx which
        rts

; 64 bytes from X to the picture's memory
dma:    set $4310, 1
        set $4311, $18
        stx $4312
        stz $4314
        ldx #64
        stx $4315
        set $420B, 2
        rts

nmi:    rep #$30
        .a16
        .i16
        pha
        phx
        sep #$20
        .a8
        lda $4210
        inc nmis
        lda $2100
        lda $4200
        lda nmis
        cmp #4
        bcc @out                ; still checking
        ldx #MAP + 2 * 32 + 14
        stx $2116
:       lda $4212
        lsr a
        bcs :-
        stz $2119
        lda $4218               ; A's the top bit of the low half
        asl a
        lda #0
        rol a
        ldx #MAP + 2 * 32 + 14
        stx $2116
        sta $2118
        stz $2119
        lda $421A
        asl a
        lda #0
        rol a
        ldx #MAP + 2 * 32 + 16
        stx $2116
        sta $2118
        stz $2119
@out:   rep #$30
        .a16
        plx
        pla
        rti
        .a8

; Gives the sound's processor its program, the way that it asks
sound:  ldx #$BBAA
:       cpx $2140
        bne :-
        ldx #$0200
        stx $2142
        set $2141, 1
        set $2140, $CC
:       cmp $2140
        bne :-
        ldx #0
@each:  lda program,x
        sta $2141
        txa
        sta $2140
:       cmp $2140
        bne :-
        inx
        cpx #programmed - program
        bne @each
        ldy #$0200
        sty $2142
        stz $2141
        inc a
        inc a
        inc a
        ora #1
        sta $2140
:       cmp $2140
        bne :-
        rts

.macro  dsp register, value     ; mov $F2, #register; mov $F3, #value
        .byte $8F, register, $F2, $8F, value, $F3
.endmacro
program:
        dsp $6C, $20            ; going, and with no echoes
        dsp $0C, $7F
        dsp $1C, $7F
        dsp $2C, 0
        dsp $3C, 0
        dsp $5C, 0
        dsp $2D, 0
        dsp $3D, 0
        dsp $4D, 0
        dsp $5D, 3              ; where the list of sounds is
        dsp $00, $60
        dsp $01, $60
        dsp $02, <1802          ; 880 a second
        dsp $03, >1802
        dsp $04, 0
        dsp $05, 0
        dsp $07, $7F
        dsp $4C, 1
        .byte $E4, $F4          ; mov a, $F4
        .byte $48, $FF          ; eor a, #$FF
        .byte $C4, $F4          ; mov $F4, a
        .byte $2F, 256 - 8      ; bra back
        .res $100 - (* - program), 0
        .word $0304, $0304
        .byte $C3, $77, $77, $77, $77, $99, $99, $99, $99
programmed:

colours: .word $7FFF, $0000, $56B5, $294A
tiles:  .res 16, 0
        .repeat 8
        .byte $FF, 0
        .endrepeat
        .repeat 8
        .byte 0, $FF
        .endrepeat
        .res 16, $FF
shades: .byte 0, 0, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3
        .res 12, 0
downwards: .byte 100, 3, 1, 5, 0
nothing: rti

.segment "HEADER"
        .byte "KILOBYTE TEST        "
        .byte $20, 2, 5, 1, 1, 0, 0
        .word 0, 0              ; build.sh puts the check here
        .word 0, 0, nothing, nothing, nothing, nmi, nothing, nothing
        .word 0, 0, nothing, nothing, nothing, nothing, reset, nothing
