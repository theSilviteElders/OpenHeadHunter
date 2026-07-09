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
            n->material_id = read_u16(data, &offset, total);
            n->flag_c    = read_u8(data, &offset, total);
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

    // Post-load: compute each polygon's normal + plane distance (FUN_8c04370c)
    // from the first non-degenerate vertex triple.
    for (int i = 0; i < polys.count; i++) {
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

int act_classify_point(const ActTree *tree, const float pos[3])
{
    if (!tree->nodes || tree->node_count == 0) return 0;
    const ActNode *n = &tree->nodes[0];
    for (;;) {
        if (n->is_leaf) return n->poly_count;
        float side = pos[0]*n->plane[0] + pos[1]*n->plane[1] + pos[2]*n->plane[2] + n->plane[3];
        int16_t child = (side > 0.0f) ? n->left_child : n->right_child;
        if (child < 0) return 0;
        if (child >= tree->node_count) return 0;
        n = &tree->nodes[child];
    }
}
