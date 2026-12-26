; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Stands in for the Gamate's 4 KB start-up ROM: enough of it to start a cartridge and pass on the
; interrupts. Written from what cartridges need (as cc65's Gamate library records it).
; ca65 gamate_bios.s && ld65 -C gamate_bios.cfg gamate_bios.o -o gamate_bios.bin
        .setcpu "65C02"
count   = $0B           ; goes up with each interrupt
cart_on = $0C           ; the cartridge wants its interrupts
start   = $6020         ; three jumps at the front of the cartridge
nmi     = $6023
irq     = $6026
        .segment "CODE"
reset:  sei
        cld
        ldx #$FF
        txs
        inx
        txa
clear:  sta $00,x       ; the zero page and all the rest of RAM
        sta $0100,x
        sta $0200,x
        sta $0300,x
        inx
        bne clear
        ldx #$0D        ; silence
quiet:  sta $4000,x
        dex
        bpl quiet
        lda #$3F
        sta $4007
        lda #0          ; a blank screen, scrolled to its top corner
        sta $5001
        sta $5002
        sta $5003
        ldx #0          ; both planes, one after the other
plane:  txa
        sta $5004
        lda #0
        sta $5005
        ldy #0
        lda #32
        sta $00
        lda #0
fill:   sta $5007
        iny
        bne fill
        dec $00
        bne fill
        txa
        bne done
        ldx #$80
        bra plane
done:   stz $00
        jmp start
on_irq: pha
        phy
        inc count
        lda cart_on
        beq @out
        jsr go_irq
@out:   ply
        pla
        rti
go_irq: jmp irq
on_nmi: pha
        lda cart_on
        beq @out
        jsr go_nmi
@out:   pla
        rti
go_nmi: jmp nmi
        .segment "VECTORS"
        .word on_nmi, reset, on_irq
