/* hero_stairs.h -- (1067) the hero's stair clips, from the ground's slope.
 *
 * Ground truth, todo.md (1067): there is no stair detection on the DC.
 * Each hero frame (0x8c10a36e..0x8c10a5e4) reads the normal of the GBSP
 * ground triangle under him (FUN_8c079230 <- 0x8c2402f0, written by the
 * ground probe FUN_8c077d9c) and eases two values towards it:
 *
 *   ctx+0xdc  steepness  = min(acos(n.y), 30 deg) / 30 deg
 *   ctx+0xd8  direction  = asin(n_h . f_h) / (pi/2)   (f = his facing;
 *             FUN_8c09ae84 hands the matrix's z row, the BACK vector,
 *             and the code negates it)
 *
 * at 0.3 per frame while the target grows (in magnitude), 0.1 while it
 * shrinks, either set to 0 below 0.01.  The weapon module (FUN_8c10c266,
 * 0x8c10d472..0x8c10d63c) then, walking forward and with ctx+0xdc != 0,
 * samples WALK_STAIRS_UP when ctx+0xd8 < 0 (the slope rises ahead), else
 * WALK_STAIRS_DOWN; walking backward the _AIR pair.  The stair treads in
 * the _col layer are flat -- the GBSP carries the ramp. */
#ifndef HERO_STAIRS_H
#define HERO_STAIRS_H

struct GameObject;

/* One render frame: ease the two values (dt in seconds).  Returns the
 * clip the stair rule wants while he walks forward ("WALK_STAIRS_UP" /
 * "WALK_STAIRS_DOWN"), or NULL on level ground.  HH_HERO_STAIRS=0 = alt
 * (always NULL); HH_HERO_STAIRS_TRACE=1 prints the values. */
const char *hero_stairs_tick(const struct GameObject *hero, float dt);

void hero_stairs_reset(void);
/* (1875) the same two values kept by the caller, for the enemies (ai+0x94, ai+0x90) */
void stairs_slope_follow(const struct GameObject *o, float ticks, float *steep, float *dir);
float hero_stairs_steep(void);   /* ctx+0xdc */
float hero_stairs_dir(void);     /* ctx+0xd8 */

#endif
