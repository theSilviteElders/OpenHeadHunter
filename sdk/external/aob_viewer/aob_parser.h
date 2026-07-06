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
#define AOB_MAX_BONE_INFLUENCES 4
#define AOB_MAX_BONE_SLOTS  512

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

/* Up to AOB_MAX_BONE_INFLUENCES bone influences per vertex, from BWGT. */
typedef struct {
    uint16_t indices[AOB_MAX_BONE_INFLUENCES];
    float    weights[AOB_MAX_BONE_INFLUENCES];
    uint8_t  count;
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

    /* Per-vertex bone weights from BWGT, indexed like all_vertices[].
     * count==0 means "rigid" — see vert_owner_bone[] for its fallback bone. */
    aob_vertex_bone_t vert_bones[AOB_MAX_VERTICES * 4];
    /* First surface bone slot that referenced this raw vertex via SIND,
     * -1 if none yet. Fallback transform source for non-BWGT vertices. */
    int          vert_owner_bone[AOB_MAX_VERTICES * 4];

    /* Deferred BWGT blocks: recorded (owning object + byte offset) during
     * the main parse pass and only actually parsed afterwards, once every
     * object's vert_base is final — BWGT's implicit vertex indices (the
     * loop counter 0..cnt-1) are local to the CURRENT object's own vertex
     * range, which isn't necessarily known yet if BWGT appears before that
     * object's own POIN in the file (this is the common case). */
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

    /* Untouched bind-pose (pre-skinning) positions, parallel to
     * all_vertices[]. A single raw vertex index is commonly reused by
     * several surfaces that are rigidly bound to DIFFERENT bones (seam
     * vertices shared across e.g. a holster and the torso) — apply_skinning
     * resolves one "owner" bone per vertex INDEX, which is wrong for those
     * shared corners. build_draw_verts() re-derives the correct position
     * per (vertex, surface) from these untouched coordinates instead, using
     * each surface's own bone. Kept separate so apply_skinning can still
     * mutate all_vertices[] for the legacy point/wireframe/proximity modes. */
    float        bind_vertices[AOB_MAX_VERTICES * 4][3];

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
    uint32_t     draw_indices[AOB_MAX_INDICES * 4];
    int          n_draw_indices;
    int          needs_z_rotation; /* 1 if +90° Z was applied (model-X dominant axis) */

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
 * aob_print_info  — dump a human-readable summary to stdout.
 */
void aob_print_info(const aob_model_t *model);
