/*
 * The top of the ladder: the real game on an N64 emulator (mupen64plus),
 * headless, and its state read once per game frame.
 *
 *   m64_runner ROM --addrs FILE --states OUT [--frames N] [--keys FILE] [--log FILE]
 *
 * The ROM is the user's own copy. Nothing is drawn: a video plugin of ours
 * (n64/m64_video.c) only signals each display list the game submits, which
 * is the moment a frame's state is complete. At that moment the runner reads
 * the level, Mario, his object's animation and the camera from the emulated
 * memory, at the addresses the decompilation gives (FILE, made by
 * tools/n64_addrs.py), and appends one struct MailState (demo/mailbox.h) to
 * OUT for every frame spent in a level the consoles below can draw.
 *
 *   --frames N   stop after N display lists (game frames, 30 a second)
 *   --keys FILE  controller script: lines "first last KEYS", game frames
 *                inclusive; KEYS from A B Z S(start) L R ^ v < > (stick)
 *   --shots DIR  also draw the game (a stock video plugin, software OpenGL:
 *                run under xvfb-run) and write the picture that shows each
 *                state as DIR/NNNNNN.ppm, numbered like the states
 *   --depth DIR  with --shots: also write each state's depth picture as
 *                DIR/NNNNNN.z (header "Z1\nW H\n", then W*H floats)
 *   --poses FILE --mario-parts FILE
 *                also write, per state, Mario's pose as the game handed it
 *                to the graphics chip: for each of his 20 animated parts the
 *                matrix from the part's own coordinates to the view (struct
 *                MailPose, demo/mailbox.h). FILE 2 is tools/mario_parts.py's
 *                table of his display lists.
 *   --audio FILE --audio-index FILE
 *                also keep the game's sound (n64/m64_audio.c): FILE 1 gets
 *                16-bit little-endian stereo, FILE 2 one line "rate" and
 *                then, per state, the bytes of FILE 1 written before the
 *                state's display list and before the next one: its sound
 *   --no-mario   the game does not draw Mario (his model's scale is set to
 *                zero and his shadow made transparent; the simulation is not
 *                touched: the states are the same)
 *   --no-hud     the game does not draw its HUD, nor any text on the picture
 *   --log FILE   one line per game frame: frame, the emulator's video
 *                interrupt count, level number, Mario's action and position,
 *                the game's field of view in degrees, whether a state was written
 */
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m64p_types.h"
#include "mailbox.h"

#define PLUGIN_DIR "/usr/lib/x86_64-linux-gnu/mupen64plus"

typedef m64p_error (*CoreStartupFn)(int, const char *, const char *, void *, void (*)(void *, int, const char *),
                                    void *, void (*)(void *, m64p_core_param, int));
typedef m64p_error (*CoreShutdownFn)(void);
typedef m64p_error (*CoreAttachPluginFn)(m64p_plugin_type, m64p_dynlib_handle);
typedef m64p_error (*CoreDetachPluginFn)(m64p_plugin_type);
typedef m64p_error (*CoreDoCommandFn)(m64p_command, int, void *);
typedef m64p_error (*ConfigOpenSectionFn)(const char *, m64p_handle *);
typedef m64p_error (*ConfigSetParameterFn)(m64p_handle, const char *, m64p_type, const void *);
typedef m64p_error (*PluginStartupFn)(m64p_dynlib_handle, void *, void (*)(void *, int, const char *));

static CoreDoCommandFn sCoreDoCommand;
static void (*sInputSet)(uint32_t);
static int sVerbose;

static void on_debug(void *context, int level, const char *message) {
    if (sVerbose || level <= M64MSG_ERROR) fprintf(stderr, "[%s] %s\n", (const char *) context, message);
}

/* ---------- addresses and offsets (tools/n64_addrs.py) ---------- */

static struct { char name[40]; uint32_t value; } sAddrs[64];
static int sNumAddrs;

static void load_addrs(const char *path) {
    FILE *f = fopen(path, "r");
    char name[40];
    unsigned long value;
    if (f == NULL) {
        fprintf(stderr, "m64_runner: cannot read %s\n", path);
        exit(2);
    }
    while (sNumAddrs < 64 && fscanf(f, "%39s %li", name, (long *) &value) == 2) {
        strcpy(sAddrs[sNumAddrs].name, name);
        sAddrs[sNumAddrs].value = (uint32_t) value;
        sNumAddrs++;
    }
    fclose(f);
}

static uint32_t addr(const char *name) {
    int i;
    for (i = 0; i < sNumAddrs; i++) {
        if (strcmp(sAddrs[i].name, name) == 0) return sAddrs[i].value;
    }
    fprintf(stderr, "m64_runner: no \"%s\" in the address file\n", name);
    exit(2);
}

/* ---------- emulated memory: big-endian values, stored by mupen64plus as host-order 32-bit words ---------- */

static unsigned char *sRdram;

static uint32_t r32(uint32_t a) {
    uint32_t v;
    memcpy(&v, sRdram + (a & 0x7FFFFC), 4);
    return v;
}
static int16_t r16(uint32_t a) {
    uint16_t v;
    memcpy(&v, sRdram + ((a & 0x7FFFFE) ^ 2), 2);
    return (int16_t) v;
}
static float rf(uint32_t a) {
    uint32_t v = r32(a);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* ---------- controller script ---------- */

static struct { long first, last; uint32_t keys; } sKeyRanges[512];
static int sNumKeyRanges;

static void load_keys(const char *path) {
    FILE *f = fopen(path, "r");
    char line[256];
    if (f == NULL) {
        fprintf(stderr, "m64_runner: cannot read %s\n", path);
        exit(2);
    }
    while (fgets(line, sizeof(line), f) != NULL && sNumKeyRanges < 512) {
        long a, b;
        char names[64];
        const char *p;
        uint32_t keys = 0;
        int sx = 0, sy = 0;
        if (line[0] == '#' || sscanf(line, "%ld %ld %63s", &a, &b, names) != 3) continue;
        for (p = names; *p; p++) {
            switch (*p) {
                case 'A': keys |= 0x0080; break;
                case 'B': keys |= 0x0040; break;
                case 'Z': keys |= 0x0020; break;
                case 'S': keys |= 0x0010; break;
                case 'R': keys |= 0x1000; break;
                case 'L': keys |= 0x2000; break;
                case '^': sy = 80; break;
                case 'v': sy = -80; break;
                case '<': sx = -80; break;
                case '>': sx = 80; break;
            }
        }
        keys |= ((uint32_t) (uint8_t) (int8_t) sx << 16) | ((uint32_t) (uint8_t) (int8_t) sy << 24);
        sKeyRanges[sNumKeyRanges].first = a;
        sKeyRanges[sNumKeyRanges].last = b;
        sKeyRanges[sNumKeyRanges].keys = keys;
        sNumKeyRanges++;
    }
    fclose(f);
}

/* ---------- one game frame ---------- */

static FILE *sStates, *sLog;
static long sFrame, sMaxFrames = 3000, sWritten;
static unsigned sVi; /* video interrupts so far (60 a second): the emulator's own frame count */
static const char *sShots, *sDepth;
static long sDepthState = -1; /* the state whose display list is being drawn */
static void (*sGlReadPixels)(int, int, int, int, unsigned, unsigned, void *);
static int sNoMario, sNoHud;
static long sShotState = -1; /* the state whose picture comes next */
static unsigned sShotVi;

/* The picture that shows a state is on screen one video interrupt after the
 * state was read (found by aligning Mario between the consoles' pictures). */
static void on_vi(unsigned int index) {
    sVi = index;
    if (sShots != NULL && sShotState >= 0 && index == sShotVi + 1) {
        static unsigned char *buf;
        int size = 0, w, h, y;
        char path[512];
        FILE *f;
        sCoreDoCommand(M64CMD_CORE_STATE_QUERY, M64CORE_VIDEO_SIZE, &size);
        w = (size >> 16) & 0xFFFF;
        h = size & 0xFFFF;
        if (w > 0 && h > 0) {
            if (buf == NULL) buf = malloc((size_t) w * h * 3);
            sCoreDoCommand(M64CMD_READ_SCREEN, 0, buf);
            snprintf(path, sizeof(path), "%s/%06ld.ppm", sShots, sShotState);
            f = fopen(path, "wb");
            if (f != NULL) {
                fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (y = h - 1; y >= 0; y--) fwrite(buf + (size_t) y * w * 3, 1, (size_t) w * 3, f); /* stored bottom up */
                fclose(f);
            }
        }
        sShotState = -1;
    }
}

/* Right after the video plugin has drawn a state's display list its depth
 * buffer holds that frame and nothing else: the game clears it at the start
 * of each list. Stored top row first, as the plugin's window depth (0 near
 * plane, 1 far plane or nothing drawn); tools/ladder_common.py turns it into
 * a distance. */
static void on_drawn(void) {
    static float *buf;
    int size = 0, w, h, y;
    char path[512];
    FILE *f;
    if (sDepth == NULL || sDepthState < 0 || sGlReadPixels == NULL) return;
    sCoreDoCommand(M64CMD_CORE_STATE_QUERY, M64CORE_VIDEO_SIZE, &size);
    w = (size >> 16) & 0xFFFF;
    h = size & 0xFFFF;
    if (w > 0 && h > 0) {
        if (buf == NULL) buf = malloc((size_t) w * h * sizeof(float));
        sGlReadPixels(0, 0, w, h, 0x1902 /* GL_DEPTH_COMPONENT */, 0x1406 /* GL_FLOAT */, buf);
        snprintf(path, sizeof(path), "%s/%06ld.z", sDepth, sDepthState);
        f = fopen(path, "wb");
        if (f != NULL) {
            fprintf(f, "Z1\n%d %d\n", w, h);
            for (y = h - 1; y >= 0; y--) fwrite(buf + (size_t) y * w, sizeof(float), (size_t) w, f);
            fclose(f);
        }
    }
    sDepthState = -1;
}

/* ---------- Mario's pose, from the display list ----------
 * For every part the game draws it sends a matrix (model to view space,
 * loaded whole) and then the part's display list, at the top level of the
 * frame's list. We scan that level, remember the last matrix, and when a
 * display list is one of Mario's take the matrix as that part's. */
static FILE *sPoses;
static unsigned char *(*sVideoDmem)(void);
static struct { uint32_t addr; int part, own; } sMarioDls[128];
static int sNumMarioDls;

static void load_mario_parts(const char *path) {
    FILE *f = fopen(path, "r");
    unsigned long a;
    int part, own;
    if (f == NULL) {
        fprintf(stderr, "m64_runner: cannot read %s\n", path);
        exit(2);
    }
    while (sNumMarioDls < 128 && fscanf(f, "%li %d %d", (long *) &a, &part, &own) == 3) {
        sMarioDls[sNumMarioDls].addr = (uint32_t) a;
        sMarioDls[sNumMarioDls].part = part;
        sMarioDls[sNumMarioDls].own = own;
        sNumMarioDls++;
    }
    fclose(f);
}

static void write_pose(void) {
    struct MailPose pose;
    uint32_t seg[16], pc, mtx = 0, task;
    int n, k, own[MAIL_POSE_PARTS];
    memset(&pose, 0, sizeof(pose));
    memset(seg, 0, sizeof(seg));
    memset(own, 0, sizeof(own));
    memcpy(&task, sVideoDmem() + 0xFC0 + 48, 4); /* the task's data pointer: the display list */
    pc = task & 0x7FFFFF;
    for (n = 0; n < 200000; n++, pc += 8) {
        uint32_t w0 = r32(pc), w1 = r32(pc + 4), op = w0 >> 24;
        if (op == 0xB8) break;                                            /* end of the list */
        if (op == 0xBC && (w0 & 0xFF) == 0x06) seg[((w0 >> 10) & 0xF)] = w1 & 0x7FFFFF; /* a segment's base */
        else if (op == 0x01 && !((w0 >> 16) & 0x01)) mtx = w1;            /* a model-view matrix */
        else if (op == 0x06) {
            for (k = 0; k < sNumMarioDls; k++) {
                int p = sMarioDls[k].part, i, j;
                uint32_t m;
                if (sMarioDls[k].addr != w1) continue;
                if ((pose.valid >> p & 1) && own[p] >= sMarioDls[k].own) break;
                m = ((mtx >> 24) < 16 ? seg[mtx >> 24] : 0) + (mtx & 0xFFFFFF);
                for (i = 0; i < 4; i++) {
                    for (j = 0; j < 3; j++) {
                        int32_t fixed = (int32_t) ((uint32_t) (uint16_t) r16(m + 2 * (4 * i + j)) << 16
                                                   | (uint16_t) r16(m + 32 + 2 * (4 * i + j)));
                        double v = fixed / 65536.0;
                        long q;
                        if (j == 2) v = -v;          /* the game's view looks down -z; the consoles below look down +z */
                        q = lrint(i < 3 ? v * 1024.0 : v);
                        if (i < 3) q = q > 256 ? 256 : q < -256 ? -256 : q;
                        else q = q > 32767 ? 32767 : q < -32767 ? -32767 : q;
                        pose.m[p][i * 3 + j] = (int16_t) q;
                    }
                }
                pose.valid |= 1u << p;
                own[p] = sMarioDls[k].own;
                break;
            }
        }
    }
    fwrite(&pose, sizeof(pose), 1, sPoses);
}

static FILE *sAudioIndex;
static unsigned long (*sAudioPosition)(void);
static unsigned (*sAudioRate)(void);
static int sAudioPending; /* a state's sound ends at the next display list */

static void w16(uint32_t a, uint16_t v) { memcpy(sRdram + ((a & 0x7FFFFE) ^ 2), &v, 2); }
static uint32_t sLastTimer = 0xFFFFFFFFu;

static uint32_t float_bits(float f) {
    uint32_t v;
    memcpy(&v, &f, 4);
    return v;
}

static void on_display_list(unsigned char *rdram) {
    struct MailState s;
    uint32_t mario = addr("gMarioStates"), lakitu = addr("gLakituState");
    uint32_t obj, timer, action;
    int levelNum, level = -1, k, wrote = 0;
    float px, py, pz, fx, fy, fz, dx, dy, dz, hd;

    sRdram = rdram;
    if (sAudioIndex != NULL && sAudioPending) {
        fprintf(sAudioIndex, " %lu\n", sAudioPosition());
        sAudioPending = 0;
    }
    timer = r32(addr("gGlobalTimer"));
    levelNum = r16(addr("gCurrLevelNum"));
    obj = r32(addr("gMarioObject"));
    action = r32(mario + addr("mario_action"));

    if (levelNum == (int) addr("LEVEL_BOB")) level = 0;
    else if (levelNum == (int) addr("LEVEL_WF")) level = 1;
    else if (levelNum == (int) addr("LEVEL_CCM")) level = 2;
    else if (levelNum == (int) addr("LEVEL_BITDW")) level = 3;

    /* a state is written once per game frame, when Mario exists in a level the consoles below can draw */
    if (level >= 0 && (obj >> 24) == 0x80 && action != 0 && timer != sLastTimer) {
        memset(&s, 0, sizeof(s));
        s.level = level;
        s.quality = -1;
        s.globalTimer = timer;
        s.action = action;
        s.forwardVel = r32(mario + addr("mario_forwardVel"));
        s.floorHeight = r32(mario + addr("mario_floorHeight"));
        s.faceYaw = r16(mario + addr("mario_faceAngle") + 2);
        for (k = 0; k < 3; k++) {
            s.pos[k] = r32(mario + addr("mario_pos") + 4 * k);
            s.gfxPos[k] = r32(obj + addr("obj_gfx_pos") + 4 * k);
            s.gfxAngle[k] = r16(obj + addr("obj_gfx_angle") + 2 * k);
        }
        s.animID = (r32(obj + addr("obj_curAnim")) >> 24) == 0x80 ? r16(obj + addr("obj_animID")) : -1;
        s.animFrame = r16(obj + addr("obj_animFrame"));
        s.animYTrans = r16(obj + addr("obj_animYTrans"));
        /* the game's own camera: position and the point it looks at */
        px = rf(lakitu + addr("lakitu_pos"));
        py = rf(lakitu + addr("lakitu_pos") + 4);
        pz = rf(lakitu + addr("lakitu_pos") + 8);
        fx = rf(lakitu + addr("lakitu_focus"));
        fy = rf(lakitu + addr("lakitu_focus") + 4);
        fz = rf(lakitu + addr("lakitu_focus") + 8);
        dx = px - fx;
        dy = py - fy;
        dz = pz - fz;
        hd = sqrtf(dx * dx + dz * dz);
        s.cam[0] = (int) px;
        s.cam[1] = (int) py;
        s.cam[2] = (int) pz;
        s.camYaw = (uint32_t) (int) lrintf(atan2f(dx, dz) * (32768.0f / 3.14159265f)) & 0xFFFF;
        s.camPitch = (uint32_t) (int) lrintf(atan2f(dy, hd) * (32768.0f / 3.14159265f)) & 0xFFFF;
        fwrite(&s, sizeof(s), 1, sStates);
        if (sPoses != NULL) write_pose();
        if (sAudioIndex != NULL) {
            if (sWritten == 0) fprintf(sAudioIndex, "rate %u\n", sAudioRate());
            fprintf(sAudioIndex, "%lu", sAudioPosition());
            sAudioPending = 1;
        }
        sShotState = sWritten;
        sDepthState = sWritten;
        sShotVi = sVi;
        sWritten++;
        wrote = 1;
    }
    /* What this console is told not to draw. Mario's model is the game's
     * own: a shadow node whose child scales the body. With the scale at zero
     * and the shadow fully transparent nothing of him reaches the screen,
     * while his object is still processed, so his animation still advances
     * (the game moves Mario by it). The states must come out the same as in
     * a run that draws him; the Makefile target checks that. */
    if (sNoMario && (obj >> 24) == 0x80) {
        uint32_t node = r32(obj + addr("obj_sharedChild"));
        if ((node >> 24) == 0x80 && (uint16_t) r16(node) == addr("GRAPH_NODE_TYPE_SHADOW")) {
            uint32_t c = r32(node + addr("node_children"));
            int n;
            sRdram[((node + addr("shadow_solidity")) & 0x7FFFFF) ^ 3] = 0;
            for (n = 0; n < 8 && (c >> 24) == 0x80; n++, c = r32(c + addr("node_next"))) {
                if ((uint16_t) r16(c) == addr("GRAPH_NODE_TYPE_SCALE")) {
                    uint32_t zero = 0;
                    memcpy(sRdram + ((c + addr("scale_scale")) & 0x7FFFFC), &zero, 4);
                    break;
                }
            }
        }
    }
    if (sNoHud) {
        /* The HUD's meter goes with its flags. Its digits and icons, and the
         * demo's "PRESS START", are textured rectangles written straight into
         * the frame's display list: those are blanked here, on their way to
         * the graphics chip (a rectangle is three commands in this microcode).
         * The game never reads its display list back, and the states must
         * come out the same as without this; the Makefile checks that. */
        uint32_t task, pc;
        int n;
        w16(addr("gHudDisplay") + addr("hud_flags"), 0);
        if (sVideoDmem != NULL && sVideoDmem() != NULL) {
            memcpy(&task, sVideoDmem() + 0xFC0 + 48, 4);
            pc = task & 0x7FFFFF;
            for (n = 0; n < 200000; n++, pc += 8) {
                uint32_t op = r32(pc) >> 24;
                if (op == 0xB8) break;
                if (op == 0xE4 || op == 0xE5 || op == 0xB4 || op == 0xB3) {
                    memset(sRdram + (pc & 0x7FFFFC), 0, 8);
                }
            }
        }
    }
    sLastTimer = timer;
    if (sLog != NULL) {
        fprintf(sLog, "%ld vi %u level %d action %08x pos %.1f %.1f %.1f timer %u fov %.3f %s\n", sFrame, sVi, levelNum, action,
                rf(mario + addr("mario_pos")), rf(mario + addr("mario_pos") + 4), rf(mario + addr("mario_pos") + 8),
                timer, rf(addr("sFOVState") + 4) + rf(addr("sFOVState") + 8), wrote ? "state" : "-");
    }
    (void) float_bits;

    sFrame++;
    if (sInputSet != NULL) {
        uint32_t keys = 0;
        for (k = 0; k < sNumKeyRanges; k++) {
            if (sFrame >= sKeyRanges[k].first && sFrame <= sKeyRanges[k].last) keys |= sKeyRanges[k].keys;
        }
        sInputSet(keys);
    }
    if (sFrame >= sMaxFrames) sCoreDoCommand(M64CMD_STOP, 0, NULL);
}

static void *must_sym(void *lib, const char *name) {
    void *p = dlsym(lib, name);
    if (p == NULL) {
        fprintf(stderr, "m64_runner: %s not found\n", name);
        exit(2);
    }
    return p;
}

static void *must_open(const char *path) {
    void *lib = dlopen(path, RTLD_NOW);
    if (lib == NULL) {
        fprintf(stderr, "m64_runner: %s\n", dlerror());
        exit(2);
    }
    return lib;
}

int main(int argc, char **argv) {
    const char *statesPath = NULL, *addrsPath = NULL, *logPath = NULL;
    const char *videoPath = "build/n64/m64_video.so", *inputPath = "build/n64/m64_input.so";
    void *audio = NULL;
    void *core, *video, *input, *rsp;
    FILE *f;
    unsigned char *rom;
    long romSize;
    m64p_handle section;
    int i, zero = 0, emuMode = 2;

    if (argc < 2) {
        fprintf(stderr, "usage: %s rom.z64 --addrs FILE --states OUT [--frames N] [--keys FILE] [--log FILE]\n", argv[0]);
        return 2;
    }
    for (i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--states") == 0 && i + 1 < argc) statesPath = argv[++i];
        else if (strcmp(argv[i], "--addrs") == 0 && i + 1 < argc) addrsPath = argv[++i];
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) sMaxFrames = atol(argv[++i]);
        else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) load_keys(argv[++i]);
        else if (strcmp(argv[i], "--log") == 0 && i + 1 < argc) logPath = argv[++i];
        else if (strcmp(argv[i], "--plugins") == 0 && i + 2 < argc) { videoPath = argv[++i]; inputPath = argv[++i]; }
        else if (strcmp(argv[i], "--interpreter") == 0) emuMode = 0;
        else if (strcmp(argv[i], "--shots") == 0 && i + 1 < argc) sShots = argv[++i];
        else if (strcmp(argv[i], "--depth") == 0 && i + 1 < argc) sDepth = argv[++i];
        else if (strcmp(argv[i], "--poses") == 0 && i + 1 < argc) sPoses = fopen(argv[++i], "wb");
        else if (strcmp(argv[i], "--audio") == 0 && i + 1 < argc) setenv("LADDER_AUDIO_OUT", argv[++i], 1);
        else if (strcmp(argv[i], "--audio-index") == 0 && i + 1 < argc) sAudioIndex = fopen(argv[++i], "w");
        else if (strcmp(argv[i], "--mario-parts") == 0 && i + 1 < argc) load_mario_parts(argv[++i]);
        else if (strcmp(argv[i], "--no-mario") == 0) sNoMario = 1;
        else if (strcmp(argv[i], "--no-hud") == 0) sNoHud = 1;
        else if (strcmp(argv[i], "--verbose") == 0) sVerbose = 1;
        else {
            fprintf(stderr, "m64_runner: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    if (statesPath == NULL || addrsPath == NULL) {
        fprintf(stderr, "m64_runner: --addrs and --states are required\n");
        return 2;
    }
    load_addrs(addrsPath);
    sStates = fopen(statesPath, "wb");
    if (logPath != NULL) sLog = fopen(logPath, "w");
    if (sStates == NULL || (logPath != NULL && sLog == NULL)) {
        fprintf(stderr, "m64_runner: cannot write the output files\n");
        return 2;
    }

    f = fopen(argv[1], "rb");
    if (f == NULL) {
        fprintf(stderr, "m64_runner: cannot read %s\n", argv[1]);
        return 2;
    }
    fseek(f, 0, SEEK_END);
    romSize = ftell(f);
    fseek(f, 0, SEEK_SET);
    rom = malloc((size_t) romSize);
    if (fread(rom, 1, (size_t) romSize, f) != (size_t) romSize) return 2;
    fclose(f);

    core = must_open("libmupen64plus.so.2");
    sCoreDoCommand = (CoreDoCommandFn) must_sym(core, "CoreDoCommand");
    if (((CoreStartupFn) must_sym(core, "CoreStartup"))(0x020001, NULL, NULL, "core", on_debug, NULL, NULL) != M64ERR_SUCCESS) {
        fprintf(stderr, "m64_runner: the emulator core did not start\n");
        return 2;
    }
    if (((ConfigOpenSectionFn) must_sym(core, "ConfigOpenSection"))("Core", &section) == M64ERR_SUCCESS) {
        ConfigSetParameterFn set = (ConfigSetParameterFn) must_sym(core, "ConfigSetParameter");
        set(section, "R4300Emulator", M64TYPE_INT, &emuMode);
        set(section, "OnScreenDisplay", M64TYPE_BOOL, &zero);
        set(section, "AutoStateSlotIncrement", M64TYPE_BOOL, &zero);
        /* nothing is kept between runs: saves go to a scratch folder */
        set(section, "SaveSRAMPath", M64TYPE_STRING, "build/n64/save/");
        set(section, "SaveStatePath", M64TYPE_STRING, "build/n64/save/");
        set(section, "ScreenshotPath", M64TYPE_STRING, "build/n64/save/");
    }
    if (sShots != NULL) {
        /* the stock plugin draws; ours stays in front of it for the hook */
        int w = 640, h = 480, one = 1;
        m64p_handle vg;
        setenv("LADDER_VIDEO_FORWARD", PLUGIN_DIR "/mupen64plus-video-rice.so", 1);
        if (((ConfigOpenSectionFn) must_sym(core, "ConfigOpenSection"))("Video-General", &vg) == M64ERR_SUCCESS) {
            ConfigSetParameterFn set = (ConfigSetParameterFn) must_sym(core, "ConfigSetParameter");
            set(vg, "ScreenWidth", M64TYPE_INT, &w);
            set(vg, "ScreenHeight", M64TYPE_INT, &h);
            set(vg, "Fullscreen", M64TYPE_BOOL, &zero);
            (void) one;
        }
    }
    if (sCoreDoCommand(M64CMD_ROM_OPEN, (int) romSize, rom) != M64ERR_SUCCESS) {
        fprintf(stderr, "m64_runner: the emulator refused the ROM\n");
        return 2;
    }

    video = must_open(videoPath);
    input = must_open(inputPath);
    rsp = must_open(PLUGIN_DIR "/mupen64plus-rsp-hle.so");
    ((PluginStartupFn) must_sym(video, "PluginStartup"))(core, "video", on_debug);
    ((PluginStartupFn) must_sym(input, "PluginStartup"))(core, "input", on_debug);
    ((PluginStartupFn) must_sym(rsp, "PluginStartup"))(core, "rsp", on_debug);
    ((void (*)(void (*)(unsigned char *))) must_sym(video, "ladder_video_hook"))(on_display_list);
    sVideoDmem = (unsigned char *(*)(void)) must_sym(video, "ladder_video_dmem");
    if (sDepth != NULL) {
        sGlReadPixels = (void (*)(int, int, int, int, unsigned, unsigned, void *)) must_sym(must_open("libGL.so.1"), "glReadPixels");
        ((void (*)(void (*)(void))) must_sym(video, "ladder_video_drawn_hook"))(on_drawn);
    }
    sInputSet = (void (*)(uint32_t)) must_sym(input, "ladder_input_set");
    if (sAudioIndex != NULL) {
        audio = must_open("build/n64/m64_audio.so");
        ((PluginStartupFn) must_sym(audio, "PluginStartup"))(core, "audio", on_debug);
        sAudioPosition = (unsigned long (*)(void)) must_sym(audio, "ladder_audio_position");
        sAudioRate = (unsigned (*)(void)) must_sym(audio, "ladder_audio_rate");
    }
    {
        CoreAttachPluginFn attach = (CoreAttachPluginFn) must_sym(core, "CoreAttachPlugin");
        if (attach(M64PLUGIN_GFX, video) != M64ERR_SUCCESS || attach(M64PLUGIN_AUDIO, audio) != M64ERR_SUCCESS
            || attach(M64PLUGIN_INPUT, input) != M64ERR_SUCCESS || attach(M64PLUGIN_RSP, rsp) != M64ERR_SUCCESS) {
            fprintf(stderr, "m64_runner: a plugin did not attach\n");
            return 2;
        }
    }
    sCoreDoCommand(M64CMD_SET_FRAME_CALLBACK, 0, (void *) on_vi);
    sCoreDoCommand(M64CMD_CORE_STATE_SET, M64CORE_SPEED_LIMITER, &zero);
    sCoreDoCommand(M64CMD_EXECUTE, 0, NULL);

    fclose(sStates);
    if (sAudioIndex != NULL) fclose(sAudioIndex);
    if (sLog != NULL) fclose(sLog);
    fprintf(stderr, "m64_runner: %ld game frames, %ld states written\n", sFrame, sWritten);
    {
        CoreDetachPluginFn detach = (CoreDetachPluginFn) must_sym(core, "CoreDetachPlugin");
        detach(M64PLUGIN_RSP);
        detach(M64PLUGIN_INPUT);
        detach(M64PLUGIN_AUDIO);
        detach(M64PLUGIN_GFX);
    }
    sCoreDoCommand(M64CMD_ROM_CLOSE, 0, NULL);
    ((CoreShutdownFn) must_sym(core, "CoreShutdown"))();
    return sFrame > 0 ? 0 : 3;
}
