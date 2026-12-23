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
 * blend pose, rate and way alike: STAND -> WALK by ctx+0xe4, -> RUN by ctx+0xec.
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
float hero_gait_walk(void);                    /* ctx+0xe4 */
float hero_gait_run(void);                     /* ctx+0xec */
int   hero_gait_wants_run_clip(void);          /* RUN carries the pose */
/* units a second for the walk clip of these lengths (one cycle) */
float hero_gait_speed(float walk_len, float run_len);
float hero_gait_cycles(void);                  /* cycles a second of the mix */
void  hero_gait_set_clips(int walk, int stand);/* clip indices for the layers, -1 = none */
/* object.c: every bone, before the other layers; and the hip height */
void  hero_gait_bone(const struct GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw);
float hero_gait_hip(const struct GameObject *obj, float h);
#define HERO_GAIT_WALK_CPS (170.0f / 120.0f)
#define HERO_GAIT_RUN_CPS  (190.0f / 120.0f)
#endif
