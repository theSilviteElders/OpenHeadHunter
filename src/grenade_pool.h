#ifndef HH_GRENADE_POOL_H
#define HH_GRENADE_POOL_H

/* The six-slot grenade pool (DAT_8c24019c, stride 0x30) -- what enemies
 * throw, what API[532] detonates, and what Avoid_Danger flees from.
 * todo.md (942)/(943).
 *
 * ROM
 * ---
 *   FUN_8c077094  init, from the game-mode setup FUN_8c095274 (mode 5, on
 *                 foot): G_8c14b650 = 1; per slot one "Grenades\Grenade"
 *                 object (+0x00), one "WeaponFX\Grenade_Explosion" (+0x20),
 *                 one "FX\GrenadeExplosionLight" (+0x24, spawned with 5),
 *                 each grenade bound to "Sunlight"; the lightmap
 *                 "lightmap" (G_8c14b64c).
 *   FUN_8c07734c  throw(pos, impulse4, spin4, arg, owner): first slot with
 *                 +0x04 == 0; +0x0c = pos, the object there; +0x04 = 1,
 *                 +0x2c = owner; the grenade's world gets lead 1, an
 *                 impulse (FUN_8c0a4168) and a spin (FUN_8c0a41f4);
 *                 +0x08 = 0; then ASB event 30 (0x1e) with `arg` at the
 *                 grenade's own script (DSO_GRENADE.ASB shows it).
 *   FUN_8c07746c  per frame: for every active slot, +0x08 == fps ->
 *                 FUN_8c0775dc (explode); +0x08 == fps + fps/2 ->
 *                 FUN_8c0779ac (clean up); +0x08++.
 *   FUN_8c0775dc  explode: event 31 (0x1f) with +0x2c at the grenade's
 *                 script (DSO_GRENADE does the blast damage, API[206],
 *                 and the alarm, API[197]); +0x08 = fps; explosion object
 *                 visible at the grenade, 60 higher; light on; a lightmap
 *                 glow FUN_8c0959bc(15, 1200, 0.0005, 255, -23); the
 *                 explosion's particle emitters started; FUN_8c077964
 *                 (enemies forget this danger).
 *   FUN_8c0779ac  clean up: grenade and explosion hidden, +0x04 = 0,
 *                 emitters stopped, light off, world lead 0.
 *   FUN_8c077572  API[532]: every slot whose grenade is the handle
 *                 explodes now (a grenade shot in flight).
 *
 * PORT
 * ----
 * The pool is spawned lazily on first use (like mine_pool.c).  The flight
 * is rigid_body.c's integrator -- this port's physics, not the DC solver
 * (rigid_body.h) -- so a throw passes a VELOCITY, not the DC's impulse
 * record; the light object and the explosion's emitters are not driven.
 * Times are in seconds: explode after 1 s, clean up after 1.5 s, the DC's
 * fps and fps*1.5 frames.
 */

#define GRENADE_POOL_SLOTS 6

int  grenade_pool_init(void);                 /* number of usable slots, 0 = no assets */
int  grenade_pool_throw(const float pos[3], const float vel[3], int owner);  /* slot or -1 */
int  grenade_pool_throw_spin(const float pos[3], const float vel[3], int owner, float spin);   /* (1940) */
int  grenade_pool_explode_by_handle(int object_handle);                      /* slot or -1 */
void grenade_pool_tick(float dt);
void grenade_pool_reset(void);
int  grenade_pool_is_grenade(int object_slot);       /* (2092) */
int  grenade_pool_deactivate_all(void);              /* (1778) FUN_8c077280 */

/* For the danger scan (FUN_8c07772e): slot active and not yet exploded;
 * its position into pos. */
int  grenade_pool_live(int slot, float pos[3]);
/* (949) slot +0x08 in seconds (-1 = inactive); the danger scan's
 * combat lock compares it against (fps/2)*1.3 frames = 0.65 s. */
float grenade_pool_age(int slot);

#endif /* HH_GRENADE_POOL_H */
