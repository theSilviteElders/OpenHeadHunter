/* hero_body.h -- (714) the hero's body sphere against the world.
 *
 * (1039) Source corrected: 0x8c1041a4..0x8c10439e, cited here before, is
 * the PEEK start's free check (hero_wall.c), not the walk.  The walk is
 * FUN_8c044e1c(_col, hero), called every frame from the world step at
 * 0x8c04d8bc (G_8c2e1a38 = the hero object), when hero+0x1e3 != 0:
 *   from = ctx+0x34 (last frame's body centre), to = the hero's new
 *   matrix translation + ctx+0x40 (the clip-dependent body offset,
 *   y = ctx+0x78 - ctx+0x54 + 100), both lowered by 20; FUN_8c0444e0
 *   sweeps a sphere of radius 40 (literal 0x8c044eb8), mask 0x100,
 *   sliding along the planes it meets; the result + 20 is the new
 *   ctx+0x34, and result - ctx+0x40 the hero's translation.
 * So Jack keeps 40 units from every _col wall -- the radius the camera's
 * lead point (710) and the wall close-ups depended on -- at a centre
 * 80 above his feet: (1058) ctx+0x78 = hip - HGT_(clip, 0) is the FEET
 * (the DC hero's origin is the hip, STAND's HGT_[0] = 98), so ctx+0x34 =
 * feet + 100 and the sweep, 20 lower, feet + 80.
 *
 * The port's object.c moves him as a point and slides on a waist-height
 * segment; this module adds the sphere as a push-out after that step:
 * eight horizontal probes of 40 at +80 (until (1058) +100; HH_BODY_Y=100
 * = alt), each hit closer than 40 pushes him along the
 * polygon normal by the shortfall, twice over.  Not a sweep: a fast
 * step through a thin wall is not caught. */
#ifndef HERO_BODY_H
#define HERO_BODY_H

#define HERO_BODY_RADIUS 40.0f   /* 0x8c1042a4 */

struct GameObject;
int  hero_walk_sweep_on(void);
void hero_walk_preview(const struct GameObject *o, float out[3]);   /* (2016) */
void hero_body_offset_tick(struct GameObject *o, float dt);   /* (1869) ctx+0x40/0x48, before the sweep */
void hero_walk_sweep(struct GameObject *o);   /* (1273) FUN_8c044e1c */
int  enemy_walk_sweep_on(void);
void enemy_walk_sweep(struct GameObject *o);  /* (1274) FUN_8c044f08 */
int  walk_sweep_point(const struct GameObject *self, const float from[3], const float to[3], float r,
                      unsigned mask, float out[3]);   /* (1275) FUN_8c045000 */
/* Returns the number of pushes applied (0 = he stood clear). */
int hero_body_resolve(struct GameObject *o);

/* (1055) FUN_8c03fef8's dynamic half for one segment a -> b: the COLS hulls
 * (mask 0x100) of every other object in reach.  Nearest hit as t in [0,1]
 * plus the (unnormalised) triangle normal; 0 when none. */
int hero_dyn_hull_hit(const struct GameObject *self, const float a[3], const float b[3],
                      float *t, float n[3]);
/* (1139) the same with the query's own category mask -- the camera's
 * mode-2 queries ask the dynamic phase with 0x80 (FUN_8c0470da). */
int dyn_hull_hit_mask(const struct GameObject *self, const float a[3], const float b[3], unsigned mask,
                      float *t, float n[3]);
/* (1739) which object the segment meets first (its slot), -1 = none */
int dyn_hull_hit_object(const float a[3], const float b[3], unsigned mask);

#endif
