#ifndef HH_HERO_GAIT_H
#define HH_HERO_GAIT_H
/* hero_gait.h -- (1849) how fast Jack walks and runs, and the mix of both.
 *
 * ROM (hero tick FUN_8c103172 0x8c104c40..0x8c104f46, pose FUN_8c10c266)
 * ---
 * x = ctx+0x224, the stick's size / 0.95.  Two values follow it, per 30-Hz tick:
 *   ctx+0xe4 (walk): towards min(1, 2x) -- with the gun up (ctx+0xfc != 0)
 *     towards x --, + 0.3 going up, 0.3 of the rest going down;
 *   ctx+0xec (run): towards 2 (x - 0.5) once ctx+0xe4 is 1, not crouched, not
 *     aiming; + 0.3 up, 0.3 of the rest down, - 0.3 when no longer allowed;
 *     while it is not 0 ctx+0xe4 stays 1.
 * So half the stick is the full walk and the run grows out of it smoothly; let
 * go at a run he takes about ten ticks to stop.
 *
 * The clips do not play at 30 frames a second.  One phase ctx+0x2c drives them:
 * WALK, the strafes and the wall and crouch walks at 170 / ((fps>>1) * 120) a
 * tick (0x8c10c33c), RUN at 190 / (...) (0x8c10d44e) = 1.417 and 1.583 cycles a
 * second.  FUN_8c07ec14 scales the root motion by rate * frames, and the layers
 * blend pose and rate by STAND -> WALK ctx+0xe4, -> RUN ctx+0xec, the way by the
 * weight times mixed rate / faster rate (1851).
 * WALK is 159.9 long, RUN 358.5: 226 and 567 units a second, not 120 and 538.
 * Measured in the original (1065): the phase step peaks at 0.05278 = 190/3600.
 *
 * PORT: RUN is the playing clip as soon as a run can start, with WALK laid over
 * it by 1 - ctx+0xec at the same phase; STAND over both by 1 - ctx+0xe4.
 * HH_HERO_GAIT_OLD=1 = alt, HH_HERO_GAIT_TRACE=1 = trace. */
struct GameObject;

int   hero_gait_on(void);
void  hero_gait_reset(void);
/* x = 0..1, aim = ctx+0xfc, g = 30-Hz ticks */
void  hero_gait_tick(float x, float aim, int crouched, float g);
void  hero_gait_back(int on);                  /* (2049) before the tick: the stick value is negative (X held) */
int   hero_gait_sign(void);                    /* (2049) -1 while ctx+0xe4 < 0 */
float hero_gait_walk(void);                    /* |ctx+0xe4| */
float hero_gait_run(void);                     /* ctx+0xec */
int   hero_gait_wants_run_clip(void);          /* RUN carries the pose */
/* units a second for the walk clip of these lengths (one cycle) */
float hero_gait_speed(float walk_len, float run_len);
float hero_gait_cycles(void);                  /* cycles a second of the mix */
void  hero_gait_set_clips(int walk, int stand);/* clip indices for the layers, -1 = none */
/* object.c: every bone, before the other layers; and the hip height */
void  hero_gait_bone(const struct GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw);
float hero_gait_hip(const struct GameObject *obj, float h);

/* (1850) ONE PHASE, AND WHERE EACH CLIP SITS ON IT.  FUN_8c07ec14 samples a gait
 * clip of N frames at  phase + sync / (N - 1),  backwards at 1.5 - phase +
 * sync / (N - 1).  The sync numbers of FUN_8c10c266: RUN 0, WALK 32, the
 * strafes 8, CROUCH_WALK 31, the wall strafes 28, stairs up 32 and down 35.
 * Checked on the clips themselves: the legs of WALK and RUN agree best at an
 * offset of 0.9 (32/39 = 0.82), strafe and walk at 0.45 (0.44). */
float hero_gait_clip_offset(const char *clip, int frames);
float hero_gait_phase(const struct GameObject *o);              /* ctx+0x2c of the playing clip */
float hero_gait_frac(const char *clip, int frames, float phase, int reverse);   /* 0..1 of the clip */
float hero_gait_last_phase(void);                               /* as of the last hero_gait_note() */
void  hero_gait_note(const struct GameObject *o);

/* (1850) WALKING ANY WAY WITH THE GUN UP (0x8c10c8e8..0x8c10d342).  a = the way's
 * angle to the facing, > 0 right.  Under 45 / over 135 degrees the ground is
 * WALK (backwards behind), between STRAFE_RIGHT (backwards to the left); over
 * it lies the diagonal clip by fold(|a|) * 4 / pi -- all of it at 45 and 135.
 * Right-back and left-forward have two versions, ctx+0xf0 between them, which
 * changes only in the first 0.3 of a step (0x8c104f4c..0x8c1051b0).
 * clips: WALK, STRAFE_RIGHT, _RIGHT_FORWARD, _RIGHT_BACKWARD, _LEFT_FORWARD.
 * Returns the weight of the diagonal clip.  HH_STRAFE_MIX=0 = alt (sectors). */
float hero_gait_strafe(int on, float a, const int clips[5], const struct GameObject *o, float g);
int   hero_gait_strafe_ground(void);           /* 0 WALK, 1 STRAFE_RIGHT */
int   hero_gait_strafe_diag(void);             /* 2..4, the clip that leads */

/* (1852) THE STAIRS ARE A LAYER over whatever he does (0x8c10d454..0x8c10d9d8):
 * weight = |ctx+0xd8| * ctx+0xdc * fwd * (1 - 0.5 * ctx+0xec), fwd = ctx+0xe4 *
 * (0.7 + 0.3 * (1 - |side|)) ahead, 0.7 * |ctx+0xe4| backwards (then the _AIR
 * clip, reversed), 0 between 45 and 135 degrees and crouched; its rate is
 * 145 -> 190 / 120 by ctx+0xec.  The hip track of the forward clips carries the
 * climb of 42 a cycle, which is taken out (-42 up, +42 down).  The port played
 * the stair clip alone.  clip -1 = level.  HH_STAIRS_LAYER=0 = alt. */
int   hero_gait_stairs_on(void);
void  hero_gait_stairs(int clip, float len, float slope, int up, int crouched);
#define HERO_GAIT_WALK_CPS (170.0f / 120.0f)
#define HERO_GAIT_RUN_CPS  (190.0f / 120.0f)
#endif
