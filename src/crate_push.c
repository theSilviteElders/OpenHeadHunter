/* crate_push.c -- player state 8: grab, push and pull a crate (693).
 * The ROM sources are listed in crate_push.h. */
#include "footsteps.h"
#include "crate_push.h"
#include "push_grid.h"
#include "positional_audio.h"
#include "root_motion.h"
#include "asb_vm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { ST_NONE, ST_GRAB, ST_PUSH_IN, ST_PUSH, ST_PUSH_OUT, ST_PULL_IN, ST_PULL, ST_PULL_OUT, ST_CLIMB };

/* FUN_8c10ba30's constants. */
#define CP_SCAN_DIST2   40000.0f   /* FUN_8c048a0a: 200 units */
#define CP_AXIS_TOL     0.349f     /* 20 degrees off the axis */
#define CP_YAW_TOL      0.5236f    /* 30 degrees off the hero's yaw */
#define CP_IDEAL_OFS    55.0f      /* the ideal standing point ... */
#define CP_IDEAL_DIST2  8100.0f    /* ... within 90 units */
#define CP_GRAB_OFS     117.0f     /* the grab point, crate - d*117 */
#define CP_STICK        0.5f       /* +0x80 threshold */
#define CP_CLIMB_OFS    100.505f   /* FUN_8c10b6d4: the climb point, crate - d*100.5 */
#define CP_CLIMB_DIST2  19600.0f   /* ... within 140 units */
#define CP_CLIMB_FRAMES 10         /* DAT_8c20bd84 = 10 * DAT_8c147b44 (1.0) */

static struct {
    int   state;
    int   grid, entry;
    int   dx, dz;                 /* push axis in cells, hero -> crate */
    int   can_push, can_pull;     /* +0x230 / +0x234 */
    float grab_from[3];           /* hero position when the grab began */
    float slide_from[3];          /* crate position when the slide began */
    int   committed;              /* FUN_8c048de4 done for this loop */
    int   loop_sound;             /* CRATEWOOD_LOOP emitter, or -1 */
    float rev_t;                  /* reverse play clock (CRATE_GRAB_* back) */
    float last_dt;
    RootMotionState rm;           /* the hero's clip travel (696) */
    int   hint;                   /* DAT_8c20bd84: frames of pushing into a climbable side left */
    float target[3];              /* +0x360/+0x364: the approach point */
} g = { ST_NONE, -1, -1, 0, 0, 0, 0, {0}, {0}, 0, -1, 0.0f, 0.0f, { -1, -1 }, CP_CLIMB_FRAMES, {0} };

int crate_push_active(void) { return g.state != ST_NONE; }
static int g_clip_own = -1;            /* (1696) the clip this module last started on the hero */
static int   g_climb_clip = -1;           /* (1698) CLIMB_OBSTACLE's index on the hero ... */
static float g_climb_y0, g_climb_rise;   /* ... where he stood, and how far pos[1] has gone up since */

/* (1698) CLIMB_OBSTACLE carries the same 110 twice: POS2's y sum, and HGT_
 * 99 -> 209.  On the DC the origin IS the hip, so it moves by POS2 alone and
 * HGT_ only says where the feet are (FUN_8c0ff994).  The port's pos is the
 * feet and the hip hangs at pos + HGT_: with pos carried up by POS2 he rose
 * 220, floated above the walkway and dropped.  Returns what to take off this
 * clip's HGT_ -- also while it is blended out after the climb.
 * HH_CLIMB_HIP_OLD=1 = old. */
float crate_push_clip_rise(const GameObject *o, int clip)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CLIMB_HIP_OLD"); old = (e && e[0] == '1'); }
    if (old || clip < 0 || clip != g_climb_clip) return 0.0f;
    ObjectManager *mgr = objman_get_global();
    return mgr && o == objman_get(mgr, asb_get_player_slot()) ? g_climb_rise : 0.0f;
}

int crate_push_climbing(void) { return g.state == ST_CLIMB; }
const GameObject *crate_push_held(void) { return g.state != ST_NONE ? push_grid_entry_object(g.grid, g.entry) : NULL; }

static int clip_index(const GameObject *o, const char *name)
{
    if (!o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

/* Play `name` once and hold its last frame (the DC's one-shot clips). */
static int play_once(GameObject *o, const char *name)
{
    int idx = clip_index(o, name);
    if (idx < 0) { fprintf(stderr, "[crate] clip %s missing\n", name); return 0; }
    obj_blend_to_clip(o, idx);
    o->anim_once = 1;
    g_clip_own = idx;
    root_motion_reset(&g.rm);
    return 1;
}

/* 0..1 through the current one-shot clip. */
static float clip_progress(const GameObject *o)
{
    if (!o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 1.0f;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    if (c->frame_count <= 1) return 1.0f;
    float p = o->anim_time * (float)c->fps / (float)(c->frame_count - 1);
    return p < 0.0f ? 0.0f : (p > 1.0f ? 1.0f : p);
}

static float clip_seconds(const GameObject *o)
{
    if (!o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0.0f;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    return c->fps > 0 ? (float)(c->frame_count - 1) / (float)c->fps : 0.0f;
}

static float wrap_pi(float a)
{
    while (a >  (float)M_PI) a -= 2.0f * (float)M_PI;
    while (a < -(float)M_PI) a += 2.0f * (float)M_PI;
    return a;
}

/* FUN_8c048a0a's cell tests for one crate, given the axis (dx,dz). */
static void cell_checks(int grid, int entry, int dx, int dz, int *can_push, int *can_pull)
{
    int cx = 0, cy = 0;
    unsigned char f[4];
    push_grid_entry_cell(grid, entry, &cx, &cy);
    *can_push = push_grid_cell_flags(grid, cx + dx, cy + dz, f) && f[0] && !f[3];
    *can_pull = push_grid_cell_flags(grid, cx - 2 * dx, cy - 2 * dz, f) && f[1] && !f[3] &&
                push_grid_cell_flags(grid, cx - dx, cy - dz, f) && f[0] && !f[3];
}

/* (1774) the loop runs on the hero's own emitter ctx+0x3c4 (0x8c108dd4;
 * 3000..10000, as the NeuroStunner's charge), the end knock is a one-shot
 * with ref = reach = 100000 (0x8c108e34) -- never attenuated */
static void sound_stop(const float at[3])
{
    if (g.loop_sound >= 0) {
        pos_audio_emitter_free(g.loop_sound);
        g.loop_sound = -1;
        pos_audio_emitter_start("Misc\\CRATEWOODEND", at[0], at[1], at[2], 100000.0f, 100000.0f, 1.0f, 0, 1);
    }
}

static void sound_start(const float at[3])
{
    if (g.loop_sound < 0)
        g.loop_sound = pos_audio_emitter_start("Misc\\CRATEWOOD_LOOP", at[0], at[1], at[2],
                                               3000.0f, 10000.0f, 1.0f, 1, 1);
}

static void let_go(GameObject *hero)
{
    GameObject *crate = push_grid_entry_object(g.grid, g.entry);
    if (crate) sound_stop(crate->pos);
    hero->anim_once = 0;
    if (hero->anim && hero->anim->clip_count > 0) obj_blend_to_clip(hero, 0);   /* STAND */
    g.state = ST_NONE;
    g.grid = g.entry = -1;
    g.hint = CP_CLIMB_FRAMES;
}

void crate_push_reset(void)
{
    if (g.loop_sound >= 0) pos_audio_emitter_free(g.loop_sound);
    g.loop_sound = -1;
    g.state = ST_NONE;
    g.grid = g.entry = -1;
    g.hint = CP_CLIMB_FRAMES;
}

/* FUN_8c048a0a + FUN_8c10ba30's idle half: is there a crate to grab, and
 * did the button ask for it?  Returns 1 when the grab began. */
static int scan(GameObject *hero, int action, float mx, float mz)
{
    int in_front = 0;                                /* DAT_8c20bd80 */
    for (int gi = 0; gi < push_grid_count(); gi++) {
        if (!push_grid_is_active(gi)) continue;
        const PushGridDef *def = push_grid_def(gi);
        for (int e = 0; e < def->count && e < PUSH_GRID_MAX_ENTRIES; e++) {
            GameObject *crate = push_grid_entry_object(gi, e);
            if (!crate) continue;
            float vx = crate->pos[0] - hero->pos[0];
            float vz = crate->pos[2] - hero->pos[2];
            float d2 = vx * vx + vz * vz;
            if (d2 >= CP_SCAN_DIST2 || d2 <= 0.0f) continue;
            {   /* standing on it already: nothing to grab or climb */
                float mn[3], mx[3];
                if (push_grid_entry_box(gi, e, mn, mx) && hero->pos[1] > (mn[1] + mx[1]) * 0.5f) continue;
            }
            int dx = 0, dz = 0;
            if (fabsf(vx) > fabsf(vz)) dx = vx < 0.0f ? -1 : 1;
            else                       dz = vz < 0.0f ? -1 : 1;
            int can_push, can_pull;
            cell_checks(gi, e, dx, dz, &can_push, &can_pull);

            /* FUN_8c10ba30: bearing within 20 degrees of the axis ... */
            float len = sqrtf(d2);
            float cosang = (vx * (float)dx + vz * (float)dz) / len;
            if (cosang > 1.0f) cosang = 1.0f;
            if (acosf(cosang) > CP_AXIS_TOL) continue;
            /* ... the hero facing the crate within 30 degrees ... */
            float yaw = obj_yaw_for_direction((float)dx, (float)dz);
            if (fabsf(wrap_pi(hero->rot[1] - yaw)) > CP_YAW_TOL) continue;
            /* ... and standing within 90 units of crate - d*55. */
            float ix = crate->pos[0] - (float)dx * CP_IDEAL_OFS;
            float iz = crate->pos[2] - (float)dz * CP_IDEAL_OFS;
            float ex = hero->pos[0] - ix, ez = hero->pos[2] - iz;
            if (ex * ex + ez * ez > CP_IDEAL_DIST2) continue;

            if (!action) {
                /* 0x8c10bef0: no button -- a climbable side (cell byte 2,
                 * x -1 -> 4, +1 -> 1, z -1 -> 2, +1 -> 8) and the stick
                 * into it (+0x224 > 0.5) count DAT_8c20bd84 down from 10;
                 * at 0 FUN_8c10b6d4 starts the climb. */
                unsigned char f[4];
                int bit = dx < 0 ? 4 : (dx > 0 ? 1 : (dz < 0 ? 2 : 8));
                float stick = mx * (float)dx + mz * (float)dz;
                if (push_grid_entry_flags(gi, e, f) && (f[2] & bit) && stick > CP_STICK) {
                    in_front = 1;
                    if (g.hint > 0) { g.hint--; continue; }
                    float cx2 = crate->pos[0] - (float)dx * CP_CLIMB_OFS;
                    float cz2 = crate->pos[2] - (float)dz * CP_CLIMB_OFS;
                    float qx = hero->pos[0] - cx2, qz = hero->pos[2] - cz2;
                    if (qx * qx + qz * qz > CP_CLIMB_DIST2) continue;
                    g.grid = gi; g.entry = e; g.dx = dx; g.dz = dz;
                    g.target[0] = cx2; g.target[1] = hero->pos[1]; g.target[2] = cz2;
                    memcpy(g.grab_from, hero->pos, sizeof g.grab_from);
                    hero->rot[1] = yaw;
                    g.state = ST_CLIMB;
                    play_once(hero, "CLIMB_OBSTACLE");   /* clip 48, state 7 */
                    g_climb_clip = hero->anim_clip; g_climb_y0 = hero->pos[1]; g_climb_rise = 0.0f;   /* (1698) */
                    fprintf(stderr, "[crate] climb: grid %d entry %d axis (%d,%d) from (%.0f, %.0f, %.0f)\n",
                            gi, e, dx, dz, hero->pos[0], hero->pos[1], hero->pos[2]);
                    return 1;
                }
                continue;
            }
            if (!(can_push || can_pull)) continue;

            g.grid = gi; g.entry = e; g.dx = dx; g.dz = dz;
            g.can_push = can_push; g.can_pull = can_pull;
            memcpy(g.grab_from, hero->pos, sizeof g.grab_from);
            hero->rot[1] = yaw;                     /* +0x368, the target yaw */
            g.state = ST_GRAB;
            play_once(hero, "CRATE_GRAB");          /* clip 43 */
            hero_cloth(hero, 0);                    /* (1976) 0x8c10bee2 */
            fprintf(stderr, "[crate] grab: grid %d entry %d axis (%d,%d) push=%d pull=%d\n",
                    gi, e, dx, dz, can_push, can_pull);
            return 1;
        }
    }
    if (!in_front) g.hint = CP_CLIMB_FRAMES;         /* FUN_8c048a0a's tail */
    return 0;
}

/* The slide (0x8c1090f6..0x8c1091f8): the crate from slide_from along the
 * axis by p*cell, the hero kept at the grab point behind it. */
static void place(GameObject *hero, GameObject *crate, float p, int sign)
{
    const PushGridDef *def = push_grid_def(g.grid);
    float cell = def ? def->cell_size : 110.0f;
    float ox = (float)g.dx * cell * p * (float)sign;
    float oz = (float)g.dz * cell * p * (float)sign;
    crate->pos[0] = g.slide_from[0] + ox;
    crate->pos[2] = g.slide_from[2] + oz;
    /* (696) The hero walks with the clip: CRATE_PUSH's POS2 sums to one
     * cell forward, CRATE_PULL's to one back -- the DC moves him by
     * exactly that and the crate by the rule above. */
    root_motion_step(hero, &g.rm, 0, RM_Z);
    if (g.loop_sound >= 0)
        pos_audio_emitter_set_position(g.loop_sound, crate->pos[0], crate->pos[1], crate->pos[2]);
}

/* Reverse play of the clip that is on the hero: obj_update_anim() adds
 * dt after this tick, so the time is set one step early. */
static int reverse_step(GameObject *hero, float dt)
{
    g.rev_t -= dt;
    if (g.rev_t <= 0.0f) { hero->anim_time = 0.0f; hero->anim_playing = 1; return 1; }
    hero->anim_time = g.rev_t - dt > 0.0f ? g.rev_t - dt : 0.0f;
    hero->anim_playing = 1;
    return 0;
}

int crate_push_tick(GameObject *hero, float dt, float mx, float mz, int action)
{
    /* HH_CRATE_TEST="<grid>:<entry>:<+x|-x|+z|-z>[:pull]" -- the hero set
     * before the crate at display frame 60, the button at 90, the stick
     * from 120 to 420, the button again at 450. */
    static int test = -1, tg = 0, te = 0, tdx = 0, tdz = 0, tpull = 0, tframe = 0;
    if (test < 0) {
        const char *e = getenv("HH_CRATE_TEST");
        test = 0;
        if (e) {
            char ax[8] = {0}, tail[8] = {0};
            int n = sscanf(e, "%d:%d:%7[^:]:%7s", &tg, &te, ax, tail);
            if (n >= 3) {
                test = 1;
                tdx = (ax[1] == 'x') ? (ax[0] == '-' ? -1 : 1) : 0;
                tdz = (ax[1] == 'z') ? (ax[0] == '-' ? -1 : 1) : 0;
                tpull = (n == 4 && strcmp(tail, "pull") == 0);
                if (n == 4 && strcmp(tail, "climb") == 0) test = 2;   /* no button: walk into it */
                if (n == 4 && strcmp(tail, "walk") == 0) test = 3;    /* only the placement (HH_WALK_TEST drives) */
            }
        }
    }
    if (test) {
        tframe++;
        GameObject *crate = push_grid_entry_object(tg, te);
        if (crate && tframe == 60) {
            float mn[3], mx[3], half = 55.0f;
            if (push_grid_entry_box(tg, te, mn, mx))
                half = tdx ? (mx[0] - mn[0]) * 0.5f : (mx[2] - mn[2]) * 0.5f;
            hero->pos[0] = crate->pos[0] - (float)tdx * (half + 45.0f);
            hero->pos[2] = crate->pos[2] - (float)tdz * (half + 45.0f);
            hero->rot[1] = obj_yaw_for_direction((float)tdx, (float)tdz);
            hero->phys_last_safe_valid = 0;          /* a teleport, not a walk through walls */
            fprintf(stderr, "[crate] test: hero at (%.0f, %.0f, %.0f) before crate (%.0f, %.0f, %.0f)\n",
                    hero->pos[0], hero->pos[1], hero->pos[2], crate->pos[0], crate->pos[1], crate->pos[2]);
        }
        if (!crate && tframe == 60) fprintf(stderr, "[crate] test: grid %d entry %d has no crate\n", tg, te);
        if (crate && tframe == 480) {
            int cx = -1, cy = -1;
            push_grid_entry_cell(tg, te, &cx, &cy);
            fprintf(stderr, "[crate] test: after: hero (%.0f, %.0f, %.0f) crate (%.0f, %.0f, %.0f) cell (%d,%d) state %d\n",
                    hero->pos[0], hero->pos[1], hero->pos[2], crate->pos[0], crate->pos[1], crate->pos[2], cx, cy, g.state);
        }
        action = (test == 1) && (tframe == 90 || tframe == 450);
        if (test == 3) {
            /* walk straight into the crate (the wall test in object.c decides) */
            if (tframe >= 120 && tframe < 300) {
                hero->pos[0] += (float)tdx * 500.0f * dt; hero->pos[2] += (float)tdz * 500.0f * dt;
            }
            if (tframe == 300 && crate)
                fprintf(stderr, "[crate] test: walked to (%.0f, %.0f, %.0f), crate at (%.0f, %.0f, %.0f)\n",
                        hero->pos[0], hero->pos[1], hero->pos[2], crate->pos[0], crate->pos[1], crate->pos[2]);
            g.last_dt = dt;
            if (g.state == ST_NONE) return scan(hero, 0, 0.0f, 0.0f);
        }
        mx = mz = 0.0f;
        if (test == 2 && crate && tframe == 480) {
            float mn[3] = {0}, mx[3] = {0};
            push_grid_entry_box(tg, te, mn, mx);
            fprintf(stderr, "[crate] test: after: hero (%.0f, %.0f, %.0f) crate top %.0f state %d\n",
                    hero->pos[0], hero->pos[1], hero->pos[2], mx[1], g.state);
        }
        if (tframe >= 120 && tframe < 420) {
            float s = tpull ? -1.0f : 1.0f;
            mx = (float)tdx * s; mz = (float)tdz * s;
        }
    }

    g.last_dt = dt;
    if (g.state == ST_NONE) return scan(hero, action, mx, mz);

    GameObject *crate = push_grid_entry_object(g.grid, g.entry);
    if (!crate || !hero->anim) { crate_push_reset(); return 0; }
    /* (1696) A heavy hit (FUN_8c10e8b6 0x8c10ec88: state 12, ctx+0x35c = 0)
     * or death (FUN_8c102c98: state 13, the same) ends state 7/8 at once.
     * Both put their own clip on the hero; the port went on climbing with
     * that clip's root motion and he jittered at the edge for seconds. */
    if (hero->anim_clip != g_clip_own) {
        fprintf(stderr, "[crate] state %d broken off: another clip took the hero\n", g.state);
        hero->phys_vel_y = 0.0f;
        hero->phys_last_safe_valid = 0;
        crate_push_reset();
        return 0;
    }

    /* The stick along the axis: +0x80 > 0.5 pushes, < -0.5 pulls. */
    float stick = mx * (float)g.dx + mz * (float)g.dz;

    switch (g.state) {
    case ST_GRAB: {
        /* The walk to crate - d*117 over the CRATE_GRAB clip. */
        float p = clip_progress(hero);
        float tx = crate->pos[0] - (float)g.dx * CP_GRAB_OFS;
        float tz = crate->pos[2] - (float)g.dz * CP_GRAB_OFS;
        hero->pos[0] = g.grab_from[0] + (tx - g.grab_from[0]) * p;
        hero->pos[2] = g.grab_from[2] + (tz - g.grab_from[2]) * p;
        if (hero->anim_playing) break;                       /* still walking in */
        if (action) { let_go(hero); hero_cloth(hero, 1); /* (1976) 0x8c10925e */ fprintf(stderr, "[crate] let go\n"); break; }
        if (stick > CP_STICK && g.can_push) {
            g.state = ST_PUSH_IN; play_once(hero, "CRATE_GRAB_PUSH");    /* clip 44 */
        } else if (stick < -CP_STICK && g.can_pull) {
            g.state = ST_PULL_IN; play_once(hero, "CRATE_GRAB_PULL");    /* clip 45 */
        }
        break;
    }
    case ST_PUSH_IN:
    case ST_PULL_IN:
        root_motion_step(hero, &g.rm, 0, RM_Z);
        if (hero->anim_playing) break;
        memcpy(g.slide_from, crate->pos, sizeof g.slide_from);
        g.committed = 0;
        if (g.state == ST_PUSH_IN) { g.state = ST_PUSH; play_once(hero, "CRATE_PUSH"); }   /* clip 46 */
        else                       { g.state = ST_PULL; play_once(hero, "CRATE_PULL"); }   /* clip 47 */
        sound_start(crate->pos);
        break;
    case ST_PUSH:
    case ST_PULL: {
        int sign = (g.state == ST_PUSH) ? 1 : -1;
        float p = clip_progress(hero);
        if (!g.committed && hero->anim_time * (float)hero->anim->clips[hero->anim_clip].fps >= 1.0f) {
            /* FUN_8c048de4 at frame 1: the cells change hands now. */
            int cx, cy;
            push_grid_entry_cell(g.grid, g.entry, &cx, &cy);
            if (!push_grid_move_entry(g.grid, g.entry, g.dx * sign, g.dz * sign))
                fprintf(stderr, "[crate] move refused at (%d,%d)\n", cx, cy);
            else
                fprintf(stderr, "[crate] %s: cell (%d,%d) -> (%d,%d); hero (%.0f, %.0f, %.0f) crate (%.0f, %.0f, %.0f)\n",
                        sign > 0 ? "push" : "pull", cx, cy, cx + g.dx * sign, cy + g.dz * sign,
                        hero->pos[0], hero->pos[1], hero->pos[2], crate->pos[0], crate->pos[1], crate->pos[2]);
            g.committed = 1;
            cell_checks(g.grid, g.entry, g.dx, g.dz, &g.can_push, &g.can_pull);   /* +0x230/+0x234 refreshed */
        }
        place(hero, crate, p, sign);
        if (hero->anim_playing) break;
        /* Clip done (+0x19c): the stick still held and the next cell free
         * -> the clip loops; otherwise back to the grab pose. */
        place(hero, crate, 1.0f, sign);
        int again = (sign > 0) ? (stick > CP_STICK && g.can_push) : (stick < -CP_STICK && g.can_pull);
        if (again) {
            memcpy(g.slide_from, crate->pos, sizeof g.slide_from);
            g.committed = 0;
            hero->anim_time = 0.0f; hero->anim_playing = 1;
        } else {
            sound_stop(crate->pos);
            if (sign > 0) { g.state = ST_PUSH_OUT; play_once(hero, "CRATE_GRAB_PUSH"); }
            else          { g.state = ST_PULL_OUT; play_once(hero, "CRATE_GRAB_PULL"); }
            g.rev_t = clip_seconds(hero);
            hero->anim_time = g.rev_t;
        }
        break;
    }
    case ST_PUSH_OUT:
    case ST_PULL_OUT:
        /* +0x190 = -1: CRATE_GRAB_PUSH/PULL played backwards to the grab pose. */
        root_motion_step(hero, &g.rm, 1, RM_Z);
        if (reverse_step(hero, dt)) { g.state = ST_GRAB; play_once(hero, "CRATE_GRAB"); memcpy(g.grab_from, hero->pos, sizeof g.grab_from); }
        break;
    case ST_CLIMB: {
        /* State 7: the approach (mode 5) to crate - d*100.5 over the
         * clip's first frames, the climb itself from CLIMB_OBSTACLE's
         * root motion (+110 up, 72.6 forward); at the end (0x8c108a52)
         * the hero is let go on top of the crate. */
        float p = clip_progress(hero);
        float w = p < 0.15f ? p / 0.15f : 1.0f;
        float tx = g.grab_from[0] + (g.target[0] - g.grab_from[0]) * w;
        float tz = g.grab_from[2] + (g.target[2] - g.grab_from[2]) * w;
        if (w < 1.0f) { hero->pos[0] = tx; hero->pos[2] = tz; }
        root_motion_step(hero, &g.rm, 0, RM_Y | RM_Z);
        g_climb_rise = hero->pos[1] - g_climb_y0;            /* (1698) */
        hero->phys_vel_y = 0.0f;
        if (hero->anim_playing) break;
        fprintf(stderr, "[crate] climbed: hero at (%.0f, %.0f, %.0f)\n", hero->pos[0], hero->pos[1], hero->pos[2]);
        hero->phys_last_safe_valid = 0;    /* on the crate now: the wall test must not walk him back */
        hero->phys_vel_y = 0.0f;
        let_go(hero);
        break;
    }
    default:
        g.state = ST_NONE;
        break;
    }
    return g.state != ST_NONE;
}
