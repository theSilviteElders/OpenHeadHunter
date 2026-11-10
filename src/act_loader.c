// .ACT — collision/spatial BSP-tree resource loader. See act_loader.h and
// docs/formats.md's "ACT" section for the confirmed byte layout.

#include "act_loader.h"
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
    FILE *f = fopen(path, "rb");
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

int act_query_segment_masked(const ActTree *tree, const float a[3], const float b[3],
                             unsigned query_mask, ActHit *out)
{
    memset(out, 0, sizeof(*out));
    if (!tree->nodes || tree->node_count == 0) return 0;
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
