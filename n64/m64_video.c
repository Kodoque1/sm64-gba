/*
 * A video plugin for mupen64plus that reports each display list the game
 * hands to the graphics chip (the moment a frame's state is complete) to a
 * hook of n64/m64_runner.c.
 *
 * By itself it draws nothing and tells the game the list has been drawn.
 * With LADDER_VIDEO_FORWARD=/path/to/a/video/plugin.so in the environment it
 * passes every call on to that plugin, which draws the game's real picture;
 * the hook still runs first, and a second hook runs right after that plugin
 * has drawn the list (its depth buffer then holds exactly this frame).
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_types.h"
#include "m64p_plugin.h"

static GFX_INFO sGfx;
static void (*sHook)(unsigned char *rdram);
static void (*sDrawnHook)(void);
static void *sFwd; /* the plugin that draws, if any */

#define FWD(name) (sFwd ? dlsym(sFwd, name) : NULL)

EXPORT void CALL ladder_video_hook(void (*hook)(unsigned char *rdram)) { sHook = hook; }
EXPORT void CALL ladder_video_drawn_hook(void (*hook)(void)) { sDrawnHook = hook; }
/* the graphics task's header is in the signal processor's data memory */
EXPORT unsigned char *CALL ladder_video_dmem(void) { return sGfx.DMEM; }

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *context, void (*debug)(void *, int, const char *)) {
    const char *path = getenv("LADDER_VIDEO_FORWARD");
    if (path != NULL && path[0] != 0) {
        m64p_error (*f)(m64p_dynlib_handle, void *, void (*)(void *, int, const char *));
        sFwd = dlopen(path, RTLD_NOW);
        if (sFwd == NULL) {
            fprintf(stderr, "m64_video: %s\n", dlerror());
            return M64ERR_INPUT_NOT_FOUND;
        }
        f = (m64p_error (*)(m64p_dynlib_handle, void *, void (*)(void *, int, const char *))) dlsym(sFwd, "PluginStartup");
        return f(core, context, debug);
    }
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginShutdown(void) {
    m64p_error (*f)(void) = (m64p_error (*)(void)) FWD("PluginShutdown");
    return f ? f() : M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps) {
    m64p_error (*f)(m64p_plugin_type *, int *, int *, const char **, int *) =
        (m64p_error (*)(m64p_plugin_type *, int *, int *, const char **, int *)) FWD("PluginGetVersion");
    if (f) return f(type, version, api, name, caps);
    if (type) *type = M64PLUGIN_GFX;
    if (version) *version = 0x010000;
    if (api) *api = 0x020200;
    if (name) *name = "ladder: state at each display list, no picture";
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}
EXPORT int CALL InitiateGFX(GFX_INFO info) {
    int (*f)(GFX_INFO) = (int (*)(GFX_INFO)) FWD("InitiateGFX");
    sGfx = info;
    return f ? f(info) : 1;
}
EXPORT void CALL ProcessDList(void) {
    void (*f)(void) = (void (*)(void)) FWD("ProcessDList");
    if (sHook) sHook(sGfx.RDRAM);
    if (f) {
        f();
        if (sDrawnHook) sDrawnHook();
        return;
    }
    *sGfx.MI_INTR_REG |= 0x20; /* the graphics chip has finished the list */
    sGfx.CheckInterrupts();
}
#define VOID0(name) EXPORT void CALL name(void) { void (*f)(void) = (void (*)(void)) FWD(#name); if (f) f(); }
VOID0(ProcessRDPList)
VOID0(RomClosed)
VOID0(ChangeWindow)
VOID0(ShowCFB)
VOID0(UpdateScreen)
VOID0(ViStatusChanged)
VOID0(ViWidthChanged)
EXPORT int CALL RomOpen(void) {
    int (*f)(void) = (int (*)(void)) FWD("RomOpen");
    return f ? f() : 1;
}
EXPORT void CALL MoveScreen(int x, int y) {
    void (*f)(int, int) = (void (*)(int, int)) FWD("MoveScreen");
    if (f) f(x, y);
}
EXPORT void CALL ReadScreen2(void *dest, int *width, int *height, int front) {
    void (*f)(void *, int *, int *, int) = (void (*)(void *, int *, int *, int)) FWD("ReadScreen2");
    if (f) {
        f(dest, width, height, front);
        return;
    }
    if (width) *width = 0;
    if (height) *height = 0;
}
EXPORT void CALL SetRenderingCallback(void (*callback)(int)) {
    void (*f)(void (*)(int)) = (void (*)(void (*)(int))) FWD("SetRenderingCallback");
    if (f) f(callback);
}
EXPORT void CALL ResizeVideoOutput(int width, int height) {
    void (*f)(int, int) = (void (*)(int, int)) FWD("ResizeVideoOutput");
    if (f) f(width, height);
}
EXPORT void CALL FBRead(unsigned int addr) {
    void (*f)(unsigned int) = (void (*)(unsigned int)) FWD("FBRead");
    if (f) f(addr);
}
EXPORT void CALL FBWrite(unsigned int addr, unsigned int size) {
    void (*f)(unsigned int, unsigned int) = (void (*)(unsigned int, unsigned int)) FWD("FBWrite");
    if (f) f(addr, size);
}
EXPORT void CALL FBGetFrameBufferInfo(void *p) {
    void (*f)(void *) = (void (*)(void *)) FWD("FBGetFrameBufferInfo");
    if (f) f(p);
}
