// .ACT — collision/spatial BSP-tree resource loader. See act_loader.h and
// docs/formats.md's "ACT" section for the confirmed byte layout.

#include "act_loader.h"
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

static uint8_t read_u8(const uint8_t *data, int *offset, int total)
{
    if (*offset + 1 > total) return 0;
    return data[(*offset)++];
}

static uint16_t read_u16(const uint8_t *data, int *offset, int total)
{
    if (*offset + 2 > total) return 0;
    uint16_t v;
    memcpy(&v, data + *offset, 2);
    *offset += 2;
    return v;
}

static uint32_t read_u32(const uint8_t *data, int *offset, int total)
{
    if (*offset + 4 > total) return 0;
    uint32_t v;
    memcpy(&v, data + *offset, 4);
    *offset += 4;
    return v;
}

static float read_f32(const uint8_t *data, int *offset, int total)
{
    if (*offset + 4 > total) return 0.0f;
    float v;
    memcpy(&v, data + *offset, 4);
    *offset += 4;
    return v;
}

// Growable polygon list — total polygon count isn't known up front (it's the
// sum of each leaf's item_count, discovered while walking the node list).
typedef struct {
    ActPolygon *data;
    int count;
    int cap;
} PolyList;

static ActPolygon *poly_list_push(PolyList *list)
{
    if (list->count == list->cap) {
        int new_cap = list->cap ? list->cap * 2 : 64;
        ActPolygon *p = realloc(list->data, (size_t)new_cap * sizeof(ActPolygon));
        if (!p) return NULL;
        list->data = p;
        list->cap = new_cap;
    }
    return &list->data[list->count++];
}

void act_free(ActTree *tree)
{
    if (!tree) return;
    free(tree->nodes);
    free(tree->polys);
    free(tree->points);
    memset(tree, 0, sizeof(*tree));
}

/* (435) Wie vollstaendig liest `act_load()` eine Datei? `.ACT` ist kein
 * Tagstrom, sondern eine feste Folge -- die Frage ist deshalb einfacher als
 * bei `.ASW`/`.AOB` (395)/(404): bleibt am Ende etwas uebrig? Ein Rest heisst,
 * dass hinter den Punkten noch etwas steht, das niemand liest. */
static int g_act_end_off, g_act_size;

void act_walk_stats(int *end_off, int *size)
{
    if (end_off) *end_off = g_act_end_off;
    if (size)    *size    = g_act_size;
}

int act_load(ActTree *tree, const uint8_t *data, size_t size)
{
    memset(tree, 0, sizeof(*tree));
    if (size > (size_t)0x7fffffff) return 0;
    int total = (int)size;
    int offset = 0;

    if (offset + 12 > total) return 0;
    if (memcmp(data, "COLL", 4) != 0) return 0;
    if (memcmp(data + 4, "VERS", 4) != 0) return 0;
    if (memcmp(data + 8, "0002", 4) != 0) return 0;
    offset = 12;

    uint32_t node_count = read_u32(data, &offset, total);
    if (node_count > 0xFFFE) return 0;

    ActNode *nodes = calloc(node_count ? node_count : 1, sizeof(ActNode));
    if (!nodes) return 0;

    PolyList polys = {0};

    for (uint32_t i = 0; i < node_count; i++) {
        ActNode *n = &nodes[i];
        uint8_t is_internal = read_u8(data, &offset, total);
        if (is_internal == 1) {
            n->is_leaf     = 0;
            n->left_child  = (int16_t)read_u16(data, &offset, total);
            n->right_child = (int16_t)read_u16(data, &offset, total);
            n->plane[0] = read_f32(data, &offset, total);
            n->plane[1] = read_f32(data, &offset, total);
            n->plane[2] = read_f32(data, &offset, total);
            n->plane[3] = read_f32(data, &offset, total);
        } else {
            n->is_leaf   = 1;
            n->flag_a    = read_u8(data, &offset, total);
            n->flag_b    = read_u8(data, &offset, total);
            n->surface_mask = read_u16(data, &offset, total);
            n->zone_id   = read_u8(data, &offset, total);
            uint8_t item_count = read_u8(data, &offset, total);
            n->poly_count = item_count;
            n->poly_start = polys.count;
            for (uint8_t p = 0; p < item_count; p++) {
                ActPolygon *poly = poly_list_push(&polys);
                if (!poly) { free(nodes); free(polys.data); return 0; }
                memset(poly, 0, sizeof(*poly));
                uint8_t vert_count = read_u8(data, &offset, total);
                if (vert_count > ACT_MAX_POLY_VERTS) vert_count = ACT_MAX_POLY_VERTS;
                poly->vert_count = vert_count;
                for (uint8_t v = 0; v < vert_count; v++) {
                    poly->indices[v] = read_u16(data, &offset, total);
                }
            }
        }
        if (offset > total) { free(nodes); free(polys.data); return 0; }
    }

    uint32_t point_count = read_u32(data, &offset, total);
    if (point_count > 0x10000) { free(nodes); free(polys.data); return 0; }

    float (*points)[3] = malloc((point_count ? point_count : 1) * sizeof(float[3]));
    if (!points) { free(nodes); free(polys.data); return 0; }
    for (uint32_t i = 0; i < point_count; i++) {
        points[i][0] = read_f32(data, &offset, total);
        points[i][1] = read_f32(data, &offset, total);
        points[i][2] = read_f32(data, &offset, total);
    }
    if (offset > total) { free(nodes); free(polys.data); free(points); return 0; }

    // (1241) Post-load normal + plane d by the ROM's own rule (FUN_8c04370c),
    // measured in recomp/bench against all 951 866 polygons on cd1:
    //   e1 = unit(v_i - v0), v_i the first vertex at distance > 0 from v0;
    //   e2 = unit(v_j - v_{j-1}) for the next j with a non-zero edge and
    //        |e1.e2| < 1, else the closing edge unit(v0 - v_last);
    //   n  = unit(e1 x e2), d = -n.v0; no such pair: n = (0, 1, 0).
    // The ROM itself stores the NEGATED vector -- its e1 is v0 - v_i (FUN_8c0a7968
    // computes b - a) and its fallback (0, -1, 0) -- so in ROM memory floors face
    // -y.  The port keeps its own convention (floors +y, what every consumer here
    // tests); a consumer ported from the ROM must flip the sign.
    // HH_ACT_NORMAL_OLD=1 = the old "first non-degenerate consecutive triple".
    static int old_rule = -1;
    if (old_rule < 0) { const char *e = getenv("HH_ACT_NORMAL_OLD"); old_rule = e && e[0] == '1'; }
    for (int i = 0; !old_rule && i < polys.count; i++) {
        ActPolygon *poly = &polys.data[i];
        int vc = poly->vert_count, ok = 1;
        for (int v = 0; v < vc; v++) if (poly->indices[v] >= point_count) ok = 0;
        poly->normal[0] = 0.0f; poly->normal[1] = 1.0f; poly->normal[2] = 0.0f;
        if (!ok || vc < 1) { poly->plane_d = 0.0f; continue; }
        const float *v0 = points[poly->indices[0]];
        #define ACT_D2(a_, b_) (((a_)[0]-(b_)[0])*((a_)[0]-(b_)[0]) + ((a_)[1]-(b_)[1])*((a_)[1]-(b_)[1]) + ((a_)[2]-(b_)[2])*((a_)[2]-(b_)[2]))
        float e1[3], e2[3]; int s = 1, have1 = 0, have2 = 0;
        for (; s < vc; s++) {
            const float *vi = points[poly->indices[s]];
            if (ACT_D2(vi, v0) > 0.0f) {
                float l = sqrtf(ACT_D2(vi, v0));
                for (int k = 0; k < 3; k++) e1[k] = (vi[k] - v0[k]) / l;
                have1 = 1; break;
            }
        }
        for (s = s + 1; have1 && s < vc; s++) {
            const float *a_ = points[poly->indices[s - 1]], *b_ = points[poly->indices[s]];
            if (ACT_D2(a_, b_) > 0.0f) {
                float l = sqrtf(ACT_D2(a_, b_));
                for (int k = 0; k < 3; k++) e2[k] = (b_[k] - a_[k]) / l;
                if (fabsf(e1[0]*e2[0] + e1[1]*e2[1] + e1[2]*e2[2]) < 1.0f) { have2 = 1; break; }
            }
        }
        if (have1 && !have2 && s >= vc) {
            const float *vl = points[poly->indices[vc - 1]];
            if (ACT_D2(vl, v0) > 0.0f) {
                float l = sqrtf(ACT_D2(vl, v0));
                for (int k = 0; k < 3; k++) e2[k] = (v0[k] - vl[k]) / l;
                if (fabsf(e1[0]*e2[0] + e1[1]*e2[1] + e1[2]*e2[2]) < 1.0f) have2 = 1;
            }
        }
        #undef ACT_D2
        if (have1 && have2) {
            float n[3] = { e1[1]*e2[2] - e1[2]*e2[1], e1[2]*e2[0] - e1[0]*e2[2], e1[0]*e2[1] - e1[1]*e2[0] };
            float l = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
            if (l > 0.0f) for (int k = 0; k < 3; k++) poly->normal[k] = n[k] / l;
        }
        poly->plane_d = -(poly->normal[0]*v0[0] + poly->normal[1]*v0[1] + poly->normal[2]*v0[2]);
    }
    for (int i = 0; old_rule && i < polys.count; i++) {
        ActPolygon *poly = &polys.data[i];
        poly->normal[0] = poly->normal[1] = poly->normal[2] = 0.0f;
        poly->plane_d = 0.0f;
        if (poly->vert_count < 3) continue;
        for (int a = 0; a + 2 < poly->vert_count; a++) {
            uint16_t ia = poly->indices[a], ib = poly->indices[a+1], ic = poly->indices[a+2];
            if (ia >= point_count || ib >= point_count || ic >= point_count) continue;
            float e1[3], e2[3], n[3];
            for (int k = 0; k < 3; k++) e1[k] = points[ib][k] - points[ia][k];
            for (int k = 0; k < 3; k++) e2[k] = points[ic][k] - points[ia][k];
            n[0] = e1[1]*e2[2] - e1[2]*e2[1];
            n[1] = e1[2]*e2[0] - e1[0]*e2[2];
            n[2] = e1[0]*e2[1] - e1[1]*e2[0];
            float len = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
            if (len < 1e-8f) continue;
            n[0] /= len; n[1] /= len; n[2] /= len;
            poly->normal[0] = n[0]; poly->normal[1] = n[1]; poly->normal[2] = n[2];
            poly->plane_d = -(n[0]*points[ia][0] + n[1]*points[ia][1] + n[2]*points[ia][2]);
            break;
        }
    }

    tree->nodes = nodes;
    tree->node_count = (int)node_count;
    tree->polys = polys.data;
    tree->poly_count = polys.count;
    tree->points = points;
    tree->point_count = (int)point_count;
    g_act_end_off = offset;
    g_act_size    = total;
    return 1;
}

int act_load_file(ActTree *tree, const char *path)
{
    FILE *f = hh_fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0) { fclose(f); return 0; }

    uint8_t *buf = malloc((size_t)size);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);

    int ok = (got == (size_t)size) && act_load(tree, buf, got);
    free(buf);
    return ok;
}

/* Returns the leaf's cell id, or ACT_CELL_NONE if `pos` does not land in any
 * leaf (empty tree, or the walk ran off a missing/out-of-range child link).
 *
 * That distinction is the whole point of the negative sentinel: these three
 * cases used to return 0, which a real leaf can also return, so "no cell"
 * and "cell 0" were indistinguishable. Callers comparing a stored cell id
 * against a live query then matched whenever *both* fell off the tree --
 * i.e. almost everywhere -- which is what made four rooms of S01_04_MOVIE
 * all claim the player at once and thrash enter_room ~1900 times a second. */
/* (705) FUN_8c0433bc's third argument, the "force" the caller passes to
 * FUN_8c043124: when set, a leaf whose zone byte is 0 becomes zone 1 (and
 * carries node flag |8).  Two of the six loaders pass 1 -- API[226]
 * (FUN_8c02503c, the trigger tree behind events 9/10) and API[464]
 * (FUN_8c02894c, the AI trigger tree behind 0x17); the collision, decal,
 * camera and room-grid loaders pass 0.  That is what makes the licence
 * tests' single unnumbered box the "zone 1" their scripts wait for. */
void act_force_zones(ActTree *tree)
{
    if (!tree || !tree->nodes) return;
    for (uint32_t i = 0; i < tree->node_count; i++)
        if (tree->nodes[i].is_leaf && tree->nodes[i].zone_id == 0) tree->nodes[i].zone_id = 1;
}

int act_classify_point(const ActTree *tree, const float pos[3])
{
    if (!tree->nodes || tree->node_count == 0) return ACT_CELL_NONE;
    const ActNode *n = &tree->nodes[0];
    for (;;) {
        if (n->is_leaf) return n->zone_id;
        float side = pos[0]*n->plane[0] + pos[1]*n->plane[1] + pos[2]*n->plane[2] + n->plane[3];
        int16_t child = (side > 0.0f) ? n->left_child : n->right_child;
        if (child < 0) return ACT_CELL_NONE;
        if (child >= tree->node_count) return ACT_CELL_NONE;
        n = &tree->nodes[child];
    }
}

// Standard Moller-Trumbore ray-triangle test. `dir` need not be normalized
// (t is measured in units of `dir`, so t=1.0 lands exactly on orig+dir).
static int ray_triangle(const float orig[3], const float dir[3],
                         const float v0[3], const float v1[3], const float v2[3],
                         float *out_t)
{
    const float EPS = 1e-6f;
    float e1[3], e2[3];
    for (int k = 0; k < 3; k++) { e1[k] = v1[k] - v0[k]; e2[k] = v2[k] - v0[k]; }
    float pvec[3] = {
        dir[1]*e2[2] - dir[2]*e2[1],
        dir[2]*e2[0] - dir[0]*e2[2],
        dir[0]*e2[1] - dir[1]*e2[0]
    };
    float det = e1[0]*pvec[0] + e1[1]*pvec[1] + e1[2]*pvec[2];
    if (det > -EPS && det < EPS) return 0;
    float inv_det = 1.0f / det;
    float tvec[3] = { orig[0]-v0[0], orig[1]-v0[1], orig[2]-v0[2] };
    float u = (tvec[0]*pvec[0] + tvec[1]*pvec[1] + tvec[2]*pvec[2]) * inv_det;
    if (u < 0.0f || u > 1.0f) return 0;
    float qvec[3] = {
        tvec[1]*e1[2] - tvec[2]*e1[1],
        tvec[2]*e1[0] - tvec[0]*e1[2],
        tvec[0]*e1[1] - tvec[1]*e1[0]
    };
    float v = (dir[0]*qvec[0] + dir[1]*qvec[1] + dir[2]*qvec[2]) * inv_det;
    if (v < 0.0f || u + v > 1.0f) return 0;
    float t = (e2[0]*qvec[0] + e2[1]*qvec[1] + e2[2]*qvec[2]) * inv_det;
    if (t < 0.0f) return 0;
    *out_t = t;
    return 1;
}

// Treats each polygon as a triangle fan around indices[0] (see act_loader.h
// -- an assumption, not confirmed ground truth). Updates *best_t/*out/*found
// if a nearer hit (t <= 1.0, i.e. within the segment) is found.
static void act_test_polygon(const ActTree *tree, int poly_idx, const float a[3], const float dir[3],
                              const ActNode *leaf, float *best_t, ActHit *out, int *found)
{
    const ActPolygon *poly = &tree->polys[poly_idx];
    if (poly->vert_count < 3) return;
    uint16_t i0 = poly->indices[0];
    if (i0 >= (uint16_t)tree->point_count) return;
    for (int i = 1; i + 1 < poly->vert_count; i++) {
        uint16_t i1 = poly->indices[i], i2 = poly->indices[i+1];
        if (i1 >= tree->point_count || i2 >= tree->point_count) continue;
        float t;
        if (!ray_triangle(a, dir, tree->points[i0], tree->points[i1], tree->points[i2], &t)) continue;
        if (t > 1.0f || t >= *best_t) continue;
        *best_t = t;
        *found = 1;
        out->t = t;
        out->poly_index = poly_idx;
        // The material belongs to the *leaf*, not the polygon -- one leaf's
        // whole polygon set shares one surface_mask. Recording it here is free
        // (the leaf is already in hand) and it is the only way a caller can
        // reach it: ActHit carries no node index, and poly_index does not lead
        // back to an owner. See ActMaterial in act_loader.h for what the values
        // mean; act_material_name() turns one into a label.
        out->surface_mask = leaf->surface_mask;
        out->material = (unsigned)(leaf->surface_mask & 0x3fu);
        for (int k = 0; k < 3; k++) out->point[k] = a[k] + dir[k]*t;
        out->normal[0] = poly->normal[0];
        out->normal[1] = poly->normal[1];
        out->normal[2] = poly->normal[2];
    }
}

static void act_query_node(const ActTree *tree, int node_idx, const float a[3], const float dir[3],
                            unsigned query_mask, float *best_t, ActHit *out, int *found)
{
    if (node_idx < 0 || node_idx >= tree->node_count) return;
    const ActNode *n = &tree->nodes[node_idx];
    if (n->is_leaf) {
        /* Die Kategorienschranke der DC, VOR jedem Polygontest:
         * `(leaf_mask & query_mask & 0xffc0) == 0` -> das Blatt kommt fuer
         * diese Abfrage nicht in Frage. act_loader.h fuehrte das bisher als
         * bewusste Luecke ("callers currently get hits from every collision
         * category at once"); mit Maske ist sie geschlossen, und ein
         * abgelehntes Blatt laesst ein weiter entferntes durch -- was ein
         * Filter NACH der Abfrage nicht koennte. */
        if (((unsigned)n->surface_mask & query_mask & 0xffc0u) == 0u) return;
        for (int i = 0; i < n->poly_count; i++)
            act_test_polygon(tree, n->poly_start + i, a, dir, n, best_t, out, found);
        return;
    }
    float b[3] = { a[0]+dir[0], a[1]+dir[1], a[2]+dir[2] };
    float da = a[0]*n->plane[0] + a[1]*n->plane[1] + a[2]*n->plane[2] + n->plane[3];
    float db = b[0]*n->plane[0] + b[1]*n->plane[1] + b[2]*n->plane[2] + n->plane[3];
    if (da >= 0.0f && db >= 0.0f) {
        act_query_node(tree, n->left_child, a, dir, query_mask, best_t, out, found);
    } else if (da < 0.0f && db < 0.0f) {
        act_query_node(tree, n->right_child, a, dir, query_mask, best_t, out, found);
    } else {
        // Segment straddles the split plane -- visit both children rather
        // than exactly clipping to the crossing point (correct, not
        // optimally pruned; see act_loader.h).
        act_query_node(tree, n->left_child, a, dir, query_mask, best_t, out, found);
        act_query_node(tree, n->right_child, a, dir, query_mask, best_t, out, found);
    }
}

/* (1252) The ROM's own segment query, FUN_8c045f7c, rebuilt from the opcodes
 * and measured against the ROM in recomp/bench (t_actq).
 *
 * Containment FUN_8c0a06f4 (todo (191)): the winding of P against every edge
 * must agree with the reference edge (last vertex, first vertex):
 *   ref = (P - v0) x (v[n-1] - v0);  ref == 0 -> outside;  ref normalised
 *   for j = 1..n-1:  cur = unit((P - v[j]) x (v[j-1] - v[j]))
 *                    dot(ref, cur) < -0.001 -> outside                       */
static int act_contains_rom(const ActTree *t, const ActPolygon *po, const float P[3])
{
    int n = po->vert_count;
    if (n < 1) return 0;
    #define ACT_PT(i) t->points[po->indices[(i)]]
    const float *v0 = ACT_PT(0), *vl = ACT_PT(n - 1);
    float u[3] = { P[0]-v0[0], P[1]-v0[1], P[2]-v0[2] }, w[3] = { vl[0]-v0[0], vl[1]-v0[1], vl[2]-v0[2] };
    float ref[3] = { u[1]*w[2]-u[2]*w[1], u[2]*w[0]-u[0]*w[2], u[0]*w[1]-u[1]*w[0] };
    if (ref[0] == 0.0f && ref[1] == 0.0f && ref[2] == 0.0f) return 0;
    float l = sqrtf(ref[0]*ref[0] + ref[1]*ref[1] + ref[2]*ref[2]);
    for (int k = 0; k < 3; k++) ref[k] /= l;
    for (int j = 1; j < n; j++) {
        const float *vj = ACT_PT(j), *vi = ACT_PT(j - 1);
        float a2[3] = { P[0]-vj[0], P[1]-vj[1], P[2]-vj[2] }, b2[3] = { vi[0]-vj[0], vi[1]-vj[1], vi[2]-vj[2] };
        float c[3] = { a2[1]*b2[2]-a2[2]*b2[1], a2[2]*b2[0]-a2[0]*b2[2], a2[0]*b2[1]-a2[1]*b2[0] };
        float cl = sqrtf(c[0]*c[0] + c[1]*c[1] + c[2]*c[2]);
        if (cl > 0.0f) for (int k = 0; k < 3; k++) c[k] /= cl;
        if (ref[0]*c[0] + ref[1]*c[1] + ref[2]*c[2] < -0.001f) return 0;
    }
    #undef ACT_PT
    return 1;
}

/* FUN_8c045f7c: at an inner node the segment is classified by its two end
 * points (d >= 0 -> positive side); wholly on one side -> that child only
 * (+0x14 = positive, +0x16 = negative); straddling -> cut at the plane and
 * visit first the child on the START's side with (start, cut), then -- only
 * if that found nothing -- the other with (cut, end).  At a leaf: no hit
 * unless leaf flag bit 2 (flag_a) is set and the category gate passes; then
 * every polygon against the START point, then every polygon against the END
 * point -- hit = |n.p + d| < 0.1 and p inside.  The hit point IS that end
 * point, and the first hit wins. */
static int act_rom_walk(const ActTree *t, int ni, const float s[3], const float e[3], unsigned mask,
                        const float A[3], const float AB[3], float ab2, int one_sided, ActHit *out)
{
    if (ni < 0 || ni >= t->node_count) return 0;
    const ActNode *n = &t->nodes[ni];
    if (n->is_leaf) {
        if (!n->flag_a) return 0;
        if (((unsigned)n->surface_mask & mask & 0xffc0u) == 0u) return 0;
        for (int pass = 0; pass < 2; pass++) {
            const float *p = pass ? e : s;
            for (int i = 0; i < n->poly_count; i++) {
                const ActPolygon *po = &t->polys[n->poly_start + i];
                /* FUN_8c046664 only: the ORIGINAL start must not lie behind the
                 * plane in the ROM's sign (n_rom.A + d_rom >= 0), i.e. with the
                 * port's negated normal n.A + d <= 0 */
                if (one_sided && po->normal[0]*A[0] + po->normal[1]*A[1] + po->normal[2]*A[2] + po->plane_d > 0.0f) continue;
                float d = po->normal[0]*p[0] + po->normal[1]*p[1] + po->normal[2]*p[2] + po->plane_d;
                if (!(d * d < 0.01f) || !act_contains_rom(t, po, p)) continue;
                memcpy(out->point, p, sizeof(float) * 3);
                memcpy(out->normal, po->normal, sizeof(float) * 3);
                out->t = ab2 > 0.0f ? ((p[0]-A[0])*AB[0] + (p[1]-A[1])*AB[1] + (p[2]-A[2])*AB[2]) / ab2 : 0.0f;
                out->poly_index = n->poly_start + i;
                out->surface_mask = n->surface_mask;
                out->material = n->surface_mask & 0x3fu;
                return 1;
            }
        }
        return 0;
    }
    const float *pl = n->plane;
    float ds = pl[0]*s[0] + pl[1]*s[1] + pl[2]*s[2] + pl[3];
    float de = pl[0]*e[0] + pl[1]*e[1] + pl[2]*e[2] + pl[3];
    int side = (ds >= 0.0f ? 1 : 0) | (de >= 0.0f ? 2 : 0);
    if (side == 3) return act_rom_walk(t, n->left_child, s, e, mask, A, AB, ab2, one_sided, out);
    if (side == 0) return act_rom_walk(t, n->right_child, s, e, mask, A, AB, ab2, one_sided, out);
    float den = pl[0]*(e[0]-s[0]) + pl[1]*(e[1]-s[1]) + pl[2]*(e[2]-s[2]);
    float k = -ds / den;
    float cut[3] = { s[0] + (e[0]-s[0])*k, s[1] + (e[1]-s[1])*k, s[2] + (e[2]-s[2])*k };
    int first = ds >= 0.0f ? n->left_child : n->right_child, second = ds >= 0.0f ? n->right_child : n->left_child;
    if (act_rom_walk(t, first, s, cut, mask, A, AB, ab2, one_sided, out)) return 1;
    return act_rom_walk(t, second, cut, e, mask, A, AB, ab2, one_sided, out);
}

/* (1256) The ROM's SPHERE query, FUN_8c0440b0(tree, node, centre, mask, r):
 * inner node: d = plane.c + D; d > r -> +0x14 only, d < -r -> +0x16 only,
 * else +0x14 first and +0x16 only if that found nothing.  Leaf: needs flag
 * bit 2 (flag_a) and (leaf word & mask) != 0 -- NO 0xffc0 here; then every
 * polygon whose first three corners span more than 0.1 (FUN_8c0a0834:
 * |(v2-v1) x (v0-v1)| > 0.1) is tested by FUN_8c043c42:
 *   |n.c + D| > r                     -> miss
 *   any edge (v[i], v[i-1]) whose nearest point (projection parameter in
 *   [0,1]) lies within r of c         -> hit
 *   else the foot point c - n*d inside the polygon (FUN_8c043ab4: unnormal-
 *   ised winding test against (P - v0) x (v[n-1] - v0), dot < 0 -> outside).
 * Port (n, D) are the ROM's negated, so n*d is the same. */
static void act_vsub(float o[3], const float a[3], const float b[3]) { o[0] = a[0]-b[0]; o[1] = a[1]-b[1]; o[2] = a[2]-b[2]; }
static void act_cross(float o[3], const float u[3], const float v[3])
{ o[0] = u[1]*v[2]-u[2]*v[1]; o[1] = u[2]*v[0]-u[0]*v[2]; o[2] = u[0]*v[1]-u[1]*v[0]; }
static float act_dot(const float u[3], const float v[3]) { return u[0]*v[0] + u[1]*v[1] + u[2]*v[2]; }
static int act_sphere_poly_rom_f(const ActTree *t, const ActPolygon *po, const float c[3], float r, int prefilter)
{
    int n = po->vert_count;
    if (n < 3) return 0;
    #define ACT_PT(i) t->points[po->indices[(i)]]
    float u[3], v[3], x[3];
    act_vsub(u, ACT_PT(2), ACT_PT(1)); act_vsub(v, ACT_PT(0), ACT_PT(1)); act_cross(x, u, v);
    if (prefilter && !(sqrtf(act_dot(x, x)) > 0.1f)) return 0;       /* FUN_8c0a0834 */
    float d = act_dot(po->normal, c) + po->plane_d;
    if (d > r || -r > d) return 0;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float w[3], e[3];
        act_vsub(w, c, ACT_PT(i)); act_vsub(e, ACT_PT(j), ACT_PT(i));
        float k = act_dot(w, e) / act_dot(e, e);
        if (0.0f > k || k > 1.0f) continue;
        for (int q = 0; q < 3; q++) w[q] -= e[q] * k;
        if (act_dot(w, w) > r * r) continue;
        return 1;
    }
    float P[3] = { c[0] - po->normal[0]*d, c[1] - po->normal[1]*d, c[2] - po->normal[2]*d };
    float ref[3];
    act_vsub(u, P, ACT_PT(0)); act_vsub(v, ACT_PT(n - 1), ACT_PT(0)); act_cross(ref, u, v);
    for (int jj = 1; jj < n; jj++) {
        float cur[3];
        act_vsub(u, P, ACT_PT(jj)); act_vsub(v, ACT_PT(jj - 1), ACT_PT(jj)); act_cross(cur, u, v);
        if (0.0f > act_dot(ref, cur)) return 0;
    }
    #undef ACT_PT
    return 1;
}
static int act_sphere_poly_rom(const ActTree *t, const ActPolygon *po, const float c[3], float r)
{ return act_sphere_poly_rom_f(t, po, c, r, 1); }
static int act_sphere_walk(const ActTree *t, int ni, const float c[3], unsigned mask, float r)
{
    if (ni < 0 || ni >= t->node_count) return 0;
    const ActNode *n = &t->nodes[ni];
    if (n->is_leaf) {
        if (!n->flag_a || ((unsigned)n->surface_mask & mask) == 0u) return 0;
        for (int i = 0; i < n->poly_count; i++)
            if (act_sphere_poly_rom(t, &t->polys[n->poly_start + i], c, r)) return 1;
        return 0;
    }
    float d = n->plane[0]*c[0] + n->plane[1]*c[1] + n->plane[2]*c[2] + n->plane[3];
    if (d > r) return act_sphere_walk(t, n->left_child, c, mask, r);
    if (-r > d) return act_sphere_walk(t, n->right_child, c, mask, r);
    if (act_sphere_walk(t, n->left_child, c, mask, r)) return 1;
    return act_sphere_walk(t, n->right_child, c, mask, r);
}
/* (1273) FUN_8c043c42 for any polygon given by its world corners: normal and
 * D from FUN_8c03e0d8's convention (n = unit((v2-v1) x (v0-v1)), D = -n.v0;
 * |d| makes the sign irrelevant). */
int act_sphere_touches(const float (*v)[3], int n, const float c[3], float r)
{
    if (n < 3) return 0;
    float u[3], w[3], nn[3];
    act_vsub(u, v[2], v[1]); act_vsub(w, v[0], v[1]); act_cross(nn, u, w);
    float l = sqrtf(act_dot(nn, nn));
    if (!(l > 0.0f)) return 0;
    for (int k = 0; k < 3; k++) nn[k] /= l;
    float d = act_dot(nn, c) - act_dot(nn, v[0]);
    if (d > r || -r > d) return 0;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float e[3], q[3];
        act_vsub(q, c, v[i]); act_vsub(e, v[j], v[i]);
        float k = act_dot(q, e) / act_dot(e, e);
        if (0.0f > k || k > 1.0f) continue;
        for (int t = 0; t < 3; t++) q[t] -= e[t] * k;
        if (act_dot(q, q) > r * r) continue;
        return 1;
    }
    float P[3] = { c[0] - nn[0]*d, c[1] - nn[1]*d, c[2] - nn[2]*d }, ref[3], cur[3];
    act_vsub(u, P, v[0]); act_vsub(w, v[n - 1], v[0]); act_cross(ref, u, w);
    for (int jj = 1; jj < n; jj++) {
        act_vsub(u, P, v[jj]); act_vsub(w, v[jj - 1], v[jj]); act_cross(cur, u, w);
        if (0.0f > act_dot(ref, cur)) return 0;
    }
    return 1;
}

/* (1273) FUN_8c03e646: the polygon point nearest to p -- the foot point when
 * it lies inside, else the nearest point on an edge. */
void act_polygon_nearest(const float (*v)[3], int n, const float p[3], float out[3])
{
    float u[3], w[3], nn[3];
    memcpy(out, v[0], sizeof(float) * 3);
    if (n < 1) return;
    if (n >= 3) {
        act_vsub(u, v[2], v[1]); act_vsub(w, v[0], v[1]); act_cross(nn, u, w);
        float l = sqrtf(act_dot(nn, nn));
        if (l > 0.0f) {
            for (int k = 0; k < 3; k++) nn[k] /= l;
            float d = act_dot(nn, p) - act_dot(nn, v[0]);
            float P[3] = { p[0] - nn[0]*d, p[1] - nn[1]*d, p[2] - nn[2]*d }, ref[3], cur[3];
            int inside = 1;
            act_vsub(u, P, v[0]); act_vsub(w, v[n - 1], v[0]); act_cross(ref, u, w);
            for (int jj = 1; jj < n && inside; jj++) {
                act_vsub(u, P, v[jj]); act_vsub(w, v[jj - 1], v[jj]); act_cross(cur, u, w);
                if (0.0f > act_dot(ref, cur)) inside = 0;
            }
            if (inside) { memcpy(out, P, sizeof P); return; }
        }
    }
    float best = 1e30f;
    for (int i = 0, j = n - 1; i < n; j = i, i++) {
        float e[3], q[3], x[3];
        act_vsub(e, v[j], v[i]); act_vsub(q, p, v[i]);
        float ee = act_dot(e, e), k = ee > 0.0f ? act_dot(q, e) / ee : 0.0f;
        if (k < 0.0f) k = 0.0f; if (k > 1.0f) k = 1.0f;
        for (int t = 0; t < 3; t++) x[t] = v[i][t] + e[t] * k;
        float dd[3]; act_vsub(dd, p, x);
        float q2 = act_dot(dd, dd);
        if (q2 < best) { best = q2; memcpy(out, x, sizeof x); }
    }
}

/* (1273) FUN_8c043e70: EVERY polygon of a matching leaf the sphere touches
 * (no early exit, no FUN_8c0a0834 pre-filter), both children while the
 * centre is within r of a split plane. */
static void act_contacts_walk(const ActTree *t, int ni, const float c[3], unsigned mask, float r,
                              int *idx, int *n, int max)
{
    if (ni < 0 || ni >= t->node_count) return;
    const ActNode *nd = &t->nodes[ni];
    if (nd->is_leaf) {
        if (!nd->flag_a || ((unsigned)nd->surface_mask & mask) == 0u) return;
        for (int i = 0; i < nd->poly_count && *n < max; i++) {
            /* FUN_8c043c42 with the polygon's STORED plane, no pre-filter */
            if (act_sphere_poly_rom_f(t, &t->polys[nd->poly_start + i], c, r, 0)) idx[(*n)++] = nd->poly_start + i;
        }
        return;
    }
    float d = nd->plane[0]*c[0] + nd->plane[1]*c[1] + nd->plane[2]*c[2] + nd->plane[3];
    if (d > r) { act_contacts_walk(t, nd->left_child, c, mask, r, idx, n, max); return; }
    if (-r > d) { act_contacts_walk(t, nd->right_child, c, mask, r, idx, n, max); return; }
    act_contacts_walk(t, nd->left_child, c, mask, r, idx, n, max);
    act_contacts_walk(t, nd->right_child, c, mask, r, idx, n, max);
}
int act_sphere_contacts(const ActTree *tree, const float c[3], float r, unsigned mask, int *idx, int max)
{
    int n = 0;
    if (tree && tree->nodes && tree->node_count > 0) act_contacts_walk(tree, 0, c, mask, r, idx, &n, max);
    return n;
}

int act_query_sphere_rom(const ActTree *tree, const float c[3], float r, unsigned mask)
{
    if (!tree->nodes || tree->node_count == 0) return 0;
    return act_sphere_walk(tree, 0, c, mask, r);
}

#include <execinfo.h>
#define ACT_DIAG_MAX 64
static struct { void *pc[4]; long n, diff; } g_act_diag[ACT_DIAG_MAX];
static int g_act_diag_n;
static void act_diag_dump(void)
{
    fprintf(stderr, "[actdiff] Aufrufer (Rueckspruenge 2..5), Abfragen, verschieden:\n");
    for (int i = 0; i < g_act_diag_n; i++)
        fprintf(stderr, "[actdiff] %p %p %p %p  n=%ld diff=%ld\n", g_act_diag[i].pc[0], g_act_diag[i].pc[1],
                g_act_diag[i].pc[2], g_act_diag[i].pc[3], g_act_diag[i].n, g_act_diag[i].diff);
    fprintf(stderr, "[actdiff] anker act_query_segment_masked=%p\n", (void *)act_query_segment_masked);
}
static void act_diag_note(int differ)
{
    void *bt[8]; int n = backtrace(bt, 8);
    void *k[4] = { 0 }; for (int i = 0; i < 4 && i + 3 < n; i++) k[i] = bt[i + 3];
    static int reg = 0; if (!reg) { reg = 1; atexit(act_diag_dump); }
    int j;
    for (j = 0; j < g_act_diag_n; j++) if (!memcmp(g_act_diag[j].pc, k, sizeof k)) break;
    if (j == g_act_diag_n) { if (j >= ACT_DIAG_MAX) return; memcpy(g_act_diag[j].pc, k, sizeof k); g_act_diag_n++; }
    g_act_diag[j].n++; g_act_diag[j].diff += differ;
}

int act_query_segment_rom(const ActTree *tree, const float a[3], const float b[3],
                          unsigned query_mask, int mode, ActHit *out)
{
    memset(out, 0, sizeof(*out));
    if (!tree->nodes || tree->node_count == 0) return 0;
    float AB[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
    float ab2 = AB[0]*AB[0] + AB[1]*AB[1] + AB[2]*AB[2];
    return act_rom_walk(tree, 0, a, b, query_mask, a, AB, ab2, mode != 1, out);
}

int act_query_segment_masked(const ActTree *tree, const float a[3], const float b[3],
                             unsigned query_mask, ActHit *out)
{
    memset(out, 0, sizeof(*out));
    if (!tree->nodes || tree->node_count == 0) return 0;
    /* (1252) Which ROM walk applies depends on the caller's mode (FUN_8c0470da
     * / FUN_8c046e96: mode 1 -> FUN_8c045f7c, 2/3/5 -> FUN_8c046664), so the
     * generic query stays the ray/triangle test; callers whose mode is
     * verified use act_query_segment_rom().  HH_ACT_QUERY_ROM=1 / =2 forces
     * the mode-1 / one-sided walk for every caller (measurement only). */
    static int force = -1;
    if (force < 0) { const char *ev = getenv("HH_ACT_QUERY_ROM"); force = ev ? atoi(ev) : 0; }
    if (force == 1 || force == 2) return act_query_segment_rom(tree, a, b, query_mask, force == 2 ? 3 : 1, out);
    {   /* HH_ACT_QUERY_DIFF=1: diagnostics -- run the two-sided ROM walk too and
         * count, per caller (backtrace), the queries whose verdict differs */
        static int diag = -1, guard = 0;
        if (diag < 0) diag = getenv("HH_ACT_QUERY_DIFF") != NULL;
        if (diag && !guard) {
            ActHit ro; int r = act_query_segment_rom(tree, a, b, query_mask, 1, &ro);
            guard = 1; int o = act_query_segment_masked(tree, a, b, query_mask, out); guard = 0;
            int differ = (r != 0) != (o != 0);
            if (!differ && r && o) { float d = 0; for (int k = 0; k < 3; k++) d += (ro.point[k]-out->point[k])*(ro.point[k]-out->point[k]); { static float thr = -1.0f; if (thr < 0.0f) thr = getenv("HH_ACT_QUERY_DIFF_THR") ? (float)atof(getenv("HH_ACT_QUERY_DIFF_THR")) : 1.0f;
                                         differ = d > thr * thr || (getenv("HH_ACT_QUERY_DIFF_N") && ro.normal[0]*out->normal[0] + ro.normal[1]*out->normal[1] + ro.normal[2]*out->normal[2] < 0.999f); } }
            if (!differ && r && o && getenv("HH_ACT_QUERY_DIFF_F"))
                differ = ro.poly_index != out->poly_index || ro.material != out->material || ro.surface_mask != out->surface_mask
                         || fabsf(ro.t - out->t) > 1e-4f;
            act_diag_note(differ);
            return o;
        }
    }
    float dir[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
    float best_t = 1.0f + 1e-4f;
    int found = 0;
    act_query_node(tree, 0, a, dir, query_mask, &best_t, out, &found);
    return found;
}

int act_query_segment(const ActTree *tree, const float a[3], const float b[3], ActHit *out)
{
    /* Ohne Maske: jede Kategorie zaehlt -- das bisherige Verhalten aller
     * vorhandenen Aufrufer, unveraendert. */
    return act_query_segment_masked(tree, a, b, 0xffc0u, out);
}

const char *act_material_name(unsigned material)
{
    // Only values with evidence from at least two independent directions get a
    // name; see the ActMaterial table in act_loader.h for what each rests on.
    // Everything else returns NULL rather than an invented label -- 0, 1, 3 and
    // 8 really do occur in the corpus (69095 / 161 / 8 / 4218 leaves) and no
    // engine code distinguishes them, so there is nothing to name.
    switch (material & 0x3fu) {
    case ACT_MAT_CONCRETE:         return "Concrete";
    case ACT_MAT_WATER:            return "Water";
    case ACT_MAT_WOOD:             return "Wood";
    case ACT_MAT_METAL:            return "Metal";
    case ACT_MAT_GLASS:            return "Glass";
    case ACT_MAT_METAL_VENTING:    return "Metal (venting)";
    case ACT_MAT_CONCRETE_VARIANT: return "Concrete (variant)";
    default:                       return NULL;
    }
}

int act_material_histogram(const ActTree *tree, unsigned counts[64])
{
    // Per-leaf, not per-polygon: the material belongs to the leaf. Returns the
    // number of leaves counted. Cheap enough to call on load; useful as a
    // cross-check, since the same numbers can be produced independently from
    // the raw .ACT files (see docs/formats.md's material table).
    for (int i = 0; i < 64; i++) counts[i] = 0;
    int leaves = 0;
    for (int i = 0; i < tree->node_count; i++) {
        const ActNode *n = &tree->nodes[i];
        if (!n->is_leaf) continue;
        counts[n->surface_mask & 0x3fu]++;
        leaves++;
    }
    return leaves;
}
