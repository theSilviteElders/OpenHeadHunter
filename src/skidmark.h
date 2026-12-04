/* skidmark.h -- (1321) the motorbike's tyre marks: FUN_8c0d0480 (register),
 * FUN_8c0d0628 (add a point), FUN_8c0d0c12 (fade + draw); see skidmark.c. */
#ifndef HH_SKIDMARK_H
#define HH_SKIDMARK_H

int  skidmark_enabled(void);      /* HH_SKIDMARK=0 = none */
void skidmark_reset(void);        /* level change: no mark, not registered */
void skidmark_register(void);     /* FUN_8c095274 mode 6: the bike gets its ring */
void skidmark_add(const float P[3], const float fwd[2], float intensity);   /* one 30-Hz rider tick */
void skidmark_draw(void);         /* fade + draw, once per rendered frame (3D pass) */
int  skidmark_point_count(void);

#endif
