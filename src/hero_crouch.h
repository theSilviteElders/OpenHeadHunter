#ifndef HH_HERO_CROUCH_H
#define HH_HERO_CROUCH_H

/* (1006) Jack crouches -- hero state 1 of FUN_8c103172 and the crouch
 * flag ctx+0x1fc.
 *
 * ROM
 * ---
 * Input: FUN_8c08d910(pad, 1) -- the L TRIGGER, held (0x8c1035f4 -> the
 * local r15+0x70).  Pad key 3 (B) is the ROLL, state 3 (CROUCH_ROLL_LEFT/
 * _FORWARD), not the crouch as (727) said.
 * State 0 (0x8c1053a8..0x8c105502), with ctx+0x188 == 0:
 *   held, standing   -> state 1: clip 24 CROUCH, frame 0, direction +1,
 *                       ctx+0x184 = 0.5 (a blend speed, NOT the frame rate:
 *                       FUN_8c100b8c steps the frame by 1 a tick);
 *                       sound cache slot 0 (0.2, 1000)
 *   released, crouched -> state 1: clip 24 from its last frame, direction -1;
 *                       sound slot 1 (0.3, 1000)
 * State 1 (0x8c107554): still held -> the clip advances (FUN_8c100b8c);
 *   at frame count-2: state 0, ctx+0x1fc = 1.  Not held -> the frame goes
 *   back one per tick; at frame 1: state 0, ctx+0x1fc = 0.  B during state 1
 *   books the roll (ctx+0x20c).
 * While ctx+0x1fc:
 *   no run ramp (0x8c104e30), the turn step * 0.5 (0x8c1072da) and the
 *   steer turn 4 instead of 6 degrees a frame (0x8c1046ec);
 *   the aim steadiness target is 1.0 (FUN_8c0ff514);
 *   the head point ctx+0x60 eases to feet + 30 instead of + 80, 0.3 a tick
 *   (FUN_8c0ff998 / FUN_8c0ffb96);
 *   a throw is CROUCH_THROW (clip 39), a mine CROUCH_ADAPT_MINE.
 *
 * PORT: the transition drives the clip's frame by hand (anim_frozen) and
 * holds locomotion; the caller picks CROUCH_STAND / CROUCH_WALK while
 * crouched.  Keyboard X or the L trigger.  HH_HERO_CROUCH=0 = off. */

struct GameObject;

/* Every hero tick with the button's level.  Returns 1 while the
 * transition runs (the caller does not move Jack then). */
int   hero_crouch_tick(struct GameObject *jack, int held, float dt);
/* (1845) ctx+0x2a0: the mine keeps him down like the held key (0x8c1076a2) */
void  hero_crouch_hold(int on);
/* (1842) the held key as the ROM uses it (r15+0x70).  Crouched with the gun up
 * (ctx+0xfc > 0.5) or his back to a wall (ctx+0x328 != 0), a FULL stick for two
 * ticks (ctx+0x21c) drops it: he gets up and moves, and crouches again when the
 * stick comes back (0x8c103bfe..0x8c103d08).  The stick must have been neutral
 * once since the key went down (ctx+0x210; 0x8c103666, 0x8c103c14); not while
 * peeking (ctx+0x158); at a wall's end only the full push AWAY from it counts
 * (0x8c103c9a..0x8c103ce0).  side = the body-relative share, right > 0, mag =
 * 0..1.  HH_CROUCH_RISE_OLD=1 = alt (he stayed down). */
int   hero_crouch_key(int held, float mag, float side, float aim, float wall, int wall_side, int peek, float dt);
int   hero_crouch_active(void);       /* ctx+0x1fc */
float hero_crouch_head_height(void);
void  hero_crouch_need_neutral(void);   /* (1871) ctx+0x210 = 0 */  /* ctx+0x60 - feet: 80 .. 30 */
void  hero_crouch_reset(void);
/* (1007) state 1 running; and the roll's end writes ctx+0x1fc directly */
int   hero_crouch_busy(void);
void  hero_crouch_set(int crouched);

/* (1705) ctx+0x50 / the object matrix is the hero's HIP, not his feet:
 * ground + 97.6 standing, + 40.6 crouched (measured live, (1277)/(1374)).
 * HH_HERO_HIP_OLD=1 = 0, the feet, for the users of (1705). */
float hero_hip_height(void);

#endif
