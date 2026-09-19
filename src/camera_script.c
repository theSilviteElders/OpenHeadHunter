/* camera_script.c -- (708) the AGD CAMS cameras; see camera_script.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "camera_script.h"
#include "camera.h"
#include "asb_vm.h"
#include "act_loader.h"

#define CS_SLOTS   256
#define CS_RATE    25.0f      /* 0x8c032c88: lim -> goal per 30-Hz frame */
#define CS_SMOOTH  0.15f      /* 0x8c032c90: eye/rot -> lim per 30-Hz frame */
#define CS_ROT_RATE 0.15f     /* 0x8c205604: lim_rot -> goal_rot, radians per frame */
#define CS_HERO_Y  100.0f     /* 0x8c03731c: the collision segment's start */

typedef struct {
    int      used;
    int      type;
    unsigned flags;
    float    goal[3], eye[3], lim[3];
    float    fixed_pt[3];
    float    goal_rot[3], rot[3], lim_rot[3], rot_snap[3];
    int      lock_pitch, lock_yaw;
    float    scale[3];
    int      attach;          /* types 2/4/7/8: the possessed object */
    float    attach_h;
    float    fov_h;           /* radians */
    /* type 7, the rail (FUN_8c03647c): A = +0xe0 (f0..f2), B = +0xec
     * (vec_e), F = +0xf8 = A + f22 * (B - A); range = f17 * scale_z;
     * f23/f24 the height lift near the hero */
    float    rail_a[3], rail_b[3], rail_f[3];
    float    rail_range, rail_lift, rail_lift_dist;
    /* type 8, the pivot (FUN_8c03390c): P = +0x130 (vec_f), R = +0x13c =
     * |f0..f2 - vec_f|, +0x140 (f29) holds the height at +0x144 (f1) */
    float    pivot[3], pivot_r, pivot_y;
    int      pivot_hold_y;
} CsCamera;

static CsCamera g_cs[CS_SLOTS];
static int      g_prev_active = -1;

/* (709) slot 8 = the engine's mode-13 camera (FUN_8c033d9c, read in its
 * first half): the ANCHOR +0xf8 stays put while the hero's lead point
 * L = pos + 2 * (pos - prev) is between `a` and `b` (XZ) from it, gets
 * pulled to distance b when he runs off and pushed to a when he closes in,
 * sits `c` above L, and looks at the hero 70 above his feet (170 when he
 * is within 20, 70 + 1.25 * (100 - d) within 100).  The trio (a, b, c) is
 * API[150]'s, DAT_8c14885c/60/64 = 200 / 350 / 50 by default.  API[151]
 * (FUN_8c0339e4) puts the anchor b behind the hero at the given angle.
 * The handler's own four _cam queries and its collision bookkeeping are
 * NOT transcribed; the common hero+100 -> eye test stands in. */
static float g_band[3] = { 200.0f, 350.0f, 50.0f };
static float g_anchor[3]; static int g_anchor_valid = 0;
static float g_hero_prev[3]; static int g_hero_prev_valid = 0;
static float g_look_h = 70.0f;

void camera_script_set_band(float a, float b, float c)
{
    g_band[0] = a; g_band[1] = b; g_band[2] = c;
}

void camera_script_init_behind(float angle_rad, const float hero_pos[3], float hero_yaw)
{
    float y = hero_yaw + angle_rad;
    g_anchor[0] = hero_pos[0] + sinf(y) * g_band[1];
    g_anchor[1] = hero_pos[1] + g_band[2];
    g_anchor[2] = hero_pos[2] + cosf(y) * g_band[1];
    g_anchor_valid = 1;
}

static void band_step(CsCamera *k, const float hero_pos[3])
{
    float L[3] = { hero_pos[0], hero_pos[1], hero_pos[2] };
    if (g_hero_prev_valid)
        for (int i = 0; i < 3; i += 2) L[i] += 2.0f * (hero_pos[i] - g_hero_prev[i]);
    memcpy(g_hero_prev, hero_pos, sizeof(g_hero_prev)); g_hero_prev_valid = 1;
    if (!g_anchor_valid) { g_anchor[0] = L[0] + g_band[1]; g_anchor[1] = L[1]; g_anchor[2] = L[2]; g_anchor_valid = 1; }
    float mid = 0.5f * (g_band[0] + g_band[1]), half = 0.5f * (g_band[1] - g_band[0]);
    float dx = g_anchor[0] - L[0], dz = g_anchor[2] - L[2];
    float d = sqrtf(dx * dx + dz * dz);
    float e = d - mid;
    if (e > half || e < -half) {
        float want = e > half ? g_band[1] : g_band[0];
        if (d > 0.0f) { dx = dx / d * want; dz = dz / d * want; } else { dx = want; dz = 0.0f; }
        g_anchor[0] = L[0] + dx; g_anchor[2] = L[2] + dz;
    }
    float y = L[1] + g_band[2];
    g_look_h = 70.0f;
    if (e < -half && d < 100.0f) {                 /* 0x8c034000..10: 100, 20, 70, 1.25, 0.625 */
        if (d > 20.0f) { g_look_h = 70.0f + 1.25f * (100.0f - d); y -= 0.625f * (100.0f - d); }
        else           { g_look_h = 170.0f; y -= 50.0f; }
    }
    g_anchor[1] = y;
    memcpy(k->goal, g_anchor, sizeof(k->goal));
    k->attach_h = g_look_h;
}
/* the live smoothing constants: FUN_8c032a72 resets them (25 / 0.15 /
 * 0.15 / 0.15), FUN_8c032cbc (API[144]) sets them from its arguments */
static float    g_rate_pos = CS_RATE, g_smooth_pos = CS_SMOOTH, g_rate_rot = CS_ROT_RATE, g_smooth_rot = CS_SMOOTH;
static int      g_blend_pending = 0;
static float    g_blend[4];
static float    g_prev_eye[3];              /* the live camera's eye, for a glide */
static int      g_prev_eye_valid = 0;

/* FUN_8c0326fc's mode -> +0xa8 map for the CAMS types */
static unsigned mode_flags(int type)
{
    switch (type) {
    case 1: return 0x002; case 2: return 0x003; case 3: return 0x000;
    case 4: return 0x001; case 5: return 0x008; case 6: return 0x011;
    case 7: return 0x021; case 8: return 0x041; case 9: return 0x001;
    case 10: return 0x080; case 11: return 0x100; case 12: return 0x200;
    case 13: return 0x401; case 14: return 0x801; default: return 0x004;
    }
}

static int as_int(float f) { int v; memcpy(&v, &f, sizeof(v)); return v; }

void camera_script_register(const AgdCamera *c)
{
    if (!c || c->slot < 0 || c->slot >= CS_SLOTS) return;
    CsCamera *k = &g_cs[c->slot];
    memset(k, 0, sizeof(*k));
    k->used = 1;
    k->type = c->type_raw + 1;
    k->flags = mode_flags(k->type);
    for (int i = 0; i < 3; i++) { k->goal[i] = c->target[i]; k->fixed_pt[i] = c->vec_c[i]; }
    /* FUN_8c033244(-f4, -f5, -f3, slot) -> +0x154..0x15c */
    k->goal_rot[0] = -c->vec_b[1]; k->goal_rot[1] = -c->vec_b[2]; k->goal_rot[2] = -c->vec_b[0];
    memcpy(k->rot, k->goal_rot, sizeof(k->rot));
    memcpy(k->rot_snap, k->goal_rot, sizeof(k->rot_snap));   /* +0x160 <- +0x90 */
    /* f11..f18, f23, f24 and f29 are INTEGERS on disk (the loader does
     * `lds fpul; float` on them, or passes them as r5/r6); agd_loader.c
     * stores every field as a float, so take the bit patterns back */
    k->lock_pitch = as_int(c->f11) != 0;
    k->lock_yaw   = as_int(c->f12) != 0;
    k->scale[0] = (float)as_int(c->f14) / 100.0f;             /* +0x174 (x = pitch) */
    k->scale[1] = (float)as_int(c->f15) / 100.0f;             /* +0x170 (y = yaw) */
    k->scale[2] = (float)as_int(c->f16) / 100.0f;
    k->attach   = (k->type == 2 || k->type == 4 || k->type == 7 || k->type == 8);
    k->attach_h = (float)as_int(c->f13);
    k->fov_h    = c->f25 > 0.0f ? c->f25 : 80.0f * 3.14159265f / 180.0f;
    memcpy(k->eye, k->goal, sizeof(k->eye));
    memcpy(k->lim, k->goal, sizeof(k->lim));
    if (k->type == 7) {
        memcpy(k->rail_a, c->target, sizeof(k->rail_a));      /* FUN_8c03377c: +0xe0 */
        memcpy(k->rail_b, c->vec_e, sizeof(k->rail_b));       /*               +0xec */
        for (int i = 0; i < 3; i++)                            /* FUN_8c033844: F = A + f22 (B - A), eye = F */
            k->rail_f[i] = k->rail_a[i] + c->f22 * (k->rail_b[i] - k->rail_a[i]);
        memcpy(k->eye, k->rail_f, sizeof(k->eye));
        memcpy(k->lim, k->rail_f, sizeof(k->lim));
        k->rail_range     = (float)as_int(c->f17);            /* +0xd8, times +0x16c per frame */
        k->rail_lift      = (float)as_int(c->f23);            /* +0x104 */
        k->rail_lift_dist = (float)as_int(c->f24);            /* +0x108 */
    }
    if (k->type == 8) {                                       /* FUN_8c033724 */
        memcpy(k->pivot, c->vec_f, sizeof(k->pivot));
        float dx = c->target[0] - c->vec_f[0], dy = c->target[1] - c->vec_f[1], dz = c->target[2] - c->vec_f[2];
        k->pivot_r = sqrtf(dx * dx + dy * dy + dz * dz);      /* FUN_8c011526 in the loader */
        k->pivot_hold_y = as_int(c->f29) != 0;
        k->pivot_y = c->target[1];
    }
}

void camera_script_note_eye(const float eye[3])
{
    memcpy(g_prev_eye, eye, sizeof(g_prev_eye));
    g_prev_eye_valid = 1;
}

int camera_script_active(void)
{
    int slot = camera_slot_get_active();
    return slot >= 0 && slot < CS_SLOTS && g_cs[slot].used;
}

void camera_script_reset(void)
{
    memset(g_cs, 0, sizeof(g_cs));
    g_prev_active = -1;
    g_anchor_valid = 0; g_hero_prev_valid = 0; g_prev_eye_valid = 0;
    g_band[0] = 200.0f; g_band[1] = 350.0f; g_band[2] = 50.0f;
}

void camera_script_forward(const float rot[3], float d[3])
{
    float cp = cosf(rot[0]);
    d[0] = cp * sinf(rot[1]); d[1] = -sinf(rot[0]); d[2] = cp * cosf(rot[1]);
}

/* FUN_8c098b88 */
static void look_at_euler(const float a[3], const float b[3], float out[3])
{
    float dx = b[0] - a[0], dy = a[1] - b[1], dz = b[2] - a[2];
    out[1] = (dz == 0.0f) ? ((dx > 0.0f) ? 1.5707964f : -1.5707964f) : atan2f(dx, dz);
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    out[0] = (len == 0.0f) ? 0.0f : asinf(dy / len);
    out[2] = 0.0f;
}

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

/* FUN_8c0a77c0 per axis: the limiter walks toward the goal at `rate` per
 * frame, the value follows the limiter by `smooth` per frame. */
static void approach(float *cur, float *lim, float goal, float rate, float smooth, float G, int angle)
{
    float k = smooth * G; if (k > 1.0f) k = 1.0f;
    float d = goal - *lim;
    if (angle) d = wrap_pi(d);
    if (d > 0.0f) { *lim += rate * G; if (angle ? wrap_pi(goal - *lim) < 0.0f : *lim > goal) *lim = goal; }
    else if (d < 0.0f) { *lim -= rate * G; if (angle ? wrap_pi(goal - *lim) > 0.0f : *lim < goal) *lim = goal; }
    float e = *lim - *cur;
    if (angle) e = wrap_pi(e);
    *cur += e * k;
    if (angle) *cur = wrap_pi(*cur);
}

/* FUN_8c03679c: the look-at half */
static void look_at(CsCamera *k, const float hero_pos[3])
{
    float P[3];
    if (k->attach) { P[0] = hero_pos[0]; P[1] = hero_pos[1] + k->attach_h; P[2] = hero_pos[2]; }
    else memcpy(P, k->fixed_pt, sizeof(P));
    float ang[3];
    look_at_euler(k->eye, P, ang);
    if (k->scale[1] != 1.0f || k->scale[0] != 1.0f) {
        float d0 = wrap_pi(ang[0] - k->rot_snap[0]) * k->scale[0];
        float d1 = wrap_pi(ang[1] - k->rot_snap[1]) * k->scale[1];
        ang[0] = k->rot_snap[0] + d0;
        ang[1] = k->rot_snap[1] + d1;
    }
    if (!k->lock_pitch) k->goal_rot[0] = ang[0];
    if (!k->lock_yaw)   k->goal_rot[1] = ang[1];
    k->goal_rot[2] = 0.0f;
}

/* FUN_8c097a0c: the projection of P onto the line A->B, in XZ only (y
 * keeps A's); FUN_8c097b7e: the same in 3D, 1 when it lies on the segment */
static void proj_xz(const float a[3], const float b[3], const float p[3], float out[3])
{
    float dx = b[0] - a[0], dz = b[2] - a[2];
    float d2 = dx * dx + dz * dz;
    float t = d2 > 0.0f ? ((p[0] - a[0]) * dx + (p[2] - a[2]) * dz) / d2 : 0.0f;
    out[0] = a[0] + t * dx; out[1] = a[1]; out[2] = a[2] + t * dz;
}
static int proj_3d_inside(const float a[3], const float b[3], const float p[3])
{
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    float t = d2 > 0.0f ? ((p[0] - a[0]) * d[0] + (p[1] - a[1]) * d[1] + (p[2] - a[2]) * d[2]) / d2 : 0.0f;
    return !(t > 1.0f) && !(t < 0.0f);
}
static float dist_xz(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dz = a[2] - b[2];
    return sqrtf(dx * dx + dz * dz);
}
static float dist2_3d(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

/* FUN_8c03647c, the rail: the eye's goal follows the hero's projection
 * onto A->B, `range` behind it toward F, clamped to the rail's ends, its
 * height interpolated along the rail (with the DC's squared ratio) and
 * lifted by f23 when the hero is within f24. */
static void rail_step(CsCamera *k, const float hero_pos[3])
{
    const float *A = k->rail_a, *B = k->rail_b, *F = k->rail_f;
    float range = k->rail_range * k->scale[2];
    float P[3]; proj_xz(A, B, hero_pos, P);
    for (int i = 0; i < 3; i++) P[i] = F[i] + (P[i] - F[i]) * k->scale[2];
    float Q[3];
    if (range > dist_xz(P, F)) memcpy(Q, F, sizeof(Q));
    else {
        float dir[3] = { F[0] - P[0], F[1] - P[1], F[2] - P[2] };
        float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (l > 0.0f) for (int i = 0; i < 3; i++) dir[i] = dir[i] / l * range;
        for (int i = 0; i < 3; i++) Q[i] = P[i] + dir[i];
    }
    if (!proj_3d_inside(A, B, Q)) {
        if (dist2_3d(Q, B) > dist2_3d(Q, A)) memcpy(Q, A, sizeof(Q)); else memcpy(Q, B, sizeof(Q));
    }
    float dh = dist_xz(Q, hero_pos);
    float lift = (k->rail_lift_dist > dh && k->rail_lift_dist != 0.0f)
                 ? (k->rail_lift_dist - dh) * k->rail_lift / k->rail_lift_dist : 0.0f;
    float y = A[1] + lift;
    float L2 = (B[0] - A[0]) * (B[0] - A[0]) + (B[2] - A[2]) * (B[2] - A[2]);
    float l2 = (Q[0] - A[0]) * (Q[0] - A[0]) + (Q[2] - A[2]) * (Q[2] - A[2]);
    if (L2 > 0.0f) y += (B[1] - A[1]) * l2 / L2;
    Q[1] = y;
    memcpy(k->goal, Q, sizeof(k->goal));
}

/* FUN_8c03390c, the pivot: the eye on the ray from the pivot through the
 * hero (+ attach height), R from the pivot; the height held when f29 says so. */
static void pivot_step(CsCamera *k, const float hero_pos[3])
{
    float h[3] = { hero_pos[0], hero_pos[1] + k->attach_h, hero_pos[2] };
    float d[3] = { h[0] - k->pivot[0], h[1] - k->pivot[1], h[2] - k->pivot[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 0.0f) for (int i = 0; i < 3; i++) d[i] = d[i] / l * k->pivot_r;
    for (int i = 0; i < 3; i++) k->goal[i] = k->pivot[i] + d[i];
    if (k->pivot_hold_y) k->goal[1] = k->pivot_y;
}

void camera_script_blend(int slot, float a, float b, float c, float d)
{
    (void)slot;
    g_blend[0] = a; g_blend[1] = b; g_blend[2] = c; g_blend[3] = d;
    g_blend_pending = 1;
}

/* FUN_8c032a72's tail -- or, with API[144]'s arguments pending,
 * FUN_8c032cbc: the eye and rotation start where the previous camera
 * left them (unless b / d are 1.0), and the limiter's rate becomes
 * a * |lim - goal|, the smoothing b; c / d the same for the rotation. */
static void activate(CsCamera *k, const float hero_pos[3])
{
    if (k->flags & 0x20) rail_step(k, hero_pos);   /* the handler runs once on activation too */
    if (k->flags & 0x40) pivot_step(k, hero_pos);
    if (k->flags & 0x400) band_step(k, hero_pos);
    int glide = g_blend_pending;
    g_blend_pending = 0;
    if (!(k->flags & 0x4)) {
        if (glide && g_blend[1] != 1.0f && g_prev_eye_valid) {
            memcpy(k->eye, g_prev_eye, sizeof(k->eye)); memcpy(k->lim, g_prev_eye, sizeof(k->lim));
        } else {
            memcpy(k->eye, k->goal, sizeof(k->eye)); memcpy(k->lim, k->goal, sizeof(k->lim));
        }
    }
    if (k->flags & 0x1) look_at(k, hero_pos);
    if (!(glide && g_blend[3] != 1.0f && (k->flags & 0x4) == 0 && g_prev_eye_valid)) {
        memcpy(k->rot, k->goal_rot, sizeof(k->rot));
        memcpy(k->lim_rot, k->goal_rot, sizeof(k->lim_rot));
    }
    if (glide) {
        float d[3] = { k->goal[0] - k->lim[0], k->goal[1] - k->lim[1], k->goal[2] - k->lim[2] };
        g_rate_pos   = g_blend[0] * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        g_smooth_pos = g_blend[1];
        g_rate_rot   = g_blend[2];
        g_smooth_rot = g_blend[3];
    } else {
        g_rate_pos = CS_RATE; g_smooth_pos = CS_SMOOTH; g_rate_rot = CS_ROT_RATE; g_smooth_rot = CS_SMOOTH;
    }
}

static int band_enabled(void)
{
    static int v = -1;
    /* opt-in until the handler's own four _cam queries are read: HH_CAM8=1 */
    if (v < 0) { const char *e = getenv("HH_CAM8"); v = (e && e[0] == '1') ? 1 : 0; }
    return v;
}

int camera_script_frame(float dt, const float hero_pos[3],
                        float out_eye[3], float out_rot[3], float *out_fov_h)
{
    /* slot 8 is the engine's own; give it a record once so the common
     * frame below can drive it (type 13, flags 0x401) */
    if (band_enabled() && !g_cs[8].used) {
        CsCamera *k = &g_cs[8];
        memset(k, 0, sizeof(*k));
        k->used = 1; k->type = 13; k->flags = 0x401;
        k->scale[0] = k->scale[1] = k->scale[2] = 1.0f;
        k->attach = 1; k->attach_h = 70.0f;
        k->fov_h = 80.0f * 3.14159265f / 180.0f;
    }
    /* HH_CAMSCRIPT_FORCE="<frame>:<slot>" -- select a CAMS slot from the
     * outside, for a look at a camera no zone of the test run reaches */
    {
        static const char *e = NULL; static int parsed = 0, fr = 0, done = 0;
        if (!parsed) { parsed = 1; e = getenv("HH_CAMSCRIPT_FORCE"); }
        fr++;
        int f, sl;
        if (e && !done && sscanf(e, "%d:%d", &f, &sl) == 2 && fr >= f) {
            done = 1;
            camera_slot_set_active(sl);
            fprintf(stderr, "[camscript] test: slot %d selected at frame %d\n", sl, fr);
        }
    }
    int slot = camera_slot_get_active();
    if (slot < 0 || slot >= CS_SLOTS || !g_cs[slot].used) { g_prev_active = slot; return 0; }
    CsCamera *k = &g_cs[slot];
    float G = dt * 30.0f;                        /* DAT_8c147b44: frames of the 30-Hz clock */
    if (slot != g_prev_active) {
        activate(k, hero_pos);
        g_prev_active = slot;
        fprintf(stderr, "[camscript] slot %d (type %d, flags 0x%03x) active: eye (%.0f, %.0f, %.0f) rot (%.2f, %.2f) fov %.0f deg%s\n",
                slot, k->type, k->flags, k->eye[0], k->eye[1], k->eye[2], k->rot[0], k->rot[1],
                k->fov_h * 180.0f / 3.14159265f, k->attach ? ", looking at the hero" : "");
    }
    if (k->flags & 0x20) rail_step(k, hero_pos);
    if (k->flags & 0x40) pivot_step(k, hero_pos);
    if (k->flags & 0x400) band_step(k, hero_pos);
    if (!(k->flags & 0x4))
        for (int i = 0; i < 3; i++) approach(&k->eye[i], &k->lim[i], k->goal[i], g_rate_pos, g_smooth_pos, G, 0);
    if (k->flags & 0x1) look_at(k, hero_pos);
    if (!(k->flags & 0x4))
        for (int i = 0; i < 3; i++) approach(&k->rot[i], &k->lim_rot[i], k->goal_rot[i], g_rate_rot, g_smooth_rot, G, 1);
    if (!(k->flags & 0x80) && !(k->flags & 0x800)) {
        float a[3] = { hero_pos[0], hero_pos[1] + CS_HERO_Y, hero_pos[2] };
        ActHit hit;
        /* PORT DEVIATION, stated: a hit within the first 2 % of the
         * segment is the hero standing against the polygon (the bike
         * hugging the gate wall gave t = 0.01), not an occluder between
         * him and the eye; the DC's FUN_8c0470da (mode 1) is not read
         * closely enough to know how it treats that case. */
        if (asb_camera_query_segment(a, k->eye, &hit) && hit.t > 0.05f) {
            static int said = 0;
            if (said < 6) { said++;
                fprintf(stderr, "[camscript] slot %d: the _cam layer between hero (%.0f, %.0f, %.0f) and the eye (%.0f, %.0f, %.0f): hit t %.2f at (%.0f, %.0f, %.0f), poly %d\n",
                        slot, a[0], a[1], a[2], k->eye[0], k->eye[1], k->eye[2], hit.t, hit.point[0], hit.point[1], hit.point[2], hit.poly_index); }
            memcpy(k->goal, hit.point, sizeof(k->goal));
            memcpy(k->lim,  hit.point, sizeof(k->lim));
            memcpy(k->eye,  hit.point, sizeof(k->eye));
        }
    }
    memcpy(out_eye, k->eye, sizeof(float) * 3);
    memcpy(out_rot, k->rot, sizeof(float) * 3);
    camera_script_note_eye(k->eye);
    *out_fov_h = k->fov_h;
    static int trace = -1, n = 0;
    if (trace < 0) trace = getenv("HH_CAMSCRIPT_TRACE") ? 1 : 0;
    if (trace && (++n % 60) == 0)
        fprintf(stderr, "[camscript] slot %d eye (%.0f, %.0f, %.0f) rot (%.2f, %.2f) goal_rot (%.2f, %.2f) lim_rot (%.2f, %.2f) hero (%.0f, %.0f, %.0f) locks %d/%d scale %.2f/%.2f\n",
                slot, k->eye[0], k->eye[1], k->eye[2], k->rot[0], k->rot[1], k->goal_rot[0], k->goal_rot[1], k->lim_rot[0], k->lim_rot[1],
                hero_pos[0], hero_pos[1], hero_pos[2], k->lock_pitch, k->lock_yaw, k->scale[0], k->scale[1]);
    return 1;
}
