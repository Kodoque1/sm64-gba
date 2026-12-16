; Start-up for the Game Boy view ROM (gb/view.c). The cartridge header's logo
; and checksums are filled in by makebin when the ROM is built.
	.module crt0
	.globl _main
	.globl s__INITIALIZER
	.globl s__INITIALIZED
	.globl l__INITIALIZER

	.area _HEADER (ABS)
	.org 0x40		; interrupts are never enabled; the vectors just return
	reti
	.org 0x48
	reti
	.org 0x50
	reti
	.org 0x58
	reti
	.org 0x60
	reti
	.org 0x100
	nop
	jp init
	.org 0x150
init:
	di
	ld sp, #0xE000
	call gsinit
	call _main
1$:
	halt
	nop
	jr 1$

	.area _HOME
	.area _CODE
	.area _INITIALIZER
	.area _GSINIT
gsinit::
	ld bc, #l__INITIALIZER
	ld a, b
	or a, c
	jr z, 3$
	ld de, #s__INITIALIZED
	ld hl, #s__INITIALIZER
2$:
	ld a, (hl+)
	ld (de), a
	inc de
	dec bc
	ld a, b
	or a, c
	jr nz, 2$
3$:
	.area _GSFINAL
	ret

	.area _DATA
	.area _INITIALIZED
	.area _BSEG
	.area _BSS
	.area _HEAP
