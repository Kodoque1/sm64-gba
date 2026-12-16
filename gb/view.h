/*
 * The Game Boy rung of the ladder: a ROM that only draws. See gb/view.c.
 */
#ifndef GB_VIEW_H
#define GB_VIEW_H

#ifdef __SDCC
typedef signed char s8;
typedef unsigned char u8;
typedef int s16;
typedef unsigned int u16;
typedef long s32;
typedef unsigned long u32;
#else
#include <stdint.h>
typedef int8_t s8;
typedef uint8_t u8;
typedef int16_t s16;
typedef uint16_t u16;
typedef int32_t s32;
typedef uint32_t u32;
#endif

/* The picture: 160 x 96 pixels, 20 x 12 tiles, 4 shades. In memory it is the
 * tiles' own format with the tiles numbered down the columns, so a column of
 * the picture is 192 consecutive bytes (2 per pixel row). */
#define V_W 160
#define V_H 96
#define V_COLS 20
#define V_FB_BYTES 3840
#define V_LEVELS 13 /* 4 shades and 3 dithered steps between each pair */

#define V_MAX_VERTS 704
#define V_MAX_TRIS 1104

/* A level's bank (written by gb/gb_pack.c from the import, bank 2 + level):
 *   0  u16 vertices, u16 triangles
 *   6  16 sky levels, top to bottom
 *  22  192: the GBA palette index of a triangle (colour + fog band) -> level
 * 216  vertices: s16 x, y, z
 * then triangles: u16 a, b, c; u8 colour, flags (as struct ImpTri) */
#define LV_SKY 6
#define LV_LUT 22
#define LV_VERTS 216
#define LV_FIRST_BANK 2
#define LV_FLAG_DECAL 1
#define LV_FLAG_DOUBLE 2

/* Mario's bank (the imported low-poly model, bank 6):
 *   0  u8 vertices, u8 triangles
 *   4  vertices: s16 x, y, z in their part's own coordinates; u8 part; u8 0
 * then triangles: u8 a, b, c; u8 grey level */
#define MR_BANK 6
#define MR_VERTS 4
#define MR_MAX_VERTS 160
#define MR_MAX_TRIS 240

extern u8 gLevelBank;
void lv_copy(u16 ofs, u8 *dst, u8 n);
void vram_blit(void);

extern const s16 gSinQ8[1024];            /* sine, 1024 steps a turn, times 256 */
extern const u8 gPat[V_LEVELS][4];        /* [level][2 * (row & 1) + bit plane]: a byte of 8 pixels */

struct MailState;
struct MailPose;
void view_init(void);
void view_frame(const struct MailState *s, const struct MailPose *pose);

#ifndef __SDCC
extern u8 gHostFb[V_FB_BYTES];
extern u8 gHostLabel[V_W * V_H];
#endif

#endif
