/*
 * The Game Boy view ROM's arithmetic in assembly: the profile
 * (make gb-profile) showed over half of a picture's time in the compiler's
 * general 16- and 32-bit multiply and divide. Each routine here does exactly
 * what its C twin in gb/view.c does (the host build uses the twins; the ROM
 * tests all of them against the twins when it starts, and the pictures are
 * compared pixel for pixel).
 *
 * Arguments and results travel in globals, so nothing here depends on the
 * compiler's calling convention.
 */
#include "view.h"

s16 gMA, gMQ, gMR;       /* mulq8_asm: gMR = (gMA * gMQ) >> 8 toward zero, gMQ in [-256, 256] */
u16 gDN, gDD;            /* udiv7_asm: gDQ = gDN * 128 / gDD to nearest, 127 if gDN >= gDD */
u8 gDQ;
u16 gFA, gFB, gFR;       /* udivf_asm: gFR = gFA * 65536 / gFB (gFA < gFB); umulhi_asm: gFR = (gFA * gFB) >> 16 */
u8 gM8A, gM8B;           /* mul8_asm: gM8R = gM8A * gM8B */
u16 gM8R;

/* HL = H * E; uses B, D */
static void mul8(void) __naked {
    __asm
    ld d, #0
    ld l, d
    ld b, #8
00001$:
    add hl, hl
    jr nc, 00002$
    add hl, de
00002$:
    dec b
    jr nz, 00001$
    ret
    __endasm;
}

void mul8_asm(void) __naked {
    __asm
    ld a, (#_gM8A)
    ld h, a
    ld a, (#_gM8B)
    ld e, a
    call _mul8
    ld a, l
    ld (#_gM8R), a
    ld a, h
    ld (#_gM8R + 1), a
    ret
    __endasm;
}

void mulq8_asm(void) __naked {
    __asm
    ld hl, #_gMA
    ld a, (hl+)
    ld e, a
    ld d, (hl)
    ld hl, #_gMQ
    ld a, (hl+)
    ld c, a
    ld b, (hl)
    xor a, a            ; the sign of the result
    bit 7, b
    jr z, 00001$
    ld a, c
    cpl
    ld c, a
    ld a, b
    cpl
    ld b, a
    inc bc
    ld a, #1
00001$:
    bit 7, d
    jr z, 00002$
    push af
    ld a, e
    cpl
    ld e, a
    ld a, d
    cpl
    ld d, a
    inc de
    pop af
    xor a, #1
00002$:
    push af
    ld a, b
    or a, a
    jr z, 00003$
    ld h, d             ; times 256, shifted back: the number itself
    ld l, e
    jr 00005$
00003$:
    push de
    ld h, e
    ld e, c
    call _mul8          ; low byte times q
    ld a, h
    pop de
    push af
    ld h, d
    ld e, c
    call _mul8          ; high byte times q
    pop af
    add a, l
    ld l, a
    jr nc, 00005$
    inc h
00005$:
    pop af
    or a, a
    jr z, 00006$
    ld a, l
    cpl
    ld l, a
    ld a, h
    cpl
    ld h, a
    inc hl
00006$:
    ld a, l
    ld (#_gMR), a
    ld a, h
    ld (#_gMR + 1), a
    ret
    __endasm;
}

void udiv7_asm(void) __naked {
    __asm
    ld hl, #_gDD
    ld a, (hl+)
    ld e, a
    ld d, (hl)
    ld hl, #_gDN
    ld a, (hl+)
    ld h, (hl)
    ld l, a
    ld a, l
    sub a, e
    ld a, h
    sbc a, d
    jr c, 00001$
    ld a, #127
    jr 00009$
00001$:
    ld b, #8
    ld c, #0
00002$:
    add hl, hl
    sla c
    ld a, l
    sub a, e
    ld a, h
    sbc a, d
    jr c, 00003$
    ld a, l
    sub a, e
    ld l, a
    ld a, h
    sbc a, d
    ld h, a
    inc c
00003$:
    dec b
    jr nz, 00002$
    ld a, c
    add a, #1
    rra
00009$:
    ld (#_gDQ), a
    ret
    __endasm;
}

/* 8 steps of HL / DE, HL < DE: the quotient's next 8 bits in C, the remainder in HL */
static void div8(void) __naked {
    __asm
    ld b, #8
00001$:
    add hl, hl
    jr c, 00002$
    ld a, l
    sub a, e
    ld a, h
    sbc a, d
    jr c, 00003$
00002$:
    ld a, l
    sub a, e
    ld l, a
    ld a, h
    sbc a, d
    ld h, a
    scf
    jr 00004$
00003$:
    or a, a
00004$:
    rl c
    dec b
    jr nz, 00001$
    ret
    __endasm;
}

void udivf_asm(void) __naked {
    __asm
    ld hl, #_gFB
    ld a, (hl+)
    ld e, a
    ld d, (hl)
    ld hl, #_gFA
    ld a, (hl+)
    ld h, (hl)
    ld l, a
    call _div8
    ld a, c
    ld (#_gFR + 1), a
    call _div8
    ld a, c
    ld (#_gFR), a
    ret
    __endasm;
}

void umulhi_asm(void) __naked {
    __asm
    ld hl, #_gFB
    ld a, (hl+)
    ld c, a
    ld b, (hl)
    ld hl, #_gFA
    ld a, (hl+)
    ld e, a
    ld d, (hl)
    ld hl, #0
    ld a, #16
00001$:
    add hl, hl
    rl e
    rl d
    jr nc, 00002$
    add hl, bc
    jr nc, 00002$
    inc de
00002$:
    dec a
    jr nz, 00001$
    ld a, e
    ld (#_gFR), a
    ld a, d
    ld (#_gFR + 1), a
    ret
    __endasm;
}
