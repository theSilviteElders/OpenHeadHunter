/* crate_push.h -- the hero's crate pushing, player state 8 (693).
 *
 * Ground truth, three ROM functions:
 *
 *   FUN_8c048a0a  per frame in mode 5: for every crate on an active grid
 *                 within 200 units of the hero, the dominant axis of the
 *                 hero->crate vector picks the push direction d; the cell
 *                 behind the crate (crate+d) must be in bounds, allow a
 *                 crate (byte 0) and be free (byte 3) for a PUSH, the two
 *                 cells in front (crate-d, crate-2d) must be free, the
 *                 first crate-capable and the second hero-capable (byte 1)
 *                 for a PULL.  FUN_8c10ba30 is then asked; on success the
 *                 grid, entry and both target cells are latched in
 *                 DAT_8c20c3a0..b4 for FUN_8c048de4.
 *   FUN_8c10ba30  idle hero only; the hero->crate bearing snapped to the
 *                 nearest 90 degrees, rejected beyond 20 degrees off the
 *                 axis or 30 degrees off the hero's own yaw; the hero must
 *                 stand within 90 units of crate-d*55; button 2 pressed
 *                 with can_push||can_pull -> state 8, clip CRATE_GRAB, the
 *                 hero walked to crate-d*117 facing the crate, the crate
 *                 latched as the held object (+0x35c).
 *   state-8 tick  (0x8c108c66..0x8c108e94): stick >0.5 with can_push ->
 *                 CRATE_GRAB_PUSH then CRATE_PUSH, which loops while the
 *                 stick is held; at frame 1 of every loop FUN_8c048de4
 *                 commits the cell and the crate slides 110 units over the
 *                 clip (0x8c1090f6: 1/N per frame along the snapped yaw);
 *                 when the stick is released CRATE_GRAB_PUSH plays back
 *                 to the grab pose.  The pull side mirrors it with
 *                 CRATE_GRAB_PULL / CRATE_PULL.  Button 2 in the grab
 *                 pose lets go (0x8c1091fa).
 *
 * Port differences, stated: the walk to the grab point is a short blend
 * instead of the DC's approach mode 5; the slide length is the grid's own
 * cell size (the ROM hard-codes 110, which all but two grids use); the
 * hero's root motion is not applied, so he is kept at crate-d*117.
 */
#ifndef CRATE_PUSH_H
#define CRATE_PUSH_H

#include "object.h"

/* Once per frame while the hero exists.  (mx, mz) = the movement input in
 * world XZ (unit length or zero), `action` = button 2 edge.  Returns 1
 * while the module owns the hero (no WASD, no STAND/RUN switch). */
int  crate_push_tick(GameObject *hero, float dt, float mx, float mz, int action);

int  crate_push_active(void);
/* 1 while the climb clip carries the hero's height (no ground snap). */
int  crate_push_climbing(void);
/* (1698) what the climb has already put into pos[1], to take off clip's HGT_ */
float crate_push_clip_rise(const GameObject *o, int clip);
/* The crate in the hero's hands (+0x35c), NULL when none: not a wall for
 * him while he pushes it (the DC's held object is exempt too). */
const GameObject *crate_push_held(void);

/* Level teardown / Continue. */
void crate_push_reset(void);

#endif /* CRATE_PUSH_H */
