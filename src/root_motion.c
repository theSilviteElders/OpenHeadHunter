/* root_motion.c -- see root_motion.h. */
#include "root_motion.h"

#include <math.h>
#include <stddef.h>

void root_motion_reset(RootMotionState *st)
{
    st->clip = -1;
    st->frame = -1;
}

static const AoaClip *clip_of(const GameObject *o)
{
    if (!o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return NULL;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    if (c->pos_slot_count < 1 || !c->pos_tracks || c->frame_count <= 0) return NULL;
    return c;
}

static void frame_delta(const AoaClip *c, int f, float d[3])
{
    /* pos_tracks[(slot*3 + channel) * frame_count + frame], slot 0 */
    d[0] = c->pos_tracks[0 * c->frame_count + f];
    d[1] = c->pos_tracks[1 * c->frame_count + f];
    d[2] = c->pos_tracks[2 * c->frame_count + f];
}

int root_motion_clip_total(const AoaClip *c, float out[3])
{
    out[0] = out[1] = out[2] = 0.0f;
    if (!c || c->pos_slot_count < 1 || !c->pos_tracks) return 0;
    for (int f = 0; f < c->frame_count; f++) {
        float d[3]; frame_delta(c, f, d);
        out[0] += d[0]; out[1] += d[1]; out[2] += d[2];
    }
    return c->frame_count;
}

static void apply(GameObject *o, const float local[3])
{
    /* Local +Z -> world (sin yaw, cos yaw), so forward (-Z) is
     * obj_forward_from_yaw()'s (-sin, -cos); local +X -> (cos, -sin). */
    float s = sinf(o->rot[1]), c = cosf(o->rot[1]);
    o->pos[0] += local[0] * c + local[2] * s;
    o->pos[1] += local[1];
    o->pos[2] += -local[0] * s + local[2] * c;
}

int root_motion_tick(GameObject *o, RootMotionState *st) { return root_motion_step(o, st, 0); }

int root_motion_step(GameObject *o, RootMotionState *st, int reverse)
{
    const AoaClip *c = clip_of(o);
    if (!c) { st->clip = o->anim ? o->anim_clip : -1; st->frame = -1; return 0; }
    int frame = (int)(o->anim_time * (float)c->fps);
    if (frame < 0) frame = 0;
    if (frame >= c->frame_count) frame = c->frame_count - 1;

    int applied = 0;
    float sum[3] = { 0, 0, 0 };
    if (reverse) {
        /* Played backwards (crate_push's CRATE_GRAB_* back to the grab
         * pose): the frames left behind are taken away again. */
        if (st->clip == o->anim_clip && frame < st->frame)
            for (int f = st->frame; f > frame; f--) { float d[3]; frame_delta(c, f, d); sum[0] -= d[0]; sum[1] -= d[1]; sum[2] -= d[2]; applied++; }
    } else if (st->clip != o->anim_clip) {
        /* A new clip: everything from its frame 0 up to here. */
        for (int f = 0; f <= frame; f++) { float d[3]; frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
    } else if (frame > st->frame) {
        for (int f = st->frame + 1; f <= frame; f++) { float d[3]; frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
    } else if (frame < st->frame) {
        /* The clip looped: the tail of the old pass, then the new one. */
        for (int f = st->frame + 1; f < c->frame_count; f++) { float d[3]; frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
        for (int f = 0; f <= frame; f++) { float d[3]; frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
    }
    st->clip = o->anim_clip;
    st->frame = frame;
    if (applied) apply(o, sum);
    return applied;
}
