/* hero_action.h -- (1042) the scripted hero actions, hero state 6/7.
 *
 * Ground truth, todo.md (1041): FUN_8c10b000 (the start, called by
 * API[246]..[253]) and the state 6/7 body 0x8c108636..0x8c108bfc.  The
 * hero walks to an approach point in front of the target, turns to the
 * action's angle, plays the action's clip, and at one frame of it the
 * requesting script gets event 0x0f (the target as arg0); a second
 * position, when given, is where he is set at that frame (through a door),
 * under a fade when the action has a duration.
 *
 *   mode 0  PICK_MID (51)          mode 1  PICK_HIGH/MID/LOW by height
 *   mode 2,3 OPEN_DOOR_ONE (53)    mode 4  OPEN_DOOR_WHEEL (54)
 *   mode 5  CLIMB_LADDER (49)
 *
 * HH_HERO_ACTION=0 turns it off: the caller then falls back to the old
 * port behaviour (only the completion event). */
#ifndef HERO_ACTION_H
#define HERO_ACTION_H

struct GameObject;

#define HERO_ANGLE_ANY (-99999.0f)

int  hero_action_enabled(void);
/* (1929) 1 = the last start was turned down by one of the ROM's own gates: on the DC
 * nothing happens then, no event either -- the player presses again */
int  hero_action_refused(void);

/* FUN_8c10b000.  pos_a: the target point the approach is built from;
 * pos_b: where he is put at the report frame, or NULL.  angle in DEGREES
 * or HERO_ANGLE_ANY.  `script` is opaque here and handed back to the done
 * callback with `obj`.  Returns 1 when accepted, 0 when a gate refused. */
int  hero_action_start(struct GameObject *hero, const float pos_a[3], const float *pos_b,
                       int obj, float angle_deg, void *script, int scheme, int mode, int duration);

/* One render frame; returns 1 while the action owns the hero (the caller
 * then skips its own movement). */
int  hero_action_tick(struct GameObject *hero, float dt);

int  hero_action_active(void);
int  hero_action_no_collision(void);   /* Held+0x1e3 == 0: door and ladder clips */
void hero_action_reset(void);

/* Event 0x0f to `script` with `obj`; set by asb_api.c. */
void hero_action_set_done_cb(void (*cb)(void *script, int obj));

#endif
