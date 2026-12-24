/* hero_fuzz.h -- (1876) random pad input and a watchdog over the hero.
 * HH_FUZZ="<seed>[:<from frame>]" presses stick, L, R, A, B, X, Y and the
 * reload key at random (kamui2.c calls hero_fuzz_pad after the real pad);
 * HH_HERO_WATCH=1 (on with HH_FUZZ) reports states that must not last. */
#ifndef HERO_FUZZ_H
#define HERO_FUZZ_H
#include <stdint.h>
struct GameObject;
int  hero_fuzz_pad(long frame, float *lx, float *ly, float *tl, float *tr, uint32_t *buttons);
void hero_watch_tick(const struct GameObject *hero, int sim);
/* the same for the enemies, HH_ENEMY_WATCH=1 (on with HH_FUZZ) */
void enemy_watch_tick(int sim);
void enemy_watch_reset(void);
void obj_dump_tick(void);
#endif
