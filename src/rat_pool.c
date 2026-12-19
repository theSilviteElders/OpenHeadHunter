/* (777) The sewer rats -- see rat_pool.h for the ground truth. */
#include "rat_pool.h"
#include "video_mode.h"
#include "dc_rng.h"   /* (1211) */
#include "object.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "asw_loader.h"
#include "morph_anim.h"
#include "game_stats.h"
#include "positional_audio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAT_MAX          64
#define RAT_TICK         (1.0f / (float)video_tick_rate())   /* (1717) 30 a second, 25 at 50 Hz -- as (1556) */
#define RAT_NEAR2        40000.0f      /* 0x8c0b747c / 0x8c0b75b0: 200 squared */
#define RAT_SPEED        15.0f         /* 0x8c0b75b8 */
#define RAT_LIFT         5.0f          /* 0x8c0b72a8, over the ground at spawn */
#define RAT_STAND_TICKS  101
#define RAT_SHOT_TICKS   21
#define RAT_PROBE_FAR    166.0f        /* 0x8c0b7948 */
#define RAT_PROBE_NEAR   15.0f         /* 0x8c0b7954 */
#define RAT_STEP_OFF     (-5.0f)       /* 0x8c0b795c */
#define RAT_STEP_MAX     10.0f         /* 0x8c0b7960 */
#define RAT_WALL2        1225.0f       /* 0x8c0b7a2c: 35 squared */
#define RAT_WALL_STOP    (-10.0f)      /* 0x8c0b7744 */
#define RAT_DEG          0.017453292f  /* 0x8c0b7b30 */

typedef struct {
    int   state, obj;
    float pos[3], dir[3], yaw;
    int   steer_mem, turn, stand, shot;
    float impulse[3], speed;
    int   landed;
} Rat;

static Rat   s_rat[RAT_MAX];
static int   s_count, s_cap, s_shots;
static int   s_walk_snd = -1, s_shot_snd = -1;   /* _DAT_8c25c220 / _DAT_8c25c21c */
static float s_acc;

/* FUN_8c0b6cc4 -- (1211) dc_rng.c, hi INCLUDED like the ROM (the old
 * lo + rand() % (hi - lo) left hi out, see recomp/bench) */
#define dc_rand dc_rand_range

static GameObject *robj(const Rat *r)
{
    ObjectManager *m = objman_get_global();
    return m ? objman_get(m, r->obj) : NULL;
}

/* FUN_8c0d6462(group 0x32, index, pos, 0.5, 300, 1000) */
static int squeak(int index, const float p[3])
{
    char name[32];
    snprintf(name, sizeof name, "Misc\\RATSWILD%d", index + 1);
    return pos_audio_emitter_start(name, p[0], p[1], p[2], 300.0f, 1000.0f, 0.5f, 0, 1);
}

/* FUN_8c0ca634(obj, clip) with Rats_Initialize's four clip slots. */
static void play_clip(const Rat *r, int clip)
{
    static const char *k[4] = { "_WALK", "_STANDUP", "_SHOT", "_DEAD" };
    GameObject *o = robj(r);
    if (!o || clip < 0 || clip > 3) return;
    char path[192];
    snprintf(path, sizeof path, "%s", o->aob_path);
    char *dot = strrchr(path, '.');
    if (!dot) return;
    snprintf(dot, sizeof path - (size_t)(dot - path), "%s.AOB", k[clip]);
    morph_anim_attach(o, path);
}

/* FUN_8c077d9c: the ground under a point -- the same three steps as
 * race_track.c's ground_under(). */
static float ground_under(const float p[3])
{
    float y = p[1];
    if (asw_ground_probe(p[0], p[1], p[2], &y, NULL)) return y;
    float a[3] = { p[0], p[1], p[2] }, b[3] = { p[0], p[1] - 6000.0f, p[2] };
    ActHit hit;
    if (asb_collision_query_segment(a, b, &hit)) return hit.point[1];
    asb_ground_height(p[0], p[2], &y);
    return y;
}

/* (1261) the two rat queries as the ROM asks them (docs/act_query_dispatch_masks.txt):
 * steering FUN_8c0b7894 0x8c0b79a8 = FUN_8c0470da(_col, ., ., 2, rec+0x28 =
 * 0x100) -> one-sided; the flight after a hit FUN_8c0b7352 0x8c0b7694 = mode
 * 1, rec+0x28 = 0x200 -> two-sided.  HH_RAT_ROM=0 = the old unmasked test. */
static int rat_q(const float a[3], const float b[3], int mode, unsigned mask, ActHit *h)
{
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_RAT_ROM"); rom = !(e && e[0] == '0'); }
    if (!rom) return asb_collision_query_segment(a, b, h);
    if (!asb_collision_query_segment_rom(a, b, mode, mask, h)) return 0;
    /* (1717) ActHit carries the NEGATED ROM normal (act_loader.h).  The
     * one-sided walk only takes walls whose ROM normal looks back at the
     * start, so the rat must turn along -normal; without this she turned
     * INTO the wall, stood up, ran into it again, for ever.
     * HH_RAT_NORMAL_OLD=1 = old. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_RAT_NORMAL_OLD"); old = (e && e[0] == '1'); }
    if (!old) for (int k = 0; k < 3; k++) h->normal[k] = -h->normal[k];
    return 1;
}

/* FUN_8c0b7030 */
static float wrap(float a)
{
    const float tau = 6.2831853f;
    while (a < 0.0f)  a += tau;
    while (a >= tau)  a -= tau;
    return a;
}

static void set_yaw(Rat *r)
{
    GameObject *o = robj(r);
    if (o) o->rot[1] = r->yaw;
}

/* FUN_8c09aeb2 + FUN_8c09ae84 / 0x8c0a7a48 / FUN_8c011508 */
static void read_back(Rat *r)
{
    GameObject *o = robj(r);
    if (!o) return;
    memcpy(r->pos, o->pos, sizeof r->pos);
    obj_forward_from_yaw(r->yaw, &r->dir[0], &r->dir[2]);
    r->dir[1] = 0.0f;
}

/* FUN_8c0b7ae0 */
static void turn(Rat *r)
{
    r->yaw = wrap(r->yaw + (float)r->turn * RAT_DEG);
    set_yaw(r);
}

/* FUN_8c0b77e8 */
static void stand_up(Rat *r)
{
    r->state = 1;
    play_clip(r, 1);
    r->stand = RAT_STAND_TICKS;
    r->turn = 0;
    if (!pos_audio_emitter_playing(s_walk_snd) && dc_rand(0, 1) != 0)   /* (1211) 0x8c0b782c: half the time (was "never" under the old exclusive range) */
        s_walk_snd = squeak(dc_rand(2, 3), r->pos);
}

/* FUN_8c0b7b38 */
static void face(Rat *r, const float v[3])
{
    if (r->state == 0) stand_up(r);
    if (fabsf(v[0]) + fabsf(v[2]) < 1e-6f) return;
    r->yaw = wrap(obj_yaw_for_direction(v[0], v[2]));
    set_yaw(r);
}

/* FUN_8c0977c2: 1 when the cross product of (c - a) and (b - a) in XZ is
 * not positive. */
static int side(const float a[3], const float b[3], const float c[3])
{
    float ux = c[0] - a[0], uz = c[2] - a[2], wx = b[0] - a[0], wz = b[2] - a[2];
    return !(ux * wz - uz * wx > 0.0f);
}

/* FUN_8c0b7894 */
static void steer(Rat *r)
{
    float far[3], near[3];
    for (int k = 0; k < 3; k++) {
        far[k]  = r->pos[k] + r->dir[k] * RAT_PROBE_FAR;
        near[k] = r->pos[k] + r->dir[k] * RAT_PROBE_NEAR;
    }
    if (fabsf(r->pos[1] - ground_under(near) + RAT_STEP_OFF) > RAT_STEP_MAX) {
        float back[3] = { -r->dir[0], -r->dir[1], -r->dir[2] };
        face(r, back);
        return;
    }
    ActHit hit;
    if (rat_q(r->pos, far, 2, 0x100u, &hit)) {
        float off[3] = { hit.point[0] + hit.normal[0], hit.point[1] + hit.normal[1],
                         hit.point[2] + hit.normal[2] };
        float dx = hit.point[0] - r->pos[0], dy = hit.point[1] - r->pos[1], dz = hit.point[2] - r->pos[2];
        if (RAT_WALL2 > dx*dx + dy*dy + dz*dz) {
            face(r, hit.normal);
        } else if (side(r->pos, far, off)) {
            if (r->steer_mem == 2) { face(r, hit.normal); r->steer_mem = 0; }
            else r->turn = -12;
        } else {
            if (r->steer_mem == 1) { face(r, hit.normal); r->steer_mem = 0; }
            else r->turn = 12;
        }
        return;
    }
    if (dc_rand(0, 4) == 0) r->turn = dc_rand(-12, 12);
    r->steer_mem = 0;
}

static void tick_one(Rat *r, const float hero[3])
{
    GameObject *o = robj(r);
    if (!o) return;
    float h[3] = { hero[0] - r->pos[0], 0.0f, hero[2] - r->pos[2] };   /* hero at the rat's height */
    float d2 = h[0]*h[0] + h[2]*h[2];

    if (r->state == 0) {
        if (!pos_audio_emitter_playing(s_walk_snd) && dc_rand(0, 30) == 0)
            s_walk_snd = squeak(dc_rand(2, 3), r->pos);
        turn(r);
        if (dc_rand(0, 199) == 0 && d2 > RAT_NEAR2) {
            stand_up(r);
        } else {
            obj_set_pos(o, o->pos[0] + r->dir[0] * r->speed, o->pos[1] + r->dir[1] * r->speed,
                        o->pos[2] + r->dir[2] * r->speed);
            if (morph_anim_finished(o)) play_clip(r, 0);   /* the walk cycle again -- see .h */
        }
        read_back(r);
        steer(r);
    } else if (r->state == 1) {
        r->stand--;
        if (!(d2 > RAT_NEAR2)) r->stand = 0;
        if (r->stand == 0) {
            r->state = 0;
            r->speed = (float)dc_rand(-3, 3) + RAT_SPEED;
            play_clip(r, 0);
        }
    } else if (r->state == 2) {
        r->shot--;
        if (!pos_audio_emitter_playing(s_shot_snd))
            s_shot_snd = squeak(dc_rand(0, 1), r->pos);
        if (!r->landed) {
            float f = (float)r->shot / 2.0f;
            float to[3] = { r->pos[0] + r->impulse[0] * f, r->pos[1] + r->impulse[1] * f,
                            r->pos[2] + r->impulse[2] * f };
            ActHit hit;
            if (rat_q(r->pos, to, 1, 0x200u, &hit)) {
                float dx = hit.point[0] - r->pos[0], dy = hit.point[1] - r->pos[1], dz = hit.point[2] - r->pos[2];
                float d = sqrtf(dx*dx + dy*dy + dz*dz) + RAT_WALL_STOP;
                if (d > 0.0f) {
                    for (int k = 0; k < 3; k++) to[k] = r->pos[k] + r->impulse[k] * d;
                } else {
                    memcpy(to, r->pos, sizeof to);
                }
                r->landed = 1;
            }
            memcpy(r->pos, to, sizeof r->pos);
            obj_set_pos(o, to[0], to[1], to[2]);
        }
        if (r->shot == 0) {
            o->hit_off = 1;          /* obj+0x1ec->+4 = 0 */
            r->state = 3;
        }
    }
}

/* (1778) FUN_8c0b7da4, from Continue: every rat stands up again (state 1)
 * and can be hit, the shot ones too */
int rat_pool_revive_all(void)
{
    int n = 0;
    for (int i = 0; i < s_count; i++) {
        GameObject *o = robj(&s_rat[i]);
        if (!o) continue;
        stand_up(&s_rat[i]);
        o->hit_off = 0;
        n++;
    }
    return n;
}

void rat_pool_reset(void)
{
    s_count = 0; s_cap = 0; s_shots = 0; s_acc = 0.0f;
    s_walk_snd = s_shot_snd = -1;
}

void rat_pool_init(int count) { s_cap = count < RAT_MAX ? count : RAT_MAX; }

int rat_pool_add(int obj_slot, float x, float y, float z)
{
    if (s_count >= s_cap || s_count >= RAT_MAX) return 0;
    Rat *r = &s_rat[s_count];
    memset(r, 0, sizeof *r);
    r->obj = obj_slot;
    GameObject *o = robj(r);
    if (!o) return 0;
    float p[3] = { x, y, z };
    p[1] = ground_under(p) + RAT_LIFT;                 /* FUN_8c077d9c + 5.0 */
    obj_set_pos(o, p[0], p[1], p[2]);
    o->phys_last_safe_valid = 0;
    o->hit_off = 0;
    r->yaw = 0.0f;
    turn(r);                                           /* turn = 0: sets the yaw */
    r->stand = RAT_STAND_TICKS;
    stand_up(r);
    read_back(r);
    s_count++;
    return 1;
}

void rat_pool_shot(int obj_slot, const float hero[3])
{
    for (int i = 0; i < s_count; i++) {
        Rat *r = &s_rat[i];
        if (r->obj != obj_slot) continue;
        if (!pos_audio_emitter_playing(s_walk_snd) && dc_rand(0, 30) == 0)
            s_walk_snd = squeak(dc_rand(2, 3), r->pos);
        if (r->state == 2 || r->state == 3) return;
        s_shots++;
        game_stats_rat();                          /* (1763) */
        r->state = 2;
        r->shot = RAT_SHOT_TICKS;
        r->speed = 0.0f;
        play_clip(r, 2);
        float v[3] = { r->pos[0] - hero[0], 0.0f, r->pos[2] - hero[2] };
        float l = sqrtf(v[0]*v[0] + v[2]*v[2]);
        if (l > 0.0f) { v[0] /= l; v[2] /= l; }
        memcpy(r->impulse, v, sizeof v);
        fprintf(stderr, "[rat] rat %d shot (total %d): flies away from the hero along (%.2f, %.2f)\n",
                i, s_shots, v[0], v[2]);
        return;
    }
}

void rat_pool_tick(float dt, const float hero[3])
{
    if (s_count <= 0 || !hero) return;
    s_acc += dt;
    if (s_acc > 0.25f) s_acc = 0.25f;
    static int trace = -1, ticks = 0;
    if (trace < 0) { const char *e = getenv("HH_RAT_TRACE"); trace = e && *e == '1'; }
    while (s_acc >= RAT_TICK) {
        s_acc -= RAT_TICK;
        for (int i = 0; i < s_count; i++) tick_one(&s_rat[i], hero);
        if (trace && (++ticks % 30) == 0)       /* HH_RAT_TRACE=1: once a second, the first three */
            for (int i = 0; i < s_count && i < 3; i++)
                fprintf(stderr, "[rat] t%d rat %d state %d pos (%.0f, %.0f, %.0f) yaw %.0f turn %d speed %.0f\n",
                        ticks, i, s_rat[i].state, s_rat[i].pos[0], s_rat[i].pos[1], s_rat[i].pos[2],
                        s_rat[i].yaw / RAT_DEG, s_rat[i].turn, s_rat[i].speed);
    }
}

int rat_pool_count(void)      { return s_count; }
int rat_pool_shot_total(void) { return s_shots; }
int rat_pool_state(int i)     { return (i >= 0 && i < s_count) ? s_rat[i].state : -1; }
int rat_pool_object(int i)    { return (i >= 0 && i < s_count) ? s_rat[i].obj : -1; }
