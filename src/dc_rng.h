/* dc_rng.h -- the game's random number generator, bit-exact (1211).
 *
 * FUN_8c0b6c4c (state 0x8c25c208): Park-Miller by Schrage's method, but with
 * MIXED constants -- multiplier 48271 with q = 127773, r = 2836 (the
 * decomposition of 16807).  So the sequence is not MINSTD: from seed 1 it runs
 * 48271, 182605792, 873272781, ...  Checked against the recompiled ROM in
 * recomp/bench (todo 1210/1211).
 *
 * FUN_8c0b6cc4(lo, hi): lo when hi <= lo, else lcg() % (hi - lo + 1) + lo --
 * hi is INCLUDED.  FUN_8c0b6d16: lcg() / 2147483648.0f.
 * FUN_8c0b6c14(seed): sets the state; FUN_8c094e6c seeds 12345 at level start. */
#ifndef DC_RNG_H
#define DC_RNG_H
#include <stdint.h>

#define DC_RNG_LEVEL_SEED 12345u

void     dc_srand(uint32_t seed);      /* FUN_8c0b6c14 */
uint32_t dc_rng_state(void);           /* FUN_8c0b6c2a */
int32_t  dc_lcg(void);                 /* FUN_8c0b6c4c */
int      dc_rand_range(int lo, int hi);/* FUN_8c0b6cc4, hi included */
float    dc_frand(void);               /* FUN_8c0b6d16 */
#endif
