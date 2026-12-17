#ifndef HH_DECK_BOSS_H
#define HH_DECK_BOSS_H
/* (1747) Ramirez at the deck cannon, SXX_SHIP_DECK_BOSS -- API[590],
 * FUN_8c02a864 -> FUN_8c0b3f6c(sub, a, b), tick FUN_8c0b4306, cue callback
 * FUN_8c0b4b60, sight test FUN_8c0b4d9c, gun FUN_8c0b4efc.
 *
 *   sub 0 (a = gun object, b = Ramirez)  start
 *       1 (a = HP, b = max)              gauge; HP < 1 = he dies
 *       3 (a)                            attack mode; 1 = grenades, no bullets
 *       4 (a = x, b = z)                 a decoy landed (DECOY.ASB)
 *       5 (a)                            light bank row a - 10 (FUN_8c056080)
 *       6                                off
 *       7 (a)                            nothing hurts Jack (0x8c14adac)
 *       8                                load sound group 0x24
 *
 * Mode 0: the gun follows the first of five points of Jack it can see and
 * fires a Wp_Gun round every (fps/2)/5 ticks while it points within 50 units
 * of it; out of sight for seven seconds he throws a grenade.  A decoy within
 * 10000 draws the gun for seven seconds.  Mode 1 (all four spotlights shot):
 * grenades only, one second apart, five after every third.
 *
 * Camera slot 0 gets flag 0x1000 (FUN_8c035080, case 0): on the line gun ->
 * Jack, 1.1 * d + 300 from the gun, looking d/3 below it. */
void deck_boss_api(int sub, int a, int b);
void deck_boss_tick(int ticks);             /* 30 (25) a second */
void deck_boss_reset(void);
int  deck_boss_active(void);
int  deck_boss_owns(int handle);            /* placed here, no ground snap */
int  deck_boss_is_boss(int handle);         /* a skinned figure outside the enemy pool */
int  deck_boss_invulnerable(void);          /* 0x8c14adac */
int  deck_boss_shadow_dir(float out[3]);    /* 0x8c148cb0 = 2: Jack's shadow falls away from the gun */
#endif
