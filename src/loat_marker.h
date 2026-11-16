/* loat_marker.h -- the on-screen look-at markers driven by the AGD LOAT table.
 *
 * The load-time half of the LOAT section lives in `agd_loader.c`
 * (`agd_loat_register_all`, `agd_loat_verify_taken`, ground-truthed from
 * `FUN_8c0c1864` and `FUN_8c025e34`). This file is the other half: the
 * per-frame consumer `FUN_8c082e68`, which walks the same 0x14-byte table at
 * DC `0x8C242200` and draws a pulsing screen-space marker over every point
 * that is enabled, close enough, and on screen.
 *
 * WHAT IS GROUND-TRUTHED (hand-decoded SH-4 -- Ghidra's output for this
 * function is unusable, every float is a `CONCAT44`/`in_FPSCR_SZ` pair):
 *
 *   - the global blink oscillator at 0x8c14b728 (phase) / 0x8c14b72c (step):
 *     `phase += step; if (phase > 0.9) step = -0.1; else if (0.09 > phase)
 *     step = 0.09;` -- a ping-pong, evaluated once per frame, not per point.
 *   - a point whose bank-0x30 flag is clear gets `runtime = 1.0` and is
 *     skipped (0x8c082ebc).
 *   - the distance cull: `FUN_8c0114d2` is `fipr fv0,fv0` with fr3 zeroed,
 *     i.e. LENGTH SQUARED, compared against the literal 250000.0 at
 *     0x8c082f60 -- a 500-unit radius. Out of range -> `runtime = 1.0`, skip.
 *   - the point is nudged 10.0 units toward the view object before
 *     projecting: `FUN_8c0a792c` is vec3 `a -= b`, `FUN_8c0114e0` normalises
 *     to the length in fr4 (10.0, literal at 0x8c082ffc), `FUN_8c0a78f0` is
 *     `a += b`.
 *   - the on-screen test is against a literal 640x480 (0x8c083008/0x8c08300c),
 *     rejecting to `runtime = 1.0`.
 *   - the visibility gate `_DAT_8c2e1b10 > 0` FADES THE MARKERS OUT, it does
 *     not switch them on: in that branch `runtime` ramps up by 0.05/frame and
 *     drawing stops once it reaches 1.0; in the other branch `runtime` ramps
 *     back down to 0 and the marker keeps drawing. `FUN_8c09e178` reads the
 *     same global as `game_mode() == 5 && gate > 0`, which is the gadget
 *     wheel -- so it is a suppressor, not an enable.
 *   - the two easing curves are cosine: `FUN_8c082ca0(x) = 0.5*(1-cos(pi*x))`
 *     and `FUN_8c082cce(x) = 1-cos(pi/2*x)` (both via `FUN_8c1243b8`, the
 *     errno-checking `cos` wrapper around `FUN_8c1264d0`).
 *   - alpha byte `= (int)(95.0*wave + 160.0)`, i.e. 160..255, written to
 *     `template+4` -- a field `FUN_8c0c57ec` also tests for zero and bails on,
 *     so it is both the alpha and the draw gate.
 *   - size `= (0.1*wave + 0.7) * K/z`, then divided by `4*fade + 1`.
 *
 * WHAT IS NOT. `FUN_8c0c57ec` draws a sprite template reached through
 * `*(*(*(0x8c2443f4)+4)+8)`; the template's own vertex extents were not
 * chased, so the DC's `K/z` perspective factor is reproduced from this port's
 * own camera and the template extent is folded into one named constant here
 * (`LOAT_MARKER_WORLD_SIZE`). The marker's actual artwork is likewise a
 * stand-in: brackets plus a centre dot, not the DC's sprite. Everything that
 * governs WHICH points draw, WHEN, and with what alpha/size ratio is the
 * DC's; what they look like is not.
 */

#ifndef HH_LOAT_MARKER_H
#define HH_LOAT_MARKER_H

/* Installs the per-frame overlay hook. Idempotent; called from
 * agd_loat_register_all() so the markers appear with the table that feeds
 * them. */
void loat_marker_init(void);
void loat_marker_shutdown(void);

/* The DC's `_DAT_8c2e1b10 > 0` gate. Non-zero fades every marker out over
 * 20 frames and then stops drawing; zero fades them back in. This port has
 * no game-mode system to drive it yet, so it defaults to 0 and this setter
 * is the seam for whoever adds one. */
void loat_marker_set_suppressed(int on);
int  loat_marker_suppressed(void);

/* How many markers the last frame actually drew -- used by the self-test and
 * the debug overlay. */
int  loat_marker_drawn_count(void);

/* (1320) world -> DC 640x480 through the active camera; 0 = behind the eye */
int loat_project_dc(const float p[3], float *sx, float *sy);

#endif /* HH_LOAT_MARKER_H */
