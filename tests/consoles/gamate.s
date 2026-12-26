; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Checks the Gamate. A box for each check along the top: black for right, lighter for wrong.
; ca65 gamate.s && ld65 -C gamate.cfg gamate.o -o gamate.gam
        .setcpu "65C02"
irqs = $20
n = $21
result = $30            ; 8 of them
        .segment "HEAD"
        .word 0         ; the start-up ROM's check: ours doesn't look
        .byte 0,0,0
        .byte "COPYRIGHT BIT CORPORATION", 0, 0
        .segment "JUMPS"
        jmp reset
        jmp nmi
        jmp irq
        .segment "CODE"
reset:  ldx #0
zero:   stz $20,x
        inx
        cpx #$40
        bne zero
        ; 0: banks at A000 and C000
        lda #2
        sta $C000
        lda $A000
        cmp #$A2
        bne b1
        lda $DFFF
        cmp #$D2
        bne b1
        lda #3
        sta $C000
        lda $A000
        cmp #$A3
        bne b1
        inc result
b1:     ; 1: the screen's memory reads back, and steps on by itself
        stz $5001
        ldx #0
        ldy #$FE
        jsr goto
        lda #$12
        sta $5007
        lda #$34
        sta $5007
        ldx #0
        jsr goto
        lda $5006
        cmp #$12
        bne b2
        lda $5006
        cmp #$34
        bne b2
        inc result+1
b2:     ; 2: and the other plane is apart
        ldx #$80
        jsr goto
        lda $5006
        bne b3
        inc result+2
b3:     ; 3: interrupts, as the cartridge's own
        lda #1
        sta $0C
        cli
w3:     lda irqs
        cmp #5
        bne w3
        inc result+3
        ; 4: the start-up ROM counts them too
        lda $0B
        cmp #5
        bcc b5
        inc result+4
b5:     ; 5: memory repeats every 1 KB
        lda #$77
        sta $0350
        lda $1F50
        cmp #$77
        bne b6
        inc result+5
b6:     ; 6: the 65C02's own instructions
        lda #$0F
        ldx #$33
        phx
        ply
        cpy #$33
        bne b7
        sta n
        lda #$F0
        tsb n
        lda n
        inc a
        bne b7
        inc result+6
b7:     ; four shades along the bottom: plane 1 has every other bar, plane 2 every other pair
        lda #$40        ; downwards
        sta $5001
        ldx #0
bars:   ldy #130
        jsr goto
        txa
        and #1
        beq p1
        lda #$FF
p1:     jsr down
        txa
        pha
        ora #$80
        tax
        ldy #130
        jsr goto
        pla
        tax
        and #2
        beq p2
        lda #$FF
p2:     jsr down
        inx
        cpx #20
        bne bars
        lda #$3E        ; a tone on the left: 1108250 / 16 / 79 = 877 Hz
        sta $4007
        lda #79
        sta $4000
        stz $4001
        lda #15
        sta $4008
loop:   ldx #0          ; 7: the A button
        lda $4400
        cmp #$EF
        bne no
        inx
no:     stx result+7
        jsr boxes
        bra loop
goto:   stx $5004
        sty $5005
        rts
down:   ldy #16
d1:     sta $5007
        dey
        bne d1
        rts
boxes:  ldx #0
bx:     txa             ; a box is 8 dots wide in 16
        asl a
        phx
        pha
        lda result,x
        tax
        lda dark,x
        sta n
        plx
        ldy #8
        jsr goto
        lda n
        jsr down
        txa
        ora #$80
        tax
        ldy #8
        jsr goto
        lda #$FF
        jsr down
        plx
        inx
        cpx #8
        bne bx
        rts
dark:   .byte $00,$FF
nmi:    rts
irq:    inc irqs
        rts
        .segment "B1"
        .byte $A1
        .segment "B2"
        .byte $A2
        .segment "B2E"
        .byte $D2
        .segment "B3"
        .byte $A3
