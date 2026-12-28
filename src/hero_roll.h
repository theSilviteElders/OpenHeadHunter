#ifndef HH_HERO_ROLL_H
#define HH_HERO_ROLL_H

/* (1007) Jack rolls -- hero state 3 of FUN_8c103172, off pad key 3 (B).
 *
 * ROM
 * ---
 * Entry, state 0 (0x8c10563e..0x8c1058d6), with ctx+0x188 == 0:
 *   B down, game mode 5, the cooldown ctx+0x204 == 0 and B released since
 *   the last roll (ctx+0x208, set at 0x8c103a02 while B is up) -- or a
 *   roll booked during the crouch transition (ctx+0x20c, 0x8c107690).
 *   Direction from the stick: x < -0.3 -> 37 CROUCH_ROLL_LEFT; x > 0.3 ->
 *   37 mirrored (ctx+0x1a0 = 1: sampled backwards, root motion negated --
 *   (959)); otherwise y >= 0 -> 38 CROUCH_ROLL_FORWARD; pulled back: none.
 * State 3 (0x8c107b18): the frame steps 1 a tick (FUN_8c100b8c); clip 37
 *   at frame 4 and clip 38 at frame 8 play group 0x1f slot 1
 *   (WalkSounds\BodyFall2, 0.3, to 1000); 4 frames before the clip's end:
 *   state 0, cooldown 12 ticks, ctx+0x208 = 0, and ctx+0x1fc = the L
 *   trigger -- held, he comes out of the roll crouched.
 *   In water (G_8c2e2154 == 5): JackFootsJumpWater1 (0.28) with the
 *   thud, and a splash emitter on Jack's model -- (1015).
 * The head point eases to feet + 30 during a roll (FUN_8c0ff998).
 *
 * PORT: the clip's frame by hand (anim_frozen), root motion applied per
 * frame.  Keyboard Z or pad B.  HH_HERO_ROLL=0 = off,
 * HH_ROLL_TEST="<frame>[:<x>:<y>]" presses B once with that stick. */

struct GameObject;

int  hero_roll_tick(struct GameObject *jack, int b_down, float stick_x, float stick_y,
                    int l_held, float dt);
int  hero_roll_active(void);
void hero_roll_abort(struct GameObject *jack);   /* (1877) another action takes ctx+0x198 over */
int  hero_roll_clip(void);        /* 37 sideways, 38 forward, 0 = no roll (ctx+0x194) */
void hero_roll_reset(void);

/* (1953) ctx+0x188, the weight of the body clip over the gait:
 * -0.25 a tick (ctx+0x184, 0x8c107e44) after the roll's end, the clip
 * standing on its last frame (ctx+0x18c steps in state 3 only) while the
 * gait runs underneath.  HH_ROLL_FADE_OLD=1 = alt. */
void  hero_roll_bone(const struct GameObject *o, int slot, float *qx, float *qy, float *qz, float *qw);
float hero_roll_hip(const struct GameObject *o, float h);
float hero_roll_way(void);         /* (1955) the share the gait's way keeps, 1 - weight */
int   hero_roll_keeps_gait(void);   /* rolling or fading: walk and run weight stay */

#endif
