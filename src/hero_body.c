/* hero_body.c -- see hero_body.h. */
#include <math.h>
#include <stdio.h>
#include "asw_loader.h"
#include "kamui2.h"   /* kmyGetFrameCount (HH_SPHERE_CMP) */
#include <stdlib.h>
#include <string.h>
#include "hero_body.h"
#include "object.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "aob_loader.h"
#include "aoa_loader.h"
#include "hull_world.h"
#include "act_sweep.h"
#include "hero_crouch.h"
#include "hero_roll.h"
#include "hero_wall.h"

/* (1055) FUN_8c03fef8, the dynamic half of every collision query: every
 * other object (type 3, visible, obj+0x1e3 set, within its type radius)
 * hands in the triangles of its COLS hulls whose flags match the query
 * mask -- 0x100 for the hero's walk (FUN_8c044e1c) -- transformed by its
 * node's matrix (FUN_8c010080).  The port takes the object's own
 * transform (obj_local_to_world, the renderer's mapping; door hulls hang
 * on the root) and tests the same eight body probes against them; the
 * reach test is the ROM's (type radius + 40 + length).
 * Returns the nearest hit along a <- b, or 0.  HH_DYN_HULLS=0 = alt.
 * hero_wall.c's peek sphere (0x8c10421e, the same function) uses it too. */
static int seg_tri(const float a[3], const float b[3], const float p0[3], const float p1[3],
                   const float p2[3], float *t_out, float n_out[3])
{
    float e1[3] = { p1[0]-p0[0], p1[1]-p0[1], p1[2]-p0[2] };
    float e2[3] = { p2[0]-p0[0], p2[1]-p0[1], p2[2]-p0[2] };
    float d[3]  = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
    float h[3]  = { d[1]*e2[2]-d[2]*e2[1], d[2]*e2[0]-d[0]*e2[2], d[0]*e2[1]-d[1]*e2[0] };
    float det = e1[0]*h[0] + e1[1]*h[1] + e1[2]*h[2];
    if (fabsf(det) < 1e-6f) return 0;
    float inv = 1.0f / det;
    float sv[3] = { a[0]-p0[0], a[1]-p0[1], a[2]-p0[2] };
    float u = inv * (sv[0]*h[0] + sv[1]*h[1] + sv[2]*h[2]);
    if (u < 0.0f || u > 1.0f) return 0;
    float q[3] = { sv[1]*e1[2]-sv[2]*e1[1], sv[2]*e1[0]-sv[0]*e1[2], sv[0]*e1[1]-sv[1]*e1[0] };
    float v = inv * (d[0]*q[0] + d[1]*q[1] + d[2]*q[2]);
    if (v < 0.0f || u + v > 1.0f) return 0;
    float t = inv * (e2[0]*q[0] + e2[1]*q[1] + e2[2]*q[2]);
    if (t < 0.0f || t > 1.0f) return 0;
    *t_out = t;
    n_out[0] = e1[1]*e2[2]-e1[2]*e2[1]; n_out[1] = e1[2]*e2[0]-e1[0]*e2[2]; n_out[2] = e1[0]*e2[1]-e1[1]*e2[0];
    return 1;
}

int hero_dyn_hull_hit(const GameObject *self, const float a[3], const float b[3], float *t, float n[3])
{
    return dyn_hull_hit_mask(self, a, b, 0x100u, t, n);
}

static int s_hit_obj = -1;          /* (1739) */
int dyn_hull_hit_object(const float a[3], const float b[3], unsigned mask)
{
    float t, n[3];
    return dyn_hull_hit_mask(NULL, a, b, mask, &t, n) ? s_hit_obj : -1;
}

int dyn_hull_hit_mask(const GameObject *self, const float a[3], const float b[3], unsigned mask,
                      float *t, float n[3])
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_DYN_HULLS"); on = !(e && e[0] == '0'); }
    if (!on) return 0;
    ObjectManager *m = objman_get_global();
    int hit = 0; float best = 2.0f;
    for (int i = 0; i < m->count; i++) {
        const GameObject *ob = m->slots[i];
        if (!ob || ob == self || !(ob->flags & OBJ_FLAG_ACTIVE) || !(ob->flags & OBJ_FLAG_VISIBLE)) continue;
        const AOBModel *md = ob->aob_model;
        if (!md || md->hull_count <= 0) continue;
        /* 0x8c03ffa4/0x8c040004: typ+0xc (RADI, 0x8c0c04a8) + the query's
         * sphere (40, fr4) + its length (fr5), against the start point */
        float dx = ob->pos[0] - a[0], dy = ob->pos[1] - a[1], dz = ob->pos[2] - a[2];
        float lx = b[0] - a[0], ly = b[1] - a[1], lz = b[2] - a[2];
        float reach = md->radius + 40.0f + sqrtf(lx * lx + ly * ly + lz * lz);
        if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
        {   /* HH_HULL_DUMP=<Objekt>: Weltausdehnung der Huelle, wenn sie sich bewegt hat */
            static int want = -2; static float last = 1e9f;
            if (want == -2) { const char *e = getenv("HH_HULL_DUMP"); want = e ? atoi(e) : -1; }
            if (want == i && ob->rot[1] != last) {
                float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
                for (int v = 0; v < md->hull_nverts; v++) {
                    float w[3]; obj_local_to_world(ob, md->hull_verts[v], w);
                    for (int j = 0; j < 3; j++) { if (w[j] < lo[j]) lo[j] = w[j]; if (w[j] > hi[j]) hi[j] = w[j]; }
                }
                last = ob->rot[1];
                fprintf(stderr, "[hull] Objekt %d Gier %.0f: x %.0f..%.0f  y %.0f..%.0f  z %.0f..%.0f\n",
                        i, ob->rot[1] * 57.29578f, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
            }
        }
        for (int h = 0; h < md->hull_count; h++) {
            if (!(md->hulls[h].flags & mask)) continue;           /* 0x100 the walk's, 0x80 the camera's */
            for (int k = 0; k < md->hulls[h].ntri; k++) {
                const uint16_t *tr = md->hull_tris[md->hulls[h].tri0 + k];
                float w[3][3];
                int ok = 1;
                for (int j = 0; j < 3; j++) {
                    if (tr[j] >= md->hulls[h].nvert) { ok = 0; break; }
                    obj_hull_point_world(ob, h, md->hull_verts[md->hulls[h].vert0 + tr[j]], w[j]);   /* (1111) */
                }
                if (!ok) continue;
                float tt, nn[3];
                if (seg_tri(a, b, w[0], w[1], w[2], &tt, nn) && tt < best) {
                    best = tt; memcpy(n, nn, sizeof nn); hit = 1; s_hit_obj = i;
                }
            }
        }
    }
    if (hit) *t = best;
    return hit;
}

/* ------------------------------------------------------------------
 * (1273) THE HERO'S WALK, as the ROM does it: FUN_8c044e1c (called from the
 * object loop FUN_8c04bb68 via FUN_8c04d830, right after the object tick
 * FUN_8c0f1d84) sweeps a sphere of radius 40, mask 0x100, from the last
 * resolved body point ctx+0x34 to the new one (object translation +
 * ctx+0x40), both lowered by 20, through FUN_8c0444e2:
 *   FUN_8c044380(from -> to, collect = 1): if the sphere is clear at `to`,
 *     take it; else if it touches at `from`, stay; else bisect between from (clear) and to until they
 *     are <= 0.1 apart -- the result is the clear end; with `collect`, the
 *     polygons touching the sphere at the blocked end become contacts
 *     (FUN_8c043e70 static, FUN_8c0405e4 hulls; records of normal, D and
 *     corners, FUN_8c03e0d8).
 *   |result - to| <= 0.1: done.  Else for each contact i: N_i = unit(
 *     nearest point of polygon i (FUN_8c03e646) - result); P = to moved onto
 *     the plane through `result` normal to N_i; dir = unit(P - result); if
 *     no other contact j has N_j . dir > 0, move result -> P (collect = 0)
 *     and stop; else try the next i.
 * "Touches" = FUN_8c044312: the static walk FUN_8c0440b0 or a COLS hull
 * triangle (FUN_8c0404bc), both with FUN_8c043c42's sphere/polygon test.
 * PORT: the sweep runs at feet + 80 - 20 (the port's body height, see the
 * HGT_ note below) and only its XZ result is applied -- the ground snap
 * keeps the height.  HH_HERO_SWEEP=0 = the old probes + wall slide. */
static float s_sw_r = 40.0f;          /* 40 hero/enemy, 15 spider (FUN_8c045000) */
#define SW_R      s_sw_r
static unsigned s_sw_mask = 0x100u;   /* 0x100 hero (FUN_8c044e1c), 0x200 enemies (FUN_8c044f08) */
#define SW_MASK   s_sw_mask
#define SW_MAXC   ACT_SWEEP_MAXC
typedef ActSweepPoly SwPoly;

static int sw_hull_polys(const GameObject *self, const float c[3], float r, SwPoly *out, int max)
{
    int n = 0;
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_DYN_HULLS"); on = !(e && e[0] == '0'); }
    if (!on) return 0;
    ObjectManager *m = objman_get_global();
    for (int i = 0; i < m->count && n < max; i++) {
        const GameObject *ob = m->slots[i];
        if (!ob || ob == self || !(ob->flags & OBJ_FLAG_ACTIVE) || !(ob->flags & OBJ_FLAG_VISIBLE)) continue;
        const AOBModel *md = ob->aob_model;
        if (!md || md->hull_count <= 0) continue;
        float dx = ob->pos[0] - c[0], dy = ob->pos[1] - c[1], dz = ob->pos[2] - c[2];
        float reach = md->radius + r;
        if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
        for (int h = 0; h < md->hull_count && n < max; h++) {
            if (!(md->hulls[h].flags & SW_MASK)) continue;
            for (int k = 0; k < md->hulls[h].ntri && n < max; k++) {
                const uint16_t *tr = md->hull_tris[md->hulls[h].tri0 + k];
                int ok = 1;
                for (int j = 0; j < 3; j++) {
                    if (tr[j] >= md->hulls[h].nvert) { ok = 0; break; }
                    obj_hull_point_world(ob, h, md->hull_verts[md->hulls[h].vert0 + tr[j]], out[n].v[j]);
                }
                if (!ok) continue;
                out[n].n = 3;
                if (act_sphere_touches((const float (*)[3])out[n].v, 3, c, r)) {
                    if (getenv("HH_HULL_WHO")) {   /* (1278) which object's hull the sphere touches */
                        static int said = 0;
                        if (said++ < 12) fprintf(stderr, "[sweep] Huelle: Objekt %d '%s' bei (%.0f, %.0f, %.0f) Huelle %d Flaggen %#x\n",
                                                 i, ob->name, ob->pos[0], ob->pos[1], ob->pos[2], h, md->hulls[h].flags);
                    }
                    n++;
                }
            }
        }
    }
    return n;
}

static int sw_touches(const GameObject *self, const float c[3])
{
    const ActTree *t = asb_collision_tree();
    if (t && act_query_sphere_rom(t, c, SW_R, SW_MASK)) return 1;
    SwPoly one;
    return sw_hull_polys(self, c, SW_R, &one, 1) > 0;
}

static int sw_contacts(const GameObject *self, const float c[3], SwPoly *out, int max)
{
    int n = 0;
    const ActTree *t = asb_collision_tree();
    if (t) {
        int idx[SW_MAXC];
        int k = act_sphere_contacts(t, c, SW_R, SW_MASK, idx, max);
        for (int i = 0; i < k; i++) {
            const ActPolygon *po = &t->polys[idx[i]];
            int m = po->vert_count > 32 ? 32 : po->vert_count;
            for (int j = 0; j < m; j++) memcpy(out[n].v[j], t->points[po->indices[j]], sizeof out[n].v[j]);
            out[n].n = m; n++;
        }
    }
    if (n < max) n += sw_hull_polys(self, c, SW_R, out + n, max - n);
    return n;
}

/* (1279) the move/slide core lives in act_sweep.c; this file is its world */
static int sw_w_touches(void *u, const float c[3]) { return sw_touches((const GameObject *)u, c); }
static int sw_w_contacts(void *u, const float c[3], SwPoly *out, int max) { return sw_contacts((const GameObject *)u, c, out, max); }
static void sw_sweep(const GameObject *self, const float from[3], const float to[3], float out[3], int *slid)
{
    ActSweepWorld w = { sw_w_touches, sw_w_contacts, (void *)self };
    act_sweep_slide(&w, from, to, out, slid);
}

/* (1869) ctx+0x40 / ctx+0x48, the body point's offset from the pelvis, by
 * ctx+0x4c (0x8c10ab5e..0x8c10ae42): 0 upright 20, 1 crouched 27, 2 rolling 27
 * (clip 37) or 45 (clip 38), 3 / 4 on a wall 20 * ctx+0x328 -- all along the
 * facing, each axis at most 10 a tick (FUN_8c0feee8) -- and 5 peeking 27, 6
 * climbing 20 along the wall's normal, set at once.  6 stays with the action
 * that owns him.  The port had 20 always.  HH_BODY_OFFSET_OLD=1 = alt. */
static float s_boff[2]; static int s_boff_set;
void hero_body_offset_tick(GameObject *o, float dt)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BODY_OFFSET_OLD"); old = e && e[0] == '1'; }
    if (old) { s_boff_set = 0; return; }
    float k = 20.0f, fx, fz;
    int cr = hero_crouch_active() || hero_crouch_busy(), rc = hero_roll_clip();
    if (hero_wall_peek_dir() != 0) {
        const float *n = hero_wall_normal();
        s_boff[0] = 27.0f * n[0]; s_boff[1] = 27.0f * n[2]; s_boff_set = 1;
        return;
    }
    if (rc) k = rc == 38 ? 45.0f : 27.0f;
    else if (hero_wall_contact() > 0.001f) k = 20.0f * hero_wall_contact();
    else if (cr) k = 27.0f;
    obj_forward_from_yaw(o->rot[1], &fx, &fz);
    float want[2] = { fx * k, fz * k }, step = 10.0f * dt * 30.0f;
    for (int i = 0; i < 2; i++) {
        float d = want[i] - s_boff[i];
        if (!s_boff_set || !o->phys_last_safe_valid || fabsf(d) <= step) s_boff[i] = want[i];
        else s_boff[i] += d > 0.0f ? step : -step;
    }
    s_boff_set = 1;
}

int hero_walk_sweep_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_SWEEP"); on = !(e && e[0] == '0'); }
    return on;
}

/* FUN_8c044e1c (hero, mask 0x100) / FUN_8c044f08 (enemy, mask 0x200, from =
 * ai+0x58, offset ai+0x64; called unconditionally from the enemy tick
 * FUN_8c058dce at 0x8c058e86).  `from` is the object's last resolved
 * position (phys_last_safe_*). */
static int bvalid = 0; static float bprev[2];   /* the hero's last body point */
/* (2051) HH_WALK_MAP="x0:x1:z0:z1:y:step": once -- where the hero's sphere is free
 * ('.', letter = ground height in steps of 25 from y), touches (#), or no ground (space). */
static void walk_map(const GameObject *o)
{
    static int done = 0; float x0, x1, z0, z1, y, st;
    const char *e = done ? NULL : getenv("HH_WALK_MAP");
    if (!e || kmyGetFrameCount() < 200) return;
    done = 1;
    if (sscanf(e, "%f:%f:%f:%f:%f:%f", &x0, &x1, &z0, &z1, &y, &st) != 6 || st <= 0.0f) return;
    for (float z = z0; z <= z1; z += st) {
        char row[400]; int n = 0;
        for (float x = x0; x <= x1 && n < 399; x += st) {
            float g; int sf;
            if (!asw_ground_probe(x, y, z, &g, &sf)) { row[n++] = ' '; continue; }
            float c[3] = { x, g + 80.0f, z };
            int k = (int)floorf((g - y) / 25.0f + 0.5f);
            row[n++] = sw_touches(o, c) ? '#' : k == 0 ? '.' : k > 0 ? (char)('A' + (k > 25 ? 25 : k - 1)) : (char)('a' + (k < -25 ? 25 : -k - 1));
        }
        row[n] = 0; fprintf(stderr, "[walkmap] z %6.0f |%s|\n", z, row);
    }
}
static void obj_walk_sweep(GameObject *o, unsigned mask, const char *tag)
{
    /* (1277) the hero's body offset ctx+0x40, measured in the running
     * original (3952 samples, two areas): |xz| = 20 (27 in state 1), along
     * the facing (cos to the walking direction: median 0.99).  ctx+0x34
     * keeps the body point WITH the offset, so a turn is swept too.
     * Enemies (ai+0x64) are not measured: offset 0.  HH_BODY_OFFSET=0 = off. */
    static int use_off = -1;
    if (use_off < 0) { const char *e = getenv("HH_BODY_OFFSET"); use_off = !(e && e[0] == '0'); }
    float ox = 0.0f, oz = 0.0f;
    int hero = (mask == 0x100u);
    if (hero && use_off) { obj_forward_from_yaw(o->rot[1], &ox, &oz); ox *= 20.0f; oz *= 20.0f;
                           if (s_boff_set) { ox = s_boff[0]; oz = s_boff[1]; } }
    /* (1277) measured in the running original (Flycast, S05_LAB): ctx+0x40 =
     * (-13.1, 2.0, -15.1), hip 94, feet -4 -> sphere centre = hip + 2 - 20 =
     * feet + 80 (was guessed as feet + 60) */
    float lift = 80.0f;
    float to[3] = { o->pos[0] + ox, o->pos[1] + lift, o->pos[2] + oz };
    /* a placement, not a step: FUN_8c0ff994 sets ctx+0x34 itself (the port's
     * teleports clear phys_last_safe_valid); a jump beyond any walk/run
     * speed (200 per frame) is one too */
    float px = o->phys_last_safe_x + ox, pz = o->phys_last_safe_z + oz;
    if (hero && use_off && bvalid) { px = bprev[0]; pz = bprev[1]; }
    float jx = to[0] - px, jz = to[2] - pz;
    float from[3] = { px, to[1], pz };   /* the height is the ground snap's */
    if (!o->phys_last_safe_valid || jx*jx + jz*jz > 200.0f * 200.0f) { from[0] = to[0]; from[2] = to[2]; }
    float res[3]; int slid = 0;
    s_sw_mask = mask;
    if (getenv("HH_HERO_SWEEP_WHY") && mask == 0x100u) {   /* what the sphere touches at `from`, by height */
        static int said = 0;
        if (said < 3 && sw_touches(o, from)) {
            said++;
            const ActTree *t = asb_collision_tree();
            for (float hy = 20.0f; hy <= 160.0f; hy += 20.0f) {
                float c[3] = { from[0], o->pos[1] + hy, from[2] };
                int st = t ? act_query_sphere_rom(t, c, SW_R, SW_MASK) : 0;
                SwPoly one; int dy = sw_hull_polys(o, c, SW_R, &one, 1);
                fprintf(stderr, "[sweep] steckt: Mitte Fuesse+%.0f statisch %d Huelle %d\n", hy, st, dy);
            }
        }
    }
    sw_sweep(o, from, to, res, &slid);
    s_sw_mask = 0x100u;
    if (getenv("HH_HERO_SWEEP_TRACE") && (fabsf(res[0]-to[0]) > 0.15f || fabsf(res[2]-to[2]) > 0.15f)) {
        static int said = 0;
        if (said++ < 100000) fprintf(stderr, "[sweep] %s '%s' (%.1f %.1f) -> (%.1f %.1f): %s (%.1f %.1f)\n", tag, o->name,
                                 from[0], from[2], to[0], to[2], slid ? "geglitten" : "gestoppt", res[0], res[2]);
    }
    if (hero && s_boff_set && bvalid && o->phys_last_safe_valid) {
        /* PORT (1879), not read in the ROM: hemmed in between a rail and a wall
         * the sphere stands still, and a growing or turning offset moves HIM --
         * off the walkway (no ground at 7 units further back) or up onto one 109
         * higher.  When the body point did not move, the offset alone may not
         * take him to other ground: he stays, and the offset stays with him. */
        float mx = res[0] - from[0], mz = res[2] - from[2];
        if (mx * mx + mz * mz < 0.25f && from[0] == px && from[2] == pz) {
            float nx = res[0] - ox, nz = res[2] - oz, g0, g1; int s0, s1;
            if ((nx != o->phys_last_safe_x || nz != o->phys_last_safe_z) &&
                asw_ground_probe(o->phys_last_safe_x, o->pos[1], o->phys_last_safe_z, &g0, &s0) &&
                (!asw_ground_probe(nx, o->pos[1], nz, &g1, &s1) || fabsf(g1 - g0) > 20.0f)) {
                ox = s_boff[0] = res[0] - o->phys_last_safe_x;
                oz = s_boff[1] = res[2] - o->phys_last_safe_z;
            }
        }
    }
    if (hero) { bprev[0] = res[0]; bprev[1] = res[2]; bvalid = 1; }
    if (hero) {   /* (1278) HH_BODY_LOG=<file>: the sphere centre per frame, in the
                   * format of .claude/work/flycast_walk/dcrec.py (body = centre + 20 y) */
        static FILE *lf = NULL; static int tried = 0; static long fr = 0;
        if (!tried) { tried = 1; const char *e = getenv("HH_BODY_LOG"); if (e) lf = fopen(e, "w"); }
        if (lf) { fprintf(lf, "%.3f pos %.2f %.2f %.2f body %.2f %.2f %.2f off %.2f 0 %.2f st 0 von %.2f %.2f nach %.2f %.2f steckt %d %d glitt %d\n", (double)(fr++) / 60.0,
                          res[0] - ox, o->pos[1] + 98.0f, res[2] - oz, res[0], res[1] + 20.0f, res[2], ox, oz,
                          from[0], from[2], to[0], to[2], sw_touches(o, from), sw_touches(o, to), slid); fflush(lf); }
    }
    o->pos[0] = res[0] - ox; o->pos[2] = res[2] - oz;
    o->phys_last_safe_x = o->pos[0]; o->phys_last_safe_z = o->pos[2]; o->phys_last_safe_valid = 1;
}

/* (1275) FUN_8c045000(tree, obj, from, r, mask): sweep from -> to, return
 * 1 when the result is more than 0.001 from `to` (0x8c045064). */
int walk_sweep_point(const GameObject *self, const float from[3], const float to[3], float r,
                     unsigned mask, float out[3])
{
    s_sw_r = r; s_sw_mask = mask;
    int slid = 0;
    sw_sweep(self, from, to, out, &slid);
    s_sw_r = 40.0f; s_sw_mask = 0x100u;
    float dx = out[0]-to[0], dy = out[1]-to[1], dz = out[2]-to[2];
    return dx*dx + dy*dy + dz*dz > 0.001f * 0.001f;
}

/* (2052) HH_ZONE_MAP="x0:x1:z0:z1:y:step[:hip]": once -- the trigger zone at pelvis height
 * per grid point (one character: zone 8 = 'A', 9 = 'B' ...; '.' = zone 0, space = no ground). */
int asb_ambience_zone_classify(const float pos[3]);
static void zone_map(void)
{
    static int done = 0; float x0, x1, z0, z1, y, st, hip = 97.6f;
    const char *e = done ? NULL : getenv("HH_ZONE_MAP");
    if (!e || kmyGetFrameCount() < 200) return;
    done = 1;
    if (sscanf(e, "%f:%f:%f:%f:%f:%f:%f", &x0, &x1, &z0, &z1, &y, &st, &hip) < 6 || st <= 0.0f) return;
    for (float z = z0; z <= z1; z += st) {
        char row[400]; int n = 0;
        for (float x = x0; x <= x1 && n < 399; x += st) {
            float g; int sf;
            if (!asw_ground_probe(x, y, z, &g, &sf)) { row[n++] = ' '; continue; }
            float c[3] = { x, g + hip, z }; int k = asb_ambience_zone_classify(c);
            row[n++] = k <= 0 ? '.' : k >= 8 && k <= 33 ? (char)('A' + k - 8) : k >= 34 && k <= 59 ? (char)('a' + k - 34) : (char)('0' + k % 10);
        }
        row[n] = 0; fprintf(stderr, "[zonemap] z %6.0f |%s|\n", z, row);
    }
}
/* (2051) HH_STUCK_SCAN="x0:x1:z0:z1:y:step": once -- random walks with the sweep
 * itself; reports where none of 16 directions gets the sphere 10 units away. */
static void stuck_scan(const GameObject *o)
{
    static int done = 0; float x0, x1, z0, z1, y, st;
    const char *e = done ? NULL : getenv("HH_STUCK_SCAN");
    if (!e || kmyGetFrameCount() < 200) return;
    done = 1;
    if (sscanf(e, "%f:%f:%f:%f:%f:%f", &x0, &x1, &z0, &z1, &y, &st) != 6 || st <= 0.0f) return;
    unsigned rs = 12345u; int n = 0, bad = 0, touch = 0; s_sw_mask = 0x100u;
    for (float z = z0; z <= z1; z += st) for (float x = x0; x <= x1; x += st) {
        float c[3] = { x, y + 80.0f, z }, g; int sf;
        if (!asw_ground_probe(x, y, z, &g, &sf) || fabsf(g - y) > 60.0f || sw_touches(o, c)) continue;
        for (int leg = 0; leg < 6; leg++) {
            rs = rs * 1103515245u + 12345u; float a = (float)((rs >> 8) & 1023) * 6.2831853f / 1024.0f;
            for (int k = 0; k < 12; k++) {
                float to[3] = { c[0] + sinf(a) * 14.0f, c[1], c[2] + cosf(a) * 14.0f }, r[3]; int sl = 0;
                sw_sweep(o, c, to, r, &sl); c[0] = r[0]; c[2] = r[2]; n++;
            }
            touch += sw_touches(o, c);
            float best = 0.0f;
            for (int d = 0; d < 16; d++) {
                float q[3] = { c[0], c[1], c[2] }, b = (float)d * 0.39269908f;
                for (int k = 0; k < 3; k++) { float to[3] = { q[0] + sinf(b) * 14.0f, q[1], q[2] + cosf(b) * 14.0f }, r[3]; int sl = 0; sw_sweep(o, q, to, r, &sl); q[0] = r[0]; q[2] = r[2]; }
                float dd = hypotf(q[0] - c[0], q[2] - c[2]); if (dd > best) best = dd;
            }
            if (best < 10.0f) { if (bad++ < 30) fprintf(stderr, "[stuck] (%.1f, %.1f) von (%.0f, %.0f): hoechstens %.1f, beruehrt %d\n", c[0], c[2], x, z, best, sw_touches(o, c)); break; }
        }
    }
    fprintf(stderr, "[stuck] %d Schritte, %d Beruehrungen, %d fest\n", n, touch, bad);
}
void hero_walk_sweep(GameObject *o)  { walk_map(o); zone_map(); stuck_scan(o); obj_walk_sweep(o, 0x100u, "Held"); }
/* (2016) Where the coming sweep will put him, nothing written.  On the DC his
 * tick moves AND sweeps before the camera looks; the port sweeps after it, so
 * a roll into a wall gave the camera a hero 30 deep in the wall in every second
 * picture.  HH_CAM_UNSWEPT=1 = alt. */
void hero_walk_preview(const GameObject *o, float out[3])
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CAM_UNSWEPT"); old = e && e[0] == '1'; }
    memcpy(out, o->pos, 3 * sizeof(float));
    if (old || !hero_walk_sweep_on() || !o->phys_last_safe_valid || !bvalid || !s_boff_set) return;
    float to[3] = { o->pos[0] + s_boff[0], o->pos[1] + 80.0f, o->pos[2] + s_boff[1] };
    float from[3] = { bprev[0], to[1], bprev[1] }, res[3];
    float jx = to[0] - from[0], jz = to[2] - from[2]; int slid = 0;
    if (jx * jx + jz * jz > 200.0f * 200.0f) return;
    s_sw_mask = 0x100u;
    sw_sweep(o, from, to, res, &slid);
    out[0] = res[0] - s_boff[0]; out[2] = res[2] - s_boff[1];
}
void enemy_walk_sweep(GameObject *o) { obj_walk_sweep(o, 0x200u, "Gegner"); }
int enemy_walk_sweep_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_ENEMY_SWEEP"); on = !(e && e[0] == '0'); }
    return on;
}

int hero_body_resolve(GameObject *o)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_BODY"); on = (e && e[0] == '0') ? 0 : 1; }
    if (!on) return 0;
    {   /* HH_HERO_HGT=1: HGT_ at frame 0 per clip, once (todo (1058)) */
        static int done = 0;
        if (!done && getenv("HH_HERO_HGT") && o->anim) {
            done = 1;
            for (int c = 0; c < o->anim->clip_count; c++) {
                const AoaClip *cl = &o->anim->clips[c];
                if (cl->height_track && cl->frame_count > 0)
                    fprintf(stderr, "[hero_body] Clip %d %s: HGT_[0] %.1f, %d Bilder @ %d fps\n", c, cl->name, cl->height_track[0], cl->frame_count, cl->fps);
                else
                    fprintf(stderr, "[hero_body] Clip %d %s: kein HGT_\n", c, cl->name);
            }
        }
    }
    /* (1058) the sweep runs at ctx+0x34 - 20 = feet + 80: ctx+0x78 = hip -
     * HGT_(clip, 0) (FUN_8c0ff994 0x8c0ffa66, FUN_8c02026a samples clip+0xc,
     * HGT_'s slot -- 0x8c0bd3e8), the DC hero's origin is the hip, STAND's
     * HGT_[0] = 98.  HH_BODY_Y=<h> = alt (the port's old 100). */
    static float body_y = -1.0f;
    if (body_y < 0.0f) { const char *e = getenv("HH_BODY_Y"); body_y = e ? (float)atof(e) : 80.0f; }
    {   /* (1256) HH_SPHERE_CMP=<frame>: eight 40-probes vs the ROM sphere
         * (FUN_8c0440b0, mask 0x100) on a 41x41 grid (step 10) around the hero */
        static long at = -2;
        if (at == -2) { const char *e = getenv("HH_SPHERE_CMP"); at = e ? atol(e) : -1; }
        if (at >= 0 && (long)kmyGetFrameCount() >= at) {
            at = -1; int n = 0, sp = 0, pr = 0, only_s = 0, only_p = 0;
            for (int gx = -20; gx <= 20; gx++) for (int gz = -20; gz <= 20; gz++) {
                float c[3] = { o->pos[0] + gx * 10.0f, o->pos[1] + 100.0f, o->pos[2] + gz * 10.0f };
                int a1 = asb_collision_sphere_rom(c, 40.0f, 0x100u), a2 = 0;
                for (int i = 0; i < 8 && !a2; i++) {
                    float ang = (float)i * 3.14159265f / 4.0f;
                    float b2[3] = { c[0] + sinf(ang) * 40.0f, c[1], c[2] + cosf(ang) * 40.0f };
                    ActHit h; a2 = asb_collision_query_segment(c, b2, &h);
                }
                n++; sp += a1; pr += a2; only_s += a1 && !a2; only_p += a2 && !a1;
            }
            fprintf(stderr, "[sphere_cmp] Bild %ld bei (%.0f %.0f %.0f): %d Punkte, Kugel %d, Sonden %d, nur Kugel %d, nur Sonden %d\n",
                    (long)kmyGetFrameCount(), o->pos[0], o->pos[1], o->pos[2], n, sp, pr, only_s, only_p);
        }
    }
    {   /* (1271) HH_GROUND_CMP=<frame>: brute-force ground list vs the DC's
         * GBSP descent on an 81x81 grid (step 25) around the hero */
        static long at = -2;
        if (at == -2) { const char *e = getenv("HH_GROUND_CMP"); at = e ? atol(e) : -1; }
        if (at >= 0 && (long)kmyGetFrameCount() >= at) {
            at = -1; int n = 0, both = 0, onlyb = 0, onlyt = 0, ydiff = 0, notree = 0;
            for (int gx = -40; gx <= 40; gx++) for (int gz = -40; gz <= 40; gz++) {
                float x = o->pos[0] + gx * 25.0f, z = o->pos[2] + gz * 25.0f, y1 = 0, y2 = 0;
                int s1, s2;
                int a1 = asw_ground_probe_all(x, o->pos[1], z, &y1, &s1);
                int a2 = asw_ground_probe_tree(x, o->pos[1], z, &y2, &s2);
                n++;
                if (a2 < 0) { notree++; continue; }
                if (a1 && a2) { both++; if (fabsf(y1 - y2) > 1.0f) ydiff++; }
                else if (a1) onlyb++; else if (a2) onlyt++;
            }
            fprintf(stderr, "[ground_cmp] Bild %ld bei (%.0f %.0f %.0f): %d Punkte, beide %d (Hoehe anders %d), nur Liste %d, nur Baum %d, kein Baum %d\n",
                    (long)kmyGetFrameCount(), o->pos[0], o->pos[1], o->pos[2], n, both, ydiff, onlyb, onlyt, notree);
        }
    }
    int pushes = 0;
    const float r = HERO_BODY_RADIUS;
    for (int pass = 0; pass < 2; pass++) {
        int moved = 0;
        for (int i = 0; i < 8; i++) {
            float ang = (float)i * 3.14159265f / 4.0f;
            float dx = sinf(ang), dz = cosf(ang);
            float a[3] = { o->pos[0], o->pos[1] + body_y, o->pos[2] };
            float b[3] = { a[0] + dx * r, a[1], a[2] + dz * r };
            ActHit h;
            int st = asb_collision_query_segment(a, b, &h);
            float dt_ = 0.0f, dn[3];
            if (hero_dyn_hull_hit(o, a, b, &dt_, dn) && (!st || dt_ < h.t)) {   /* (1055) */
                st = 1; h.t = dt_; h.normal[0] = dn[0]; h.normal[1] = dn[1]; h.normal[2] = dn[2];
            }
            if (!st) continue;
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
