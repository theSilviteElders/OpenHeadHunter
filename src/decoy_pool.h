#ifndef HH_DECOY_POOL_H
#define HH_DECOY_POOL_H

/* (1005) The three-slot decoy pool -- FUN_8c054be8 / FUN_8c054d00.
 *
 * ROM
 * ---
 * FUN_8c054be8 (called once from the level setup, 0x8c0952e8):
 * G_8c14b098 = 1, ring counter G_8c14b09c = 0; type 'WeaponFx\' 'Decoy'
 * (FUN_8c0a1914); per slot (base 0x8c233e3c, stride 0x24): +0x00 an
 * instance (FUN_8c0992fc), bound to the light 'Sunlight' at 1.0
 * (FUN_8c0c69dc), hidden (obj+3 = 0); +0x1c the world its script built
 * (FUN_8c0cfc8c), +0x20 that world's body.
 * FUN_8c054d00(pos, impulse, spin) -- the hero's state 10 (0x8c1082fc):
 *   slot = G_8c14b09c, G_8c14b09c = (+1) % 3   -- no free check, round robin
 *   FUN_8c0a6b04 (body reset), positions +0x04/+0x10/obj+0x50 = pos,
 *   visible, body awake, world lead = 1, FUN_8c0a6c64 (place), one world
 *   step, impulse (FUN_8c0a4168), spin (FUN_8c0a41f4), event 30 to the
 *   object's script with 0, 0.
 * No fuse and no expiry: a decoy lies until its slot comes round again;
 * DECOY.ASB's own event 0x12 (the landing) makes the noise.
 *
 * PORT: created on the first throw rather than at level setup. */

int decoy_pool_init(void);                 /* usable slots, 0 = no assets */
int decoy_pool_throw(const float pos[3], const float vel[3], const float spin_axis[3], float spin);
void decoy_pool_reset(void);

#endif
