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
#define AOB_MAX_OBJECTS      32
#define AOB_MAX_BONES        64
#define AOB_MAX_TEXA_NAMES   32
#define AOB_NAME_LEN         64

/* ── Vertex ──────────────────────────────────────────────────────────────── */
typedef struct {
    float x, y, z;
    float u, v;
    uint32_t argb;      /* per-vertex colour, 0xFFFFFFFF if absent */
} aob_vertex_t;

/* ── Surface (one draw call) ─────────────────────────────────────────────── */
typedef struct {
    char        texture[AOB_NAME_LEN]; /* texture name without extension      */
    int         n_vertices;
    int         n_indices;
    aob_vertex_t vertices[AOB_MAX_VERTICES];
    uint16_t     indices [AOB_MAX_INDICES];
    uint8_t      strip_lens[AOB_MAX_STRIPS]; /* u8 length of each strip (from SLEN) */
    int          n_strips;
    uint8_t      alpha;                /* from parent OBJS ALPA tag           */
    int          n_dl_hints;           /* seam hints contributed by this surface's DL section */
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
    aob_bone_t    local_xform;         /* 3DTM directly on this object        */
    int           has_xform;
} aob_object_t;

/* ── Top-level model ─────────────────────────────────────────────────────── */
typedef struct {
    char         filename[256];

    /* Global tags */
    uint32_t     version;
    float        bounding_radius;

    /* Skeleton */
    int          n_bones;
    aob_bone_t   bones[AOB_MAX_BONES];

    /* Objects */
    int          n_objects;
    aob_object_t objects[AOB_MAX_OBJECTS];

    /* Flat merged arrays (convenience for GL upload) */
    int          total_vertices;
    int          total_indices;
    aob_vertex_t all_vertices[AOB_MAX_VERTICES * 4];
    uint32_t     all_indices [AOB_MAX_INDICES  * 4];  /* 32-bit for GL */

    /* Bounding box (computed after parse) */
    float        bbox_min[3];
    float        bbox_max[3];

    /* UV-seam vertex map: built from the DL section that follows SIND in some AOBs.
     * seam_vertex_map[oob_idx] = base_vertex_idx (same XYZ, different UV), or -1.
     * Indices 0..total_vertices-1 never appear here; only OOB ones do. */
    int16_t      seam_vertex_map[512];

    /* Working storage for DL hints (SIND index → DL_A index pairs); cleared after
     * build_seam_map() which runs between parse_tagstream() and build_merged(). */
    int          n_seam_hints;
    uint16_t     seam_hints_dl  [8192];
    uint16_t     seam_hints_sind[8192];
    uint16_t     seam_hints_dlb [8192];  /* DL_B: UV index for each SIND position */

    /* UV table from UVVE tag */
    float        uv_table[4096][2];      /* [idx][0]=u, [idx][1]=v */
    int          n_uv;

    /* UV-expanded draw vertices (built from POIN + UVVE via DL_B, when available).
     * Used instead of all_vertices/all_indices for GL rendering when n_draw_verts > 0. */
    aob_vertex_t draw_verts  [8192];
    int          n_draw_verts;
    uint32_t     draw_indices[AOB_MAX_INDICES * 4];
    int          n_draw_indices;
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
