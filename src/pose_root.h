/* pose_root.h -- (1106) objects in the pose path carry their clip's root
 * motion.
 *
 * Ground truth: the object tick 0x8c0f23a6..0x8c0f2536 takes, for an
 * object with obj+0x1e5 == 2 (the pose path -- API[34], API[83] variant
 * != 0, API[84](2), the cutscene start), the clip obj+0x1d8 at frame
 * obj+0x1da; FUN_8c020296 reads the clip's POS2 track (clip+0x10, decoded
 * by FUN_8c020158), and FUN_8c011130 / FUN_8c01139a / FUN_8c0110ca
 * multiply that translation onto the OBJECT'S OWN MATRIX (obj+8).  The
 * collision hulls hang on that matrix too (FUN_8c03fef8), so the move is
 * real: S22_GS's garage door parts rise (up to 300), the lab's secret
 * shelf slides 167, the ship's containers 768.  Only the hero rebuilds his
 * matrix from his position every frame (state 6 writes the position as
 * well, 0x8c0f2446); cutscene actors are acm_play.c's.
 *
 * Port: per frame, after the clip clock advanced, the POS2 slot-0 deltas
 * of the frames passed go onto obj->pos in the object's own axes
 * (root_motion.h), all three axes -- objects have no gravity.  Hero,
 * enemies and the running cutscene's actors are left out.
 * HH_POSE_ROOT=0 = alt; HH_POSE_ROOT_TRACE=1 prints each move. */
#ifndef POSE_ROOT_H
#define POSE_ROOT_H
#include "object.h"

void pose_root_tick(GameObject *obj, int slot);
/* HH_POSE_TEST probe; call for every object before the static skip */
void pose_root_test(GameObject *obj, int slot);

#endif
