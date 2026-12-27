/* bike_profile.c -- (1306) the DC's ground profile under a bike wheel.
 * See bike_profile.h and todo.md (1305)/(1306). */
#include "bike_profile.h"
#include <math.h>
#include <string.h>

typedef struct { float a[3], b[3]; } Piece;   /* 0x8c240724, 24 bytes: two points */

typedef struct {
    const BpNode *nodes; int nnodes; BpTriFn fn; void *ctx;
    Piece pc[BP_MAX_PIECES]; int npc;
    int surface;
} Walk;

static void add_piece(Walk *w, const float a[3], const float b[3])
{
    if (w->npc >= BP_MAX_PIECES) return;
    memcpy(w->pc[w->npc].a, a, sizeof(float) * 3);
    memcpy(w->pc[w->npc].b, b, sizeof(float) * 3);
    w->npc++;
}

/* FUN_8c077bc0: keep the part with d >= 0 (eps 0.001) */
static void clip(float A[3], float B[3], float p0, float p1, float p2)
{
    float d1 = p0 * A[0] + p1 * A[2] + p2, d2 = p0 * B[0] + p1 * B[2] + p2;
    if (d1 > 0.001f && d2 < -0.001f) {
        float t = d1 / (d1 - d2);
        B[0] = A[0] + (B[0] - A[0]) * t; B[2] = A[2] + (B[2] - A[2]) * t;
    } else if (d1 < -0.001f && d2 > 0.001f) {
        float t = d1 / (d1 - d2);
        A[0] = A[0] + (B[0] - A[0]) * t; A[2] = A[2] + (B[2] - A[2]) * t;
    }
}

/* FUN_8c078de0(node, A, B) */
static void walk(Walk *w, int ni, float A[3], float B[3], int depth)
{
    if (ni < 0 || ni >= w->nnodes || depth > 512) return;
    const BpNode *n = &w->nodes[ni];
    if (n->count == -1) {
        float d1 = n->p[0] * A[0] + n->p[1] * A[2] + n->p[2];
        float d2 = n->p[0] * B[0] + n->p[1] * B[2] + n->p[2];
        int c = (d1 < 0.0f) ? ((d2 < 0.0f) ? 1 : 3) : ((d2 < 0.0f) ? 3 : 0);   /* FUN_8c077b3c */
        if (c == 0) walk(w, n->left, A, B, depth + 1);
        else if (c == 1) walk(w, n->right, A, B, depth + 1);
        else {
            float a2[3], b2[3];
            memcpy(a2, A, sizeof a2); memcpy(b2, B, sizeof b2);
            clip(a2, b2, n->p[0], n->p[1], n->p[2]);
            walk(w, n->left, a2, b2, depth + 1);
            clip(A, B, -n->p[0], -n->p[1], -n->p[2]);
            walk(w, n->right, A, B, depth + 1);
        }
        return;
    }
    if (n->count == 0) {
        float a[3] = { A[0], -9999999.0f, A[2] }, b[3] = { B[0], -9999999.0f, B[2] };
        add_piece(w, a, b);
        w->surface = 0;
        return;
    }
    for (int k = 0; k < n->count; k++) {
        float v[3][3]; int surf = 0;
        if (!w->fn(n->tris[k], v, &surf, w->ctx)) continue;
        float e1[3] = { v[0][0] - v[1][0], v[0][1] - v[1][1], v[0][2] - v[1][2] };
        float e2[3] = { v[2][0] - v[1][0], v[2][1] - v[1][1], v[2][2] - v[1][2] };
        float nx = e1[1] * e2[2] - e1[2] * e2[1], ny = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
        float l = sqrtf(nx * nx + ny * ny + nz * nz);
        if (l > 0.0f) { nx /= l; ny /= l; nz /= l; }
        float a[3] = { A[0], 0, A[2] }, b[3] = { B[0], 0, B[2] };
        a[1] = (ny * v[0][1] + (v[0][0] - a[0]) * nx + (v[0][2] - a[2]) * nz) / ny;
        b[1] = (ny * v[0][1] + (v[0][0] - b[0]) * nx + (v[0][2] - b[2]) * nz) / ny;
        w->surface = surf;
        if (surf == 3 || surf == 4 || surf == 5) { a[1] -= 5.0f; b[1] -= 5.0f; }   /* 0x8c079014 */
        add_piece(w, a, b);
    }
}

/* FUN_8c07937e(s, y) */
static void append(BpProfile *p, float s, float y)
{
    if (p->n != 0) {
        if (!(0.1f < fabsf(p->s[p->n - 1] - s)) && !(0.1f < fabsf(p->y[p->n - 1] - y))) return;
    }
    if (p->n >= BP_MAX_POINTS) return;
    p->s[p->n] = s; p->y[p->n] = y; p->n++;
    if (p->n > 2) {
        int a = p->n - 3, b = p->n - 2, c = p->n - 1;
        float ds = p->s[c] - p->s[a], dy = p->y[c] - p->y[a];
        float qs = p->s[b] - p->s[a], qy = p->y[b] - p->y[a];
        float dd = ds * ds + dy * dy;
        float t = dd > 0.0f ? (qs * ds + qy * dy) / dd : 0.0f;
        float es = p->s[a] + t * ds - p->s[b], ey = p->y[a] + t * dy - p->y[b];
        if (es * es + ey * ey < 0.01f) {
            p->n--;
            p->s[b] = p->s[c]; p->y[b] = p->y[c];
        }
    }
}

static float piece_y(const Piece *q, float s)
{
    float d = s - q->a[0];
    if (0.1f > fabsf(d)) return q->a[1];
    return q->a[1] + (q->b[1] - q->a[1]) * (d / (q->b[0] - q->a[0]));
}

/* FUN_8c079552(&idx, s, yref) */
static float pick(const Walk *w, const BpProfile *p, int *idx, float s, float yref)
{
    int fn = 0, fb = 0, fa = 0, in = 0, ib = 0, ia = 0;
    float vn = -1e7f, vb = -1e7f, va = 1e7f;
    float ref = p->n ? p->y[p->n - 1] : yref;
    for (int j = 0; j < w->npc; j++) {
        const Piece *q = &w->pc[j];
        if (q->a[0] > s) continue;
        if (!(q->b[0] > s)) continue;
        float y = piece_y(q, s), d = y - ref;
        if (100.0f > fabsf(d)) { if (y > vn) { vn = y; in = j; fn = 1; } }
        else if (d > 0.0f)     { if (va > y) { va = y; ia = j; fa = 1; } }
        else                   { if (y > vb) { vb = y; ib = j; fb = 1; } }
    }
    if (fn) { *idx = in; return vn; }
    if (fb) { *idx = ib; return vb; }
    if (fa) { *idx = ia; return va; }
    return piece_y(&w->pc[*idx], s);
}

float bprof_s(const float A[3], const float B[3], const float p[3])
{
    float dx = B[0] - A[0], dz = B[2] - A[2], ang;
    if (dx == 0.0f) ang = dz > 0.0f ? 1.570796f : -1.570796f;
    else ang = atan2f(dz, dx);
    return (p[2] - A[2]) * sinf(ang) + cosf(ang) * (p[0] - A[0]);
}

static Walk g_walk;

int bprof_build(const BpNode *nodes, int nnodes, BpTriFn fn, void *ctx,
                const float A[3], const float B[3], BpProfile *out)
{
    Walk *w = &g_walk;
    w->nodes = nodes; w->nnodes = nnodes; w->fn = fn; w->ctx = ctx; w->npc = 0; w->surface = 0;
    out->n = 0; out->surface = 0; out->len = 0.0f;
    if (!nodes || nnodes <= 0) return 0;
    float a[3], b[3];
    memcpy(a, A, sizeof a); memcpy(b, B, sizeof b);
    walk(w, 0, a, b, 0);
    out->surface = w->surface;
    /* into (s, y) and s0 <= s1 (0x8c079a16..0x8c079bb6) */
    for (int i = 0; i < w->npc; i++) {
        Piece *q = &w->pc[i];
        q->a[0] = bprof_s(A, B, q->a); q->a[2] = 0.0f;
        q->b[0] = bprof_s(A, B, q->b); q->b[2] = 0.0f;
        if (q->a[0] > q->b[0]) { float t = q->a[0]; q->a[0] = q->b[0]; q->b[0] = t; t = q->a[1]; q->a[1] = q->b[1]; q->b[1] = t; }
    }
    float L = bprof_s(A, B, B), maxs = -1e7f;
    out->len = L;
    /* weld within 0.1 (0x8c079bda..0x8c079da6) */
    for (int i = 0; i < w->npc; i++) {
        if (w->pc[i].b[0] > maxs) maxs = w->pc[i].b[0];
        for (int j = 0; j < w->npc; j++) {
            Piece *q = &w->pc[j], *r = &w->pc[i];
            if (0.1f > fabsf(q->a[0] - r->a[0])) q->a[0] = r->a[0];
            if (0.1f > fabsf(q->b[0] - r->a[0])) q->b[0] = r->a[0];
            if (0.1f > fabsf(q->a[0] - r->b[0])) q->a[0] = r->b[0];
            if (0.1f > fabsf(q->b[0] - r->b[0])) q->b[0] = r->b[0];
        }
    }
    if (!(0.1f > L - maxs) && w->npc < BP_MAX_PIECES) {        /* 0x8c079db8 */
        Piece *q = &w->pc[w->npc++];
        q->a[0] = maxs; q->a[1] = -9999999.0f; q->a[2] = 0;
        q->b[0] = L;    q->b[1] = -9999999.0f; q->b[2] = 0;
    }
    if (w->npc == 0) return 0;
    /* FUN_8c079254: sort by s0 (insertion sort here; ties may differ) */
    for (int i = 1; i < w->npc; i++) {
        Piece t = w->pc[i]; int j = i - 1;
        while (j >= 0 && w->pc[j].a[0] > t.a[0]) { w->pc[j + 1] = w->pc[j]; j--; }
        w->pc[j + 1] = t;
    }
    /* the walk, 0x8c079e32..0x8c07a21c */
    int cur = 0; float s = w->pc[0].a[0];
    for (int guard = 0; guard < 4 * BP_MAX_PIECES; guard++) {
        int idx = cur;
        float y = pick(w, out, &idx, s, A[1]);
        cur = idx;
        append(out, s, y);
        int found = 0, nxt = 0; float best = 1e7f;
        for (int j = cur + 1; j < w->npc; j++) {
            float d = w->pc[j].a[0] - s;
            if (d > 0.0f && best > d) { best = d; nxt = j; found = 1; }
        }
        float rem = w->pc[cur].b[0] - s;
        if (!(0.0f > rem) && best > rem) {
            idx = cur;
            pick(w, out, &idx, w->pc[cur].b[0], A[1]);
            if (idx != cur) {
                append(out, w->pc[cur].b[0], w->pc[cur].b[1]);
                s = w->pc[cur].b[0];
                continue;
            }
            if (!found) { append(out, w->pc[cur].b[0], w->pc[cur].b[1]); break; }
            float y2 = piece_y(&w->pc[cur], w->pc[nxt].a[0]);
            append(out, w->pc[nxt].a[0], y2);
            cur = nxt; s = w->pc[nxt].a[0];
            continue;
        }
        if (!found) break;
        float y2 = piece_y(&w->pc[cur], w->pc[nxt].a[0]);
        append(out, w->pc[nxt].a[0], y2);
        cur = nxt; s = w->pc[nxt].a[0];
    }
    return out->n;
}

float bprof_wheel(const BpProfile *p, float sc, float r)
{
    float best = -1e7f, r2 = r * r;
    for (int i = 1; i < p->n; i++) {
        float s0 = p->s[i - 1], y0 = p->y[i - 1], s1 = p->s[i], y1 = p->y[i];
        if ((sc - r) > s1 || s0 > (sc + r)) continue;
        float ds = s1 - s0, dy = y1 - y0;
        if (0.001f > fabsf(ds)) continue;
        float l = sqrtf(ds * ds + dy * dy), v = dy / l;
        float phi = 0.001f > fabsf(dy) ? 1.570796f : acosf(fabsf(v));
        float o = r * cosf(phi);
        float st = (0.0f > v) ? sc - o : sc + o;
        if (!(s0 > st) && !(st > s1)) {
            float h = y0 + dy * ((st - s0) / ds) - (r - sqrtf(r2 - o * o));
            if (h > best) best = h;
            continue;
        }
        float d0 = fabsf(s0 - sc), k0 = r - sqrtf(fabsf(r2 - d0 * d0));
        if (!(d0 > r) && y0 - k0 > best) best = y0 - k0;
        float d1 = fabsf(s1 - sc), k1 = r - sqrtf(fabsf(r2 - d1 * d1));
        if (!(d1 > r) && y1 - k1 > best) best = y1 - k1;
    }
    return best;
}

/* FUN_8c0f9058(matrix, r) with the wheel point P on the stack: axis = the
 * matrix's third row (FUN_8c09ae84: floats 8..10), length set to r + 5
 * (FUN_8c0114e0); A = P + axis, B = P - axis; the profile A -> B; the circle
 * at s(P) (FUN_8c079864); below -1e6 the ROM answers -9999999. */
float bprof_ground(const BpNode *nodes, int nnodes, BpTriFn fn, void *ctx,
                   const float axis[3], const float P[3], float r, BpProfile *out)
{
    float l = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    float k = l > 0.0f ? (r + 5.0f) / l : 0.0f;
    float d[3] = { axis[0] * k, axis[1] * k, axis[2] * k };
    float A[3] = { P[0] + d[0], P[1] + d[1], P[2] + d[2] }, B[3] = { P[0] - d[0], P[1] - d[1], P[2] - d[2] };
    static BpProfile tmp;
    BpProfile *p = out ? out : &tmp;
    bprof_build(nodes, nnodes, fn, ctx, A, B, p);
    float h = bprof_wheel(p, bprof_s(A, B, P), r);
    return -1000000.0f > h ? -9999999.0f : h;
}

float bprof_bends(int n, const float *s, const float *y, float r, float v, float vmax, int *air)
{
    const float rel = v / vmax;                               /* read once, 0x8c0f93c4 */
    for (int i = 2; i < n; i++) {
        float as = s[i-1] - s[i-2], ay = y[i-1] - y[i-2], bs = s[i] - s[i-1], by = y[i] - y[i-1];
        float la = sqrtf(as * as + ay * ay), h = sqrtf(bs * bs + by * by);
        if (la > 0.0f) { as /= la; ay /= la; }
        if (h > 0.0f)  { bs /= h;  by /= h; }
        if (ay > 0.9f) continue;
        float k = bs * ay - by * as;
        if (k * rel > 0.1f) { *air = 1; return v; }
        if (!(k < 0.0f) || !(by > -0.1f)) continue;
        if (k < -0.8f) { float q = h / (2.5f * r); v *= h > 2.5f * r ? 0.0f : 1.0f - q * q; }
        else v *= 1.0f - k * k;
    }
    return v;
}
