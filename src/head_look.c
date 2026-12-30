/* head_look.c -- see head_look.h for the ground truth. */
#include "head_look.h"
#include "hero_grenade.h"
#include "hero_action.h"
#include "crate_push.h"
#include "player_death.h"
#include "hero_hit.h"
#include "hero_roll.h"
#include "hero_mine.h"
#include "hero_stealth.h"
#include "object.h"
#include "acm_play.h"
#include "agd_loader.h"
#include "asb_vm.h"
#include "enemy_head.h"
#include "hero_aim_pose.h"
#include "hero_crouch.h"
#include "hero_target.h"
#include "hero_wall.h"
#include "hero_weapon.h"
#include "kamui2.h"
#include "dc_rng.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define DEG(x) ((float)((x) * M_PI / 180.0))

/* --- the hero context fields (ctx+0x2a4 ..) --- */
static int   s_mode;            /* 0x2a8 */
static float s_point[3];        /* 0x2b0 */
static const float *s_ptr;      /* 0x2ac (mode 2) */
static int   s_obj = -1;        /* 0x2ac (mode 3) */
static float s_weight;          /* 0x2a4 */
static float s_idle_blend;      /* 0x2c0 */
static float   s_idle_timer;      /* 0x2c4 */
static float s_idle_pitch;      /* 0x2c8 */
static float s_idle_yaw;        /* 0x2cc */
static int   s_shoulder = 1;    /* 0x2bc */
/* the idle-glance parking (0x8c14b6f8 / 0x8c243600 / 0x8c246134) */
static int   s_parked_mode = -1;
static float s_parked_point[3];
static const float *s_parked_ptr;
static int   s_parked_obj = -1;
static int   s_idle_frames;
/* the smoothed head rotation (the DC keeps a quaternion at ctx+0) */
static float s_pitch, s_yaw;
static int   s_trace = -1;

static float frand(void) { return (float)rand() / ((float)RAND_MAX + 1.0f); }
static float norm_angle(float a)
{
    while (a >  (float)M_PI) a -= (float)(2 * M_PI);
    while (a < -(float)M_PI) a += (float)(2 * M_PI);
    return a;
}

void head_look_set_mode(int mode, const float *point, int obj_handle)
{
    if (s_mode == mode) return;                 /* the DC's dedup guard */
    s_mode = mode;
    if (mode == 1 && point) memcpy(s_point, point, sizeof(s_point));
    else if (mode == 2) s_ptr = point;
    else if (mode == 3) s_obj = obj_handle;
    else if (mode == 4) s_idle_timer = 0;
}

void head_look_reset(void)
{
    s_mode = 0; s_ptr = NULL; s_obj = -1; s_weight = 0.0f;
    s_idle_blend = 0.0f; s_idle_timer = 0; s_idle_pitch = s_idle_yaw = 0.0f;
    s_parked_mode = -1; s_idle_frames = 0; s_pitch = s_yaw = 0.0f;
}

/* FUN_8c07ba44: the LOAT consumer and the idle-glance parking. */
static void loat_select(const float head[3], float body_yaw, int had_input)
{
    int n = agd_loat_count(), best = -1;
    float best_d2 = 1e9f;
    static int listed = -1;
    if (s_trace && listed != n) {
        listed = n;
        for (int i = 0; i < n; i++) {
            const float *p = agd_loat_pos(i);
            fprintf(stderr, "[head_look] LOAT %d at (%.0f, %.0f, %.0f) radius %.0f %s\n", i, p[0], p[1], p[2],
                    sqrtf(agd_loat_radius_sq(i)), agd_loat_enabled(i) ? "on" : "off");
        }
    }
    for (int i = 0; i < n; i++) {
        if (!agd_loat_enabled(i)) continue;
        const float *p = agd_loat_pos(i);
        float dx = p[0] - head[0], dy = p[1] - head[1], dz = p[2] - head[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > agd_loat_radius_sq(i)) continue;
        ActHit h;
        /* the DC tests the whole segment (FUN_8c046e96, mode 1); the
         * port's query also sees the GBSP floor tier, and a point a few
         * units above a desk or the floor hits that just before the end --
         * a hit in the last 3 % of the way is not a wall */
        /* (1261) 0x8c07baf0: FUN_8c046e96(*0x8c148ce0 = _dec, ., ., 1, rec)
         * with rec+0x28 = 0x400 (0x8c07bab8) -- the enemy sight line itself
         * (asb_enemy_sight_line).  HH_HEADLOOK_ROM=0 = the old _col test. */
        static int rom = -1;
        if (rom < 0) { const char *e = getenv("HH_HEADLOOK_ROM"); rom = !(e && e[0] == '0'); }
        memset(&h, 0, sizeof h);
        int hidden = rom ? !asb_enemy_sight_line_bodies(head, p, -1)
                         : (asb_collision_query_segment(head, p, &h) && h.t < 0.97f);
        float lxz = sqrtf(dx * dx + dz * dz);
        float pitch = atan2f(dy, lxz);
        float yaw_rel = norm_angle(obj_yaw_for_direction(dx, dz) - body_yaw);
        static int shown = 0;
        if (s_trace && shown < 8) { shown++;
            fprintf(stderr, "[head_look] LOAT %d in range (d %.0f): %s (t %.2f at %.0f,%.0f,%.0f), pitch %.0f yaw %.0f\n", i, sqrtf(d2),
                    hidden ? "hidden" : "visible", hidden ? h.t : 1.0f, hidden ? h.point[0] : 0.0f, hidden ? h.point[1] : 0.0f, hidden ? h.point[2] : 0.0f,
                    pitch * 180.0f / (float)M_PI, yaw_rel * 180.0f / (float)M_PI); }
        if (hidden) continue;
        if (fabsf(pitch) > DEG(70) || fabsf(yaw_rel) > DEG(70)) continue;
        if (d2 < best_d2) { best_d2 = d2; best = i; }
    }
    if (s_parked_mode < 0) {
        if (best >= 0) head_look_set_mode(1, agd_loat_pos(best), -1);
        else           head_look_set_mode(0, NULL, -1);
    }
    /* 0x8c246134: frames since the last input; 240 of them (4 s at 60 Hz)
     * park the selector and ask for the idle glance, the next input
     * restores it. The port counts in 60-Hz frames like the pad tick. */
    if (had_input) s_idle_frames = 0; else s_idle_frames += 2;
    if (s_idle_frames >= 240 && s_idle_frames < 242) {
        s_parked_mode = s_mode; memcpy(s_parked_point, s_point, sizeof(s_point));
        s_parked_ptr = s_ptr; s_parked_obj = s_obj;
        s_mode = -1;                                 /* force the change */
        head_look_set_mode(4, NULL, -1);
        if (s_trace) fprintf(stderr, "[head_look] idle glance (parked mode %d)\n", s_parked_mode);
    } else if (s_idle_frames == 0 && s_parked_mode >= 0) {
        s_mode = -1;
        head_look_set_mode(s_parked_mode, s_parked_mode == 2 ? s_parked_ptr : s_parked_point,
                           s_parked_obj);
        s_parked_mode = -1;
    }
}

/* HH_HEAD_LOOK_TRACE: what the drawn head really does, bone 6 against the body */
static void head_bone_trace(const GameObject *o, const char *who, float pitch, float yaw, float w)
{
    static int n = 0;
    if (!o || !o->aob_model || (n++ % 31) != 0) return;
    const float *m = o->aob_model->bone_table[HEAD_LOOK_BONE];
    char b[160]; int l = 0;
    for (int k = 0; k < 3; k++)
        l += snprintf(b + l, sizeof b - (size_t)l, " %c: Gier %.0f Hoehe %.0f;", 'x' + k,
                      norm_angle(obj_yaw_for_direction(m[4*k], m[4*k+2]) - o->rot[1]) * 57.29578f,
                      asinf(fmaxf(-1.0f, fminf(1.0f, m[4*k+1]))) * 57.29578f);
    fprintf(stderr, "[head_look] Kopfknochen %s:%s Soll Gier %.0f Neigung %.0f, Clip %d\n", who, b,
            yaw * w * 57.29578f, pitch * w * 57.29578f, o->anim_clip);
}

void head_look_tick(const float feet[3], float body_yaw, float forward, float side,
                    float steer, float run, float g, int had_input)
{
    if (s_trace < 0) s_trace = getenv("HH_HEAD_LOOK_TRACE") ? 1 : 0;
    /* (1863) the look starts 80 over the object's origin, the PELVIS (0x8c111086,
     * 0x8c111096), and the points are chosen from the pelvis itself (ctx+0x50,
     * 0x8c07ba64).  HH_HIP_OLD=1 = both at feet + 160. */
    float hip = obj_hip_height(objman_get(objman_get_global(), asb_get_player_slot()));
    float head[3] = { feet[0], feet[1] + (hip > 0.0f ? hip + 80.0f : 160.0f), feet[2] };
    float pick[3] = { feet[0], feet[1] + (hip > 0.0f ? hip : 160.0f), feet[2] };
    /* HH_HEAD_LOOK_TEST="<dx>:<dy>:<dz>" -- a fixed world point that far
     * from the hero's feet instead of the LOAT table (the axis check) */
    static int test = -1; static float tv[3];
    if (test < 0) { const char *e = getenv("HH_HEAD_LOOK_TEST"); test = (e && sscanf(e, "%f:%f:%f", &tv[0], &tv[1], &tv[2]) == 3) ? 1 : 0; }
    if (test) {
        static float tp_[3]; static int set = 0;
        if (!set) { set = 1; tp_[0] = feet[0] + tv[0]; tp_[1] = feet[1] + tv[1]; tp_[2] = feet[2] + tv[2]; }
        head_look_set_mode(1, tp_, -1);
    } else
    loat_select(pick, body_yaw, had_input);

    /* (1836) the branches of FUN_8c1108de the port did not have: crouch and
     * wall pitch, no look-at with the gun up, the look along the wall to its
     * end, the head on the locked target, the idle yaw.
     * HH_HEAD_LOOK_OLD=1 = alt. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HEAD_LOOK_OLD"); old = e && e[0] == '1'; }
    float wall = old ? 0.0f : hero_wall_contact();       /* ctx+0x328 */
    float aimp = 0.0f, aimy = 0.0f;
    int lock = !old && hero_target_aim_angles(&aimp, &aimy, NULL);   /* ctx+0x294 */
    if (!old) { forward = hero_aim_pose_forward(); side = hero_aim_pose_side(); }   /* ctx+0xe4 / +0xe8 */

    /* base pitch: 5 standing, 15 walking, 0 running (degrees, down) */
    float p = 5.0f + (forward > 0.0f ? forward : 0.0f) * 10.0f;
    if (!old) {
        if (forward < 0.0f) p += forward * 10.0f;
        if (hero_crouch_active()) p = 30.0f;             /* FUN_8c110880 */
        p += wall * (10.0f - p);                         /* 0x8c110960 */
    }
    p += run * (0.0f - p);
    float base = DEG(p);
    /* the yaw lean from the steer / side values (FUN_8c1108de 0x8c110a00 ff.) */
    float lean = steer * DEG(55);
    int mode = s_mode;
    if (!old && hero_aim_pose_weight() >= 0.01f && wall == 0.0f) {   /* 0x8c1109d2 */
        lean = 0.0f; mode = 0;
    } else if (!old && forward >= -0.5f && wall == 1.0f && !hero_weapon_reloading() &&
               ((hero_wall_side() < 0 && side < 0.1f) || (hero_wall_side() > 0 && side > -0.1f))) {
        /* 0x8c110af4..0x8c110bcc: 40 degrees to the wall's end, up to 120 */
        lean = (float)hero_wall_side() * (DEG(40) + DEG(80) * fabsf(hero_wall_weight()) * fabsf(side));
        mode = 0;
    } else if (forward < -0.5f) {
        if (steer > 0.0f) s_shoulder = 1; else if (steer < 0.0f) s_shoulder = -1;
        else if (side > 0.0f) s_shoulder = 1; else if (side < 0.0f) s_shoulder = -1;
        lean = (s_shoulder > 0 ? -1.0f : 1.0f) * (1.0f - fabsf(steer) * 0.5f) * DEG(55);
    } else if (fabsf(side) > 0.2f) {
        lean = side * (forward > 0.0f ? (1.0f - 0.5f * forward) : 1.0f) * (1.0f - 0.8f * run) * DEG(55);
    } else {
        s_shoulder = dc_rand_range(0, 1) ? 1 : -1;
    }

    float tp = base, ty = lean;
    if (lock && !hero_target_wall()) {                   /* 0x8c110cba: the head on the target */
        mode = 0;
        tp = base - aimp;
        ty = norm_angle(aimy - body_yaw);
        if (ty >  DEG(55)) ty =  DEG(55);
        if (ty < -DEG(55)) ty = -DEG(55);
    } else if (!old && hero_aim_pose_pending()) mode = 0;   /* 0x8c110d4c */
    int idle_path = 0;

    /* the blend weight */
    int still = (steer == 0.0f && forward <= 0.0f && fabsf(side) <= 0.2f);
    if (!old) still = steer == 0.0f && !lock && forward >= 0.0f && fabsf(side) <= 0.2f && wall == 0.0f;   /* 0x8c110d5c.. */
    if ((old ? mode : s_mode) == 0 && still) {
        s_weight *= 1.0f - 0.1f * g;
        if (s_weight < 0.01f) s_weight = 0.0f;
    } else {
        s_weight += (1.0f - s_weight) * g * 0.1f;
    }

    const float *target = NULL;
    float objpos[3];
    if (mode == 1) target = s_point;
    else if (mode == 2) target = s_ptr;
    else if (mode == 3 && s_obj >= 0) {
        GameObject *o = objman_get(objman_get_global(), s_obj);
        if (o) { objpos[0] = o->pos[0]; objpos[1] = o->pos[1]; objpos[2] = o->pos[2]; target = objpos; }
    } else if (mode == 4 && fabsf(steer) < 0.2f) {
        idle_path = 1;
        if (s_idle_timer <= 0) {
            s_idle_blend = 0.0f;
            /* (826) 60..90 object TICKS, 2-3 s: the DC's g is 1 at its
             * 30-Hz tick; this used to take g = dt*30 (0.5 at 60 Hz) AND
             * count down per frame, a new glance every 0.5-0.75 s */
            s_idle_timer = frand() * 30.0f + 60.0f;
            s_idle_pitch = base + frand() * DEG(40) - DEG(20);
            if (!old && (dc_lcg() & 1)) s_idle_yaw = frand() * DEG(160) - DEG(80);   /* 0x8c110f28 */
            if (s_trace) fprintf(stderr, "[head_look] idle: pitch %.1f deg for %.0f ticks\n",
                                 s_idle_pitch * 180.0f / (float)M_PI, s_idle_timer);
        }
        s_idle_timer -= g;
        s_idle_blend += (1.0f - s_idle_blend) * g * 0.1f;
        tp = s_idle_pitch;
        ty = old ? 0.0f : s_idle_yaw + (steer - s_idle_yaw) * fabsf(steer);   /* 0x8c110fda */
    }
    if (target) {
        float dx = target[0] - head[0], dy = target[1] - head[1], dz = target[2] - head[2];
        float pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
        float yaw_rel = norm_angle(obj_yaw_for_direction(dx, dz) - body_yaw);
        if (fabsf(pitch) <= DEG(70) && fabsf(yaw_rel) <= DEG(70)) {
            if (pitch >  DEG(30)) pitch =  DEG(30);
            if (pitch < -DEG(30)) pitch = -DEG(30);
            if (yaw_rel >  DEG(35)) yaw_rel =  DEG(35);
            if (yaw_rel < -DEG(35)) yaw_rel = -DEG(35);
            tp = base - pitch; ty = yaw_rel;
        }
    }

    /* ease towards the target: 0.3 per frame, at most 15 degrees per frame;
     * the idle glance with 0.04 * blend */
    float dp = norm_angle(tp - s_pitch), dy_ = norm_angle(ty - s_yaw);
    float d = sqrtf(dp * dp + dy_ * dy_);
    float t;
    if (idle_path) t = s_idle_blend * g * 0.04f;
    else if (d * g * 0.3f > DEG(15) * g && d > 0.0f) t = DEG(15) * g / d;
    else t = 0.3f * g;
    if (t > 1.0f) t = 1.0f;
    if (s_weight == 0.0f) { s_pitch = s_yaw = 0.0f; }       /* FUN_8c01158c: identity */
    else { s_pitch += dp * t; s_yaw += dy_ * t; }

    if (s_trace) head_bone_trace(objman_get(objman_get_global(), asb_get_player_slot()), "Jack", s_pitch, s_yaw, s_weight);

    static int trn = 0;
    if (s_trace && (trn++ % 30) == 0)
        fprintf(stderr, "[head_look] Bild %u mode %d weight %.2f pitch %.1f yaw %.1f (target %.1f/%.1f) idle %d\n",
                (unsigned)kmyGetFrameCount(), mode, s_weight, s_pitch * 180.0f / (float)M_PI, s_yaw * 180.0f / (float)M_PI,
                tp * 180.0f / (float)M_PI, ty * 180.0f / (float)M_PI, s_idle_frames);
}

static int action_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HEAD_ACTION_OLD"); old = e && e[0] == '1'; }
    return old;
}

int head_look_body_action(const struct GameObject *o, int action, float g)
{
    if (action_old() || !o || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0;
    if (!action && !(o->anim_once && strcasecmp(o->anim->clips[o->anim_clip].name, "CROUCH") != 0)) return 0;
    s_weight *= powf(0.5f, g);
    if (s_weight < 0.01f) s_weight = 0.0f;
    return 1;
}

int head_look_get(float *pitch, float *yaw, float *weight)
{
    if (pitch) *pitch = s_pitch;
    if (yaw) *yaw = s_yaw;
    if (weight) *weight = s_weight;
    return s_weight > 0.0f;
}

/* q = a * b */
static void qmul(float *o, const float *a, const float *b)
{
    o[0] = a[3]*b[0] + a[0]*b[3] + a[1]*b[2] - a[2]*b[1];
    o[1] = a[3]*b[1] - a[0]*b[2] + a[1]*b[3] + a[2]*b[0];
    o[2] = a[3]*b[2] + a[0]*b[1] - a[1]*b[0] + a[2]*b[3];
    o[3] = a[3]*b[3] - a[0]*b[0] - a[1]*b[1] - a[2]*b[2];
}
static void qaxis(float *q, int axis, float angle)
{
    float s = sinf(angle * 0.5f);
    q[0] = q[1] = q[2] = 0.0f; q[axis] = s; q[3] = cosf(angle * 0.5f);
}

void head_look_bone_rotation(const struct GameObject *obj, int slot,
                             float *qx, float *qy, float *qz, float *qw)
{
    /* (1843) FUN_8c1112a0 does not ADD the look to the clip, it REPLACES the
     * head's place: bone 6 = blend(the clip's chain 6..0, the target in the
     * body's axes, 0.5 - 0.5 cos(pi * weight); FUN_8c0fe79c the same
     * for enemies, weight as it is).  The wall poses turn the head
     * themselves, so adding looked 90..150 degrees aside instead of 42.
     * The chain's rotations pass through here one slot after the other; the
     * keyframes are stored for row vectors, i.e. conjugated -- turned round
     * on the way in and out.
     * HH_HEAD_ADD_OLD=1 (or HH_HEAD_AXES) = alt. */
    static const struct GameObject *who; static float chain[4]; static int have;
    if (slot == 0) { who = obj; have = 1; chain[0] = -*qx; chain[1] = -*qy; chain[2] = -*qz; chain[3] = *qw; return; }
    if (slot < HEAD_LOOK_BONE) {
        if (who == obj && have == slot) {
            float q[4] = { -*qx, -*qy, -*qz, *qw }, t[4];
            qmul(t, chain, q); memcpy(chain, t, sizeof t); have = slot + 1;
        }
        return;
    }
    if (slot != HEAD_LOOK_BONE) return;
    /* (1857) an actor of the running scene has the scene's head: his hero /
     * enemy tick, the only caller of FUN_8c1112a0 / FUN_8c0fe79c, rests.
     * The weight stood where it was, and the clips turn the figure in the
     * root bone, so the head looked back over the shoulder. */
    if (!action_old() && acm_play_active()) {
        ObjectManager *mg = objman_get_global();
        for (int i = 0; mg && i < mg->count; i++)
            if (mg->slots[i] == obj) { if (acm_play_is_actor(i)) return; break; }
    }
    /* the player's own head, or -- (719) -- an enemy's: the DC applies
     * both on bone 6 (FUN_8c1112a0 / FUN_8c0fe79c), so one hook serves
     * both and object.c needs to know about neither. */
    float pitch = s_pitch, yaw = s_yaw, w = s_weight;
    int ps_ = asb_get_player_slot(), enemy = 0;
    {   /* (2028)/(2031) every hero state but 0 and 1 clears bit 6 of his override
         * set at its start (FUN_8c030592): mine 2 (0x8c107876), roll 3
         * (0x8c107b42), push and silent attack 4/5 (0x8c1083e2), use and climb
         * 6/7 (0x8c108660), throw 9/10 (0x8c107eca), heavy hit 12
         * (0x8c1092be), death 13 (0x8c109498).  The head is the clip's then.
         * It looked past the man in his arm, up to 71 degrees.
         * HH_STEALTH_HEAD_OLD=1 = alt (4/5), HH_STATE_HEAD_OLD=1 = alt (the others). */
        static int so = -1, oo = -1, tr = -1;
        if (so < 0) { const char *v = getenv("HH_STEALTH_HEAD_OLD"); so = v && v[0] == '1'; }
        if (oo < 0) { const char *v = getenv("HH_STATE_HEAD_OLD"); oo = v && v[0] == '1'; }
        if (tr < 0) tr = getenv("HH_STATE_HEAD_TRACE") ? 1 : 0;
        if (ps_ >= 0 && objman_get(objman_get_global(), ps_) == obj) {
            const char *st = hero_stealth_owns() ? "Griff/Stoss" : hero_mine_busy() ? "Mine" : hero_grenade_busy() ? "Wurf" :
                             hero_roll_active() ? "Rolle" : hero_hit_running() ? "Treffer" : player_death_active() ? "Tod" :
                             crate_push_climbing() ? "Klettern" : hero_action_active() ? "Aktion" : NULL;
            if (tr && st) fprintf(stderr, "[kopfsperre] Bild %u %s: Kopfblick %.0f/%.0f Grad, Gewicht %.2f\n", (unsigned)kmyGetFrameCount(), st,
                                  s_yaw * 57.29578f, s_pitch * 57.29578f, s_weight);
            if (st && !(hero_stealth_owns() ? so : oo)) return;
        }
    }
    if (ps_ < 0 || objman_get(objman_get_global(), ps_) != obj) {
        enemy = 1;
        if (!enemy_head_get(obj, &pitch, &yaw, &w)) return;
        /* (2032) 0x8c0fcaae: state 0x16 (Stealth_Attacked) clears bits 2 and 6
         * and plays its clip alone.  HH_THROTTLED_HEAD_OLD=1 = alt. */
        extern int asb_enemy_throttled(const struct GameObject *o);
        static int to = -1;
        if (to < 0) { const char *v = getenv("HH_THROTTLED_HEAD_OLD"); to = v && v[0] == '1'; }
        if (asb_enemy_throttled(obj)) {
            if (getenv("HH_STATE_HEAD_TRACE")) fprintf(stderr, "[kopfsperre] Bild %u Gewuergter: Kopfblick %.0f/%.0f Grad, Gewicht %.2f\n",
                                                       (unsigned)kmyGetFrameCount(), yaw * 57.29578f, pitch * 57.29578f, w);
            if (!to) return;
        }
        if (s_trace > 0) head_bone_trace(obj, "Gegner", pitch, yaw, w);
    }
    if (w <= 0.0f) return;
    /* HH_HEAD_AXES="<pitch axis><yaw axis>[<order>]" -- the head bone's
     * local axes for nodding and turning (x/y/z, a leading '-' flips),
     * order 'p' = apply before the keyframe, default after. */
    /* (1837) MEASURED on the drawn bone: its x axis points UP, y sideways,
     * z out of the face.  (717) nodded about x and turned about y, i.e. the
     * two were swapped: a look 60 degrees aside bent the head 60 degrees
     * back.  HH_HEAD_AXES=xy = that. */
    static int add = -1;
    if (add < 0) { const char *v = getenv("HH_HEAD_ADD_OLD"); add = (v && v[0] == '1') || getenv("HH_HEAD_AXES"); }
    if (!add && who == obj && have == HEAD_LOOK_BONE) {
        float qy_[4], qp_[4], t[4], d[4], inv[4] = { -chain[0], -chain[1], -chain[2], chain[3] }, l[4];
        static const float base[4] = { 0.70710678f, 0.70710678f, 0.0f, 0.0f };   /* x up, y aside, z out of the face */
        qaxis(qy_, 1, yaw); qaxis(qp_, 0, -pitch);
        qmul(t, qy_, qp_); qmul(d, t, base); qmul(l, inv, d);
        l[0] = -l[0]; l[1] = -l[1]; l[2] = -l[2];
        /* the hero's weight goes through FUN_8c0fed4c, the enemy's +0x280 straight in (0x8c0fe8c4) */
        float k = w > 1.0f ? 1.0f : w;
        if (!enemy) k = 0.5f - 0.5f * cosf((float)M_PI * k);
        float a[4] = { *qx, *qy, *qz, *qw }, dot = a[0]*l[0] + a[1]*l[1] + a[2]*l[2] + a[3]*l[3], n = 0.0f;
        for (int i = 0; i < 4; i++) { a[i] += ((dot < 0.0f ? -l[i] : l[i]) - a[i]) * k; n += a[i] * a[i]; }
        n = sqrtf(n);
        if (n > 1e-4f) { *qx = a[0] / n; *qy = a[1] / n; *qz = a[2] / n; *qw = a[3] / n; return; }
    }
    static int parsed = 0, pa = 1, ya = 0, ps = 1, ys = -1, pre = 0, oldo = 0;
    if (!parsed) {
        parsed = 1;
        const char *e = getenv("HH_HEAD_AXES");
        if (e) {
            const char *c = e;
            ps = ys = 1; oldo = strcmp(e, "xy") == 0;
            if (*c == '-') { ps = -1; c++; }
            if (*c >= 'x' && *c <= 'z') pa = *c - 'x', c++;
            if (*c == '-') { ys = -1; c++; }
            if (*c >= 'x' && *c <= 'z') ya = *c - 'x', c++;
            if (*c == 'p') pre = 1;
        }
    }
    float qp[4], qyw[4], qa[4], qk[4] = { *qx, *qy, *qz, *qw }, qo[4];
    qaxis(qp, pa, ps * pitch * w);
    qaxis(qyw, ya, ys * yaw * w);
    if (oldo) qmul(qa, qp, qyw); else qmul(qa, qyw, qp);     /* nod first, then turn about the neck */
    if (pre) qmul(qo, qa, qk); else qmul(qo, qk, qa);
    *qx = qo[0]; *qy = qo[1]; *qz = qo[2]; *qw = qo[3];
}
