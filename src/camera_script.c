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
} CsCamera;

static CsCamera g_cs[CS_SLOTS];
static int      g_prev_active = -1;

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

/* FUN_8c032a72's tail */
static void activate(CsCamera *k, const float hero_pos[3])
{
    if (!(k->flags & 0x4)) { memcpy(k->eye, k->goal, sizeof(k->eye)); memcpy(k->lim, k->goal, sizeof(k->lim)); }
    if (k->flags & 0x1) look_at(k, hero_pos);
    memcpy(k->rot, k->goal_rot, sizeof(k->rot));
    memcpy(k->lim_rot, k->goal_rot, sizeof(k->lim_rot));
}

int camera_script_frame(float dt, const float hero_pos[3],
                        float out_eye[3], float out_rot[3], float *out_fov_h)
{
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
    if (!(k->flags & 0x4))
        for (int i = 0; i < 3; i++) approach(&k->eye[i], &k->lim[i], k->goal[i], CS_RATE, CS_SMOOTH, G, 0);
    if (k->flags & 0x1) look_at(k, hero_pos);
    if (!(k->flags & 0x4))
        for (int i = 0; i < 3; i++) approach(&k->rot[i], &k->lim_rot[i], k->goal_rot[i], CS_ROT_RATE, CS_SMOOTH, G, 1);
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
    *out_fov_h = k->fov_h;
    static int trace = -1, n = 0;
    if (trace < 0) trace = getenv("HH_CAMSCRIPT_TRACE") ? 1 : 0;
    if (trace && (++n % 60) == 0)
        fprintf(stderr, "[camscript] slot %d eye (%.0f, %.0f, %.0f) rot (%.2f, %.2f) goal_rot (%.2f, %.2f) lim_rot (%.2f, %.2f) hero (%.0f, %.0f, %.0f) locks %d/%d scale %.2f/%.2f\n",
                slot, k->eye[0], k->eye[1], k->eye[2], k->rot[0], k->rot[1], k->goal_rot[0], k->goal_rot[1], k->lim_rot[0], k->lim_rot[1],
                hero_pos[0], hero_pos[1], hero_pos[2], k->lock_pitch, k->lock_yaw, k->scale[0], k->scale[1]);
    return 1;
}
