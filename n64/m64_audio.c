/*
 * An audio plugin for mupen64plus that keeps what the game plays: every
 * buffer the game hands to its audio interface is appended to the file named
 * by LADDER_AUDIO_OUT, as 16-bit little-endian stereo. Nothing is played and
 * nothing waits, so the emulator runs as fast as without it.
 * n64/m64_runner.c asks how many bytes have been written at each display
 * list, which is how a state's sound is found again.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_types.h"
#include "m64p_plugin.h"

static AUDIO_INFO sInfo;
static FILE *sOut;
static unsigned long sBytes;
static unsigned sRate;

EXPORT unsigned long CALL ladder_audio_position(void) { return sBytes; }
EXPORT unsigned CALL ladder_audio_rate(void) { return sRate; }

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *context, void (*debug)(void *, int, const char *)) {
    const char *path = getenv("LADDER_AUDIO_OUT");
    (void) core; (void) context; (void) debug;
    if (path != NULL && path[0] != 0) sOut = fopen(path, "wb");
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginShutdown(void) {
    if (sOut != NULL) fclose(sOut);
    sOut = NULL;
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps) {
    if (type) *type = M64PLUGIN_AUDIO;
    if (version) *version = 0x010000;
    if (api) *api = 0x020000;
    if (name) *name = "ladder: the game's sound to a file";
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}
EXPORT int CALL InitiateAudio(AUDIO_INFO info) {
    sInfo = info;
    return 1;
}
EXPORT void CALL AiDacrateChanged(int system) {
    /* the audio clock divided by the rate register: NTSC, PAL, MPAL */
    static const unsigned clock[3] = { 48681812, 49656530, 48628316 };
    sRate = clock[system >= 0 && system < 3 ? system : 0] / (*sInfo.AI_DACRATE_REG + 1);
}
EXPORT void CALL AiLenChanged(void) {
    /* samples sit in the console's memory as big-endian left, right; the
     * emulator keeps that memory as host-order 32-bit words */
    const unsigned char *p = sInfo.RDRAM + (*sInfo.AI_DRAM_ADDR_REG & 0xFFFFFF);
    unsigned len = *sInfo.AI_LEN_REG, i;
    if (sOut == NULL) return;
    for (i = 0; i + 4 <= len; i += 4) {
        unsigned char s[4] = { p[i + 2], p[i + 3], p[i], p[i + 1] };
        fwrite(s, 1, 4, sOut);
    }
    sBytes += len & ~3u;
}
EXPORT void CALL ProcessAList(void) {}
EXPORT void CALL RomClosed(void) {}
EXPORT int CALL RomOpen(void) { return 1; }
EXPORT void CALL SetSpeedFactor(int percent) { (void) percent; }
EXPORT void CALL VolumeUp(void) {}
EXPORT void CALL VolumeDown(void) {}
EXPORT int CALL VolumeGetLevel(void) { return 100; }
EXPORT void CALL VolumeSetLevel(int level) { (void) level; }
EXPORT void CALL VolumeMute(void) {}
EXPORT const char *CALL VolumeGetString(void) { return "100%"; }
