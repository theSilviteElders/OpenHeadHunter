#ifndef HH_RAT_POOL_H
#define HH_RAT_POOL_H

/* (777) The sewer rats -- "Rats_Initialize" (FUN_8c0b7080, API[499]),
 * the spawner FUN_8c0b7194 (API[500]), the tick FUN_8c0b7350 (from the
 * main loop FUN_8c04d830, NOT the enemy manager) and the hit FUN_8c0b7be4
 * (API[502], from DSO_RATS.ASB's event-0x1d handler).  All read from the
 * disassembly; the decompile of these is FPU noise.
 *
 * RECORD, 0x48 bytes at _DAT_8c25c210, count DAT_8c151c30:
 *   +0x00 state      0 walk, 1 stand up, 2 shot (flying), 3 dead
 *   +0x04 object
 *   +0x08 pos[3]     read back from the object each tick
 *   +0x14 dir[3]     -(row 2 of the object matrix), normalised = the
 *                    port's obj_forward_from_yaw()
 *   +0x20 yaw        radians
 *   +0x24 steer_mem  compared with 1/2 and cleared, never set: dead code
 *   +0x28 turn       degrees per tick, added to the yaw (FUN_8c0b7ae0)
 *   +0x2c stand      stand-up countdown, 101
 *   +0x30 shot       shot countdown, 21
 *   +0x34 impulse[3] unit, away from the hero, y = 0
 *   +0x40 speed      units per tick, 15 + rand(-3, 3)
 *   +0x44 landed
 *
 * THE TICK, per rat (d2 = squared XZ distance to the hero):
 *   walk   squeak (1 in 30, sound 2); turn; one in 199 ticks and the hero
 *          farther than 200 -> stand up, else step `dir * speed`; read
 *          pos/dir back; steer
 *   stand  count down, at once when the hero is within 200; at 0 walk on
 *          with a new speed and the walk clip
 *   shot   count down; squeak (sound 0); fly `impulse * count/2`, ray-
 *          checked against the world, stopping 10 short of a wall (then
 *          landed); at 0 the collider goes off and the rat is dead
 * STEER (FUN_8c0b7894): the ground 15 ahead (FUN_8c077d9c) more than 10
 *   off the rat's own height (+5) -> turn round; else a wall ray 166 ahead:
 *   nearer than 35 -> face the wall's normal, else turn +/-12 per tick
 *   away from its side (FUN_8c0977c2); no wall -> one in 4 ticks a random
 *   turn in -12..11.  Facing (FUN_8c0b7b38) makes a walking rat stand up.
 * RANDOM: FUN_8c0b6cc4(lo, hi) = lo + r % (hi - lo), hi EXCLUDED -- so
 *   rand(2,3) is always 2 and rand(0,1) always 0: the walk squeak is
 *   always RATSWILD3, the shot squeak RATSWILD1, and the stand-up squeak
 *   (`rand(0,1) != 0`) never happens.
 * SOUNDS: group 0x32 = Misc\RATSWILD1..4 (FUN_8c0741b8), volume 0.5,
 *   300..1000.  The game ticks at 30 Hz; so does this.
 *
 * Divergences, named: the walk clip (SEWER_RAT_WALK.AMA) carries no LOOP
 * flag, and the DC's anim-state player (FUN_8c0ca634) is unread -- here it
 * restarts while the rat walks.  obj+0x50 (a copy of the position the tick
 * makes) has no reader known to this port and is not kept. */

struct GameObject;

void rat_pool_reset(void);
int  rat_pool_revive_all(void);        /* (1778) FUN_8c0b7da4 */
/* API[499]: the capacity. */
void rat_pool_init(int count);
/* API[500], per rat, after the object exists: placed at (x, ground+5, z),
 * facing yaw 0, standing up.  Returns 0 when the pool is full. */
int  rat_pool_add(int obj_slot, float x, float y, float z);
/* API[502] -- the rat whose object is `obj_slot` was hit. */
void rat_pool_shot(int obj_slot, const float hero[3]);
/* Once a frame; steps the 30-Hz tick as often as `dt` asks. */
void rat_pool_tick(float dt, const float hero[3]);

int  rat_pool_count(void);
int  rat_pool_state(int i);            /* -1 out of range */
int  rat_pool_object(int i);
int  rat_pool_shot_total(void);        /* _DAT_8c2388e4 */

#endif
