/* hero_aim_pose.c -- see hero_aim_pose.h. */
#include "hero_aim_pose.h"
#include "hero_target.h"
#include "weapon_table.h"
#include "hero_weapon.h"
#include "object.h"
#include "aoa_loader.h"
#include "asb_vm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AIM_BONE_LAST   14        /* FUN_8c07f258(.., 0, 14): 0..14 inclusive */
#define AIM_MIN_WEIGHT  0.01f     /* 0x8c1102b0 */
#define AIM_HOLD_S      1.0f      /* ctx+0x10c = fps frames */
#define AIM_PITCH_DECAY 0.7f      /* 0x8c10f740 */
/* (795) the weapon Jack carries, ctx+0x1ac */
#define AIM_WEAPON      hero_weapon_current()
#define AIM_EYE_Y       80.0f     /* hero_target.c's E: ctx+0x50 + (0, 80, 0) */

static float s_v, s_m;            /* ctx+0x104, ctx+0x108 */
static float s_height;            /* ctx+0x220 */
static float s_aim;               /* ctx+0xfc of this frame */
static float s_hold;              /* ctx+0x10c, seconds here */
static float s_fire_t = -1.0f;    /* ctx+0x118 as time; < 0 = at rest */
static int   s_pending;           /* ctx+0x128 */

void hero_aim_pose_set_pending(int p) { s_pending = p; }

int hero_aim_pose_enabled(void)
{
    static int e = -1;
    if (e < 0) { const char *s = getenv("HH_AIM_POSE"); e = !(s && s[0] == '0'); }
    return e;
}

void hero_aim_pose_reset(void)
{
    s_v = s_m = s_height = s_aim = s_hold = 0.0f;
    s_fire_t = -1.0f;
    s_pending = 0;
}

/* FUN_8c0fef54 */
static void spring(float T, float S, float R, float G)
{
    float r = R * G;
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    if (T > s_m) { s_m += S * G; if (s_m > T) s_m = T; }
    else         { s_m -= S * G; if (s_m < T) s_m = T; }
    s_v += (s_m - s_v) * r;
}

void hero_aim_pose_fire(void)
{
    s_fire_t = 0.0f;
    s_hold = AIM_HOLD_S;
}

int   hero_aim_pose_up(void)     { return s_v > 0.99f; }
float hero_aim_pose_weight(void) { return s_v; }

void hero_aim_pose_tick(const GameObject *hero, float aim, float g)
{
    if (g <= 0.0f || !hero) return;
    s_aim = aim;
    int locked = hero_target_locked();
    ObjectManager *mgr = objman_get_global();
    GameObject *t = (mgr && locked >= 0 && locked < mgr->count) ? mgr->slots[locked] : NULL;

    int w = hero_weapon_current();
    int blocked = (w == 7 || w == 8 || w == 9);          /* 0x8c10f4cc: no layer for these */
    if (blocked) {
        spring(0.0f, 0.2f, 0.2f, g);
    } else if (t) {
        spring(1.0f, 0.4f, 0.6f, g);
        /* ctx+0x23c: the pitch from the eye to the lock, up positive */
        float E[3] = { hero->pos[0], hero->pos[1] + AIM_EYE_Y, hero->pos[2] };
        float ty = t->pos[1] + hero_target_aim_height();
        float dx = t->pos[0] - E[0], dz = t->pos[2] - E[2];
        float pitch = atan2f(ty - E[1], sqrtf(dx * dx + dz * dz));
        s_height = weapon_aim_height(pitch);
    } else {
        if (s_pending || s_hold > 0.0f) {
            if (s_hold > 0.0f) s_hold -= g / 30.0f;
            spring(1.0f, 0.4f, 0.6f, g);
        } else {
            spring(0.0f, 0.2f, 0.2f, g);
        }
        s_height *= powf(AIM_PITCH_DECAY, g);
    }

    /* ctx+0x118: the fire clip runs once on the layer */
    if (s_fire_t >= 0.0f) {
        s_fire_t += g / 30.0f;
        float len = 0.0f;
        if (hero->anim) {
            const char *n = weapon_fire_clip(AIM_WEAPON, 0.0f);
            for (int ci = 0; n && ci < hero->anim->clip_count; ci++)
                if (strcasecmp(hero->anim->clips[ci].name, n) == 0) {
                    const AoaClip *c = &hero->anim->clips[ci];
                    len = c->fps > 0 ? (float)c->frame_count / (float)c->fps : 0.0f;
                    break;
                }
        }
        if (s_fire_t >= len) s_fire_t = -1.0f;
    }

    static int tr = -1;
    if (tr < 0) tr = getenv("HH_AIM_POSE_TRACE") ? 1 : 0;
    if (tr) {
        static int fr = 0;
        if ((++fr % 30) == 0)
            fprintf(stderr, "[aimpose] aim %.2f lock %d weight %.3f (m %.2f) height %+.2f hold %.2f fire %.2f\n",
                    aim, locked, s_v, s_m, s_height, s_hold, s_fire_t);
    }
}

static void slerp4(float *o, const float *a, const float *b, float t)
{
    float dot = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
    float c[4] = { b[0], b[1], b[2], b[3] };
    if (dot < 0) { dot = -dot; c[0] = -c[0]; c[1] = -c[1]; c[2] = -c[2]; c[3] = -c[3]; }
    if (dot > 0.9999f) {
        float n = 0.0f;
        for (int k = 0; k < 4; k++) { o[k] = a[k] + t * (c[k] - a[k]); n += o[k] * o[k]; }
        n = 1.0f / sqrtf(n);
        for (int k = 0; k < 4; k++) o[k] *= n;
        return;
    }
    float th = acosf(dot), s = sinf(th);
    float s0 = sinf((1 - t) * th) / s, s1 = sinf(t * th) / s;
    for (int k = 0; k < 4; k++) o[k] = a[k] * s0 + c[k] * s1;
}

/* FUN_8c07eb2c for one bone: the keyframe at a time, frame-interpolated */
static int sample(const GameObject *obj, const char *name, int slot, float t, float q[4])
{
    if (!name || !obj->anim) return 0;
    const AoaClip *c = NULL;
    for (int ci = 0; ci < obj->anim->clip_count; ci++)
        if (strcasecmp(obj->anim->clips[ci].name, name) == 0) { c = &obj->anim->clips[ci]; break; }
    if (!c || !c->keyframes || slot >= c->bone_count || c->frame_count <= 0) return 0;
    float ff = (t > 0.0f ? t : 0.0f) * (float)c->fps;
    int fa = (int)ff, fb;
    if (fa >= c->frame_count) fa = c->frame_count - 1;
    fb = fa + 1 < c->frame_count ? fa + 1 : fa;
    float fr = ff - (float)fa;
    if (fr < 0.0f) fr = 0.0f;
    if (fr > 1.0f) fr = 1.0f;
    const AoaBoneKeyframe *ka = &c->keyframes[slot * c->frame_count + fa];
    const AoaBoneKeyframe *kb = &c->keyframes[slot * c->frame_count + fb];
    float a[4] = { ka->qx, ka->qy, ka->qz, ka->qw }, b[4] = { kb->qx, kb->qy, kb->qz, kb->qw };
    if (a[0]*a[0] + a[1]*a[1] + a[2]*a[2] + a[3]*a[3] < 0.001f) return 0;
    if (fa == fb || fr < 0.001f) { memcpy(q, a, sizeof(a)); return 1; }
    slerp4(q, a, b, fr);
    return 1;
}

void hero_aim_pose_bone(const GameObject *obj, int slot,
                        float *qx, float *qy, float *qz, float *qw)
{
    if (slot < 0 || slot > AIM_BONE_LAST || !hero_aim_pose_enabled()) return;
    if (s_aim == 0.0f || s_v < AIM_MIN_WEIGHT) return;     /* ctx+0xfc, 0x8c1102b0 */
    int ps = asb_get_player_slot();
    if (ps < 0 || objman_get(objman_get_global(), ps) != obj) return;

    float t = s_fire_t > 0.0f ? s_fire_t : 0.0f;
    float mid[4], side[4], layer[4];
    if (!sample(obj, weapon_fire_clip(AIM_WEAPON, 0.0f), slot, t, mid)) return;
    float h = s_height;
    const char *other = weapon_fire_clip(AIM_WEAPON, h < 0.0f ? -1.0f : 1.0f);
    if (h != 0.0f && sample(obj, other, slot, t, side))
        slerp4(layer, mid, side, fabsf(h));
    else
        memcpy(layer, mid, sizeof(mid));
    float base[4] = { *qx, *qy, *qz, *qw }, out[4];
    slerp4(out, base, layer, s_v > 1.0f ? 1.0f : s_v);
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
}
