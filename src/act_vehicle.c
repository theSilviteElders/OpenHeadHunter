/* act_vehicle.c -- see act_vehicle.h. */
#include <math.h>
#include <string.h>
#include "act_vehicle.h"

static void cross3(const float a[3], const float b[3], const float c[3], float o[3])   /* FUN_8c096814: (b-a) x (c-a) */
{
    float u[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] }, v[3] = { c[0]-a[0], c[1]-a[1], c[2]-a[2] };
    o[0] = u[1]*v[2] - u[2]*v[1]; o[1] = u[2]*v[0] - u[0]*v[2]; o[2] = u[0]*v[1] - u[1]*v[0];
}
static float dot3(const float a[3], const float b[3]) { return a[1]*b[1] + a[0]*b[0] + a[2]*b[2]; }
static void unit3(float v[3]) { float l = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]); if (l > 0.0f) { v[0] /= l; v[1] /= l; v[2] /= l; } }

void actv_rec_from_poly(ActRec *r, const ActPoly *p)
{
    cross3(p->p[0], p->p[1], p->p[2], r->n); unit3(r->n);
    r->d = -dot3(r->n, p->p[0]);
    r->v = *p;
}

int actv_inside(const ActPoly *poly, const float p[3])
{
    int n = poly->n; if (n < 1) return 1;
    float n0[3]; cross3(poly->p[n - 1], poly->p[0], p, n0);
    for (int i = 1; i < n; i++) {
        float ni[3]; cross3(poly->p[i - 1], poly->p[i], p, ni);
        if (0.0f > dot3(n0, ni)) return 0;
    }
    return 1;
}

/* FUN_8c097120(a, b, p0, n): b = a + t (b - a) for 0 <= t <= 1 */
static int seg_plane(const float a[3], float b[3], const float p0[3], const float n[3])
{
    float e[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
    float den = dot3(n, e);
    if (den == 0.0f) return 0;
    float w[3] = { p0[0]-a[0], p0[1]-a[1], p0[2]-a[2] };
    float t = dot3(n, w) / den;
    if (0.0f > t || t > 1.0f) return 0;
    for (int k = 0; k < 3; k++) b[k] = a[k] + e[k] * t;
    return 1;
}

static int edges_hit(const ActRec *a, const ActRec *b)
{
    int n = a->v.n;
    for (int i = 0; i < n; i++) {
        float q[3]; memcpy(q, a->v.p[(i + 1) % n], sizeof q);
        if (seg_plane(a->v.p[i], q, b->v.p[0], b->n) && actv_inside(&b->v, q)) return 1;
    }
    return 0;
}
int actv_recs_cross(const ActRec *a, const ActRec *b) { return edges_hit(a, b) || edges_hit(b, a); }

/* FUN_8c040e18: 0 when a corner of one record lies more than 1 in front of another's plane */
static int clamp_ok(const ActRec *r, int n)
{
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            if (i == j) continue;
            for (int k = 0; k < r[j].v.n; k++)
                if (dot3(r[i].n, r[j].v.p[k]) + r[i].d > 1.0f) return 0;
        }
    return 1;
}

/* FUN_8c040fa6: does the hull, moved by d, cross any record? */
static int moved_hits(const ActPoly *hull, const float d[3], const ActRec *r, int n)
{
    ActPoly h = *hull;
    for (int i = 0; i < h.n; i++) for (int k = 0; k < 3; k++) h.p[i][k] += d[k];
    ActRec hr; actv_rec_from_poly(&hr, &h);
    for (int i = 0; i < n; i++) if (actv_recs_cross(&hr, &r[i])) return 1;
    return 0;
}

int actv_resolve(const ActPoly *hull, const float target[3], const ActRec *r, int n, float out[3])
{
    out[0] = out[1] = out[2] = 0.0f;
    float v[3] = { 0, 0, 0 };
    for (int i = 0; i < n; i++) { v[0] += r[i].n[0]; v[1] += r[i].n[1]; v[2] += r[i].n[2]; }   /* FUN_8c040ecc */
    if (0.01f > dot3(v, v)) return 0;                                                          /* 0x8c0416e2 */
    if (!clamp_ok(r, n)) return 0;                                                             /* FUN_8c040e18 */
    unit3(v); for (int k = 0; k < 3; k++) v[k] *= 90.0f;                                       /* FUN_8c0114e0(v, 90) */
    float lo = 0.0f, hi = 1.0f;
    for (int it = 0; it < 10; it++) {
        float m = (lo + hi) * 0.5f;
        float d[3] = { v[0] * m, v[1] * m, v[2] * m };
        if (moved_hits(hull, d, r, n)) lo = m; else hi = m;
    }
    float res[3] = { v[0] * hi, v[1] * hi, v[2] * hi };
    float l = sqrtf(res[0]*res[0] + res[1]*res[1] + res[2]*res[2]);                          /* FUN_8c0114c2 */
    if (l > 0.0f) for (int k = 0; k < 3; k++) res[k] = res[k] / l * (l + 1.0f);              /* FUN_8c0114e0(res, l + 1) */
    for (int k = 0; k < 3; k++) res[k] += target[k];
    if (hi == 1.0f) return 0;                                                                  /* 0x8c0417ec */
    memcpy(out, res, sizeof res);
    return 1;
}

int actv_contacts(const ActTree *t, const ActPoly *hull, ActRec *recs, int max)
{
    int idx[256];
    int k = actp_tree_contacts(t, 0, hull, idx, 256), n = 0;
    if (k > 256) k = 256;
    ActRec hr; actv_rec_from_poly(&hr, hull);
    for (int i = 0; i < k && n < max; i++) {
        const ActPolygon *po = &t->polys[idx[i]];
        ActRec r; r.v.n = po->vert_count > ACTP_MAX ? ACTP_MAX : po->vert_count;
        for (int j = 0; j < r.v.n; j++) memcpy(r.v.p[j], t->points[po->indices[j]], sizeof r.v.p[j]);
        if (r.v.n < 3) continue;
        cross3(r.v.p[0], r.v.p[1], r.v.p[2], r.n); unit3(r.n);                               /* FUN_8c03e0d8 */
        r.d = -dot3(r.n, r.v.p[0]);
        for (int q = 0; q < 3; q++) r.n[q] = -r.n[q];                                          /* 0x8c044af4.. */
        r.d = -r.d;
        if (actv_recs_cross(&hr, &r)) recs[n++] = r;                                           /* FUN_8c03e308 */
    }
    return n;
}

int actv_substep(const ActTree *t, const ActPoly *hull, const float target[3], const float step[3], float out[3], int *had_contact)
{
    static ActRec recs[64];
    memcpy(out, target, sizeof(float) * 3);
    int n = actv_contacts(t, hull, recs, 64);
    if (n <= 0) return 1;
    if (had_contact) *had_contact = 1;
    float res[3];
    int ok = actv_resolve(hull, target, recs, n, res);
    if (!ok) {
        /* (2021) PORT: two walls of an inner corner always end here (FUN_8c040e18),
         * and a slow reverse out of it still grazes the side wall: a step away
         * from EVERY wall touched is let through. */
        int away = step != NULL && (step[0] != 0.0f || step[2] != 0.0f);
        for (int i = 0; away && i < n; i++) if (step[0] * recs[i].n[0] + step[2] * recs[i].n[2] <= 0.0f) away = 0;
        return away;
    }
    ActPoly h = *hull;
    for (int i = 0; i < h.n; i++) for (int k = 0; k < 3; k++) h.p[i][k] += res[k] - target[k];
    int idx[4];
    if (actp_tree_contacts(t, 0, &h, idx, 4) > 0) return 0;                                   /* 0x8c044c52 */
    memcpy(out, res, sizeof res);
    return 1;
}
