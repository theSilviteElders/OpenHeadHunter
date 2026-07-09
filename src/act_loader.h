#ifndef HH_ACT_LOADER_H
#define HH_ACT_LOADER_H

#include <stdint.h>
#include <stddef.h>

// .ACT — collision/spatial BSP-tree resource. Standalone files (not AHF tags),
// found under assets/<LEVEL>/{COLLISIONS,MAPS,TRIGGERS,CAM,DEC}/*.ACT.
// Format confirmed byte-for-byte against a real sample file — see
// docs/formats.md's "ACT" section for the full writeup.
//
// On-disk layout:
//   "COLL" "VERS" "0002"  (12-byte header, version checked exactly)
//   uint32 LE  node_count            (max 0xFFFE)
//   node_count records, DFS/file order == flat array order (no relinking needed):
//     uint8  is_internal             1 = internal, else leaf
//     internal: int16 LE left_child, int16 LE right_child, float32 LE[4] plane (Nx,Ny,Nz,D)
//     leaf:     uint8 flag_a, uint8 flag_b, uint16 LE material_id, uint8 flag_c,
//               uint8 item_count, then item_count polygons:
//                 uint8 vert_count (>=3), vert_count x uint16 LE point indices
//   uint32 LE  point_count           (max 0x10000)
//   point_count x 12 bytes (3 x float32 LE)

#define ACT_MAX_POLY_VERTS 32

typedef struct {
    uint8_t  vert_count;
    uint16_t indices[ACT_MAX_POLY_VERTS];
    float    normal[3];   // computed post-load (first non-degenerate cross product)
    float    plane_d;     // computed post-load
} ActPolygon;

typedef struct {
    uint8_t  is_leaf;
    // internal-node fields
    int16_t  left_child;
    int16_t  right_child;
    float    plane[4];    // Nx, Ny, Nz, D
    // leaf-node fields
    uint8_t  flag_a, flag_b, flag_c;
    uint16_t material_id;
    int      poly_start;  // index into ActTree.polys
    uint8_t  poly_count;
} ActNode;

typedef struct {
    ActNode    *nodes;
    int         node_count;
    ActPolygon *polys;
    int         poly_count;
    float     (*points)[3];
    int         point_count;
} ActTree;

// Parses an in-memory .ACT file. Returns 1 on success, 0 on malformed/
// unrecognized data (bad tag, version mismatch, or a declared count over the
// format's own hard caps). On success, tree owns malloc'd arrays — release
// with act_free(). On failure, tree is left zeroed (safe to act_free() a
// failed load, it's a no-op).
int  act_load(ActTree *tree, const uint8_t *data, size_t size);

// Convenience wrapper: reads the whole file at `path` and calls act_load().
// Returns 1 on success, 0 if the file can't be opened/read or fails act_load.
int  act_load_file(ActTree *tree, const char *path);

void act_free(ActTree *tree);

// Classifies a world-space point by walking the BSP tree from the root
// (node 0): at each internal node, evaluates the split plane and recurses
// into the front or back child (whichever side the point falls on; a
// missing child on that side returns 0 immediately, matching FUN_8c045818).
// At a leaf, returns that leaf's on-disk item_count byte (node->poly_count
// here) — this is a real polygon count for COLLISIONS-folder trees, but the
// DC's room/zone system (todo.md's "room/zone system" finding) reads this
// exact same query result from TRIGGERS-folder trees and compares it for
// equality to detect "player entered a new zone", which only makes sense if
// TRIGGERS trees repurpose this byte as a small per-leaf zone id instead of
// a real polygon count (plausible — a trigger volume has no real geometry —
// but not confirmed against an actual TRIGGERS .ACT sample; flagged as an
// inference, not ground truth).
int act_classify_point(const ActTree *tree, const float pos[3]);

#endif
