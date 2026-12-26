; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the Supervision. A box for each check along the top: black for right, grey for wrong.
; ca65 supervision.s && ld65 -C supervision.cfg supervision.o -o supervision.sv
        .setcpu "65C02"
ptr = $00
col = $02
nmis = $04
timers = $05
dmas = $06
result = $10            ; 8 of them
        .segment "B0"
        .byte $A0
        .segment "B1"
        .byte $A1
        .segment "B2"
        .byte $A2
samples:.repeat 256, i  ; a square wave, for the DMA
        .byte (i / 8 & 1) * $FF
        .endrepeat
        .segment "CODE"
reset:  sei
        cld
        ldx #$FF
        txs
        ldx #0
zero:   stz $00,x
        inx
        bne zero
        lda #$A0        ; 160 dots wide
        sta $2000
        sta $2001
        stz $2002
        stz $2003
        stz ptr         ; clear the screen
        lda #$40
        sta ptr+1
        lda #0
        tay
clear:  sta (ptr),y
        iny
        bne clear
        inc ptr+1
        ldx ptr+1
        cpx #$60
        bne clear
        lda #$09        ; screen and NMI on, bank 0
        sta $2026
        ; 0: banks
        lda $8000
        cmp #$A0
        bne b1
        lda #$29
        sta $2026
        lda $8000
        cmp #$A1
        bne b1
        lda #$49
        sta $2026
        lda $8000
        cmp #$A2
        bne b1
        inc result
b1:     ; 1: the screen's memory reads back, at both ends
        lda #$5A
        sta $4000+$1F00
        lda $5F00
        cmp #$5A
        bne b2
        stz $5F00
        inc result+1
b2:     ; 2: NMI
        lda nmis
w:      cmp nmis
        beq w
        inc result+2
        ; 3: the timer: one frame's worth is one frame
        lda #$0B
        sta $2026
        cli
        lda $2024
        lda nmis
w1:     cmp nmis
        beq w1
        stz $2023       ; 256 x 256 clocks
        ldx nmis
w3:     lda timers
        beq w3
        sec
        txa
        sbc nmis
        beq okt         ; just before or just after the next
        cmp #$FF
        bne b4
okt:    lda timers
        cmp #1
        bne b4
        inc result+3
b4:     ; 4: DMA sound finishes, and tells: 32 samples of the bank's square wave
        lda #$0D
        sta $2026
        lda #<samples
        sta $2018
        lda #>samples
        sta $2019
        lda #1
        sta $201A
        lda #$2C        ; bank 2, both sides, fastest
        sta $201B
        lda #$80
        sta $201C
w4:     lda dmas
        beq w4
        inc result+4
        ; 5: nothing left waiting
        lda $2027
        and #3
        bne b6
        inc result+5
b6:     ; 6: the 65C02's own instructions
        lda #$0F
        ldx #$33
        phx
        ply
        cpy #$33
        bne b7
        sta $20
        lda #$F0
        tsb $20
        lda $20
        inc a
        bne b7
        inc result+6
b7:     sei
        lda #$09
        sta $2026
        ; four shades along the bottom, a dot's fine order in the row above
        ldx #0
bars:   txa
        lsr a
        lsr a
        lsr a
        and #3
        tay
        lda shade,y
        .repeat 16, i
        sta $4000+$30*(140+i),x
        .endrepeat
        lda #$E4        ; dots 0 1 2 3
        sta $4000+$30*120,x
        inx
        cpx #40
        bne bars
        lda #142        ; a tone: 125000 / 142 = 880 Hz, half and half, volume 10
        sta $2010
        sta $2014
        stz $2011
        stz $2015
        lda #$6A
        sta $2012
        lda #$65        ; the left at half that
        sta $2016
loop:   ldx #0          ; 7: the A button
        lda $2020
        cmp #$DF
        bne no
        inx
no:     stx result+7
        jsr boxes
        bra loop
boxes:  ldx #0
bx:     txa             ; a box is 16 dots wide in 20
        asl a
        asl a
        adc bxs,x
        tay
        lda result,x
        beq grey
        lda #$FF
        bra put
grey:   lda #$55
put:    .repeat 16, i
        sta $4000+$30*(8+i)+0,y
        sta $4000+$30*(8+i)+1,y
        sta $4000+$30*(8+i)+2,y
        .endrepeat
        inx
        cpx #8
        beq bxe
        jmp bx
bxe:    rts
bxs:    .byte 0,1,2,3,4,5,6,7
shade:  .byte $00,$55,$AA,$FF
nmi:    inc nmis
        rti
irq:    pha
        lda $2027
        lsr a
        bcc notime
        inc timers
        bit $2024
notime: lda $2027
        and #2
        beq nodma
        inc dmas
        bit $2025
nodma:  pla
        rti
        .segment "VECTORS"
        .word nmi, reset, irq
