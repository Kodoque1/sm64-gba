/*
 * The Game Boy rung of the ladder: a ROM that only draws.
 *
 * It waits for a frame of the game's state in the mailbox (demo/mailbox.h,
 * at the bottom of work RAM), draws the level from the game's camera and
 * acknowledges. The level is the same imported mesh the GBA view draws
 * (tools/import_rom.py, from the user's own ROM), stored one level per ROM
 * bank; its colours become 13 grey levels: the Game Boy's 4 shades and
 * ordered dither between them.
 *
 * Everything is 8- and 16-bit work, shaped for the machine:
 *  - the frustum is |x| <= 5/8 z, |y| <= 3/8 z, so the focal length is 128
 *    pixels and projecting is a 7-step division;
 *  - rotations multiply by sines of 8 fractional bits;
 *  - polygons are clipped to the frustum before projection, so screen
 *    coordinates are whole pixels in a byte;
 *  - painter's algorithm over 256 depth buckets, far to near;
 *  - spans are filled a byte (8 pixels) at a time into a back buffer that
 *    already has the tiles' format.
 * Mario is the imported low-poly model. Each of his parts is placed by the
 * matrix the N64 itself computed for it this frame (struct MailPose, read by
 * the bridge from the N64's display list), so the Game Boy animates nothing:
 * it transforms 136 vertices and sorts and fills his triangles, after the
 * level (so he is never hidden by what is in front of him).
 *
 * The same file compiles for the host (gb/host_view.c): the check compares
 * the emulated ROM's pictures with the host's, pixel for pixel.
 */
#include "view.h"
#include "mailbox.h"

#define NEAR_Z 32
#define FAR_Z 8000
#define OC_NEAR 1
#define OC_LEFT 2
#define OC_RIGHT 4
#define OC_TOP 8
#define OC_BOTTOM 16
#define OC_FAR 32
#define NO_POLY 0xFFFFu

#ifdef __SDCC
/* Cartridge RAM, two 8 KB banks. Bank 0: the back buffer, the vertices'
 * camera-space x and y, Mario's vertices. Bank 1: the depth sort. */
#define RAMBANK(n) (*(volatile u8 *) 0x4000 = (n))
#define FB ((u8 *) 0xA000)
#define sVX ((s16 *) 0xAF00)
#define sVY ((s16 *) 0xB480)
#define sMX ((s16 *) 0xBA00)
#define sMY ((s16 *) 0xBB40)
#define sMZ ((s16 *) 0xBC80)
#define sMSX ((u8 *) 0xBDC0)
#define sMSY ((u8 *) 0xBE60)
#define sMOC ((u8 *) 0xBF00)
#define sNext ((u16 *) 0xA000)
#define sBucket ((u16 *) 0xA900)
#else
#define RAMBANK(n)
static s16 sVX[V_MAX_VERTS], sVY[V_MAX_VERTS];
static s16 sMX[MR_MAX_VERTS], sMY[MR_MAX_VERTS], sMZ[MR_MAX_VERTS];
static u8 sMSX[MR_MAX_VERTS], sMSY[MR_MAX_VERTS], sMOC[MR_MAX_VERTS];
u8 gHostFb[V_FB_BYTES];
u8 gHostLabel[V_W * V_H], gHostLabelNow; /* host only: what drew each pixel (0 background, 1 level, 2 Mario) */
static u16 sNext[V_MAX_TRIS];
static u16 sBucket[256];
#define FB gHostFb
#endif

/* per-frame vertex cache */
static u8 sSX[V_MAX_VERTS], sSY[V_MAX_VERTS], sOC[V_MAX_VERTS];
static s16 sVZ[V_MAX_VERTS];
static u8 sMNext[MR_MAX_TRIS], sMHead[64], sMOk[MAIL_POSE_PARTS], sMNumV, sMNumT;

static u8 sLut[192], sSky[16];
static u16 sNumVerts, sNumTris, sTriOfs;
static s16 sLevel;
static s16 sCamX, sCamY, sCamZ, sSinY, sCosY, sSinP, sCosP;
static u8 sRowMin[V_H], sRowMax[V_H], sRowPat[2 * V_H];
static u8 sBuf[128];
static s16 sCam[3];           /* to_camera's result */
static u8 sPX[10], sPY[10];   /* a polygon on screen */
static s16 sAX[10], sAY[10], sAZ[10], sBX[10], sBY[10], sBZ[10]; /* a polygon in camera space, and the clipper's other buffer */
static u8 sAF[10], sBF[10];  /* per vertex: the frustum sides it was cut on (OC_ bits) */
static s16 *sIX, *sIY, *sIZ, *sOX, *sOY, *sOZ;
static u8 *sIF, *sOF;

static const u8 kLeftMask[8] = { 0xFF, 0x7F, 0x3F, 0x1F, 0x0F, 0x07, 0x03, 0x01 };
static const u8 kRightMask[8] = { 0x80, 0xC0, 0xE0, 0xF0, 0xF8, 0xFC, 0xFE, 0xFF };
static const u16 kColumn[V_COLS] = { 0, 192, 384, 576, 768, 960, 1152, 1344, 1536, 1728,
                                     1920, 2112, 2304, 2496, 2688, 2880, 3072, 3264, 3456, 3648 };

/* ---------- arithmetic ----------
 * The C below is what the host build runs. The ROM runs gb/fast.c's
 * assembly for the same operations and checks it against this C at boot. */

static u16 mul8_c(u8 a, u8 b) {
    return (u16) a * b;
}

/* a * 65536 / b for a < b */
static u16 udivf_c(u16 a, u16 b) {
    return (u16) (((u32) a << 16) / b);
}

/* the upper half of a * b */
static u16 umulhi_c(u16 a, u16 b) {
    return (u16) (((u32) a * b) >> 16);
}

/* (a * q) >> 8 for q = a sine times 256, in [-256, 256]; rounds toward zero */
static s16 mulq8_c(s16 a, s16 q) {
    u8 neg = 0;
    u16 r;
    if (q < 0) {
        q = -q;
        neg = 1;
    }
    if (a < 0) {
        a = -a;
        neg ^= 1;
    }
    if (q == 256) {
        r = (u16) a;
    } else {
        u8 uq = (u8) q, hi = (u8) ((u16) a >> 8), lo = (u8) a;
        r = (u16) hi * uq + (((u16) lo * uq) >> 8);
    }
    return neg ? -(s16) r : (s16) r;
}

/* n * 128 / d for n < d, to the nearest whole number (8 steps, then halved) */
static u8 udiv7_c(u16 n, u16 d) {
    u8 q = 0, i;
    if (n >= d) return 127;
    for (i = 0; i < 8; i++) {
        n <<= 1;
        q <<= 1;
        if (n >= d) {
            n -= d;
            q |= 1;
        }
    }
    return (u8) (((u16) q + 1) >> 1);
}

#ifdef __SDCC
extern s16 gMA, gMQ, gMR;
extern u16 gDN, gDD, gFA, gFB, gFR, gM8R;
extern u8 gDQ, gM8A, gM8B;
void mul8_asm(void);
void mulq8_asm(void);
void udiv7_asm(void);
void udivf_asm(void);
void umulhi_asm(void);
#define MUL8(a, b) (gM8A = (a), gM8B = (b), mul8_asm(), gM8R)
#define MULQ8(a, q) (gMA = (a), gMQ = (q), mulq8_asm(), gMR)
#define UDIV7(n, d) (gDN = (n), gDD = (d), udiv7_asm(), gDQ)
#define UDIVF(a, b) (gFA = (a), gFB = (b), udivf_asm(), gFR)
#define UMULHI(a, b) (gFA = (a), gFB = (b), umulhi_asm(), gFR)
#else
#define MUL8 mul8_c
#define MULQ8 mulq8_c
#define UDIV7 udiv7_c
#define UDIVF udivf_c
#define UMULHI umulhi_c
#endif

/* a * b for small whole numbers (pixel differences) */
static s16 smul(s16 a, s16 b) {
    u8 neg = 0;
    u16 r;
    if (a < 0) {
        a = -a;
        neg = 1;
    }
    if (b < 0) {
        b = -b;
        neg ^= 1;
    }
    r = MUL8((u8) a, (u8) b);
    return neg ? -(s16) r : (s16) r;
}

/* world -> camera space: x right, y up, z forward (as the GBA view) */
static void to_camera(s16 x, s16 y, s16 z) {
    s16 dx = x - sCamX, dy = y - sCamY, dz = z - sCamZ;
    s16 zf, t;
    zf = MULQ8(dx, sSinY);
    t = MULQ8(dz, sCosY);
    zf = -(zf + t);
    sCam[0] = MULQ8(dx, sCosY);
    t = MULQ8(dz, sSinY);
    sCam[0] -= t;
    sCam[2] = MULQ8(zf, sCosP);
    t = MULQ8(dy, sSinP);
    sCam[2] -= t;
    sCam[1] = MULQ8(zf, sSinP);
    t = MULQ8(dy, sCosP);
    sCam[1] += t;
}

static u8 outcode(s16 x, s16 y, s16 z) {
    u8 oc = 0;
    s16 hx = (z >> 1) + (z >> 3), hy = (z >> 2) + (z >> 3);
    if (z < NEAR_Z) oc |= OC_NEAR;
    if (z > FAR_Z) oc |= OC_FAR;
    if (x < -hx) oc |= OC_LEFT;
    if (x > hx) oc |= OC_RIGHT;
    if (y > hy) oc |= OC_TOP;
    if (y < -hy) oc |= OC_BOTTOM;
    return oc;
}

/* a camera-space point inside the frustum -> whole pixels, into sPX[k], sPY[k] */
static void project(u8 k, s16 x, s16 y, s16 z) {
    u8 q;
    if (x < 0) {
        q = UDIV7((u16) -x, (u16) z);
        sPX[k] = q > 80 ? 0 : 80 - q;
    } else {
        q = UDIV7((u16) x, (u16) z);
        sPX[k] = q > 80 ? 160 : 80 + q;
    }
    if (y > 0) {
        q = UDIV7((u16) y, (u16) z);
        sPY[k] = q > 48 ? 0 : 48 - q;
    } else {
        q = UDIV7((u16) -y, (u16) z);
        sPY[k] = q > 48 ? 96 : 48 + q;
    }
}

/* ---------- filling ---------- */

/* pixels x0..xe of row r */
static void span(u8 r, u8 x0, u8 xe, u8 level) {
    const u8 *pat = gPat[level] + ((r & 1) << 1);
    u8 lo = pat[0], hi = pat[1], c0 = x0 >> 3, c1 = xe >> 3, m;
    u8 *p = FB + kColumn[c0] + ((u16) r << 1);
#ifndef __SDCC
    for (m = x0; m <= xe; m++) gHostLabel[r * V_W + m] = gHostLabelNow;
#endif
    if (c0 == c1) {
        m = kLeftMask[x0 & 7] & kRightMask[xe & 7];
        p[0] = (p[0] & ~m) | (lo & m);
        p[1] = (p[1] & ~m) | (hi & m);
        return;
    }
    m = kLeftMask[x0 & 7];
    p[0] = (p[0] & ~m) | (lo & m);
    p[1] = (p[1] & ~m) | (hi & m);
    p += 192;
    for (c0++; c0 != c1; c0++) {
        p[0] = lo;
        p[1] = hi;
        p += 192;
    }
    m = kRightMask[xe & 7];
    p[0] = (p[0] & ~m) | (lo & m);
    p[1] = (p[1] & ~m) | (hi & m);
}

/* The convex polygon sPX/sPY[0..n-1]. A pixel is filled when its centre is
 * inside. Every edge is walked from its upper end with the same arithmetic,
 * whichever polygon it belongs to, so neighbours neither overlap nor gap. */
static void fill_poly(u8 n, u8 level) {
    u8 i, j, ymin = 255, ymax = 0, r, xa, ya, xb, yb, c;
    u16 x, slope;
    for (i = 0; i < n; i++) {
        if (sPY[i] < ymin) ymin = sPY[i];
        if (sPY[i] > ymax) ymax = sPY[i];
    }
    if (ymin == ymax) return;
    j = n - 1;
    for (i = 0; i < n; i++) {
        ya = sPY[j];
        yb = sPY[i];
        if (ya != yb) {
            if (ya < yb) {
                xa = sPX[j];
                xb = sPX[i];
            } else {
                xa = sPX[i];
                xb = sPX[j];
                ya = sPY[i];
                yb = sPY[j];
            }
            x = ((u16) xa << 8) + 128;
            if (xb >= xa) {
                slope = ((u16) (u8) (xb - xa) << 8) / (u8) (yb - ya);
                x += slope >> 1;
                for (r = ya; r != yb; r++) {
                    c = (u8) (x >> 8);
                    if (c < sRowMin[r]) sRowMin[r] = c;
                    if (c > sRowMax[r]) sRowMax[r] = c;
                    x += slope;
                }
            } else {
                slope = ((u16) (u8) (xa - xb) << 8) / (u8) (yb - ya);
                x -= slope >> 1;
                for (r = ya; r != yb; r++) {
                    c = (u8) (x >> 8);
                    if (c < sRowMin[r]) sRowMin[r] = c;
                    if (c > sRowMax[r]) sRowMax[r] = c;
                    x -= slope;
                }
            }
        }
        j = i;
    }
    for (r = ymin; r != ymax; r++) {
        xa = sRowMin[r];
        xb = sRowMax[r];
        sRowMin[r] = 255;
        sRowMax[r] = 0;
        /* one pixel wider than its share: the mesh has T-junctions, and this closes their pinholes
         * (whatever is nearer is drawn later and takes the pixel back) */
        if (xa < V_W && xb >= xa) span(r, xa, xb < V_W ? xb : V_W - 1, level);
    }
}

/* twice the signed area of the screen triangle 0, a, b of sPX/sPY */
static s16 cross(u8 a, u8 b) {
    return smul((s16) sPX[a] - sPX[0], (s16) sPY[b] - sPY[0]) - smul((s16) sPX[b] - sPX[0], (s16) sPY[a] - sPY[0]);
}

/* ---------- clipping (camera space, Sutherland-Hodgman) ---------- */

/* distance from a frustum plane, positive inside: for the sides, the same
 * half-widths of the view at depth z as outcode() uses */
static s32 plane_dist(u8 pl, u8 i) {
    s16 z = sIZ[i];
    switch (pl) {
    case 0: return (s32) z - NEAR_Z;
    case 1: return (s32) ((z >> 1) + (z >> 3)) + sIX[i];
    case 2: return (s32) ((z >> 1) + (z >> 3)) - sIX[i];
    case 3: return (s32) ((z >> 2) + (z >> 3)) - sIY[i];
    default: return (s32) ((z >> 2) + (z >> 3)) + sIY[i];
    }
}

/* a + (b - a) * t / 65536 */
static s16 lerp(s16 a, s16 b, u16 t) {
    if (b >= a) return (s16) ((u16) a + UMULHI((u16) b - (u16) a, t));
    return (s16) ((u16) a - UMULHI((u16) a - (u16) b, t));
}

/* where the edge from an inside vertex to an outside one meets the plane;
 * always computed from the inside end, so two polygons sharing the edge get
 * the same point */
static void intersect(u8 in, u8 out, s32 din, s32 dout, u8 m, u8 pl) {
    u32 sum = (u32) din + (u32) dout;
    u16 t;
    while (sum > 0xFFFFUL) { /* keep the ratio, in 16 bits */
        sum >>= 1;
        din >>= 1;
    }
    t = (u16) din >= (u16) sum ? 0xFFFF : UDIVF((u16) din, (u16) sum);
    sOX[m] = lerp(sIX[in], sIX[out], t);
    sOY[m] = lerp(sIY[in], sIY[out], t);
    sOZ[m] = pl == 0 ? NEAR_Z : lerp(sIZ[in], sIZ[out], t);
    sOF[m] = (sIF[in] & sIF[out]) | (pl ? (u8) (1 << pl) : 0);
}

static u8 clip_pass(u8 n, u8 pl) {
    u8 i, j = n - 1, m = 0;
    s32 di, dj = plane_dist(pl, j);
    s16 *t;
    u8 *tf;
    for (i = 0; i < n; i++) {
        di = plane_dist(pl, i);
        if ((dj >= 0) != (di >= 0)) {
            if (dj >= 0) intersect(j, i, dj, -di, m, pl);
            else intersect(i, j, di, -dj, m, pl);
            m++;
        }
        if (di >= 0) {
            sOX[m] = sIX[i];
            sOY[m] = sIY[i];
            sOZ[m] = sIZ[i];
            sOF[m] = sIF[i];
            m++;
        }
        j = i;
        dj = di;
    }
    t = sIX; sIX = sOX; sOX = t;
    t = sIY; sIY = sOY; sOY = t;
    t = sIZ; sIZ = sOZ; sOZ = t;
    tf = sIF; sIF = sOF; sOF = tf;
    return m;
}

/* The convex polygon sAX/sAY/sAZ[0..n-1], in camera space: clipped,
 * projected and filled. cull: skip it when it faces away. */
static void draw_cam_poly(u8 n, u8 level, u8 cull) {
    u8 i, ocAnd = 0xFF, ocOr = 0, oc, pl;
    s16 a;
    for (i = 0; i < n; i++) {
        oc = outcode(sAX[i], sAY[i], sAZ[i]);
        sAF[i] = 0;
        ocAnd &= oc;
        ocOr |= oc;
    }
    if (ocAnd) return;
    sIX = sAX; sIY = sAY; sIZ = sAZ;
    sOX = sBX; sOY = sBY; sOZ = sBZ;
    sIF = sAF; sOF = sBF;
    for (pl = 0; pl < 5; pl++) {
        if (ocOr & (1 << pl)) {
            n = clip_pass(n, pl);
            if (n < 3) return;
        }
    }
    for (i = 0; i < n; i++) {
        project(i, sIX[i], sIY[i], sIZ[i]);
        /* a vertex cut on a side of the frustum is on that edge of the screen, exactly */
        oc = sIF[i];
        if (oc & OC_LEFT) sPX[i] = 0;
        if (oc & OC_RIGHT) sPX[i] = V_W;
        if (oc & OC_TOP) sPY[i] = 0;
        if (oc & OC_BOTTOM) sPY[i] = V_H;
    }
    if (cull) {
        a = 0;
        for (i = 1; i + 1 < n && a == 0; i++) a = cross(i, i + 1);
        if (a >= 0) return;
    }
    fill_poly(n, level);
}

/* ---------- the level ---------- */

static s16 rd16(const u8 *p) {
    return (s16) ((u16) p[0] | ((u16) p[1] << 8));
}

static void load_level(s16 level) {
    sLevel = level;
    gLevelBank = (u8) (LV_FIRST_BANK + level);
    lv_copy(0, sBuf, LV_LUT);
    sNumVerts = (u16) rd16(sBuf);
    sNumTris = (u16) rd16(sBuf + 2);
    sTriOfs = LV_VERTS + (sNumVerts << 2) + (sNumVerts << 1);
    for (level = 0; level < 16; level++) sSky[level] = sBuf[LV_SKY + level];
    lv_copy(LV_LUT, sLut, 192);
}

static s16 depth_key(u16 a, u16 b, u16 c) {
    return (sVZ[a] >> 2) + (sVZ[b] >> 2) + (sVZ[c] >> 2); /* 3/4 of the mean distance */
}

static void draw_level_tri(u16 t) {
    u16 v[3];
    u8 k, level, flags;
    s16 zs;
    lv_copy(sTriOfs + (t << 3), sBuf, 8);
    v[0] = (u16) rd16(sBuf);
    v[1] = (u16) rd16(sBuf + 2);
    v[2] = (u16) rd16(sBuf + 4);
    flags = sBuf[7];
    /* the GBA's four fog bands: from half the draw distance outward */
    zs = depth_key(v[0], v[1], v[2]);
    k = zs < 3000 ? 0 : zs < 4000 ? 1 : zs < 5000 ? 2 : 3;
    level = sLut[sBuf[6] + k];
    if ((sOC[v[0]] | sOC[v[1]] | sOC[v[2]]) == 0) {
        for (k = 0; k < 3; k++) {
            sPX[k] = sSX[v[k]];
            sPY[k] = sSY[v[k]];
        }
        fill_poly(3, level); /* its facing was tested when it was queued */
        return;
    }
    for (k = 0; k < 3; k++) {
        sAX[k] = sVX[v[k]];
        sAY[k] = sVY[v[k]];
        sAZ[k] = sVZ[v[k]];
    }
    draw_cam_poly(3, level, !(flags & LV_FLAG_DOUBLE));
}

/* ---------- Mario ---------- */

static s16 f2i(u32 b) {
    u8 e = (u8) (b >> 23);
    s16 v;
    if (e < 127) return 0;
    if (e > 141) v = 32767;
    else v = (s16) (((b & 0x7FFFFFUL) | 0x800000UL) >> (150 - e));
    return (b & 0x80000000UL) ? -v : v;
}

/* his model: every vertex from its part's coordinates straight to camera
 * space by the part's matrix, then his triangles far to near */
static void draw_model(const struct MailPose *pose) {
    u8 i, k, n, a, b, c, oa, ob, oc, bank = gLevelBank;
    s16 x, y, z, t, zmin = 32767, key, base;
    const s16 *m;
    u8 *p;
    u16 triOfs = MR_VERTS + ((u16) sMNumV << 3);
    u32 valid = pose->valid;

    for (i = 0; i < MAIL_POSE_PARTS; i++) {
        sMOk[i] = (u8) (valid & 1);
        valid >>= 1;
    }
    gLevelBank = MR_BANK;
    for (i = 0; i < sMNumV;) {
        n = sMNumV - i > 16 ? 16 : sMNumV - i;
        lv_copy(MR_VERTS + ((u16) i << 3), sBuf, (u8) (n << 3));
        p = sBuf;
        for (k = 0; k < n; k++, i++, p += 8) {
            if (p[6] >= MAIL_POSE_PARTS || !sMOk[p[6]]) {
                sMOC[i] = 0x80; /* its part was not drawn */
                continue;
            }
            m = pose->m[p[6]];
            x = rd16(p);
            y = rd16(p + 2);
            z = rd16(p + 4);
            for (a = 0; a < 3; a++) {
                t = MULQ8(x, m[a]);
                key = MULQ8(y, m[3 + a]);
                t += key;
                key = MULQ8(z, m[6 + a]);
                sCam[a] = ((t + key) >> 2) + m[9 + a];
            }
            sMX[i] = sCam[0];
            sMY[i] = sCam[1];
            sMZ[i] = sCam[2];
            if (sCam[2] < zmin) zmin = sCam[2];
            oc = outcode(sCam[0], sCam[1], sCam[2]);
            sMOC[i] = oc;
            if (!oc) {
                project(0, sCam[0], sCam[1], sCam[2]);
                sMSX[i] = sPX[0];
                sMSY[i] = sPY[0];
            }
        }
    }
    for (k = 0; k < 64; k++) sMHead[k] = 0xFF;
    base = (zmin >> 2) * 3;
    for (i = 0; i < sMNumT;) {
        n = sMNumT - i > 32 ? 32 : sMNumT - i;
        lv_copy(triOfs + ((u16) i << 2), sBuf, (u8) (n << 2));
        p = sBuf;
        for (k = 0; k < n; k++, i++, p += 4) {
            a = p[0];
            b = p[1];
            c = p[2];
            oa = sMOC[a];
            ob = sMOC[b];
            oc = sMOC[c];
            if (((oa | ob | oc) & 0x80) || (oa & ob & oc)) continue;
            if (!(oa | ob | oc)) {
                sPX[0] = sMSX[a]; sPY[0] = sMSY[a];
                sPX[1] = sMSX[b]; sPY[1] = sMSY[b];
                sPX[2] = sMSX[c]; sPY[2] = sMSY[c];
                if (cross(1, 2) >= 0) continue;
            }
            key = ((sMZ[a] >> 2) + (sMZ[b] >> 2) + (sMZ[c] >> 2) - base) >> 1;
            if (key < 0) key = 0;
            if (key > 63) key = 63;
            sMNext[i] = sMHead[key];
            sMHead[key] = i;
        }
    }
    for (k = 64; k-- != 0;) {
        i = sMHead[k];
        while (i != 0xFF) {
            lv_copy(triOfs + ((u16) i << 2), sBuf, 4);
            a = sBuf[0];
            b = sBuf[1];
            c = sBuf[2];
            if (!(sMOC[a] | sMOC[b] | sMOC[c])) {
                sPX[0] = sMSX[a]; sPY[0] = sMSY[a];
                sPX[1] = sMSX[b]; sPY[1] = sMSY[b];
                sPX[2] = sMSX[c]; sPY[2] = sMSY[c];
                fill_poly(3, sBuf[3]);
            } else {
                sAX[0] = sMX[a]; sAY[0] = sMY[a]; sAZ[0] = sMZ[a];
                sAX[1] = sMX[b]; sAY[1] = sMY[b]; sAZ[1] = sMZ[b];
                sAX[2] = sMX[c]; sAY[2] = sMY[c]; sAZ[2] = sMZ[c];
                draw_cam_poly(3, sBuf[3], 1);
            }
            i = sMNext[i];
        }
    }
    gLevelBank = bank;
}

static void draw_mario(const struct MailState *s, const struct MailPose *pose) {
    static const s8 kDX[4] = { -45, 45, 45, -45 }, kDZ[4] = { -45, -45, 45, 45 };
    s16 x = f2i(s->gfxPos[0]), z = f2i(s->gfxPos[2]), fy = f2i(s->floorHeight);
    u8 k;
    for (k = 0; k < 4; k++) {
        to_camera(x + kDX[k], fy + 2, z + kDZ[k]);
        sAX[k] = sCam[0];
        sAY[k] = sCam[1];
        sAZ[k] = sCam[2];
    }
#ifndef __SDCC
    gHostLabelNow = 3;
#endif
    draw_cam_poly(4, V_LEVELS - 1, 0); /* shadow */
#ifndef __SDCC
    gHostLabelNow = 2;
#endif
    draw_model(pose);
}

/* ---------- a frame ---------- */

void view_init(void) {
    u8 r;
    for (r = 0; r < V_H; r++) {
        sRowMin[r] = 255;
        sRowMax[r] = 0;
    }
    sLevel = -1;
    gLevelBank = MR_BANK;
    lv_copy(0, sBuf, 2);
    sMNumV = sBuf[0];
    sMNumT = sBuf[1];
}

void view_frame(const struct MailState *s, const struct MailPose *pose) {
    u16 i, t, a, b, c;
    u8 k, n, oa, ob, oc, flags;
    s16 zs, horizon;
    u8 *p;

    if ((s16) s->level != sLevel) load_level((s16) s->level);
    sCamX = (s16) s->cam[0];
    sCamY = (s16) s->cam[1];
    sCamZ = (s16) s->cam[2];
    a = (u16) s->camYaw;
    b = (u16) s->camPitch;
    sSinY = gSinQ8[(u16) (a + 32) >> 6];
    sCosY = gSinQ8[(u16) (a + 0x4000 + 32) >> 6];
    sSinP = gSinQ8[(u16) (b + 32) >> 6];
    sCosP = gSinQ8[(u16) (b + 0x4000 + 32) >> 6];
    RAMBANK(1);
    for (i = 0; i < 256; i++) sBucket[i] = NO_POLY;
    RAMBANK(0);

#ifdef PROF_NO_VERTS
    return;
#endif
    /* every vertex: camera space, outcode, and its pixel if it is in view */
    for (i = 0; i < sNumVerts;) {
        n = sNumVerts - i > 16 ? 16 : (u8) (sNumVerts - i);
        lv_copy(LV_VERTS + (i << 2) + (i << 1), sBuf, (u8) ((n << 2) + (n << 1)));
        p = sBuf;
        for (k = 0; k < n; k++, i++, p += 6) {
            to_camera(rd16(p), rd16(p + 2), rd16(p + 4));
            sVX[i] = sCam[0];
            sVY[i] = sCam[1];
            sVZ[i] = sCam[2];
            oc = outcode(sCam[0], sCam[1], sCam[2]);
            sOC[i] = oc;
            if (!oc) {
                project(0, sCam[0], sCam[1], sCam[2]);
                sSX[i] = sPX[0];
                sSY[i] = sPY[0];
            }
        }
    }

#ifdef PROF_NO_TRIS
    return;
#endif
    RAMBANK(1);
    /* every triangle: out of view? facing away? else into its depth bucket */
    for (t = 0; t < sNumTris;) {
        n = sNumTris - t > 16 ? 16 : (u8) (sNumTris - t);
        lv_copy(sTriOfs + (t << 3), sBuf, (u8) (n << 3));
        p = sBuf - 8;
        for (k = 0; k < n; k++, t++) {
            p += 8;
            a = (u16) rd16(p);
            b = (u16) rd16(p + 2);
            c = (u16) rd16(p + 4);
            flags = p[7];
            oa = sOC[a];
            ob = sOC[b];
            oc = sOC[c];
            if (oa & ob & oc) continue;
            if (!(oa | ob | oc) && !(flags & LV_FLAG_DOUBLE)) {
                sPX[0] = sSX[a]; sPY[0] = sSY[a];
                sPX[1] = sSX[b]; sPY[1] = sSY[b];
                sPX[2] = sSX[c]; sPY[2] = sSY[c];
                if (cross(1, 2) >= 0) continue;
            }
            zs = depth_key(a, b, c);
            if (flags & LV_FLAG_DECAL) zs -= 144; /* on top of the surface below */
            if (zs < 0) zs = 0;
            zs >>= 5;
            if (zs > 255) zs = 255;
            sNext[t] = sBucket[zs];
            sBucket[zs] = t;
        }
    }

    RAMBANK(0);
    /* background: the sky's 16 bands down the picture; below the horizon its last band goes on */
    horizon = 48 - (s16) (((s32) sSinP << 7) / (sCosP ? sCosP : 1));
    k = 0;
    n = 0;
    for (i = 0; i < V_H; i++) {
        const u8 *pat = gPat[sSky[(s16) i > horizon + 1 ? 15 : k]] + ((i & 1) << 1);
        sRowPat[2 * i] = pat[0];
        sRowPat[2 * i + 1] = pat[1];
        if (++n == 6) {
            n = 0;
            k++;
        }
    }
    p = FB;
    for (k = 0; k < V_COLS; k++) {
        for (i = 0; i < 2 * V_H; i++) *p++ = sRowPat[i];
    }

#ifdef PROF_NO_DRAW
    return;
#endif
#ifndef __SDCC
    for (i = 0; i < V_W * V_H; i++) gHostLabel[i] = 0;
    gHostLabelNow = 1;
#endif
    /* far to near */
    for (i = 256; i-- != 0;) {
        RAMBANK(1);
        t = sBucket[i];
        while (t != NO_POLY) {
            RAMBANK(0);
            draw_level_tri(t);
            RAMBANK(1);
            t = sNext[t];
        }
    }
    RAMBANK(0);
#ifndef __SDCC
    gHostLabelNow = 2;
#endif
    if (!(s->flags & MAIL_FLAG_NO_MARIO)) draw_mario(s, pose);
}

#ifdef __SDCC
/* the assembly against its C twins; returns how many of the cases disagree */
static u16 self_test(void) {
    u16 x = 12345, y, bad = 0, i;
    s16 q;
    for (i = 0; i < 300; i++) {
        x = x * 25173u + 13849u;
        y = (x >> 3) ^ (x << 7) ^ i;
        q = gSinQ8[(y >> 2) & 1023];
        if (x != 0x8000u && MULQ8((s16) x, q) != mulq8_c((s16) x, q)) bad++;
        if (UDIV7(x, y) != udiv7_c(x, y)) bad++;
        if (y != 0 && UDIV7(x % y, y) != udiv7_c(x % y, y)) bad++;
        if (y != 0 && UDIVF(x % y, y) != udivf_c(x % y, y)) bad++;
        if (UMULHI(x, y) != umulhi_c(x, y)) bad++;
        if (MUL8((u8) x, (u8) y) != mul8_c((u8) x, (u8) y)) bad++;
    }
    return bad;
}

#define REG(a) (*(volatile u8 *) (a))
#define GBMAIL ((volatile struct Mailbox *) MAILBOX_ADDR_GB)
/* the state follows the mailbox's 8 words (the compiler cannot take the member's address itself) */
#define GBMAIL_STATE ((volatile u8 *) (MAILBOX_ADDR_GB + 32))

/* a fresh read of the whole sequence number (a function of its own: inline,
 * the compiler reuses the bytes it read while waiting) */
static u32 mail_seq(void) {
    return GBMAIL->seq;
}

void main(void) {
    static struct MailState st;
    u32 seq;
    u16 i;
    u8 r, c;

    while (REG(0xFF44) < 144) {}  /* the screen may only be switched off between frames */
    REG(0xFF40) = 0;
    REG(0x1000) = 0x0A;           /* cartridge RAM on (any address below 0x2000) */
    REG(0x4000) = 0;
    REG(0x2000) = 1;
    REG(0xFF47) = 0xE4;           /* shades 0..3 = light..dark */
    REG(0xFF42) = 0;
    REG(0xFF43) = 0;
    for (i = 0; i < 0x1000; i++) ((u8 *) 0x8000)[i] = 0xFF;  /* every tile dark: the bars above and below */
    for (i = 0; i < 0x400; i++) ((u8 *) 0x9800)[i] = 255;
    for (r = 0; r < 12; r++) {
        for (c = 0; c < V_COLS; c++) ((u8 *) 0x9800)[(u16) (r + 3) * 32 + c] = c * 12 + r;
    }
    REG(0xFF40) = 0x91;           /* screen on, background on, tiles from 0x8000 */
    view_init();
    GBMAIL->seq = 0;
    GBMAIL->ack = 0;
    GBMAIL->role = MAIL_ROLE_VIEW;
    GBMAIL->renderCycles = self_test();  /* read by the runner: must be 0 */
    GBMAIL->width = V_W;
    GBMAIL->height = V_H;
    GBMAIL->magic = MAILBOX_MAGIC;
    for (;;) {
        /* The bridge writes between two of our instructions, and this CPU reads 32 bits a byte at
         * a time: a wait on the whole number could leave with half of the old one and half of the
         * new, acknowledge that, and draw the state a second time (seen: the frames of some state
         * doubled whenever the number carried into its second byte). So wait on one byte, which
         * cannot tear, and read the whole number only once it has changed. */
        while (*(volatile u8 *) (MAILBOX_ADDR_GB + 8) == *(volatile u8 *) (MAILBOX_ADDR_GB + 12)) {}
        seq = mail_seq();
        for (i = 0; i < sizeof(st); i++) ((u8 *) &st)[i] = GBMAIL_STATE[i];
        view_frame(&st, (const struct MailPose *) (MAILBOX_ADDR_GB + 132));
        vram_blit();
        GBMAIL->ack = seq;
    }
}
#endif
