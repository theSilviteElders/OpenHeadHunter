/* root_motion.h -- the POS2 / HGT_ tracks of a clip, applied (696).
 *
 * What the tracks mean, measured on Jack's clips with the parsed values
 * themselves (tools/blender_import/aoa_reader.py's decoder, the same RLE
 * stream src/aoa_loader.c reads):
 *
 *   POS2 slot 0 = the root's translation PER FRAME, in the character's
 *                 own axes (x right, y up, z with -Z forward):
 *                   RUN         20 frames, sum z -358.5  -> 17.9/frame = 538 u/s
 *                   WALK        40 frames, sum z -159.9  -> 120 u/s
 *                   CRATE_PUSH  80 frames, sum z -109.8  (one cell forward)
 *                   CRATE_PULL  80 frames, sum z +110.0
 *                   CLIMB_OBSTACLE 91 frames, sum y 109.9, z -72.6
 *                   CLIMB_LADDER   61 frames, sum y  71.3
 *                   STAND       all zero
 *   POS2 slot 1 = a constant (0.05, 0, 0) on every clip -- not motion.
 *   HGT_        = the root's height above the feet, absolute: 99 standing,
 *                 CLIMB_OBSTACLE 99 -> 209 (the same 110 the y sum gives).
 *
 * So the sum over the frames a clip advanced is the distance the character
 * covered, and the hero's push, pull and climb are that: the DC moves him
 * with the clip (the crate, by contrast, slides by a rule -- crate_push.h).
 */
#ifndef ROOT_MOTION_H
#define ROOT_MOTION_H

#include "object.h"

/* Per-object bookkeeping: which frame of which clip was applied last. */
typedef struct {
    int clip;          /* -1 = nothing applied yet */
    int frame;         /* last frame whose delta was added */
} RootMotionState;

void root_motion_reset(RootMotionState *st);
/* (1007) one frame's POS2 slot-0 delta, in the character's own axes */
void root_motion_frame_delta(const AoaClip *c, int f, float d[3]);

/* Add the deltas of the frames `obj` advanced since the last call to its
 * position (rotated by rot[1], forward = -Z).  A clip change starts from
 * frame 0 again; a loop wraps.  Returns the number of frames applied. */
int  root_motion_tick(GameObject *obj, RootMotionState *st);
/* The same with the clip running backwards (reverse = 1): the deltas of
 * the frames passed are subtracted -- and with `axes` (RM_X | RM_Y | RM_Z)
 * choosing what to apply.  The track is the ROOT BONE's displacement, hips
 * included: CRATE_GRAB_PUSH lowers the hips 31 (its HGT_ goes 95 -> 64)
 * and leans them 27 sideways; a push wants the forward component only, a
 * climb forward and up.  root_motion_tick() applies all three. */
#define RM_X 1
#define RM_Y 2
#define RM_Z 4
int  root_motion_step(GameObject *obj, RootMotionState *st, int reverse, int axes);

/* The clip's total travel (sum of every frame), local axes. */
int  root_motion_clip_total(const AoaClip *c, float out[3]);

#endif /* ROOT_MOTION_H */
