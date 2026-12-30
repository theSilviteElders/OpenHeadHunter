/* hero_gait.c -- (1849) see hero_gait.h. */
#include "hero_gait.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "aoa_loader.h"
#include "asb_vm.h"
#include "hero_aim_pose.h"
#include "hero_stairs.h"
#include "object.h"

static float s_walk, s_run;
static int   s_back_in, s_neg;               /* (2049) ctx+0x224 < 0 this tick; ctx+0xe4 < 0 */
static int   s_can_run, s_clip_walk = -1, s_clip_stand = -1;

int hero_gait_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_GAIT_OLD"); on = !(e && e[0] == '1'); }
    return on;
}

void  hero_gait_reset(void) { s_walk = s_run = 0.0f; s_can_run = 0; s_neg = 0; }
void  hero_gait_back(int on) { s_back_in = on; }
int   hero_gait_sign(void)  { return s_neg ? -1 : 1; }
float hero_gait_walk(void)  { return s_walk; }
float hero_gait_run(void)   { return s_run; }
int   hero_gait_wants_run_clip(void) { return s_run > 0.0f || s_can_run; }

static void follow(float *v, float t, float g)
{
    float k = 0.3f * g;
    if (*v > t) { *v += (t - *v) * (k > 1.0f ? 1.0f : k); if (t < 0.01f && *v < 0.01f) *v = 0.0f; }
    else        { *v += k; if (*v > t) *v = t; }
}

void hero_gait_tick(float x, float aim, int crouched, float g)
{
    if (g <= 0.0f) return;
    int free_run = aim <= 0.0f;
    /* (2049) X held, stick back: ctx+0x224 is NEGATIVE (0x8c103d56..).  "Twice the
     * stick" asks ctx+0x224 > 0 (0x8c104cbe..0x8c104cca), the run ctx+0x224 > 0.5
     * (0x8c104e04..14): backwards he walks at most, and ctx+0xe4 passes through 0
     * on its way from +1 to -1. */
    int back = s_back_in; s_back_in = 0;
    if (back || s_neg) {
        float v = s_neg ? -s_walk : s_walk, k = 0.3f * g, t;
        if (x > 1.0f) x = 1.0f;
        t = back ? -x : free_run ? (2.0f * x > 1.0f ? 1.0f : 2.0f * x) : x;
        s_can_run = 0;
        if (s_run > 0.0f) v = 1.0f;                                  /* 0x8c104db8 */
        else if (v > t) { v += (t - v) * (k > 1.0f ? 1.0f : k); if (v < 0.01f && fabsf(t) < 0.01f) v = 0.0f; }
        else            { v += k; if (v > t) v = t; }
        s_run -= k; if (s_run < 0.01f) s_run = 0.0f;
        s_neg = v < 0.0f; s_walk = fabsf(v);
        return;
    }
    if (x > 1.0f) x = 1.0f;
    s_can_run = free_run && !crouched && x > 0.5f;
    if (s_run > 0.0f) s_walk = 1.0f;
    else              follow(&s_walk, free_run ? (2.0f * x > 1.0f ? 1.0f : 2.0f * x) : x, g);
    if (s_can_run && s_walk >= 1.0f) follow(&s_run, (x - 0.5f) * 2.0f, g);
    else { s_run -= 0.3f * g; if (s_run < 0.01f) s_run = 0.0f; }
    /* (1855) 0x8c10a61e: a slope takes up to 5 % of the run a tick */
    s_run *= 1.0f - fabsf(hero_stairs_dir()) * hero_stairs_steep() * 0.05f * (g > 1.0f ? 1.0f : g);
}

static int   s_sclip = -1, s_sup, s_srev;    /* (1852) the stair layer */
static float s_sw, s_slen;
static int   s_st_ground;                    /* (1850) the strafe mix */
static float s_st_on, s_st_a;

static float flat_cycles(void)
{
    float w = HERO_GAIT_WALK_CPS * s_walk;
    return w + (HERO_GAIT_RUN_CPS - w) * s_run;
}
static float stair_cps(void) { return (145.0f + 45.0f * s_run) / 120.0f; }

float hero_gait_speed(float walk_len, float run_len)
{
    /* (1851) FUN_8c07e924 lerps pose and phase step by the weight, but the WAY by
     * weight * mixed step / step of the faster layer: STAND -> WALK gives the
     * square of ctx+0xe4.  Measured in the original (1065): step 0.0371 (e4 =
     * 0.785) goes with 4.5 units a tick; 7.55 * 0.785^2 = 4.7. */
    float w = HERO_GAIT_WALK_CPS * walk_len * s_walk * s_walk, r = HERO_GAIT_RUN_CPS * run_len;
    float c = flat_cycles(), v = w + (r - w) * s_run * c / HERO_GAIT_RUN_CPS;
    if (s_sw > 0.0f) {                                         /* (1852) */
        float cs = stair_cps(), vs = cs * s_slen, m = c + (cs - c) * s_sw;
        v = c > cs ? vs + (v - vs) * (1.0f - s_sw) * m / c : v + (vs - v) * s_sw * m / cs;
    }
    return v;
}

float hero_gait_cycles(void)
{
    float c = flat_cycles();
    return c + (stair_cps() - c) * s_sw;
}

int hero_gait_stairs_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_STAIRS_LAYER"); on = !(e && e[0] == '0'); }
    return on && hero_gait_on();
}

void hero_gait_stairs(int clip, float len, float slope, int up, int crouched)
{
    s_sclip = clip; s_slen = len; s_sup = up; s_sw = 0.0f; s_srev = 0;
    if (clip < 0 || crouched) return;
    float f = s_walk, side = 0.0f;
    if (s_st_on > 0.0f) { f = s_walk * cosf(s_st_a); side = fabsf(s_walk * sinf(s_st_a)); if (s_st_ground) f = 0.0f; }
    s_srev = f < 0.0f;
    f = f >= 0.0f ? f * (0.7f + 0.3f * (1.0f - (side < 0.1f ? 0.0f : side))) : -f * 0.7f;
    s_sw = slope * f * (1.0f - 0.5f * s_run);
    if (s_sw > 1.0f) s_sw = 1.0f;
    if (getenv("HH_HERO_GAIT_TRACE") && s_sw > 0.0f) {
        static int n = 0;
        if ((n++ % 15) == 0) fprintf(stderr, "[gait] Treppe %s%s: Gewicht %.2f (Gefaelle %.2f, Rennen %.2f)\n", up ? "auf" : "ab", s_srev ? " rueckwaerts" : "", s_sw, slope, s_run);
    }
}

void hero_gait_set_clips(int walk, int stand) { s_clip_walk = walk; s_clip_stand = stand; }

float hero_gait_clip_offset(const char *n, int frames)
{
    int k = 0;
    if (!n || frames < 2) return 0.0f;
    if (strncasecmp(n, "WALK_STAIRS_DOWN", 16) == 0) k = 35;
    else if (strncasecmp(n, "WALK", 4) == 0) k = 32;
    else if (strncasecmp(n, "CROUCH_WALK", 11) == 0) k = 31;
    else if (strncasecmp(n, "CROUCH_STAND_ROTATE", 19) == 0) k = 13;       /* (1864) 0x8c10c840 */
    else if (strncasecmp(n, "STRAFE", 6) == 0) k = strstr(n, "WALL") ? 28 : 8;
    return (float)k / (float)(frames - 1);
}

float hero_gait_frac(const char *clip, int frames, float phase, int reverse)
{
    float x = (reverse ? 1.5f - phase : phase) + hero_gait_clip_offset(clip, frames);
    return x - floorf(x);
}

float hero_gait_phase(const GameObject *o)
{
    if (!o || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0.0f;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    if (c->frame_count < 2 || c->fps <= 0) return 0.0f;
    float x = o->anim_time * (float)c->fps / (float)c->frame_count, k = hero_gait_clip_offset(c->name, c->frame_count);
    float p = o->anim_reverse ? 1.5f + k - x : x - k;
    return p - floorf(p);
}

static float s_last_phase;
float hero_gait_last_phase(void) { return s_last_phase; }
void  hero_gait_note(const GameObject *o) { s_last_phase = hero_gait_phase(o); }

static int   s_st_clip[5] = { -1, -1, -1, -1, -1 }, s_st_diag, s_st_grev, s_st_drev, s_st_side;
static float s_st_w, s_f0, s_f_prev;
static int   s_f4;
int hero_gait_strafe_ground(void) { return s_st_ground; }
int hero_gait_strafe_diag(void)   { return s_st_diag; }

float hero_gait_strafe(int on, float a, const int clips[5], const GameObject *o, float g)
{
    static int mix = -1;
    if (mix < 0) { const char *e = getenv("HH_STRAFE_MIX"); mix = !(e && e[0] == '0'); }
    if (!mix || !hero_gait_on()) on = 0;
    if (!on) { s_st_on -= 0.2f * g; if (s_st_on < 0.0f) s_st_on = 0.0f; return 0.0f; }
    s_st_on += 0.2f * g; if (s_st_on > 1.0f) s_st_on = 1.0f;
    for (int i = 0; i < 5; i++) s_st_clip[i] = clips[i];
    s_st_a = a;
    float aa = fabsf(a), q = 0.78539816f, f;
    s_st_ground = aa > q && aa < 3.0f * q;
    s_st_grev = s_st_ground ? a < 0.0f : aa >= 3.0f * q;
    f = aa > 2.0f * q ? aa - 2.0f * q : aa;
    if (f > q) f = 2.0f * q - f;
    s_st_w = f / q;
    s_st_side = a >= 0.0f ? (aa <= 2.0f * q ? 0 : 1) : (aa <= 2.0f * q ? 2 : 3);
    s_st_diag = s_st_side == 1 ? 3 : s_st_side == 2 ? 4 : 2;
    s_st_drev = s_st_side == 3;
    float p = hero_gait_phase(o), d = a * 57.29578f;            /* ctx+0xf0 */
    if (s_st_side == 0)      { s_f4 = 0; s_f0 = 0.0f; }
    else if (s_st_side == 3) { s_f4 = 1; s_f0 = 1.0f; }
    else {
        float x = p - (s_st_side == 2 ? 0.8f : 0.3f), y = s_f_prev - (s_st_side == 2 ? 0.8f : 0.3f);
        x -= floorf(x); y -= floorf(y);
        if (y >= 0.3f && x < 0.3f) s_f4 = !(d > -45.0f && d < 135.0f);
        if (x < 0.3f) {
            float v = x / 0.3f;
            if (s_f4) { if (s_f0 != 1.0f) s_f0 = v; }
            else if (s_f0 != 0.0f) s_f0 = 1.0f - v;
        } else s_f0 = s_f4 ? 1.0f : 0.0f;
    }
    s_f_prev = p;
    if (getenv("HH_HERO_GAIT_TRACE")) {
        static int n = 0;
        if ((n++ % 10) == 0) fprintf(stderr, "[gait] Winkel %.0f: Grund %s%s, Diagonale %d%s zu %.2f, f0 %.2f, Phase %.2f\n", d,
                                     s_st_ground ? "STRAFE_RIGHT" : "WALK", s_st_grev ? " rueckwaerts" : "", s_st_diag,
                                     s_st_drev ? " rueckwaerts" : "", s_st_w, s_f0, p);
    }
    return s_st_w;
}

static int gait_plays(const GameObject *o)
{
    if (o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0;
    const char *n = o->anim->clips[o->anim_clip].name;
    return strncasecmp(n, "RUN", 3) == 0 || strncasecmp(n, "WALK", 4) == 0 || (strncasecmp(n, "STRAFE", 6) == 0 && !strstr(n, "WALL"));
}

static int gait_sample(const GameObject *o, int slot, int ci, float p, int rev, float q[4])
{
    if (ci < 0 || ci >= o->anim->clip_count) return 0;
    const AoaClip *c = &o->anim->clips[ci];
    if (c->fps <= 0 || c->frame_count < 2) return 0;
    return pose_clip_time(o, slot, c->name, hero_gait_frac(c->name, c->frame_count, p, rev) * (float)c->frame_count / (float)c->fps, q);
}

/* the pose of the strafe mix; 0 = a clip is missing */
static int strafe_pose(const GameObject *o, int slot, float p, float out[4])
{
    float a[4], b[4], c[4];
    if (!gait_sample(o, slot, s_st_clip[s_st_ground], p, s_st_grev, a) ||
        !gait_sample(o, slot, s_st_clip[s_st_diag], p, s_st_drev, b)) return 0;
    if ((s_st_side == 1 || s_st_side == 2) && s_f0 > 0.0f &&
        gait_sample(o, slot, s_st_clip[s_st_side == 1 ? 4 : 3], p, 1, c)) {
        float t[4]; pose_slerp(t, b, c, s_f0); memcpy(b, t, sizeof b);
    }
    pose_slerp(out, a, b, s_st_w);
    return 1;
}

/* the layers' weights for the clip that plays; 0 = no gait mix here */
static int layers(const GameObject *o, float *walk, float *stand, float *phase)
{
    *walk = *stand = 0.0f;
    if (!hero_gait_on() || !o || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0;
    int ps = asb_get_player_slot();
    if (ps < 0 || objman_get(objman_get_global(), ps) != o) return 0;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    int run = strncasecmp(c->name, "RUN", 3) == 0;
    if ((!run && o->anim_clip != s_clip_walk) || c->frame_count < 2 || c->fps <= 0) return 0;
    if (run && s_clip_walk >= 0 && s_clip_walk < o->anim->clip_count) *walk = 1.0f - s_run;
    if (s_st_on <= 0.0f && s_run <= 0.0f && s_clip_stand >= 0 && s_clip_stand < o->anim->clip_count) *stand = 1.0f - s_walk;
    *phase = hero_gait_phase(o);
    return *walk > 0.0f || *stand > 0.0f;
}

static void flat_bone(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw)
{
    float w, st, p, q[4];
    if (slot >= 0 && s_st_on > 0.0f && hero_gait_on() && obj && obj->anim &&
        asb_get_player_slot() >= 0 && objman_get(objman_get_global(), asb_get_player_slot()) == obj) {
        float m[4];
        if (strafe_pose(obj, slot, hero_gait_phase(obj), m)) {      /* (1850) */
            float c0[4] = { *qx, *qy, *qz, *qw }, o2[4], s0[4];
            if (s_walk < 1.0f && s_clip_stand >= 0 && pose_clip_time(obj, slot, obj->anim->clips[s_clip_stand].name, 0.0f, s0)) {
                pose_slerp(o2, s0, m, s_walk); memcpy(m, o2, sizeof m);
            }
            pose_slerp(o2, c0, m, s_st_on);
            *qx = o2[0]; *qy = o2[1]; *qz = o2[2]; *qw = o2[3];
            return;
        }
    }
    if (slot < 0 || !layers(obj, &w, &st, &p)) return;
    float cur[4] = { *qx, *qy, *qz, *qw }, out[4];
    if (w > 0.0f) {
        if (gait_sample(obj, slot, s_clip_walk, p, 0, q)) {
            pose_slerp(out, cur, q, w);
            for (int i = 0; i < 4; i++) cur[i] = out[i];
        }
    }
    if (st > 0.0f && pose_clip_time(obj, slot, obj->anim->clips[s_clip_stand].name, 0.0f, q)) {
        pose_slerp(out, cur, q, st);
        for (int i = 0; i < 4; i++) cur[i] = out[i];
    }
    *qx = cur[0]; *qy = cur[1]; *qz = cur[2]; *qw = cur[3];
}

static int is_hero(const GameObject *o)
{
    int ps = asb_get_player_slot();
    return o && o->anim && ps >= 0 && objman_get(objman_get_global(), ps) == o && gait_plays(o);
}

void hero_gait_bone(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw)
{
    flat_bone(obj, slot, qx, qy, qz, qw);
    float q[4], out[4], cur[4] = { *qx, *qy, *qz, *qw };
    if (slot < 0 || s_sw <= 0.0f || !hero_gait_stairs_on() || !is_hero(obj) ||
        !gait_sample(obj, slot, s_sclip, hero_gait_phase(obj), s_srev, q)) return;
    pose_slerp(out, cur, q, s_sw);
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
}

static float flat_hip(const GameObject *obj, float h);
float hero_gait_hip(const GameObject *obj, float h)
{
    h = flat_hip(obj, h);
    if (s_sw <= 0.0f || !hero_gait_stairs_on() || !is_hero(obj) || s_sclip < 0 || s_sclip >= obj->anim->clip_count) return h;
    const AoaClip *c = &obj->anim->clips[s_sclip];
    if (!c->height_track || c->frame_count < 2) return h;
    int f = (int)(hero_gait_frac(c->name, c->frame_count, hero_gait_phase(obj), s_srev) * (float)c->frame_count);
    if (f >= c->frame_count) f = c->frame_count - 1;
    float hs = c->height_track[f];
    if (!s_srev) hs += (s_sup ? -42.0f : 42.0f) * (float)(f == 0 ? c->frame_count - 1 : f - 1) / (float)(c->frame_count - 1);
    return h + (hs - h) * s_sw;
}

static float flat_hip(const GameObject *obj, float h)
{
    float w, st, p;
    if (!layers(obj, &w, &st, &p)) return h;
    if (w > 0.0f && obj->anim->clips[s_clip_walk].height_track) {
        const AoaClip *c = &obj->anim->clips[s_clip_walk];
        int f = (int)(hero_gait_frac(c->name, c->frame_count, p, 0) * (float)c->frame_count);
        if (f >= c->frame_count) f = c->frame_count - 1;
        h += w * (c->height_track[f] - h);
    }
    if (st > 0.0f && obj->anim->clips[s_clip_stand].height_track) h += st * (obj->anim->clips[s_clip_stand].height_track[0] - h);
    return h;
}
