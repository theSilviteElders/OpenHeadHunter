/* head_look.h -- (717) the hero's "Dynamic Head": where Jack looks.
 *
 * Ground truth, hand-decoded from 1ST_READ.BIN (Ghidra's C for these is
 * CONCAT44 noise):
 *
 *   FUN_8c110804(ctx, mode, payload) -- the setter API[244] and the LOAT
 *   consumer call: only when the mode CHANGES (ctx+0x2a8): 1 = copy a
 *   world point into ctx+0x2b0, 2/3 = keep a pointer (a point / an
 *   object) in ctx+0x2ac, 4 = zero the idle counter ctx+0x2c4 (re-roll
 *   the idle glance), 0 = off.  Every script call site on cd1 passes the
 *   wrapper's mode 3 = selector 4.
 *
 *   FUN_8c07ba44(ctx) -- the LOAT look-at consumer, called from the hero
 *   controller (0x8c1036fc) every frame: for every enabled point of the
 *   AGD LOAT table (0x8c242200, bank-0x30 flag) within its own radius
 *   (record +0xc = radius squared) of the head (ctx+0x50), with a free
 *   line of sight (FUN_8c046e96 against the _col tree, mode 1) and inside
 *   a 70-degree cone (|pitch| and |yaw - body yaw + pi| <= 1.2217), the
 *   nearest wins -> selector 1 with that point; none -> selector 0.  A
 *   frame counter since the last pad input (0x8c246134, FUN_8c08d770)
 *   reaching 240 (200 on a 50-Hz cable) parks the current selector and
 *   payload in 0x8c14b6f8/0x8c243600 and asks for the idle glance
 *   (selector 4); the first input (counter 0) restores them.
 *
 *   FUN_8c1108de(ctx) -- the per-frame solver (called twice from the
 *   controller, 0x8c106590 / 0x8c1075c2, after the clip evaluation
 *   FUN_8c07eb2c).  Base pitch in degrees: 5 + 10 * forward (ctx+0xe4),
 *   += transition * (30 - it), += run factor * (0 - it) -- upright and
 *   still 5, walking 15, running 0 -- then * -pi/180.  A yaw lean from the
 *   steer value ctx+0xe0 and the side value ctx+0xe8: 55 degrees
 *   (0.9599) scaled by the side value, * (1 - 0.5 forward) * (1 - 0.8
 *   run); walking backwards (forward < -0.5) turns the head 55 * (1 -
 *   0.5 |steer|) over a shoulder picked from the steer sign or a random
 *   bit (ctx+0x2bc).  Selector 1/2/3: head = object position + 80, the
 *   angles to the target via FUN_8c098b88, yaw relative to the body
 *   (+ pi), both rejected outside 70 degrees, else pitch clamped to +-30
 *   (0.5236) and yaw to +-35 (0.6109); final pitch = base - pitch to
 *   target.  Selector 4, only while |steer| < 0.2: when the counter
 *   ctx+0x2c4 hits 0 it is re-armed to 60 + rand * 30 frames and a new
 *   pitch = base + rand * 40 - 20 degrees is drawn (ctx+0x2c8; the yaw
 *   half, ctx+0x2cc, is drawn on a random bit as rand * 160 - 80 degrees,
 *   0x8c110f34, (1836)), the blend ctx+0x2c0 rises
 *   by 0.1 per frame and the head eases with 0.04 * blend per frame.
 *   Blend weight ctx+0x2a4: rises by 0.1 per frame while anything is
 *   active, decays by 0.1 per frame (under 0.01 = 0) when the selector is
 *   0 and the hero stands still.  The head turns towards the target
 *   quaternion with t = 0.3 per frame, capped at 15 degrees (0.2618) per
 *   frame (angle between the two forward vectors, FUN_8c0114ac /
 *   FUN_8c124170 = acos).
 *
 *   FUN_8c1112a0(pose, ctx) -- the application: with weight ctx+0x2a4
 *   != 0, pose bone 6 (16-byte quaternions, offset 96) = nlerp(bone 6, the
 *   target brought into the bone's own space through the chain of bones
 *   2..6, 1, 0 and the object's rotation, eased weight).  BONE 6 IS THE
 *   HEAD.
 *
 * Port: the selector/LOAT/idle state machine and the angle solver are the
 * DC's; the quaternion chain is replaced by a pitch/yaw pair applied to
 * bone slot 6 in object.c (see head_look_bone_rotation()). */
#ifndef HEAD_LOOK_H
#define HEAD_LOOK_H

struct GameObject;

/* FUN_8c110804: mode 0 off, 1 world point, 2 pointer to a point,
 * 3 object handle, 4 re-roll the idle glance. */
void head_look_set_mode(int mode, const float *point, int obj_handle);
void head_look_reset(void);

/* One frame (FUN_8c07ba44 + FUN_8c1108de): feet = the hero's position,
 * body_yaw his rotation, forward/side the movement relative to the body
 * (-1..1), steer the turn input, run the run factor, g the elapsed time in
 * 30-Hz frames, had_input whether the pad did anything this frame. */
void head_look_tick(const float feet[3], float body_yaw, float forward, float side,
                    float steer, float run, float g, int had_input);

/* The current head rotation relative to the body (radians; pitch > 0 =
 * down, yaw > 0 = to the hero's left in this port's yaw sense) and its
 * blend weight. Returns 0 when the head is not overridden. */
/* (1857) 0x8c10625a..0x8c10626c: a body action coming in (death, fall, roll, hit;
 * all but clip 24 CROUCH) halves the weight a tick.  1 = it does, no look now.
 * HH_HEAD_ACTION_OLD=1 = alt. */
int head_look_body_action(const struct GameObject *hero, int action, float g);
int head_look_get(float *pitch, float *yaw, float *weight);

/* The bone slot the DC writes (6). */
#define HEAD_LOOK_BONE 6

/* Called by object.c for every bone of the player: rotates the keyframe
 * quaternion of slot HEAD_LOOK_BONE by the current head look.  Weak
 * fallback (no-op) lives in object.c's caller-side build. */
void head_look_bone_rotation(const struct GameObject *obj, int slot,
                             float *qx, float *qy, float *qz, float *qw);

#endif
