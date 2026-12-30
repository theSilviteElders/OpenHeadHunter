/* body_push.h -- (813) the bodies of the hero and the enemies push each
 * other apart, and an enemy the hero bumps into senses him.
 *
 * Ground truth: FUN_8c03fb84, called at the end of the object tick
 * FUN_8c0f1bd8 while the mode's tick flags carry 0x800 (on foot = 5 has
 * all bits, the cutscene 0x17 = 0x0827 too).  Read from the opcodes
 * (0x8c03fb84..0x8c03fe36), constants from the literal pool:
 *
 *   THE LIST   slot 0 = the hero (_DAT_8c2e1a38, if one is possessed),
 *              then every enemy record with word +0 != 0 (alive, not held
 *              by a cutscene, (810)) whose object has +0x1e3 set --
 *              FUN_8c058dcc sets that flag on every live enemy each tick
 *              unless its byte +0xd is 0x16
 *              (throttled by the silent attack; the caller leaves him out,
 *              (2024)).
 *   THE PAIRS  i < j, both read from the positions as they were BEFORE
 *              this pass (FUN_8c09aeb2), the pushes summed into a copy:
 *                |y_i - y_j| < 100          (0x8c03fd78), else no pair
 *                d = distance in the ground plane (y zeroed, FUN_8c011526)
 *                0.1 < d < 80               (0x8c03fd80 / 0x8c03fd84)
 *                v = (p_j - p_i) scaled to (d - 80) * 0.5   (FUN_8c0114e0:
 *                    0x8c03fd8c = -80, 0x8c03fd90 = 0.5 -- negative, so
 *                    it points from j to i)
 *                acc_i += v (FUN_8c0a78f0), acc_j -= v (FUN_8c0a792c)
 *              -- each body moves half the overlap, the pair ends 80 apart.
 *   THE BUMP   only for i == 0, the hero, and only for a pushed pair:
 *              partner state +0x11c == 16 -> FUN_8c05ddcc(enemy, 2) and
 *              the alarm position 0x8c235588 / 0x8c14b0d0 = the hero;
 *              otherwise enemy+0x4c68 = 60 if it was 0.
 *   THE WRITE  every body to its summed position (FUN_8c011130).
 *
 * enemy+0x4c68 is read at the head of the perception scan FUN_8c059384:
 * while nonzero it counts down once per scan, and on reaching 0 the enemy
 * gets Seen_Hero (FUN_8c05dd9c(enemy, 2), unless the debug switch
 * DAT_8c14adcc) and the hero's position + 80 (0x8c059420) becomes its
 * last-known point and the alarm position -- no line of sight needed.  60
 * ticks at fps/2 = 2 s after the bump.
 *
 * Not ported, named: the state-16 branch (the port does not keep the
 * enemy state +0x11c); FUN_8c03fb08, the carrier volumes run right after
 * (API[219], asb_api.c). */
#ifndef BODY_PUSH_H
#define BODY_PUSH_H

#include "object.h"

#define BODY_PUSH_MAX 32

/* hero may be NULL; others are the enemy bodies.  Moves them all.  Writes
 * the indices (into others[]) the hero bumped this pass into bumped[] and
 * returns their count.  HH_BODY_PUSH_TRACE=1 prints each push. */
int body_push_tick(GameObject *hero, GameObject **others, int n, int *bumped, int max_bumped);

#endif
