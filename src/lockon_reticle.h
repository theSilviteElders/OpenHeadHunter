/* lockon_reticle.h -- (1320) the lock-on reticle, FUN_8c07bea0 (motion) and
 * FUN_8c07c896 / FUN_8c07c7b0 / FUN_8c07c19c (draw); see lockon_reticle.c. */
#ifndef HH_LOCKON_RETICLE_H
#define HH_LOCKON_RETICLE_H

void lockon_reticle_init(void);      /* registers the overlay hook once */
void lockon_reticle_reset(void);     /* level change */
void lockon_reticle_tick(float dt);  /* once per frame, after the hero tick */

#endif
