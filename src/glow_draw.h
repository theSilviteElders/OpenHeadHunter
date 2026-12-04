/* glow_draw.h -- (1144) the glow pool's RECEIVERS and its draw.
 *
 * LMAP (ASW inline mesh tag, loader FUN_8c0b9790 -> obj+0x38) is not a
 * static lightmap: it lists, per object, the faces a dynamic glow may fall
 * on -- a plane (4 floats), two UV axes and strips of the object's own POIN
 * vertices.  The model renderer (0x8c0c577c) hands every object carrying
 * one to FUN_8c095ba8, which runs over the ten glow-pool slots
 * (glow_pool.h) and draws each overlapping slot through FUN_8c010e1e: per
 * face, d = plane . (slot pos, 1); lit for -200 < d <= radius; alpha =
 * value * (1 - t); UV = 0.5 + uv_scale * ((P - Q) . U, (P - Q) . V), Q the
 * slot projected on the plane (glow_project / glow_project_uv).
 *
 * The DC draws ASW vertices as they stand in the file (no object matrix,
 * todo (364)), and the slot position is a world position, so the raw POIN
 * values ARE world coordinates -- this module keeps its own copy of them
 * and draws in world space from the post-render hook, like decal.c.
 * HH_GLOW_DRAW=0 = off; HH_GLOW_TRACE=1 prints what was drawn. */
#ifndef HH_GLOW_DRAW_H
#define HH_GLOW_DRAW_H

#include <stdint.h>

/* A new level: forget every receiver. */
void glow_recv_reset(void);

/* One object's LMAP block: `lmap` points behind the tag (at the u16
 * entry count), `len` bytes long; `raw` the object's POIN exactly as in the
 * file (x, y, z per vertex), `nraw` vertices.  Returns the faces kept. */
int glow_recv_add(const uint8_t *lmap, int len, const float *raw, int nraw);

int glow_recv_count(void);

/* Draw every active glow slot onto the receivers it reaches. */
void glow_draw(void);

#endif
