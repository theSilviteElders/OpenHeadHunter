#ifndef HH_AOB_LOADER_H
#define HH_AOB_LOADER_H

#include <stdint.h>

#define AOB_MAX_VERTICES 4096
#define AOB_MAX_INDICES 16384
#define AOB_MAX_UVS 4096
#define AOB_MAX_SURFACES 64
#define AOB_MAX_TEXTURES 16
#define AOB_MAX_BONES 32
#define AOB_MAX_CHILDREN 8

typedef struct {
    float x, y, z;
} AOBVertex;

typedef struct {
    float u, v;
} AOBUV;

// Scene-graph / bone node
typedef struct AOBNode {
    char name[64];
    float local_matrix[12]; // 3x4 column-major transform
    float world_matrix[12]; // accumulated from parent chain
    int has_matrix;         // non-zero if a 3DTM was parsed for this node
    int parent;             // index into AOBModel.nodes[], -1 = root
    int child_count;
    int children[AOB_MAX_CHILDREN];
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
    float center[3];        // bounding box center (computed at load)
    float bbox_extent;      // max axis-aligned extent (computed at load)

    // Surfaces (strip groups with texture refs)
    int surface_count;
    int surf_vert_count[AOB_MAX_SURFACES];
    int surf_idx_count[AOB_MAX_SURFACES];
    int surf_vert_start[AOB_MAX_SURFACES];
    int surf_idx_start[AOB_MAX_SURFACES];
    char surf_texture[AOB_MAX_SURFACES][64];
    uint32_t surf_vram[AOB_MAX_SURFACES];
    int surf_bone[AOB_MAX_SURFACES];    // bone node index (-1 = root)

    // Scene-graph / bone hierarchy
    int node_count;
    AOBNode nodes[AOB_MAX_BONES];

    int last_link_bone;  // most recent LINK bone index (used by SURF)
} AOBModel;

int  aob_load(const char *path, AOBModel *model);
int  aob_bind_textures(AOBModel *model);
void aob_render(const AOBModel *model);
void aob_render_with_matrix(const AOBModel *model, const float *m4x4);
int  aob_render_named(const char *path);

// Skinned rendering: per-surface bone transforms via world matrices in model->nodes[].world_matrix
void aob_render_skinned(const AOBModel *model);

// Bone hierarchy visualization: draws parent→child lines and joint markers
// (uses raw GL — call after model rendering with correct modelview matrix)
void aob_draw_bones(const AOBModel *model);

// Wireframe render using immediate GL (for thumbnails / debug overlays).
// Transforms vertices by per-surface bone world matrices (skinned) or identity.
void aob_render_wireframe_gl(const AOBModel *model);

#endif
