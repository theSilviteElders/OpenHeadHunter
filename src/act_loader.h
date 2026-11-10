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
    float    normal[3];   // computed post-load by the ROM rule (FUN_8c04370c), but NEGATED:
                          // the ROM stores -normal/-plane_d (floors face -y there). (1241)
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
                          // Material values, five of them named (see ActMaterial below).
                          // Bullet-decal grouping, decoded 2026-08-07 from FUN_8c0d8410's
                          // flattened if-chain (only runs when bit 13 / Decal is set):
                          //   materials 2 and 12 -> one decal      material 9  -> its own
                          //   materials 7 and 11 -> one decal      material 6  -> its own
                          //   material  8        -> its own
                          //   materials 0, 1, 3, 5 -> NO bullet decal at all, and 0 is the
                          //     single most common material in the corpus (69095 leaves).
                          // CORRECTION 2026-08-11: this comment used to end by saying the code
                          // that indexes the five named impact effects by material "was NOT
                          // found, so no further numeric assignment is implied". It is
                          // FUN_8c0d82ee, and it does assign numbers — see ActMaterial. The
                          // earlier note was right to refuse the guess and wrong about the
                          // premise: the dispatch sits 0x4e bytes before the address that a
                          // literal-pool search leads you to.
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

// Material index = surface_mask & 0x3f. Five values are named, each from at least
// two independent directions; the rest occur in real leaves but no engine code
// distinguishes them, so they have no name to find. Corpus counts are over all
// 564 .ACT files / 239684 leaves.
//
//   value  leaves  name              evidence
//   -----  ------  ----------------  --------------------------------------------
//     0    69095   (none)            most common value; no decal, no sound, no FX
//     1      161   --                no decal, no sound, no FX
//     2    69255   CONCRETE          API[378](2,1) in all 68 levels with footstep
//                                    samples; Weapons\ConcreteImpact1; decal
//                                    shared with 12; ParticleSystem\Concrete_Hit_FX
//     3        8   --                nothing
//     5      143   WATER             API[378](5,1) in exactly the 3 levels that
//                                    ship water footstep samples (the sewers).
//                                    Note it barely occurs in collision geometry
//                                    at all -- a level declares its material set
//                                    by script, not from its .ACT trees, which is
//                                    why water (you walk *through* it) needs no
//                                    leaves to have footsteps.
//     6    27123   WOOD              DECOY.ASB's ShellWood; API[378](6,2) x16;
//                                    own decal; ParticleSystem\Wood_Hit_FX
//     7    64628   METAL             DECOY.ASB's ShellMetal; API[378](7,*) x29;
//                                    Weapons\MetalImpact1; ParticleSystem\Metal_Hit_FX
//     8     4218   --                own decal, nothing else
//     9     2059   GLASS             ParticleSystem\Glass_Hit_FX by name;
//                                    Weapons\GlassImpact1; and the corpus puts it
//                                    in glazed foyers, a bank and a shop window
//    11     2992   metal, venting    shares 7's decal and impact sound but emits
//                                    SmokeBurst, not Metal_Hit_FX; API[378](11,1)
//                                    registers a Lab\LBCold2 loop in 3 levels;
//                                    concentrated in lab corridors and ship decks
//    12        2   concrete variant  shares 2's decal, no sound of its own
//
// Sources, all ROM: FUN_8c0d82ee (material -> hit FX, the strongest one because it
// names by asset), FUN_8c0d8410 (material -> decal, and -> impact sound slot),
// API[378]/FUN_8c076fc4 (the level script declaring its material set). A
// whole-image scan for further material dispatches found only those two functions;
// see docs/formats.md, "The material index, now five values named".
typedef enum {
    ACT_MAT_NONE     = 0,
    ACT_MAT_CONCRETE = 2,
    ACT_MAT_WATER    = 5,
    ACT_MAT_WOOD     = 6,
    ACT_MAT_METAL    = 7,
    ACT_MAT_GLASS    = 9,
    ACT_MAT_METAL_VENTING = 11,
    ACT_MAT_CONCRETE_VARIANT = 12,
} ActMaterial;

// Name for a material index, or NULL when the value has no evidenced name.
const char *act_material_name(unsigned material);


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

/* Wo endete der letzte `act_load()`, und wie gross war die Datei? `.ACT` ist
 * eine feste Folge, kein Tagstrom -- ein Rest am Ende heisst, dass dort etwas
 * steht, das niemand liest. Siehe (435). */
void act_walk_stats(int *end_off, int *size);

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
// (705) zone 0 -> 1 on every leaf, FUN_8c0433bc's force argument (API[226]/[464] pass 1)
void act_force_zones(ActTree *tree);
int act_classify_point(const ActTree *tree, const float pos[3]);
// Count leaves per material value in a loaded tree; returns the leaf count.
// `counts` must have 64 entries (the material field is 6 bits wide).
int act_material_histogram(const ActTree *tree, unsigned counts[64]);

// Result of a successful act_query_segment() call.
typedef struct {
    float point[3];   // world-space hit position
    float normal[3];  // hit polygon's precomputed normal
    float t;           // parametric position along the segment, [0,1]
    int   poly_index;  // index into ActTree.polys
    uint16_t surface_mask; // the owning leaf's whole packed word
    unsigned material;     // surface_mask & 0x3f, i.e. an ActMaterial value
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
//
// CORRECTED 2026-08-12 (todo.md (194)): FUN_8c045f7c HAS since been
// transcribed from the opcodes (it is short; the 991 lines were FPU
// decompile noise), so the paragraph above no longer describes a gap —
// it describes a deliberate DIVERGENCE, and these are the three places
// this function knowingly differs from the DC. Full writeup in
// docs/formats.md, "FUN_8c045f7c and FUN_8c046664: the arithmetic,
// transcribed".
//   1. Straddle handling. The DC does not visit both children with the
//      whole segment; it CLIPS the segment at the split plane
//      (t = -(n.start + d) / (n.(start-end)), the function's only fdiv)
//      and recurses with the two sub-segments. That division is safe by
//      construction — it only runs when the endpoints classify to
//      strictly opposite sides, which makes the denominator the nonzero
//      difference of their signed distances.
//   2. The leaf test is not Möller–Trumbore. The DC tests each
//      sub-segment ENDPOINT against each leaf polygon's plane with
//      d*d < 0.01f (i.e. |d| < 0.1 world units) and then the polygon
//      containment test FUN_8c0a06f4. That is a 0.1-unit-thick skin, and
//      it is sound only because the clip in (1) makes those endpoints the
//      leaf cell's entry/exit points. This port's exact intersection has
//      no such skin, so the player can approach a wall ~0.1 units closer
//      here than on hardware.
//   3. Nearest vs. first. The DC's tree walk returns the FIRST qualifying
//      polygon in leaf order and stops; "nearest" is a property of the
//      DISPATCHER above it (FUN_8c0470da arbitrates between geometry
//      sources by distance, FUN_8c046e96 does not arbitrate at all).
//      This function returns the nearest by parametric t, which is the
//      more useful contract but is not what FUN_8c045f7c does.
//   Also not modelled here: the leaf-level category gate
//   ((leaf_mask & query_mask & 0xffc0) == 0 -> miss, checked BEFORE any
//   polygon), the query mode word, and the hit record's exclude-object
//   field. ActHit carries surface_mask/material but no query mask, so
//   callers currently get hits from every collision category at once.
int act_query_segment(const ActTree *tree, const float a[3], const float b[3], ActHit *out);

// Dieselbe Abfrage mit der Kategorienschranke der DC: ein Blatt kommt nur in
// Frage, wenn (leaf_mask & query_mask & 0xffc0) != 0. Die Schranke wirkt
// WAEHREND der Traversierung, vor jedem Polygontest -- ein abgelehntes Blatt
// laesst ein dahinterliegendes durch. act_query_segment() ist der Sonderfall
// query_mask = 0xffc0 ("jede Kategorie"). Bekannte Nutzer der Maske: die
// Verdeckungsdaempfung des Raumklangs (0x800, aus FUN_8c0d2a70).
/* (1252) The ROM's own .ACT segment walks, measured in recomp/bench (t_actq):
 * mode 1 = FUN_8c045f7c (two-sided), mode 2/3/5 = FUN_8c046664 (only planes
 * the start point is not behind).  Both clip at the split planes, accept a
 * clipped end point within 0.1 of a polygon plane and inside it, and return
 * the FIRST hit in front-to-back walk order; the hit point is that end
 * point.  Use where the caller's ROM mode is known. */
/* (1256) ROM FUN_8c0440b0: does a sphere (centre c, radius r) touch any
 * polygon of a leaf whose category word shares a bit with `mask`?  Boolean,
 * like the ROM (first hit). */
/* (1273) the hero's swept body (FUN_8c044e1c family) */
int  act_sphere_touches(const float (*v)[3], int n, const float c[3], float r);      /* FUN_8c043c42 */
void act_polygon_nearest(const float (*v)[3], int n, const float p[3], float out[3]); /* FUN_8c03e646 */
int  act_sphere_contacts(const ActTree *tree, const float c[3], float r, unsigned mask, int *idx, int max); /* FUN_8c043e70 */

int act_query_sphere_rom(const ActTree *tree, const float c[3], float r, unsigned mask);

int act_query_segment_rom(const ActTree *tree, const float a[3], const float b[3],
                          unsigned query_mask, int mode, ActHit *out);

int act_query_segment_masked(const ActTree *tree, const float a[3], const float b[3],
                             unsigned query_mask, ActHit *out);

#endif
