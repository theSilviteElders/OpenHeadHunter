/* hero_gait.c -- (1849) see hero_gait.h. */
#include "hero_gait.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "aoa_loader.h"
#include "asb_vm.h"
#include "hero_aim_pose.h"
#include "object.h"

static float s_walk, s_run;
static int   s_can_run, s_clip_walk = -1, s_clip_stand = -1;

int hero_gait_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_GAIT_OLD"); on = !(e && e[0] == '1'); }
    return on;
}

void  hero_gait_reset(void) { s_walk = s_run = 0.0f; s_can_run = 0; }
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
    if (x > 1.0f) x = 1.0f;
    s_can_run = free_run && !crouched && x > 0.5f;
    if (s_run > 0.0f) s_walk = 1.0f;
    else              follow(&s_walk, free_run ? (2.0f * x > 1.0f ? 1.0f : 2.0f * x) : x, g);
    if (s_can_run && s_walk >= 1.0f) follow(&s_run, (x - 0.5f) * 2.0f, g);
    else { s_run -= 0.3f * g; if (s_run < 0.01f) s_run = 0.0f; }
}

float hero_gait_speed(float walk_len, float run_len)
{
    float w = HERO_GAIT_WALK_CPS * walk_len * s_walk, r = HERO_GAIT_RUN_CPS * run_len;
    return w + (r - w) * s_run;
}

float hero_gait_cycles(void)
{
    float w = HERO_GAIT_WALK_CPS * s_walk;
    return w + (HERO_GAIT_RUN_CPS - w) * s_run;
}

void hero_gait_set_clips(int walk, int stand) { s_clip_walk = walk; s_clip_stand = stand; }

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
    if (s_run <= 0.0f && s_clip_stand >= 0 && s_clip_stand < o->anim->clip_count) *stand = 1.0f - s_walk;
    float p = o->anim_time * (float)c->fps / (float)c->frame_count;
    *phase = p - floorf(p);
    return *walk > 0.0f || *stand > 0.0f;
}

void hero_gait_bone(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw)
{
    float w, st, p, q[4];
    if (slot < 0 || !layers(obj, &w, &st, &p)) return;
    float cur[4] = { *qx, *qy, *qz, *qw }, out[4];
    if (w > 0.0f) {
        const AoaClip *c = &obj->anim->clips[s_clip_walk];
        if (c->fps > 0 && pose_clip_time(obj, slot, c->name, p * (float)(c->frame_count - 1) / (float)c->fps, q)) {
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

float hero_gait_hip(const GameObject *obj, float h)
{
    float w, st, p;
    if (!layers(obj, &w, &st, &p)) return h;
    if (w > 0.0f && obj->anim->clips[s_clip_walk].height_track) {
        const AoaClip *c = &obj->anim->clips[s_clip_walk];
        int f = (int)(p * (float)c->frame_count);
        if (f >= c->frame_count) f = c->frame_count - 1;
        h += w * (c->height_track[f] - h);
    }
    if (st > 0.0f && obj->anim->clips[s_clip_stand].height_track) h += st * (obj->anim->clips[s_clip_stand].height_track[0] - h);
    return h;
}
