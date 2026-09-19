/* hero_body.h -- (714) the hero's body sphere against the world.
 *
 * The hero controller (0x8c1041a4..0x8c10439e, unexported by Ghidra) tests
 * the candidate position with a SPHERE, not a point: FUN_8c03fef8(query,
 * hero, 40.0, 0.0, 0x100) builds the query, FUN_8c0440b0(_col, root,
 * centre, 40.0, mask 0x100) walks the BSP on both sides of every plane
 * the centre is within 40 of (its only compare: |n.c + D| < r), and a hit
 * rejects the step (bra 0x8c10439e); a clear sphere is followed by the
 * segment ctx+0x178 -> ctx+0x16c (FUN_8c046e96, mode 2).  So Jack keeps
 * 40 units from every _col wall -- the radius the camera's lead point
 * (710) and the wall close-ups depended on.
 *
 * The port's object.c moves him as a point and slides on a waist-height
 * segment; this module adds the sphere as a push-out after that step:
 * eight horizontal probes of 40 at waist height, each hit closer than 40
 * pushes him along the polygon normal by the shortfall, twice over. */
#ifndef HERO_BODY_H
#define HERO_BODY_H

#define HERO_BODY_RADIUS 40.0f   /* 0x8c1042a4 */

struct GameObject;
/* Returns the number of pushes applied (0 = he stood clear). */
int hero_body_resolve(struct GameObject *o);

#endif
