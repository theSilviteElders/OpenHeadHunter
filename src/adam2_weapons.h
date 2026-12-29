/* (1724) ADAM2'S TWO LASERS -- behaviour class 5's weapon module.
 *
 * FUN_8c05ef98 (class init) calls FUN_8c11cf18 (WeaponFX\Laser_1 and
 * WeaponFX\Adam_Laser_1_Explosion) and FUN_8c11d090 (WeaponFX\Laser_2,
 * WeaponFX\Laser_2_Hit), all hidden, and hides the sub-objects Laser_1_Flame
 * and Laser_2_Flame of the body.  Sound group 0x33 (_DAT_8c240150).
 *
 * The shot, FUN_8c060018(ai), once per logic tick, ai+0xd0 = frame of the
 * overlay clip, ai+0x1c8 = matrix of the emitter Adam_Particle, its second
 * row the barrel:
 *
 *   weapon 1, "cannon" (row 0x8c14b1b4: damage 40, kind 5, blast 100 + 200)
 *     34  Weapons\Adamcannon_charge
 *     35  light 300 / 0.002 / 30 frames, 0 rising by 64/35
 *     53  Weapons\JCANON
 *     56  Laser_1 from the muzzle to the wall, COLA 7, Laser_1_Flame on
 *     57  Explosions\ExplosionMineFull and Explosions\kablam1
 *     60  the shot along the barrel; light 500 / 0.001 / 128; flame off
 *     86  Laser_1 off
 *     the hit (FUN_8c0d8d98 case 5): FUN_8c06ffbc mask 5, then FUN_8c11d028
 *     at the floor below it: the explosion model from its start, COLA 8
 *   weapon 2, "laser" (row 0x8c14b16c: damage 20, kind 4, no blast)
 *      0  light 300 / 0.002 / 60 frames, 0 rising by 64/60, Laser_2_Flame on
 *     23  Weapons\charge          56  Weapons\fire
 *     58  event 0x1e (99, 1) and (99, 2) to the level script
 *     61  emitter Laser_P
 *     60..139  each tick: Laser_2 from the muzzle to the wall, Laser_2_Hit
 *         there, one shot, light 500 / 0.001 / 1 frame / 128
 *    135  event (99, -1)          140  event (99, -2)
 *    140.. light 500 / 0.001 / 5 / 128 falling by 25.6; everything off
 * Both beams are 1700 long along +z; FUN_8c060018 scales only that row, by
 * length * 0.000588 (0x3a1a33cd). */
#ifndef HH_ADAM2_WEAPONS_H
#define HH_ADAM2_WEAPONS_H

int  ad2_on(void);                     /* HH_ADAM_GOALS=0 = alt (he stands) */
int  ad2_init(int owner);
int  ad2_mark(int n);      /* (1975) a frame mark at the video mode */
void ad2_frame(int owner, int weapon, int frame, const float muzzle[3], const float barrel[3]);
void ad2_stop(int owner);              /* FUN_8c061e7c */
void ad2_tick(float dt);
void ad2_reset(void);

#endif
