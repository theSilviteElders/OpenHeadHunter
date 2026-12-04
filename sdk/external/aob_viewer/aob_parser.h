#pragma once
/*
 * aob_parser.h — Headhunter (Dreamcast) AOB format parser
 *
 * Supports:
 *   - No-header AOB  (tag stream starts at byte 0)
 *   - Standard DOWM  (magic "DOWM" + entry table)
 *   - DOWMAP01       (magic "DOWMAP01.PVR\0\0\0\0" + 363-entry offset table)
 *
 * Tag stream: VERS, RADI, NAME, ALPA, 3DTM, CHLD, SURF, SIND, UVVE, ARGB,
 *             POIN, TEXT, TEXA, SLEN, SURS, SURE, FILT, BILI, LINK, TREE,
 *             PSLI, COLI, LGLI, OBJ_, OBJS, 3DND, 2DND, EOA_, AOA_,
 *             ADDI, USRC, 4OBJ, IND\x04, EEOF
 */

#include <stdint.h>
#include <stddef.h>

/* ── Limits ──────────────────────────────────────────────────────────────── */
/* Sized for Headhunter: JACKHALFACTION.AOB has 1228 verts/45 surfaces/~15 OBJS */
#define AOB_MAX_SURFACES     64
#define AOB_MAX_VERTICES   2048   /* per surface */
#define AOB_MAX_INDICES    4096   /* per surface */
#define AOB_MAX_STRIPS      512   /* per surface */
/* JACKHALFACTION.AOB alone has 53 real NAME-tagged (sub-)objects once
 * parsed correctly (collision hulls, particle emitters, weapon variants,
 * and the actual body/hair/face surfaces are all separately named) — the
 * old cap of 32 silently dropped every object past the 32nd, and every
 * surface belonging to a dropped object got misattributed to whatever
 * object was still active, which is what produced the "20 unrelated
 * surfaces on All_Coll_RL_Arm" corruption. */
#define AOB_MAX_OBJECTS     128
/* Also used for the scene-graph node array (nodes[]) — every OBJS/object
 * plus the full skeleton and any collision-hull nodes all share this pool. */
#define AOB_MAX_BONES       256
#define AOB_MAX_TEXA_NAMES   32
#define AOB_NAME_LEN         64
#define AOB_MAX_PROX_EDGES 8192  /* k-NN proximity edges for mode 5 */
#define AOB_MAX_PROX_TRIS 16384  /* triangles found in kNN graph */
#define AOB_MAX_CHILDREN      8
#define AOB_MAX_BONE_INFLUENCES 8 /* real BWGT child count is an unbounded per-vertex
                                    * u16 in the DC format (ground-truthed via
                                    * FUN_8c0bdd40 case 0x11); JACKHALFACTION.AOB
                                    * alone has real entries with 4 children (id
                                    * would have been silently truncated at the old
                                    * cap of 4, i.e. 3 children) — sized with margin,
                                    * not tuned to one observed sample. */
#define AOB_MAX_BONE_SLOTS  512
/* BPNT ("bone point") is a small auxiliary vertex-like buffer, separate
 * from POIN, that BWGT blends toward — see aob_vertex_bone_t. */
#define AOB_MAX_BPNT       8192

/* ── Vertex ──────────────────────────────────────────────────────────────── */
typedef struct {
    float x, y, z;
    float u, v;
    uint32_t argb;      /* per-vertex colour, 0xFFFFFFFF if absent */
} aob_vertex_t;

/* ── Surface (one draw call) ─────────────────────────────────────────────── */
/* SIND encodes each strip "point" (corner) as a triple of independent u16
 * indices — (vertex_idx, uv_idx, argb_idx) — not a flat vertex-index list.
 * indices[]/uv_indices[]/argb_indices[] are parallel arrays, one entry per
 * point; strip_lens[] (from SLEN) still says how many consecutive points
 * form each triangle strip, exactly as before. See the real game's SURF
 * reader (decompiled FUN_8c0b935c): it reads a u16 count, then count*3 u16
 * values, and left-shifts each of the 3 by the byte-stride of the table it
 * indexes (POIN=16, UVVE=8, ARGB=4) to turn it into a byte offset. */
typedef struct {
    char        texture[AOB_NAME_LEN]; /* texture name without extension      */
    /* ENVM/ENVS second texture layer. A surface carrying one of these has two
     * textures: the TEXT before the tag is the skin, the one after it is the
     * reflection map. Without the split the second overwrites the first -- 11
     * of BIKEJACK.AOB's surfaces used to come out textured `environ`. */
    char        env_texture[AOB_NAME_LEN];
    uint8_t     env_mode;              /* 0 = none, 1 = ENVM, 2 = ENVS        */
    uint8_t     env_strength;          /* the tag's one payload byte          */
    int         n_vertices;
    int         n_indices;
    aob_vertex_t vertices[AOB_MAX_VERTICES];
    uint16_t     indices     [AOB_MAX_INDICES]; /* vertex index per point (into POIN)  */
    uint16_t     uv_indices  [AOB_MAX_INDICES]; /* UV index per point (into UVVE)       */
    uint16_t     argb_indices[AOB_MAX_INDICES]; /* colour index per point (into ARGB)   */
    uint8_t      strip_lens[AOB_MAX_STRIPS]; /* u8 length of each strip (from SLEN) */
    int          n_strips;
    uint8_t      alpha;                /* from parent OBJS ALPA tag           */
    int          bone;                 /* bone slot from LINK-per-SURF, -1 if none */
    int          draw_idx_start;       /* start offset in model->draw_indices  */
    int          draw_idx_count;       /* number of entries in draw_indices     */
    int          visible;              /* runtime toggle, default 1 -- set via
                                         * aob_set_surfaces_visible_by_prefix(),
                                         * NOT baked into draw_indices so it can
                                         * be flipped without a re-upload */
    uint8_t      filter_bilinear;      /* from FILT + its BILI/NONE mode tag  */
    uint8_t      additive;             /* from the bare ADDI marker tag       */
    /* filter_bilinear / additive mirror src/aob_loader.h's surf_filter[] and
     * surf_additive[] -- keep the two parsers in step, the viewer is the
     * oracle the game loader is checked against. Ground truth in one line:
     * FUN_8c0b935c's SURF sub-tag table (pointer table at 0x8c13d6e8) maps
     * ADDI -> `flags |= 0x10` and FILT -> `flags |= FUN_8c0b8e80()` (4 for
     * BILI, 0 for NONE); FUN_8c0c3fa4 shifts bits 2-3 into the TSP filter
     * field and reads bit 4 both to force the translucent path and to swap
     * the DST blend factor from Inverse Src Alpha to One. See
     * src/aob_loader.h for the full derivation. */
} aob_surface_t;

/* ── Bone transform (3DTM = 3×4 row-major float matrix) ─────────────────── */
typedef struct {
    float m[12];   /* [r0c0..r0c3, r1c0..r1c3, r2c0..r2c3]; translation at m[3],m[7],m[11] */
    int   slot;    /* bone slot from CHLD tag; -1 if no CHLD preceded this 3DTM */
} aob_bone_t;

/* ── Named object (OBJS block) ───────────────────────────────────────────── */
typedef struct {
    char          name[AOB_NAME_LEN];
    uint8_t       alpha;
    int           n_surfaces;
    aob_surface_t surfaces[AOB_MAX_SURFACES];
    int           vert_base;  /* all_vertices[] range added by this object's own POIN(s) */
    int           vert_count; /* SIND vertex_idx / BWGT's implicit 0..cnt-1 are LOCAL to
                                * this range — see the rebase pass in aob_load(). */

    /* uv_table[] range added by this object's own UVVE(s) -- same "LOCAL
     * index, rebase once final" story as vert_base/vert_count above, and
     * for the same reason (SIND's uv_idx is local to the object's own UVVE
     * data, and SIND commonly precedes UVVE within an object's tag block).
     * Ground truth: a file with a single UVVE block total (uv_base==0 for
     * its only object, e.g. H_ADRENALINE.AOB) renders correctly either way
     * since local==global there, which is exactly why this bug (uv_idx
     * treated as a flat global index into the whole file's cumulative
     * uv_table[]) stayed hidden until a model with multiple per-object UVVE
     * blocks was checked -- JACKHALFACTION.AOB has 27, and every uv lookup
     * past the first object came out wrong, landing in a EARLIER, unrelated
     * object's UV data (confirmed via AOB_DEBUG_UV: adjacent triangle-strip
     * corners jumping between wildly unrelated (u,v) coordinates, instead
     * of the smooth small steps a correctly-wound strip should show). */
    int           uv_base;
    int           uv_count;

    /* argb_table[] range added by this object's own ARGB tag(s) -- same
     * local-index/rebase story as uv_base/uv_count. */
    int           argb_base;
    int           argb_count;

    /* (1182) nver_table[] range of this object's own NVER block. An
     * object's NVER count is not its POIN count (JACK.AOB All_Head: 360 / 521):
     * the SIND triple's third member indexes the normals of a lit object the
     * way it indexes the ARGB table of an unlit one. */
    int           nver_base;
    int           nver_count;

    /* LINK is a run-length-encoded PER-VERTEX bone table, not "one bone per
     * SURF" as earlier sessions assumed — ground truth from the real
     * engine's skin-transform code (FUN_8c0105ac): each raw u32 entry packs
     * (bone_slot = low 16 bits, run_length = high 16 bits) — "the next
     * run_length consecutive vertices use this bone". Confirmed empirically
     * against JACKHALFACTION.AOB's HalfAction_Body: 20 LINK entries whose
     * run_lengths sum to exactly 491 (its full vertex count), walking
     * sequentially through skeleton slots 1..21. Stored raw here at LINK-
     * parse time (which happens before this object's own POIN, so vert_base
     * isn't final yet) and walked in the post-parse rebase pass once
     * vert_base is known, to fill vert_owner_bone[] per actual vertex. */
    uint32_t      link_runs[128];
    int           n_link_runs;

    /* BPNT ("bone point") is a small auxiliary vertex-like buffer that BWGT
     * blends toward — see aob_vertex_bone_t and BLNK below. Indexed into
     * model->bpnt_bind[]/bpnt_world[], analogous to vert_base/vert_count
     * for POIN. */
    int           bpnt_base;
    int           bpnt_count;

    /* BLNK is BPNT's own run-length bone table, byte-identical in format to
     * LINK (bone_slot low 16 bits, run_length high 16 bits) — resolved the
     * same way, into model->bpnt_owner_bone[]. */
    uint32_t      blnk_runs[128];
    int           n_blnk_runs;
} aob_object_t;

/* ── Scene-graph / skeleton node (TREE/CHLD/3DTM hierarchy) ──────────────────
 * Ported from src/aob_loader.c's proven working design (same struct shape,
 * same TREE-stack parsing algorithm) — see build_node_hierarchy() in
 * aob_parser.c for the parser side, and apply_skinning() for how these get
 * turned into final vertex positions. */
typedef struct {
    char  name[AOB_NAME_LEN];
    float local_matrix[12];
    float world_matrix[12];
    int   has_matrix;
    int   parent;
    int   child_count;
    int   children[AOB_MAX_CHILDREN];
    int   bone_slot;
} aob_node_t;

/* Per-vertex BWGT entry. Ground truth traced through the real engine's
 * render path (FUN_8c0bdd40 case 0x11 + FUN_8c0105ac/FUN_8c010080 +
 * FUN_8c0102d0, the actual blend): BWGT is NOT a skeleton bone-weight
 * table. It blends between:
 *   - "primary": another vertex's own rigidly-transformed POIN position,
 *     within the SAME object's own vertex range (local index; typically,
 *     but not necessarily, the vertex's own index — confirmed 1:1 for
 *     JACKHALFACTION.AOB's HalfAction_Body, all 491 vertices).
 *   - 0-3 "children": BPNT ("bone point") positions, independently
 *     rigidly-transformed via their own BLNK run table — local indices
 *     into the SAME object's own bpnt_bind[]/bpnt_world[] range.
 * Both sources are rigid-per-run transforms (LINK for POIN, BLNK for
 * BPNT); BWGT just linearly blends the results. See apply_bwgt_blend(). */
typedef struct {
    uint8_t  has_bwgt;
    uint16_t primary_idx;                        /* local POIN-vertex index (same object) */
    float    primary_weight;
    uint8_t  n_children;
    uint16_t bpnt_idx   [AOB_MAX_BONE_INFLUENCES - 1]; /* local BPNT-point index (same object) */
    float    bpnt_weight[AOB_MAX_BONE_INFLUENCES - 1];
} aob_vertex_bone_t;

/* ── Top-level model ─────────────────────────────────────────────────────── */
typedef struct {
    char         filename[256];

    /* Global tags */
    uint32_t     version;
    float        bounding_radius;

    /* Skeleton (flat log of every 3DTM seen, kept for the mode-5 brute-force
     * path and old tooling) */
    int          n_bones;
    aob_bone_t   bones[AOB_MAX_BONES];

    /* Scene-graph node hierarchy (TREE/CHLD/3DTM), used for real skinning */
    int          n_nodes;
    aob_node_t   nodes[AOB_MAX_BONES];
    int          slot_to_node[AOB_MAX_BONE_SLOTS];

    /* Per-vertex BWGT entry, indexed like all_vertices[]. has_bwgt==0 means
     * "rigid" — see vert_owner_bone[] for its (LINK-run-derived) bone. */
    aob_vertex_bone_t vert_bones[AOB_MAX_VERTICES * 4];
    /* Per-vertex bone slot resolved from LINK's run-length table (see
     * aob_object_t.link_runs) — this is the rigid per-vertex bone used both
     * as the base transform for every vertex and as BWGT's "primary"
     * blend-target source (a vertex's own rigidly-transformed position). */
    int          vert_owner_bone[AOB_MAX_VERTICES * 4];

    /* BPNT ("bone point") buffer — a small auxiliary vertex-like array,
     * separate from POIN, that BWGT's "child" entries blend toward. Bind-
     * pose positions in bpnt_bind[]; rigidly transformed (via BLNK's own
     * run-length bone table, resolved into bpnt_owner_bone[]) into
     * bpnt_world[] in the post-parse pass, before BWGT blending runs. */
    int          total_bpnt;
    float        bpnt_bind [AOB_MAX_BPNT][3];
    float        bpnt_world[AOB_MAX_BPNT][3];
    int          bpnt_owner_bone[AOB_MAX_BPNT];

    /* Deferred BWGT blocks: recorded (owning object + byte offset) during
     * the main parse pass and only actually parsed afterwards, once every
     * object's vert_base/bpnt_base is final — BWGT's local indices (both
     * the primary POIN-vertex index and child BPNT-point indices) are
     * local to the CURRENT object's own ranges, which aren't necessarily
     * known yet if BWGT appears before that object's own POIN/BPNT in the
     * file (this is the common case). */
    int          n_pending_bwgt;
    int          pending_bwgt_obj[256];
    size_t       pending_bwgt_pos[256];

    /* Objects */
    int          n_objects;
    aob_object_t objects[AOB_MAX_OBJECTS];

    /* Flat merged arrays (convenience for GL upload) */
    int          total_vertices;
    int          total_indices;
    aob_vertex_t all_vertices[AOB_MAX_VERTICES * 4];
    uint32_t     all_indices [AOB_MAX_INDICES  * 4];  /* 32-bit for GL */

    /* Untouched bind-pose copy of all_vertices[], snapshotted right before
     * apply_skinning() mutates all_vertices[] in place. A raw POIN vertex
     * index is commonly reused by multiple surfaces/objects bound to
     * DIFFERENT rigid bones (e.g. All_Shoe_Left/Right and All_CheapShadow
     * reuse indices from HalfAction_Body's own POIN range) — build_draw_verts()
     * needs each surface's own correctly-transformed position derived from
     * this untouched bind pose, not the single shared (one-owner-wins)
     * result baked into all_vertices[]. See build_draw_verts()'s comment. */
    aob_vertex_t bind_vertices[AOB_MAX_VERTICES * 4];


    /* Bounding box (computed after parse) */
    float        bbox_min[3];
    float        bbox_max[3];

    /* UV table from UVVE tag */
    float        uv_table[4096][2];      /* [idx][0]=u, [idx][1]=v */
    int          n_uv;

    /* Colour table from ARGB tag (indexed by SIND's argb_idx, same append-
     * across-multiple-tags convention as uv_table). */
    uint32_t     argb_table[4096];
    int          n_argb;

    /* UV-expanded draw vertices (built from POIN + UVVE via DL_B, when available).
     * Used instead of all_vertices/all_indices for GL rendering when n_draw_verts > 0.
     * JACKHALFACTION.AOB alone needs ~10k+ once its 53 real objects are
     * correctly separated (previously capped/truncated at 8192, silently
     * cutting off geometry before the fix that split objects properly). */
    aob_vertex_t draw_verts  [24576];
    int          n_draw_verts;
    /* NVER vertex normals, kept in arrays PARALLEL to all_vertices[] and
     * draw_verts[] rather than as fields of aob_vertex_t -- that type is
     * embedded per-surface (vertices[2048] x 64 surfaces x 128 objects), so
     * three extra floats there cost over 200 MB of .bss.
     * Ground truth (todo.md (57)): NVER uses the same stride-12 reader as
     * POIN (FUN_8c0b8a06), and FUN_8c0c3fa4's skinned branch runs the normal
     * array through the same skin-transform routine as the positions --
     * FUN_8c0105ac called twice, obj+0x50 then obj+0x4c, each with its own
     * LINK run table. Normals are real, per-vertex and bone-skinned.
     * (0,0,0) means the object carried no NVER block. */
    float        vert_normals[AOB_MAX_VERTICES * 4][3];
    float        nver_table[AOB_MAX_VERTICES * 4][3];   /* (1182) as the file has them */
    int          n_nver;
    float        draw_vert_normals[24576][3];
    uint32_t     draw_indices[AOB_MAX_INDICES * 4];
    int          n_draw_indices;
    int          needs_z_rotation; /* 1 if +90° Z was applied (model-X dominant axis) */

    /* Per-draw-vertex source data for animated re-skinning (aob_anim.c).
     * draw_verts[] positions are baked to a fixed BIND pose by
     * build_draw_verts() at load time (it calls transform_point_rigid()
     * once per vertex and discards the inputs) -- these two parallel
     * arrays keep those same inputs around so aob_apply_animation_frame()
     * can redo that exact same call every frame with updated bone world
     * matrices instead. draw_vert_src_poin[i] is the *global* POIN index
     * (into bind_vertices[]) draw_verts[i] was built from; draw_vert_bone[i]
     * is the resolved rigid bone slot (vert_owner_bone[] with the owning
     * surface's bone as fallback, -1 if neither resolved -- see
     * build_draw_verts()). Only meaningful for i < n_draw_verts. */
    int draw_vert_src_poin[24576];
    int draw_vert_bone[24576];

    /* Proximity edges + triangles (k=4 NN, for mode 5 brute-force render).
     * Edges stored as (a,b) with a<b; triangles as (i,j,k) with outward normals. */
    int   prox_edges[AOB_MAX_PROX_EDGES][2];
    int   n_prox_edges;
    int   prox_tris [AOB_MAX_PROX_TRIS][3];
    int   n_prox_tris;
} aob_model_t;

/* ── Public API ──────────────────────────────────────────────────────────── */

/*
 * aob_load  — load and parse an AOB file.
 * Returns 1 on success, 0 on error (message printed to stderr).
 */
int aob_load(aob_model_t *model, const char *path);

/*
 * aob_free  — release any heap resources (currently a no-op since
 * the model uses fixed-size arrays, but call it for future-proofing).
 */
void aob_free(aob_model_t *model);

/*
 * aob_set_surfaces_visible_by_prefix — set surf->visible on every surface
 * belonging to an object whose name starts with `prefix` (case-insensitive).
 * Ported from the real game's equip-state visibility mechanism (see
 * AGENTS.md: API[613] set_equipped_weapon_visible hides all "Wp_"/"WP_"
 * weapon submeshes on Jack the same way) -- aob_viewer has no equip-state
 * system, so this is exposed as a manual toggle instead (see main.c's H key).
 * Returns the number of surfaces whose visible flag was changed.
 */
int aob_set_surfaces_visible_by_prefix(aob_model_t *model, const char *prefix, int visible);

/* Same, matching `token` anywhere in the object name rather than only at the
 * start. Use this for markers that are not guaranteed to lead the name --
 * `CHEAPSHADOW` is the live case, since Jack's models spell it
 * `All_CheapShadow`. See todo.md (186). */
int aob_set_surfaces_visible_by_substr(aob_model_t *model, const char *token, int visible);

/* ── Internal helpers exposed for aob_anim.c ────────────────────────────────
 * Not part of the "stable" public API -- these are aob_parser.c's own
 * matrix/skinning primitives (used at load time to bake the bind pose),
 * exposed so aob_anim.c can redo the same math per-frame with animated
 * bone matrices instead of re-deriving an equivalent implementation. */

/* out = a * b (3x4 row-major, row-vector convention: v' = v * M). */
void aob_mul_3x4(float out[12], const float a[12], const float b[12]);

/* Recompute every node's world_matrix from its local_matrix + parent chain.
 * Call after mutating any node's local_matrix (e.g. from an animation pose)
 * and before transform_point_rigid()/aob_transform_point_rigid(). */
void aob_compute_world_matrices(aob_model_t *model);

/* Rigid transform: bind-pose (x,y,z) via `bone`'s resolved node world
 * matrix (identity if unresolved). Pure -- no BWGT blending. */
void aob_transform_point_rigid(const aob_model_t *model, float x, float y, float z,
                               int bone, float *ox, float *oy, float *oz);

/* Re-run the rigid POIN skinning pass (all_vertices[] <- bind_vertices[] via
 * vert_owner_bone[]) using the CURRENT node world matrices. Call after
 * aob_compute_world_matrices() to refresh with an animated pose. Exposed
 * (was static apply_skinning()) so aob_anim.c can redo BWGT's prerequisite
 * per-frame instead of only at load time -- see the BWGT re-apply note in
 * aob_apply_animation_frame(). */
void aob_apply_skinning(aob_model_t *model);

/* Re-run the rigid BPNT transform (bpnt_world[] <- bpnt_bind[] via
 * bpnt_owner_bone[]) using the CURRENT node world matrices. Call after
 * aob_apply_skinning() (BWGT blend order requirement, see apply_bwgt_blend's
 * doc comment) and before aob_apply_bwgt_blend(). */
void aob_transform_bpnt_points(aob_model_t *model);

/* BWGT blend pass: overwrite all_vertices[] positions for every
 * BWGT-weighted vertex with a weighted blend of another already-rigidly-
 * transformed vertex plus 0-3 BPNT points. Must run after
 * aob_apply_skinning()+aob_transform_bpnt_points() using the SAME pose
 * (their outputs are this function's inputs). Exposed so aob_anim.c can
 * redo the blend per-frame with an animated pose, not just once at load. */
void aob_apply_bwgt_blend(aob_model_t *model);

/*
 * aob_print_info  — dump a human-readable summary to stdout.
 */
void aob_print_info(const aob_model_t *model);/* (1182) the absolute ARGB index of a corner's raw third SIND member, as
 * the old post-parse rebase computed it (0 when out of range). */
static inline int aob_surf_argb_abs(const aob_model_t *m, const aob_object_t *o, int raw)
{
    int ai = raw + o->argb_base;
    return (ai >= 0 && ai < m->n_argb) ? ai : 0;
}


