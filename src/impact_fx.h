/* impact_fx.h -- (1086) the bullet-impact particle effects of FUN_8c0d8410.
 *
 * Ground truth: FUN_8c0d7e40.. (the impact init) loads five particle
 * objects by name, FUN_8c0a1914("ParticleSystem\\", name):
 *   G_8c2ce85c Metal_Hit_FX     G_8c2ce860 Concrete_Hit_FX
 *   G_8c2ce864 Wood_Hit_FX      G_8c2ce868 Glass_Hit_FX
 *   G_8c2ce86c SmokeBurst
 * and makes 15 instances of each (FUN_8c0992fc, 0x8c0d7f8a..), kept in five
 * pointer rings at 0x8c2ce870 / 8ac / 8e8 / 924 / 960.  FUN_8c0d82ee
 * (material) hands out the next of a ring -- 7 Metal, 2 Concrete, 6 Wood,
 * 9 Glass, 11 SmokeBurst, other materials nothing -- and FUN_8c0d8410
 * (0x8c0d881e..0x8c0d8878), for a projectile row whose byte 3 is 0, places
 * it at the hit, its local z turned onto -normal (glass: +normal; (1100),
 * FUN_8c098b88 + FUN_8c09ab4a, FUN_8c011130), and
 * starts every emitter of it (FUN_8c0cace2 over its sub-objects).
 * HH_IMPACT_FX=0 = alt; HH_IMPACT_TRACE=1 prints each spawn. */
#ifndef IMPACT_FX_H
#define IMPACT_FX_H

/* One bullet impact on the world: `material` = surface_mask & 0x3f. */
void impact_fx_world(unsigned material, const float point[3], const float normal[3]);

#endif
