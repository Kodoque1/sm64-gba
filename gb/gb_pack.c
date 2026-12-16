/*
 * Host tool for the Game Boy view ROM.
 *
 *   gb_pack tables OUT.c       the sine and dither tables (gb/view.h)
 *   gb_pack pack IN.gb OUT.gb  adds one bank per level to the linked ROM
 *
 * The levels are the import's (build/import/import_data.c, made from the
 * user's own ROM by tools/import_rom.py; this file is compiled with it). A
 * level's colours become grey levels by their lightness: level 0 is the
 * Game Boy's lightest shade, 12 its darkest.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gba.h"
#include "import.h"
#include "view.h"

/* How light a colour is: half its brightness as the eye weighs it, half its
 * strongest channel, so a saturated blue sky stays a light thing. */
static double lightness(unsigned rgb15) {
    double r = rgb15 & 31, g = (rgb15 >> 5) & 31, b = (rgb15 >> 10) & 31;
    double m = r > g ? (r > b ? r : b) : (g > b ? g : b);
    return (0.5 * (0.299 * r + 0.587 * g + 0.114 * b) + 0.5 * m) / 31.0;
}

/* Each level's own colours are spread over all the grey levels: half by where
 * a colour's lightness lies in the level's range, half by its rank among the
 * level's triangles (and its sky, counted as a sixth of them). Rank is what
 * keeps a level of near-whites, snow under a pale sky, from coming out as one
 * shade. */
static double sLo, sHi, sVal[1200], sWeight[1200];
static int sCount;

static u8 level_of(unsigned rgb15) {
    double x = lightness(rgb15), below = 0, same = 0, all = 0, y;
    int i;
    for (i = 0; i < sCount; i++) {
        all += sWeight[i];
        if (sVal[i] < x - 1e-9) below += sWeight[i];
        else if (sVal[i] < x + 1e-9) same += sWeight[i];
    }
    y = 0.5 * (x - sLo) / (sHi - sLo) + 0.5 * (below + 0.5 * same) / all;
    int l = (int) floor((V_LEVELS - 1) * (1.0 - y) + 0.5);
    return (u8) (l < 0 ? 0 : l > V_LEVELS - 1 ? V_LEVELS - 1 : l);
}

static void put16(u8 *p, unsigned v) {
    p[0] = (u8) v;
    p[1] = (u8) (v >> 8);
}

static int tables(const char *path) {
    /* ordered dither, 2 x 2: a pixel takes the next darker shade when the
     * level's fraction is above its cell's threshold */
    static const int thr[2][2] = { { 0, 2 }, { 3, 1 } };
    FILE *f = fopen(path, "w");
    int i, l, row, plane;
    if (f == NULL) return 1;
    fprintf(f, "/* made by gb/gb_pack.c */\n#include \"view.h\"\n\nconst s16 gSinQ8[1024] = {");
    for (i = 0; i < 1024; i++) {
        fprintf(f, "%s%d,", i % 16 ? " " : "\n    ", (int) floor(sin(i * 6.283185307179586 / 1024) * 256 + 0.5));
    }
    fprintf(f, "\n};\n\nconst u8 gPat[V_LEVELS][4] = {\n");
    for (l = 0; l < V_LEVELS; l++) {
        fprintf(f, "    {");
        for (row = 0; row < 2; row++) {
            for (plane = 0; plane < 2; plane++) {
                int x, byte = 0;
                for (x = 0; x < 8; x++) {
                    int shade = l / 4 + (l % 4 > thr[row][x & 1]);
                    if ((shade >> plane) & 1) byte |= 0x80 >> x;
                }
                fprintf(f, " 0x%02x,", byte);
            }
        }
        fprintf(f, " },\n");
    }
    fprintf(f, "};\n");
    fclose(f);
    return 0;
}

static int pack(const char *in, const char *out) {
    static u8 rom[8 * 0x4000];
    FILE *f = fopen(in, "rb");
    size_t got;
    unsigned sum = 0;
    int lv, i;
    if (f == NULL) return 1;
    got = fread(rom, 1, sizeof(rom), f);
    fclose(f);
    if (got < 0x8000) {
        fprintf(stderr, "gb_pack: %s is too short\n", in);
        return 1;
    }
    for (lv = 0; lv < 4; lv++) {
        const struct ImpLevel *L = &gImpLevels[lv];
        u8 *b = rom + (size_t) (LV_FIRST_BANK + lv) * 0x4000, *p;
        size_t size = LV_VERTS + (size_t) L->numVerts * 6 + (size_t) L->numTris * 8;
        if (L->numVerts > V_MAX_VERTS || L->numTris > V_MAX_TRIS || size > 0x4000) {
            fprintf(stderr, "gb_pack: level %d does not fit (%d vertices, %d triangles)\n", lv, L->numVerts, L->numTris);
            return 1;
        }
        memset(b, 0, 0x4000);
        sLo = 1.0;
        sHi = 0.0;
        sCount = 0;
        for (i = 0; i < 16; i++) {
            double y = lightness(L->sky[i]);
            if (y < sLo) sLo = y;
            if (y > sHi) sHi = y;
            sVal[sCount] = y;
            sWeight[sCount++] = L->numTris / 96.0;
        }
        for (i = 0; i < L->numTris; i++) {
            sVal[sCount] = lightness(L->pal[L->tris[i].color]);
            sWeight[sCount++] = 1.0;
        }
        for (i = 0; i < L->numTris; i++) { /* the colours the level uses, in all four fog bands */
            int k;
            for (k = 0; k < 4; k++) {
                double y = lightness(L->pal[L->tris[i].color + k]);
                if (y < sLo) sLo = y;
                if (y > sHi) sHi = y;
            }
        }
        if (sHi - sLo < 0.01) sHi = sLo + 0.01;
        put16(b, L->numVerts);
        put16(b + 2, L->numTris);
        for (i = 0; i < 16; i++) b[LV_SKY + i] = level_of(L->sky[i]);
        for (i = 0; i < 192; i++) {
            /* never the lightest level: that one is left to the sky, so a pale wall stands out against it */
            b[LV_LUT + i] = level_of(L->pal[i]);
            if (b[LV_LUT + i] == 0) b[LV_LUT + i] = 1;
        }
        p = b + LV_VERTS;
        for (i = 0; i < L->numVerts; i++, p += 6) {
            put16(p, (u16) L->verts[i][0]);
            put16(p + 2, (u16) L->verts[i][1]);
            put16(p + 4, (u16) L->verts[i][2]);
        }
        for (i = 0; i < L->numTris; i++, p += 8) {
            put16(p, L->tris[i].v[0]);
            put16(p + 2, L->tris[i].v[1]);
            put16(p + 4, L->tris[i].v[2]);
            p[6] = L->tris[i].color;
            p[7] = L->tris[i].flags;
        }
        printf("level %d: %d vertices, %d triangles, %lu bytes in bank %d\n", lv, L->numVerts, L->numTris,
               (unsigned long) size, LV_FIRST_BANK + lv);
    }
    {
        /* Mario: his materials' mid-lit colours by plain brightness, so cap, face and overalls stay apart */
        u8 *b = rom + (size_t) MR_BANK * 0x4000, *p = b + MR_VERTS;
        if (gImpMarioNumVerts > MR_MAX_VERTS || gImpMarioNumTris > MR_MAX_TRIS) {
            fprintf(stderr, "gb_pack: Mario's model does not fit\n");
            return 1;
        }
        memset(b, 0, 0x4000);
        b[0] = (u8) gImpMarioNumVerts;
        b[1] = (u8) gImpMarioNumTris;
        for (i = 0; i < gImpMarioNumVerts; i++, p += 8) {
            put16(p, (u16) gImpMarioVerts[i].x);
            put16(p + 2, (u16) gImpMarioVerts[i].y);
            put16(p + 4, (u16) gImpMarioVerts[i].z);
            p[6] = gImpMarioVerts[i].part;
        }
        for (i = 0; i < gImpMarioNumTris; i++, p += 4) {
            unsigned c = gImpMarioPal[gImpMarioTris[i].mat * 4 + 2];
            double y = (0.299 * (c & 31) + 0.587 * ((c >> 5) & 31) + 0.114 * ((c >> 10) & 31)) / 31.0;
            int l = (int) floor((V_LEVELS - 1) * (1.0 - y) + 0.5);
            p[0] = (u8) gImpMarioTris[i].v[0];
            p[1] = (u8) gImpMarioTris[i].v[1];
            p[2] = (u8) gImpMarioTris[i].v[2];
            p[3] = (u8) (l < 1 ? 1 : l > V_LEVELS - 1 ? V_LEVELS - 1 : l);
        }
        printf("Mario: %d vertices, %d triangles in bank %d\n", gImpMarioNumVerts, gImpMarioNumTris, MR_BANK);
    }
    for (i = 0; i < (int) sizeof(rom); i++) {
        if (i != 0x14E && i != 0x14F) sum += rom[i];
    }
    rom[0x14E] = (u8) (sum >> 8);
    rom[0x14F] = (u8) sum;
    f = fopen(out, "wb");
    if (f == NULL) return 1;
    fwrite(rom, 1, sizeof(rom), f);
    fclose(f);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "tables") == 0) return tables(argv[2]);
    if (argc == 4 && strcmp(argv[1], "pack") == 0) return pack(argv[2], argv[3]);
    fprintf(stderr, "usage: gb_pack tables OUT.c | gb_pack pack IN.gb OUT.gb\n");
    return 2;
}
