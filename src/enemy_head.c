/* enemy_head.c -- (719) the enemy's head.  See enemy_head.h for the ROM
 * addresses; the solver is the hero's (head_look.c) with the enemy's own
 * 6-degree step cap. */
#include "video_mode.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "enemy_head.h"
#include "dc_rng.h"   /* (1211) */
#include "object.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define DEG(x) ((float)((x) * M_PI / 180.0))

#define ENEMY_HEAD_MAX 64
/* the same height above the origin head_look.c uses for the hero */
#define HEAD_Y 160.0f

typedef struct {
    int   slot;          /* the object this head belongs to, -1 = free */
    int   mode;          /* aiobj+0x288 */
    int   target;        /* the object slot for mode 3 */
    float point[3];      /* the world point for mode 1 */
    float pitch, yaw;    /* the current head rotation, relative to the body */
    float weight;        /* aiobj+0x280 */
    /* (721) the idle glance, selector 4 */
    float idle_timer;    /* aiobj+0x2a8, (826) in ticks */
    float idle_pitch;    /* aiobj+0x2ac */
    float idle_yaw;      /* aiobj+0x2b0 */
    float idle_blend;    /* aiobj+0x2a4 */
} EnemyHead;

#define frand dc_frand   /* FUN_8c0b6d16, (1211) */

static EnemyHead s_h[ENEMY_HEAD_MAX];
static int s_count = 0;
static int s_trace = -1;

static float norm_angle(float a)
{
    while (a >  (float)M_PI) a -= 2.0f * (float)M_PI;
    while (a < -(float)M_PI) a += 2.0f * (float)M_PI;
    return a;
}

void enemy_head_reset(void)
{
    memset(s_h, 0, sizeof(s_h));
    for (int i = 0; i < ENEMY_HEAD_MAX; i++) s_h[i].slot = -1;
    s_count = 0;
}

/* (1863) both ends lie 80 over the PELVIS (0x8c0fe4da/0x8c0fe4ea, the hero
 * 0x8c0fe320/0x8c0fe330): a crouching hero is looked down at */
static float head_y(const GameObject *o)
{
    float h = obj_hip_height(o);
    return h > 0.0f ? h + 80.0f : HEAD_Y;
}

static EnemyHead *find(int slot, int make)
{
    if (s_count == 0 && make) enemy_head_reset();
    for (int i = 0; i < s_count; i++) if (s_h[i].slot == slot) return &s_h[i];
    if (!make || s_count >= ENEMY_HEAD_MAX) return NULL;
    EnemyHead *h = &s_h[s_count++];
    memset(h, 0, sizeof(*h));
    h->slot = slot; h->target = -1;
    return h;
}

void enemy_head_set(int slot, int mode, const float *point, int target_slot)
{
    if (slot < 0) return;
    EnemyHead *h = find(slot, 1);
    if (!h) return;
    /* FUN_8c0fe728 only acts when the selector CHANGES */
    if (h->mode == mode && mode != 1 && h->target == target_slot) return;
    h->mode = mode;
    if (mode == 1 && point) memcpy(h->point, point, sizeof(h->point));
    h->target = (mode == 3) ? target_slot : -1;
}

void enemy_head_tick(float g)
{
    if (s_trace < 0) s_trace = getenv("HH_ENEMY_HEAD_TRACE") ? 1 : 0;
    if (g <= 0.0f) return;
    /* HH_ENEMY_HEAD_TEST="<dx>:<dy>:<dz>" -- every enemy looks at a point
     * that far from his own feet instead of at whatever the AI picked
     * (the check that bone 6 really is the head on the enemy rigs, the
     * twin of head_look.c's HH_HEAD_LOOK_TEST) */
    static int test = -1; static float tv[3];
    if (test < 0) { const char *e = getenv("HH_ENEMY_HEAD_TEST");
                    test = 0;
                    if (e && strcmp(e, "idle") == 0) test = 2;       /* (721) the idle glance */
                    else if (e && sscanf(e, "%f:%f:%f", &tv[0], &tv[1], &tv[2]) == 3) test = 1; }
    ObjectManager *mgr = objman_get_global();
    for (int i = 0; i < s_count; i++) {
        EnemyHead *h = &s_h[i];
        GameObject *o = (h->slot >= 0) ? objman_get(mgr, h->slot) : NULL;
        if (!o) { h->mode = 0; h->weight = 0.0f; continue; }
        if (test == 2) { h->mode = 4; h->target = -1; }
        else if (test) {
            h->mode = 1; h->target = -1;
            h->point[0] = o->pos[0] + tv[0]; h->point[1] = o->pos[1] + tv[1];
            h->point[2] = o->pos[2] + tv[2];
        }

        const float *target = NULL;
        float tp_[3];
        int idle = 0;
        if (h->mode == 1) target = h->point;
        else if (h->mode == 3 && h->target >= 0) {
            GameObject *t = objman_get(mgr, h->target);
            if (t) { tp_[0] = t->pos[0]; tp_[1] = t->pos[1] + head_y(t); tp_[2] = t->pos[2]; target = tp_; }
        }
        /* (721) selector 4, the idle glance (0x8c0fe380): every
         * 60 * G + rand * 30 frames a new pitch of -20..+30 degrees, and
         * on a coin flip also a new yaw of -80..+80 -- FUN_8c0b6d16 is
         * the DC's frand, FUN_8c0b6c4c its integer rand. */
        else if (h->mode == 4) {
            idle = 1;
            if (h->idle_timer <= 0) {
                h->idle_timer = (60.0f + frand() * 30.0f) * video_enemy_dt() * video_enemy_dt();   /* (1985) 0x8c0fe392: ticks * dt; g is worth dt a tick */   /* (826) ticks, 2-3 s */
                h->idle_blend = 0.0f;
                h->idle_pitch = -DEG(20) + frand() * DEG(50);
                /* (1584) Muenzwurf = FUN_8c0b6c4c() & 1 (0x8c0fe3b0 jsr,
                 * 0x8c0fe3b6 tst #1), der GEMEINSAME DC-LCG -- nicht libc-rand.
                 * HH_HEAD_COIN_OLD=1 = alt. */
                static int coin_old = -1;
                if (coin_old < 0) { const char *e = getenv("HH_HEAD_COIN_OLD"); coin_old = (e && e[0] == '1'); }
                if (coin_old ? (rand() & 1) : (dc_lcg() & 1)) h->idle_yaw = -DEG(80) + frand() * DEG(160);
            }
            h->idle_timer -= g;
            h->idle_blend += (1.0f - h->idle_blend) * g * 0.1f;
        }

        /* 0x8c0fe220: the weight decays while nothing is selected */
        if (h->mode == 0 || (!target && !idle)) {
            h->weight *= 1.0f - 0.1f * g;
            if (h->weight < 0.01f) h->weight = 0.0f;
        } else {
            h->weight += (1.0f - h->weight) * g * 0.1f;
        }

        float tpitch = 0.0f, tyaw = 0.0f;
        if (idle) { tpitch = h->idle_pitch; tyaw = h->idle_yaw; }
        if (target) {
            float head[3] = { o->pos[0], o->pos[1] + head_y(o), o->pos[2] };
            float dx = target[0] - head[0], dy = target[1] - head[1], dz = target[2] - head[2];
            float pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
            float yaw_rel = norm_angle(obj_yaw_for_direction(dx, dz) - o->rot[1]);
            /* the 70-degree cone, then the +-30 / +-35 clamps */
            if (fabsf(pitch) <= DEG(70) && fabsf(yaw_rel) <= DEG(70)) {
                if (pitch >  DEG(30)) pitch =  DEG(30);
                if (pitch < -DEG(30)) pitch = -DEG(30);
                if (yaw_rel >  DEG(35)) yaw_rel =  DEG(35);
                if (yaw_rel < -DEG(35)) yaw_rel = -DEG(35);
                tpitch = -pitch; tyaw = yaw_rel;
            }
        }

        /* 0x8c0fe658: t = 0.3 * G, the step capped at 6 degrees a frame */
        float dp = norm_angle(tpitch - h->pitch), dy_ = norm_angle(tyaw - h->yaw);
        float d = sqrtf(dp * dp + dy_ * dy_);
        /* 0x8c0fe4c0: the idle glance eases with 0.04 * blend instead */
        float t = idle ? (h->idle_blend * g * 0.04f) : (0.3f * g);
        if (!idle && d > 0.0f && d * t > DEG(6) * g) t = DEG(6) * g / d;
        if (t > 1.0f) t = 1.0f;
        if (h->weight == 0.0f) { h->pitch = h->yaw = 0.0f; }
        else { h->pitch += dp * t; h->yaw += dy_ * t; }

        if (s_trace) {
            static int n = 0;
            if ((n++ % 60) == 0 && h->weight > 0.0f)
                fprintf(stderr, "[enemy_head] slot %d mode %d weight %.2f pitch %.1f yaw %.1f\n",
                        h->slot, h->mode, h->weight, h->pitch * 57.2958f, h->yaw * 57.2958f);
        }
    }
}

int enemy_head_get(const struct GameObject *o, float *pitch, float *yaw, float *weight)
{
    if (!o) return 0;
    ObjectManager *mgr = objman_get_global();
    for (int i = 0; i < s_count; i++) {
        if (s_h[i].weight <= 0.0f || s_h[i].slot < 0) continue;
        if (objman_get(mgr, s_h[i].slot) != o) continue;
        if (pitch) *pitch = s_h[i].pitch;
        if (yaw) *yaw = s_h[i].yaw;
        if (weight) *weight = s_h[i].weight;
        return 1;
    }
    return 0;
}
