/* hero_turn.h -- (718) how the hero's body turns, and where his steer
 * value comes from.
 *
 * Ground truth, hand-decoded from 1ST_READ.BIN (the hero controller
 * FUN_8c103172, its tail 0x8c106ee8-0x8c1073a6; Ghidra's C for this
 * region is CONCAT44 noise):
 *
 *   ctx+0x88  the body yaw, ctx+0x8c its value at the start of the frame
 *             (copied at 0x8c106d64), ctx+0x388 the TARGET yaw.
 *
 *   The target (0x8c107064-0x8c10719a): with the stick pushed
 *   (magnitude >= 0.1) and not running, ctx+0x388 = the camera-relative
 *   stick direction FUN_8c102d6a; released and not running, it snaps to
 *   the current yaw (he stops turning); released while running it is
 *   KEPT, so he keeps running the way he was.  A lock-on target
 *   (ctx+0x290 != 0) overrides it with the yaw to that object
 *   (ctx+0x240).
 *
 *   The turn (0x8c1071c0-0x8c107318): err = wrap(target - yaw), then
 *   step = 0.16 * G * err, * 4 while locked on, * 0.5 while CROUCHING
 *   (ctx+0x1fc -- written at the end of hero state 1, clip 24; (1006)
 *   CORRECTED: off the pad's L TRIGGER, key 1, not B -- B is the roll;
 *   hero_crouch.c)
 *   (a mode flag), clamped to +-15 degrees (0.2618) * G, and
 *   yaw += step.  G is the frame time in 30-Hz frames (0x8c147b44).
 *
 *   The forward cap (0x8c1071e0-0x8c10728c): t = 1 - |err| / pi.  For
 *   t > 0.5 (the target within 90 degrees) the forward value ctx+0xe4
 *   is not capped and the second value ctx+0xec is capped to
 *   2 * (t - 0.5); beyond 90 degrees ctx+0xe4 is capped to 2t -- 0 at
 *   180 degrees.  THE HERO STOPS AND PIVOTS instead of running a
 *   circle, and that cap is the whole reason a DC turn looks planted.
 *
 *   The steer value (0x8c10732a-0x8c1073a6): d = wrap(yaw - ctx+0x8c)
 *   divided by 6 degrees (0.10472) * G, clamped to +-1 -- the fraction
 *   of the maximum turn rate actually achieved this frame -- and
 *   ctx+0xe0 += (d - ctx+0xe0) * G * 0.5.  So the steer value the pose
 *   blender and the head look read is DERIVED from the turn, not from
 *   the stick.  (Without the stick, 0x8c106f28 turns the body directly
 *   by ctx+0xe0 * 6 degrees (4 while crouching) per frame instead -- the
 *   second control scheme, ctx+0xb0.)
 *
 * Port: the yaw integrator, the cap and the steer derivation; the
 * lock-on yaw is passed in by the caller (the port has no ctx+0x290). */
#ifndef HERO_TURN_H
#define HERO_TURN_H

/* Body yaw for this frame.  cur_yaw is the hero's yaw now, want_dir the
 * direction he should face (only read when have_dir), lock_yaw a lock-on
 * direction (only read when locked), run the run factor (hero_input.c),
 * g the elapsed time in 30-Hz frames.  Returns the new yaw. */
float hero_turn_tick(float cur_yaw, int have_dir, float want_dir,
                     int locked, float lock_yaw, float run, float g);

/* (1947) X held (virtual key 4): ctx+0xb0 = 0, the SECOND control scheme.
 * The stick's side value (dead zone 0.1, then squared, 0x8c103d56..0x8c103de0)
 * is what ctx+0xe0 runs to by 0.6 * G * rest (0x8c1043fe..), and the body turns
 * by ctx+0xe0 * 6 degrees a tick, 4 crouched (0x8c106f28..0x8c107012), with no
 * regard to camera or lock.  side > 0 = right.  Returns the new yaw. */
float hero_turn_tank_tick(float cur_yaw, float side, float g);

/* The derived steer value, -1 (a full-rate turn to the left: the yaw
 * falls, (1949)) .. +1 (right), and the forward cap 0..1 of the last tick. */
float hero_turn_steer(void);
float hero_turn_forward_cap(void);

/* On a teleport or a level load: forget the target and the steer; the
 * next tick adopts the hero's yaw as the target. */
void hero_turn_reset(void);

/* (1854) while he crouches down, gets up or rolls (clips 24, 37, 38 with a weight,
 * no wall contact) the body goes on turning to the REMEMBERED direction
 * ctx+0x388 -- with a lock and the gun up to the target -- by 0.32 of the rest a
 * tick, at most 15 degrees (0x8c10997c..0x8c109a62).  So a roll begun in the
 * middle of a turn ends up where the stick pointed.  HH_ROLL_TURN_OLD=1 = alt.
 * Returns the new yaw; steer decays as with no turn of his own. */
int   hero_turn_action_on(void);
float hero_turn_action_tick(float cur_yaw, int locked, float lock_yaw, float g);

/* (1848) HE LEANS INTO THE BEND, ctx+0x90 (0x8c109e8a..0x8c10a08e): while the
 * forward value ctx+0xe4 is over 0.7,
 *   target = steer * 5 deg * (fwd - 0.7) / 0.3 * (1 + 1.5 * run) * (1 - body
 *   action weight), i.e. 12.5 degrees at a full run in a full turn;
 * a middle value follows it by at most 1 degree a tick and ctx+0x90 that one by
 * 0.4 (FUN_8c0feff8).  FUN_8c09a85a rolls him about his own length axis, and
 * the pelvis moves aside by sin(change) * height: the feet stay where they are
 * -- in the port simply rot[2], its origin being the feet.
 * Returns the roll (> 0 = to his right).  HH_HERO_LEAN=0 = alt. */
float hero_turn_lean_tick(float fwd, float run, float action, float g);

#endif
