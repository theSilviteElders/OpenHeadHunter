#ifndef HH_FOOTSTEPS_H
#define HH_FOOTSTEPS_H

/* (658) Jack's footsteps.  Ground truth (docs/formats.md, the sound-group
 * cache FUN_8c0741b8 and the player master tick FUN_8c103168):
 *
 *   - the surface material under the player (u16 at 0x8c240300, the
 *     `.ACT` leaf's low nibble) picks one of four rows -- 2 Concrete,
 *     6 Wood, 7 Metal, 5 Water, anything else Concrete (a literal `bra`);
 *   - each row has a walk bank of seven variants numbered 1,2,3,5,6,7,8
 *     (Hero\JackFootsWalk<Material><n>) or, on the levels API[378]
 *     registers with tier 2, the cheap pair 5/6; the bank picker
 *     FUN_8c0d6228 draws a uniformly random variant;
 *   - API[380] bit 0 adds a 20 % scuff/crouch extra per step.
 *
 * NOT transcribed: the cadence.  On the DC a timer at aiobj+0x7c
 * (FUN_8c0ddda4, from speed and frame rate) raises obj+0x328, and
 * FUN_8c0fb6f0 turns that into the step; the constants there are
 * hard-coded per behaviour class (todo.md's overlay-animation row).  The
 * port steps by distance walked -- FOOTSTEP_STRIDE units -- which is
 * what a cadence from speed amounts to. */

/* Per frame: `moved` = distance the player covered this frame (0 when
 * standing), `material` = the `.ACT` material under his feet, `pos` his
 * feet.  Plays a sample when a stride completes. */
void footsteps_tick(float moved, unsigned material, const float pos[3]);

/* Forget the stride (level change). */
void footsteps_reset(void);
/* (715) API[378]/[374]: the material tiers a level registers */
void footsteps_set_material_tier(unsigned material, int tier);
void footsteps_clear_tiers(void);

#endif
