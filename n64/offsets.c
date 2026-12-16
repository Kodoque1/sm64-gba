/*
 * Prints where the fields the ladder reads sit inside the game's structures,
 * from the decompilation's own headers (32-bit build: the same layout as on
 * the N64 for these structures, which hold no 64-bit fields).
 * Output: "name value" lines for tools/n64_addrs.py.
 */
#include <PR/ultratypes.h>
#include "sm64.h"
#include "types.h"
#include "engine/graph_node.h"
#include "game/camera.h"
#include "game/level_update.h"
#include "level_table.h"

#define OFS(type, field) ((unsigned) (unsigned long) &((type *) 0)->field)
int printf(const char *, ...);

int main(void) {
    printf("mario_action %u\n", OFS(struct MarioState, action));
    printf("mario_faceAngle %u\n", OFS(struct MarioState, faceAngle));
    printf("mario_pos %u\n", OFS(struct MarioState, pos));
    printf("mario_forwardVel %u\n", OFS(struct MarioState, forwardVel));
    printf("mario_floorHeight %u\n", OFS(struct MarioState, floorHeight));
    printf("mario_marioObj %u\n", OFS(struct MarioState, marioObj));
    printf("mario_area %u\n", OFS(struct MarioState, area));
    printf("mario_size %u\n", (unsigned) sizeof(struct MarioState));
    printf("obj_gfx_pos %u\n", OFS(struct Object, header.gfx.pos));
    printf("obj_gfx_angle %u\n", OFS(struct Object, header.gfx.angle));
    printf("obj_animID %u\n", OFS(struct Object, header.gfx.animInfo.animID));
    printf("obj_animYTrans %u\n", OFS(struct Object, header.gfx.animInfo.animYTrans));
    printf("obj_animFrame %u\n", OFS(struct Object, header.gfx.animInfo.animFrame));
    printf("obj_curAnim %u\n", OFS(struct Object, header.gfx.animInfo.curAnim));
    printf("obj_sharedChild %u\n", OFS(struct Object, header.gfx.sharedChild));
    printf("node_next %u\n", OFS(struct GraphNode, next));
    printf("node_children %u\n", OFS(struct GraphNode, children));
    printf("shadow_solidity %u\n", OFS(struct GraphNodeShadow, shadowSolidity));
    printf("scale_scale %u\n", OFS(struct GraphNodeScale, scale));
    printf("GRAPH_NODE_TYPE_SHADOW %u\n", (unsigned) GRAPH_NODE_TYPE_SHADOW);
    printf("GRAPH_NODE_TYPE_SCALE %u\n", (unsigned) GRAPH_NODE_TYPE_SCALE);
    printf("hud_flags %u\n", OFS(struct HudDisplay, flags));
    printf("lakitu_pos %u\n", OFS(struct LakituState, pos));
    printf("lakitu_focus %u\n", OFS(struct LakituState, focus));
    printf("LEVEL_BOB %u\n", (unsigned) LEVEL_BOB);
    printf("LEVEL_WF %u\n", (unsigned) LEVEL_WF);
    printf("LEVEL_CCM %u\n", (unsigned) LEVEL_CCM);
    printf("LEVEL_BITDW %u\n", (unsigned) LEVEL_BITDW);
    return 0;
}
