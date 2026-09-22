/* enemy_head.h -- (719) the enemy's head: the same "Dynamic Head" as the
 * hero's, on the AI object (enemy+0x20).
 *
 * Ground truth, hand-decoded from 1ST_READ.BIN:
 *
 *   FUN_8c0fe728(?, aiobj, selector, payload)  the setter -- aiobj+0x288
 *   the selector, +0x28c the pointer payload, +0x2a8 the idle counter;
 *   the twin of the hero's FUN_8c110804.
 *
 *   FUN_8c05d444(enemy, mode, payload)  the wrapper every AI site calls:
 *   the Set_Focus subgoal executor (0x8c05ab88: mode from subgoal+124, a
 *   point at subgoal+28 or an object at subgoal+104), Alerted (mode 4 =
 *   the last-known position enemy+0x4bb0), Sit_and_Sleep (0), 0x8c0633f8
 *   and 0x8c0634f8 (3), 0x8c065862 (2), 0x8c064a54/0x8c0653d4 (0),
 *   0x8c0659b0 (4), API[187] and 0x8c019cf2 (2).
 *
 *   FUN_8c0fe1a4(aiobj)  the solver, with the hero's constants: the
 *   70-degree cone (1.2217), the pitch clamp +-30 (0.5236) and the yaw
 *   clamp +-35 (0.6109), the head at the object's origin + 80, the
 *   weight aiobj+0x280 decaying by 0.1 * G a frame (under 0.01 = 0)
 *   while the selector is 0 and |aiobj+0xa0| <= 0.2.  It turns towards
 *   the target with t = 0.3 * G but -- unlike the hero's 15 degrees --
 *   caps the step at 6 DEGREES a frame (0.10472 at 0x8c0fe6c8), so an
 *   enemy's head follows more slowly than Jack's.  Its idle glance
 *   (30/60 frames, pitch -20..+30, yaw -80..160 degrees) is not
 *   reproduced here.
 *
 *   FUN_8c0fe79c(pose, aiobj)  the application, the twin of the hero's
 *   FUN_8c1112a0: the target is brought into bone space through the
 *   chain at pose+96, +80, +64, +48, +32 and written to pose+96 --
 *   16-byte quaternions, so BONE 6 IS THE HEAD ON ENEMY RIGS TOO (and
 *   the enable calls FUN_8c03053a/FUN_8c030592 right after it name bone
 *   6 as well).  That was the open question from (717).
 *
 * Port: head_look.c applies the result on bone 6 of any object this
 * table knows, exactly as it does for the player. */
#ifndef ENEMY_HEAD_H
#define ENEMY_HEAD_H

struct GameObject;

/* selector: 0 off, 1 a world point, 3 an object slot */
void enemy_head_set(int slot, int mode, const float *point, int target_slot);
void enemy_head_tick(float g);
int  enemy_head_get(const struct GameObject *o, float *pitch, float *yaw, float *weight);
void enemy_head_reset(void);

#endif
