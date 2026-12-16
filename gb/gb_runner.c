/*
 * Plays a state stream to the Game Boy view ROM in an emulator (libmgba) and
 * writes the picture the Game Boy shows for each state.
 *
 *   gb_runner ROM.gb --mail-play states.bin --out DIR [--mail-flags N] [--max-frames N]
 *
 * For each state: write it into the mailbox, raise seq, run frames until the
 * ROM answers with ack, run one more full frame, and keep what is on the
 * screen: the 160 x 96 picture between the bars, as shades 0 (light) to 3.
 * Printed per state: the Game Boy frames (59.7 a second) it took from the
 * state's arrival to the acknowledgement. Each picture is also compared with
 * the ROM's back buffer in cartridge RAM (what it meant to show).
 */
#include <mgba/core/core.h>
#include <mgba/core/config.h>
#include <mgba/core/log.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mailbox.h"

static void on_log(struct mLogger *logger, int category, enum mLogLevel level, const char *format, va_list args) {
    (void) logger; (void) category; (void) level; (void) format; (void) args;
}

static uint32_t rd32(struct mCore *core, unsigned a) {
    uint32_t v = 0;
    int i;
    for (i = 0; i < 4; i++) v |= (uint32_t) (core->rawRead8(core, a + i, -1) & 0xFF) << (8 * i);
    return v;
}

static void wr32(struct mCore *core, unsigned a, uint32_t v) {
    int i;
    for (i = 0; i < 4; i++) core->rawWrite8(core, a + i, -1, (uint8_t) (v >> (8 * i)));
}

int main(int argc, char **argv) {
    static struct mLogger logger = { .log = on_log };
    struct mCore *core;
    const char *play = NULL, *out = NULL;
    unsigned width, height, flags = 0;
    long maxFrames = 4000, k = 0, total = 0, worst = 0, mismatched = 0;
    color_t *video;
    struct MailState s;
    FILE *in;
    int i;

    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--mail-play") == 0 && i + 1 < argc) play = argv[++i];
        else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out = argv[++i];
        else if (strcmp(argv[i], "--mail-flags") == 0 && i + 1 < argc) flags = (unsigned) strtoul(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--max-frames") == 0 && i + 1 < argc) maxFrames = atol(argv[++i]);
    }
    if (argc < 2 || play == NULL || out == NULL) {
        fprintf(stderr, "usage: gb_runner ROM.gb --mail-play states.bin --out DIR [--mail-flags N] [--max-frames N]\n");
        return 2;
    }
    mLogSetDefaultLogger(&logger);
    core = mCoreFind(argv[1]);
    if (core == NULL || !core->init(core)) {
        fprintf(stderr, "gb_runner: no emulator core for %s\n", argv[1]);
        return 1;
    }
    mCoreInitConfig(core, NULL);
    core->opts.skipBios = true;
    core->opts.useBios = false;
    mCoreLoadConfig(core);
    core->desiredVideoDimensions(core, &width, &height);
    video = calloc((size_t) width * height, sizeof(color_t));
    core->setVideoBuffer(core, video, width);
    if (!mCoreLoadFile(core, argv[1])) {
        fprintf(stderr, "gb_runner: cannot load %s\n", argv[1]);
        return 1;
    }
    core->reset(core);
    for (i = 0; i < 600 && rd32(core, MAILBOX_ADDR_GB) != MAILBOX_MAGIC; i++) core->runFrame(core);
    if (rd32(core, MAILBOX_ADDR_GB) != MAILBOX_MAGIC) {
        fprintf(stderr, "gb_runner: the ROM did not set up its mailbox\n");
        return 1;
    }
    in = fopen(play, "rb");
    if (in == NULL) return 1;
    while (fread(&s, sizeof(s), 1, in) == 1) {
        const uint32_t *w = (const uint32_t *) &s;
        uint32_t seq = rd32(core, MAILBOX_ADDR_GB + offsetof(struct Mailbox, seq)) + 1;
        char path[512];
        long frames = 0;
        unsigned x, y, wrong = 0;
        FILE *f;
        s.flags |= flags;
        for (i = 0; i < (int) (sizeof(s) / 4); i++) wr32(core, MAILBOX_ADDR_GB + offsetof(struct Mailbox, s) + 4 * i, w[i]);
        wr32(core, MAILBOX_ADDR_GB + offsetof(struct Mailbox, seq), seq);
        while (rd32(core, MAILBOX_ADDR_GB + offsetof(struct Mailbox, ack)) != seq) {
            core->runFrame(core);
            if (++frames > maxFrames) {
                fprintf(stderr, "gb_runner: state %ld not acknowledged after %ld frames\n", k, frames);
                return 1;
            }
        }
        core->runFrame(core);
        snprintf(path, sizeof(path), "%s/%06ld.pgm", out, k);
        f = fopen(path, "wb");
        if (f == NULL) return 1;
        fprintf(f, "P5\n160 96\n3\n");
        for (y = 0; y < 96; y++) {
            for (x = 0; x < 160; x++) {
                /* the emulator shows the four shades as greys, light to dark */
                color_t c = video[(y + 24) * width + x];
                unsigned lum = (unsigned) (c & 0xFF), shade = lum > 0xC0 ? 0 : lum > 0x80 ? 1 : lum > 0x30 ? 2 : 3;
                unsigned b = 0xA000 + (x >> 3) * 192 + y * 2, bit = 7 - (x & 7);
                unsigned meant = ((core->rawRead8(core, b, -1) >> bit) & 1) | (((core->rawRead8(core, b + 1, -1) >> bit) & 1) << 1);
                wrong += shade != meant;
                fputc((int) shade, f);
            }
        }
        fclose(f);
        mismatched += wrong != 0;
        printf("%ld %ld\n", k, frames);
        total += frames;
        if (frames > worst) worst = frames;
        k++;
    }
    fclose(in);
    fprintf(stderr, "gb_runner: %ld states shown; Game Boy frames per picture: mean %.1f, worst %ld; "
            "pictures that differ from the back buffer: %ld\n", k, k ? (double) total / k : 0.0, worst, mismatched);
    core->deinit(core);
    return mismatched ? 1 : 0;
}
