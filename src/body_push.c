/* body_push.c -- see body_push.h. */
#include "body_push.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

int body_push_tick(GameObject *hero, GameObject **others, int n, int *bumped, int max_bumped)
{
    GameObject *body[BODY_PUSH_MAX + 1];
    int src[BODY_PUSH_MAX + 1];
    float acc[BODY_PUSH_MAX + 1][3];
    int cnt = 0, nb = 0;
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_BODY_PUSH_TRACE") ? 1 : 0;

    if (hero) { src[cnt] = -1; body[cnt++] = hero; }
    for (int k = 0; k < n && cnt <= BODY_PUSH_MAX; k++)
        if (others[k]) { src[cnt] = k; body[cnt++] = others[k]; }
    for (int k = 0; k < cnt; k++)
        for (int c = 0; c < 3; c++) acc[k][c] = body[k]->pos[c];

    for (int i = 0; i < cnt - 1; i++)
        for (int j = i + 1; j < cnt; j++) {
            const float *a = body[i]->pos, *b = body[j]->pos;
            if (!(fabsf(a[1] - b[1]) < 100.0f)) continue;          /* 0x8c03fd78 */
            float vx = b[0] - a[0], vz = b[2] - a[2];
            float d = sqrtf(vx * vx + vz * vz);
            if (!(d > 0.1f) || !(d < 80.0f)) continue;            /* 0x8c03fd80 / 84 */
            float s = (d - 80.0f) * 0.5f / d;                       /* FUN_8c0114e0 */
            vx *= s; vz *= s;
            acc[i][0] += vx; acc[i][2] += vz;                       /* FUN_8c0a78f0 */
            acc[j][0] -= vx; acc[j][2] -= vz;                       /* FUN_8c0a792c */
            if (tr) fprintf(stderr, "[body_push] %d<->%d %.1f apart, each %.1f -- %d at (%.1f, %.1f), %d at (%.1f, %.1f)\n",
                            i, j, d, (80.0f - d) * 0.5f, i, a[0], a[2], j, b[0], b[2]);
            if (i == 0 && hero && nb < max_bumped && bumped)
                bumped[nb++] = src[j];
        }

    for (int k = 0; k < cnt; k++) {                                /* FUN_8c011130 */
        body[k]->pos[0] = acc[k][0];
        body[k]->pos[2] = acc[k][2];
    }
    return nb;
}
