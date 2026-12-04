/* punch_grid.c -- siehe punch_grid.h. */

#include "punch_grid.h"

static uint32_t g_bits;   /* DAT_8c15143c */

void punch_grid_clear(void) { g_bits = 0; }

int punch_grid_test(int x, int y)
{
    int b = y * 4 + x;
    if (b < 0 || b > 31) return 0;
    return (g_bits >> b) & 1u;
}

void punch_grid_toggle(int x, int y)
{
    int b = y * 4 + x;
    if (b < 0 || b > 31) return;
    if (punch_grid_test(x, y)) g_bits -= 1u << b;
    else                       g_bits += 1u << b;
}

int punch_grid_bit(int i)
{
    if (i < 0 || i > 31) return 0;
    return (g_bits >> i) & 1u;
}

int punch_grid_solved(void) { return g_bits == PUNCH_GRID_SOLUTION; }

uint32_t punch_grid_value(void) { return g_bits; }

void punch_grid_set(uint32_t v) { g_bits = v; }
