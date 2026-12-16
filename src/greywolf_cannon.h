/* (1722) GREYWOLF'S CANNON -- behaviour class 1's own weapon module.
 *
 * FUN_8c069f84 (class init) calls FUN_8c11c938: WeaponFX\TRON_Projectile and
 * ShockWave_1/_2 are spawned once each, the sound Explosions\
 * GreywolfCannonRing and the light map "LightMap_Blue" are looked up.
 *
 * The shot, FUN_8c06b388(ai), ai+0xd0 = the frame of GUN_FIRE_MID:
 *   frame 0   the sub-object Charging_FX runs its COLA states 0..2
 *             (FUN_8c1146e6: up in 26 ticks, 2 held, down in 28), a blue
 *             light at the muzzle (FUN_8c0959bc: radius 300, 0.002, 26
 *             frames, 0 rising by 64/26), Weapons\GreywolfCannon_Charge
 *   frame 26  the bolt leaves the muzzle (emitter "Particle System01",
 *             ai+0x1c8) straight along the barrel, 5000 far, NO spread and
 *             no 5-degree cone (fr4 = 0, 0x8c06b62c); light 500 / 0.001 / 5
 *             frames / 128 falling by 25.6; the emitters Particle System01
 *             and TRON_Smoke; Weapons\GreywolfCannon_Shot
 * Weapon row 0x8c14b39c: damage 40, speed 40 * 100 a second, range 13000,
 * blast 100 + 100, byte +3 = 1, motion 1 (the model rides along,
 * FUN_8c0d8fa4).  The hit, FUN_8c0d8d98 case 1: FUN_8c06ffbc mask 5 (the
 * hero and the world objects, not the enemies), then FUN_8c11ca8c at the
 * floor below the point + 1: both shock waves, light 100 / 0.001 / 48 / 192
 * / -1 / -0.2, the ring sound 2000..5000.
 * NOT built: the point light Jack\JackFireLight at the weapon for the 26
 * charging ticks (FUN_8c0fa92c). */
#ifndef HH_GREYWOLF_CANNON_H
#define HH_GREYWOLF_CANNON_H

#define GW_CANNON_CHARGE_TICKS 26      /* 0x8c06b4e4..0x8c06b500 */

int  gw_cannon_on(void);               /* HH_GW_CANNON=0 = alt (a guard's pistol) */
int  gw_cannon_init(void);             /* FUN_8c11c938 */
void gw_cannon_charge(int owner, const float muzzle[3]);
void gw_cannon_charge_at(const float muzzle[3]);   /* the light follows the muzzle */
int  gw_cannon_fire(int owner, const float muzzle[3], const float barrel[3]);
void gw_cannon_tick(float dt);
void gw_cannon_reset(void);

#endif
