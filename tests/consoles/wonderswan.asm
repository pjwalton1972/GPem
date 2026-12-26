; SPDX-License-Identifier: GPL-3.0-or-later
; Copyright (C) 2026 Pete Walton
; Our own test cartridge for the WonderSwan, and with COLOUR for the Color: checks things, and draws a box for each
; that's right. Then the A button's, four shades, and an 880 Hz note on the left. It counts its starts in what it keeps.
	cpu 186
	bits 16
	org 0
MAP equ 0x1800
WAVE equ 0x1000
SEEN equ 0x500		; what the interrupts have done: vertical blanks, then timers

start:	cli
	cld
	xor ax, ax
	mov ss, ax
	mov es, ax
	mov sp, 0x2000
	mov ax, 0xFF00
	mov ds, ax
%ifdef COLOUR
	mov al, 0x80			; its colour mode, of four colours
	out 0x60, al
	mov si, colours
	mov di, 0xFE00
	mov cx, 4
	rep movsw
%endif
	xor ax, ax
	mov di, SEEN
	mov cx, (0x1F00 - SEEN) / 2
	rep stosw
	mov si, tiles
	mov di, 0x2000
	mov cx, 32
	rep movsw
	mov ax, 0xFA50			; white, two greys, black
	out 0x1C, ax
	mov ax, 0x3210
	out 0x20, ax
	mov al, MAP >> 11
	out 0x07, al
	xor ax, ax
	out 0x10, ax
	mov al, 1
	out 0x00, al
	out 0x14, al
; Interrupts
	mov word [es:0x26 * 4], blank
	mov word [es:0x26 * 4 + 2], cs
	mov word [es:0x27 * 4], timer
	mov word [es:0x27 * 4 + 2], cs
	mov al, 0x20
	out 0xB0, al
	mov al, 0xFF
	out 0xB6, al
	mov ax, 10
	out 0xA4, ax
	mov al, 3
	out 0xA2, al
	mov al, 0xC0
	out 0xB2, al
	sti
; 0: sums
	mov ax, 1234
	mov bx, 56
	mul bx
	mov cx, 57
	div cx				; 69104 = 57 * 1212 + 20
	cmp ax, 1212
	jne .n0
	cmp dx, 20
	jne .n0
	mov ax, 0x0905
	aad
	cmp ax, 95
	jne .n0
	mov byte [es:MAP + 2 * 64], 1
.n0:
; 1: memory, a word at an odd place
	mov word [es:0x601], 0xA55A
	cmp byte [es:0x602], 0xA5
	jne .n1
	mov byte [es:MAP + 2 * 64 + 4], 1
.n1:
; 2 and 3: interrupts, one a picture and one every ten lines
	mov cx, 4
.wait:	hlt
	cmp [es:SEEN], cx
	jb .wait
	mov byte [es:MAP + 2 * 64 + 8], 1
	mov ax, [es:SEEN + 2]		; three pictures of 159 lines
	cmp ax, 46
	jb .n3
	cmp ax, 64
	ja .n3
	mov byte [es:MAP + 2 * 64 + 12], 1
.n3:
; 4: the line it's on
	in al, 2
	mov ah, al
.next:	in al, 2
	cmp al, ah
	je .next
	mov byte [es:MAP + 2 * 64 + 16], 1
; 5: what the cartridge keeps: a number that goes up each time
%ifdef COLOUR
	mov ax, 0x130			; in an EEPROM: let it be written
	mov bl, 0x40
	call keep
	mov ax, 0x180			; read
	mov bl, 0x10
	call keep
	in ax, 0xC4
	inc ax
	mov cx, ax
	out 0xC4, ax
	mov ax, 0x140			; write
	mov bl, 0x20
	call keep
	mov ax, 0x180
	mov bl, 0x10
	call keep
	in ax, 0xC4
	cmp ax, cx
%else
	mov ax, 0x1000			; in memory with a battery
	mov ds, ax
	inc word [0]
	mov ax, [0]
	mov bx, [0x8000]		; there are 32 KB, over and over
	push cs
	pop ds
	cmp ax, bx
%endif
	jne .n5
	mov byte [es:MAP + 2 * 64 + 20], 1
.n5:
; 6: the owner's name; and on the Color, copying
%ifdef COLOUR
	mov word [es:0x5000], 0
	mov ax, 0xF000 + tiles
	out 0x40, ax
	mov ax, 15
	out 0x42, ax
	mov ax, 0x5000
	out 0x44, ax
	mov ax, 32
	out 0x46, ax
	mov al, 0x80
	out 0x48, al
	cmp word [es:0x5010], 0xFFFF
	jne .n6
	mov ax, 0x19B0
%else
	mov ax, 0x1B0
%endif
	out 0xBC, ax
	mov al, 0x10
	out 0xBE, al
.read:	in al, 0xBE
	test al, 1
	jz .read
	in ax, 0xBA
	cmp ax, 0x1315			; KI
	jne .n6
	mov byte [es:MAP + 2 * 64 + 24], 1
.n6:
; The shades
	mov di, MAP + 17 * 64
	mov cx, 20
	xor bx, bx
.shade:	mov al, [shades + bx]
	xor ah, ah
	stosw
	inc bx
	and bx, 3
	loop .shade
; The note
	mov di, WAVE
	mov cx, 4
	mov ax, 0xFFFF
	rep stosw
	mov cx, 4
	xor ax, ax
	rep stosw
	mov al, WAVE >> 6
	out 0x8F, al
	mov ax, 2048 - 109
	out 0x80, ax
	mov al, 0xF0
	out 0x88, al
	mov ax, 0x0901
	out 0x90, ax
; 7: the A button
.keys:	hlt
	mov al, 0x40
	out 0xB5, al
	nop
	in al, 0xB5
	mov ah, 2
	test al, 4
	jz .up
	mov ah, 1
.up:	mov [es:MAP + 2 * 64 + 28], ah
	jmp .keys

blank:	push ax
	inc word [es:SEEN]
	mov al, 0x40
	out 0xB6, al
	pop ax
	iret
timer:	push ax
	inc word [es:SEEN + 2]
	mov al, 0x80
	out 0xB6, al
	pop ax
	iret

%ifdef COLOUR
keep:	out 0xC6, ax
	mov al, bl
	out 0xC8, al
.busy:	in al, 0xC8
	test al, 2
	jz .busy
	ret
colours: dw 0xFFF, 0x4AF, 0xA24, 0x000
%endif
tiles:	times 8 dw 0
	times 8 dw 0xFFFF
	times 8 dw 0x00FF
	times 8 dw 0xFF00
shades:	db 0, 2, 3, 1

	times 0xFF0 - ($ - $$) db 0xFF
	jmp 0xFF00:start
	db 0
%ifdef COLOUR
	db 0, 1, 1, 0, 0, 0x10, 4, 0
%else
	db 0, 0, 1, 0, 0, 0x02, 4, 0
%endif
	dw 0				; the sum of all the rest, put in by build.sh
