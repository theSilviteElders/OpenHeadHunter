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
//     leaf:     uint8 flag_a, uint8 flag_b, uint16 LE surface_mask, uint8 zone_id,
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
    // flag_a/flag_b: still unnamed, but measured over all 239684 real leaves (2026-08-07).
    //   flag_a is 1 on 239288 of them and 0 on 396 — effectively a constant. The zeros are
    //     scattered over many _dec/_cam files, are NOT the 391 bit-15 leaves (overlap is exactly
    //     0, which is also what chance predicts at these counts — the near-equal totals 396 vs
    //     391 are a coincidence, checked rather than assumed), and never coincide with flag_b==1.
    //   flag_b is 1 on 6807. Present in all three geometry layers (_col 3.9%, _dec 2.6%,
    //     _cam 2.6%) and in ZERO trigger-tree leaves. Strongly material-dependent: 31.4% of
    //     material-11 leaves carry it versus 0.4% of material-2 leaves.
    uint8_t  flag_a, flag_b;
    uint8_t  zone_id;     // per-leaf zone id, see act_classify_point
    uint16_t surface_mask;// NOT an id: bits 0..5 = material index (& 0x3f; bits 4/5 are set in
                          // 0 of 239684 real leaves, so it is effectively a nibble), bits 6..15 =
                          // collision category mask. Queries intersect:
                          //   (surface_mask & query_mask & 0xffc0) != 0
                          // Categories (names from the developers' COLLISION OPTIONS MENU, bits
                          // assigned from each raycast site's own query mask):
                          //   0x0040 Sound   0x0100 Hero     0x0400 Visibility  0x1000 Shot
                          //   0x0080 Camera  0x0200 Enemies  0x0800 Ground(*)   0x2000 Decal
                          // (*) Ground is by elimination, no direct call site.
                          // 0x4000 is not a category but a callback flag: set in BOTH the query
                          // and the surface mask, a hit dispatches script event 0x12 to the hit
                          // object's own script list, with the material index as arg1.
                          // Material 6 = Wood, 7 = Metal (named from DECOY.ASB's impact sounds).
                          // Bullet-decal grouping, decoded 2026-08-07 from FUN_8c0d8410's
                          // flattened if-chain (only runs when bit 13 / Decal is set):
                          //   materials 2 and 12 -> one decal      material 9  -> its own
                          //   materials 7 and 11 -> one decal      material 6  -> its own
                          //   material  8        -> its own
                          //   materials 0, 1, 3, 5 -> NO bullet decal at all, and 0 is the
                          //     single most common material in the corpus (69095 leaves).
                          // The same loader (FUN_8c0d7d3c) also resolves five named impact
                          // effects — ParticleSystem\{Metal,Concrete,Wood,Glass}_Hit_FX and
                          // SmokeBurst — which independently confirms the engine's material
                          // vocabulary (and adds Glass). The code that indexes that FX table by
                          // material was NOT found, so no further numeric assignment is implied.
                          // 0x8000 is INERT, measured 2026-08-07: it is set on 391 of 239684 real
                          // leaves, and on every single one of those another category bit (6..14)
                          // is set too — 0 exceptions. Since a query is the intersection
                          // (surface & query & 0xffc0), masking bit 15 off can therefore never
                          // change any outcome. 388 of the 391 sit in the two mall-basement _dec
                          // trees and are all material 6; the other 3 are in BEACHAREA. Do not
                          // confuse it with FUN_8c046e96's `param_4 & 0x8000`, which is a flag on
                          // that function's MODE argument (it does `param_4 & 0xffff7fff` to get
                          // the mode 1/2/3, and bit 15 picks FUN_8c1166ac over FUN_8c11658c) — a
                          // different word entirely, nothing to do with a surface.
                          // See docs/formats.md, "The leaf surface_mask".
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
// At a leaf, returns that leaf's `zone_id` byte — the one right before
// item_count on disk.
//
// CORRECTED 2026-08-01. This used to return item_count (node->poly_count),
// on the reasoning that TRIGGERS trees repurpose the polygon count as a zone
// id — explicitly flagged back then as an inference, "not confirmed against
// an actual TRIGGERS .ACT sample". A real sample now exists and refutes it:
// LEILA_ZERO_MAP has six leaves whose item_count is 10 for every one of them,
// so every point in the level classified to the same value and no two rooms
// could ever be told apart. The neighbouring byte carries 6, 5, 4, 1, 3, 2 —
// six leaves, six distinct small ids. Ground truth agrees: FUN_8c045818
// returns `*(byte *)(node + 0x1c)` at a leaf, a single byte, not the count.
// (item_count really is a polygon count; these leaves each hold 10 polygons.)
//
// Returns ACT_CELL_NONE when `pos` lands in no leaf at all. That is a real,
// common outcome — these trees only cover the parts of the map that carry
// trigger volumes — and it must stay distinguishable from a leaf whose id
// happens to be 0, or two "outside" results compare equal and code that
// matches a stored cell id against a live one fires everywhere at once.
#define ACT_CELL_NONE (-1)
int act_classify_point(const ActTree *tree, const float pos[3]);

// Result of a successful act_query_segment() call.
typedef struct {
    float point[3];   // world-space hit position
    float normal[3];  // hit polygon's precomputed normal
    float t;           // parametric position along the segment, [0,1]
    int   poly_index;  // index into ActTree.polys
} ActHit;

// Real ray/segment-vs-tree collision query: does the segment a->b hit any
// polygon in the tree, and if so, where (nearest hit along the segment)?
// Returns 1 and fills *out on a hit, 0 otherwise.
//
// This is NOT a byte-exact port of the DC's FUN_8c045f7c (991 lines of
// SH4 paired-single-FPU-mangled decompile, not line-by-line transcribable
// — see docs/formats.md / todo.md's "BSPG tree traversal" row). Instead
// it implements a standard, correct recursive segment-vs-BSP-tree query
// using the same confirmed node layout/traversal *shape* FUN_8c045f7c was
// traced to have (leaf-flag branch, left/right child -1 sentinels,
// recurse into whichever side(s) the segment's endpoints classify into
// relative to each split plane, Möller–Trumbore ray-triangle tests at
// leaves): both endpoints on one side -> prune to that child only; split
// across the plane -> visit both children (correct but not optimally
// pruned, same tradeoff already accepted for this function in earlier
// planning). Every polygon is treated as a triangle fan (indices[0] as
// the fan's shared vertex), matching how POIN/SIND triangle-fan geometry
// is already handled elsewhere in this codebase (aob_loader.c).
int act_query_segment(const ActTree *tree, const float a[3], const float b[3], ActHit *out);

#endif
