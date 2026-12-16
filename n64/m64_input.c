/*
 * An input plugin for mupen64plus with one controller whose buttons and
 * stick are set by the program that loaded it (n64/m64_runner.c).
 */
#include <stdint.h>
#include <string.h>
#define M64P_PLUGIN_PROTOTYPES 1
#include "m64p_types.h"
#include "m64p_plugin.h"

static uint32_t sKeys;

/* bits 0-15: buttons as in BUTTONS (right, left, down, up, start, Z, B, A, C right, C left, C down, C up, R, L);
 * bits 16-23: stick x, bits 24-31: stick y (signed) */
EXPORT void CALL ladder_input_set(uint32_t value) { sKeys = value; }

EXPORT m64p_error CALL PluginStartup(m64p_dynlib_handle core, void *context, void (*debug)(void *, int, const char *)) {
    (void) core; (void) context; (void) debug;
    return M64ERR_SUCCESS;
}
EXPORT m64p_error CALL PluginShutdown(void) { return M64ERR_SUCCESS; }
EXPORT m64p_error CALL PluginGetVersion(m64p_plugin_type *type, int *version, int *api, const char **name, int *caps) {
    if (type) *type = M64PLUGIN_INPUT;
    if (version) *version = 0x010000;
    if (api) *api = 0x020100;
    if (name) *name = "ladder: scripted controller";
    if (caps) *caps = 0;
    return M64ERR_SUCCESS;
}
EXPORT void CALL InitiateControllers(CONTROL_INFO info) {
    int k;
    for (k = 0; k < 4; k++) {
        info.Controls[k].Present = k == 0;
        info.Controls[k].RawData = 0;
        info.Controls[k].Plugin = PLUGIN_NONE;
    }
}
EXPORT void CALL GetKeys(int control, BUTTONS *keys) { keys->Value = control == 0 ? sKeys : 0; }
EXPORT void CALL ControllerCommand(int control, unsigned char *command) { (void) control; (void) command; }
EXPORT void CALL ReadController(int control, unsigned char *command) { (void) control; (void) command; }
EXPORT int CALL RomOpen(void) { return 1; }
EXPORT void CALL RomClosed(void) {}
EXPORT void CALL SDL_KeyDown(int keymod, int keysym) { (void) keymod; (void) keysym; }
EXPORT void CALL SDL_KeyUp(int keymod, int keysym) { (void) keymod; (void) keysym; }
