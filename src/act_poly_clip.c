/* act_poly_clip.c -- see act_poly_clip.h. */
#include <string.h>
#include "act_poly_clip.h"

int actp_classify(const ActPoly *poly, const float pl[4])
{
    int front = 0, back = 0;
    for (int i = 0; i < poly->n; i++) {
        float s = pl[1] * poly->p[i][1] + pl[0] * poly->p[i][0] + pl[2] * poly->p[i][2] + pl[3];
        if (s > 0.001f) front = 1;          /* 0x8c0a05ac */
        else if (-0.001f > s) back = 1;     /* 0x8c0a05bc */
    }
    if (!front && !back) return 2;
    if (front && back) return 3;
    return front ? 0 : 1;
}

/* FUN_8c0a08ec (0x8c0a0926..0x8c0a0d52): pairs (prev, cur) starting with
 * (n-1, 0); a corner is FRONT (> +0.001), BACK (< -0.001) or ON:
 *     prev \ cur   front          on     back
 *     front        cur            cur    crossing only
 *     on           cur            cur    --
 *     back         crossing, cur  cur    --
 * crossing = prev + t (cur - prev), t = -s_prev / (n . (cur - prev));
 * fewer than 3 corners -> the polygon is emptied (0x8c0a0cd2). */
static float actp_dist(const float pl[4], const float p[3])
{
    return pl[1] * p[1] + p[0] * pl[0] + p[2] * pl[2] + pl[3];
}
static void actp_cross(const float pl[4], const float a[3], const float b[3], float sa, float o[3])
{
    float e[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float den = pl[1] * e[1] + e[0] * pl[0] + e[2] * pl[2];
    float t = -sa / den;
    for (int k = 0; k < 3; k++) o[k] = a[k] + t * e[k];
}
void actp_clip_front(ActPoly *poly, const float pl[4])
{
    ActPoly out; out.n = 0;
    int n = poly->n;
    for (int cur = 0, prev = n - 1; cur < n; prev = cur, cur++) {
        const float *a = poly->p[prev], *b = poly->p[cur];
        float sa = actp_dist(pl, a), sb = actp_dist(pl, b);
        int fa = sa > 0.001f ? 1 : (-0.001f > sa ? -1 : 0);
        int fb = sb > 0.001f ? 1 : (-0.001f > sb ? -1 : 0);
        if (out.n >= ACTP_MAX - 1) break;
        if (fa == 1 && fb == -1) { actp_cross(pl, a, b, sa, out.p[out.n++]); continue; }
        if (fa == -1 && fb == 1) actp_cross(pl, a, b, sa, out.p[out.n++]);
        if (fb == -1) continue;
        memcpy(out.p[out.n++], b, sizeof(float) * 3);
    }
    if (out.n < 3) out.n = 0;
    *poly = out;
}
