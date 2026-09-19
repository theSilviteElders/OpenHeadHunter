/* hero_body.c -- see hero_body.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "hero_body.h"
#include "object.h"
#include "asb_vm.h"
#include "act_loader.h"

int hero_body_resolve(GameObject *o)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_BODY"); on = (e && e[0] == '0') ? 0 : 1; }
    if (!on) return 0;
    int pushes = 0;
    const float r = HERO_BODY_RADIUS;
    for (int pass = 0; pass < 2; pass++) {
        int moved = 0;
        for (int i = 0; i < 8; i++) {
            float ang = (float)i * 3.14159265f / 4.0f;
            float dx = sinf(ang), dz = cosf(ang);
            float a[3] = { o->pos[0], o->pos[1] + 100.0f, o->pos[2] };
            float b[3] = { a[0] + dx * r, a[1], a[2] + dz * r };
            ActHit h;
            if (!asb_collision_query_segment(a, b, &h)) continue;
            float nx = h.normal[0], nz = h.normal[2];
            float nl = sqrtf(nx * nx + nz * nz);
            if (nl < 1e-4f) continue;                      /* a floor/ceiling, not a wall */
            nx /= nl; nz /= nl;
            float d = h.t * r, s = r - d;
            if (s <= 0.0f) continue;
            /* the normal may face either way; push away from the probe */
            if (nx * dx + nz * dz > 0.0f) { nx = -nx; nz = -nz; }
            o->pos[0] += nx * s; o->pos[2] += nz * s;
            pushes++; moved = 1;
        }
        if (!moved) break;
    }
    if (pushes) {
        o->phys_last_safe_x = o->pos[0];
        o->phys_last_safe_z = o->pos[2];
        static int tr = -1, n = 0;
        if (tr < 0) tr = getenv("HH_HERO_BODY_TRACE") ? 1 : 0;
        if (tr && (++n % 30) == 1)
            fprintf(stderr, "[hero_body] %d push(es), now (%.0f, %.0f, %.0f)\n", pushes, o->pos[0], o->pos[1], o->pos[2]);
    }
    return pushes;
}
