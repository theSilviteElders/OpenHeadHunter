#ifndef HH_ENEMY_FREEZE_H
#define HH_ENEMY_FREEZE_H

/* (772) "DISABLE ALL ENEMIES" -- the DC's own name for DAT_8c14b0e8, from
 * the ENEMY OPTIONS debug menu (FUN_8c05118a: item 5, whose case toggles
 * the counter between 0 and 999999).  Scripts reach it through
 *   API[495] FUN_8c028e54  counter = n  (-1 -> 99999999, "until cleared")
 *   API[496] FUN_8c028e76  counter = 0
 * and the corpus uses it one way only: 495(-1), a cutscene (API[433]),
 * 496 -- 12 cd1 sites each.
 *
 * The enemy manager's tick FUN_8c0582f4 reads it at its head:
 *   if (counter < 1) { if (latched) { every enemy obj+0x1e2 = 0;
 *                                     latched = 0; _DAT_8c2355a8 = 0; } }
 *   else { if (!latched) { every enemy obj+0x1e2 = 1; latched = 1; }
 *          counter--; }
 *   if (latched) return;              -- the whole enemy AI stands
 * obj+0x1e2 makes the object tick (FUN_8c0f1d84) hold the animation frame
 * and the per-enemy AI step (FUN_8c0fb6f0) return at once.  The flag is
 * set on the EDGE only: an enemy spawned while frozen is not frozen. */

void enemy_freeze_set(int frames);      /* API[495] */
void enemy_freeze_clear(void);          /* API[496] */

/* Once per enemy tick.  Returns 1 while the enemies stand (the caller
 * returns); *edge is +1 on the frame they freeze, -1 on the frame they
 * thaw, else 0 -- the caller sets/clears the object flag then. */
int  enemy_freeze_step(int *edge);
int  enemy_freeze_frames(void);

#endif
