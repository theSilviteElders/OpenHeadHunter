#ifndef HH_AOB_LOADER_H
#define HH_AOB_LOADER_H

#include <stdint.h>

#define AOB_MAX_VERTICES 4096
#define AOB_MAX_INDICES 16384
#define AOB_MAX_UVS 4096
#define AOB_MAX_SURFACES 64
#define AOB_MAX_STRIPS   256
#define AOB_MAX_TEXTURES 16
#define AOB_MAX_BONES 32
#define AOB_MAX_CHILDREN 8
#define AOB_MAX_BONE_INFLUENCES 4
#define AOB_MAX_BONE_SLOTS 512

typedef struct {
    float x, y, z;
} AOBVertex;

typedef struct {
    float u, v;
} AOBUV;

typedef struct {
    uint16_t indices[AOB_MAX_BONE_INFLUENCES];
    float weights[AOB_MAX_BONE_INFLUENCES];
    uint8_t count;
} AOBVertexBone;

typedef struct AOBNode {
    char name[64];
    float local_matrix[12];
    float world_matrix[12];
    int has_matrix;
    int parent;
    int child_count;
    int children[AOB_MAX_CHILDREN];
    int bone_slot;
} AOBNode;

typedef struct {
    int vertex_count;
    int index_count;
    int uv_count;

    AOBVertex vertices[AOB_MAX_VERTICES];
    uint16_t indices[AOB_MAX_INDICES];
    AOBUV uvs[AOB_MAX_UVS];

    char name[64];
    float radius;
    float center[3];
    float bbox_extent;

    int surface_count;
    int surf_vert_count[AOB_MAX_SURFACES];
    int surf_idx_count[AOB_MAX_SURFACES];
    int surf_vert_start[AOB_MAX_SURFACES];
    int surf_idx_start[AOB_MAX_SURFACES];
    char surf_texture[AOB_MAX_SURFACES][64];
    uint32_t surf_vram[AOB_MAX_SURFACES];
    int surf_bone[AOB_MAX_SURFACES];
    int surf_strip_count[AOB_MAX_SURFACES];
    uint8_t surf_strip_lens[AOB_MAX_SURFACES][AOB_MAX_STRIPS];
    int surf_uv_start[AOB_MAX_SURFACES];
    uint16_t uv_indices[AOB_MAX_INDICES];
    uint8_t has_explicit_uvs;
    uint32_t surf_argb[AOB_MAX_SURFACES];      /* 0xAARRGGBB, default 0xFFFFFFFF */
    uint8_t  surf_has_alpha[AOB_MAX_SURFACES]; /* 1 = ARGB1555/ARGB4444 texture */

    int node_count;
    AOBNode nodes[AOB_MAX_BONES];

    int last_link_bone;
    int last_vert_start;
    int cc_byte;
    int link_count;
    uint32_t link_values[64];
    int link_index;

    AOBVertexBone vert_bones[AOB_MAX_VERTICES];
    int slot_to_node[AOB_MAX_BONE_SLOTS];

    float bone_table[AOB_MAX_BONE_SLOTS][12];

    int texa_count;
    char texa_names[AOB_MAX_SURFACES][64];

    uint32_t vert_argb[AOB_MAX_VERTICES]; /* per-vertex baked ARGB (0 = unset, use surf_argb) */
} AOBModel;

void aob_bone_table_sync(const AOBModel *model);
int  aob_load(const char *path, AOBModel *model);
int  aob_bind_textures(AOBModel *model);
void aob_render(const AOBModel *model);
void aob_render_with_matrix(const AOBModel *model, const float *m4x4);
int  aob_render_named(const char *path);
void aob_render_skinned(const AOBModel *model);
void aob_draw_bones(const AOBModel *model);
void aob_render_wireframe_gl(const AOBModel *model);

#endif
