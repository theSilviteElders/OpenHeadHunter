/* hero_wall.c -- siehe hero_wall.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hero_wall.h"
#include "hero_crouch.h"
#include "object.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "hero_body.h"
#include "hero_target.h"
#include "hero_weapon.h"

static int   g_side;          /* ctx+0x338 */
static float g_weight;        /* ctx+0x33c */
static float g_normal[3];     /* ctx+0x32c */
static int   g_have_normal;   /* (786) die Normale stammt vom letzten Bild */
static float g_contact;       /* (786) ctx+0x328 */
static int   g_end;           /* (786) ctx+0x34c */

void hero_wall_reset(void)
{
    g_side = 0; g_weight = 0.0f;
    g_normal[0] = g_normal[1] = g_normal[2] = 0.0f;
    g_have_normal = 0; g_contact = 0.0f; g_end = 0;
    hero_wall_cover_leave();
}

float hero_wall_contact(void) { return g_contact; }
int   hero_wall_end(void)     { return g_end; }

/* (786) ctx+0x328, FUN_8c111862 bei 0x8c111b10..0x8c111bc2: an der Wand
 * (ctx+0x324) +0,3 je Bild bis 1; sonst -0,3 (-0,1, wenn ctx+0x158 == 1, beim
 * Spaehen; im Port ruht der Kontakt so lange) und unter 0 auf 0, dann auch ctx+0x34c = 0. */
static void contact_step(int at_wall, float g)
{
    if (at_wall) {
        g_contact += 0.3f * g;
        if (g_contact > 1.0f) g_contact = 1.0f;
        g_end = 1;
    } else {
        g_contact -= 0.3f * g;
        if (g_contact < 0.0f) { g_contact = 0.0f; g_end = 0; }
    }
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


/* (1281) Every probe of the wall guide FUN_8c1114dc (0x8c111616/6c4/71e/
 * 79e/810), the cover rays FUN_8c111862 (0x8c1119a4) and the peek path
 * (0x8c10425e) goes to `_col` (*0x8c148cb8) in dispatcher mode 2 -- one-
 * sided -- with the record's mask 0x100 (written once, 0x8c111504: the
 * record sits at r15, its +0x28 at r15+40; docs/act_query_dispatch_masks.txt
 * had "None" for the five FUN_8c1114dc calls because of that).  The port
 * had the old all-categories two-sided query.  HH_WALL_ROM=0 = alt. */
static int wall_q(const float a[3], const float b[3], ActHit *h)
{
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_WALL_ROM"); rom = !(e && e[0] == '0'); }
    if (getenv("HH_WALL_Q_TRACE")) {   /* (1281) which query sees what */
        ActHit t; int r[5];
        r[0] = asb_collision_query_segment(a, b, &t);
        r[1] = asb_collision_query_segment_rom(a, b, 1, 0x100u, &t);
        r[2] = asb_collision_query_segment_rom(a, b, 2, 0x100u, &t);
        r[3] = asb_collision_query_segment_rom(a, b, 1, 0xffffu, &t);
        r[4] = asb_collision_query_segment_rom(a, b, 2, 0xffffu, &t);
        fprintf(stderr, "[wall_q] (%.0f %.0f %.0f)->(%.0f %.0f %.0f): alt %d | 0x100 zweis. %d eins. %d | 0xffff zweis. %d eins. %d\n",
                a[0], a[1], a[2], b[0], b[1], b[2], r[0], r[1], r[2], r[3], r[4]);
    }
    return rom ? asb_collision_query_segment_rom(a, b, 2, 0x100u, h) : asb_collision_query_segment(a, b, h);
}

/* (1859) every wall ray starts at ctx+0x50 (memcpy(.., ctx + 80, 12) at
 * 0x8c111932, 0x8c111520, 0x8c11152c), the PELVIS: 97.6 over the feet, 40.6 in
 * a crouch.  The port took ctx+0x5c, feet + 80, and so found hand rails.
 * HH_WALL_PROBE_OLD=1 = alt. */
static float probe_height(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_WALL_PROBE_OLD"); old = e && e[0] == '1'; }
    float h = old ? 0.0f : hero_hip_height();
    /* standing: HGT_ of STAND, 98.0 at frame 0 (the 97.6 elsewhere is one live
     * sample of its breathing).  It matters: the rails of E3_MALL_SEWER end at
     * 65.67 with the walk at -31.9, i.e. 97.57 over the feet. */
    if (h > 90.0f) h = 98.0f;
    return h > 0.0f ? h : 80.0f;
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
/* (1873) HH_WALL_SEED_OLD=1 = alt for all of (1873) */
static int seed_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_WALL_SEED_OLD"); old = e && e[0] == '1'; }
    return old;
}
static float g_side_reach;     /* 35 while seeding, 45 once he leans (0x8c111590) */
static int   g_side_blocked;
static int side_free_and_ends(const float pos[3], const float n[3], float sx, float sz)
{
    const float reach = (g_side_reach > 0.0f) ? g_side_reach : HERO_WALL_SIDE_B;
    g_side_blocked = 0;
    float a[3] = { pos[0], pos[1] + probe_height(), pos[2] };
    float b[3] = { a[0] + sx * reach, a[1], a[2] + sz * reach };
    ActHit h;
    if (wall_q(a, b, &h)) { g_side_blocked = 1; return 0; }   /* der Weg ist versperrt */
    /* derselbe Vorwaertsstrahl, um die Seite versetzt: trifft er nicht
     * mehr, endet die Wand dort. */
    float c[3] = { b[0], b[1], b[2] };
    float d[3] = { c[0] - n[0] * HERO_WALL_REACH, c[1], c[2] - n[2] * HERO_WALL_REACH };
    return wall_q(c, d, &h) ? 0 : 1;
}

static int wall_side(const float pos[3], const float n[3])
{
    /* -B zuerst, wie der DC. */
    if (side_free_and_ends(pos, n, -n[2],  n[0])) return -1;
    if (g_side_blocked && !seed_old()) return 0;         /* (1873) 0x8c1116ce: +B is not asked then */
    if (side_free_and_ends(pos, n,  n[2], -n[0])) return  1;
    return 0;
}

float hero_wall_tick(const float pos[3], float yaw, int suppress, float g)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_WALL"); on = (e && e[0] == '0') ? 0 : 1; }
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_HERO_WALL_TRACE") ? 1 : 0;
    if (!on) { contact_step(0, g); return yaw; }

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
            float p0[3] = { pos[0], pos[1] + probe_height(), pos[2] };
            float p1[3] = { p0[0] + px2 * reach, p0[1], p0[2] + pz2 * reach };
            ActHit t;
            if (wall_q(p0, p1, &t))
                fprintf(stderr, "  Gier %.2f: Treffer bei %.0f (%.0f, %.0f), n=(%.2f, %.2f, %.2f)\n",
                        a2, t.t * reach, p0[0] + px2 * t.t * reach, p0[2] + pz2 * t.t * reach,
                        t.normal[0], t.normal[1], t.normal[2]);
            else
                fprintf(stderr, "  Gier %.2f: frei\n", a2);
        }
    }

    /* (786) HH_WALLEND_FIND=<radius>: einmal (Bild 300) im Raster von 25
     * um Jack die ersten Stellen, an denen eine Wand 30 vor ihm liegt und
     * wall_side() != 0 sagt -- ein Wandende fuer die Eckkamera. */
    {
        static int done = 0, calls = 0;
        const char *wf = getenv("HH_WALLEND_FIND");
        if (wf && !done && ++calls >= 300) {
            done = 1; int found = 0; float R = (float)atof(wf);
            /* (1393) "<radius>:<x>:<z>" -- around that point instead of Jack */
            float cx0 = pos[0], cz0 = pos[2], fr2, fx2, fz2;
            if (sscanf(wf, "%f:%f:%f", &fr2, &fx2, &fz2) == 3) { R = fr2; cx0 = fx2; cz0 = fz2; }
            int cap = getenv("HH_WALLEND_MAX") ? atoi(getenv("HH_WALLEND_MAX")) : 8;
            for (float x = cx0 - R; x <= cx0 + R && found < cap; x += 25.0f)
                for (float z = cz0 - R; z <= cz0 + R && found < cap; z += 25.0f)
                    for (int d = 0; d < 4 && found < cap; d++) {
                        float ddx = d == 0 ? 1.0f : d == 1 ? -1.0f : 0.0f, ddz = d == 2 ? 1.0f : d == 3 ? -1.0f : 0.0f;
                        float p0[3] = { x, pos[1] + probe_height(), z }, p1[3] = { x + ddx * 40.0f, p0[1], z + ddz * 40.0f };
                        ActHit t;
                        if (!wall_q(p0, p1, &t)) continue;
                        float q[3] = { x, pos[1], z }, n[3] = { -ddx, 0.0f, -ddz };
                        int sd = wall_side(q, n);
                        if (sd) { found++; fprintf(stderr, "[hero_wall] Wandende bei (%.0f, %.0f, %.0f) Normale (%.0f, %.0f) Seite %d\n", x, pos[1], z, n[0], n[2], sd); }
                    }
            if (!found) fprintf(stderr, "[hero_wall] kein Wandende im Umkreis %.0f\n", R);
        }
    }

    /* (1394) HH_COVER_FIND="<radius>:<x>:<z>": once (call 300), grid 50,
     * the spots where cover can START (a one-sided wall 40 ahead in an axis
     * direction, wall_side() == 0) and where sliding along it reaches an
     * OUTER end within 200 (wall still ahead, side != 0) -- a stand for the
     * wall camera (slot 6) and the peek. */
    {
        static int done = 0, calls = 0;
        const char *cf = getenv("HH_COVER_FIND");
        if (cf && !done && ++calls >= 300) {
            done = 1; int found = 0;
            float R = 600.0f, cx0 = pos[0], cz0 = pos[2];
            sscanf(cf, "%f:%f:%f", &R, &cx0, &cz0);
            for (float x = cx0 - R; x <= cx0 + R && found < 20; x += 50.0f)
                for (float z = cz0 - R; z <= cz0 + R && found < 20; z += 50.0f)
                    for (int d = 0; d < 4 && found < 20; d++) {
                        float ddx = d == 0 ? 1.0f : d == 1 ? -1.0f : 0.0f, ddz = d == 2 ? 1.0f : d == 3 ? -1.0f : 0.0f;
                        float p0[3] = { x, pos[1] + probe_height(), z }, p1[3] = { x + ddx * 40.0f, p0[1], z + ddz * 40.0f };
                        ActHit t;
                        if (!wall_q(p0, p1, &t)) continue;
                        float n[3] = { -ddx, 0.0f, -ddz }, q[3] = { x, pos[1], z };
                        if (wall_side(q, n) != 0) continue;
                        for (int dir = -1; dir <= 1; dir += 2) {
                            float ax = -n[2] * dir, az = n[0] * dir;   /* along the wall */
                            for (float s2 = 25.0f; s2 <= 200.0f; s2 += 25.0f) {
                                float r0[3] = { x + ax * s2, p0[1], z + az * s2 };
                                float r1[3] = { r0[0] + ddx * 40.0f, r0[1], r0[2] + ddz * 40.0f };
                                if (!wall_q(r0, r1, &t)) break;          /* wall gone first: no edge */
                                float qq[3] = { r0[0], pos[1], r0[2] };
                                int sd = wall_side(qq, n);
                                if (sd) {
                                    found++;
                                    fprintf(stderr, "[hero_wall] Deckungsstand (%.0f, %.0f) Blick (%.0f, %.0f) Kante nach %.0f in (%.0f, %.0f), Seite %d\n",
                                            x, z, ddx, ddz, s2, ax, az, sd);
                                    break;
                                }
                            }
                        }
                    }
            if (!found) fprintf(stderr, "[hero_wall] kein Deckungsstand mit Aussenkante im Umkreis %.0f\n", R);
        }
    }

    /* Die DC-Sonde schiesst von ctx+0x5c aus -- Fuesse+80 (665/666). Der
     * Port nimmt dieselbe Hoehe, aber entlang der Blickrichtung. */
    float a[3] = { pos[0], pos[1] + probe_height(), pos[2] };
    float b[3] = { a[0] + fx * HERO_WALL_REACH, a[1], a[2] + fz * HERO_WALL_REACH };

    /* (786) Wie der DC zuerst entgegen der gemerkten Normalen tasten --
     * sonst verliert der Port die Wand, sobald die Gierfuehrung Jack an ihr
     * entlang gedreht hat, und ctx+0x328 erreicht die 1 nie.  Erst wenn das
     * nichts trifft, der Vorwaertsstrahl als Saat wie bisher. */
    ActHit h;
    float dx = fx, dz = fz;
    int hit = 0;
    if (g_have_normal) {
        float bn[3] = { a[0] - g_normal[0] * HERO_WALL_REACH, a[1], a[2] - g_normal[2] * HERO_WALL_REACH };
        hit = wall_q(a, bn, &h);
        if (hit) { dx = -g_normal[0]; dz = -g_normal[2]; }
    }
    if (!hit) hit = wall_q(a, b, &h);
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
                if (nx * dx + nz * dz > 0.0f) { nx = -nx; nz = -nz; }
                g_normal[0] = nx; g_normal[1] = 0.0f; g_normal[2] = nz;
            }
        }
    }

    contact_step(hit, g);
    g_have_normal = hit;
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

/* ------------------------------------------------------------------ */
/* (1025) Die Wand-Deckung, wie FUN_8c111862 sie wirklich fuehrt       */
/* ------------------------------------------------------------------ */

static int   g_cover;          /* ctx+0x324, die Deckung haelt */
static float g_cover_ramp;     /* ctx+0x348 */
static int   g_y_prev;         /* ctx+0x350: Y im Vorbild */
static int   g_turn_fast;      /* (1030) ctx+0x37c */

int hero_wall_cover_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WALL_COVER"); on = !(e && e[0] == '0'); }
    return on;
}

int  hero_wall_cover_active(void) { return g_cover; }
static int g_peek;
void hero_wall_cover_leave(void)  { g_cover = 0; g_cover_ramp = 0.0f; g_peek = 0; g_turn_fast = 0; }

/* Vorwaertswert ctx+0xe4 an der Wand (0x8c111bf8..0x8c111c54) */
float hero_wall_cover_forward(void)
{
    float w = g_cover_ramp;
    return (w > 0.5f) ? (w - 1.0f) * 1.2f : -(w * 0.8f) - 0.2f;
}

/* Eine senkrechte Wand auf dem Strahl a -> b?  Normale zu Jack hin. */
static int vertical_hit(const float a[3], const float b[3], float n_out[3])
{
    ActHit h;
    if (!wall_q(a, b, &h)) return 0;
    float nl = sqrtf(h.normal[0] * h.normal[0] + h.normal[1] * h.normal[1] + h.normal[2] * h.normal[2]);
    if (nl < 1e-6f || fabsf(h.normal[1] / nl) >= HERO_WALL_FLAT) return 0;
    float nx = h.normal[0], nz = h.normal[2], hl = sqrtf(nx * nx + nz * nz);
    if (hl < 1e-6f) return 0;
    nx /= hl; nz /= hl;
    float dx = b[0] - a[0], dz = b[2] - a[2];
    if (nx * dx + nz * dz > 0.0f) { nx = -nx; nz = -nz; }   /* zur Sonde zurueck */
    n_out[0] = nx; n_out[1] = 0.0f; n_out[2] = nz;
    return 1;
}

/* (1924) 0x8c2e1d6c = ctx+0x358, "no cover here": set each tick by trigger zone
 * 255 (0x8c04ecb6, FUN_8c04ec14) and by API[245] (HQ_1, zone 100), read by the
 * entry alone (0x8c111896), cleared at the end of the hero's tick (FUN_8c10ee2c).
 * A cover already taken stays.  HH_WALL_NOCOVER_OLD=1 = the old, never set. */
static int g_cover_block = 0;
void hero_wall_cover_forbid(void) { g_cover_block = 1; }
void hero_wall_cover_tick_end(void) { g_cover_block = 0; }
static int cover_forbidden(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_WALL_NOCOVER_OLD"); old = e && e[0] == '1'; }
    return g_cover_block && !old;
}

float hero_wall_cover_tick(const float pos[3], float yaw, int y_down, float g)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_HERO_WALL_TRACE") ? 1 : 0;
    float a[3] = { pos[0], pos[1] + probe_height(), pos[2] };      /* ctx+0x50, das Becken (1859) */

    /* 0x8c104c14: Y neu gedrueckt in der Deckung -> heraus */
    if (g_cover && !g_y_prev && y_down) {
        hero_wall_cover_leave();
        if (tr) fprintf(stderr, "[hero_wall] Deckung verlassen (Y)\n");
    }
    /* 0x8c111862..0x8c111b04: ohne Deckung und mit Y -- acht Strahlen zu
     * 70 im 45-Grad-Raster; eine senkrechte Wand, deren beide Seiten
     * weitergehen (Seite 0), startet sie.  ctx+0x350 = 1 */
    else if (!g_cover && y_down && !g_y_prev && cover_forbidden()) {
        if (tr) fprintf(stderr, "[hero_wall] Deckung gesperrt (Zone 255 / API[245])\n");
    }
    else if (!g_cover && y_down && !g_y_prev) {
        float fx, fz;
        obj_forward_from_yaw(yaw, &fx, &fz);
        for (int k = 0; k < 8 && !g_cover; k++) {
            float ang = (float)k * 0.7853982f, c = cosf(ang), s = sinf(ang);
            float dx = fx * c - fz * s, dz = fx * s + fz * c;
            float b[3] = { a[0] + dx * HERO_WALL_REACH, a[1], a[2] + dz * HERO_WALL_REACH };
            float n[3];
            if (!vertical_hit(a, b, n)) { if (tr) fprintf(stderr, "[hero_wall]   Strahl %d: keine senkrechte Wand\n", k); continue; }
            g_side_reach = seed_old() ? 0.0f : 35.0f;
            int sd = wall_side(pos, n);
            g_side_reach = 0.0f;
            if (tr) fprintf(stderr, "[hero_wall]   Strahl %d: Wand n=(%.2f, %.2f), Seite %d\n", k, n[0], n[2], sd);
            if (sd != 0) { if (seed_old()) continue; break; }   /* 0x8c1119e0 -> 0x8c111aba: the first wall decides, the scan ends (1873) */
            g_normal[0] = n[0]; g_normal[1] = 0.0f; g_normal[2] = n[2];
            g_have_normal = 1; g_cover = 1; g_cover_ramp = 0.0f;
            g_turn_fast = 1;                                 /* 0x8c111aae: ctx+0x37c = 1 */
            if (tr) fprintf(stderr, "[hero_wall] Deckung: Wand n=(%.2f, %.2f) im Strahl %d\n", n[0], n[2], k);
        }
    }
    g_y_prev = y_down;

    /* 0x8c111bc4: in der Deckung rampt ctx+0x348 (der Vorwaertswert folgt) */
    if (g_cover) { g_cover_ramp += 0.15f * g; if (g_cover_ramp > 1.0f) g_cover_ramp = 1.0f; }

    /* 0x8c111d98: die Sonde entgegen der Normalen haelt die Deckung */
    int hit = 0;
    if (g_cover) {
        float b[3] = { a[0] - g_normal[0] * HERO_WALL_REACH, a[1], a[2] - g_normal[2] * HERO_WALL_REACH };
        float n[3];
        hit = vertical_hit(a, b, n);
        if (hit) { g_normal[0] = n[0]; g_normal[2] = n[2]; }
        else {
            hero_wall_cover_leave();
            if (tr) fprintf(stderr, "[hero_wall] Deckung verlassen (Wand zu Ende)\n");
        }
    }
    contact_step(hit, g);
    if (!hit) { g_side = 0; ramp(&g_weight, 0.0f, g); return yaw; }

    g_side = wall_side(pos, g_normal);
    {   /* HH_PEEK_FORCE_SIDE=<-1|1>: Pruefhilfe -- die Kantenseite vorgeben,
         * sobald die Deckung 1 s steht (kopflos findet man selten eine
         * Aussenkante mit freier Mitte daneben) */
        static int fs = -2, n = 0;
        if (fs == -2) { const char *e = getenv("HH_PEEK_FORCE_SIDE"); fs = e ? atoi(e) : 0; }
        if (fs && ++n > 30) g_side = fs;
    }
    ramp(&g_weight, (float)g_side, g);

    /* 0x8c111d3c/0x8c111dc0: Ziel = atan2(n.x, n.z) + pi in DC-Gier, also
     * Blick ENTLANG der Normalen -- der Ruecken an der Wand */
    float target = obj_yaw_for_direction(g_normal[0], g_normal[2]);
    float err = wrap_pi(target - yaw);
    /* (1030) 0x8c106130..0x8c1061e4: right after the seed (ctx+0x37c) the
     * hero controller turns him fast -- 0.32 * err a tick, at most 30 deg --
     * until |err| < 0.1; only then the 0.1 guidance below.  HH_WALL_FASTTURN=0 = ohne */
    {
        static int ft = -1;
        if (ft < 0) { const char *fe = getenv("HH_WALL_FASTTURN"); ft = !(fe && fe[0] == '0'); }
        if (ft && g_turn_fast) {
            float st = 0.32f * err * g, cap = 0.5235988f * g;
            if (st >  cap) st =  cap;
            if (st < -cap) st = -cap;
            yaw += st;
            err = wrap_pi(target - yaw);
            if (fabsf(err) < 0.1f) g_turn_fast = 0;
        }
    }
    float k = HERO_WALL_SLIDE * g;
    if (k > 1.0f) k = 1.0f;
    if (tr) {
        static int n = 0;
        if ((++n % 30) == 1)
            fprintf(stderr, "[hero_wall] Deckung n=(%.2f, %.2f) Seite %d Kontakt %.2f vorwaerts %.2f, Fehler %.1f Grad, bei (%.0f, %.0f)\n",
                    g_normal[0], g_normal[2], g_side, g_contact, hero_wall_cover_forward(), err * 57.2957795f, pos[0], pos[2]);
    }
    return yaw + err * k;
}

/* ------------------------------------------------------------------ */
/* (1026) Spaehen an der Wandkante, ctx+0x158 / ctx+0x154              */
/* ------------------------------------------------------------------ */

/* g_peek (ctx+0x158: 0, 1 hinaus, -1 zurueck) steht oben */
static float g_peek_t;          /* ctx+0x154 */
static int   g_peek_stay;       /* ctx+0x15c */
static float g_peek_from[3];    /* ctx+0x178 */
static float g_peek_to[3];      /* ctx+0x16c */
static float g_peek_yaw0;       /* ctx+0x164 */
static float g_peek_yaw1;       /* ctx+0x160 */
static float g_peek_aim;        /* ctx+0x168, +-45 Grad */
static float g_peek_acc;

int hero_wall_peek_active(void) { return g_peek != 0; }
int hero_wall_peek_dir(void) { return g_peek; }
float hero_wall_peek_time(void) { return g_peek_t; }

static float ease(float x) { return 0.5f - 0.5f * cosf(3.14159265f * x); }   /* FUN_8c0fed4c */

/* (1039) 0x8c1041d4..0x8c10423c: vor dem Spaehen prueft der DC das Ziel
 * ctx+0x16c (+ der Koerperversatz ctx+0x40) mit einer KUGEL vom Radius 40
 * gegen _col (FUN_8c03fef8 baut die Abfrage, FUN_8c0440b0 laeuft den Baum,
 * Maske 0x100); ein Treffer bricht ab (0x8c10423e).  ctx+0x40 ist clip-
 * abhaengig (0x8c10ab9c..0x8c10ae9c): waagrecht 20..45 entlang Blick oder
 * Normale, y = ctx+0x78 - ctx+0x54 + 100 -- hier nur die 100, der kleine
 * Waagrechtversatz fehlt.  Die Kugel wie in hero_body.c: acht waagrechte
 * Sonden der Laenge 40.  HH_PEEK_SPHERE=0 = alt. */
static int peek_sphere_blocked(const GameObject *jack, const float to[3])
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PEEK_SPHERE"); on = !(e && e[0] == '0'); }
    if (!on) return 0;
    float c[3] = { to[0], to[1] + 100.0f, to[2] };
    /* (1256) the geometry half is now the ROM's own sphere walk FUN_8c0440b0
     * (r 40, mask 0x100 -- act_query_sphere_rom, bench t_acts); the object
     * hulls (FUN_8c03fef8) keep the eight probes.  HH_PEEK_SPHERE_ROM=0 =
     * the eight probes for both. */
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_PEEK_SPHERE_ROM"); rom = !(e && e[0] == '0'); }
    if (rom && asb_collision_sphere_rom(c, 40.0f, 0x100u)) return 1;
    for (int i = 0; i < 8; i++) {
        float ang = (float)i * 3.14159265f / 4.0f;
        float b[3] = { c[0] + sinf(ang) * 40.0f, c[1], c[2] + cosf(ang) * 40.0f };
        ActHit h;
        if (!rom && asb_collision_query_segment(c, b, &h)) return 1;
        float t, n[3];                       /* (1055) and the object hulls */
        if (hero_dyn_hull_hit(jack, c, b, &t, n)) return 1;
    }
    return 0;
}

/* (1704) ctx+0x340 and the eye behind the edge, ctx+0x16c / ctx+0x160.
 * FUN_8c103... clears the flag every tick (0x8c104078) and sets it
 * (0x8c104320) with wall contact (ctx+0x328 != 0), a wall end (ctx+0x338 !=
 * 0), sphere and way to the point behind the edge free; stepping out
 * (ctx+0x158 == 1) sets it too (0x8c1046d0).  Returns the flag; *eye = 1
 * when FUN_8c10dad4 scores from E / yaw (0x8c10daec..0x8c10db10: the flag, or
 * stepping out or back with ctx+0x154 < 1). */
int hero_wall_edge_view(const GameObject *jack, float E[3], float *yaw, int *eye)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WALL_EDGE_TARGET"); on = !(e && e[0] == '0'); }
    *eye = 0;
    if (!on || !jack) return hero_wall_end();
    if (g_peek) {
        memcpy(E, g_peek_to, sizeof g_peek_to); *yaw = g_peek_yaw1;
        *eye = g_peek == 1 || g_peek_t < 1.0f;
        if (g_peek == 1 && g_peek_t >= 1.0f) *yaw = jack->rot[1];   /* PORT: the stick's turn (ctx+0x168) */
        return g_peek == 1;
    }
    if (!(g_cover && g_side != 0 && g_contact > 0.0f)) return 0;
    float sx = (g_side < 0) ? -g_normal[2] : g_normal[2];
    float sz = (g_side < 0) ?  g_normal[0] : -g_normal[0];
    float to[3] = { jack->pos[0] + sx * 90.0f, jack->pos[1], jack->pos[2] + sz * 90.0f };
    float a[3] = { jack->pos[0], jack->pos[1] + probe_height(), jack->pos[2] };
    float b[3] = { to[0], to[1] + probe_height(), to[2] };
    ActHit h;
    if (peek_sphere_blocked(jack, to) || wall_q(a, b, &h)) return 0;
    memcpy(E, to, sizeof to);
    *yaw = obj_yaw_for_direction(g_normal[0], g_normal[2]) + 3.14159265f;
    *eye = 1;
    return 1;
}

/* (1711) FUN_8c111428, called by every stepping-out tick with ctx+0x154 != 1
 * (0x8c10494c): with a target the offset ctx+0x168 becomes the yaw to it
 * (ctx+0x24c) minus the yaw behind the edge (ctx+0x160) -- 0 when that is
 * more than 45 degrees.  The stick adds to it only once he is out.  Without
 * it he stood parallel to the wall, beside his target.
 * HH_PEEK_TURN_OLD=1 = alt. */
static void peek_aim_at_target(const GameObject *jack)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_PEEK_TURN_OLD"); old = (e && e[0] == '1'); }
    int o = old ? -1 : hero_target_locked();
    ObjectManager *mgr = objman_get_global();
    const GameObject *t = (mgr && o >= 0 && o < mgr->count) ? mgr->slots[o] : NULL;
    if (!t) return;
    float ty = obj_yaw_for_direction(t->pos[0] - jack->pos[0], t->pos[2] - jack->pos[2]);
    hero_target_aim_angles(NULL, NULL, &ty);              /* (1820) ctx+0x24c itself */
    float d = ty - g_peek_yaw1;
    d = remainderf(d, 6.28318531f);
    g_peek_aim = fabsf(d) > 0.7853982f ? 0.0f : d;
}

int hero_wall_peek_tick(GameObject *jack, int aim_held, int has_weapon, float stick_x, int crouched, float g)
{
    static int on = -1, tr = -1;
    if (on < 0) { const char *e = getenv("HH_WALL_PEEK"); on = !(e && e[0] == '0'); }
    if (tr < 0) tr = getenv("HH_HERO_WALL_TRACE") ? 1 : 0;
    if (!on || !jack) return 0;
    {   /* HH_PEEK_TEST=<n>: n Bilder nach Deckungsbeginn den Abzug halten */
        static int at = -2, n = 0, dur = 150;      /* "<n>[:<Dauer>]" */
        if (at == -2) { const char *e = getenv("HH_PEEK_TEST"); at = -1; if (e) sscanf(e, "%d:%d", &at, &dur); }
        if (at >= 0) { if (g_cover || g_peek) n++; else n = 0;
                       if (n >= at && n < at + dur) { aim_held = 1; has_weapon = 1; } }
    }
    g_peek_acc += g;
    while (g_peek_acc >= 1.0f) {
        g_peek_acc -= 1.0f;
        if (g_peek == 0) {
            /* 0x8c1040ec..0x8c10439c: an der Kante (|ctx+0x33c| == 1), Abzug, Waffe */
            if (!(g_cover && g_side != 0 && fabsf(g_weight) >= 1.0f && aim_held && has_weapon)) continue;
            /* (1873) 0x8c1040aa / 0x8c10434a: ctx+0x12c -- not while he reloads or the fire button is still down */
            if (!seed_old() && (hero_weapon_reloading() || hero_weapon_fire_held())) continue;
            float sx = (g_side < 0) ? -g_normal[2] : g_normal[2];
            float sz = (g_side < 0) ?  g_normal[0] : -g_normal[0];
            float to[3] = { jack->pos[0] + sx * 90.0f, jack->pos[1], jack->pos[2] + sz * 90.0f };
            float a[3] = { jack->pos[0], jack->pos[1] + probe_height(), jack->pos[2] };
            float b[3] = { to[0], to[1] + probe_height(), to[2] };
            ActHit h;
            if (peek_sphere_blocked(jack, to)) {                          /* 0x8c104236: Kugel 40 am Ziel */
                if (tr) fprintf(stderr, "[hero_wall] Spaehen: Ziel zu eng (Kugel 40)\n");
                continue;
            }
            if (wall_q(a, b, &h)) {          /* 0x8c104260: der Weg muss frei sein
                                                                     * (FUN_8c046e96, ein statischer Baum --
                                                                     * keine Objekthuellen) */
                if (tr) fprintf(stderr, "[hero_wall] Spaehen: Weg zur Ecke versperrt\n");
                continue;
            }
            memcpy(g_peek_from, jack->pos, sizeof g_peek_from);
            memcpy(g_peek_to, to, sizeof g_peek_to);
            g_peek_yaw0 = obj_yaw_for_direction(g_normal[0], g_normal[2]);       /* ctx+0x164 */
            g_peek_yaw1 = g_peek_yaw0 + (g_side > 0 ? 3.14159265f : -3.14159265f); /* ctx+0x160 */
            g_peek = 1; g_peek_t = 0.0f; g_peek_aim = 0.0f;
            if (tr) fprintf(stderr, "[hero_wall] Spaehen: Seite %d, nach (%.0f, %.0f)\n", g_side, to[0], to[2]);
        } else if (g_peek == 1) {
            if (g_peek_t < 1.0f) {                                   /* 0x8c104a24: 10 Takte */
                peek_aim_at_target(jack);
                g_peek_t += 0.1f;
                if (g_peek_t >= 1.0f) { g_peek_t = 1.0f; g_peek_stay = 5; }      /* 0x8c104a44: ctx+0x15c */
            } else {
                /* 0x8c1046e0: der Stick dreht den Zielversatz, 6 bzw. 4 Grad */
                g_peek_aim += (crouched ? 0.06981317f : 0.1047198f) * stick_x;
                if (g_peek_aim >  0.7853982f) g_peek_aim =  0.7853982f;
                if (g_peek_aim < -0.7853982f) g_peek_aim = -0.7853982f;
                if (g_peek_stay > 0) g_peek_stay--;                              /* (1873) 0x8c1048da */
                if (!aim_held && (seed_old() || g_peek_stay == 0)) { g_peek = -1; if (tr) fprintf(stderr, "[hero_wall] Spaehen: zurueck\n"); }
            }
        } else {                                                     /* 0x8c104bf2 */
            g_peek_t -= 0.1f;
            if (g_peek_t <= 0.0f) { g_peek_t = 0.0f; g_peek = 0; g_peek_aim = 0.0f;
                                    /* t = 0: Kontakt 1 - 0 / 0,3, und er steht wieder am Ausgangspunkt */
                                    g_contact = 1.0f;
                                    jack->pos[0] = g_peek_from[0]; jack->pos[2] = g_peek_from[2];
                                    jack->rot[1] = g_peek_yaw0;
                                    if (tr) fprintf(stderr, "[hero_wall] Spaehen: wieder in Deckung\n"); }
        }
    }
    if (!g_peek) return 0;
    /* (1034) 0x8c104818 / 0x8c104b0c: while he steps out or back, the wall
     * contact ctx+0x328 = 1 - ctx+0x154 / 0.3 (0 from 0.3 on) -- so the
     * camera state (786) leaves the wall camera, and the cover tick (paused
     * while peeking) must not hold it at 1 */
    g_contact = 1.0f - g_peek_t / 0.3f;
    if (g_contact < 0.0f) g_contact = 0.0f;
    {   /* HH_PEEK_SHOT=<praefix>: ein Bild, kurz nachdem er ganz draussen steht */
        static int shot = 0, full = 0;   /* HH_PEEK_SHOT_AFTER Aufrufe danach (30) */
        const char *ps = getenv("HH_PEEK_SHOT");
        static int after = -1;
        if (after < 0) { const char *e = getenv("HH_PEEK_SHOT_AFTER"); after = e ? atoi(e) : 30; }
        if (ps && !shot && g_peek == 1 && g_peek_t >= 1.0f && ++full >= after) {
            shot = 1; char p2[512]; snprintf(p2, sizeof p2, "%s_peek.ppm", ps);
            void kmySaveScreenshot(const char *path);
            kmySaveScreenshot(p2);
        }
    }
    /* 0x8c109acc..0x8c109b8a: Ort und Gier gleiten mit ease(ctx+0x154) */
    float e = ease(g_peek_t);
    jack->pos[0] = g_peek_from[0] + (g_peek_to[0] - g_peek_from[0]) * e;
    jack->pos[2] = g_peek_from[2] + (g_peek_to[2] - g_peek_from[2]) * e;
    jack->rot[1] = g_peek_yaw0 + (g_peek_yaw1 - g_peek_yaw0) * e + g_peek_aim;
    if (tr) { static int n = 0; if ((++n % 4) == 1)
        fprintf(stderr, "[hero_wall]   Spaehen t %.1f ease %.2f: (%.0f, %.0f) Gier %.0f Grad (von %.0f)\n", g_peek_t, e,
                jack->pos[0], jack->pos[2], jack->rot[1] * 57.29578f, g_peek_yaw0 * 57.29578f); }
    return 1;
}
