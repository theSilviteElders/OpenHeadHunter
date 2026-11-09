/* traffic_geom.h -- pure geometry helpers of the traffic port, kept in a
 * header so recomp/bench can run them against the recompiled ROM functions
 * (1210).  Each names the ROM function it stands for. */
#ifndef TRAFFIC_GEOM_H
#define TRAFFIC_GEOM_H
#include <math.h>

/* FUN_8c0a8198: distance of two points in the ground plane (x, z). */
static inline float hh_dist2d(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dz = a[2] - b[2];
    return sqrtf(dx * dx + dz * dz);
}

/* FUN_8c097a9a: parameter of the point on A->B nearest to P, in x/z, not
 * clamped (as in the ROM).  `out_ok` reports the zero-length segment the ROM
 * does not guard against -- the caller here must. */
static inline float hh_seg_t(const float A[3], const float B[3], const float P[3], int *out_ok)
{
    float dx = B[0] - A[0], dz = B[2] - A[2];
    float px = P[0] - A[0], pz = P[2] - A[2];
    float dd = dx * dx + dz * dz;
    if (dd < 1e-9f) { if (out_ok) *out_ok = 0; return 0.0f; }
    if (out_ok) *out_ok = 1;
    return (px * dx + pz * dz) / dd;
}

/* FUN_8c03a1d0: quadratic Bezier by de Casteljau, points as (x, z) pairs. */
static inline void bez_eval(const float bz[3][2], float u, float out[2])
{
    float ax = bz[0][0] + (bz[1][0] - bz[0][0]) * u, az = bz[0][1] + (bz[1][1] - bz[0][1]) * u;
    float bx = bz[1][0] + (bz[2][0] - bz[1][0]) * u, bzz = bz[1][1] + (bz[2][1] - bz[1][1]) * u;
    out[0] = ax + (bx - ax) * u; out[1] = az + (bzz - az) * u;
}

/* FUN_8c0963de (port reading): intersection of the lines A0-A1 and B0-B1,
 * (x, z) pairs; 0 when parallel. */
static inline int hh_line_isect(const float A0[2], const float A1[2], const float B0[2], const float B1[2], float out[2])
{
    float rx = A1[0] - A0[0], rz = A1[1] - A0[1], sx = B1[0] - B0[0], sz = B1[1] - B0[1];
    float den = rx * sz - rz * sx;
    if (fabsf(den) <= 1e-6f) return 0;
    float t = ((B0[0] - A0[0]) * sz - (B0[1] - A0[1]) * sx) / den;
    out[0] = A0[0] + rx * t; out[1] = A0[1] + rz * t;
    return 1;
}
#endif
