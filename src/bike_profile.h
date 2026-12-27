/* bike_profile.h -- (1306) the DC's ground PROFILE under a bike wheel.
 *
 * FUN_8c0798b0(A, B) cuts the GBSP ground along the segment A->B into a 2D
 * polyline (s along A->B, y), FUN_8c078de0 walks the segment through the 2D
 * GBSP tree, FUN_8c079552 picks the layer, FUN_8c07937e appends points, and
 * FUN_8c0f9058 rests a wheel circle of radius r on the polyline.  See
 * todo.md (1305)/(1306).  Checked against the ROM by recomp t_prof. */
#ifndef HH_BIKE_PROFILE_H
#define HH_BIKE_PROFILE_H

#include <stdint.h>

/* One GBSP node as the ROM keeps it (24 bytes at *0x8c2402dc): plane in XZ
 * (d = p0*x + p1*z + p2), count -1 = inner node, else a leaf listing
 * `count` ground-triangle indices. */
typedef struct {
    float p[3];
    int   left, right;          /* +0x14 (d >= 0), +0x16 (d < 0) */
    int   count;                /* +0x0c */
    const uint16_t *tris;       /* +0x10 */
} BpNode;

/* The three corners of ground triangle `tri` (in the ROM's order v0, v1,
 * v2) and its surface; 0 = no such triangle. */
typedef int (*BpTriFn)(int tri, float v[3][3], int *surface, void *ctx);

#define BP_MAX_POINTS 64        /* 0x8c240308..0x8c240507, 8 bytes each */
#define BP_MAX_PIECES 340

typedef struct {
    int   n;
    float s[BP_MAX_POINTS + 4], y[BP_MAX_POINTS + 4];
    int   surface;              /* G_8c240300 after the walk */
    float len;                  /* |A->B| in s (the ROM's S[0x50]) */
} BpProfile;

/* FUN_8c0798b0(A, B).  Returns the point count. */
int   bprof_build(const BpNode *nodes, int nnodes, BpTriFn fn, void *ctx,
                  const float A[3], const float B[3], BpProfile *out);
/* s of a world point in the profile's frame (FUN_8c079864). */
float bprof_s(const float A[3], const float B[3], const float p[3]);
/* The circle part of FUN_8c0f9058: wheel centre at s = sc, radius r.
 * Returns the highest ground term, -1e7 when nothing touches. */
float bprof_wheel(const BpProfile *p, float sc, float r);

/* (1933) FUN_8c0f939c(satz, -, &air, r) on the profile's points P0 P1 P2 .. (unit
 * pieces a = P1 - P0, b = P2 - P1), first to last; returns the new speed:
 *   a.y > 0.9            nothing (on a step's face)          0x8c0f93fc
 *   k = b.s a.y - b.y a.s  (> 0 falls away, < 0 rises)       0x8c0f9464
 *   k * v / vmax > 0.1   *air = 1, done                      0x8c0f9476
 *   k < 0, b.y > -0.1:   v *= 1 - k^2; for k < -0.8, a step h = |P2 - P1| high,
 *                        v *= 1 - (h / 2.5 r)^2, 0 above 2.5 r   0x8c0f94a0..0x8c0f9538 */
float bprof_bends(int n, const float *s, const float *y, float r, float v, float vmax, int *air);

/* FUN_8c0f9058 as a whole: the ground term under a wheel at P (world) with
 * the bike matrix's third row `axis` and radius r; -9999999 = none. */
float bprof_ground(const BpNode *nodes, int nnodes, BpTriFn fn, void *ctx,
                   const float axis[3], const float P[3], float r, BpProfile *out);

#endif
