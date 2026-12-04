/* tracer.h -- (1317) the bullet tracers: 30 records of 0x3c bytes at
 * 0x8c2dfe44, read raw off the SH-4:
 *
 *   +0x00 head   +0x0c tail   +0x18 step (the shot's velocity per update)
 *   +0x24 active +0x28 done   +0x2c n (head updates the tail is behind)
 *   +0x30 head alpha  +0x34 tail alpha (both start at 60)  +0x38 first
 *
 *   FUN_8c0f17d4(P, V)  spawn: head = tail = P, step = V, alphas 60, first 1;
 *                       -1 when all 30 are taken.  Called by the projectile
 *                       spawn FUN_8c0d80c8 (when the descriptor's byte +1 is
 *                       set) and by the hit FUN_8c0d8410 for the shot that
 *                       flies on, from the impact point.
 *   FUN_8c0f18f2(i, P)  update, from the integrator FUN_8c0d9380 after a
 *                       step without a hit: head = P, n += 1; the first time
 *                       the tail moves 0.7 of the way to the head
 *                       (FUN_8c0a792c/79e4/78f0, 0x8c0f199c = 0.7).
 *   FUN_8c0f1b08(i)     done = 1 -- the hit (FUN_8c0d8410) and the retiring
 *                       shot (FUN_8c0d9380).
 *   FUN_8c0f17a8()      all inactive -- pool reset FUN_8c0d7a34, level
 *                       teardown FUN_8c094e6c.
 *   FUN_8c0f19a8()      tick + draw, every frame from FUN_8c04dc12:
 *       flying:  n < 6 -> tail alpha -= 12 while > 0;
 *                else  -> tail += step, tail alpha = 0, n -= 1
 *       done:    n == 0 -> inactive; else tail alpha 0 -> tail += step,
 *                n -= 1; both alphas -= 12 while > 0
 *       FUN_8c017230(2.0, head, tail, alpha<<24 | 0xffff66,
 *                    alpha<<24 | 0xffffff, 0): a line 2 wide, pale yellow
 *                    at the head to white at the tail; with the night
 *                    goggles (DAT_8c147b54) both & 0xff00ff00 (green).
 */
#ifndef HH_TRACER_H
#define HH_TRACER_H

int  tracer_spawn(const float head[3], const float step[3]);   /* index or -1 */
void tracer_update(int i, const float head[3]);
void tracer_finish(int i);
void tracer_kill(int i);         /* port-only: drop at once (hero rows without a trail) */
void tracer_reset(void);
void tracer_draw(void);          /* tick + draw, once per rendered frame */
int  tracer_enabled(void);       /* HH_TRACER=0 = none (the port before 1317) */
int  tracer_active_count(void);

#endif
