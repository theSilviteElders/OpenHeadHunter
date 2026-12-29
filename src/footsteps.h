#ifndef HH_FOOTSTEPS_H
#define HH_FOOTSTEPS_H

/* (658) Jack's footsteps.  Ground truth (docs/formats.md, the sound-group
 * cache FUN_8c0741b8 and the player master tick FUN_8c103168):
 *
 *   - the surface material under the player (u16 at 0x8c240300 -- (1068):
 *     the GBSP ground triangle's +0x08, NOT the `.ACT` leaf, 0 with no
 *     triangle) picks one of four rows -- 2 Concrete,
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
 * what a cadence from speed amounts to.
 *
 * (1060) The trigger itself, read in FUN_8c0fb6f0 (0x8c0fc546..0x8c0fc8c6):
 * a gait phase p = r4+0x30 (r4 = the function's first argument) advances
 * by a rate (stack 0x450, filled through the struct at r15+0x34 by the
 * weapon-class modules FUN_8c0feb28 dispatches to -- writer not found) and
 * wraps into [0, 1).  A step fires when p crosses 0.1 (literal 0x8c0fc668)
 * or 0.6 (0x8c0fc808) against last frame's p, i.e. TWO per cycle, and
 * r4+0x2dc flips the foot.  r4+0x28 == 4 is silent, == 3 picks a random
 * 10..11 variant.  Volume = rate * (fps*120 / 212.5) * 0.5 -- 212.5/(fps*120)
 * is the time scale FUN_8c07ec14 samples the gait clip with (0x8c066f04),
 * not a stride.  Without the rate the distance stride stays. */

/* Per frame: `moved` = distance the player covered this frame (0 when
 * standing), `material` = the `.ACT` material under his feet, `pos` his
 * feet.  Plays a sample when a stride completes. */
void footsteps_tick(float moved, unsigned material, const float pos[3]);
/* (1065) The DC's own trigger: steps at 10 % and 60 % of the hero's playing
 * gait clip (WALK..., RUN..., STRAFE...).  Returns 0 when no gait clip plays -- the
 * caller then uses footsteps_tick(). */
struct GameObject;
int  footsteps_tick_hero(const struct GameObject *o, int moving, unsigned material);
/* (1068) the ground material under the hero as the DC has it (GBSP
 * triangle +0x08, G_8c240300/G_8c2e2154); HH_STEP_MATERIAL_COL=1 returns
 * `col_material` (the _col layer's) instead. */
unsigned hero_ground_material(const struct GameObject *o, unsigned col_material);
/* (1769) the cloth bank S[0x58] (keys 0x19..0x1c, by the ground under the
 * hero): slot 0 Jack<Material>CrouchDown, slot 1 ...StandUp; reach 1000. */
void hero_rustle(const struct GameObject *o, int stand_up, float gain);
void hero_cloth(const struct GameObject *o, int stand_up);     /* (1976) group 0x19: crate, ladder */
void hero_ladder_step(const struct GameObject *o);             /* (1976) one of the metal walk bank */
/* (1066) FUN_8c0fb6f0's steps for enemy `slot` (one phase per slot). */
void footsteps_tick_enemy(int slot, const struct GameObject *o, int behaviour);   /* (1691) Klasse aiobj+0x28 */

/* Forget the stride (level change). */
void footsteps_reset(void);
/* (715) API[378]/[374]: the material tiers a level registers */
void footsteps_set_material_tier(unsigned material, int tier);
int  footsteps_material_tier(unsigned material);
void footsteps_clear_tiers(void);

#endif
