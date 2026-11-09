/* hull_world.h -- (1111) a COLS hull corner in the world, through its node.
 *
 * Ground truth: FUN_8c03fef8 (0x8c0400c4..0x8c040102) computes the node
 * matrices when obj+0x184 is empty (FUN_8c0cd668), loads obj+0x184 +
 * node * 48 (FUN_8c010f70) and transforms the hull corners with it
 * (FUN_8c010080): the corners are in their NODE's frame.  No hull in the
 * cd1/cd2 corpus hangs on node 0 (985 hulls: node 1 472x, 5 308x, 2..12).
 * The port took the object transform alone -- S48_HQ_2's windows sat 83 too
 * high, door 20 118, E3_HQ3_FREIGHTCOLL 1196 too low.
 *
 * Here: the hull's node (a bone slot -> slot_to_node[]) and its parents'
 * local matrices take the corner into model space, then obj_local_to_world.
 * For props that agrees with the renderer's node world matrices (measured,
 * HH_HULL_NODE_CHECK) and also works for static objects, whose world
 * matrices the object tick never refreshes.  The figures' hit boxes keep
 * bone_table (projectile.c, 1084).  HH_HULL_NODE=0 = alt (object only). */
#ifndef HULL_WORLD_H
#define HULL_WORLD_H
#include "object.h"

void obj_hull_point_world(const GameObject *obj, int hull, const float v[3], float out[3]);
/* (1226) the same for any record that names a bone SLOT (obj+0x184 + slot*48
 * on the DC): attached lights, emitters.  slot < 0 = object only. */
void obj_slot_point_world(const GameObject *obj, int slot, const float v[3], float out[3]);

#endif
