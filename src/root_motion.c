/* root_motion.c -- see root_motion.h. */
#include "root_motion.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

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

void root_motion_frame_delta(const AoaClip *c, int f, float d[3])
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
        float d[3]; root_motion_frame_delta(c, f, d);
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

int root_motion_tick(GameObject *o, RootMotionState *st) { return root_motion_step(o, st, 0, RM_X | RM_Y | RM_Z); }

int root_motion_step(GameObject *o, RootMotionState *st, int reverse, int axes)
{
    const AoaClip *c = clip_of(o);
    if (!c) { st->clip = o->anim ? o->anim_clip : -1; st->frame = -1; return 0; }
    int frame = (int)(o->anim_time * (float)c->fps);
    if (frame < 0) frame = 0;
    if (frame >= c->frame_count) frame = c->frame_count - 1;

    int applied = 0;
    float sum[3] = { 0, 0, 0 };
    if (reverse == 2) {
        /* (2054) time runs forward, the picture is count-1-f (anim_reverse) and
         * the root is negated: FUN_8c07eb2c + FUN_8c0a7a48, the right roll. */
        for (int f = st->clip != o->anim_clip ? 0 : st->frame + 1; f <= frame; f++) {
            float d[3]; root_motion_frame_delta(c, c->frame_count - 1 - f, d);
            sum[0] -= d[0]; sum[1] -= d[1]; sum[2] -= d[2]; applied++;
        }
    } else if (reverse) {
        /* Played backwards (crate_push's CRATE_GRAB_* back to the grab
         * pose): the frames left behind are taken away again. */
        if (st->clip == o->anim_clip && frame < st->frame)
            for (int f = st->frame; f > frame; f--) { float d[3]; root_motion_frame_delta(c, f, d); sum[0] -= d[0]; sum[1] -= d[1]; sum[2] -= d[2]; applied++; }
    } else if (st->clip != o->anim_clip) {
        /* A new clip: everything from its frame 0 up to here. */
        for (int f = 0; f <= frame; f++) { float d[3]; root_motion_frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
    } else if (frame > st->frame) {
        for (int f = st->frame + 1; f <= frame; f++) { float d[3]; root_motion_frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
    } else if (frame < st->frame) {
        /* The clip looped: the tail of the old pass, then the new one. */
        for (int f = st->frame + 1; f < c->frame_count; f++) { float d[3]; root_motion_frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
        for (int f = 0; f <= frame; f++) { float d[3]; root_motion_frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; applied++; }
    }
    int was_clip = st->clip;
    st->clip = o->anim_clip;
    st->frame = frame;
    if (applied) {
        static int trace = -1;
        if (trace < 0) { const char *e = getenv("HH_ROOT_TRACE"); trace = (e && e[0] == '1'); }
        if (trace) fprintf(stderr, "[root] t=%.3f '%s' clip %d frames..%d: local (%.2f, %.2f, %.2f) yaw %.2f at (%.0f, %.0f, %.0f)\n",
                           o->anim_time, c->name, o->anim_clip, frame, sum[0], sum[1], sum[2], o->rot[1], o->pos[0], o->pos[1], o->pos[2]);
        if (trace && was_clip != o->anim_clip) {
            fprintf(stderr, "[root]   %s: %d frames, %d slots, z:", c->name, c->frame_count, c->pos_slot_count);
            for (int f = 0; f < c->frame_count && f < 20; f++) fprintf(stderr, " %.2f", c->pos_tracks[2 * c->frame_count + f]);
            fprintf(stderr, "\n");
        }
        if (!(axes & RM_X)) sum[0] = 0.0f;
        if (!(axes & RM_Y)) sum[1] = 0.0f;
        if (!(axes & RM_Z)) sum[2] = 0.0f;
        apply(o, sum);
    }
    return applied;
}
