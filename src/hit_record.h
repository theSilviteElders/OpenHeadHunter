#ifndef HH_HIT_RECORD_H
#define HH_HIT_RECORD_H

#include <stdint.h>

/* (776) The record that rides along with script event 0x1d ("hit") as
 * its EVENT_ARG 1 -- the reason every destructible prop in the game reacts
 * to damage at all.
 *
 * GROUND TRUTH.  Both DC producers build the same three words on their
 * stack and pass the ADDRESS as the event's second argument:
 *
 *   FUN_8c0d8410 (projectile hit, object with collider bit 0x1000/0x2000):
 *       rec+0 = 1                           kind: a shot
 *       rec+4 = *(descriptor + 8)           the projectile's damage
 *       rec+8 = shooter's object (or the hero's, _DAT_8c2e1a38)
 *       for each script in obj+0x18c (count obj+0x1e0):
 *           FUN_8c0dc278(script, 0x1d, obj, &rec)
 *       FUN_8c0dc7e4(-2, 0x1d, obj, &rec)
 *   FUN_8c06fd20 (API[206]'s blast, per object in range):
 *       rec+0 = 0                           kind: a blast
 *       rec+4 = the damage at that object's distance
 *       rec+8 = the blast's source
 *
 * And the three script-facing readers are the three getters that sit next
 * to each other in the API table, each one `*(T *)(arg + off)`:
 *
 *   API[526] FUN_8c0297f8 -> FUN_8c04bf12   +0  int    kind
 *   API[527] FUN_8c02982c                   +4  float  damage
 *   API[528] FUN_8c029860 -> FUN_8c04bee8   +8  int    source
 *
 * Counted over the corpus (duplicates removed): all 56 CALL_API 527 sites
 * sit in an event-0x1d handler, always as `EVENT_ARG 1; CALL_API 527;
 * FLT_SUB` against a local health value -- `health -= damage`.
 *
 * The port's event arguments are plain 32-bit values, not addresses, so a
 * record lives here and the event carries a tagged handle to it. */

typedef struct {
    int   kind;      /* 0 blast, 1 shot */
    float damage;
    int   source;    /* objman slot of whoever caused it, -1 unknown */
} HitRecord;

enum { HIT_KIND_BLAST = 0, HIT_KIND_SHOT = 1 };

/* Stores a record and returns the handle to pass as EVENT_ARG 1.  A ring
 * of HIT_RECORD_RING entries: a handle stays readable until that many
 * newer records have been made -- far longer than a script needs, since
 * every reader runs inside the event it came with. */
#define HIT_RECORD_RING 64
uint32_t hit_record_make(int kind, float damage, int source);

/* 1 and *out filled when `handle` names a live record, else 0. */
int hit_record_get(uint32_t handle, HitRecord *out);

#endif
