/* skidmark.c -- (1321) the motorbike's tyre marks, read raw off the SH-4.
 *
 * FUN_8c0d0480(obj, 45.0, 100, 20.0, tag) -- the level-load finish
 * FUN_8c095274 registers the bike in mode 6 (0x8c0952aa): a list entry
 * {obj, S, next} at 0x8c151d58 (count 0x8c151d5c), S of 0x4c bytes:
 *   +0x00 N = 100 + 12 = 112 points   +0x04 4.0 (height jump limit)
 *   +0x08 head = -1   +0x0c tail = 0   +0x10 u8 fill   +0x14 run
 *   +0x18 last P   +0x24 last side vector (x, z)   +0x2c last intensity
 *   +0x30 / +0x34 the right / left edge heights of the previous call
 *   +0x38 half width = 20 * 0.5   +0x3c N * 2 points (left, right)
 *   +0x40 N colours (0x80000000)   +0x44 one UV (0.5, 0.5)   +0x48 N runs
 *
 * FUN_8c0d0628(obj, P, M, i) -- from the rider tick 0x8c0f8b80..0x8c0f8bd6:
 *   P = the wheel_rear node (FUN_8c0f9588 mode 3) with y - 30.65, the
 *   contact point; M = the bike matrix; i = 0 when the stack flag sp+0x184
 *   is set, else 0.5 * min(1, x * 1.428571) -- the slip/brake inflow the
 *   surface smoke also uses (bike.c (1302)).
 *     unless i > 0.1 or run > 80: run = 0, last P = P, done (the mark ends)
 *     side = (-(P - last).z, (P - last).x) set to length 10
 *     L = P + side, R = P - side
 *     run < 2 and (P - last) . (M[0], M[2]) < 0: done
 *     L.y = ground(L) + 2 (FUN_8c077d9c, surface G_8c240300), R.y likewise
 *     |R.y - prevR| > 4 or |L.y - prevL| > 4: run = 0, last P = P, keep the
 *       heights, done (a step in the ground breaks the mark)
 *     d = distance of P from the line through last P along the last
 *       direction (FUN_8c097a0c)
 *     a new point when run < 2, d > 144, |P - last|^2 > 90000 or
 *       |i - last i| > 0.25: head = (head + 1) % N, store L, R; last P = P,
 *       last side, last i; colour = (int)(i * 255) << 24 | surface colour;
 *       runs[head] = run++; fill up to N, then tail moves on
 *     otherwise the head point's L and R move to the new place (stretch)
 *   surface colours: 1, 7 -> 0x000000; 2 -> 0x111111; 3, 4 -> 0x614e22;
 *   6, 8 -> 0x222222; others 0xffffff.
 *
 * FUN_8c0d0c12 (from the render list FUN_8c04dc12, every frame):
 *   m = fill - N + 13; for j = 1 .. m-1 at index (head + 12 + j - 1) % N:
 *     alpha -= alpha / j  (the oldest dozen fade, the 12th oldest goes out)
 *   from tail over fill points: points whose run follows the previous one
 *   (run == prev + 1) form one triangle strip (L, R per point); a lone
 *   point is dropped; SRC_ALPHA / INV_SRC_ALPHA, the constant UV (0.5, 0.5)
 *   on the shared material _DAT_8c247358 (its centre texel: not resolved,
 *   the port draws the vertex colour alone).
 *
 * The port feeds it once per 30-Hz rider tick and fades on 60-Hz steps.
 * HH_SKIDMARK=0 = none. */
#include "skidmark.h"
#include "asw_loader.h"
#include "kamui2.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SK_N 112

static struct {
    int   on, head, tail, fill, run;
    float last[3], side[2], last_i, prev_r, prev_l;
    float pt[SK_N][2][3];
    uint32_t col[SK_N];
    uint16_t runs[SK_N];
    float fade_acc;
} s;

int skidmark_enabled(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SKIDMARK"); v = !(e && e[0] == '0'); }
    return v;
}

void skidmark_reset(void)
{
    memset(&s, 0, sizeof s);
    s.head = -1;
    for (int k = 0; k < SK_N; k++) s.col[k] = 0x80000000u;
}

void skidmark_register(void) { skidmark_reset(); s.on = 1; }

static uint32_t surface_rgb(int surf)
{
    switch (surf) {
    case 1: case 7: return 0x000000u;
    case 2:         return 0x111111u;
    case 3: case 4: return 0x614e22u;
    case 6: case 8: return 0x222222u;
    default:        return 0xffffffu;
    }
}

static float ground(const float p[3], int *surf)
{
    float y; int sf = 0;
    if (!asw_ground_probe(p[0], p[1] + 30.0f, p[2], &y, &sf)) { if (surf) *surf = 0; return p[1]; }
    if (surf) *surf = sf;
    return y;
}

void skidmark_add(const float P[3], const float fwd[2], float i)
{
    if (!skidmark_enabled() || !s.on) return;
    if (!(i > 0.1f) && !(s.run > 80)) { s.run = 0; memcpy(s.last, P, sizeof s.last); return; }
    float dx = P[0] - s.last[0], dz = P[2] - s.last[2];
    float sx = -dz, sz = dx, sl = sqrtf(sx * sx + sz * sz);
    if (sl > 1e-6f) { sx *= 10.0f / sl; sz *= 10.0f / sl; }
    float L[3] = { P[0] + sx, P[1], P[2] + sz }, R[3] = { P[0] - sx, P[1], P[2] - sz };
    if (s.run < 2 && dx * fwd[0] + dz * fwd[1] < 0.0f) return;
    int surf = 0;
    L[1] = ground(L, &surf) + 2.0f;                /* G_8c240300 is read here (0x8c0d07cc): the left edge's */
    R[1] = ground(R, NULL) + 2.0f;
    if (fabsf(R[1] - s.prev_r) > 4.0f || fabsf(L[1] - s.prev_l) > 4.0f) {
        s.run = 0; memcpy(s.last, P, sizeof s.last);
        s.prev_r = R[1]; s.prev_l = L[1];
        return;
    }
    s.prev_r = R[1]; s.prev_l = L[1];
    /* the distance of P from the line through last along the last direction */
    float ax = s.last[0], az = s.last[2];
    float bx = ax + s.side[1], bz = az - s.side[0];   /* last + direction * 10 */
    float ux = bx - ax, uz = bz - az, uu = ux * ux + uz * uz;
    float t = uu > 1e-6f ? ((P[0] - ax) * ux + (P[2] - az) * uz) / uu : 0.0f;
    float qx = ax + ux * t - P[0], qz = az + uz * t - P[2];
    float dev = sqrtf(qx * qx + qz * qz);
    int fresh = s.run < 2 || dev > 144.0f || 90000.0f - (dx * dx + dz * dz) < 0.0f ||
                fabsf(i - s.last_i) > 0.25f;
    if (fresh) {
        if (++s.head > SK_N - 1) s.head = 0;
        memcpy(s.pt[s.head][0], L, sizeof L); memcpy(s.pt[s.head][1], R, sizeof R);
        memcpy(s.last, P, sizeof s.last);
        s.side[0] = sx; s.side[1] = sz; s.last_i = i;
        float a = i * 255.0f;
        s.col[s.head] = ((uint32_t)(int)a << 24) + surface_rgb(surf);
        s.runs[s.head] = (uint16_t)s.run++;
        if (s.fill == SK_N) { if (++s.tail > SK_N - 1) s.tail = 0; }
        else s.fill++;
        if (getenv("HH_SKIDMARK_TRACE"))
            fprintf(stderr, "[skid] Punkt %d Lauf %d Staerke %.2f Boden %d bei (%.0f, %.0f, %.0f)\n",
                    s.head, s.run - 1, i, surf, P[0], P[1], P[2]);
    } else {
        memcpy(s.pt[s.head][0], L, sizeof L); memcpy(s.pt[s.head][1], R, sizeof R);
    }
}

static void fade_step(void)                       /* FUN_8c0d0c12 0x8c0d0c60..0x8c0d0d28 */
{
    int m = s.fill - SK_N + 13;
    if (m <= 0) return;
    int idx = s.head > SK_N - 12 ? s.head - SK_N + 12 : s.head + 12;
    for (int j = 1; j < m; j++) {
        if (idx > SK_N - 1) idx = 0;
        uint32_t a = s.col[idx] >> 24;
        s.col[idx] -= (a / (uint32_t)j) << 24;
        idx++;
    }
}

int skidmark_point_count(void) { return s.fill; }

void skidmark_draw(void)
{
    if (!skidmark_enabled() || !s.on || s.fill < 2) return;
    s.fade_acc += kmyGetDeltaTime() * 60.0f;
    if (s.fade_acc > 4.0f) s.fade_acc = 4.0f;
    while (s.fade_acc >= 1.0f) { fade_step(); s.fade_acc -= 1.0f; }

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_CURRENT_BIT | GL_POLYGON_BIT);
    glDisable(GL_TEXTURE_2D); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST); glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL); kmyPolygonOffset(-1.0f, -2.0f);
    int k = s.tail, open = 0, strips = 0;
    unsigned prev = (unsigned)s.runs[k] - 1u;
    for (int n = 0; n < s.fill; n++, k++) {
        if (k > SK_N - 1) k = 0;
        if (!(open && s.runs[k] == (uint16_t)(prev + 1))) {
            if (open) glEnd();
            glBegin(GL_TRIANGLE_STRIP); open = 1; strips++;
        }
        uint32_t c = s.col[k];
        glColor4ub((GLubyte)(c >> 16), (GLubyte)(c >> 8), (GLubyte)c, (GLubyte)(c >> 24));
        glVertex3fv(s.pt[k][0]); glVertex3fv(s.pt[k][1]);
        prev = s.runs[k];
    }
    if (open) glEnd();
    glPopAttrib();
    static int tr = -1, f = 0;
    if (tr < 0) tr = getenv("HH_SKIDMARK_TRACE") ? 1 : 0;
    if (tr && (f++ % 60) == 0) fprintf(stderr, "[skid] %d Punkte, %d Streifen, Kopf %d\n", s.fill, strips, s.head);
}
