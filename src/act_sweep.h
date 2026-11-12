/* act_sweep.h -- (1279) the ROM's swept sphere, world-agnostic.
 *
 * FUN_8c044380 (move: target clear -> take it; touching at `from` -> stay;
 * else bisect to <= 0.1 and collect the contacts at the blocked end) and
 * FUN_8c0444e2 (slide along one contact whose slide direction no other
 * contact opposes).  The world is two callbacks, so the same code runs in
 * the game (hero_body.c: _col tree + COLS hulls) and on the test bench
 * (recomp/bench: tree only, against the ROM's own FUN_8c0444e2). */
#ifndef ACT_SWEEP_H
#define ACT_SWEEP_H

#define ACT_SWEEP_MAXC 128

typedef struct { float v[32][3]; int n; } ActSweepPoly;   /* ACT_MAX_POLY_VERTS; (1279) was 8 -- polygons with up to 11 corners exist (E1_ANGELA_INDOOR) */

typedef struct {
    int (*touches)(void *u, const float c[3]);                               /* FUN_8c044312 */
    int (*contacts)(void *u, const float c[3], ActSweepPoly *out, int max);   /* FUN_8c043e70 + FUN_8c0405e4 */
    void *u;
} ActSweepWorld;

/* FUN_8c044380; contacts/nc may be NULL (collect = 0) */
void act_sweep_move(const ActSweepWorld *w, const float from[3], const float to[3], float out[3],
                    ActSweepPoly *contacts, int *nc);
/* FUN_8c0444e2; *slid = 1 when the slide move ran */
void act_sweep_slide(const ActSweepWorld *w, const float from[3], const float to[3], float out[3], int *slid);

#endif
