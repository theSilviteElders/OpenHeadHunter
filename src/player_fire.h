#ifndef HH_PLAYER_FIRE_H
#define HH_PLAYER_FIRE_H

/* The player's shot -- FUN_8c10ee2c -> _DAT_8c2e2e18 -> FUN_8c1000c8 ->
 * FUN_8c0d80c8.
 *
 * Ground truth (project_weapon_use.md, todo.md): the fire input is the A
 * button, edge-triggered by a hold counter (ctx+0x118); it only fires when
 * FUN_8c05b92a resolves a lock-on target at ctx+0x29c; the per-shot
 * executor FUN_8c1000c8 switches on the weapon type (ctx+0x1ac), plays the
 * muzzle sound through FUN_8c0d5204, consumes ammo (FUN_8c1154c0) and
 * spawns a projectile with FUN_8c0d80c8(direction, muzzle, target, record,
 * spread) into the same 30-slot pool the fake soldiers use.  The hit goes
 * through FUN_8c0d8410 -> FUN_8c05b28c -> FUN_8c05b1f4 (asb_enemy_hit).
 *
 * What is this port's own, not the DC's: the lock-on SELECTION (nearest
 * living enemy inside a cone in front of the player with a clear line,
 * FUN_8c1108de/FUN_8c05b92a were not transcribed), the damage per shot
 * (not in the projectile descriptor -- todo.md (519)), the Phat4 as the
 * one weapon type, and no ammo bookkeeping. */

/* Once per frame from the level scene.  `pressed` is the fire edge (this
 * frame's press, not the hold). */
void player_fire_tick(int pressed);

/* The current lock-on: enemy index, or -1. */
int  player_fire_target(void);

/* ctx+0x114, the aim steadiness 0..1 */
float player_fire_steadiness(void);

#endif
