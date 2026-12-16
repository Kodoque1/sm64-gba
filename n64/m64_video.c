/*
 * A video plugin for mupen64plus that draws nothing: every time the game
 * hands a display list to the graphics chip, it calls a hook (the moment a
 * frame's state is complete) and tells the game the list has been drawn.
 * Used by n64/m64_runner.c to read the game's state once per game frame.
 */
#include <stdint.h>
#include <string.h>
#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_types.h"
#include "m64p_plugin.h"

static GFX_INFO sGfx;
static void (*sHook)(unsigned char *rdram);

EXPORT void CALL ladder_video_hook(void (*hook)(unsigned char *rdram)) { sHook = hook; }

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *context, void (*debug)(void *, int, const char *)) {
    (void) core; (void) context; (void) debug;
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginShutdown(void) { return M64ERR_SUCCESS; }
EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps) {
    if (type) *type = M64PLUGIN_GFX;
    if (version) *version = 0x010000;
    if (api) *api = 0x020200;
    if (name) *name = "ladder: state at each display list, no picture";
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}
EXPORT int CALL InitiateGFX(GFX_INFO info) { sGfx = info; return 1; }
EXPORT void CALL ProcessDList(void) {
    if (sHook) sHook(sGfx.RDRAM);
    *sGfx.MI_INTR_REG |= 0x20; /* the graphics chip has finished the list */
    sGfx.CheckInterrupts();
}
EXPORT void CALL ProcessRDPList(void) {}
EXPORT int CALL RomOpen(void) { return 1; }
EXPORT void CALL RomClosed(void) {}
EXPORT void CALL ChangeWindow(void) {}
EXPORT void CALL MoveScreen(int x, int y) { (void) x; (void) y; }
EXPORT void CALL ShowCFB(void) {}
EXPORT void CALL UpdateScreen(void) {}
EXPORT void CALL ViStatusChanged(void) {}
EXPORT void CALL ViWidthChanged(void) {}
EXPORT void CALL ReadScreen2(void *dest, int *width, int *height, int front) {
    (void) dest; (void) front;
    if (width) *width = 0;
    if (height) *height = 0;
}
EXPORT void CALL SetRenderingCallback(void (*callback)(int)) { (void) callback; }
EXPORT void CALL ResizeVideoOutput(int width, int height) { (void) width; (void) height; }
EXPORT void CALL FBRead(unsigned int addr) { (void) addr; }
EXPORT void CALL FBWrite(unsigned int addr, unsigned int size) { (void) addr; (void) size; }
EXPORT void CALL FBGetFrameBufferInfo(void *p) { (void) p; }
