/*
 * aob_parser.c — Headhunter (Dreamcast) AOB format parser
 */

#include "aob_parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ── Byte-reading helpers ────────────────────────────────────────────────── */
static inline uint8_t  r8 (const uint8_t *b, size_t o) { return b[o]; }
static inline uint16_t r16(const uint8_t *b, size_t o) {
    return (uint16_t)(b[o] | ((uint16_t)b[o+1] << 8));
}
static inline uint32_t r32(const uint8_t *b, size_t o) {
    return (uint32_t)( b[o]         | ((uint32_t)b[o+1] <<  8) |
                      ((uint32_t)b[o+2] << 16) | ((uint32_t)b[o+3] << 24) );
}
static inline float rf(const uint8_t *b, size_t o) {
    uint32_t u = r32(b, o);
    float    f;
    memcpy(&f, &u, 4);
    return f;
}

/* ── FourCC helpers ──────────────────────────────────────────────────────── */
#define TAG4(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

static inline int tag_eq(const uint8_t *p, const char *t) {
    return p[0]==t[0] && p[1]==t[1] && p[2]==t[2] && p[3]==t[3];
}

/* All known tags.
 * The 27-entry FUN_8c0bdd40 SubObject dispatch (see AGENTS.md) adds several
 * tags beyond what earlier sessions had identified: OBLI, SHAD, 2DPS, UVAN,
 * NVER, NLNK, NOLK, BPNT, BLNK, MIXS (+ its own NUMT/MELE/BMEL/MIXE sub-
 * tags), C2NI, N2CI, OBJE, COLA, VALP. Without these, the parser fell back
 * to blind 2-byte-increment scanning the instant one appeared — which is
 * exactly what happened right after JACKHALFACTION.AOB's first surface
 * (holster): its NVER block wasn't recognized, and everything from the
 * second surface onward was reconstructed from whatever the scanner
 * happened to stumble onto next. A second, unrelated collision/VFX sub-
 * format was also found and added: COLS/NODE/VERT/FACE/COLE (small
 * collision hulls) and PSYS/PPAR/POBJ/PSYE (particle-effect emitters,
 * e.g. breath fog), plus COLO (a bare marker seen once), and USRN/EOF_
 * (credits-block tags at EOF). All confirmed by hand-decoding the full
 * JACKHALFACTION.AOB tag stream byte-for-byte end to end. */
static const char *KNOWN_TAGS[] = {
    "VERS","NAME","RADI","2DOB","ALPA","TREE","3DTM",
    "PSLI","COLI","LGLI","LINK","CHLD",
    "SURF","SURS","SURE","TEXT","TEXA","SLEN","SIND","UVVE","ARGB","POIN","BWGT",
    "DYN_","OBJ_","OBJS","3DND","2DND","4OBJ","EOA_","AOA_",
    /* NONE is BILI's opposite number in FUN_8c0b8e80's two-entry mode table
     * (strings at 0x8c13e1b8/0x8c13e1c0) -- both are zero-payload tags that
     * follow FILT. It was missing here, so a FILT:NONE surface dropped the
     * mode tag into the 2-byte fallback scanner. 2512 corpus files use it. */
    "ADDI","FILT","BILI","NONE","USRC","EEOF",
    /* 27-entry SubObject dispatch additions */
    "OBLI","SHAD","2DPS","NVER","NLNK","NOLK","BPNT","BLNK",
    "MIXS","NUMT","MELE","BMEL","MIXE","C2NI","N2CI","OBJE","VALP",
    /* UVAN and COLA are documented (AGENTS.md) but not implemented — never
     * encountered in a supported file yet, and left OUT of this table on
     * purpose: recognizing a tag without being able to parse its payload
     * would make the 2-byte fallback scanner stop on it mid-recovery from
     * an unrelated desync, without actually resolving anything. */
    /* Collision hull sub-format */
    "COLS","NODE","VERT","FACE","COLE","COLO",
    /* Particle-effect emitter sub-format */
    /* ENVS was missing: it is ENVM's sibling (entries 2 and 3 of the same
     * SURF sub-tag table, identical 1-byte payload), and without it here the
     * 122 ENVS surfaces in the corpus fell through to the fallback scanner
     * and their reflection texture overwrote their skin. */
    "PSYS","PPAR","POBJ","PSYE","ENVM","ENVS",
    /* EOF / credits block */
    "USRN","EOF_",
    NULL
};
/* IND\x04 handled separately */

static int is_known_tag(const uint8_t *p) {
    /* Special: IND\x04 */
    if (p[0]=='I' && p[1]=='N' && p[2]=='D' && p[3]==0x04) return 1;
    for (int i = 0; KNOWN_TAGS[i]; i++)
        if (tag_eq(p, KNOWN_TAGS[i])) return 1;
    return 0;
}

/* ── Find next known tag ─────────────────────────────────────────────────── */
static size_t next_tag(const uint8_t *data, size_t pos, size_t len) {
    for (size_t i = pos; i + 4 <= len; i++)
        if (is_known_tag(data + i)) return i;
    return len; /* not found */
}

/* ── POIN parser ─────────────────────────────────────────────────────────── */
/*
 * Returns number of vertices parsed; writes into verts[].
 * *end_pos is set to the byte after the last vertex data consumed.
 *
 * Ground truth from the real engine (decompiled FUN_8c0bdd40 case 0xf,
 * paired with the shared vertex-block reader FUN_8c0b8a06): the caller
 * reads a single plain u16 count, then FUN_8c0b8a06 reads exactly
 * count*0xc (12) bytes — always stride 12, unconditionally, no simple-vs-
 * complex mode branching at all. The previous vc_byte/cc_byte "mode"
 * detection here was a misport (very likely of OBLI's actual mode-header
 * logic, which DOES need it — see parse_obli()) — it happened to give the
 * same answer whenever the count fit in one byte (cc_byte==0, the common
 * case for small props), but silently corrupted every POIN/NVER/BPNT/VERT
 * block whose vertex count exceeded 255 (cc_byte!=0): confirmed by hand-
 * decoding JACKHALFACTION.AOB's body mesh, where a 491-vertex block was
 * misread as a "complex mode" header and desynced everything after it —
 * the root cause of Jack's shattered/degenerate render. FUN_8c0b8a06 is
 * shared verbatim by POIN, NVER (normals) and BPNT (bone points), so this
 * same reader is reused for all three (and for the ASW-side VERT tag). */
static int parse_poin(const uint8_t *data, size_t pos, size_t len,
                      float verts[][3], int max_verts, size_t *end_pos)
{
    if (pos + 2 > len) { *end_pos = pos; return 0; }
    int vert_count = (int)r16(data, pos);
    size_t p = pos + 2;

    if (vert_count > max_verts) vert_count = max_verts;
    int n = 0;
    for (; n < vert_count && p + 12 <= len; n++, p += 12) {
        verts[n][0] = rf(data, p+0);
        verts[n][1] = rf(data, p+4);
        verts[n][2] = rf(data, p+8);
    }
    *end_pos = p;
    return n;
}

/* ── OBLI parser ─────────────────────────────────────────────────────────── */
/*
 * Ground truth: decompiled FUN_8c0b8638. Header is a u16 "mode" that (for
 * mode==4) consumes one extra byte and is then treated as 3, then for any
 * mode in (0,4) consumes that many further single-byte fields (mirrors the
 * mode/format-byte scheme that was mistakenly copied into the old POIN
 * parser instead). After the header: u16 entry count, u16 comp (0-4 floats
 * per entry), then count entries of comp floats each. We don't use the
 * data (oblique/skew transforms, not needed for rendering) — only its byte
 * length, to keep the tag stream aligned. */
static size_t parse_obli(const uint8_t *data, size_t pos, size_t len)
{
    if (pos + 2 > len) return pos;
    uint16_t mode = r16(data, pos);
    size_t p = pos + 2;
    if (mode != 0) {
        int m = (int)mode;
        if (m == 4) { p += 1; m -= 1; }
        if (m != 0) {
            p += 1; m -= 1;
            if (m != 0) {
                p += 1; m -= 1;
                if (m != 0) p += 1;
            }
        }
    }
    if (p + 4 > len) return p;
    uint16_t count = r16(data, p); p += 2;
    uint16_t comp  = r16(data, p); p += 2;
    p += (size_t)count * comp * 4;
    return p;
}

/* ── Scene-graph node helpers (ported from src/aob_loader.c) ─────────────── */
/* Start a new node as a child of node_cur (or a root if node_cur < 0). */
static int aob_node_push(aob_model_t *model, int node_cur)
{
    if (model->n_nodes >= AOB_MAX_BONES) return -1;
    int idx = model->n_nodes;
    aob_node_t *n = &model->nodes[idx];
    memset(n, 0, sizeof(*n));
    n->local_matrix[0] = 1; n->local_matrix[5] = 1; n->local_matrix[10] = 1;
    n->parent = -1;
    if (node_cur >= 0) {
        aob_node_t *parent = &model->nodes[node_cur];
        if (parent->child_count < AOB_MAX_CHILDREN)
            parent->children[parent->child_count++] = idx;
        n->parent = node_cur;
    }
    model->n_nodes++;
    return idx;
}

/* Compose two 3x4 row-major matrices in ROW-VECTOR order: `a` is applied
 * first, `b` second, i.e. out is the matrix for  v' = (v x a) x b.
 * For the scene graph that means out = local (x) parent_world.
 *
 * This used to be the column-vector product (out = parent * local, with the
 * translation carried as a_rot * b_trans + a_trans) paired with a
 * column-vector aob_transform_point_rigid(). That pair is self-consistent,
 * so nothing ever looked numerically wrong -- but it is the transpose of
 * what 3DTM actually stores, and transposing a hierarchy of rotations tips
 * the whole skeleton over. Ground truth: composing JACKHALFACTION.AOB's 23
 * bones both ways and reading off the joint positions.
 *   column-vector: pelvis (0,99,0), head (-71,101,0), feet (100,113,+-12)
 *                  -- the whole body lies flat at pelvis height along X.
 *   row-vector:    pelvis (0,99,0), head (0,170,1), feet (10,-0.5,-6),
 *                  hands (+-57,118,-16) -- an upright 192-unit human whose
 *                  feet sit on the y=0 ground plane.
 * The row-vector reading is also what AGENTS.md/CLAUDE.md have documented as
 * the invariant all along ("row-vector convention, v' = v x M"); only the
 * code disagreed. See todo.md (39). */
void aob_mul_3x4(float out[12], const float a[12], const float b[12])
{
    out[0]  = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1]  = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2]  = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[4]  = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5]  = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6]  = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    /* translation: a_trans (row vector) x b_rot + b_trans */
    out[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    out[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    out[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
}

/* Compute world_matrix for every node: root nodes (parent<0) use their local
 * matrix directly; others compose parent_world * local. Nodes are created
 * in traversal order during parsing, so a parent always precedes its
 * children in model->nodes[] and this single forward pass suffices — no
 * separate topological sort needed. */
void aob_compute_world_matrices(aob_model_t *model)
{
    for (int i = 0; i < model->n_nodes; i++) {
        aob_node_t *n = &model->nodes[i];
        if (n->parent < 0) {
            memcpy(n->world_matrix, n->local_matrix, sizeof(n->local_matrix));
        } else {
            /* Row-vector order: local first, then the parent's world. */
            aob_mul_3x4(n->world_matrix, n->local_matrix, model->nodes[n->parent].world_matrix);
        }
    }
}

static const float g_identity_3x4[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };

/* Rigid transform: bind-pose (x,y,z) via `bone`'s world matrix (identity if
 * unresolved). Pure — no BWGT involved. Used for the base rigid pass over
 * both POIN vertices (via vert_owner_bone[], LINK-derived) and BPNT points
 * (via bpnt_owner_bone[], BLNK-derived) — see apply_skinning() and
 * transform_bpnt_points(). BWGT blending is a separate pass afterward
 * (apply_bwgt_blend()) since it needs to reference OTHER already-rigidly-
 * transformed vertices/points, not just its own bind-pose coordinates. */
void aob_transform_point_rigid(const aob_model_t *model, float x, float y, float z,
                                  int bone, float *ox, float *oy, float *oz)
{
    int ni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bone] : -1;
    const float *m = (ni >= 0 && ni < model->n_nodes)
                   ? model->nodes[ni].world_matrix : g_identity_3x4;
    /* Row-vector: v' = v x M (see aob_mul_3x4's comment for the ground
     * truth that settled this). The transposed column-vector form that
     * used to be here is what laid the whole skeleton on its side. */
    *ox = m[0]*x + m[4]*y + m[8]*z  + m[3];
    *oy = m[1]*x + m[5]*y + m[9]*z  + m[7];
    *oz = m[2]*x + m[6]*y + m[10]*z + m[11];
}

/* Rigid pass over every POIN vertex, using vert_owner_bone[] (resolved from
 * LINK's run-length bone table — see the LINK tag handler). This is the
 * base position BWGT's "primary" entries blend from (see apply_bwgt_blend,
 * which runs after this and after transform_bpnt_points()).
 *
 * Reads from bind_vertices[] (the untouched rest pose, snapshotted once by
 * the caller before the first call) and writes into all_vertices[] — safe
 * to call repeatedly with new world matrices (e.g. once per animated frame
 * from aob_apply_animation_frame()), unlike an earlier version of this
 * function that snapshotted bind_vertices from all_vertices on every call:
 * that corrupted the rest pose the moment it was re-invoked after the first
 * (now-transformed) all_vertices had already overwritten the raw data it
 * was about to be "snapshotted" from. */
void aob_apply_skinning(aob_model_t *model)
{
    aob_compute_world_matrices(model);
    for (int vi = 0; vi < model->total_vertices; vi++) {
        const aob_vertex_t *bv = &model->bind_vertices[vi];
        int bone = model->vert_owner_bone[vi];
        if (bone < 0) continue;
        aob_vertex_t *v = &model->all_vertices[vi];
        aob_transform_point_rigid(model, bv->x, bv->y, bv->z, bone, &v->x, &v->y, &v->z);
    }
}

/* Rigid pass over every BPNT point, using bpnt_owner_bone[] (resolved from
 * BLNK's run-length bone table, byte-identical format to LINK). Writes
 * bpnt_bind (untouched) transformed into bpnt_world. */
void aob_transform_bpnt_points(aob_model_t *model)
{
    for (int i = 0; i < model->total_bpnt; i++) {
        int bone = model->bpnt_owner_bone[i];
        aob_transform_point_rigid(model, model->bpnt_bind[i][0], model->bpnt_bind[i][1],
                              model->bpnt_bind[i][2], bone,
                              &model->bpnt_world[i][0], &model->bpnt_world[i][1], &model->bpnt_world[i][2]);
    }
}

/* BWGT blend pass: for every vertex with a BWGT entry, overwrite its
 * (already rigidly-transformed) all_vertices[] position with a weighted
 * blend of another vertex's rigid POIN position (primary_idx, within the
 * same object) and 0-3 BPNT points' rigid positions (bpnt_idx). Ground
 * truth: FUN_8c0102d0, the real engine's actual BWGT consumer — see
 * aob_vertex_bone_t's comment. Must run after BOTH apply_skinning() (so
 * primary_idx's own position is already correct) and
 * transform_bpnt_points() (so bpnt_world[] is ready). */
void aob_apply_bwgt_blend(aob_model_t *model)
{
    for (int vi = 0; vi < model->total_vertices; vi++) {
        const aob_vertex_bone_t *vb = &model->vert_bones[vi];
        if (!vb->has_bwgt) continue;

        float x = 0, y = 0, z = 0;
        if (vb->primary_idx < (uint32_t)model->total_vertices) {
            const aob_vertex_t *pv = &model->all_vertices[vb->primary_idx];
            x += vb->primary_weight * pv->x;
            y += vb->primary_weight * pv->y;
            z += vb->primary_weight * pv->z;
        }
        for (int j = 0; j < vb->n_children; j++) {
            int bi = vb->bpnt_idx[j];
            if (bi < 0 || bi >= model->total_bpnt) continue;
            float w = vb->bpnt_weight[j];
            x += w * model->bpnt_world[bi][0];
            y += w * model->bpnt_world[bi][1];
            z += w * model->bpnt_world[bi][2];
        }
        model->all_vertices[vi].x = x;
        model->all_vertices[vi].y = y;
        model->all_vertices[vi].z = z;
    }
}

/* Parse one BWGT block's bytes (payload starts at `pos`, right after the
 * u16 count). If `vert_base` >= 0, actually writes into
 * model->vert_bones[vert_base + local_i], rebasing primary_idx by vert_base
 * and each child bpnt_idx by bpnt_base; pass vert_base < 0 to just measure
 * the block's length (returns the byte offset just past it) without writing
 * anything — used for the first, main parse pass, before the owning
 * object's vert_base/bpnt_base are final (see the BWGT tag handler and the
 * rebase pass in aob_load()).
 *
 * Ground truth (FUN_8c0bdd40 case 0x11 + the real BWGT consumer,
 * FUN_8c0102d0): BWGT is NOT a skeleton bone-weight table. The "primary"
 * entry blends toward another vertex's own rigidly-transformed POIN
 * position (within the SAME object); each "child" entry blends toward a
 * BPNT ("bone point") position. See aob_vertex_bone_t's comment for the
 * full derivation — both were confirmed by tracing the real per-object
 * scratch-buffer indexing scheme back to its source. */
static size_t parse_bwgt_block(aob_model_t *model, const uint8_t *data, size_t pos,
                               size_t file_len, int vert_base, int bpnt_base)
{
    uint16_t cnt = (pos + 2 <= file_len) ? r16(data, pos) : 0;
    size_t p = pos + 2;
    for (uint16_t i = 0; i < cnt && p + 8 <= file_len; i++) {
        uint16_t primary_idx = r16(data, p);   p += 2;
        float    weight      = rf (data, p);   p += 4;
        uint16_t child_cnt   = r16(data, p);   p += 2;

        /* (1234) The FIRST u16 is the TARGET, not a source: FUN_8c0bdd40
         * case 0x11 stores it as a pointer into the transform buffer, and
         * FUN_8c0102d0 writes w0*target + sum(w*bpnt) back INTO it.  Writing
         * to vert_base + i instead (the old reading) moved the wrong vertices
         * -- that was the "BWGT makes it worse" regression. */
        int vi = (vert_base >= 0) ? vert_base + primary_idx : -1;
        aob_vertex_bone_t *vb = (vi >= 0 && vi < AOB_MAX_VERTICES * 4)
                               ? &model->vert_bones[vi] : NULL;
        if (vb) {
            vb->has_bwgt = 1;
            vb->primary_idx    = (uint16_t)(vert_base + primary_idx);
            vb->primary_weight = weight;
            vb->n_children = 0;
        }

        for (uint16_t j = 0; j < child_cnt && p + 6 <= file_len; j++) {
            uint16_t child_idx    = r16(data, p);  p += 2;
            float    child_weight = rf (data, p);  p += 4;
            if (vb && vb->n_children < AOB_MAX_BONE_INFLUENCES - 1) {
                vb->bpnt_idx   [vb->n_children] = (uint16_t)(bpnt_base + child_idx);
                vb->bpnt_weight[vb->n_children] = child_weight;
                vb->n_children++;
            }
        }
    }
    return p;
}

/* ── Main tag-stream parser ─────────────────────────────────────────────── */
/*
 * Fills model->objects[] and the flat merged arrays.
 * `start` is the byte offset where the tag stream begins.
 */
static void parse_tagstream(aob_model_t *model,
                             const uint8_t *data, size_t file_len,
                             size_t start)
{
    size_t pos = start;

    /* State */
    aob_object_t  *cur_obj  = NULL;
    aob_surface_t *cur_surf = NULL;
    int surf_n_remaining    = 0;  /* surfaces left to create from last SURF tag */

    /* ── Scene-graph node stack (ported from src/aob_loader.c's AOBParseCtx) ──
     * Tracks the OBJS/CHLD scene hierarchy so 3DTM attaches its matrix to the
     * right node, independent of the TREE-skeleton stack below. */
    int node_stack[AOB_MAX_BONES];
    int node_depth = 0;
    int node_cur   = -1;

    /* ── TREE skeleton stack — TREE starts a bone hierarchy; CHLD's u16 is a
     * child COUNT (not a slot), bones are numbered sequentially in depth-
     * first order, and the stack tracks "how many children remain" at each
     * depth so a leaf bone cascades back up to whichever ancestor still has
     * children pending. */
    int skel_parent[AOB_MAX_BONES];
    int skel_rem[AOB_MAX_BONES];
    int skel_depth   = 0;
    int skel_pending = 0;
    int in_skel      = 0;
    int skel_base_ni = -1;
    int skel_slot    = 0;   /* (599) fortlaufende Slotnummer ab TREE */

    /* ── LINK table — u16 count + count×u32 bone-slot refs. Consumed one
     * entry per SURF tag (not per object): each surface created by a SURF
     * gets the next LINK value as its rigid bone slot. */
    uint32_t link_values[64];
    int      link_count = 0;
    int      link_index = 0;
    int      last_link_bone = -1;
    int      surf_pending_bone = -1; /* bone slot resolved at SURF, applied to SURS-created surfaces */


    /* Temporary POIN buffer */
    static float tmp_verts[AOB_MAX_VERTICES][3];

    /* ARGB tracking: which all_vertices[] slice the last POIN filled */
    int last_poin_base = 0;
    int last_poin_n    = 0;

    /* TEXA names for current IND\x04 block */
    char texa_names[AOB_MAX_TEXA_NAMES][AOB_NAME_LEN];
    int  texa_count = 0;

    while (pos + 4 <= file_len) {
        /* Fast-forward to next known tag if not aligned on one */
        if (!is_known_tag(data + pos)) {
            size_t next = next_tag(data, pos + 2, file_len);
            if (next >= file_len) break;
            pos = next;
        }

        const uint8_t *tag = data + pos;

        /* ── VERS ── */
        if (tag_eq(tag, "VERS")) {
            if (pos + 8 <= file_len)
                model->version = r32(data, pos + 4);
            pos += 8;

        /* ── RADI ── */
        } else if (tag_eq(tag, "RADI")) {
            if (pos + 8 <= file_len)
                model->bounding_radius = rf(data, pos + 4);
            pos += 8;

        /* ── NAME ── */
        } else if (tag_eq(tag, "NAME")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (pos + 6 + n > file_len) break;

            /* Start a new object */
            if (model->n_objects < AOB_MAX_OBJECTS) {
                cur_obj  = &model->objects[model->n_objects++];
                memset(cur_obj, 0, sizeof(*cur_obj));
                cur_surf = NULL;
                size_t copy = (n < AOB_NAME_LEN - 1) ? n : AOB_NAME_LEN - 1;
                memcpy(cur_obj->name, data + pos + 6, copy);
                cur_obj->name[copy] = '\0';
                /* Strip null terminator if present */
                for (size_t i = 0; i < copy; i++)
                    if (cur_obj->name[i] == '\0') { cur_obj->name[i] = '\0'; break; }

                /* Mirror the name onto the scene-graph node this object owns.
                 * `aob_node_t` has always had a `name` field and the exporter
                 * has always written it, but nothing ever filled it, so every
                 * node came out unnamed -- which made it impossible to ask
                 * "where is Wp_Mp5_P?" from a --export-split dump.  The
                 * association is not a guess: OBJS opens exactly one node and
                 * sets node_cur, the NAME that follows names that object, and
                 * the 3DTM that follows fills the same node's matrix.  Only
                 * fill it once, so a nested NAME cannot rename an outer node. */
                if (node_cur >= 0 && model->nodes[node_cur].name[0] == '\0')
                    memcpy(model->nodes[node_cur].name, cur_obj->name, AOB_NAME_LEN);
            }
            pos += 6 + n;

        /* ── ALPA ── */
        } else if (tag_eq(tag, "ALPA")) {
            if (cur_obj) cur_obj->alpha = (pos + 5 <= file_len) ? r8(data, pos+4) : 255;
            pos += 5;

        /* ── 3DTM ── (48 bytes = 12 floats) — attaches to the scene-graph node
         * tracked by node_cur (creating a root node first if none is open),
         * and additionally feeds the TREE-skeleton stack below when in_skel. */
        } else if (tag_eq(tag, "3DTM")) {
            int ni = node_cur;
            if (ni < 0) { ni = aob_node_push(model, node_cur); if (ni >= 0) node_cur = ni; }
            if (ni >= 0 && pos + 52 <= file_len) {
                aob_node_t *n = &model->nodes[ni];
                for (int i = 0; i < 12; i++)
                    n->local_matrix[i] = rf(data, pos + 4 + i * 4);
                n->has_matrix = 1;
                /* Also log flatly for the mode-5 brute-force path / old tooling. */
                if (model->n_bones < AOB_MAX_BONES) {
                    aob_bone_t b;
                    memcpy(b.m, n->local_matrix, sizeof(b.m));
                    b.slot = n->bone_slot;
                    model->bones[model->n_bones++] = b;
                }
            }
            pos += 52;
            if (in_skel && ni >= 0) {
                if (skel_pending > 0) {
                    if (skel_depth < AOB_MAX_BONES) {
                        skel_parent[skel_depth] = ni;
                        skel_rem[skel_depth]    = skel_pending;
                        skel_depth++;
                    }
                    skel_pending = 0;
                } else {
                    while (skel_depth > 0) {
                        skel_rem[skel_depth - 1]--;
                        if (skel_rem[skel_depth - 1] > 0) break;
                        skel_depth--;
                    }
                }
            }

        /* ── TREE ── (u16 child count) — starts a bone hierarchy. TREE itself
         * does not create a node; the ROOT is whatever node CHLD/3DTM create
         * next. Bones are numbered sequentially in depth-first order. */
        } else if (tag_eq(tag, "TREE")) {
            in_skel      = 1;
            skel_depth   = 0;
            skel_pending = 0;
            skel_base_ni = model->n_nodes;
            skel_slot    = 0;          /* (599) -- siehe unten */
            pos += 6;

        /* ── CHLD ── (u16 child count, NOT a slot number) */
        } else if (tag_eq(tag, "CHLD")) {
            uint16_t child_count = (pos + 6 <= file_len) ? r16(data, pos + 4) : 0;
            if (in_skel) {
                int parent_ni = (skel_depth > 0) ? skel_parent[skel_depth - 1]
                               : (skel_base_ni >= 0 && model->n_nodes > skel_base_ni)
                                 ? skel_base_ni : -1;
                int ni = aob_node_push(model, parent_ni);
                if (ni >= 0) {
                    /* (599) BERICHTIGT -- hier stand `bone_slot = ni` und
                     * `slot_to_node[ni] = ni`, also die Identitaet PER
                     * KONSTRUKTION. Die Slotnummer ist aber ein eigener,
                     * beim `TREE` beginnender Zaehler: steht auch nur ein
                     * Knoten VOR dem Skelett (ein `OBJ_`, ein Licht), sind
                     * Slot und Knotenindex verschoben.
                     *
                     * Derselbe Fehler war im Spiel-Lader und ist dort in
                     * todo.md (577) behoben; diese Fassung blieb stehen.
                     * Gemessen mit `aob_walk --slots`: von 10443 Modellen
                     * sind **10386 verschoben** -- und ausgerechnet
                     * JACKHALFACTION.AOB gehoert zu den 57, an denen die
                     * Identitaet gilt. Das Modell, an dem alles geprueft
                     * wurde, war das eine, an dem der Fehler nicht auffiel. */
                    model->nodes[ni].bone_slot = skel_slot;
                    if (skel_slot < AOB_MAX_BONE_SLOTS)
                        model->slot_to_node[skel_slot] = ni;
                    skel_slot++;
                    node_cur = ni;
                }
                skel_pending = (int)child_count;
            } else {
                /* Non-skel CHLD (inside OBJS etc): new sibling node. */
                if (node_depth > 0) node_cur = node_stack[--node_depth];
                else                node_cur = -1;
                if (node_depth < AOB_MAX_BONES) {
                    node_stack[node_depth++] = node_cur;
                    int ni = aob_node_push(model, node_cur);
                    if (ni >= 0) {
                        node_cur = ni;
                        model->nodes[ni].bone_slot = ni;
                        if (ni < AOB_MAX_BONE_SLOTS) model->slot_to_node[ni] = ni;
                    }
                }
            }
            pos += 6;

        /* ── LINK ── u16 count + count*u32 run-length-encoded bone table.
         * Ground truth from the real engine's skin-transform code
         * (FUN_8c0105ac): each u32 entry packs bone_slot (low 16 bits) and
         * run_length (high 16 bits) — "the next run_length consecutive
         * vertices use this bone", walked sequentially across the WHOLE
         * object's vertex range. This is NOT "one bone per SURF" (the old,
         * wrong assumption) — confirmed empirically against
         * JACKHALFACTION.AOB's HalfAction_Body, whose 20 LINK entries'
         * run_lengths sum to exactly its 491-vertex count while walking
         * sequentially through skeleton slots 1..21. LINK commonly precedes
         * its own object's POIN, so vert_base isn't known yet — store the
         * raw run table on cur_obj here and resolve it into per-vertex
         * vert_owner_bone[] in the post-parse pass once vert_base is final.
         * Also keep the legacy transient copy (link_values/last_link_bone)
         * for SURF's per-surface fallback bone, used only as a safety net
         * for vertices no LINK run covers. */
        } else if (tag_eq(tag, "LINK")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            link_count = ((int)n < 64) ? (int)n : 64;
            link_index = 0;
            for (int i = 0; i < link_count; i++)
                link_values[i] = r32(data, pos + 6 + (size_t)i * 4);
            if (n > 0) last_link_bone = (int)(link_values[0] & 0xFFFF);
            if (cur_obj) {
                int nr = ((int)n < 128) ? (int)n : 128;
                for (int i = 0; i < nr; i++)
                    cur_obj->link_runs[i] = r32(data, pos + 6 + (size_t)i * 4);
                cur_obj->n_link_runs = nr;
            }
            pos += 6 + (size_t)n * 4;

        /* ── PSLI / COLI / LGLI ── (uint16 count + count*uint16) */
        } else if (tag_eq(tag, "PSLI") || tag_eq(tag, "COLI") ||
                   tag_eq(tag, "LGLI")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + (size_t)n * 2;

        /* ── SURF ── count of surfaces; actual creation deferred to SURS.
         * Resolve this SURF's bone slot from the next unconsumed LINK entry
         * (or last_link_bone if the table's exhausted) — every surface it
         * creates below shares this one slot. */
        } else if (tag_eq(tag, "SURF")) {
            if (pos + 6 > file_len) break;
            surf_n_remaining = (int)r16(data, pos + 4);
            {
                int bone = last_link_bone;
                if (link_index < link_count) {
                    bone = (int)(link_values[link_index] & 0xFFFF);
                    link_index++;
                }
                surf_pending_bone = bone;
            }
            pos += 6;  /* no descriptor bytes to skip at top level */

        /* ── TEXT ── */
        } else if (tag_eq(tag, "TEXT")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (cur_surf) {
                size_t copy = (n < AOB_NAME_LEN - 1) ? n : AOB_NAME_LEN - 1;
                /* After ENVM/ENVS this names the reflection map, not the skin. */
                char *dst = cur_surf->env_mode ? cur_surf->env_texture
                                               : cur_surf->texture;
                memcpy(dst, data + pos + 6, copy);
                dst[copy] = '\0';
            }
            pos += 6 + n;

        /* ── TEXA ── a texture ANIMATION.
         *
         * Exact format, from the ROM's own reader FUN_8c0c098c (see
         * aob_parse_texa() in src/aob_loader.c for the full derivation):
         *
         *     u16 len; char name[len]                 -- the animation's name
         *     u16 frame_count
         *     frame_count x { u16 len; char texname[len] }
         *     u16 seq_len; u8 flag; seq_len x u16     -- the playlist
         *     u16                                     -- initial cursor, always 0
         *
         * The names collected here are still unused by the viewer; what
         * matters is landing on the right byte afterwards. The previous
         * version stopped on anything that looked like a tag and guessed at
         * "4-byte padding after the first entry" -- that padding was the frame
         * count. Measured against the real format, that class of guess ends
         * the block at the wrong offset on 242 of the 786 TEXA blocks in the
         * corpus, which silently shifts every tag after it. */
        } else if (tag_eq(tag, "TEXA")) {
            if (pos + 6 > file_len) break;
            size_t p2 = pos + 4;
            texa_count = 0;
            uint16_t nlen = r16(data, p2); p2 += 2;
            if (p2 + nlen > file_len) break;
            p2 += nlen;                              /* animation name */
            if (p2 + 2 > file_len) break;
            uint16_t nframes = r16(data, p2); p2 += 2;
            for (uint16_t f = 0; f < nframes; f++) {
                if (p2 + 2 > file_len) { p2 = file_len; break; }
                nlen = r16(data, p2); p2 += 2;
                if (p2 + nlen > file_len) { p2 = file_len; break; }
                if (texa_count < AOB_MAX_TEXA_NAMES) {
                    size_t copy = (nlen < AOB_NAME_LEN) ? nlen : AOB_NAME_LEN - 1;
                    memcpy(texa_names[texa_count], data + p2, copy);
                    texa_names[texa_count][copy] = '\0';
                    texa_count++;
                }
                p2 += nlen;
            }
            if (p2 + 3 <= file_len) {
                uint16_t seq_len = r16(data, p2); p2 += 2;
                p2 += 1;                             /* flag */
                p2 += (size_t)seq_len * 2;           /* the sequence */
                p2 += 2;                             /* initial cursor */
            }
            if (p2 > file_len) p2 = file_len;
            pos = p2;

        /* ── SLEN ── strip count (u16) + count×u8 strip lengths */
        } else if (tag_eq(tag, "SLEN")) {
            if (pos + 6 > file_len) break;
            uint16_t ns = r16(data, pos + 4);
            if (cur_surf) {
                int count = (ns < AOB_MAX_STRIPS) ? ns : AOB_MAX_STRIPS;
                for (int i = 0; i < count; i++)
                    cur_surf->strip_lens[i] = r8(data, pos + 6 + i);
                cur_surf->n_strips = count;
            }
            pos += 6 + (size_t)ns;

        /* ── SIND ── u16 point-count `n`, then n*3 u16 values: each strip
         * "point" (corner) is an independent triple (vertex_idx, uv_idx,
         * argb_idx) — NOT a flat vertex-index list. Confirmed against the
         * real game's SURF reader (decompiled FUN_8c0b935c): it reads count,
         * then count*3 u16s, and left-shifts each of the 3 by the byte-
         * stride of the table it indexes (POIN=16 → <<4, UVVE=8 → <<3,
         * ARGB=4 → <<2) to turn it into a ready-to-use byte offset. Reading
         * only `n` flat u16s (the old assumption) desynchronized every tag
         * after SIND in the file — that was the root cause of the "spiky
         * star" render corruption, not just wrong UVs. */
        } else if (tag_eq(tag, "SIND")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (cur_surf) {
                int count = (n < AOB_MAX_INDICES) ? n : AOB_MAX_INDICES;
                /* vertex_idx is LOCAL to the owning object's own POIN range
                 * (confirmed empirically: it can be as small as 0..3 for an
                 * object whose own POIN hasn't even been read yet at this
                 * point in the file — SIND commonly precedes POIN within an
                 * object's tag block). Stored raw here; rebased to a global
                 * all_vertices[] index in the post-parse pass below, once
                 * every object's vert_base is final. */
                for (int i = 0; i < count; i++) {
                    cur_surf->indices     [i] = r16(data, pos + 6 + (size_t)i * 6);
                    cur_surf->uv_indices  [i] = r16(data, pos + 6 + (size_t)i * 6 + 2);
                    cur_surf->argb_indices[i] = r16(data, pos + 6 + (size_t)i * 6 + 4);
                }
                cur_surf->n_indices = count;
            }
            pos += 6 + (size_t)n * 6;

        /* ── UVVE ── u16 count + count×(float u, float v)
         * Multiple UVVE tags per file (one or more per object) — each
         * table is appended into the model-wide uv_table[], but SIND's
         * uv_idx is LOCAL to the object's own UVVE data (see uv_base's
         * comment in aob_parser.h), so we also record where in uv_table[]
         * *this object's* own contribution starts, the first time it
         * contributes, for the post-parse rebase pass to use. */
        } else if (tag_eq(tag, "UVVE")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (cur_obj && cur_obj->uv_count == 0)
                cur_obj->uv_base = model->n_uv;
            int space = 4096 - model->n_uv;
            int count = ((int)n < space) ? (int)n : space;
            for (int i = 0; i < count; i++) {
                model->uv_table[model->n_uv + i][0] = rf(data, pos + 6 + (size_t)i * 8);
                model->uv_table[model->n_uv + i][1] = rf(data, pos + 6 + (size_t)i * 8 + 4);
            }
            model->n_uv += count;
            if (cur_obj) cur_obj->uv_count += count;
            pos += 6 + (size_t)n * 8;

        /* ── ARGB ── u16 count + count×u32 colours. Indexed by SIND's
         * argb_idx (same append-across-multiple-tags convention as UVVE),
         * but also written parallel-to-POIN into all_vertices[] for the
         * raw point-cloud / wireframe display modes, which have no notion
         * of a per-corner colour index. */
        } else if (tag_eq(tag, "ARGB")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            int poin_count = (int)n;
            if (poin_count > last_poin_n) poin_count = last_poin_n;
            for (int i = 0; i < poin_count; i++)
                model->all_vertices[last_poin_base + i].argb =
                    r32(data, pos + 6 + (size_t)i * 4);

            if (cur_obj && cur_obj->argb_count == 0)
                cur_obj->argb_base = model->n_argb;
            int space = 4096 - model->n_argb;
            int count = ((int)n < space) ? (int)n : space;
            for (int i = 0; i < count; i++)
                model->argb_table[model->n_argb + i] = r32(data, pos + 6 + (size_t)i * 4);
            model->n_argb += count;
            if (cur_obj) cur_obj->argb_count += count;
            pos += 6 + (size_t)n * 4;

        /* ── POIN ── append to global vertex buffer (indices are absolute).
         * Stores raw bind-pose coordinates only — no per-object transform
         * baked in here anymore. apply_skinning() (post-parse, once the full
         * node hierarchy + BWGT weights are known) resolves the real final
         * position per vertex, exactly like the real engine does per-corner
         * at render time. */
        } else if (tag_eq(tag, "POIN")) {
            size_t end_pos = pos;
            int n = parse_poin(data, pos + 4, file_len,
                               tmp_verts, AOB_MAX_VERTICES, &end_pos);
            int cap = AOB_MAX_VERTICES * 4 - model->total_vertices;
            int count = (n < cap) ? n : cap;
            last_poin_base = model->total_vertices;
            last_poin_n    = count;
            if (cur_obj) {
                if (cur_obj->vert_count == 0) cur_obj->vert_base = model->total_vertices;
                cur_obj->vert_count += count;
            }
            for (int i = 0; i < count; i++) {
                aob_vertex_t *v = &model->all_vertices[model->total_vertices++];
                v->x    = tmp_verts[i][0];
                v->y    = tmp_verts[i][1];
                v->z    = tmp_verts[i][2];
                v->u    = 0.0f;
                v->v    = 0.0f;
                v->argb = 0xFFFFFFFF;
            }
            pos = end_pos;

        /* ── BWGT ── per-vertex bone weights for local vertices 0..cnt-1 of
         * the CURRENT object's own vertex range (confirmed against the real
         * decompiled SubObject reader, FUN_8c0bdd40 case 0x11: the loop
         * index runs plain 0..cnt-1, added to nothing). That range may not
         * be final yet — SIND/BWGT commonly precede their own object's POIN
         * in the file — so this is only MEASURED here (to advance `pos`
         * correctly) and recorded into model->pending_bwgt_*[]; the actual
         * weights are written by the rebase pass below, once every object's
         * vert_base/vert_count is known. */
        } else if (tag_eq(tag, "BWGT")) {
            size_t block_start = pos + 4;
            if (cur_obj && model->n_pending_bwgt < 256) {
                model->pending_bwgt_obj[model->n_pending_bwgt] = (int)(cur_obj - model->objects);
                model->pending_bwgt_pos[model->n_pending_bwgt] = block_start;
                model->n_pending_bwgt++;
            }
            pos = parse_bwgt_block(model, data, block_start, file_len, -1, 0);

        /* ── IND\x04 ── skip tag; sub-tags (SURF/SURS/SIND/POIN) parsed inline */
        } else if (tag[0]=='I' && tag[1]=='N' && tag[2]=='D' && tag[3]==0x04) {
            pos += 4;

        /* ── SURS ── start of next surface in the sequence set up by SURF */
        } else if (tag_eq(tag, "SURS")) {
            if (surf_n_remaining > 0 && cur_obj &&
                cur_obj->n_surfaces < AOB_MAX_SURFACES) {
                cur_surf = &cur_obj->surfaces[cur_obj->n_surfaces++];
                memset(cur_surf, 0, sizeof(*cur_surf));
                cur_surf->alpha   = cur_obj->alpha;
                cur_surf->bone    = surf_pending_bone;
                cur_surf->visible = 1;
                surf_n_remaining--;
            }
            pos += 4;

        /* ── OBJS ── starts a new top-level scene-graph node (a rigid part
         * or sub-object), independent of the TREE-skeleton stack. */
        } else if (tag_eq(tag, "OBJS")) {
            in_skel  = 0;
            node_cur = -1;
            if (node_depth < AOB_MAX_BONES) {
                node_stack[node_depth++] = node_cur;
                int ni = aob_node_push(model, -1);
                if (ni >= 0) node_cur = ni;
            }
            pos += 4;

        /* ── 3DND / 2DND ── end of node scope */
        } else if (tag_eq(tag, "3DND") || tag_eq(tag, "2DND")) {
            if (node_depth > 0) node_cur = node_stack[--node_depth];
            else                node_cur = -1;
            pos += 4;

        /* ── FILT ── one-word header + a BILI/NONE mode tag, which the loop's
         * own dispatch skips on the next iteration (so peek, don't consume).
         * ── ADDI ── bare marker, sets additive blending on the surface.
         * Both mirror src/aob_loader.c; see aob_surface_t for the ROM
         * derivation. */
        } else if (tag_eq(tag, "FILT")) {
            if (cur_surf && pos + 8 <= file_len)
                cur_surf->filter_bilinear = tag_eq(data + pos + 4, "BILI") ? 1 : 0;
            pos += 4;

        } else if (tag_eq(tag, "ADDI")) {
            if (cur_surf) cur_surf->additive = 1;
            pos += 4;

        /* ── Section markers (no payload) ── */
        } else if (tag_eq(tag, "BONE") || tag_eq(tag, "SURE") ||
                   tag_eq(tag, "BILI") || tag_eq(tag, "NONE") ||
                   tag_eq(tag, "DYN_") || tag_eq(tag, "OBJ_") ||
                   tag_eq(tag, "4OBJ") ||
                   tag_eq(tag, "EOA_") || tag_eq(tag, "AOA_") ||
                   tag_eq(tag, "EEOF") ||
                   tag_eq(tag, "OBJE") || tag_eq(tag, "VALP") ||
                   tag_eq(tag, "C2NI") || tag_eq(tag, "N2CI") ||
                   tag_eq(tag, "PSYS") || tag_eq(tag, "PSYE")) {
            pos += 4;

        /* ── 2DOB / SHAD ── u16 flag + conditional u16 (ground truth:
         * FUN_8c0b885a for 2DOB — read u16, if nonzero read one more u16;
         * SHAD's case 0x03 in FUN_8c0bdd40 is byte-identical). Previously
         * treated as a bare zero-payload marker, which desynced the stream
         * whenever the flag was nonzero. */
        } else if (tag_eq(tag, "2DOB") || tag_eq(tag, "SHAD")) {
            uint16_t flag = (pos + 6 <= file_len) ? r16(data, pos + 4) : 0;
            pos += 6 + (flag != 0 ? 2 : 0);

        /* ── 2DPS ── fixed 12-byte payload (FUN_8c0bdd40 case 0x07). */
        } else if (tag_eq(tag, "2DPS")) {
            pos += 4 + 12;

        /* ── OBLI ── oblique/skew transform data; mode-header + count*comp
         * floats (see parse_obli()). Data unused, only the length matters. */
        } else if (tag_eq(tag, "OBLI")) {
            pos = parse_obli(data, pos + 4, file_len);

        /* ── NVER ── vertex normals. Ground truth: calls the SAME shared
         * vertex-block reader as POIN (FUN_8c0b8a06) — u16 count +
         * count*12 bytes, always. These used to be parsed and thrown away;
         * they are real per-vertex normals that the engine skins alongside
         * the positions (todo.md (57)), so they are kept now. */
        } else if (tag_eq(tag, "NVER")) {
            size_t end_pos = pos;
            int n = parse_poin(data, pos + 4, file_len,
                               tmp_verts, AOB_MAX_VERTICES, &end_pos);
            /* Written straight onto the vertices of the POIN block just read:
             * measured over a 400-file sample, 0 of 74 NVER blocks appear
             * before their own POIN, so no deferral is needed (unlike SIND
             * and BWGT, which genuinely do come early). */
            /* (1182) the table as the file has it, see aob_object_t.nver_base */
            if (cur_obj && cur_obj->nver_count == 0) cur_obj->nver_base = model->n_nver;
            for (int i = 0; i < n && model->n_nver < AOB_MAX_VERTICES * 4; i++) {
                model->nver_table[model->n_nver][0] = tmp_verts[i][0];
                model->nver_table[model->n_nver][1] = tmp_verts[i][1];
                model->nver_table[model->n_nver][2] = tmp_verts[i][2];
                model->n_nver++;
                if (cur_obj) cur_obj->nver_count++;
            }
            for (int i = 0; i < n && i < last_poin_n; i++) {
                int vi = last_poin_base + i;
                if (vi < 0 || vi >= AOB_MAX_VERTICES * 4) break;
                model->vert_normals[vi][0] = tmp_verts[i][0];
                model->vert_normals[vi][1] = tmp_verts[i][1];
                model->vert_normals[vi][2] = tmp_verts[i][2];
            }
            pos = end_pos;

        /* ── BPNT ── bone points: a small auxiliary vertex-like buffer BWGT
         * blends toward (see aob_vertex_bone_t). Same reader as POIN
         * (FUN_8c0b8a06), but unlike NVER we DO need this data — store it
         * into model->bpnt_bind[], tracking obj->bpnt_base/bpnt_count the
         * same way POIN tracks vert_base/vert_count. */
        } else if (tag_eq(tag, "BPNT")) {
            size_t end_pos = pos;
            int n = parse_poin(data, pos + 4, file_len, tmp_verts, AOB_MAX_VERTICES, &end_pos);
            int cap = AOB_MAX_BPNT - model->total_bpnt;
            int count = (n < cap) ? n : cap;
            if (cur_obj) {
                if (cur_obj->bpnt_count == 0) cur_obj->bpnt_base = model->total_bpnt;
                cur_obj->bpnt_count += count;
            }
            for (int i = 0; i < count; i++) {
                int gi = model->total_bpnt++;
                model->bpnt_bind[gi][0] = tmp_verts[i][0];
                model->bpnt_bind[gi][1] = tmp_verts[i][1];
                model->bpnt_bind[gi][2] = tmp_verts[i][2];
            }
            pos = end_pos;

        /* ── NLNK / NOLK ── u16 count + count*u32, unused (normal-index
         * tables, not needed for vertex positions). */
        } else if (tag_eq(tag, "NLNK") || tag_eq(tag, "NOLK")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + (size_t)n * 4;

        /* ── BLNK ── BPNT's own run-length bone table, byte-identical
         * format to LINK (see aob_object_t.blnk_runs and the LINK handler's
         * comment) — stored per-object at parse time, resolved into
         * bpnt_owner_bone[] in the post-parse pass once bpnt_base is final. */
        } else if (tag_eq(tag, "BLNK")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (cur_obj) {
                int nr = ((int)n < 128) ? (int)n : 128;
                for (int i = 0; i < nr; i++)
                    cur_obj->blnk_runs[i] = r32(data, pos + 6 + (size_t)i * 4);
                cur_obj->n_blnk_runs = nr;
            }
            pos += 6 + (size_t)n * 4;

        /* ── MIXS ── blend/morph-target mixing block: its own inner tag
         * loop (NUMT = reset/count, MELE/BMEL = per-vertex blend-target
         * tables, MIXE = terminator). Ground truth: decompiled
         * FUN_8c0bf1bc. Not used for rendering — only length matters. */
        } else if (tag_eq(tag, "MIXS")) {
            size_t p = pos + 4;
            for (;;) {
                if (p + 4 > file_len) break;
                const uint8_t *sub = data + p;
                if (tag_eq(sub, "MIXE")) { p += 4; break; }
                if (tag_eq(sub, "NUMT")) {
                    p += 4;
                    if (p + 2 > file_len) break;
                    p += 2; /* count, unused */
                } else if (tag_eq(sub, "MELE") || tag_eq(sub, "BMEL")) {
                    p += 4;
                    if (p + 2 > file_len) break;
                    uint16_t ntop = r16(data, p); p += 2;
                    for (uint16_t i = 0; i < ntop && p + 14 <= file_len; i++) {
                        p += 2 + 12; /* field0 + discarded scratch triple */
                        uint16_t subcount = r16(data, p); p += 2;
                        p += (size_t)subcount * 14;
                    }
                } else {
                    /* Unrecognized MIXS sub-tag: bail to the outer 2-byte
                     * fallback scan rather than looping forever. */
                    break;
                }
            }
            pos = p;

        /* ── Collision-hull sub-format (COLS/NODE/VERT/FACE/COLE/COLO) ──
         * A small standalone hull found on "All_Coll_*" attachment-point
         * objects: COLS(marker+2 bytes) → NODE(id, 2 bytes) → VERT(u16
         * count + count*12, same reader as POIN) → FACE(u16 count +
         * count*6, 3 u16 indices per triangle) → COLE(terminator). COLO is
         * a second bare terminator variant seen once. All hand-decoded
         * against JACKHALFACTION.AOB; not used for rendering. */
        } else if (tag_eq(tag, "COLS")) {
            pos += 4 + 2;
        } else if (tag_eq(tag, "NODE")) {
            pos += 4 + 2;
        } else if (tag_eq(tag, "VERT")) {
            size_t end_pos = pos;
            parse_poin(data, pos + 4, file_len, tmp_verts, AOB_MAX_VERTICES, &end_pos);
            pos = end_pos;
        } else if (tag_eq(tag, "FACE")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + (size_t)n * 6;
        } else if (tag_eq(tag, "COLE") || tag_eq(tag, "COLO")) {
            pos += 4;

        /* ── Particle-effect emitter sub-format (PSYS/PPAR/POBJ/PSYE) ──
         * PSYS/PSYE are bare start/end markers; PPAR is a fixed 188-byte
         * parameter struct (confirmed: the gap from every PPAR tag to its
         * following POBJ is a constant 192 bytes including the tag, across
         * all 15 occurrences in JACKHALFACTION.AOB); POBJ is a TEXT-style
         * u16-length name (the particle sprite/texture, e.g. "Ice_Smoke"). */
        } else if (tag_eq(tag, "PPAR")) {
            pos += 4 + 188;
        } else if (tag_eq(tag, "POBJ")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + n;

        /* ── ENVM / ENVS ── environment mapping, one payload byte (the
         * reflection strength). ENVS was missing here entirely. The tag opens
         * the surface's SECOND texture layer: the ROM's SURF reader
         * (FUN_8c0b935c cases 2/3) sets a flag that redirects every later
         * TEXT/TEXA in the same SURS from surface record slot 6 to slot 7,
         * and packs the second layer's own FILT/ADDI flags into the same u16
         * as `(second << 7) | first`. */
        } else if (tag_eq(tag, "ENVM") || tag_eq(tag, "ENVS")) {
            if (cur_surf) {
                cur_surf->env_mode = tag_eq(tag, "ENVS") ? 2 : 1;
                if (pos + 5 <= file_len) cur_surf->env_strength = data[pos + 4];
            }
            pos += 5;

        /* ── USRC / USRN ── credits-block name tags (u16 len + string),
         * only ever seen at EOF. Previously USRC was (wrongly) treated as
         * zero-payload. */
        } else if (tag_eq(tag, "USRC") || tag_eq(tag, "USRN")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + n;

        /* ── EOF_ ── end-of-file marker, zero payload (mirrors EOA_). */
        } else if (tag_eq(tag, "EOF_")) {
            pos += 4;

        } else {
            /* Unknown — advance 2 bytes and re-scan */
            pos += 2;
        }
    }

    /* ── Post-parse: rebase SIND vertex_idx and uv_idx, and finally apply
     * the deferred BWGT blocks, now that every object's vert_base/
     * vert_count and uv_base/uv_count are known. See the SIND, UVVE and
     * BWGT tag handlers above for why this can't be done inline (all
     * commonly appear before their own object's POIN/UVVE). */
    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        for (int si = 0; si < obj->n_surfaces; si++) {
            aob_surface_t *surf = &obj->surfaces[si];
            for (int k = 0; k < surf->n_indices; k++) {
                int vi = (int)surf->indices[k] + obj->vert_base;
                surf->indices[k] = (uint16_t)vi;
                if (vi >= 0 && vi < AOB_MAX_VERTICES * 4 && model->vert_owner_bone[vi] < 0)
                    model->vert_owner_bone[vi] = surf->bone;

                int ui = (int)surf->uv_indices[k] + obj->uv_base;
                surf->uv_indices[k] = (uint16_t)((ui >= 0 && ui < model->n_uv) ? ui : 0);

                /* (1182) argb_indices[] stays RAW (object-local): the same
                 * third member also names the normal of a lit object, so the
                 * ARGB base is added where the colour is read
                 * (aob_surf_argb_abs) instead of here. */
            }
        }
    }
    /* ── Post-parse: resolve LINK's run-length bone table into per-vertex
     * vert_owner_bone[], now that vert_base is final. This is authoritative
     * over the SURF-fallback assignment above (a real per-vertex source,
     * not "whichever surface happened to reference it first") — overwrite
     * unconditionally for every vertex a run actually covers. See the LINK
     * tag handler's comment for the ground-truth citation. */
    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        int cursor = 0;
        for (int i = 0; i < obj->n_link_runs && cursor < obj->vert_count; i++) {
            uint32_t raw = obj->link_runs[i];
            int slot = (int)(raw & 0xFFFF);
            int run_len = (int)((raw >> 16) & 0xFFFF);
            for (int j = 0; j < run_len && cursor < obj->vert_count; j++, cursor++) {
                int vi = obj->vert_base + cursor;
                if (vi >= 0 && vi < AOB_MAX_VERTICES * 4)
                    model->vert_owner_bone[vi] = slot;
            }
        }
    }
    /* ── Post-parse: resolve BLNK's run-length bone table into per-BPNT-point
     * bpnt_owner_bone[], byte-identical mechanism to LINK above but for the
     * BPNT buffer instead of POIN. */
    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        int cursor = 0;
        for (int i = 0; i < obj->n_blnk_runs && cursor < obj->bpnt_count; i++) {
            uint32_t raw = obj->blnk_runs[i];
            int slot = (int)(raw & 0xFFFF);
            int run_len = (int)((raw >> 16) & 0xFFFF);
            for (int j = 0; j < run_len && cursor < obj->bpnt_count; j++, cursor++) {
                int bi = obj->bpnt_base + cursor;
                if (bi >= 0 && bi < AOB_MAX_BPNT)
                    model->bpnt_owner_bone[bi] = slot;
            }
        }
    }
    for (int i = 0; i < model->n_pending_bwgt; i++) {
        int oi = model->pending_bwgt_obj[i];
        if (oi < 0 || oi >= model->n_objects) continue;
        aob_object_t *obj = &model->objects[oi];
        parse_bwgt_block(model, data, model->pending_bwgt_pos[i], file_len,
                         obj->vert_base, obj->bpnt_base);
    }

    /* Snapshot the untouched bind pose ONCE, before any rigid transform runs —
     * aob_apply_skinning() reads from this and writes into all_vertices[],
     * so this snapshot must happen exactly once, here, not inside a function
     * that gets called again per animated frame (see aob_apply_skinning's
     * doc comment for why re-snapshotting on every call was a real bug). */
    memcpy(model->bind_vertices, model->all_vertices, sizeof(model->bind_vertices));
    aob_apply_skinning(model);
    aob_transform_bpnt_points(model);
    /* (1315) CORRECTION of everything below: the "worse" render came from
     * reading the first u16 of a BWGT entry as a SOURCE and writing to
     * vert_base + i; it is the TARGET (todo (1234), fixed in
     * parse_bwgt_block).  Since then the blend is on by default
     * (AOB_APPLY_BWGT=0 = off): JACKHALFACTION at the bind pose 0 pixels
     * changed, in RUN.AOA t = 0.4 364 pixels at the joints, no bridging.
     * The old note, kept for the history:
     * NOT applied by default at the static bind pose — opt in with
     * AOB_APPLY_BWGT=1 to test. Empirically, applying this to the BIND POSE
     * makes JACKHALFACTION.AOB's body WORSE, not better: only 44/219 BWGT-
     * weighted vertices on HalfAction_Body reference their own rigid
     * position as the "primary" blend source — the other 175 reference a
     * DIFFERENT, often distant vertex (161/219 shift by >20 units), which
     * bridges unrelated parts of the mesh into long degenerate triangles.
     * The indexing mechanism itself matches the decompiled ground truth
     * exactly (verified byte-for-byte against FUN_8c0bdd40/FUN_8c0102d0),
     * so this isn't a parsing bug — it strongly suggests BWGT is a
     * pose-space corrective effect (muscle bulge / cloth-style secondary
     * motion) that's only meant to apply relative to an ANIMATED/bent
     * skeleton, cancelling out at the bind pose in the original tool, not
     * something safe to apply unconditionally to a static rest pose like
     * this viewer renders at load time. **Now that animation support
     * exists** (aob_anim.c's --pose/M-key pipeline), aob_apply_animation_frame()
     * re-applies this same AOB_APPLY_BWGT-gated blend every frame with the
     * CURRENT animated world matrices (see its doc comment) — testing that
     * theory properly, per todo.md's original note, is what motivated
     * exposing these three functions non-static in the first place. */
    /* (1315) on by default since the (1234) target fix; AOB_APPLY_BWGT=0 = off */
    { const char *e = getenv("AOB_APPLY_BWGT"); if (!(e && e[0] == '0')) aob_apply_bwgt_blend(model); }

    /* ── RETRACTED: the "+90° Z rotation if model-X is the dominant axis"
     * pass that used to live here.
     *
     * It claimed character bodies store height along model-X while rigid
     * props store it along model-Y, and guessed between the two by comparing
     * bounding-box spans. Both halves were wrong. No AOB stores height along
     * X: the skeleton is upright Y-up in every file, and the only reason it
     * ever *looked* X-dominant is that aob_mul_3x4()/aob_transform_point_rigid()
     * were transposing it (see aob_mul_3x4's comment). The heuristic was a
     * cosmetic patch over that, and a fragile one -- it fired on a bounding
     * box that includes JACKHALFACTION's bundled weapon submeshes (the
     * missile launcher's muzzle flash alone spans 134 units of X), so what it
     * really measured was "how much weaponry is bundled in this file".
     *
     * With the transform fixed, Jack comes out upright with his feet on y=0
     * and no correction is needed at all. `needs_z_rotation` stays in the
     * struct as a hard 0 so the exporter's manifest field and the two
     * remaining read sites keep their shape; nothing sets it any more. */
    model->needs_z_rotation = 0;
    {
        float xmin=1e9f, xmax=-1e9f, ymin=1e9f, ymax=-1e9f, zmin=1e9f, zmax=-1e9f;
        for (int i = 0; i < model->total_vertices; i++) {
            float x = model->all_vertices[i].x;
            float y = model->all_vertices[i].y;
            float z = model->all_vertices[i].z;
            if (x < xmin) xmin = x;
            if (x > xmax) xmax = x;
            if (y < ymin) ymin = y;
            if (y > ymax) ymax = y;
            if (z < zmin) zmin = z;
            if (z > zmax) zmax = z;
        }
        printf("  Model spans: X=%.1f Y=%.1f Z=%.1f (no rotation -- see aob_mul_3x4)\n",
               xmax - xmin, ymax - ymin, zmax - zmin);
    }
}

/* ── Detect header variant and find tag-stream start ────────────────────── */
static size_t find_tagstream_start(const uint8_t *data, size_t len)
{
    if (len < 4) return 0;

    /* DOWMAP01.PVR — 16-byte magic + 1452-byte offset table */
    if (len >= 16 &&
        memcmp(data, "DOWMAP01.PVR", 12) == 0) {
        return 0x05BC;  /* confirmed from JACK.AOB */
    }

    /* Standard DOWM — scan past entry table to first known tag */
    if (memcmp(data, "DOWM", 4) == 0) {
        /* Scan forward for first known AOB FourCC */
        for (size_t i = 8; i + 4 <= len; i += 2)
            if (is_known_tag(data + i)) return i;
        return 8;
    }

    /* No header — tag stream starts at byte 0 */
    return 0;
}

/* Sentinel used as GL_PRIMITIVE_RESTART index between surface strips. */
#define PRIM_RESTART_IDX 0xFFFFFFFFu

/* ── Build UV-expanded draw vertex buffer ────────────────────────────────── */
/*
 * Builds draw_verts[] and draw_indices[] with correct per-corner UV/colour.
 * SIND already gives each strip point its own (vertex_idx, uv_idx,
 * argb_idx) triple (see the SIND tag parser above), so this just walks
 * every strip and, for each point, looks up position from POIN, UV from
 * UVVE, and colour from ARGB — deduplicating identical (vertex,uv,argb)
 * triples into shared draw vertices. No seam-guessing needed: a vertex that
 * legitimately needs different UVs on different faces (a UV seam) simply
 * gets more than one draw vertex, exactly as the real format intends.
 * all_vertices[] is kept intact for labels and point overlay.
 */
static void build_draw_verts(aob_model_t *model)
{
    if (model->n_uv == 0) return;

    static int16_t kpoin[24576], kuv[24576], kargb[24576];
    int n_dv   = 0;
    int cap_dv = 24576;
    int cap_di = AOB_MAX_INDICES * 4;
    int nv     = model->total_vertices;

    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        for (int si = 0; si < obj->n_surfaces; si++) {
            aob_surface_t *surf = &obj->surfaces[si];
            if (surf->n_indices == 0) continue;

            surf->draw_idx_start = model->n_draw_indices;
            /* Dedup search is scoped to THIS surface's own draw vertices
             * (dv_surf_start..n_dv) — a raw vertex reused across surfaces
             * bound to different rigid bones must get separate, correctly
             * transformed draw vertices, not a merged/shared one. */
            int dv_surf_start = n_dv;

            int n_entries = surf->n_indices;
            int idx    = 0;
            int strips = (surf->n_strips > 0) ? surf->n_strips : 1;
            for (int s = 0; s < strips && idx < n_entries; s++) {
                int slen = (surf->n_strips > 0)
                           ? surf->strip_lens[s]
                           : n_entries;
                for (int i = 0; i < slen && idx < n_entries; i++, idx++) {
                    if (model->n_draw_indices + 1 >= cap_di) goto done;

                    int poin_idx = surf->indices[idx];
                    if (poin_idx >= nv) {
                        /* Shouldn't happen with correctly-parsed SIND triples;
                         * defensive strip cut if it ever does. */
                        model->draw_indices[model->n_draw_indices++] = PRIM_RESTART_IDX;
                        continue;
                    }

                    int uv_idx = surf->uv_indices[idx];
                    if (uv_idx >= model->n_uv) uv_idx = 0;
                    int argb_raw = surf->argb_indices[idx];
                    int argb_idx = aob_surf_argb_abs(model, obj, argb_raw);   /* (1182) */
                    uint32_t argb = (model->n_argb > 0 && argb_idx < model->n_argb)
                                    ? model->argb_table[argb_idx]
                                    : model->all_vertices[poin_idx].argb;

                    /* Find or create draw vertex for this (poin, uv, argb) triple,
                     * searching only within this surface's own range. */
                    int dv = -1;
                    for (int k = dv_surf_start; k < n_dv; k++) {
                        if (kpoin[k] == (int16_t)poin_idx &&
                            kuv[k]   == (int16_t)uv_idx   &&
                            kargb[k] == (int16_t)argb_idx) {
                            dv = k; break;
                        }
                    }
                    if (dv < 0) {
                        if (n_dv >= cap_dv) {
                            model->draw_indices[model->n_draw_indices++] = PRIM_RESTART_IDX;
                            continue;
                        }
                        dv = n_dv;
                        kpoin[dv] = (int16_t)poin_idx;
                        kuv  [dv] = (int16_t)uv_idx;
                        kargb[dv] = (int16_t)argb_idx;
                        /* A raw POIN vertex index is commonly reused by surfaces
                         * from DIFFERENT objects bound to different rigid bones
                         * (e.g. All_Shoe_Left/Right and All_CheapShadow reuse
                         * index ranges from HalfAction_Body's own POIN data).
                         * all_vertices[] only holds ONE resolved position per
                         * index (whichever bone vert_owner_bone[] last claimed
                         * for it) -- reading it directly here silently gives
                         * every OTHER surface that shares the index the wrong
                         * (body's) transform, which is what produced the
                         * "shattered"/starburst mesh on JACKHALFACTION's shoes
                         * and shadow decal. Recompute this surface's own
                         * correct position from the untouched bind pose
                         * instead, using surf->bone (this surface's own rigid
                         * bone) with vert_owner_bone[] only as a fallback for
                         * vertices no LINK run covers. BWGT-blended vertices
                         * have no single rigid bone (they blend a moving
                         * weighted average of other points) so reuse the
                         * already-resolved, already-rotated all_vertices[]
                         * result for those instead. */
                        float px, py, pz;
                        /* Resolved regardless of the BWGT branch below -- this
                         * is also what aob_apply_animation_frame() (aob_anim.c)
                         * uses to redo this same rigid transform every frame
                         * with updated bone world matrices, via
                         * draw_vert_src_poin[]/draw_vert_bone[]. BWGT's blend
                         * result isn't re-derivable per frame that way (it
                         * needs OTHER already-transformed points, not just its
                         * own bind pose), so animated re-skinning always falls
                         * back to this rigid bone for BWGT-blended vertices
                         * too -- matching the game's own renderer, which also
                         * never applies BWGT (see AGENTS.md's BWGT section). */
                        int rigid_bone = model->vert_owner_bone[poin_idx];
                        if (rigid_bone < 0) rigid_bone = surf->bone;
                        model->draw_vert_src_poin[dv] = poin_idx;
                        model->draw_vert_bone[dv]     = rigid_bone;

                        const aob_vertex_bone_t *vb = &model->vert_bones[poin_idx];
                        if (vb->has_bwgt) {
                            const aob_vertex_t *src = &model->all_vertices[poin_idx];
                            px = src->x; py = src->y; pz = src->z;
                        } else {
                            const aob_vertex_t *bp = &model->bind_vertices[poin_idx];
                            aob_transform_point_rigid(model, bp->x, bp->y, bp->z,
                                                  rigid_bone, &px, &py, &pz);
                            if (model->needs_z_rotation) {
                                float rx = px, ry = py;
                                px = -ry; py = rx;
                            }
                        }
                        model->draw_verts[dv].x    = px;
                        model->draw_verts[dv].y    = py;
                        model->draw_verts[dv].z    = pz;
                        model->draw_verts[dv].u    = model->uv_table[uv_idx][0];
                        model->draw_verts[dv].v    = model->uv_table[uv_idx][1];
                        model->draw_verts[dv].argb = argb;
                        /* The normal takes the SAME bone transform as the
                         * position -- ground truth is FUN_8c0c3fa4 calling the
                         * skin-transform routine FUN_8c0105ac twice, once per
                         * array (todo.md (57)). A normal is a direction, so
                         * only the rotation applies: transform it as a point
                         * and subtract the transformed origin. */
                        {
                            const float *nsrc = model->vert_normals[poin_idx];
                            /* (1182) a lit object's corner names its normal
                             * through the SIND third member, not its vertex */
                            if (obj->nver_count > 0 && argb_raw < obj->nver_count &&
                                obj->nver_base + argb_raw < model->n_nver &&
                                !getenv("HH_CORNER_NORMAL_OLD"))
                                nsrc = model->nver_table[obj->nver_base + argb_raw];
                            float ox, oy, oz, tx, ty, tz;
                            aob_transform_point_rigid(model, 0, 0, 0,
                                                      rigid_bone, &ox, &oy, &oz);
                            aob_transform_point_rigid(model, nsrc[0], nsrc[1], nsrc[2],
                                                      rigid_bone, &tx, &ty, &tz);
                            tx -= ox; ty -= oy; tz -= oz;
                            if (model->needs_z_rotation) {
                                float rx = tx, ry = ty;
                                tx = -ry; ty = rx;
                            }
                            model->draw_vert_normals[dv][0] = tx;
                            model->draw_vert_normals[dv][1] = ty;
                            model->draw_vert_normals[dv][2] = tz;
                        }
                        n_dv++;
                    }
                    model->draw_indices[model->n_draw_indices++] = (uint32_t)dv;
                }
                if (model->n_draw_indices + 1 < cap_di)
                    model->draw_indices[model->n_draw_indices++] = PRIM_RESTART_IDX;
            }
            surf->draw_idx_count = model->n_draw_indices - surf->draw_idx_start;
        }
    }
    done:
    model->n_draw_verts = n_dv;
    printf("  Draw verts:  %d (UV-expanded from %d POIN + %d UV via SIND triples)\n",
           n_dv, model->total_vertices, model->n_uv);
}

/* ── Build merged index array ────────────────────────────────────────────── */
/*
 * Vertices are already in model->all_vertices[] (filled by POIN in the tag
 * stream).  SIND indices are absolute into that buffer.  Indices that are
 * out-of-range (UV-seam duplicates with no stored POIN position) become
 * PRIM_RESTART to cut the strip cleanly rather than referencing zero memory.
 */
static void build_merged(aob_model_t *model)
{
    model->total_indices = 0;  /* total_vertices already set by POIN parsing */
    int cap = AOB_MAX_INDICES * 4;

    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        for (int si = 0; si < obj->n_surfaces; si++) {
            aob_surface_t *surf = &obj->surfaces[si];
            if (surf->n_indices <= 0) continue;

            if (surf->n_strips > 0) {
                /* Emit each strip with a restart index between them.
                 * Out-of-range indices (shouldn't occur with correctly-parsed
                 * SIND triples) become PRIM_RESTART to cut the strip cleanly. */
                int idx = 0;
                for (int s = 0; s < surf->n_strips && idx < surf->n_indices; s++) {
                    int slen = surf->strip_lens[s];
                    for (int i = 0; i < slen && idx < surf->n_indices; i++, idx++) {
                        if (model->total_indices + 1 >= cap) goto done;
                        uint32_t raw = (uint32_t)surf->indices[idx];
                        model->all_indices[model->total_indices++] =
                            (raw < (uint32_t)model->total_vertices)
                            ? raw
                            : PRIM_RESTART_IDX;
                    }
                    /* Restart after every strip */
                    if (model->total_indices + 1 >= cap) goto done;
                    model->all_indices[model->total_indices++] = PRIM_RESTART_IDX;
                }
            } else {
                /* No SLEN data: emit all indices then a surface separator */
                int ni = surf->n_indices;
                if (model->total_indices + ni + 1 >= cap)
                    ni = cap - model->total_indices - 1;
                for (int i = 0; i < ni; i++) {
                    uint32_t raw = (uint32_t)surf->indices[i];
                    model->all_indices[model->total_indices++] =
                        (raw < (uint32_t)model->total_vertices)
                        ? raw
                        : PRIM_RESTART_IDX;  /* out-of-range index; cut strip cleanly.
                                               * (Not a UV seam -- see build_draw_verts(),
                                               * the real path for any textured model.) */
                }
                model->all_indices[model->total_indices++] = PRIM_RESTART_IDX;
            }
        }
    }
    done:;
}

/* ── Compute bounding box ────────────────────────────────────────────────── */
static void compute_bbox(aob_model_t *model)
{
    if (model->total_vertices == 0) {
        memset(model->bbox_min, 0, 12);
        memset(model->bbox_max, 0, 12);
        return;
    }
    float *mn = model->bbox_min;
    float *mx = model->bbox_max;
    mn[0]=mn[1]=mn[2] =  1e30f;
    mx[0]=mx[1]=mx[2] = -1e30f;
    for (int i = 0; i < model->total_vertices; i++) {
        aob_vertex_t *v = &model->all_vertices[i];
        if (v->x < mn[0]) mn[0] = v->x;
        if (v->y < mn[1]) mn[1] = v->y;
        if (v->z < mn[2]) mn[2] = v->z;
        if (v->x > mx[0]) mx[0] = v->x;
        if (v->y > mx[1]) mx[1] = v->y;
        if (v->z > mx[2]) mx[2] = v->z;
    }
}

/* ── Proximity edges + triangles (mode 5 brute-force render) ────────────────
 * k=4 nearest neighbours per vertex → triangles from the kNN graph, then
 * disconnected islands (e.g. grenade lever/pin/base) are stitched together
 * with bridging triangles so the whole body renders as one connected solid. */
#define PROX_K 4
#define PROX_ADJ_MAX 16

static int prox_uf_find(int *parent, int x) {
    while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
    return x;
}
static void prox_uf_union(int *parent, int a, int b) {
    int ra = prox_uf_find(parent, a);
    int rb = prox_uf_find(parent, b);
    if (ra != rb) parent[ra] = rb;
}

static void prox_add_edge(aob_model_t *model, int a, int b);
static void prox_add_triangle(aob_model_t *model, int i, int j, int k,
                              float cx, float cy, float cz);

/* Vertex coordinate by axis index (0=x, 1=y, 2=z). */
static float prox_vertex_coord(const aob_model_t *model, int idx, int axis) {
    const aob_vertex_t *v = &model->all_vertices[idx];
    return (axis == 0) ? v->x : (axis == 1) ? v->y : v->z;
}

#define PROX_RING_MAX 64
#define PROX_RING_EPS 0.05f
#define PROX_MAX_RINGS 64

typedef struct { int idx[PROX_RING_MAX]; int n; } prox_ring_t;

/* qsort comparator state: sort a vertex-index array by one coordinate axis. */
static const aob_model_t *g_prox_sort_model;
static int                g_prox_sort_axis;
static int prox_cmp_axis(const void *pa, const void *pb) {
    int a = *(const int *)pa, b = *(const int *)pb;
    float va = prox_vertex_coord(g_prox_sort_model, a, g_prox_sort_axis);
    float vb = prox_vertex_coord(g_prox_sort_model, b, g_prox_sort_axis);
    return (va > vb) - (va < vb);
}

/* Cluster a given set of vertex indices into rings along `axis` (contiguous
 * runs of near-equal coordinate, size >= 3). Fills `rings` (capacity
 * PROX_MAX_RINGS) and returns the count. `idx`/`n` are sorted in place. */
static int prox_cluster_rings(aob_model_t *model, int *idx, int n, int axis,
                              prox_ring_t *rings)
{
    g_prox_sort_model = model;
    g_prox_sort_axis  = axis;
    qsort(idx, (size_t)n, sizeof(int), prox_cmp_axis);

    int n_rings = 0;
    for (int s = 0; s < n && n_rings < PROX_MAX_RINGS; ) {
        int e = s + 1;
        float v0 = prox_vertex_coord(model, idx[s], axis);
        while (e < n && prox_vertex_coord(model, idx[e], axis) - v0 < PROX_RING_EPS) e++;
        int rn = e - s;
        if (rn >= 3 && rn <= PROX_RING_MAX) {
            memcpy(rings[n_rings].idx, &idx[s], sizeof(int) * (size_t)rn);
            rings[n_rings].n = rn;
            n_rings++;
        }
        s = e;
    }
    return n_rings;
}

/* Try to stitch the smallest island to another component as ring-to-ring
 * (lathe cross-sections) instead of a single-point cone fan.
 *
 * 1. Cluster the *entire* smallest component into rings along each axis (not
 *    just the ring containing smallest_root — a component can have several
 *    rings, e.g. a multi-ring dome, and smallest_root is an arbitrary
 *    union-find root that may land on any one of them).
 * 2. Cluster every other component's vertices into rings the same way.
 * 3. Try every same-size (internal ring, external ring) pair across all
 *    three axes, and pick the one whose centroids are nearest overall — not
 *    the nearest single vertex, which would latch onto a spatially-closer
 *    but topologically unrelated part (e.g. the grenade's pin), and not just
 *    smallest_root's own ring, which can pick a needlessly distant pair
 *    (e.g. connecting the dome tip straight to the base, skipping over the
 *    dome's own rings in between).
 * 4. Connect the winning pair with an angle-sorted quad strip.
 *
 * Returns 1 if the ring stitch was performed, 0 if the caller should fall
 * back to cone-stitch. */
static int prox_try_ring_stitch(aob_model_t *model, int *parent, int nv,
                                int smallest_root, float cx, float cy, float cz)
{
    static int int_idx[AOB_MAX_VERTICES * 4];
    static int ext_idx[AOB_MAX_VERTICES * 4];
    int int_n = 0, ext_n = 0;
    for (int i = 0; i < nv; i++) {
        if (prox_uf_find(parent, i) == smallest_root) int_idx[int_n++] = i;
        else                                          ext_idx[ext_n++] = i;
    }
    if (int_n == 0 || ext_n == 0) return 0;

    int best_axis = -1, n = 0;
    int best_a[PROX_RING_MAX], best_b[PROX_RING_MAX];
    float best_d2 = 1e30f;

    static prox_ring_t int_rings[PROX_MAX_RINGS], ext_rings[PROX_MAX_RINGS];
    static int int_tmp[AOB_MAX_VERTICES * 4], ext_tmp[AOB_MAX_VERTICES * 4];

    for (int axis = 0; axis < 3; axis++) {
        memcpy(int_tmp, int_idx, sizeof(int) * (size_t)int_n);
        memcpy(ext_tmp, ext_idx, sizeof(int) * (size_t)ext_n);
        int n_int = prox_cluster_rings(model, int_tmp, int_n, axis, int_rings);
        int n_ext = prox_cluster_rings(model, ext_tmp, ext_n, axis, ext_rings);

        for (int ri = 0; ri < n_int; ri++) {
            for (int rj = 0; rj < n_ext; rj++) {
                if (int_rings[ri].n != ext_rings[rj].n) continue;
                int rn = int_rings[ri].n;
                float rcx=0,rcy=0,rcz=0, ecx=0,ecy=0,ecz=0;
                for (int k = 0; k < rn; k++) {
                    const aob_vertex_t *va = &model->all_vertices[int_rings[ri].idx[k]];
                    const aob_vertex_t *vb = &model->all_vertices[ext_rings[rj].idx[k]];
                    rcx += va->x; rcy += va->y; rcz += va->z;
                    ecx += vb->x; ecy += vb->y; ecz += vb->z;
                }
                rcx/=rn; rcy/=rn; rcz/=rn; ecx/=rn; ecy/=rn; ecz/=rn;
                float dx = ecx-rcx, dy = ecy-rcy, dz = ecz-rcz;
                float d2 = dx*dx + dy*dy + dz*dz;
                if (d2 < best_d2) {
                    best_d2   = d2;
                    best_axis = axis;
                    n         = rn;
                    memcpy(best_a, int_rings[ri].idx, sizeof(int) * (size_t)rn);
                    memcpy(best_b, ext_rings[rj].idx, sizeof(int) * (size_t)rn);
                }
            }
        }
    }

    if (best_axis < 0) return 0;  /* no matching-size ring pair found on any axis */

    int entry = best_a[0], attach = best_b[0];
    int p0 = (best_axis + 1) % 3, p1 = (best_axis + 2) % 3;  /* plane axes */

    /* Centroid of both rings combined, in the (p0,p1) plane. */
    float pc0 = 0, pc1 = 0;
    for (int k = 0; k < n; k++) {
        pc0 += prox_vertex_coord(model, best_a[k], p0) + prox_vertex_coord(model, best_b[k], p0);
        pc1 += prox_vertex_coord(model, best_a[k], p1) + prox_vertex_coord(model, best_b[k], p1);
    }
    pc0 /= (2 * n); pc1 /= (2 * n);

    float ang_a[PROX_RING_MAX], ang_b[PROX_RING_MAX];
    for (int k = 0; k < n; k++) {
        ang_a[k] = atan2f(prox_vertex_coord(model, best_a[k], p1) - pc1,
                          prox_vertex_coord(model, best_a[k], p0) - pc0);
        ang_b[k] = atan2f(prox_vertex_coord(model, best_b[k], p1) - pc1,
                          prox_vertex_coord(model, best_b[k], p0) - pc0);
    }

    /* Sort both rings ascending by angle (insertion sort, n is small). */
    for (int k = 1; k < n; k++) {
        float av = ang_a[k]; int ai = best_a[k];
        int m = k - 1;
        while (m >= 0 && ang_a[m] > av) { ang_a[m+1] = ang_a[m]; best_a[m+1] = best_a[m]; m--; }
        ang_a[m+1] = av; best_a[m+1] = ai;
    }
    for (int k = 1; k < n; k++) {
        float bv = ang_b[k]; int bi = best_b[k];
        int m = k - 1;
        while (m >= 0 && ang_b[m] > bv) { ang_b[m+1] = ang_b[m]; best_b[m+1] = best_b[m]; m--; }
        ang_b[m+1] = bv; best_b[m+1] = bi;
    }

    /* Quad strip: a[k]-a[k+1]-b[k+1]-b[k] around the ring. */
    for (int k = 0; k < n; k++) {
        int k1 = (k + 1) % n;
        int a0 = best_a[k],  a1 = best_a[k1];
        int b0 = best_b[k],  b1 = best_b[k1];
        prox_add_triangle(model, a0, a1, b1, cx, cy, cz);
        prox_add_triangle(model, a0, b1, b0, cx, cy, cz);
        prox_add_edge(model, a0, b0);
    }

    printf("  Ring-stitch: axis=%c island root=v%d (%d verts, coord=%.2f) <-> external v%d (%d verts, coord=%.2f), %d quads, d2=%.1f\n",
           "xyz"[best_axis], smallest_root, n, prox_vertex_coord(model, entry, best_axis),
           attach, n, prox_vertex_coord(model, attach, best_axis), n, best_d2);

    prox_uf_union(parent, entry, attach);
    return 1;
}

/* Add an undirected proximity edge (a,b), skipping duplicates. */
static void prox_add_edge(aob_model_t *model, int a, int b) {
    if (a == b) return;
    int lo = (a < b) ? a : b;
    int hi = (a < b) ? b : a;
    for (int e = 0; e < model->n_prox_edges; e++) {
        if (model->prox_edges[e][0] == lo && model->prox_edges[e][1] == hi) return;
    }
    if (model->n_prox_edges < AOB_MAX_PROX_EDGES) {
        model->prox_edges[model->n_prox_edges][0] = lo;
        model->prox_edges[model->n_prox_edges][1] = hi;
        model->n_prox_edges++;
    }
}

/* Add triangle (i,j,k) with winding fixed so its normal points away from
 * (cx,cy,cz) — the model centroid. */
static void prox_add_triangle(aob_model_t *model, int i, int j, int k,
                              float cx, float cy, float cz) {
    if (model->n_prox_tris >= AOB_MAX_PROX_TRIS) return;
    const aob_vertex_t *vi = &model->all_vertices[i];
    const aob_vertex_t *vj = &model->all_vertices[j];
    const aob_vertex_t *vk = &model->all_vertices[k];
    float ex = vj->x - vi->x, ey = vj->y - vi->y, ez = vj->z - vi->z;
    float fx = vk->x - vi->x, fy = vk->y - vi->y, fz = vk->z - vi->z;
    float nx = ey*fz - ez*fy;
    float ny = ez*fx - ex*fz;
    float nz = ex*fy - ey*fx;
    float dx = cx - vi->x, dy = cy - vi->y, dz = cz - vi->z;
    int idx = model->n_prox_tris;
    if (nx*dx + ny*dy + nz*dz > 0) {
        model->prox_tris[idx][0] = i;
        model->prox_tris[idx][1] = k;
        model->prox_tris[idx][2] = j;
    } else {
        model->prox_tris[idx][0] = i;
        model->prox_tris[idx][1] = j;
        model->prox_tris[idx][2] = k;
    }
    model->n_prox_tris++;
}

/* Sort a ring's vertex indices into angular order around (gp0,gp1) in the
 * plane perpendicular to `axis`. */
static void prox_sort_ring_by_angle(const aob_model_t *model, int *ring, int n,
                                    int axis, float gp0, float gp1)
{
    int p0 = (axis + 1) % 3, p1 = (axis + 2) % 3;
    float ang[PROX_RING_MAX];
    for (int k = 0; k < n; k++) {
        ang[k] = atan2f(prox_vertex_coord(model, ring[k], p1) - gp1,
                        prox_vertex_coord(model, ring[k], p0) - gp0);
    }
    for (int k = 1; k < n; k++) {
        float av = ang[k]; int ai = ring[k];
        int m = k - 1;
        while (m >= 0 && ang[m] > av) { ang[m+1] = ang[m]; ring[m+1] = ring[m]; m--; }
        ang[m+1] = av; ring[m+1] = ai;
    }
}

/* Detect stacked cross-section rings along the model's symmetry axis (same
 * clustering heuristic as prox_try_ring_stitch/compute_cylindrical_uvs, but
 * applied once over the whole vertex set) and connect adjacent equal-size
 * rings with angle-matched quad strips, capping the top and bottom ring with
 * a fan. This gives a deterministic, hand-verifiable topology for lathe-
 * shaped objects (single-bone items like the syringe/canister items) instead
 * of relying on kNN guesses for the entire body.
 *
 * Vertices covered by a successfully stitched ring pair are flagged in
 * `covered[]` and unioned together; the caller should skip them in the
 * generic kNN pass so the two reconstruction strategies don't fight each
 * other — kNN is then only responsible for whatever the ring pass left
 * uncovered (e.g. a grenade's pin/lever, which never forms a clean ring). */
static int build_ring_stack(aob_model_t *model, int *parent, int nv,
                            float cx, float cy, float cz, uint8_t *covered)
{
    memset(covered, 0, (size_t)nv);
    if (nv < 6) return 0;

    static int sorted_idx[AOB_MAX_VERTICES * 4];
    int best_axis = -1, best_clustered = -1;
    for (int axis = 0; axis < 3; axis++) {
        for (int i = 0; i < nv; i++) sorted_idx[i] = i;
        g_prox_sort_model = model;
        g_prox_sort_axis  = axis;
        qsort(sorted_idx, (size_t)nv, sizeof(int), prox_cmp_axis);
        int clustered = 0;
        for (int s = 0; s < nv; ) {
            int e = s + 1;
            float v0 = prox_vertex_coord(model, sorted_idx[s], axis);
            while (e < nv && prox_vertex_coord(model, sorted_idx[e], axis) - v0 < PROX_RING_EPS) e++;
            if (e - s >= 3) clustered += (e - s);
            s = e;
        }
        if (clustered > best_clustered) { best_clustered = clustered; best_axis = axis; }
    }
    /* Only commit to this pass for a *pure* ring stack — every vertex must
     * belong to a ring, and every ring must line up with its neighbour.
     * Mixed shapes (e.g. the grenade's body + pin + lever) have rings that
     * only partially line up; forcibly ring-stitching those produces wrong
     * topology (a pin-tip cluster mistaken for a body cap, etc.), so for
     * anything less than a clean 100% match this bails out with no side
     * effects and leaves the whole model to the generic kNN pass below. */
    if (best_axis < 0 || best_clustered < nv) return 0;

    int axis = best_axis;
    for (int i = 0; i < nv; i++) sorted_idx[i] = i;
    g_prox_sort_model = model;
    g_prox_sort_axis  = axis;
    qsort(sorted_idx, (size_t)nv, sizeof(int), prox_cmp_axis);

    static prox_ring_t rings[PROX_MAX_RINGS];
    int n_rings = 0;
    for (int s = 0; s < nv && n_rings < PROX_MAX_RINGS; ) {
        int e = s + 1;
        float v0 = prox_vertex_coord(model, sorted_idx[s], axis);
        while (e < nv && prox_vertex_coord(model, sorted_idx[e], axis) - v0 < PROX_RING_EPS) e++;
        int n = e - s;
        if (n >= 3 && n <= PROX_RING_MAX) {
            memcpy(rings[n_rings].idx, &sorted_idx[s], sizeof(int) * (size_t)n);
            rings[n_rings].n = n;
            n_rings++;
        }
        s = e;
    }
    if (n_rings < 2) return 0;
    for (int r = 0; r + 1 < n_rings; r++)
        if (rings[r].n != rings[r+1].n) return 0;  /* not a pure ring stack */

    /* Global centre in the (p0,p1) plane, used as the angle-sort reference
     * for every ring (a lathe's cross-sections all share one symmetry axis). */
    int p0 = (axis + 1) % 3, p1 = (axis + 2) % 3;
    float gp0 = 0, gp1 = 0;
    for (int i = 0; i < nv; i++) {
        gp0 += prox_vertex_coord(model, i, p0);
        gp1 += prox_vertex_coord(model, i, p1);
    }
    gp0 /= nv; gp1 /= nv;

    for (int r = 0; r < n_rings; r++)
        prox_sort_ring_by_angle(model, rings[r].idx, rings[r].n, axis, gp0, gp1);

    /* Close each ring into its own loop first, so within-ring connectivity
     * holds even if a neighbouring ring can't be size-matched. */
    for (int r = 0; r < n_rings; r++) {
        prox_ring_t *rr = &rings[r];
        for (int k = 0; k < rr->n; k++) {
            int k1 = (k + 1) % rr->n;
            prox_add_edge(model, rr->idx[k], rr->idx[k1]);
            prox_uf_union(parent, rr->idx[k], rr->idx[k1]);
        }
    }

    int n_pairs = 0;
    for (int r = 0; r + 1 < n_rings; r++) {
        prox_ring_t *ra = &rings[r], *rb = &rings[r+1];
        if (ra->n != rb->n) continue;  /* mismatched ring size: leave to kNN fallback */
        int n = ra->n;
        for (int k = 0; k < n; k++) {
            int k1 = (k + 1) % n;
            int a0 = ra->idx[k], a1 = ra->idx[k1];
            int b0 = rb->idx[k], b1 = rb->idx[k1];
            prox_add_triangle(model, a0, a1, b1, cx, cy, cz);
            prox_add_triangle(model, a0, b1, b0, cx, cy, cz);
            prox_uf_union(parent, a0, b0);
        }
        for (int k = 0; k < n; k++) { covered[ra->idx[k]] = 1; covered[rb->idx[k]] = 1; }
        n_pairs++;
    }

    /* Fan-cap the very top and bottom ring so the shape is a closed solid. */
    prox_ring_t *r0 = &rings[0];
    for (int k = 1; k + 1 < r0->n; k++)
        prox_add_triangle(model, r0->idx[0], r0->idx[k+1], r0->idx[k], cx, cy, cz);
    prox_ring_t *rN = &rings[n_rings-1];
    for (int k = 1; k + 1 < rN->n; k++)
        prox_add_triangle(model, rN->idx[0], rN->idx[k], rN->idx[k+1], cx, cy, cz);

    printf("  Ring-stack: axis=%c, %d rings, %d adjacent pairs connected\n",
           "xyz"[axis], n_rings, n_pairs);
    return n_pairs > 0;
}

static void build_proximity_edges(aob_model_t *model)
{
    int nv = model->total_vertices;
    if (nv < 3) return;
    int cap = AOB_MAX_VERTICES * 4;

    /* Compute centroid */
    float cx = 0, cy = 0, cz = 0;
    for (int i = 0; i < nv; i++) {
        cx += model->all_vertices[i].x;
        cy += model->all_vertices[i].y;
        cz += model->all_vertices[i].z;
    }
    cx /= nv; cy /= nv; cz /= nv;
    model->n_prox_tris = 0;

    static int parent[AOB_MAX_VERTICES * 4];
    int uf_n = (nv < cap) ? nv : cap;
    for (int i = 0; i < uf_n; i++) parent[i] = i;

    /* 0. Deterministic ring-stack pass for lathe-shaped bodies (stacked
     * cross-section rings) — see build_ring_stack() for why this runs
     * before, and independently of, the generic kNN reconstruction below. */
    static uint8_t covered[AOB_MAX_VERTICES * 4];
    build_ring_stack(model, parent, nv, cx, cy, cz, covered);

    /* 1. kNN edges: each vertex connects to its PROX_K nearest neighbours.
     * Vertices already covered by the ring-stack pass are skipped — they
     * have their own deterministic topology and don't need kNN guesses. */
    for (int i = 0; i < nv; i++) {
        if (covered[i]) continue;
        float xi = model->all_vertices[i].x;
        float yi = model->all_vertices[i].y;
        float zi = model->all_vertices[i].z;

        float best_d[PROX_K];
        int   best_j[PROX_K];
        for (int k = 0; k < PROX_K; k++) { best_d[k] = 1e30f; best_j[k] = -1; }

        for (int j = 0; j < nv; j++) {
            if (j == i) continue;
            float dx = model->all_vertices[j].x - xi;
            float dy = model->all_vertices[j].y - yi;
            float dz = model->all_vertices[j].z - zi;
            float d2 = dx*dx + dy*dy + dz*dz;
            if (d2 < best_d[PROX_K-1]) {
                best_d[PROX_K-1] = d2; best_j[PROX_K-1] = j;
                for (int k = PROX_K-1; k > 0 && best_d[k] < best_d[k-1]; k--) {
                    float td = best_d[k]; best_d[k] = best_d[k-1]; best_d[k-1] = td;
                    int   ti = best_j[k]; best_j[k] = best_j[k-1]; best_j[k-1] = ti;
                }
            }
        }
        for (int k = 0; k < PROX_K; k++) {
            if (best_j[k] >= 0) prox_add_edge(model, i, best_j[k]);
        }
    }

    /* 2. Merge disconnected components (grenade lever/pin/base are separate
     * kNN islands, and anything the ring-stack pass left uncovered) by
     * repeatedly picking the smallest remaining island and cone-triangulating
     * ALL of its internal edges to the nearest external vertex — this covers
     * the whole island with a solid fan of triangles instead of a single
     * thin stitch, so it reads as genuinely attached. */
    for (int e = 0; e < model->n_prox_edges; e++)
        prox_uf_union(parent, model->prox_edges[e][0], model->prox_edges[e][1]);

    for (;;) {
        /* Find component sizes and the smallest one */
        static int comp_size[AOB_MAX_VERTICES * 4];
        for (int i = 0; i < uf_n; i++) comp_size[i] = 0;
        for (int i = 0; i < nv; i++) comp_size[prox_uf_find(parent, i)]++;

        int n_components = 0, smallest_root = -1, smallest_size = 1 << 30;
        for (int i = 0; i < nv; i++) {
            if (prox_uf_find(parent, i) != i) continue;
            n_components++;
            if (comp_size[i] < smallest_size) { smallest_size = comp_size[i]; smallest_root = i; }
        }
        if (n_components <= 1) break;  /* fully connected */

        /* Prefer a ring-to-ring stitch (lathe cross-sections, e.g. stacked
         * rings on a syringe/grenade body) over a single-point cone fan. */
        if (prox_try_ring_stitch(model, parent, nv, smallest_root, cx, cy, cz))
            continue;

        /* Nearest cross-component vertex pair (entry in smallest, attach outside) */
        int entry = -1, attach = -1;
        float best_d2 = 1e30f;
        for (int i = 0; i < nv; i++) {
            if (prox_uf_find(parent, i) != smallest_root) continue;
            for (int j = 0; j < nv; j++) {
                if (prox_uf_find(parent, j) == smallest_root) continue;
                float dx = model->all_vertices[j].x - model->all_vertices[i].x;
                float dy = model->all_vertices[j].y - model->all_vertices[i].y;
                float dz = model->all_vertices[j].z - model->all_vertices[i].z;
                float d2 = dx*dx + dy*dy + dz*dz;
                if (d2 < best_d2) { best_d2 = d2; entry = i; attach = j; }
            }
        }
        if (entry < 0) break;  /* safety: shouldn't happen with >1 component */

        /* Cone: every internal edge of the small island becomes a triangle
         * with the external attach point. */
        int stitched = 0;
        for (int e = 0; e < model->n_prox_edges; e++) {
            int p = model->prox_edges[e][0];
            int q = model->prox_edges[e][1];
            if (prox_uf_find(parent, p) != smallest_root ||
                prox_uf_find(parent, q) != smallest_root) continue;
            prox_add_triangle(model, attach, p, q, cx, cy, cz);
            prox_add_edge(model, attach, p);
            prox_add_edge(model, attach, q);
            stitched++;
        }
        if (stitched == 0) {
            /* Isolated single vertex with no internal edges: just bridge it */
            prox_add_edge(model, attach, entry);
        }
        printf("  Cone-stitch: island root=v%d size=%d -> attach=v%d (%d triangles)\n",
               smallest_root, smallest_size, attach, stitched);
        prox_uf_union(parent, entry, attach);
    }

    /* 3. Triangles from the kNN graph: common-neighbour search over adjacency */
    static int adj[AOB_MAX_VERTICES * 4][PROX_ADJ_MAX];
    static int adj_n[AOB_MAX_VERTICES * 4];
    for (int i = 0; i < nv && i < cap; i++) adj_n[i] = 0;
    for (int e = 0; e < model->n_prox_edges; e++) {
        int a = model->prox_edges[e][0];
        int b = model->prox_edges[e][1];
        if (a < cap && adj_n[a] < PROX_ADJ_MAX) adj[a][adj_n[a]++] = b;
        if (b < cap && adj_n[b] < PROX_ADJ_MAX) adj[b][adj_n[b]++] = a;
    }

    for (int e = 0; e < model->n_prox_edges; e++) {
        int i = model->prox_edges[e][0];
        int j = model->prox_edges[e][1];
        if (covered[i] && covered[j]) continue;  /* already triangulated by the ring-stack pass */
        for (int ai = 0; ai < adj_n[i]; ai++) {
            int k = adj[i][ai];
            if (k <= j) continue;  /* enforce i<j<k, no duplicate triangles */
            int found = 0;
            for (int aj = 0; aj < adj_n[j]; aj++) {
                if (adj[j][aj] == k) { found = 1; break; }
            }
            if (!found) continue;
            if (covered[k]) continue;  /* keep the ring-stack triangulation authoritative */
            prox_add_triangle(model, i, j, k, cx, cy, cz);
        }
    }

    printf("  Proximity edges: %d (k=%d NN + bridges), triangles: %d\n",
           model->n_prox_edges, PROX_K, model->n_prox_tris);
}

/* Hand-authored per-ring UV placement for specific known ring-stack models —
 * see the long comment inside compute_cylindrical_uvs() for why this exists
 * instead of an automatic calibration. Bands are bottom-to-top; a band's k
 * index is its position in the angle-sorted ring (0..n-1). A band can carry
 * a "decal" sub-range of k — a display/label panel that only covers one
 * face of the ring instead of wrapping all the way around like the rest of
 * the band's material. */
typedef struct {
    float umin, umax, v;
    int   has_decal;
    int   decal_k_lo, decal_k_hi;   /* inclusive k range using the decal UV */
    float decal_umin, decal_umax, decal_v;
} hand_uv_band_t;
typedef struct {
    const char *name_substr;
    int n_bands;
    hand_uv_band_t band[PROX_MAX_RINGS];
} hand_uv_profile_t;

static const hand_uv_profile_t g_hand_uv_profiles[] = {
    { "ITEM_ADRENALINE_ANGIND", 7, {
        { .umin = 0.15f, .umax = 0.35f, .v = 0.48f },  /* band 0: bottom yellow trim ring */
        { .umin = 0.46f, .umax = 0.54f, .v = 0.65f },  /* band 1: black band */
        { .umin = 0.42f, .umax = 0.95f, .v = 0.30f,    /* band 2: silver shoulder (widest) */
          .has_decal = 1, .decal_k_lo = 5, .decal_k_hi = 6,
          .decal_umin = 0.02f, .decal_umax = 0.20f, .decal_v = 0.90f },
        { .umin = 0.42f, .umax = 0.95f, .v = 0.15f,    /* band 3: silver body */
          .has_decal = 1, .decal_k_lo = 5, .decal_k_hi = 6,
          .decal_umin = 0.02f, .decal_umax = 0.20f, .decal_v = 0.90f },
        { .umin = 0.46f, .umax = 0.54f, .v = 0.65f },  /* band 4: black collar */
        { .umin = 0.15f, .umax = 0.38f, .v = 0.30f },  /* band 5: yellow dome, lower */
        { .umin = 0.15f, .umax = 0.35f, .v = 0.08f },  /* band 6: yellow dome, tip */
    }},
};
#define N_HAND_UV_PROFILES (int)(sizeof(g_hand_uv_profiles) / sizeof(g_hand_uv_profiles[0]))

/* Assign synthetic cylindrical-projection UVs to every raw POIN vertex, for
 * use by the mode-5 brute-force proximity renderer only. The real per-face
 * UVs (uv_table / draw_verts) only make sense on the seam-expanded topology
 * built by build_draw_verts(); the mode-5 mesh uses a different triangle set
 * (kNN + ring-stitch) where a single vertex can be shared by faces that
 * would need different real UVs, so borrowing one real UV per vertex tore
 * the texture into diagonal streaks at those shared vertices.
 *
 * Instead: detect the model's symmetry axis (the one along which vertices
 * cluster into rings — same heuristic as prox_try_ring_stitch, but applied
 * once over the whole vertex set) and unwrap around it: u = angle around
 * the axis, v = position along the axis. This guarantees a seamless wrap
 * with no per-vertex UV conflicts, at the cost of not matching the artist's
 * original texture placement exactly. */
static void compute_cylindrical_uvs(aob_model_t *model)
{
    int nv = model->total_vertices;
    if (nv < 3) return;

    /* 1. Pick the axis with the most vertices clustered into rings (groups
     *    sharing a near-equal coordinate) — that's the symmetry/height axis. */
    static int sorted_idx[AOB_MAX_VERTICES * 4];
    int best_axis = 1, best_clustered = -1;
    for (int axis = 0; axis < 3; axis++) {
        for (int i = 0; i < nv; i++) sorted_idx[i] = i;
        g_prox_sort_model = model;
        g_prox_sort_axis  = axis;
        qsort(sorted_idx, (size_t)nv, sizeof(int), prox_cmp_axis);

        int clustered = 0;
        for (int s = 0; s < nv; ) {
            int e = s + 1;
            float v0 = prox_vertex_coord(model, sorted_idx[s], axis);
            while (e < nv &&
                   prox_vertex_coord(model, sorted_idx[e], axis) - v0 < PROX_RING_EPS)
                e++;
            if (e - s >= 3) clustered += (e - s);
            s = e;
        }
        if (clustered > best_clustered) { best_clustered = clustered; best_axis = axis; }
    }

    int axis = best_axis;
    int p0 = (axis + 1) % 3, p1 = (axis + 2) % 3;  /* plane axes */

    /* 2. Range along the axis (for V), and centre in the (p0,p1) plane (for
     *    the angle reference — a single axis line through the whole model,
     *    since a lathe's rings all share the same centre). */
    float amin = 1e30f, amax = -1e30f, gp0 = 0, gp1 = 0;
    for (int i = 0; i < nv; i++) {
        float a = prox_vertex_coord(model, i, axis);
        if (a < amin) amin = a;
        if (a > amax) amax = a;
        gp0 += prox_vertex_coord(model, i, p0);
        gp1 += prox_vertex_coord(model, i, p1);
    }
    gp0 /= nv; gp1 /= nv;
    float arange = (amax - amin > 1e-6f) ? (amax - amin) : 1.0f;

    /* 3. Build the ring bands along the chosen axis (same clustering as
     * step 1, but keeping the actual membership this time). */
    for (int i = 0; i < nv; i++) sorted_idx[i] = i;
    g_prox_sort_model = model;
    g_prox_sort_axis  = axis;
    qsort(sorted_idx, (size_t)nv, sizeof(int), prox_cmp_axis);

    static prox_ring_t cuv_rings[PROX_MAX_RINGS];
    int n_rings = 0;
    for (int s = 0; s < nv && n_rings < PROX_MAX_RINGS; ) {
        int e = s + 1;
        float v0 = prox_vertex_coord(model, sorted_idx[s], axis);
        while (e < nv && prox_vertex_coord(model, sorted_idx[e], axis) - v0 < PROX_RING_EPS) e++;
        int n = e - s;
        if (n <= PROX_RING_MAX) {
            memcpy(cuv_rings[n_rings].idx, &sorted_idx[s], sizeof(int) * (size_t)n);
            cuv_rings[n_rings].n = n;
            n_rings++;
        }
        s = e;
    }
    /* 4. Look up a hand-authored per-ring UV profile for this model, if one
     * exists (matched by filename substring + ring count). Automatic
     * calibration from "first-seen" real UVs (tried and discarded — see git
     * history) turned out unreliable: the real texture atlas is a patchwork
     * of disjoint regions (dome decal, body panel, display screen, ...), and
     * a shared raw vertex's first real UV in the tag stream is as likely to
     * land on an unrelated background/filler region as on the face that's
     * actually visible there. These profiles were instead reverse-engineered
     * by visually comparing the decoded texture atlas against real in-game
     * screenshots. Bands are bottom-to-top (band 0 = smallest axis coord).
     * Extend the table as more ring-stack models get hand-verified; models
     * without an entry fall back to the plain geometric wrap. */
    const hand_uv_profile_t *profile = NULL;
    for (int p = 0; p < N_HAND_UV_PROFILES; p++) {
        if (g_hand_uv_profiles[p].n_bands == n_rings &&
            strcasestr(model->filename, g_hand_uv_profiles[p].name_substr)) {
            profile = &g_hand_uv_profiles[p];
            break;
        }
    }

    /* 5. Assign u = position within the band's u-range by angular order
     * (hand profile) or the plain geometric angle (no profile); v = the
     * band's fixed v (hand profile) or the plain geometric axis position. */
    for (int r = 0; r < n_rings; r++)
        prox_sort_ring_by_angle(model, cuv_rings[r].idx, cuv_rings[r].n, axis, gp0, gp1);

    for (int r = 0; r < n_rings; r++) {
        prox_ring_t *rr = &cuv_rings[r];
        for (int k = 0; k < rr->n; k++) {
            int vi = rr->idx[k];
            float frac = (rr->n > 1) ? (float)k / (float)(rr->n - 1) : 0.5f;
            if (profile) {
                const hand_uv_band_t *b = &profile->band[r];
                if (b->has_decal && k >= b->decal_k_lo && k <= b->decal_k_hi) {
                    float dfrac = (b->decal_k_hi > b->decal_k_lo)
                        ? (float)(k - b->decal_k_lo) / (float)(b->decal_k_hi - b->decal_k_lo)
                        : 0.5f;
                    model->all_vertices[vi].u = b->decal_umin + dfrac * (b->decal_umax - b->decal_umin);
                    model->all_vertices[vi].v = b->decal_v;
                } else {
                    model->all_vertices[vi].u = b->umin + frac * (b->umax - b->umin);
                    model->all_vertices[vi].v = b->v;
                }
            } else {
                float c0 = prox_vertex_coord(model, vi, p0) - gp0;
                float c1 = prox_vertex_coord(model, vi, p1) - gp1;
                model->all_vertices[vi].u = (atan2f(c1, c0) + (float)M_PI) / (2.0f * (float)M_PI);
                model->all_vertices[vi].v = (prox_vertex_coord(model, vi, axis) - amin) / arange;
            }
        }
    }

    printf("  Cylindrical UV projection: axis=%c (%d/%d verts ring-clustered)%s\n",
           "xyz"[axis], best_clustered, nv,
           profile ? ", using hand-authored per-ring UV profile" : "");
}

/* ── Public: aob_load ────────────────────────────────────────────────────── */
int aob_load(aob_model_t *model, const char *path)
{
    memset(model, 0, sizeof(*model));
    strncpy(model->filename, path, sizeof(model->filename) - 1);
    for (int i = 0; i < AOB_MAX_BONE_SLOTS; i++) model->slot_to_node[i] = -1;
    for (int i = 0; i < AOB_MAX_VERTICES * 4; i++) model->vert_owner_bone[i] = -1;
    for (int i = 0; i < AOB_MAX_BPNT; i++) model->bpnt_owner_bone[i] = -1;

    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "aob_load: cannot open '%s'\n", path); return 0; }

    fseek(f, 0, SEEK_END);
    long file_len = ftell(f);
    rewind(f);

    if (file_len <= 0 || file_len > 32 * 1024 * 1024) {
        fprintf(stderr, "aob_load: unreasonable file size %ld\n", file_len);
        fclose(f); return 0;
    }

    uint8_t *data = (uint8_t *)malloc((size_t)file_len);
    if (!data) { fclose(f); return 0; }
    if (fread(data, 1, (size_t)file_len, f) != (size_t)file_len) {
        fprintf(stderr, "aob_load: read error\n");
        free(data); fclose(f); return 0;
    }
    fclose(f);

    size_t start = find_tagstream_start(data, (size_t)file_len);
    parse_tagstream(model, data, (size_t)file_len, start);
    free(data);

    build_draw_verts(model);
    build_merged(model);
    compute_bbox(model);
    /* build_proximity_edges/compute_cylindrical_uvs are O(n^2)-ish (kNN +
     * ring/cone stitching over every vertex) and exist purely to feed mode-5
     * brute-force debug rendering -- nothing else reads prox_edges/prox_tris
     * or the recomputed UVs. aob_export_split() (aob_export.c) doesn't touch
     * them either, so batch --export-split runs can skip this pass entirely
     * via AOB_SKIP_PROX=1 -- observed ~10x speedup on large multi-object
     * models during a full-corpus export. */
    if (!getenv("AOB_SKIP_PROX")) {
        build_proximity_edges(model);
        compute_cylindrical_uvs(model);
    }
    return 1;
}

void aob_free(aob_model_t *model)
{
    (void)model; /* fixed-size arrays — nothing to free */
}

int aob_set_surfaces_visible_by_prefix(aob_model_t *model, const char *prefix, int visible)
{
    size_t plen = strlen(prefix);
    int changed = 0;
    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        if (strncasecmp(obj->name, prefix, plen) != 0) continue;
        for (int si = 0; si < obj->n_surfaces; si++) {
            obj->surfaces[si].visible = visible;
            changed++;
        }
    }
    return changed;
}

/* Same, but the token may sit anywhere in the object name. Needed because the
 * marker this is used for is not always leading: Jack's models spell the
 * shadow object `All_CheapShadow`, with his own `All_` namespace prefix in
 * front of it, so a prefix test silently skipped four of the 22 models that
 * carry one. See main.c's CHEAPSHADOW block and todo.md (186). */
int aob_set_surfaces_visible_by_substr(aob_model_t *model, const char *token, int visible)
{
    int changed = 0;
    for (int oi = 0; oi < model->n_objects; oi++) {
        aob_object_t *obj = &model->objects[oi];
        if (strcasestr(obj->name, token) == NULL) continue;
        for (int si = 0; si < obj->n_surfaces; si++) {
            obj->surfaces[si].visible = visible;
            changed++;
        }
    }
    return changed;
}

void aob_print_info(const aob_model_t *model)
{
    printf("=== AOB: %s ===\n", model->filename);
    printf("  Version:         0x%08X\n", model->version);
    printf("  Bounding radius: %.3f\n",   model->bounding_radius);
    printf("  Bones:           %d\n",      model->n_bones);
    printf("  Objects:         %d\n",      model->n_objects);
    printf("  Total vertices:  %d\n",      model->total_vertices);
    printf("  Total indices:   %d\n",      model->total_indices);
    printf("  BBox min:        (%.2f, %.2f, %.2f)\n",
           model->bbox_min[0], model->bbox_min[1], model->bbox_min[2]);
    printf("  BBox max:        (%.2f, %.2f, %.2f)\n",
           model->bbox_max[0], model->bbox_max[1], model->bbox_max[2]);
    for (int oi = 0; oi < model->n_objects; oi++) {
        const aob_object_t *obj = &model->objects[oi];
        printf("  Object[%d]: '%s'  alpha=%d  surfaces=%d\n",
               oi, obj->name, obj->alpha, obj->n_surfaces);
        for (int si = 0; si < obj->n_surfaces; si++) {
            const aob_surface_t *s = &obj->surfaces[si];
            printf("    Surface[%d]: tex='%s'  verts=%d  idx=%d\n",
                   si, s->texture[0] ? s->texture : "(none)",
                   s->n_vertices, s->n_indices);
        }
    }
}
