/* act_poly_clip.h -- (1293) the ROM's small polygon library used by the
 * vehicle collision (FUN_8c044854 -> FUN_8c045092): a polygon is
 * {count, points}; FUN_8c0a0544 classifies it against a plane n.p + d
 * (0 all in front, 1 all behind, 2 all within +-0.001, 3 both),
 * FUN_8c0a08ec clips it to the front side.  Bench: recomp t_pclip. */
#ifndef ACT_POLY_CLIP_H
#define ACT_POLY_CLIP_H

#define ACTP_MAX 64

typedef struct { int n; float p[ACTP_MAX][3]; } ActPoly;

int  actp_classify(const ActPoly *poly, const float pl[4]);   /* FUN_8c0a0544 */
void actp_clip_front(ActPoly *poly, const float pl[4]);       /* FUN_8c0a08ec */

#endif
