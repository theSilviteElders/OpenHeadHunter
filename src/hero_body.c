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
                    best = tt; memcpy(n, nn, sizeof nn); hit = 1;
                }
            }
        }
    }
    if (hit) *t = best;
    return hit;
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
