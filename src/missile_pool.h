#ifndef HH_MISSILE_POOL_H
#define HH_MISSILE_POOL_H

/* (968) The missile pool -- the visible half of the guided rocket (966).
 *
 * ROM
 * ---
 * FUN_8c11cbaa builds two slots:
 *   G_8c30f5d4/d8  two "WeaponFX\Rocket" objects        (FUN_8c0992fc)
 *   G_8c30f5dc/e0  two "WeaponFX\Grenade_Explosion"     (FUN_8c0992fc)
 *   all four hidden (byte +3 = 0);
 *   G_8c30f5c4/c8  one "Weapons\MissileJetBurst_Loop" emitter per rocket
 *                  (FUN_8c0d44c0, gain 0.5, 1000/3000), stopped at once;
 *   G_8c30f5cc/d0  "Explosions\ExplosionMineFull" and
 *                  "Explosions\ExplosionDynamiteFull".
 * FUN_8c11ce9c(rocket, target): slot = (rocket == G_8c30f5d8), stores the
 *   target record in G_8c30f5e4[slot] and starts the slot's jet loop.
 *   FUN_8c11cee4(rocket) reads that record back -- the projectile's +0x30
 *   is the ROCKET object, not the target (FUN_8c0d9044 turns +0x30 to the
 *   flight direction with FUN_8c09ab4a).
 * FUN_8c11cd6c(rocket, point), from FUN_8c0d8d98 case 3 with the point
 *   moved 100 back along the flight:
 *   rocket hidden, explosion shown (FUN_8c113016(e, 1)) at the point, a
 *   glow FUN_8c0959bc(e, lightmap, 98, 300, 0.002, 255, -2), the noise
 *   FUN_8c05ce84(0, point, 1, 5000), the jet loop stopped
 *   (FUN_8c0d4b9c), both explosion sounds at the point (1.0, 2000/7500).
 *
 * PORT
 * ----
 * The projectile stays in projectile.c; this pool shows a rocket for it:
 * missile_pool_attach() after the spawn, missile_pool_tick() follows the
 * projectile and runs the explosion when it ends STOPPED (blast_now()).
 * A projectile that only times out hides its rocket silently.  (969) The
 * slot alternates like FUN_8c11cd2e ((G_8c30f5b4 + 1) mod 2, called from
 * the hero's fire at 0x8c100410); the explosion is never hidden -- its
 * UVAN plays once (FUN_8c113016(e, 1) = aob_uvan_play) and holds the last,
 * empty frame; the noise skips the line of sight (r6 = 1).
 * HH_MISSILE_FX=0 = no rocket, no explosion (the bare projectile of 966). */

int  missile_pool_init(void);                /* usable slots, 0 = no assets */
int  missile_pool_attach(int proj_slot);     /* slot or -1 */
void missile_pool_tick(float dt);
void missile_pool_reset(void);

#endif
