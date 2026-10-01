/* hero_target.c -- (789) see hero_target.h. */
#include "hero_target.h"
#include "object.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "act_loader.h"
#include "hero_input.h"
#include "hero_wall.h"
#include "hud_radar.h"
#include "camera.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define HT_MAX          256
#define HT_EYE_Y        80.0f          /* 0x8c10db84 */
#define HT_PITCH_MAX    0.6108653f     /* 0x8c10dd14/18: 35 degrees */
#define HT_YAW_MAX      0.7853982f     /* 0x8c10dd1c/20: 45 degrees */
#define HT_DIST2_MAX    36000000.0f    /* 0x8c10dd24: 6000 squared */
#define HT_FAR_MARGIN   1000.0f        /* 0x8c10dd28/0x8c10ddbc */
#define HT_RUN_EDGE     0.1f           /* 0x8c10ddc4 */
#define HT_DIST_CAP     2000.0f        /* 0x8c10ddc8 */
#define HT_DIST_SCALE   0.0005f        /* 0x8c10ddcc */
#define HT_DIST_POINTS  50.0f          /* 0x8c10ddd0 */
#define HT_YAW_DEG      45.0f          /* 0x8c10de44 */
#define HT_YAW_POINTS   100.0f         /* 0x8c10de48 */

typedef struct { int rec; int score; int in_chain; } HtEntry;

static HtEntry g_e[HT_MAX];
static int   g_n;
static int   g_mode;                   /* ctx+0x264 */
static int   g_lock = -1;              /* record index */
static float g_prev_run;               /* ctx+0x100 */

void hero_target_reset(void) { g_n = 0; g_mode = 0; g_lock = -1; g_prev_run = 0.0f; }

int hero_target_enabled(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_HERO_TARGET"); v = (e && e[0] == '0') ? 0 : 1; }
    return v;
}

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

/* FUN_8c098b88 -- the same as camera_script.c's */
static void look_at_euler(const float a[3], const float b[3], float out[3])
{
    float dx = b[0] - a[0], dy = a[1] - b[1], dz = b[2] - a[2];
    out[1] = (dz == 0.0f) ? ((dx > 0.0f) ? 1.5707964f : -1.5707964f) : atan2f(dx, dz);
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    out[0] = (len == 0.0f) ? 0.0f : asinf(dy / len);
    out[2] = 0.0f;
}

static GameObject *slot_obj(int slot)
{
    ObjectManager *mgr = objman_get_global();
    return (mgr && slot >= 0 && slot < mgr->count) ? mgr->slots[slot] : NULL;
}

int hero_target_tick(const GameObject *hero, float dt)
{
    (void)dt;
    if (!hero || !hero_target_enabled()) { g_lock = -1; return -1; }
    float run = hero_run_factor();
    int wall = hero_wall_end();                                   /* ctx+0x340 */

    /* FUN_8c10e0c0's head: the mode */
    if (wall) { if (g_mode == 0) g_mode = 1; }
    else {
        if (!(g_prev_run > HT_RUN_EDGE) && run > HT_RUN_EDGE) g_mode = 1;
        if (g_prev_run > HT_RUN_EDGE && !(run > HT_RUN_EDGE)) g_mode = 0;
    }
    int run_edge = !(g_prev_run > HT_RUN_EDGE) && run > HT_RUN_EDGE &&
                   hero_wall_side() == 0;

    float E[3] = { hero->pos[0], hero->pos[1] + HT_EYE_Y, hero->pos[2] };
    float body = hero->rot[1];                                    /* ctx+0x88 */
    Camera *cam = camera_get_active();
    float far = (cam && cam->far_clip > 0.0f) ? cam->far_clip : 20000.0f;   /* 0x8c23fcc0 */
    float farm = far + -HT_FAR_MARGIN;
    int alert = hud_radar_get_alert();
    static int tr = -1;
    if (tr < 0) { const char *t = getenv("HH_TARGET_TRACE"); tr = t ? atoi(t) : 0; }

    int locked_cls = -1;
    if (g_lock >= 0) asb_target_record_info(g_lock, NULL, &locked_cls, NULL, NULL, NULL, NULL);

    g_n = 0;
    int nrec = asb_target_record_count();
    int any_enemy = 0;
    for (int i = 0; i < nrec && g_n < HT_MAX; i++) {
        int owner, cls, en, aud; float hgt, w;
        if (!asb_target_record_info(i, &owner, &cls, &en, &aud, &hgt, &w)) continue;
        if (!(aud & 1)) continue;                                 /* the player's list */
        HtEntry *e = &g_e[g_n++];
        e->rec = i; e->score = 0; e->in_chain = 0;
        GameObject *o = slot_obj(owner);
        if (!en || !o || !(o->flags & OBJ_FLAG_VISIBLE) || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
        /* 0x8c10dbc4: the target's enemy dying -- here: dead */
        int ei = asb_enemy_index_for_object(owner);
        if (ei >= 0 && asb_enemy_is_dead(ei)) continue;
        float T[3] = { o->pos[0], o->pos[1] + hgt, o->pos[2] };
        float r[3];
        look_at_euler(E, T, r);
        float pitch = -r[0];
        float yaw   = wrap_pi(r[1] - body + 3.14159265f);
        float dx = E[0] - T[0], dy = E[1] - T[1], dz = E[2] - T[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (tr >= 2) {
            static int fr2 = 0;
            if ((++fr2 % 120) == 0)
                fprintf(stderr, "[target] check rec %d obj %d class %d: E (%.0f,%.0f,%.0f) T (%.0f,%.0f,%.0f) pitch %+.2f yaw %+.2f d %.0f far %.0f\n",
                        i, owner, cls, E[0], E[1], E[2], T[0], T[1], T[2], pitch, yaw, sqrtf(d2), far);
        }
        if (pitch < -HT_PITCH_MAX || pitch > HT_PITCH_MAX) continue;
        if (yaw < -HT_YAW_MAX || yaw > HT_YAW_MAX) continue;
        if (!(d2 < HT_DIST2_MAX)) continue;
        if (!(farm * farm > d2)) continue;
        float sc;
        if (run_edge) {
            float s = sqrtf(d2);
            s = (s > HT_DIST_CAP) ? 1.0f : s * HT_DIST_SCALE;
            sc = (1.0f - s) * HT_DIST_POINTS;
        } else {
            sc = (1.0f - fabsf(yaw * 57.29578f) / HT_YAW_DEG) * HT_YAW_POINTS;
        }
        int score = (int)sc;
        ActHit h;
        if (asb_collision_query_segment(E, T, &h)) {              /* 0x8c10de1e */
            if (tr >= 2) fprintf(stderr, "[target] rec %d obj %d: world in the way at t %.2f\n", i, owner, h.t);
            score = 0;
        }
        if (score < 0) score = 0;
        if (score > 100) score = 100;
        if ((alert == 2 || alert == 3) && (cls == 3 || cls == 4)) score = 0;   /* 0x8c10dee6 */
        e->score = score;
        if (score > 0 && (cls == 1 || cls == 2)) any_enemy = 1;
        if (tr && score > 0) {
            static int said = 0;
            if (said < 40) { said++;
                fprintf(stderr, "[target] rec %d obj %d class %d: pitch %+.2f yaw %+.2f dist %.0f -> score %d\n",
                        i, owner, cls, pitch, yaw, sqrtf(d2), score); }
        }
    }
    (void)any_enemy;

    /* the chain: mode 0 everything scored, mode 1 class 1 (and class 2
     * while the head is class 1) */
    int best = -1, best_score = 0;
    for (int k = 0; k < g_n; k++) {
        HtEntry *e = &g_e[k];
        if (e->score <= 0) continue;
        int cls = -1;
        asb_target_record_info(e->rec, NULL, &cls, NULL, NULL, NULL, NULL);
        if (g_mode == 1 && !(cls == 1 || (cls == 2 && locked_cls == 1))) continue;
        e->in_chain = 1;
        if (e->score > best_score) { best_score = e->score; best = e->rec; }   /* FUN_8c0e6232 */
    }
    if (best != g_lock && tr) {
        int owner = -1; asb_target_record_info(best, &owner, NULL, NULL, NULL, NULL, NULL);
        fprintf(stderr, "[target] lock -> %s%d (object %d, score %d, mode %d)\n",
                best < 0 ? "none " : "record ", best, owner, best_score, g_mode);
    }
    g_lock = best;
    g_prev_run = run;
    return hero_target_locked();
}

int hero_target_locked(void)
{
    if (g_lock < 0) return -1;
    int owner = -1;
    asb_target_record_info(g_lock, &owner, NULL, NULL, NULL, NULL, NULL);
    return owner;
}

int hero_target_locked_class(void)
{
    if (g_lock < 0) return -1;
    int cls = -1;
    asb_target_record_info(g_lock, NULL, &cls, NULL, NULL, NULL, NULL);
    return cls;
}

float hero_target_aim_height(void)
{
    if (g_lock < 0) return 0.0f;
    float h = 0.0f;
    asb_target_record_info(g_lock, NULL, NULL, NULL, NULL, &h, NULL);
    return h;
}

int hero_target_mode(void) { return g_mode; }
