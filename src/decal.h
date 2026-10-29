/* decal.h -- (1089) the bullet holes: FUN_8c054058 / FUN_8c054268 and the
 * drawer at 0x8c054a04.
 *
 * Ground truth (todo.md (1088)/(1089)): five templates cut from the texture
 * TEXTURE\Decals\decals_1.PVR (0x8c0d7dd2..0x8c0d7e90), chosen by material
 * at the end of FUN_8c0d8410 (0x8c0d8c22..0x8c0d8c9e) for a hit on a
 * surface with bit 0x2000 (Decal) and a projectile row whose byte 3 is 0:
 *   2, 12  10 x 10 at (0.5, 0)    the concrete chip
 *   9      20 x 20 at (0.5, 0.5)  the glass crack
 *   7, 11   6 x 6  at (0.25, 0)   the metal ring
 *   6      10 x 10 at (0, 0.5)    the wood splinter
 *   8       6 x 6  at (0, 0)      the dark hole
 * (the atlas, decoded: the 6 x 6 cells are a quarter of the texture wide,
 * the others half).  The world pool holds 60 (0x8c23170c, 68 bytes each):
 * no new hole within an active one's radius ((w/2)^2 + (h/2)^2,
 * 0x8c0542ce..0x8c054302), else the first free slot, else round robin
 * (G_8c14b08c = (n + 1) % 60).  The quad lies in the surface plane (basis
 * from the normal's yaw/pitch, FUN_8c098b88 + FUN_8c09ab4a -- (1100): no
 * random turn, local x horizontal), white,
 * opacity 255.  (1100) Both pools always take the ring pointer and then
 * empty the 6 slots after it.  The object pool (40, FUN_8c0545e8, for a
 * hit whose frame +0x1c is 0) keeps the corners in the object's frame.
 * HH_DECALS=0 = alt; HH_DECAL_TRACE=1 prints each one. */
#ifndef DECAL_H
#define DECAL_H

/* A bullet hit on a decal surface: material = surface_mask & 0x3f, normal
 * facing the shooter. */
void decal_add(unsigned material, const float point[3], const float normal[3]);

/* (1100) A bullet hit on an object's decal surface (FUN_8c0545e8): the hole
 * is kept in the object's frame and follows it. */
void decal_add_object(int obj_slot, unsigned material, const float point[3], const float normal[3]);

/* Draw the active holes; call in the level's post-render pass (world-space
 * GL matrices in place, as laser_sight_draw). */
void decal_draw(void);

/* How many are active (for probes). */
int  decal_count(void);

#endif
