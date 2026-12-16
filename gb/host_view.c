/*
 * The Game Boy renderer (gb/view.c) compiled for the host: the reference the
 * emulated ROM is compared with. It reads the levels from the ROM file
 * itself, as the cartridge would, and writes one picture per state.
 *
 *   host_view ROM.gb states.bin OUT_DIR [mail flags [poses.bin]]
 *
 * Next to each picture NNNNNN.pgm it writes NNNNNN.lab: for every pixel, what
 * drew it (0 background, 1 level, 2 Mario, 3 his shadow). The emulated ROM has no such
 * labels; they hold for its pictures because those are checked to be equal.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "view.h"
#include "mailbox.h"

static u8 sRom[8 * 0x4000];
u8 gLevelBank;

void lv_copy(u16 ofs, u8 *dst, u8 n) {
    memcpy(dst, sRom + (size_t) gLevelBank * 0x4000 + ofs, n);
}

void vram_blit(void) {
}

int main(int argc, char **argv) {
    struct MailState s;
    struct MailPose pose;
    FILE *f, *in, *poses = argc > 5 ? fopen(argv[5], "rb") : NULL;
    long k = 0;
    unsigned flags = argc > 4 ? (unsigned) strtoul(argv[4], NULL, 0) : 0;
    if (argc < 4) {
        fprintf(stderr, "usage: host_view ROM.gb states.bin OUT_DIR [mail flags]\n");
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (f == NULL || fread(sRom, 1, sizeof(sRom), f) != sizeof(sRom)) {
        fprintf(stderr, "host_view: cannot read %s\n", argv[1]);
        return 1;
    }
    fclose(f);
    in = fopen(argv[2], "rb");
    if (in == NULL) return 1;
    view_init();
    while (fread(&s, sizeof(s), 1, in) == 1) {
        char path[512];
        int x, y;
        s.flags |= flags;
        memset(&pose, 0, sizeof(pose));
        if (poses != NULL && fread(&pose, sizeof(pose), 1, poses) != 1) memset(&pose, 0, sizeof(pose));
        view_frame(&s, &pose);
        snprintf(path, sizeof(path), "%s/%06ld.pgm", argv[3], k++);
        f = fopen(path, "wb");
        if (f == NULL) return 1;
        fprintf(f, "P5\n%d %d\n3\n", V_W, V_H);
        for (y = 0; y < V_H; y++) {
            for (x = 0; x < V_W; x++) {
                const u8 *p = gHostFb + (x >> 3) * 192 + y * 2;
                int bit = 7 - (x & 7);
                fputc(((p[0] >> bit) & 1) | (((p[1] >> bit) & 1) << 1), f);
            }
        }
        fclose(f);
        snprintf(path, sizeof(path), "%s/%06ld.lab", argv[3], k - 1);
        f = fopen(path, "wb");
        if (f == NULL) return 1;
        fwrite(gHostLabel, 1, sizeof(gHostLabel), f);
        fclose(f);
    }
    fclose(in);
    printf("host_view: %ld states drawn\n", k);
    return 0;
}
