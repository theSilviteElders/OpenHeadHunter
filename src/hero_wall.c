/* hero_wall.c -- siehe hero_wall.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "hero_wall.h"
#include "object.h"
#include "asb_vm.h"
#include "act_loader.h"

static int   g_side;          /* ctx+0x338 */
static float g_weight;        /* ctx+0x33c */
static float g_normal[3];     /* ctx+0x32c */

void hero_wall_reset(void)
{
    g_side = 0; g_weight = 0.0f;
    g_normal[0] = g_normal[1] = g_normal[2] = 0.0f;
}

int   hero_wall_side(void)   { return g_side; }
float hero_wall_weight(void) { return g_weight; }
const float *hero_wall_normal(void) { return g_normal; }

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

/* FUN_8c0feee8: ctx+0x33c rampt mit HERO_WALL_RAMP auf das Ziel zu. */
static void ramp(float *v, float target, float g)
{
    float step = HERO_WALL_RAMP * g;
    float d = target - *v;
    if (d >  step) d =  step;
    if (d < -step) d = -step;
    *v += d;
}


/* (730) ctx+0x338, die Seite -- jetzt aus FUN_8c1114dc ganz gelesen und
 * NICHT das, was (727) vermutet hatte.  Die Sonde fragt nicht, auf welcher
 * Seite die Wand steht, sondern **in welche Richtung sie ENDET**:
 *
 *   0x8c111656  Q0 = P0 - B; `FUN_8c046e96(P0 -> Q0)` muss FREI sein
 *               (Rueckgabe 0), sonst gilt diese Seite nicht.
 *   0x8c11170c  derselbe Vorwaertsstrahl, aber um -B versetzt:
 *               `FUN_8c0470da(P1-B -> P1+A-B)`.  **Trifft er NICHT**, dann
 *               hoert die Wand dort auf -> `*seite = -1` (0x8c11172e).
 *   0x8c111754  spiegelbildlich mit +B -> `*seite = +1` (0x8c111820).
 *   sonst bleibt die Seite 0 (beim Eintritt genullt, 0x8c11150a).
 *
 * B = rot90(-n) * 35 bzw. 45, also (n.z, ., -n.x).  Die -1 ist mithin die
 * Kante, um die Jack spaehen kann -- was `StandWallLeft`/`Right` in
 * FUN_8c10c266 auch verlangt.  P0 = ctx+0x50, P1 = ctx+0x5c (Fuesse+80);
 * der Port nimmt beide auf Huefthoehe, weil er nur eine Position hat. */
static int side_free_and_ends(const float pos[3], const float n[3], float sx, float sz)
{
    float a[3] = { pos[0], pos[1] + 80.0f, pos[2] };
    float b[3] = { a[0] + sx * HERO_WALL_SIDE_B, a[1], a[2] + sz * HERO_WALL_SIDE_B };
    ActHit h;
    if (asb_collision_query_segment(a, b, &h)) return 0;   /* der Weg ist versperrt */
    /* derselbe Vorwaertsstrahl, um die Seite versetzt: trifft er nicht
     * mehr, endet die Wand dort. */
    float c[3] = { b[0], b[1], b[2] };
    float d[3] = { c[0] - n[0] * HERO_WALL_REACH, c[1], c[2] - n[2] * HERO_WALL_REACH };
    return asb_collision_query_segment(c, d, &h) ? 0 : 1;
}

static int wall_side(const float pos[3], const float n[3])
{
    /* -B zuerst, wie der DC. */
    if (side_free_and_ends(pos, n, -n[2],  n[0])) return -1;
    if (side_free_and_ends(pos, n,  n[2], -n[0])) return  1;
    return 0;
}

float hero_wall_tick(const float pos[3], float yaw, int suppress, float g)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_WALL"); on = (e && e[0] == '0') ? 0 : 1; }
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_HERO_WALL_TRACE") ? 1 : 0;
    if (!on) return yaw;

    float fx, fz;
    obj_forward_from_yaw(yaw, &fx, &fz);

    /* HH_HERO_WALL_TEST=1: einmal alle 16 Richtungen messen -- eine
     * Sonde, die WERTE druckt, statt nur „nichts gefunden". */
    static int probed = 0, probe_calls = 0;
    const char *te = getenv("HH_HERO_WALL_TEST");
    if (!probed && te && ++probe_calls >= 300) {
        probed = 1;
        float reach = (float)atof(te);
        if (reach <= 0.0f) reach = HERO_WALL_REACH;
        fprintf(stderr, "[hero_wall] Rundumsonde bei (%.0f, %.0f, %.0f), Reichweite %.0f:\n",
                pos[0], pos[1], pos[2], reach);
        for (int i = 0; i < 16; i++) {
            float a2 = (float)i * 6.28318531f / 16.0f;
            float px2, pz2; obj_forward_from_yaw(a2, &px2, &pz2);
            float p0[3] = { pos[0], pos[1] + 80.0f, pos[2] };
            float p1[3] = { p0[0] + px2 * reach, p0[1], p0[2] + pz2 * reach };
            ActHit t;
            if (asb_collision_query_segment(p0, p1, &t))
                fprintf(stderr, "  Gier %.2f: Treffer bei %.0f (%.0f, %.0f), n=(%.2f, %.2f, %.2f)\n",
                        a2, t.t * reach, p0[0] + px2 * t.t * reach, p0[2] + pz2 * t.t * reach,
                        t.normal[0], t.normal[1], t.normal[2]);
            else
                fprintf(stderr, "  Gier %.2f: frei\n", a2);
        }
    }

    /* Die DC-Sonde schiesst von ctx+0x5c aus -- Fuesse+80 (665/666). Der
     * Port nimmt dieselbe Hoehe, aber entlang der Blickrichtung. */
    float a[3] = { pos[0], pos[1] + 80.0f, pos[2] };
    float b[3] = { a[0] + fx * HERO_WALL_REACH, a[1], a[2] + fz * HERO_WALL_REACH };

    ActHit h;
    int hit = asb_collision_query_segment(a, b, &h);
    if (hit) {
        /* |n.y| < 0.01 der NORMIERTEN Normalen: eine senkrechte Wand. */
        float nl = sqrtf(h.normal[0] * h.normal[0] + h.normal[1] * h.normal[1]
                       + h.normal[2] * h.normal[2]);
        if (nl < 1e-6f || fabsf(h.normal[1] / nl) >= HERO_WALL_FLAT) hit = 0;
        else {
            float nx = h.normal[0] / nl, nz = h.normal[2] / nl;
            float hl = sqrtf(nx * nx + nz * nz);
            if (hl < 1e-6f) hit = 0;
            else {
                nx /= hl; nz /= hl;
                /* Die Normale der Kollisionsdaten zeigt in beliebige
                 * Richtung (siehe hero_body.c) -- hier soll sie zu Jack
                 * zurueckzeigen. */
                if (nx * fx + nz * fz > 0.0f) { nx = -nx; nz = -nz; }
                g_normal[0] = nx; g_normal[1] = 0.0f; g_normal[2] = nz;
            }
        }
    }

    if (!hit) {
        g_side = 0;
        ramp(&g_weight, 0.0f, g);
        return yaw;
    }

    /* (730) Die Wandrichtung ist die zur Normalen senkrechte -- genau die,
     * die der DC als B baut: B = rot90(-n), also (n.z, ., -n.x).  Fuer die
     * Gierfuehrung nimmt der Port die dem Blick naehere der beiden. */
    float px = g_normal[2], pz = -g_normal[0];
    if (px * fx + pz * fz < 0.0f) { px = -px; pz = -pz; }

    g_side = wall_side(pos, g_normal);
    ramp(&g_weight, (float)g_side, g);

    if (suppress) {
        if (tr) fprintf(stderr, "[hero_wall] Wand (%.2f, %.2f), Seite %d -- Y haelt die Fuehrung an\n",
                        g_normal[0], g_normal[2], g_side);
        return yaw;
    }

    float target = obj_yaw_for_direction(px, pz);
    float err = wrap_pi(target - yaw);
    float k = HERO_WALL_SLIDE * g;
    if (k > 1.0f) k = 1.0f;
    float nyaw = yaw + err * k;

    if (tr) {
        static int n = 0;
        if ((++n % 5) == 1)
            fprintf(stderr, "[hero_wall] Wand n=(%.2f, %.2f) bei %.0f, Seite %d, Gewicht %.2f, "
                            "Gier %.3f -> %.3f (Fehler %.1f Grad)\n",
                    g_normal[0], g_normal[2], h.t * HERO_WALL_REACH, g_side, g_weight,
                    yaw, nyaw, err * 57.2957795f);
    }
    return nyaw;
}
