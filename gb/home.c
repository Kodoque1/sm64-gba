/*
 * The part of the Game Boy view ROM that must sit in the first 16 KB of the
 * cartridge (always mapped): it switches the upper 16 KB to a level's bank,
 * so nothing it runs may live there. Linked first; the Makefile checks where
 * it ended up.
 */
#include "view.h"

#define MBC_ROM_BANK (*(volatile u8 *) 0x2000)

u8 gLevelBank;

/* n bytes of the current level's data, from offset ofs of its bank */
void lv_copy(u16 ofs, u8 *dst, u8 n) {
    const u8 *src = (const u8 *) (0x4000 + ofs);
    MBC_ROM_BANK = gLevelBank;
    do {
        *dst++ = *src++;
    } while (--n);
    MBC_ROM_BANK = 1;
}

/* The finished picture, from the back buffer in cartridge RAM to the tiles
 * in video RAM. Video RAM cannot be written while the screen is drawing a
 * line (mode 3), so each byte waits for the gap after a line or between
 * frames: about 560 bytes a frame, 7 frames for the whole picture. Seen as
 * the last mode-0 moment, the write still lands 8 cycles later, inside the
 * 20 cycles of mode 2 that follow, when video RAM is still open. */
void vram_blit(void) __naked {
    __asm
    ld hl, #0xA000
    ld de, #0x8000
    ld bc, #3840
00001$:
    ld a, (#0xFF41)
    and a, #2
    jr nz, 00001$
    ld a, (hl+)
    ld (de), a
    inc de
    dec bc
    ld a, b
    or a, c
    jr nz, 00001$
    ret
    __endasm;
}
