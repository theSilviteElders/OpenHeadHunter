/* (1748) see laser_gate.h */
#include "hero_crouch.h"
#include "laser_gate.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asb_vm.h"
#include "hero_gear.h"
#include "object.h"
#include "player_hp.h"
#include "projectile.h"

int  asb_enemy_index_for_object(int handle);
void object_start_clip0(GameObject *obj, int loop);
void asb_area_hazard(int src, float bx, float by, float bz, float inner, float outer, float max_damage, int mask);
int  asb_dec_query_segment_mode3(const float a[3], const float b[3], unsigned mask, ActHit *out);
int  asb_dec_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);

#define GATES 16                         /* the DC does not check; nine are used */
static struct { int beam, a, b; } g[GATES];
static int g_n;

static int trace(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_LASERGATE_TRACE"); v = e ? atoi(e) : 0; }
    return v;
}
static int on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_LASERGATE"); v = !(e && e[0] == '0'); }
    return v;
}
static GameObject *obj_of(int h)
{
    ObjectManager *m = objman_get_global();
    return (m && h >= 0 && h < m->count) ? m->slots[h] : NULL;
}

void laser_gate_reset(void) { g_n = 0; }

void laser_gate_add(int beam, int a, int b)
{
    if (!on() || g_n >= GATES) return;
    GameObject *o[3] = { obj_of(beam), obj_of(a), obj_of(b) };
    if (trace()) fprintf(stderr, "[lasergate] %d: '%s' '%s' '%s'\n", g_n, o[0] ? o[0]->name : "-",
                         o[1] ? o[1]->name : "-", o[2] ? o[2]->name : "-");
    if (!o[0] || !o[1] || !o[2]) return;
    g[g_n].beam = beam; g[g_n].a = a; g[g_n].b = b; g_n++;
    for (int i = 0; i < 3; i++) object_start_clip0(o[i], 1);
}

static void tick(void)
{
    static int always = -1;                               /* HH_LASERGATE=2: drawn without the goggles (a test) */
    if (always < 0) { const char *e = getenv("HH_LASERGATE"); always = e && e[0] == '2'; }
    int see = always || hero_gear_goggles();
    for (int i = 0; i < g_n; i++) {
        GameObject *l = obj_of(g[i].beam), *oa = obj_of(g[i].a), *ob = obj_of(g[i].b);
        if (!l || !oa || !ob) continue;
        l->row_ovr_mask = 0xffff;                         /* every row: 255 or 0 */
        memset(l->row_ovr, see ? 255 : 0, sizeof l->row_ovr);

        float A[3], B[3], t = 0.0f; ActHit h;
        memcpy(A, oa->pos, 12); memcpy(B, ob->pos, 12);
        if (trace() > 1) {
            static int n = 0;
            if (n++ % (30 * g_n) < g_n)
                fprintf(stderr, "[lasergate] %d: (%.0f, %.0f, %.0f) - (%.0f, %.0f, %.0f), Strahl (%.0f, %.0f, %.0f), _dec %d, Objekt %d\n",
                        i, A[0], A[1], A[2], B[0], B[1], B[2], l->pos[0], l->pos[1], l->pos[2],
                        asb_dec_query_segment_rom(A, B, 2, 0x1000u, &h), projectile_object_on_segment(A, B, &t));
        }
        if (asb_dec_query_segment_mode3(A, B, 0x1000u, &h)) continue;
        int hit = projectile_object_on_segment(A, B, &t);
        if (hit < 0) continue;
        int hero = hit == asb_get_player_slot();
        if (!hero && asb_enemy_index_for_object(hit) < 0) continue;
        if (hero && player_hp_get() <= 0.0f) continue;   /* PORT: the dead Jack lies in it */
        GameObject *v = obj_of(hit);
        /* (1784) the DC's object origin of the hero is his hip, as ctx+0x50 */
        float c[3] = { A[0], v->pos[1] + (hero && !getenv("HH_BLAST_HERO_OLD") ? hero_hip_height() : 0.0f), A[2] };
        if (fabsf(A[1] - B[1]) < 50.0f) {                 /* FUN_8c097a0c(A, B, him) */
            float dx = B[0] - A[0], dz = B[2] - A[2], dd = dx * dx + dz * dz;
            float k = dd > 0.0f ? ((v->pos[0] - A[0]) * dx + (v->pos[2] - A[2]) * dz) / dd : 0.0f;
            c[0] += k * dx; c[2] += k * dz;
        }
        if (trace()) fprintf(stderr, "[lasergate] %d trifft '%s' bei (%.0f, %.0f, %.0f), HP %.0f\n", i, v->name,
                             c[0], c[1], c[2], player_hp_get());
        asb_area_hazard(g[i].beam, c[0], c[1], c[2], 50.0f, 50.0f, hero ? 20.0f : 5.0f, hero ? 1 : 2);
    }
}

void laser_gate_tick(int ticks)
{
    for (int k = 0; k < ticks; k++) tick();
}
