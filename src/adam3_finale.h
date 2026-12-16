/* (1725) THE LAST FIGHT -- Jack fires Adam's own gun at Adam3.
 *
 * After Adam2's death the gun lies on the floor (DYNO 14, Lab\Adam_gun).
 * Using it sends event 6 to SXX_LAB_DOME_BOSS_AS, which calls API[357] =
 * FUN_8c01afb0:
 *   - the lying gun is hidden, Jack's weapon (ctx+0x1ac) put away;
 *   - Jack gets the second animation set (Lab\jack_adam_gun.AAD, loaded by
 *     FUN_8c01ae2c at Adam3's class init) and its only state, the model
 *     Lab\adam_gun_final_cut is shown at his place; both turn to Adam3;
 *   - interaction mode 0x11 (no pad command bound), camera 0 on Adam3.
 * The clip has 301 frames and two cues (FUN_8c01ab5c): cue 0 at frame 94 =
 * sound 0x15 Weapons\charge, cue 1 at the last frame = event 8 (-1, -1) to
 * the level script -- which goes on to S92_MOVIE: won.
 * Adam3 has the ten seconds to reach him.  His blow (FUN_8c0dff86 ->
 * FUN_8c01b148) makes Jack drop the gun: everything back, mode 5, camera 8,
 * and it lies there to be picked up again.
 * HH_ADAM_GOALS=0 = alt (API[357] only changed the mode). */
#ifndef HH_ADAM3_FINALE_H
#define HH_ADAM3_FINALE_H

struct GameObject;

void a3f_init(int adam3_object);                /* FUN_8c01ae2c */
int  a3f_start(struct GameObject *hero);        /* FUN_8c01afb0, 1 = running */
void a3f_drop(struct GameObject *hero);         /* FUN_8c01b148 */
int  a3f_active(void);
int  a3f_hero_tick(struct GameObject *hero, float dt);   /* 1 = owns the hero */
void a3f_reset(void);

#endif
