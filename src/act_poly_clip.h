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

#include "act_loader.h"

/* FUN_8c045092 + FUN_8c045288: the polygon descends the tree from node
 * `ni`, split at every straddled plane, dropped where it lies IN a plane
 * (class 2); in a leaf with flag_a (bit &2, no category mask) every leaf
 * polygon whose plane holds a fragment corner within 0.01 is a contact
 * (duplicates as in the ROM).  Returns the contact count, polygon indices
 * in idx[]. */
int actp_tree_contacts(const ActTree *t, int ni, const ActPoly *poly, int *idx, int max);

#endif
