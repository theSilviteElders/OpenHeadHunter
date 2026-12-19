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

/* (810) THE CUTSCENE HOLDS ITS ENEMY ACTORS.  FUN_8c04ad62(scene, 1), on
 * entering a cutscene (FUN_8c04b1bc), walks the actors; for each enemy
 * (kind 2, FUN_8c05ced6(label)) it saves the enemy record's word +0 into
 * actor+0x78 and stores 0; on leaving (.., 0) it writes it back and puts
 * the enemy back where he stood before it (FUN_8c058cfc, (1721)).  Word +0 is the
 * record's live flag: the enemy manager FUN_8c0582f4 ticks only records
 * with +0 != 0, and the alert scan FUN_8c0591ac counts only those.  So
 * an enemy actor neither perceives, nor shoots, nor raises the alarm
 * while its scene plays -- the other enemies run on (mode 0x17 keeps the
 * AI bit 0x20).  Not ported, named: the same entry clears _DAT_8c2355a8,
 * the event-0x1c latch, which this port does not model.
 * Keyed by the enemy's object slot. */
void enemy_scene_hold(int obj, int on);
int  enemy_scene_held(int obj);
void enemy_scene_release_all(void);

#endif
