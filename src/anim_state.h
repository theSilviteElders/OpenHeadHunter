#ifndef HH_ANIM_STATE_H
#define HH_ANIM_STATE_H

#include "object.h"
#include "aad_loader.h"

/* (688) The .AAD blend graph -- FUN_8c0204e8, behind API[81] (and [174]).
 *
 * An object's animation record (obj+0x1a0, s16 fields) holds [1] the
 * current STAT node, [2] the current clip, and a queue ([6] count, [7]
 * head, [8] tail, [10] the ring) the clip player drains one clip at a
 * time.  A STAT node (16 bytes at runtime: flags, count/ptr A, count/ptr
 * B) is a state: list A = the clips that ARE the state, in order; list B
 * = the clips to play on the way out of it.  An A entry with bits 0x8002
 * is a marker followed by two numbers (a loop range); the walker steps
 * over the pair.
 *
 * transition(obj, target), read from the decompile:
 *   - same node: nothing.
 *   - no current node, or target.flags & 4, or current.flags & 8: the
 *     queue is dropped ([3] = -1, [6] = 0, [7] = [8]).
 *   - otherwise: look for the current clip in target.A (index i); then
 *     walk current.B from 0 (from 1 when B[0] is the current clip; from
 *     the end when the clip was found in target.A) and queue each exit
 *     clip that target.A does not contain, stopping at the first it does
 *     contain -- unless current.flags & 8.
 *   - then queue target.A after i (all of it when i = -1; from before a
 *     marker when i sat right behind one), and [2] = the last queued clip,
 *     [1] = target.
 *
 * Port: the queue lives here per object; the clips are the ones
 * agd_attach_manifest_clips() hung on the object in manifest order (found
 * by NAME, so a missing .AOA cannot shift them).  A queued clip plays once
 * and holds (anim_once); a marker makes the clip before it loop.  Each
 * corpus consumer -- DISPENSER (Leila), GATEBOM_BA, CS_GASSTAION_GASBODY,
 * BOMBCASE_HIGH -- has one clip per state and no markers. */

/* API[82]: the manifest FUN_8c0209a8 hangs on the type descriptor (+0x44)
 * -- the nodes for objects spawned by type (API[14]); copied. */
void anim_state_register(int type, int space, const AadManifest *m);
/* (704) a manifest parsed elsewhere, keyed by its archive path */
void anim_state_register_path(const char *aad_path, const AadManifest *m);
int  anim_state_transition(GameObject *obj, int state);   /* 1 = something queued */
void anim_state_tick(void);                                /* per frame: drain the queues */
void anim_state_forget(GameObject *obj);                   /* object gone */
void anim_state_reset(void);                               /* level teardown */
/* (1325) rec+0x1c, FUN_8c0207e0: cues of `obj` go to `fn` (NULL = off) */
void anim_state_set_cue_callback(GameObject *obj, void (*fn)(GameObject *, int));

#endif /* HH_ANIM_STATE_H */
