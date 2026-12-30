/* act_vehicle.h -- (1297) the ROM's vehicle body against `_col`
 * (FUN_8c044854's sub-step, todo (1290)-(1296)): the 9-point outline in
 * world space, its contacts (actp_tree_contacts), contact records filtered
 * by a polygon-polygon test (FUN_8c03e308), the resolver FUN_8c041114
 * (sum of the record normals -> clamp test -> |v| = 90 -> 10 bisections)
 * and the re-check that rejects the sub-step. */
#ifndef ACT_VEHICLE_H
#define ACT_VEHICLE_H

#include "act_loader.h"
#include "act_poly_clip.h"

typedef struct { float n[3]; float d; ActPoly v; } ActRec;   /* the ROM's 20-byte contact record */

void actv_rec_from_poly(ActRec *r, const ActPoly *p);                     /* FUN_8c03e054 */
int  actv_inside(const ActPoly *poly, const float p[3]);                  /* FUN_8c0a064a */
int  actv_recs_cross(const ActRec *a, const ActRec *b);                   /* FUN_8c03e308 */
/* FUN_8c041114: 1 and out = the resolved translation, or 0 = (0,0,0) */
int  actv_resolve(const ActPoly *hull_world, const float target[3], const ActRec *recs, int n, float out[3]);
/* The contact records of the hull at its place (FUN_8c044854 0x8c044a74..
 * 0x8c044bd4); returns their number */
int  actv_contacts(const ActTree *t, const ActPoly *hull_world, ActRec *recs, int max);
/* One sub-step: the hull placed for `target`; 1 = take `out`, 0 = keep the
 * previous position (the ROM rejects the step) */
int  actv_substep(const ActTree *t, const ActPoly *hull_world, const float target[3], const float step[3], float out[3], int *had_contact);

#endif
