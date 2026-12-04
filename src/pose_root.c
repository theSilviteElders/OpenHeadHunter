/* pose_root.c -- see pose_root.h. */
#include "pose_root.h"
#include "root_motion.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "acm_play.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define POSE_ROOT_SLOTS 1024

static struct { RootMotionState rm; const void *anim; } s_st[POSE_ROOT_SLOTS];
static int s_init;

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_POSE_ROOT"); on = !(e && e[0] == '0'); }
    return on;
}

/* HH_POSE_TEST="<frame>:<object-name substring>:<aoa path>" -- at that
 * frame of the first matching object, what API[34] does: pose path,
 * the clip once.  Prints the position (and a hull corner) every 30 frames. */
void pose_root_test(GameObject *o, int slot)
{
    static int parsed = 0, at = -1, done = 0, frames = 0, target = -1;
    static char name[64], path[192];
    if (!parsed) {
        parsed = 1;
        const char *e = getenv("HH_POSE_TEST");
        if (e && sscanf(e, "%d:%63[^:]:%191s", &at, name, path) != 3) at = -1;
    }
    if (at < 0) return;
    if (slot == 0) frames++;
    if (!done && frames >= at && strcasestr(o->name, name)) {
        done = 1; target = slot;
        o->dc_draw_mode = 2;
        o->flags &= ~OBJ_FLAG_STATIC;                  /* as asw_loader.c does for an animated object */
        obj_play_anim(o, path, 0);
        o->anim_once = 1;
        fprintf(stderr, "[pose] Test: '%s' (Objekt %d) spielt %s bei (%.0f, %.0f, %.0f)\n",
                o->name, slot, path, o->pos[0], o->pos[1], o->pos[2]);
    }
    if (slot == target && frames % 30 == 0) {
        float c[3] = { 0, 0, 0 };
        if (o->aob_model && o->aob_model->hull_nverts > 0) obj_local_to_world(o, o->aob_model->hull_verts[0], c);
        fprintf(stderr, "[pose] Test Bild %d: Lage (%.0f, %.0f, %.0f), Huellenecke 0 (%.0f, %.0f, %.0f)\n",
                frames, o->pos[0], o->pos[1], o->pos[2], c[0], c[1], c[2]);
    }
}

void pose_root_tick(GameObject *o, int slot)
{
    if (!enabled() || !o || slot < 0 || slot >= POSE_ROOT_SLOTS) return;
    if (!s_init) { s_init = 1; for (int i = 0; i < POSE_ROOT_SLOTS; i++) root_motion_reset(&s_st[i].rm); }
    if (o->dc_draw_mode != 2 || !o->anim) { root_motion_reset(&s_st[slot].rm); s_st[slot].anim = NULL; return; }
    if (slot == asb_get_player_slot() || asb_enemy_index_for_object(slot) >= 0) return;
    if (acm_play_is_actor(slot)) { root_motion_reset(&s_st[slot].rm); s_st[slot].anim = NULL; return; }
    if (s_st[slot].anim != (const void *)o->anim) {     /* obj_play_anim replaced the set */
        root_motion_reset(&s_st[slot].rm);
        s_st[slot].anim = o->anim;
    }
    float b[3] = { o->pos[0], o->pos[1], o->pos[2] };
    int n = root_motion_step(o, &s_st[slot].rm, o->anim_reverse ? 1 : 0, RM_X | RM_Y | RM_Z);
    if (n && getenv("HH_POSE_ROOT_TRACE")) {
        static int shown = 0;
        if (shown++ < 400)
            fprintf(stderr, "[pose] '%s' Clip %d: (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f)\n", o->name, o->anim_clip,
                    b[0], b[1], b[2], o->pos[0], o->pos[1], o->pos[2]);
    }
}
