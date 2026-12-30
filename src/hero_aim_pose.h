/* hero_aim_pose.h -- (794) the hero's weapon layer: the gun comes up.
 *
 * Ground truth, read off the raw disassembly (Ghidra's FPU reading of
 * both functions is unusable):
 *
 * THE WEIGHT ctx+0x104, stepped in FUN_8c10ee2c (0x8c10f4cc..0x8c10f6d2)
 * through the spring FUN_8c0fef54(&v, &m, T, S, R):
 *     m moves toward T by S*G per frame (clamped at T),
 *     v += (m - v) * clamp(R*G, 0, 1)            (G = 0x8c147b44, 1.0)
 * with the target
 *     T = 1, S 0.4, R 0.6   while a target is LOCKED (ctx+0x290) and no
 *                           shot is pending, or while the hold timer
 *                           ctx+0x10c runs (a shot sets it to fps frames at
 *                           1/(fps>>1) s each = TWO seconds, 0x8c10f75c, (981)), or a shot is pending;
 *     T = 0, S 0.2, R 0.2   otherwise, and always for weapons 7/8/9.
 * A shot only LEAVES the barrel once v > 0.99 and the aim factor ctx+0xfc
 * > 0.9 (0x8c10f77e / 0x8c10f78e) -- the gun has to be up first.
 *
 * THE AIM HEIGHT ctx+0x220 = -1.637 * ctx+0x23c (the pitch to the lock,
 * 1.637 = 1/35 deg) while locked, else x0.7 per frame (0x8c10f690).
 *
 * THE LAYER, FUN_8c10fc30 (0x8c1101e2..0x8c1103b0), only with ctx+0xfc
 * != 0 and v >= 0.01 (0x8c1102b0): on a pose stack (FUN_8c07f370/f258/
 * f384/f286, mixed by FUN_8c07e924 -> FUN_8c08ef88) with the bone range
 * 0..14 INCLUSIVE (root, pelvis, spine, head, both arms -- 15..22 are the
 * legs) it samples FIRE_MID at frame ctx+0x118, slerps FIRE_HIGH (ctx+0x220
 * < 0) or FIRE_LOW (>= 0) in by |ctx+0x220|, and slerps that over the
 * locomotion pose with weight v.  The weapon row is weapon_table.h's.
 *
 * Not built, named: the root translation lerp of FUN_8c07e924.  (The
 * RELOAD layer came in (797), WIGGLE in (1119).)
 * HH_AIM_POSE=0 switches the layer off; HH_AIM_POSE_TRACE=1 prints it. */
#ifndef HERO_AIM_POSE_H
#define HERO_AIM_POSE_H

struct GameObject;

/* Once a frame, after hero_target_tick: aim = ctx+0xfc, g = 30-Hz frames. */
void  hero_aim_pose_tick(const struct GameObject *hero, float aim, float g);
/* A shot was fired: the fire frame (ctx+0x118) runs from 0 and the gun
 * stays up for two seconds (ctx+0x10c, fps ticks at 1/(fps>>1) s -- (981)). */
void  hero_aim_pose_fire(void);
/* ctx+0x104 > 0.99 -- the DC's gate for a shot (with aim > 0.9). */
int   hero_aim_pose_up(void);
int   hero_aim_pose_can_fire(void);   /* (1415) Feuerclip durch + Sperre ctx+0x11c */
float hero_aim_pose_weight(void);
int   hero_aim_pose_close_enemy(void);  /* (1831) ctx+0x29c: enemy index within 90 ahead, -1 */
int   hero_aim_pose_gun_down(void);     /* ctx+0x108 == 0 */
int   hero_aim_pose_gun_wall(void);     /* (1823) the gun is against a wall */
float hero_aim_pose_body_weight(void);  /* ctx+0x188 */
int   hero_action_slot_taken(void);     /* (1878) ctx+0x188 != 0 for a new roll or crouch */
int   hero_aim_pose_body_clear(void);   /* (1827) none runs, not even fading */
int   hero_aim_pose_body_busy(void);    /* (1823) a full-body action runs */
void  hero_aim_pose_reset(void);
/* ctx+0x128, a shot asked for and not yet out: pulls the gun up too */
void  hero_aim_pose_set_pending(int pending);
int   hero_aim_pose_enabled(void);
int   hero_aim_pose_pending(void);           /* ctx+0x128 */

/* object.c, per bone of an animated object: overrides slots 0..14 of the
 * player with the weapon layer.  q = x, y, z, w. */
void  hero_aim_pose_bone(const struct GameObject *obj, int slot,
                         float *qx, float *qy, float *qz, float *qw);

/* (1101) an enemy's reload layer over bone slots 0..14: `clip` sampled at
 * `frame` (30-Hz frames), faded by FUN_8c10fc30's rule over `len` frames.
 * Returns 1 when it changed the quaternion. */
int   pose_reload_layer(const struct GameObject *obj, int slot, const char *clip, float frame, int len,
                        float *qx, float *qy, float *qz, float *qw);

/* (1102) an enemy's aim layer over slots 0..14: `mid` at `frame` (30-Hz
 * frames), mixed by h (0..1) with `other`, weight w. */
int   pose_aim_layer(const struct GameObject *obj, int slot, const char *mid, const char *other, float h,
                     float frame, float w, float *qx, float *qy, float *qz, float *qw);
/* (2025) the same for every slot, not only 0..14 */
int   pose_aim_layer_any(const struct GameObject *obj, int slot, const char *mid, const char *other, float h,
                     float frame, float w, float *qx, float *qy, float *qz, float *qw);

/* (1121) the weapon layer's end, FUN_8c08ef88 + the slot-2 product: slots
 * 0/1 keep `base` (store into cache), slot 2 gets the layer's 0..2 chain
 * orientation, slots 3.. slerp(base, layer, w1 * w2).  Call in slot order
 * 0, 1, 2, ... with one cache per object. */
int   pose_split_on(void);
void  pose_split_upper(int slot, const float base[4], const float layer[4], float w1, float w2,
                       float cache[4][4], float out[4]);

/* (1126) `clip` at time t seconds (interpolated) for slot `slot` */
int   pose_clip_time(const struct GameObject *obj, int slot, const char *clip, float t, float q[4]);

/* (1122) frame `frame` of `clip` for slot `slot` (FUN_8c07eb2c, no fraction) */
int   pose_clip_frame(const struct GameObject *obj, int slot, const char *clip, int frame, float q[4]);

/* (1119) out = slerp(a, b, t), t clamped to [0,1] */
void  pose_slerp(float out[4], const float a[4], const float b[4], float t);

/* (1119) an enemy's WIGGLE pose (the gun held ready, swinging with the
 * steps) for slot 0..14: phase c = gait phase + 0.25, walk = ai+0x9c,
 * run = ai+0xa4.  Returns 1 with q filled. */
int   pose_wiggle(const struct GameObject *obj, int slot, const char *clip, float c, float walk, float run,
                  float w, float q[4]);

/* (1704) |ctx+0xe8| and ctx+0xe4, 0..1: the sideways and forward weights
 * from the running clip */
float hero_aim_pose_side(void);
float hero_aim_pose_forward(void);
float hero_aim_pose_run(void);      /* ctx+0xec */

#endif
