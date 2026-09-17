/* crate_push.c -- player state 8: grab, push and pull a crate (693).
 * The ROM sources are listed in crate_push.h. */
#include "crate_push.h"
#include "push_grid.h"
#include "positional_audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { ST_NONE, ST_GRAB, ST_PUSH_IN, ST_PUSH, ST_PUSH_OUT, ST_PULL_IN, ST_PULL, ST_PULL_OUT };

/* FUN_8c10ba30's constants. */
#define CP_SCAN_DIST2   40000.0f   /* FUN_8c048a0a: 200 units */
#define CP_AXIS_TOL     0.349f     /* 20 degrees off the axis */
#define CP_YAW_TOL      0.5236f    /* 30 degrees off the hero's yaw */
#define CP_IDEAL_OFS    55.0f      /* the ideal standing point ... */
#define CP_IDEAL_DIST2  8100.0f    /* ... within 90 units */
#define CP_GRAB_OFS     117.0f     /* the grab point, crate - d*117 */
#define CP_STICK        0.5f       /* +0x80 threshold */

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
} g = { ST_NONE, -1, -1, 0, 0, 0, 0, {0}, {0}, 0, -1, 0.0f, 0.0f };

int crate_push_active(void) { return g.state != ST_NONE; }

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

static void sound_stop(const float at[3])
{
    if (g.loop_sound >= 0) {
        pos_audio_emitter_free(g.loop_sound);
        g.loop_sound = -1;
        pos_audio_emitter_start("Misc\\CRATEWOODEND", at[0], at[1], at[2], 200.0f, 3500.0f, 1.0f, 0, 1);
    }
}

static void sound_start(const float at[3])
{
    if (g.loop_sound < 0)
        g.loop_sound = pos_audio_emitter_start("Misc\\CRATEWOOD_LOOP", at[0], at[1], at[2],
                                               200.0f, 3500.0f, 1.0f, 1, 1);
}

static void let_go(GameObject *hero)
{
    GameObject *crate = push_grid_entry_object(g.grid, g.entry);
    if (crate) sound_stop(crate->pos);
    hero->anim_once = 0;
    if (hero->anim && hero->anim->clip_count > 0) obj_blend_to_clip(hero, 0);   /* STAND */
    g.state = ST_NONE;
    g.grid = g.entry = -1;
}

void crate_push_reset(void)
{
    if (g.loop_sound >= 0) pos_audio_emitter_free(g.loop_sound);
    g.loop_sound = -1;
    g.state = ST_NONE;
    g.grid = g.entry = -1;
}

/* FUN_8c048a0a + FUN_8c10ba30's idle half: is there a crate to grab, and
 * did the button ask for it?  Returns 1 when the grab began. */
static int scan(GameObject *hero, int action)
{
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

            if (!action || !(can_push || can_pull)) continue;

            g.grid = gi; g.entry = e; g.dx = dx; g.dz = dz;
            g.can_push = can_push; g.can_pull = can_pull;
            memcpy(g.grab_from, hero->pos, sizeof g.grab_from);
            hero->rot[1] = yaw;                     /* +0x368, the target yaw */
            g.state = ST_GRAB;
            play_once(hero, "CRATE_GRAB");          /* clip 43 */
            fprintf(stderr, "[crate] grab: grid %d entry %d axis (%d,%d) push=%d pull=%d\n",
                    gi, e, dx, dz, can_push, can_pull);
            return 1;
        }
    }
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
    hero->pos[0] = crate->pos[0] - (float)g.dx * CP_GRAB_OFS;
    hero->pos[2] = crate->pos[2] - (float)g.dz * CP_GRAB_OFS;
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
            }
        }
    }
    if (test) {
        tframe++;
        GameObject *crate = push_grid_entry_object(tg, te);
        if (crate && tframe == 60) {
            hero->pos[0] = crate->pos[0] - (float)tdx * 100.0f;
            hero->pos[2] = crate->pos[2] - (float)tdz * 100.0f;
            hero->rot[1] = obj_yaw_for_direction((float)tdx, (float)tdz);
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
        action = (tframe == 90 || tframe == 450);
        mx = mz = 0.0f;
        if (tframe >= 120 && tframe < 420) {
            float s = tpull ? -1.0f : 1.0f;
            mx = (float)tdx * s; mz = (float)tdz * s;
        }
    }

    g.last_dt = dt;
    if (g.state == ST_NONE) return scan(hero, action);

    GameObject *crate = push_grid_entry_object(g.grid, g.entry);
    if (!crate || !hero->anim) { crate_push_reset(); return 0; }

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
        if (action) { let_go(hero); fprintf(stderr, "[crate] let go\n"); break; }
        if (stick > CP_STICK && g.can_push) {
            g.state = ST_PUSH_IN; play_once(hero, "CRATE_GRAB_PUSH");    /* clip 44 */
        } else if (stick < -CP_STICK && g.can_pull) {
            g.state = ST_PULL_IN; play_once(hero, "CRATE_GRAB_PULL");    /* clip 45 */
        }
        break;
    }
    case ST_PUSH_IN:
    case ST_PULL_IN:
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
                fprintf(stderr, "[crate] %s: cell (%d,%d) -> (%d,%d)\n", sign > 0 ? "push" : "pull",
                        cx, cy, cx + g.dx * sign, cy + g.dz * sign);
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
        if (reverse_step(hero, dt)) { g.state = ST_GRAB; play_once(hero, "CRATE_GRAB"); memcpy(g.grab_from, hero->pos, sizeof g.grab_from); }
        break;
    default:
        g.state = ST_NONE;
        break;
    }
    return g.state != ST_NONE;
}
