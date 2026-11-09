/* dc_rng.c -- see dc_rng.h (1211) */
#include "dc_rng.h"

static uint32_t s_state = DC_RNG_LEVEL_SEED;

void     dc_srand(uint32_t seed) { s_state = seed; }
uint32_t dc_rng_state(void)      { return s_state; }

int32_t dc_lcg(void)
{
    int32_t s  = (int32_t)s_state;
    int32_t hi = s / 127773, lo = s % 127773;            /* __divls / __modls */
    int32_t t  = (int32_t)(48271u * (uint32_t)lo - 2836u * (uint32_t)hi);   /* mul.l, 32 bit */
    s_state = (uint32_t)(t > 0 ? t : (int32_t)((uint32_t)t + 0x7fffffffu));
    return (int32_t)s_state;
}

int dc_rand_range(int lo, int hi)
{
    if (hi <= lo) return lo;
    return dc_lcg() % (hi - lo + 1) + lo;
}

float dc_frand(void) { return (float)dc_lcg() / 2147483648.0f; }
