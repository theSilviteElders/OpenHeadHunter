/* hero_target.c -- (789) see hero_target.h. */
#include "hero_target.h"
#include "aob_loader.h"
#include "object.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "act_loader.h"
#include "hero_input.h"
#include "hero_wall.h"
#include "hero_crouch.h"
#include "hud_radar.h"
#include "camera.h"
#include "hero_weapon.h"
#include "weapon_table.h"
#include "hero_aim_pose.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static int   g_mode;                   /* ctx+0x264 */
static int   g_lock = -1;              /* record index */
static float g_prev_run;               /* ctx+0x100 */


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

/* ---- the chain (ctx+0x26c + 0x0c: sentinel, +0x14 = ctx+0x280 head) ----
 * FUN_8c0e630c add: a new node goes in AFTER the head (first node: the head);
 * FUN_8c0e63e6 remove; FUN_8c0e6438 rotate: the head to the end;
 * FUN_8c0e6494 make_head(rec, cycle); FUN_8c0e6524 next(rec, cycle). */
static int g_chain[HT_MAX];
static int g_chain_n;
static int g_next = -1;                /* ctx+0x298, a record index */
static int g_x_prev;                   /* ctx+0x238: X held last frame */
static float g_x_frames;               /* ctx+0x268: X held, 30-Hz frames */
static int g_x_now;

int hero_target_x_held(void) { return g_x_now; }

void hero_target_note_x(int held)
{
    /* HH_XTAP_TEST="<frame>,<frame>,...": X held for two frames from each */
    static int fr = 0; static const char *t = NULL; static int parsed = 0;
    if (!parsed) { parsed = 1; t = getenv("HH_XTAP_TEST"); }
    fr++;
    if (t) {
        const char *p = t;
        while (*p) {
            int f = atoi(p);
            if (fr >= f && fr < f + 2) { held = 1; if (fr == f) fprintf(stderr, "[target] test: X down at call %d\n", fr); break; }
            while (*p && *p != ',') p++;
            if (*p == ',') p++;
        }
    }
    g_x_now = held ? 1 : 0;
}

static int chain_find(int rec)
{
    for (int i = 0; i < g_chain_n; i++) if (g_chain[i] == rec) return i;
    return -1;
}
static void chain_add(int rec)
{
    if (rec < 0 || chain_find(rec) >= 0 || g_chain_n >= HT_MAX) return;
    if (g_chain_n == 0) { g_chain[g_chain_n++] = rec; return; }
    for (int i = g_chain_n; i > 1; i--) g_chain[i] = g_chain[i - 1];
    g_chain[1] = rec; g_chain_n++;
}
static void chain_remove(int rec)
{
    int i = chain_find(rec);
    if (i < 0) return;
    for (; i + 1 < g_chain_n; i++) g_chain[i] = g_chain[i + 1];
    g_chain_n--;
}
static void chain_rotate(void)
{
    if (g_chain_n < 2) return;
    int h = g_chain[0];
    for (int i = 0; i + 1 < g_chain_n; i++) g_chain[i] = g_chain[i + 1];
    g_chain[g_chain_n - 1] = h;
}
static void chain_make_head(int rec, int cycle)
{
    int i = chain_find(rec);
    if (i < 0) return;
    if (!cycle || i != 0) {
        chain_rotate();
        i = chain_find(rec);
        if (i == 0) return;
        for (; i > 0; i--) g_chain[i] = g_chain[i - 1];
        g_chain[0] = rec;
    } else if (g_chain_n > 1) chain_rotate();
}
static int chain_next(int rec, int cycle)
{
    if (rec < 0 || chain_find(rec) < 0) return rec;
    if (cycle && g_chain[0] == rec) return g_chain_n > 1 ? g_chain[1] : rec;
    return rec;
}
static int rec_class(int rec)
{
    int c = -1;
    if (rec >= 0) asb_target_record_info(rec, NULL, &c, NULL, NULL, NULL, NULL);
    return c;
}
static int head(void) { return g_chain_n > 0 ? g_chain[0] : -1; }

typedef struct { int rec; int score; int flag; } HtScore;
static HtScore g_s[HT_MAX];
static int     g_sn;

/* FUN_8c0e6232(list, only_unflagged) */
static int best_rec(int only_unflagged)
{
    int best = -1, bs = 0;
    for (int k = 0; k < g_sn; k++) {
        if (only_unflagged && g_s[k].flag) continue;
        if (bs < g_s[k].score) { bs = g_s[k].score; best = g_s[k].rec; }
    }
    return best;
}

static int g_trace = -1;
static int g_wall = 0;                               /* (1704) ctx+0x340 */
static int g_eye = 0; static float g_eye_pos[3], g_eye_yaw;   /* ctx+0x16c / +0x160 */

/* the translation of the target's object matrix: the animated root (hip)
 * for a figure, the position for a prop */
float hero_target_base_y(const GameObject *o, int cls)
{
    if (cls == 1 && o->aob_model && o->aob_model->node_count > 0 && o->aob_model->nodes[0].parent < 0) {
        float y = o->aob_model->nodes[0].world_matrix[7];
        if (y - o->pos[1] > -50.0f && y - o->pos[1] < 250.0f) return y;   /* PORT: never posed yet */
    }
    return o->pos[1];
}

/* FUN_8c10dad4: score every entry, keep the chain */
static void score_pass(const GameObject *hero, float aim)
{
    int run_edge = !(g_prev_run > HT_RUN_EDGE) && aim > HT_RUN_EDGE;
    int plain = hero_wall_side() == 0;                   /* ctx+0x338 == 0, no peek */
    float hip = hero_hip_height();                       /* (1705) ctx+0x50 is the hip */
    float E[3] = { hero->pos[0], hero->pos[1] + hip + HT_EYE_Y, hero->pos[2] };
    float body = hero->rot[1];                           /* ctx+0x88 */
    if (g_eye) {                                         /* (1704) 0x8c10db12 */
        E[0] = g_eye_pos[0]; E[1] = g_eye_pos[1] + hip + HT_EYE_Y; E[2] = g_eye_pos[2];
        body = g_eye_yaw;
    }
    Camera *cam = camera_get_active();
    float far = (cam && cam->far_clip > 0.0f) ? cam->far_clip : 20000.0f;   /* 0x8c23fcc0 */
    float farm = far - HT_FAR_MARGIN;
    int alert = hud_radar_get_alert();
    int found = 0;                                       /* sp+52 */
    g_sn = 0;
    int nrec = asb_target_record_count();
    for (int i = 0; i < nrec && g_sn < HT_MAX; i++) {
        int owner, cls, en, aud; float hgt, w;
        if (!asb_target_record_info(i, &owner, &cls, &en, &aud, &hgt, &w)) continue;
        if (!(aud & 1)) continue;                        /* the player's list */
        HtScore *e = &g_s[g_sn++];
        e->rec = i; e->score = 0; e->flag = 0;
        GameObject *o = slot_obj(owner);
        int score = 0;
        const char *why = "flags";   /* (1481) trace only */
        float why_t = -1.0f;
        int ei = asb_enemy_index_for_object(owner);
        if (en && o && (o->flags & OBJ_FLAG_VISIBLE) && (o->flags & OBJ_FLAG_ACTIVE) &&
            !(ei >= 0 && (asb_enemy_on_ground(ei) || asb_enemy_out_of_level(ei)))) {     /* 0x8c10dbc4 + (1353) FUN_8c05b810's -100 */
            float T[3] = { o->pos[0], (hip > 0.0f ? hero_target_base_y(o, cls) : o->pos[1]) + hgt, o->pos[2] };
            float r[3];
            look_at_euler(E, T, r);
            float pitch = -r[0];
            float yaw   = wrap_pi(r[1] - body + 3.14159265f);
            why = "cone";
            float dx = E[0] - T[0], dy = E[1] - T[1], dz = E[2] - T[2];
            float d2 = dx * dx + dy * dy + dz * dz;
            if (g_trace >= 2) {
                static int fr2 = 0;
                if ((++fr2 % 120) == 0)
                    fprintf(stderr, "[target] check rec %d obj %d class %d: pitch %+.2f yaw %+.2f d %.0f body %.2f at (%.0f, %.0f) target (%.0f, %.0f, %.0f)\n",
                            i, owner, cls, pitch, yaw, sqrtf(d2), body, hero->pos[0], hero->pos[2], T[0], T[1], T[2]);
            }
            if (pitch >= -HT_PITCH_MAX && pitch <= HT_PITCH_MAX &&
                yaw >= -HT_YAW_MAX && yaw <= HT_YAW_MAX &&
                d2 < HT_DIST2_MAX && farm * farm > d2) {
                why = "ok";
                float sc;
                if (run_edge && plain) {
                    float sd = sqrtf(d2);
                    sd = (sd > HT_DIST_CAP) ? 1.0f : sd * HT_DIST_SCALE;
                    sc = (1.0f - sd) * HT_DIST_POINTS;
                } else
                    sc = (1.0f - fabsf(yaw * 57.29578f) / HT_YAW_DEG) * HT_YAW_POINTS;
                score = (int)sc;
                ActHit h;
                /* (1266) 0x8c10de1c: FUN_8c0470da(*0x8c148ce0 = _dec, E, T, 2,
                 * rec+0x28 = 0x1000) -> one-sided walk against shot geometry.
                 * HH_TARGET_ROM=0 = the old _col test, every category. */
                static int trom = -1;
                if (trom < 0) { const char *ev = getenv("HH_TARGET_ROM"); trom = !(ev && ev[0] == '0'); }
                if (trom ? asb_dec_query_segment_rom(E, T, 2, 0x1000u, &h) : asb_collision_query_segment(E, T, &h)) { score = 0; why = "sight"; why_t = h.t; }   /* 0x8c10de1e */
            }
        }
        if (score < 0) score = 0;
        if (score > 100) score = 100;
        if (score && (cls == 1 || cls == 2)) found = 1;
        /* the flag e[8]: mode 0 -> 1, mode 1 -> class != 1, mode 2 -> 0 */
        e->flag = (g_mode == 0) ? 1 : (g_mode == 1) ? (cls != 1) : 0;
        if ((alert == 2 || alert == 3) && (cls == 3 || cls == 4)) score = 0;   /* 0x8c10dee6 */
        e->score = score;
        if (g_trace >= 2) {   /* (1481) the outcome next to the check line */
            static int fr3 = 0;
            if ((++fr3 % 120) == 0)
                fprintf(stderr, "[target] score rec %d: %d (%s %.3f; mode %d, aim %.2f, run_edge %d, plain %d, alert %d)\n",
                        i, score, why, why_t, g_mode, aim, run_edge, plain, alert);
        }
    }
    /* the second loop: who stays in the chain */
    for (int k = 0; k < g_sn; k++) {
        HtScore *e = &g_s[k];
        int cls = rec_class(e->rec);
        if (g_mode == 2 && found && !(cls == 1 || cls == 2)) e->score = 0;
        int keep = 0;
        if (e->score) {
            if (g_mode == 1) {
                if (cls == 1) keep = 1;
                else if (cls == 2 && head() >= 0 && rec_class(head()) == 1) keep = 1;
            } else if (g_mode == 2) keep = 1;
        }
        if (keep) chain_add(e->rec); else chain_remove(e->rec);
    }
    /* the gun coming up with no wall side: the best unflagged entry heads */
    if (plain && run_edge) {
        int b = best_rec(1);
        if (b >= 0) chain_make_head(b, 0);
    }
}

/* (1820) WHERE HE AIMS, FUN_8c10e0c0 0x8c10e2ac..0x8c10e4c4, while there is a
 * lock:
 *   A = his matrix (ctx+0x24 + 8), W = the weapon matrix ctx+0x1c8
 *   E = (A.x, W.y, A.z), O = (A - W) with y = 0
 *   T = the target's matrix, d = |T - W|
 *   T += (its move of one tick) * d / (row+0x14 * 100 / (fps >> 1)): the lead
 *   T.y += rec+0x14
 *   O *= 1 beyond 200, (d - 100) / 100 between, 0 below 100;  T += O
 *   ctx+0x248 = pitch E -> T, ctx+0x24c = yaw E -> T
 * So the BARREL points at the target, not the body axis beside it.  Then
 * FUN_8c10e810: ctx+0x23c/+0x240 follow at 7 degrees (0.122173) a tick and
 * 0.4, and snap while the gun layer ctx+0x104 is below 0.01.
 * HH_AIM_POINT_OLD=1 = alt (his axis straight to the target, no filter). */
static int   g_aim_valid;
static float g_aim_raw[2], g_aim_mid[2], g_aim_cur[2];     /* pitch, yaw */
static const GameObject *g_lead_obj;
static float g_lead_pos[3];

static int aim_point_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_AIM_POINT_OLD"); old = (e && e[0] == '1'); }
    return old;
}

static void aim_point_tick(const GameObject *hero, float dt)
{
    int slot = hero_target_locked();
    ObjectManager *mgr = objman_get_global();
    const GameObject *t = (mgr && slot >= 0 && slot < mgr->count) ? mgr->slots[slot] : NULL;
    if (!t || aim_point_old()) { g_aim_valid = 0; g_lead_obj = NULL; return; }
    float vel[3] = { 0, 0, 0 };
    if (t == g_lead_obj && dt > 1e-4f)
        for (int k = 0; k < 3; k++) vel[k] = (t->pos[k] - g_lead_pos[k]) / dt;
    if (vel[0]*vel[0] + vel[1]*vel[1] + vel[2]*vel[2] > 3000.0f * 3000.0f)
        vel[0] = vel[1] = vel[2] = 0.0f;                  /* PORT: a script moved it */
    g_lead_obj = t;
    memcpy(g_lead_pos, t->pos, sizeof g_lead_pos);

    float M[12], W[3] = { hero->pos[0], hero->pos[1] + HT_EYE_Y, hero->pos[2] };
    if (hero_weapon_muzzle(hero, M)) {
        float x = M[3] - hero->pos[0], y = M[7] - hero->pos[1], z = M[11] - hero->pos[2];
        if (x*x + y*y + z*z < 350.0f * 350.0f) { W[0] = M[3]; W[1] = M[7]; W[2] = M[11]; }   /* PORT: not posed yet */
    }
    float T[3] = { t->pos[0], hero_target_base_y(t, hero_target_locked_class()), t->pos[2] };
    float dx = T[0] - W[0], dy = T[1] - W[1], dz = T[2] - W[2];
    float d = sqrtf(dx*dx + dy*dy + dz*dz);
    const WeaponDesc *w = weapon_desc(hero_weapon_desc_row(hero_weapon_current()));
    float lead = (w && w->ammo_max > 0.0f) ? d / (w->ammo_max * 100.0f) : 0.0f;
    float k = (d - 100.0f) / 100.0f;
    k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
    T[0] += vel[0] * lead + (hero->pos[0] - W[0]) * k;
    T[1] += vel[1] * lead + hero_target_aim_height();
    T[2] += vel[2] * lead + (hero->pos[2] - W[2]) * k;
    float ex = T[0] - hero->pos[0], ez = T[2] - hero->pos[2], h = sqrtf(ex*ex + ez*ez);
    if (h < 1.0f) return;
    g_aim_raw[0] = atan2f(T[1] - W[1], h);
    g_aim_raw[1] = obj_yaw_for_direction(ex, ez);
    if (!g_aim_valid || hero_aim_pose_weight() < 0.01f) {
        memcpy(g_aim_mid, g_aim_raw, sizeof g_aim_mid);
        memcpy(g_aim_cur, g_aim_raw, sizeof g_aim_cur);
    } else {
        float G = dt * 30.0f, rate = 0.122173f * G, sm = 0.4f * G;
        if (sm > 1.0f) sm = 1.0f;
        for (int i = 0; i < 2; i++) {                     /* FUN_8c0feff8 */
            float e = remainderf(g_aim_raw[i] - g_aim_mid[i], 6.28318531f);
            g_aim_mid[i] = fabsf(e) > rate ? g_aim_mid[i] + (e > 0.0f ? rate : -rate) : g_aim_raw[i];
            g_aim_cur[i] = remainderf(g_aim_cur[i] + remainderf(g_aim_mid[i] - g_aim_cur[i], 6.28318531f) * sm, 6.28318531f);
        }
    }
    g_aim_valid = 1;
}

int hero_target_aim_angles(float *pitch, float *yaw, float *yaw_raw)
{
    if (!g_aim_valid) return 0;
    if (pitch)   *pitch   = g_aim_cur[0];
    if (yaw)     *yaw     = g_aim_cur[1];
    if (yaw_raw) *yaw_raw = g_aim_raw[1];
    return 1;
}

int hero_target_tick(const GameObject *hero, float dt)
{
    if (!hero || !hero_target_enabled()) { g_lock = -1; return -1; }
    if (g_trace < 0) { const char *t = getenv("HH_TARGET_TRACE"); g_trace = t ? atoi(t) : 0; }
    float g = dt * 30.0f;
    float aim = hero_run_factor();                       /* ctx+0xfc, the gun up (792) */
    int wall = g_wall = hero_wall_edge_view(hero, g_eye_pos, &g_eye_yaw, &g_eye);   /* ctx+0x340, (1704) */

    /* FUN_8c10e0c0's head: the mode */
    if (wall) { if (g_mode == 0) g_mode = 1; }
    else {
        if (!(g_prev_run > HT_RUN_EDGE) && aim > HT_RUN_EDGE) g_mode = 1;
        if (g_mode == 2 && !(g_prev_run > 0.9f) && aim > 0.9f) g_mode = 1;   /* 0x8c10e1e0 */
        if (g_prev_run > HT_RUN_EDGE && !(aim > HT_RUN_EDGE)) g_mode = 0;
    }
    score_pass(hero, aim);

    /* X: a tap (released within 8 frames, 0x8c10e278) makes the queued
     * next target (ctx+0x298) the head; holding it is the camera button */
    int consider = 0;                                    /* sp+116 */
    if (g_trace >= 3 && (g_x_now || g_x_prev))
        fprintf(stderr, "[target] tick: x %d prev %d frames %.1f aim %.2f wall %d mode %d next %d\n",
                g_x_now, g_x_prev, g_x_frames, aim, wall, g_mode, g_next);
    if (aim > HT_RUN_EDGE || wall) {
        /* (1704) 0x8c10e1ba/0x8c10e1c8: every tick but the one X is released
         * in -- the port queued the next target only while X was held */
        if (g_x_now || !g_x_prev) consider = 1;
        else {
            int cyc = 0;
            if (g_x_frames < 8.0f || wall) {
                if (g_lock >= 0) cyc = 1;
                g_mode = 2;
                score_pass(hero, aim);
            }
            if (g_next >= 0) {
                chain_make_head(g_next, cyc);
                if (g_trace) fprintf(stderr, "[target] X tap: record %d to the front (mode %d)\n", g_next, g_mode);
            }
        }
    } else consider = 1;

    int prev_lock = g_lock;
    g_lock = head();                                     /* ctx+0x290 = 0x294 = head */

    if (consider) {
        if (aim > HT_RUN_EDGE || wall) {
            int flag = (g_mode == 1 && head() >= 0 && rec_class(head()) == 1);
            int b = best_rec(flag);
            if (g_x_frames < 8.0f || wall) {
                int cand = (g_lock >= 0) ? g_lock : b;
                g_next = chain_next(cand, 1);
                if (g_next == g_lock) g_next = -1;
            } else if (g_mode == 2 || b < 0 || rec_class(b) == 1) {
                g_next = b; g_lock = b;
                if (b >= 0) chain_make_head(b, 0);
            } else g_next = -1;
        } else g_next = -1;
    }

    /* ctx+0x238 / ctx+0x268, FUN_8c10af24: kept by the input step */
    if (g_x_now) g_x_frames += g; else g_x_frames = 0.0f;
    g_x_prev = g_x_now;
    g_prev_run = aim;

    if (g_trace && g_lock != prev_lock) {
        int owner = -1; asb_target_record_info(g_lock, &owner, NULL, NULL, NULL, NULL, NULL);
        fprintf(stderr, "[target] lock -> %s%d (object %d, mode %d, chain %d, next %d)\n",
                g_lock < 0 ? "none " : "record ", g_lock, owner, g_mode, g_chain_n, g_next);
    }
    aim_point_tick(hero, dt);                            /* (1820) */
    return hero_target_locked();
}

int hero_target_wall(void) { return g_wall; }

/* (1704) ctx+0x298, the white bracket */
int hero_target_next(int *cls, float *height)
{
    if (g_next < 0) return -1;
    int owner = -1;
    asb_target_record_info(g_next, &owner, cls, NULL, NULL, height, NULL);
    return owner;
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

float hero_target_weight(void)
{
    float w = 1.0f;
    if (g_lock >= 0) asb_target_record_info(g_lock, NULL, NULL, NULL, NULL, NULL, &w);
    return w;
}

int hero_target_mode(void) { return g_mode; }

void hero_target_reset(void)
{
    g_mode = 0; g_lock = -1; g_prev_run = 0.0f;
    g_chain_n = 0; g_next = -1; g_sn = 0; g_wall = g_eye = 0;
    g_x_prev = g_x_now = 0; g_x_frames = 0.0f;
    g_aim_valid = 0; g_lead_obj = NULL;
}
