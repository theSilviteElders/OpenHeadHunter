#include "aob_loader.h"
#include "vfs.h"
#include "video_mode.h"
#include "ama_loader.h"
#include "paths.h"
/* For AswLight + lgts_parse_block(): the LGTS block format is shared, so the
 * .ASW loader's parser is reused rather than duplicated. Included in the .c
 * only -- putting it in the header would close an include cycle. */
#include "asw_loader.h"
#include "ahf_manager.h"
#include "lighting.h"
#include "kamui2.h"
#include "camera.h"
#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

#define TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

static int buf_read(void *dst, int size, int count, const uint8_t *buf, int *offset, int total)
{
    int needed = size * count;
    if (*offset + needed > total) return 0;
    memcpy(dst, buf + *offset, needed);
    *offset += needed;
    return 1;
}

/* TEXA -- a texture ANIMATION, not the "texture-name atlas" this port used to
 * guess at. Ground truth: decompiled FUN_8c0c098c, the index-6 handler of the
 * SURF sub-tag reader FUN_8c0b935c (index 5 = TEXT is FUN_8c0c073c, which
 * reads a bare u16-length-prefixed name and writes the SAME surface slot --
 * TEXA is the animated alternative to TEXT, not a separate table).
 *
 * On-disk layout, read straight off that function:
 *
 *     u16 len; char name[len]            -- the animation's own name
 *     u16 frame_count
 *     frame_count x { u16 len; char texname[len] }
 *     u16 seq_len
 *     u8  flag
 *     seq_len x u16                      -- the playlist: seq[t] = frame index
 *     u16                                -- always 0 in all 786 real blocks
 *
 * The ROM's own "already loaded, skip it" path proves the trailer's shape: it
 * skips frame_count length-prefixed names, reads seq_len and the flag, then
 * skips (seq_len + 1) * 2 bytes -- the sequence plus one more u16.
 *
 * `flag` selects what the record becomes: 0 -> a timed animation (kind 8),
 * 1 -> kind 4, an index-selected set whose sequence maps an external index to
 * a frame rather than a time step. Real data shows both plainly:
 * `wateranim1` has 4 frames and a 30-entry sequence holding each frame for 5
 * ticks; `InvItems` has flag 1, 67 icon frames and a 117-entry sequence that
 * maps inventory item IDs to icons.
 *
 * Verified byte-exact on 786 of 786 TEXA blocks in 342 real .AOB/.ASW files:
 * every one lands on a valid 4-character tag, no sequence index is ever out of
 * range, and the trailing u16 is 0 every single time.
 *
 * Returns the offset just past the block, or -1 if it runs off the end.
 * `out` may be NULL to consume the block without storing it -- consuming it
 * exactly is the part that matters, because the old heuristic desynchronised
 * the tag stream on 242 of those 786 blocks. */
int aob_parse_texa(const uint8_t *data, int offset, int end, AOBTexAnim *out)
{
    uint16_t len = 0, frame_count = 0, seq_len = 0, tail = 0;
    uint8_t flag = 0;

    if (out) memset(out, 0, sizeof(*out));

    if (!buf_read(&len, 2, 1, data, &offset, end)) return -1;
    if (offset + len > end) return -1;
    if (out) {
        int copy = len < (int)sizeof(out->name) - 1 ? len : (int)sizeof(out->name) - 1;
        memcpy(out->name, data + offset, (size_t)copy);
        out->name[copy] = '\0';
    }
    offset += len;

    if (!buf_read(&frame_count, 2, 1, data, &offset, end)) return -1;
    for (int i = 0; i < frame_count; i++) {
        if (!buf_read(&len, 2, 1, data, &offset, end)) return -1;
        if (offset + len > end) return -1;
        if (out && i < AOB_MAX_TEXA_FRAMES) {
            int copy = len < 63 ? len : 63;
            memcpy(out->frames[i], data + offset, (size_t)copy);
            out->frames[i][copy] = '\0';
            out->frame_count = i + 1;
        }
        offset += len;
    }

    if (!buf_read(&seq_len, 2, 1, data, &offset, end)) return -1;
    if (!buf_read(&flag, 1, 1, data, &offset, end)) return -1;
    if (offset + (int)seq_len * 2 > end) return -1;
    if (out) {
        out->flag = flag;
        int keep = seq_len < AOB_MAX_TEXA_SEQ ? seq_len : AOB_MAX_TEXA_SEQ;
        memcpy(out->seq, data + offset, (size_t)keep * 2);
        out->seq_len = keep;
    }
    offset += (int)seq_len * 2;

    if (!buf_read(&tail, 2, 1, data, &offset, end)) return -1;
    return offset;
}

/* The texture a TEXA-animated surface shows right now. Frame indices that the
 * file never backs with a name fall through to the animation's frame 0. */
const char *aob_texa_current(const AOBTexAnim *a, int tick)
{
    if (!a || a->frame_count <= 0) return NULL;
    int fi = 0;
    if (a->seq_len > 0) {
        int s = tick % a->seq_len;
        if (s < 0) s += a->seq_len;
        fi = a->seq[s];
    }
    if (fi < 0 || fi >= a->frame_count) fi = 0;
    return a->frames[fi];
}

/* Ground truth (decompiled FUN_8c0b8a06, the shared vertex-block reader for
 * POIN/NVER/BPNT/ASW's VERT): always a plain u16 count + count*12 bytes (3
 * floats), unconditionally — there is no simple-vs-complex mode branching.
 * The old vc_byte/cc_byte "mode" detection below (and in the IND\x04 nested
 * parser) was a misport of OBLI's actual mode-header logic; it happened to
 * give the same answer only when the vertex count fit in one byte, then
 * silently corrupted every block with 256+ vertices by misreading unrelated
 * bytes as a bogus second mode word — confirmed by hand-decoding
 * JACKHALFACTION.AOB's 491-vertex body block in aob_viewer (see AGENTS.md's
 * "Vertex format (POIN)" section). Writes directly into `out[0..n)` and
 * returns the vertex count consumed; *end_offset is the byte just past the
 * block. */
static int parse_poin_verts(const uint8_t *data, int offset, int end,
                            AOBVertex *out, int max_verts, int *end_offset)
{
    if (offset + 2 > end) { *end_offset = offset; return 0; }
    uint16_t count;
    memcpy(&count, data + offset, 2);
    int p = offset + 2;
    if (count > max_verts) count = (uint16_t)max_verts;
    int n = 0;
    for (; n < count && p + 12 <= end; n++, p += 12) {
        memcpy(&out[n].x, data + p, 4);
        memcpy(&out[n].y, data + p + 4, 4);
        memcpy(&out[n].z, data + p + 8, 4);
    }
    *end_offset = p;
    return n;
}

/* Ground truth (decompiled FUN_8c0b935c, the real SURF/SIND reader): each
 * SIND "point" is an independent (vertex_idx, uv_idx, argb_idx) triple of
 * u16s (6 bytes), NOT a flat vertex-index list — the previous single-u16-
 * per-point parser here undercounted every SIND block by up to 4 bytes per
 * point, desyncing every tag that followed it in the file (the same "spiky
 * star" corruption already diagnosed and fixed in aob_viewer's parser; see
 * AGENTS.md). vertex_idx is also LOCAL to the owning object's own POIN
 * range and commonly appears before that POIN in the stream, so it's
 * written raw here and rebased in a post-parse pass — see
 * AOBModel.sind_block_* and the resolve loop in aob_load(). uv_idx is
 * written into uv_indices[] and argb_idx into argb_indices[] at the same
 * slot; all three are object-local and all three get the same deferred
 * rebase in aob_load()'s post-parse pass. Shared by both SIND call sites
 * (top-level and the
 * IND\x04 sub-tag parser) to avoid re-diverging, per this file's existing
 * "keep both in sync" convention for duplicated parse logic. */
static int parse_sind_points(const uint8_t *data, int offset, int end, AOBModel *model)
{
    uint16_t cnt = 0;
    if (!buf_read(&cnt, 2, 1, data, &offset, end)) return offset;
    int max = (end - offset) / 6;
    if (cnt > max) cnt = (uint16_t)max;
    if (cnt > AOB_MAX_INDICES - model->index_count)
        cnt = (uint16_t)(AOB_MAX_INDICES - model->index_count);

    int idx_start = model->index_count;
    int blk = model->n_sind_blocks;
    int have_block = (blk < AOB_MAX_SIND_BLOCKS);
    if (have_block) {
        model->sind_block_idx_start[blk] = model->index_count;
        model->sind_block_vert_base[blk] = model->vertex_count;
        /* uv_idx needs exactly the same deferred rebase as vertex_idx, and
         * for exactly the same reason: it is local to the owning object's
         * own UVVE block, and SIND precedes that UVVE just as it precedes
         * its own POIN. Snapshotting uv_count here gives that object's UV
         * base. Confirmed against aob_viewer's independently-derived
         * object-level `uv_base` on JACKHALFACTION.AOB: e.g. Wp_Mp5's two
         * SIND blocks both rebase to 1468..1724, exactly the 257-entry
         * UVVE range the viewer assigns that object. */
        model->sind_block_uv_base[blk] = model->uv_count;
        model->sind_block_argb_base[blk] = model->argb_count;
        model->sind_block_nver_base[blk] = model->nver_count;   /* (1182) */
    }

    int n = 0;
    for (; n < cnt && offset + 6 <= end; n++, offset += 6) {
        uint16_t vidx, uidx, cidx;
        memcpy(&vidx, data + offset, 2);
        memcpy(&uidx, data + offset + 2, 2);
        memcpy(&cidx, data + offset + 4, 2);
        model->indices[model->index_count++] = vidx;
        model->uv_indices[model->index_count - 1] = uidx;
        model->argb_indices[model->index_count - 1] = cidx;
        model->nrm_indices[model->index_count - 1] = cidx;   /* (1182) raw, rebased below */
    }
    /* SIND carries a real per-corner UV index, so the renderers must stop
     * falling back to "walk the UV table sequentially". This flag was
     * declared, read at all three draw sites, and never assigned by this
     * loader at any point -- only asw_loader.c ever set it -- so every AOB
     * model in the game rendered with sequential UVs regardless of what
     * SIND actually said. That is the user's "die Texture matched nicht
     * korrekt den Körper" (todo.md (41)). */
    if (n > 0) {
        model->has_explicit_uvs = 1;
        /* Same story for the third element -- see argb_table[]'s comment in
         * aob_loader.h. It used to be read and thrown away ("parsed for
         * alignment only, no consumer yet") while the draw sites substituted
         * a per-vertex colour the format does not actually have. */
        model->has_explicit_argb = 1;
    }
    if (have_block) {
        model->sind_block_count[blk] = n;
        model->n_sind_blocks++;
    }
    /* Claim this block for the next surface still waiting for one, and give
     * it the range these indices actually landed in -- not the shared
     * group-wide offset the SURF tag guessed. See sind_surf_cursor in
     * aob_loader.h for what the previous "always surface_count - 1" version
     * threw away. */
    if (model->surf_fill_cursor >= 0 && model->surf_fill_cursor < model->surface_count) {
        int si = model->surf_fill_cursor;
        model->surf_idx_start[si] = idx_start;
        model->surf_idx_count[si] = n;
    } else if (model->surface_count > 0) {
        /* SIND with no surface left to own it (a malformed or not-yet-seen
         * SURF group) -- keep the old behaviour rather than dropping it. */
        model->surf_idx_count[model->surface_count - 1] = n;
    }
    return offset;
}

/* Ground truth: decompiled FUN_8c0b8638 (OBLI's real mode-header logic —
 * the format the old POIN parser mistakenly borrowed). Header is a u16
 * mode that (mode==4) consumes one extra byte and is then treated as 3,
 * then for any mode in (0,4) consumes that many further single-byte
 * fields. After the header: u16 entry count, u16 comp (0-4 floats per
 * entry), then count entries of comp floats each.
 *
 * The data is NOT "oblique/skew transforms" — that was a guess this comment
 * used to state as fact. Each 16-byte record holds the three constants the
 * shading kernel needs (see AOBModel.obli_records, todo.md (79)). When `out`
 * is non-NULL they are stored; when it is NULL only the length matters. */
static int parse_obli_len(const uint8_t *data, int offset, int end, AOBModel *out)
{
    if (offset + 2 > end) return offset;
    uint16_t mode;
    memcpy(&mode, data + offset, 2);
    int p = offset + 2;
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
    if (p + 4 > end) return p;
    uint16_t count, comp;
    memcpy(&count, data + p, 2); p += 2;
    memcpy(&comp,  data + p, 2); p += 2;

    /* `comp` is the ROM's per-record field budget: it reads at most 4 floats
     * and stops early when the budget runs out, leaving the rest of the
     * 16-byte record at whatever the allocator left. It is 4 in all 2187
     * corpus blocks, but honour it rather than assume it -- fields the file
     * does not carry keep the neutral defaults below. */
    if (out) out->last_obli_base = out->n_obli;
    int nf = comp < 4 ? (int)comp : 4;
    for (int i = 0; i < (int)count; i++) {
        if (p + nf * 4 > end) break;
        if (out && out->n_obli < AOB_MAX_OBLI) {
            float *rec = out->obli_records[out->n_obli];
            rec[0] = 0.0f; rec[1] = 1.0f; rec[2] = 1.0f; rec[3] = 0.0f;
            for (int k = 0; k < nf; k++)
                memcpy(&rec[k], data + p + k * 4, 4);
            out->n_obli++;
        }
        p += nf * 4;
    }
    return p;
}

// Surface sub-tags that appear inside IND\x04 or after SURF as global tags
#define IS_SURF_SUBTAG(tag) (\
    (tag) == TAG('P','O','I','N') || \
    (tag) == TAG('S','I','N','D') || \
    (tag) == TAG('U','V','V','E') || \
    (tag) == TAG('T','E','X','T') || \
    (tag) == TAG('S','U','R','S') || \
    (tag) == TAG('S','L','E','N') || \
    (tag) == TAG('F','I','L','T') || \
    (tag) == TAG('B','I','L','I') || \
    (tag) == TAG('N','O','N','E') || \
    (tag) == TAG('C','O','L','A') || \
    (tag) == TAG('U','V','A','N') || \
    (tag) == TAG('S','U','R','E') || \
    (tag) == TAG('A','R','G','B') || \
    (tag) == TAG('E','E','O','F') || \
    (tag) == TAG('4','O','B','J') || \
    (tag) == TAG('T','E','X','A'))

/* PPAR's on-disk order, transcribed from docs/formats.md's recovered
 * file-index -> struct-offset sequence. 47 entries, 188 bytes.
 *
 * Negative entries mark the five values the DC stores as `(v != 0)` booleans;
 * the magnitude is still the struct offset. The three transposed pairs
 * (0x8c before 0x84/0x88, 0xb8 before 0xb0, 0xbc before 0xb4) are why this
 * table exists: reading PPAR in ascending offset order would swap those
 * fields and look perfectly plausible while doing it. */
static const int k_ppar_order[47] = {
    0x7c, 0x80, 0x8c, 0x84, 0x88, -0x3c, 0x90, 0x94, 0x98, 0x9c, 0xa0, 0xa4, 0xa8, 0xac,
    0xb8, 0xb0, 0xbc, 0xb4, 0xc0, -0x4c, 0xc4, 0xc8, 0xcc, 0xd0, 0xd4, 0xd8, 0xdc, 0xe0,
    0xe4, 0xe8, 0xec, 0xf0, 0xf4, 0xf8, 0xfc, 0x100, 0x104, 0x108, 0x10c,
    -0x110, -0x114, -0x118, 0x11c, 0x120, 0x124, 0x128, 0x40
};

static int find_surf_subtag(const uint8_t *data, int offset, int total)
{
    for (int i = offset; i < total - 4; i++) {
        uint32_t tag;
        memcpy(&tag, data + i, 4);
        if (IS_SURF_SUBTAG(tag))
            return i;
    }
    return -1;
}

#define IS_KNOWN_TOPLEVEL(tag) (\
    (tag) == TAG('D','Y','N','A') || \
    (tag) == TAG('O','B','J','_') || \
    (tag) == TAG('O','B','J','S') || \
    (tag) == TAG('C','H','L','D') || \
    (tag) == TAG('3','D','N','D') || \
    (tag) == TAG('2','D','N','D') || \
    (tag) == TAG('4','O','B','J') || \
    (tag) == TAG('E','O','A','_') || \
    (tag) == TAG('A','O','A','_') || \
    (tag) == TAG('S','U','R','S') || \
    (tag) == TAG('S','U','R','E') || \
    (tag) == TAG('A','D','D','I') || \
    (tag) == TAG('F','I','L','T') || \
    (tag) == TAG('B','I','L','I') || \
    (tag) == TAG('N','O','N','E') || \
    (tag) == TAG('C','O','L','A') || \
    (tag) == TAG('U','V','A','N') || \
    (tag) == TAG('U','S','R','C') || \
    (tag) == TAG('2','D','O','B') || \
    (tag) == TAG('V','E','R','S') || \
    (tag) == TAG('R','A','D','I') || \
    (tag) == TAG('P','S','L','I') || \
    (tag) == TAG('C','O','L','I') || \
    (tag) == TAG('L','G','L','I') || \
    (tag) == TAG('A','S','L','F') || \
    (tag) == TAG('L','G','T','S') || \
    (tag) == TAG('T','R','E','E') || \
    (tag) == TAG('3','D','T','M') || \
    (tag) == TAG('N','A','M','E') || \
    (tag) == TAG('A','L','P','A') || \
    (tag) == TAG('L','I','N','K') || \
    (tag) == TAG('S','U','R','F') || \
    (tag) == TAG('S','L','E','N') || \
    (tag) == TAG('S','I','N','D') || \
    (tag) == TAG('T','E','X','T') || \
    (tag) == TAG('U','V','V','E') || \
    (tag) == TAG('A','R','G','B') || \
    (tag) == TAG('P','O','I','N') || \
    (tag) == TAG('I','N','D', 0x04) || \
    (tag) == TAG('E','E','O','F') || \
    (tag) == TAG('D','A','T','A') || \
    (tag) == TAG('B','W','G','T') || \
    /* 27-entry SubObject dispatch additions (see AGENTS.md / aob_viewer's
     * aob_parser.c KNOWN_TAGS — without these, this loader falls back to
     * blind byte scanning (find_known_tag) the instant one appears, which
     * is exactly what broke JACKHALFACTION.AOB's tag stream in aob_viewer
     * before they were added there). */ \
    (tag) == TAG('O','B','L','I') || \
    (tag) == TAG('S','H','A','D') || \
    (tag) == TAG('2','D','P','S') || \
    (tag) == TAG('N','V','E','R') || \
    (tag) == TAG('N','L','N','K') || \
    (tag) == TAG('N','O','L','K') || \
    (tag) == TAG('B','P','N','T') || \
    (tag) == TAG('B','L','N','K') || \
    (tag) == TAG('M','I','X','S') || \
    (tag) == TAG('N','U','M','T') || \
    (tag) == TAG('M','E','L','E') || \
    (tag) == TAG('B','M','E','L') || \
    (tag) == TAG('M','I','X','E') || \
    (tag) == TAG('C','2','N','I') || \
    (tag) == TAG('N','2','C','I') || \
    (tag) == TAG('O','B','J','E') || \
    (tag) == TAG('V','A','L','P') || \
    /* Collision-hull sub-format (small helper hulls on attachment points) */ \
    (tag) == TAG('C','O','L','S') || \
    (tag) == TAG('N','O','D','E') || \
    (tag) == TAG('V','E','R','T') || \
    (tag) == TAG('F','A','C','E') || \
    (tag) == TAG('C','O','L','E') || \
    (tag) == TAG('C','O','L','O') || \
    /* Particle-effect emitter sub-format */ \
    (tag) == TAG('P','S','Y','S') || \
    (tag) == TAG('P','P','A','R') || \
    (tag) == TAG('P','O','B','J') || \
    (tag) == TAG('P','S','Y','E') || \
    (tag) == TAG('E','N','V','M') || \
    /* EOF / credits block */ \
    (tag) == TAG('U','S','R','N') || \
    (tag) == TAG('E','O','F','_'))

static int find_known_tag(const uint8_t *data, int offset, int total)
{
    for (int i = offset; i < total - 4; i++) {
        uint32_t tag;
        memcpy(&tag, data + i, 4);
        if (IS_KNOWN_TOPLEVEL(tag))
            return i;
    }
    return -1;
}

// Parse surface sub-tags from data[offset..end], updating model.
// Returns the offset after the last consumed sub-tag. `obj_node` is the
// OBJS/OBJ_-created node active at the call site (see surf_obj_node[]'s
// comment in aob_loader.h) -- stamped onto every surface this creates.
/* (1366) FUN_8c0b935c cases 2/3: an ADDI read BEFORE the ENVM/ENVS tag
 * moves to the reflection layer -- `if (flags & 0x10) { first = flags &
 * 0xffef; flags = 3 | 0x10; }`, then `flags = (second << 7) | first`.  The
 * skin under an additive reflection stays opaque.  The port left ADDI on
 * the skin: BIKEJACK's body, pipe and windshield went to the translucent
 * list (the road showed through the bike).  HH_ENV_ADDI_OLD=1 = alt. */
/* (1447) Is the sub-object of this strip LIT?  FUN_8c0c3fa4 picks the
 * intensity header 0x42E (with OFFSET) only for an object with a normal
 * array (+0x54 != 0, DAT_8c151c80 = 1); one without normals -- the bike's
 * "Breaklight/Headlight Halo" quads, ADDI glow cards with a black frame --
 * gets the packed header 0x10A, no offset.  Adding the object's offset
 * colour to those made a lit rectangle of the halo's black border (tunnel,
 * S14_AP_OUT).  Same rule as aob_corner_argb().  HH_OFFSET_UNLIT_OLD=1 =
 * offset on every strip again. */
int aob_strip_lit(const AOBModel *m, int idx)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_OFFSET_UNLIT_OLD"); old = (e && e[0] == '1'); }
    if (old) return 1;
    if (idx < 0 || idx >= m->index_count || idx >= AOB_MAX_INDICES) return 1;
    if (m->nrm_indices[idx]) return 1;
    int vi = m->indices[idx];
    if (vi < 0 || vi >= AOB_MAX_VERTICES) return 1;
    return m->vert_normals[vi][0] != 0.0f || m->vert_normals[vi][1] != 0.0f || m->vert_normals[vi][2] != 0.0f;
}

int aob_surf_nofog(const AOBModel *model, int si)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ADDI_NFOG_OLD"); old = (e && e[0] == '1'); }
    if (!model || si < 0 || si >= AOB_MAX_SURFACES) return 0;
    return model->surf_nofog[si] || (!old && model->surf_additive[si]);
}

static void env_take_addi(AOBModel *model, int si)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ENV_ADDI_OLD"); old = (e && e[0] == '1'); }
    if (old || si < 0 || si >= AOB_MAX_SURFACES) return;
    if (model->surf_additive[si]) { model->surf_additive[si] = 0; model->surf_env_additive[si] = 1; }
}

static int parse_surf_subtags(const uint8_t *data, int offset, int end, AOBModel *model, int obj_node)
{
    while (offset + 4 <= end) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        if (tag == TAG('S','U','R','S')) {
            /* Opens the next surface of the group the last SURF declared --
             * everything up to the following SURS (TEXT, SLEN, SIND) belongs
             * to it. See surf_fill_cursor in aob_loader.h. */
            if (model->surf_fill_next < model->surface_count)
                model->surf_fill_cursor = model->surf_fill_next++;
            continue;
        }

        if (tag == TAG('F','I','L','T')) {
            /* FILT is a header followed by a mode tag -- "BILI" or "NONE"
             * (ground truth FUN_8c0b8e80, which strcmp's exactly those two).
             * Peek at it without consuming: the loop's own tag dispatch
             * skips it on the next iteration. */
            if (offset + 4 <= end) {
                uint32_t mode; memcpy(&mode, data + offset, 4);
                int si = (model->surf_fill_cursor >= 0 &&
                          model->surf_fill_cursor < model->surface_count)
                         ? model->surf_fill_cursor : model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES)
                    model->surf_filter[si] = (mode == TAG('B','I','L','I')) ? 1 : 0;
            }
            continue;
        }

        if (tag == TAG('A','D','D','I')) {
            /* Bare marker, no payload -- see surf_additive[] in aob_loader.h.
             * Targets the same surface FILT does, via surf_fill_cursor. */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                /* Same layer split as FILT: after ENVM/ENVS this belongs to
                 * the reflection layer. */
                if (model->surf_env_mode[si]) model->surf_env_additive[si] = 1;
                else                          model->surf_additive[si] = 1;
            }
            continue;
        }

        if (tag == TAG('N','F','O','G')) {   /* (1220) bare marker: no fog on this surface */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) model->surf_nofog[si] = 1;
            continue;
        }

        if (tag == TAG('E','N','V','M') || tag == TAG('E','N','V','S')) {
            /* One payload byte: the reflection strength. Everything after
             * this tag in the same SURS belongs to the surface's SECOND
             * texture layer -- see surf_env_mode[] in aob_loader.h. */
            uint8_t strength = 0;
            if (!buf_read(&strength, 1, 1, data, &offset, end)) break;
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                model->surf_env_mode[si] = (tag == TAG('E','N','V','S')) ? 2 : 1;
                model->surf_env_strength[si] = strength;
                env_take_addi(model, si);   /* (1366) */
            }
            model->env_mode = (tag == TAG('E','N','V','S')) ? 2 : 1;
            if (strength > model->env_strength_max)
                model->env_strength_max = strength;
            continue;
        }

        if (tag == TAG('S','U','R','E') || tag == TAG('B','I','L','I') ||
            tag == TAG('N','O','N','E')) {
            continue;
        }

        if (tag == TAG('4','O','B','J')) {
            continue;
        }

        if (tag == TAG('S','U','R','F')) {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            offset += cnt * 12;
            model->surf_fill_next = model->surface_count;
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                int si = model->surface_count;
                model->surf_vert_start[si] = model->vertex_count;
                model->surf_idx_start[si] = model->index_count;
                model->surf_bone[si] = model->last_link_bone;
                model->surf_obj_node[si] = obj_node;
                /* No TEXA hand-out here any more: TEXA names the surface that
                 * is open when it is read, exactly like TEXT. Dealing the old
                 * "atlas" out to a SURF group in order was a consequence of
                 * that misreading, not of anything in the file. */
                model->surface_count++;
            }
            continue;
        }

        if (tag == TAG('T','E','X','T')) {
            uint16_t len = 0;
            if (!buf_read(&len, 2, 1, data, &offset, end)) break;
            /* The surface SURS opened, not the last one the group created --
             * TEXT is per-surface. See surf_fill_cursor in aob_loader.h. */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int copy = len;
                if (copy > 63) copy = 63;
                if (offset + copy <= end) {
                    /* After ENVM/ENVS this is the reflection layer, not the
                     * skin -- the ROM writes surface record slot 7 instead of
                     * slot 6. Without the split the reflection map overwrites
                     * the base texture. */
                    char *dst = model->surf_env_mode[si] ? model->surf_env_texture[si]
                                                         : model->surf_texture[si];
                    memcpy(dst, data + offset, copy);
                    dst[copy] = '\0';
                }
            }
            offset += len;
            continue;
        }

        if (tag == TAG('S','L','E','N')) {
            uint16_t strip_count = 0;
            if (!buf_read(&strip_count, 2, 1, data, &offset, end)) break;
            int slen_start = offset;
            /* The OPEN surface, not the last one created. SURF declares a
             * whole group at once (`cnt` surfaces in one go), so
             * `surface_count - 1` is the LAST of the group and every SLEN in
             * that group overwrote it -- leaving all the others at 0 strips,
             * which the draw path then renders as one giant strip spanning
             * the surface's entire index range. That is what made BIKEJACK a
             * see-through tangle. FILT/BILI/TEXT already target
             * surf_fill_cursor; SLEN was never converted with them.
             * todo.md (105). */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int cnt = (strip_count < AOB_MAX_STRIPS) ? (int)strip_count : AOB_MAX_STRIPS;
                model->surf_strip_count[si] = cnt;
                for (int i = 0; i < cnt && offset < end; i++)
                    model->surf_strip_lens[si][i] = data[offset++];
            }
            offset = slen_start + (int)strip_count;
            if (offset > end) offset = end;
            continue;
        }

        if (tag == TAG('S','I','N','D')) {
            int nb0 = model->n_sind_blocks;
            offset = parse_sind_points(data, offset, end, model);
            if (model->n_sind_blocks > nb0)   /* (1224) owning object, as in the main path */
                model->sind_block_node[model->n_sind_blocks - 1] =
                    (obj_node >= 0 && obj_node < AOB_MAX_BONES) ? obj_node + 1 : 0;
            continue;
        }

        if (tag == TAG('U','V','V','E')) {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
            { int si = model->surface_count - 1;
              if (si >= 0 && si < AOB_MAX_SURFACES)
                  model->surf_uv_start[si] = model->uv_count; }
            model->last_uvve_start = model->uv_count;   /* (865) for UVAN */
            for (int i = 0; i < cnt && offset + 8 <= end; i++) {
                float u, v;
                memcpy(&u, data + offset, 4); offset += 4;
                memcpy(&v, data + offset, 4); offset += 4;
                model->uvs[model->uv_count].u = u;
                model->uvs[model->uv_count].v = v;
                model->uv_count++;
            }
            continue;
        }

        if (tag == TAG('A','R','G','B')) {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, end);
            /* Structured exactly like the UVVE handler above, and for the
             * same reason: the colour table must be filled UNCONDITIONALLY,
             * because SIND's argb_idx indexes it by position in the file.
             * The earlier shape here bailed out to `offset += cnt*4` when no
             * surface was open yet, silently dropping whole ARGB blocks and
             * leaving every later index short by that many entries. */
            int si = model->surface_count - 1;
            int vbase = (si >= 0 && si < AOB_MAX_SURFACES)
                        ? model->surf_vert_start[si] : -1;
            {   /* (1224) owning object's own range */
                int nd = (obj_node >= 0 && obj_node < AOB_MAX_BONES) ? obj_node + 1 : 0;
                if (model->node_argb_count[nd] == 0) model->node_argb_base[nd] = model->argb_count;
                int add = cnt; if (model->argb_count + add > AOB_MAX_ARGB) add = AOB_MAX_ARGB - model->argb_count;
                if (add > 0) model->node_argb_count[nd] += add;
            }
            for (int i = 0; i < cnt && offset + 4 <= end; i++) {
                uint32_t col; memcpy(&col, data + offset, 4); offset += 4;
                if (i == 0 && si >= 0 && si < AOB_MAX_SURFACES)
                    model->surf_argb[si] = col;
                if (model->argb_count < AOB_MAX_ARGB)
                    model->argb_table[model->argb_count++] = col;
                /* Legacy per-vertex mapping, kept only as the fallback for
                 * geometry with no SIND ARGB stream. */
                if (vbase >= 0) {
                    int vi = vbase + i;
                    if (vi >= 0 && vi < AOB_MAX_VERTICES)
                        model->vert_argb[vi] = col;
                }
            }
            continue;
        }

        if (tag == TAG('P','O','I','N')) {
            int end_off;
            int max_verts = AOB_MAX_VERTICES - model->vertex_count;
            int n = parse_poin_verts(data, offset, end,
                                     &model->vertices[model->vertex_count], max_verts, &end_off);
            model->vertex_count += n;
            offset = end_off;
            // Advance to next known sub-tag
            if (offset < end) {
                int next = find_surf_subtag(data, offset, end);
                if (next > 0) offset = next;
            }
            continue;
        }

        if (tag == TAG('E','E','O','F'))
            return offset;

        if (tag == TAG('C','O','L','A')) {
            /* (1358) FUN_8c0bdd40 Fall 0x19 -- innerhalb von IND\x04 kam die
             * Bank bisher nur ueber den Schnellvorlauf hinweg.  Sie gehoert
             * dem Unterobjekt, dessen ARGB gerade davor stand. */
            int next = aob_skip_cola(data, offset, end);
            if (next < 0) return offset;
            int nd = (obj_node >= 0 && obj_node < AOB_MAX_BONES) ? obj_node + 1 : 0;
            aob_cola_add(model, data, offset, end, nd, 1);
            offset = next;
            continue;
        }

        if (tag == TAG('T','E','X','A')) {
            /* TEXA is the animated alternative to TEXT and belongs to the same
             * surface slot -- see aob_parse_texa()'s header for the ROM
             * derivation. It used to be read as a "texture-name atlas" by
             * scavenging null-terminated strings until something looked like a
             * tag; measured against the real format that desynchronised the tag
             * stream on 242 of 786 blocks and picked the animation's own name
             * (never a texture) as the surface texture 625 times. */
            AOBTexAnim *anim = (model->texa_anim_count < AOB_MAX_TEXA_ANIMS)
                             ? &model->texa_anims[model->texa_anim_count] : NULL;
            int next = aob_parse_texa(data, offset, end, anim);
            if (next < 0) break;
            offset = next;
            if (anim && anim->frame_count > 0) {
                int ai = model->texa_anim_count++;
                int si = (model->surf_fill_cursor >= 0 &&
                          model->surf_fill_cursor < model->surface_count)
                         ? model->surf_fill_cursor : model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES) {
                    model->surf_texa[si] = ai;
                    const char *t = aob_texa_current(anim, 0);
                    /* Same layer split as TEXT: after ENVM/ENVS this names the
                     * reflection map, not the skin. */
                    char *dst = model->surf_env_mode[si] ? model->surf_env_texture[si]
                                                         : model->surf_texture[si];
                    if (t && dst[0] == '\0') {
                        strncpy(dst, t, 63);
                        dst[63] = '\0';
                    }
                }
            }
            continue;
        }

        // Unknown tag: fast-forward to next known sub-tag
        int next = find_surf_subtag(data, offset, end);
        if (next < 0) return offset;
        offset = next;
    }
    return offset;
}

// ---- Scene-graph hierarchy parsing helpers ----

// Stack-based node tracker for building the bone hierarchy during AOB tag parsing.
// Maintains a parent stack so that TREE (or 3DTM after NAME) creates a child node.
typedef struct {
    int stack[AOB_MAX_BONES]; // node indices acting as parent stack
    int depth;                // current stack depth
    int cur;                  // index of currently-active node, -1 if none
} AOBParseCtx;

static void aob_parse_ctx_init(AOBParseCtx *pc)
{
    pc->depth = 0;
    pc->cur = -1;
}

// Start a new node — returns its index or -1 if full.
static int aob_node_push(AOBModel *model, AOBParseCtx *pc)
{
    if (model->node_count >= AOB_MAX_BONES) return -1;
    int idx = model->node_count;
    AOBNode *n = &model->nodes[idx];
    memset(n, 0, sizeof(*n));
    // Initialize local matrix to identity (nodes without 3DTM stay identity)
    n->local_matrix[0] = 1; n->local_matrix[5] = 1; n->local_matrix[10] = 1;
    n->parent = -1;
    if (pc->cur >= 0) {
        // Link as child of current parent
        AOBNode *parent = &model->nodes[pc->cur];
        if (parent->child_count < AOB_MAX_CHILDREN)
            parent->children[parent->child_count++] = idx;
        n->parent = pc->cur;
    }
    model->node_count++;
    return idx;
}

// Enter a child scope: push current node, set cur to a newly created child.
static int aob_node_enter_child(AOBModel *model, AOBParseCtx *pc)
{
    if (pc->depth >= AOB_MAX_BONES) return -1;
    pc->stack[pc->depth++] = pc->cur;
    int idx = aob_node_push(model, pc);
    if (idx >= 0) pc->cur = idx;
    return idx;
}

// Leave current scope: restore parent from stack.
static void aob_node_leave(AOBParseCtx *pc)
{
    if (pc->depth > 0)
        pc->cur = pc->stack[--pc->depth];
    else
        pc->cur = -1;
}

// Compose 3x4 row-major matrices in ROW-VECTOR order: `a` is applied first,
// `b` second, i.e. out is the matrix for  v' = (v x a) x b.
// Layout: 3 rows × 4 cols; translation at indices [3], [7], [11].
// Implicit 4th row = [0,0,0,1].
// For the bone hierarchy that means: M_world = M_local (x) M_parent_world.
//
// This used to compose the other way round (M_parent x M_local) with a
// matching column-vector vertex formula (v' = M x v). That pair is
// self-consistent, so nothing looked numerically broken -- but it is the
// TRANSPOSE of what 3DTM actually stores, and transposing a chain of
// rotations tips the whole skeleton over. Ground truth: composing
// JACKHALFACTION.AOB's 23 bones both ways and reading off joint positions.
//   column-vector: pelvis (0,99,0), head (-71,101,0), feet (100,113,+-12)
//                  -- the body lies flat at pelvis height along X.
//   row-vector:    pelvis (0,99,0), head (0,170,1), feet (10,-0.5,-6),
//                  hands (+-57,118,-16) -- an upright 192-unit human with his
//                  feet on the y=0 ground plane.
// Row-vector is also the invariant AGENTS.md/CLAUDE.md have documented all
// along; only the code disagreed. See todo.md (39). Kept in sync with the
// identical copies in object.c and game_main.c (browser_mul_3x4).
static void mul_3x4(float out[12], const float a[12], const float b[12])
{
    // Rotation: a_rot × b_rot
    out[0]  = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1]  = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2]  = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[4]  = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5]  = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6]  = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    // Translation: a_trans (as a row vector) × b_rot + b_trans
    out[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    out[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    out[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
}

// Compute world transforms for all nodes in the hierarchy.
static void aob_compute_world(AOBModel *model)
{
    // Initialize bone table to identity
    for (int i = 0; i < AOB_MAX_BONE_SLOTS; i++) {
        model->bone_table[i][0] = 1;  model->bone_table[i][1] = 0;
        model->bone_table[i][2] = 0;  model->bone_table[i][3] = 0;
        model->bone_table[i][4] = 0;  model->bone_table[i][5] = 1;
        model->bone_table[i][6] = 0;  model->bone_table[i][7] = 0;
        model->bone_table[i][8] = 0;  model->bone_table[i][9] = 0;
        model->bone_table[i][10]= 1;  model->bone_table[i][11]= 0;
    }
    for (int i = 0; i < model->node_count; i++) {
        AOBNode *n = &model->nodes[i];
        if (n->parent < 0) {
            memcpy(n->world_matrix, n->local_matrix, sizeof(n->local_matrix));
        } else {
            /* Row-vector order: local first, then the parent's world. */
            mul_3x4(n->world_matrix, n->local_matrix, model->nodes[n->parent].world_matrix);
        }
    }
    aob_bone_table_sync(model);
}

void aob_bone_table_sync(const AOBModel *model)
{
    if (!model) return;
    for (int i = 0; i < model->node_count; i++) {
        const AOBNode *n = &model->nodes[i];
        if (!n->has_matrix) continue; // skip auxiliary nodes without 3DTM data
        int slot = n->bone_slot;
        if (slot >= 0 && slot < AOB_MAX_BONE_SLOTS)
            memcpy((float*)model->bone_table[slot], n->world_matrix, sizeof(n->world_matrix));
    }
}

/* Split out of aob_load() so the same parser can be fed from a plain file as
 * well as from the open archive: the shared HUD widgets (`Hud\\Interact`,
 * `IngameMenu\\IndicatorItem`) live in HEADHUNTER.AHF, not in whatever level
 * archive is open when they are needed. See aob_load_disk() below and
 * src/hud_sprite.c for the caller. */
/* (404) Wie vollstaendig laeuft der Tag-Lauf durch eine `.AOB`?
 *
 * Der `.ASW`-Lader hatte das Problem, in 4-Byte-Schritten blind
 * weiterzulaufen (todo (395)). Dieser hier hat es nicht: sein `default:`
 * sucht per `find_known_tag()` vorwaerts nach der naechsten bekannten Marke.
 * Genau darin steckt aber dieselbe Frage in anderer Form -- **jeder solche
 * Sprung ist eine Strecke, die der Lauf nicht verstanden hat.** Wenn das
 * Format vollstaendig gelesen wird, sind diese Spruenge selten und kurz.
 * Gezaehlt wird deshalb: wie oft, wie viele Bytes, wo zuerst, und ob der
 * Lauf ordentlich an `EEOF`/`DATA` endete oder ueber das Dateiende hinaus. */
static int      g_walk_resyncs, g_walk_bytes, g_walk_first = -1, g_walk_clean_end;
/* (405) Wie oft liefert ein sauberer Lauf ein Modell OHNE Geometrie, und
 * wie viel Inhalt haengt daran? Nur zaehlen, nicht urteilen. */
static int      g_load_parsed, g_load_empty, g_load_empty_lights, g_load_empty_scripts;
static int      g_walk_end_off, g_walk_size;
static char     g_walk_first_tag[8];
static char     g_walk_last_tag[8];

void aob_walk_stats(int *resyncs, int *bytes, int *first_off,
                    const char **first_tag, int *clean_end)
{
    if (resyncs)   *resyncs   = g_walk_resyncs;
    if (bytes)     *bytes     = g_walk_bytes;
    if (first_off) *first_off = g_walk_first;
    if (first_tag) *first_tag = g_walk_first_tag;
    if (clean_end) *clean_end = g_walk_clean_end;
}

/* Der eigentliche Vollstaendigkeitstest: wo hoerte der Lauf auf, und wie
 * viele Bytes blieben dahinter liegen? Ein `EEOF`/`DATA`-Ende gibt es in
 * echten `.AOB` nicht -- sie enden auf `USRN`/`USRC` mit dem Namen des
 * Erstellers und danach schlicht auf Dateiende. "Kein Terminator" ist hier
 * also normal und kein Befund; ein grosser unbearbeiteter Rest waere einer. */
void aob_walk_tail(int *end_off, int *size, const char **last_tag)
{
    if (end_off)  *end_off  = g_walk_end_off;
    if (size)     *size     = g_walk_size;
    if (last_tag) *last_tag = g_walk_last_tag;
}

static void walk_note_resync(const uint8_t *data, int from, int to)
{
    g_walk_resyncs++;
    g_walk_bytes += (to - from);
    if (g_walk_first < 0) {
        g_walk_first = from - 4;          /* die Marke, die niemand kannte */
        for (int i = 0; i < 4; i++) {
            unsigned char c = data[g_walk_first + i];
            g_walk_first_tag[i] = (c >= 32 && c < 127) ? (char)c : '.';
        }
        g_walk_first_tag[4] = 0;
    }
}

/* ---------------------------------------------------------------------
 * `COLA` und `UVAN` -- gemeinsam von `.ASW` und `.AOB` benutzt.
 *
 * Sie standen bis (404) nur in `src/asw_loader.c`. Der Korpuslauf
 * (`tools/aob_walk.c`) zeigte, dass genau diese beiden Marken auch die
 * groessten ungelesenen Strecken in `.AOB` verursachen -- 1362 von 10 327
 * Dateien mussten deswegen vorwaerts resynchronisieren. Byte-exakt
 * nachgerechnet an sechs `.AOB` aus vier Archiven: die `.ASW`-Rechnung endet
 * jedes Mal genau auf der naechsten Marke (`POIN` nach `COLA`, `ARGB` nach
 * `UVAN`) -- dieselben Nachbarn wie in `.ASW`, also dasselbe Format.
 *
 * Sie leben jetzt hier statt dort, weil `asw_loader.c` ohnehin
 * `aob_loader.h` einbindet: eine Kopie weniger, die auseinanderlaufen kann.
 * --------------------------------------------------------------------- */

/* COLA -- ein variabel langer Block, ROM-belegt an `FUN_8c0bade4` Fall 0x18
 * (COLA ist Eintrag 24 der 27er-Tabelle bei 0x8c13d8c4). Der Port sprang
 * bisher pauschal 4 Byte weiter; in E2_GASSTATION.ASW sind es 10 996.
 *
 * Lesereihenfolge (jedes `fread` mit Groesse/Anzahl abgelesen):
 *   u16 A      -> satz+0x04
 *   u16 N      -> satz+0x00
 *   u16 x 6    -> satz+0xdc/0xc8/0xcc/0xd0/0xec und ein Rahmenwert
 *   N x (u16,u16,u16)
 *   f32 x ((N+1) * A)
 * also 16 + N*6 + (N+1)*A*4 Byte Nutzlast.
 *
 * Byte-exakt nachgerechnet: bei 0x8ecf6 ist A=183, N=14, und die Rechnung
 * endet auf 0x91842 -- dort steht `POIN`. Die Nutzlast selbst ist eine Folge
 * von `1d 1d 1d ff`, also ARGB: COLA ist ein Farbfeld, keine Kollision.
 * Der alte Kommentar in der Tag-Liste ("collision data") ist damit widerlegt.
 *
 * Gibt den Offset hinter dem Block zurueck, oder -1. `offset` zeigt hinter
 * die COLA-Marke. */
int aob_skip_cola(const uint8_t *data, int offset, int end)
{
    if (offset + 16 > end) return -1;
    uint16_t a, n;
    memcpy(&a, data + offset,     2);
    memcpy(&n, data + offset + 2, 2);
    long long need = 16LL + (long long)n * 6 + ((long long)n + 1) * a * 4;
    if (offset + need > end) return -1;
    return offset + (int)need;
}

/* UVAN -- UV-Animation, ROM-belegt an `FUN_8c0bade4` Fall 0xe (Eintrag 14 der
 * 27er-Tabelle bei 0x8c13d8c4). Bisher hatte `parse_inline_mesh` gar keinen
 * Fall dafuer und stieg in `default: goto done` aus.
 *
 *   u16 C          Anzahl Kanalpaare
 *   u16            ein Wert (satz+0x06, hier nicht gebraucht)
 *   u16 x C        ein Index je Paar
 *   2*C Kanaele    derselbe RLE-Strom wie ANGL (FUN_8c0bcdd0, hier mit
 *                  (slot_count, channels) = (1,1) statt ANGLs (bones,4))
 *
 * Der Kanalstrom ist der schon anderswo belegte: u32 n, dann je Eintrag
 * `u16 h0, u16 h1` und entweder (h1-(h0&0x7fff)+1) Floats (Bit 15 aus) oder
 * genau 4 Floats (Bit 15 an). Siehe parse_angl_channel() in
 * src/aoa_loader.c -- hier wird nur die LAENGE gebraucht, keine Daten.
 *
 * Nachgerechnet an E2_HQ_3.ASW: vier UVAN (0x90555, 0x90891, 0x90cfd,
 * 0x91025) enden mit dieser Rechnung allesamt exakt auf `ARGB`. */
static int aob_skip_rle_channel(const uint8_t *data, int pos, int end)
{
    if (pos + 4 > end) return -1;
    uint32_t n;
    memcpy(&n, data + pos, 4); pos += 4;
    for (uint32_t k = 0; k < n; k++) {
        if (pos + 4 > end) return -1;
        uint16_t h0, h1;
        memcpy(&h0, data + pos,     2);
        memcpy(&h1, data + pos + 2, 2);
        pos += 4;
        if (h0 & 0x8000) {
            pos += 16;
        } else {
            int rng = (int)h1 - (int)(h0 & 0x7fff) + 1;
            if (rng < 0) rng = 0;
            pos += rng * 4;
        }
        if (pos > end) return -1;
    }
    return pos;
}




/* (865) Keep one UVAN block for aob_uvan_eval(). Layout from offset:
 * u16 C, u16 frames, u16 idx[C], 2*C channels (corner k: 2k = u,
 * 2k+1 = v). The values are ABSOLUTE UVs, not deltas: VM_TEMP_HAWKE's
 * noise layer jumps freely, its background corners start at the quad's
 * own UVs (1.0/0.0005, -0.998/0.0005, ...) and roll by 2.0 over 1500
 * frames. The u16 after C is the loop length: 1501/1502/201/52 against
 * key ranges ending at 1500/1501/200/51. */
void aob_uvan_keep(AOBModel *m, const uint8_t *data, int off, int next,
                   int obj_node)
{
    if (m->uvan_count >= AOB_MAX_UVAN || next - off < 4) return;
    int len = next - off;
    if (m->uvan_blob_len + len > m->uvan_blob_cap) {
        int cap = m->uvan_blob_cap ? m->uvan_blob_cap * 2 : 4096;
        while (cap < m->uvan_blob_len + len) cap *= 2;
        uint8_t *nb = (uint8_t *)realloc(m->uvan_blob, (size_t)cap);
        if (!nb) return;
        m->uvan_blob = nb; m->uvan_blob_cap = cap;
    }
    memcpy(m->uvan_blob + m->uvan_blob_len, data + off, (size_t)len);
    AobUvAnim *a = &m->uvan[m->uvan_count++];
    uint16_t c, fr;
    memcpy(&c,  data + off,     2);
    memcpy(&fr, data + off + 2, 2);
    a->uv_start = m->last_uvve_start;
    a->count    = c;
    a->frames   = fr;
    a->obj_node = obj_node;
    a->blob_off = m->uvan_blob_len;
    a->blob_len = len;
    m->uvan_blob_len += len;
}

/* One RLE channel at `frame` -- the same reading as aoa_loader.c's
 * parse_angl_channel(): bit 15 = cubic a0+a1*dt+a2*dt^2+a3*dt^3 with
 * dt = frame - start, else one raw float per frame. Outside every key the
 * last value holds. Returns the position after the channel. */
static int uvan_channel(const uint8_t *b, int pos, int end, float frame, float *out)
{
    if (pos + 4 > end) return end;
    uint32_t n; memcpy(&n, b + pos, 4); pos += 4;
    float val = 0.0f; int have = 0;
    for (uint32_t k = 0; k < n && pos + 4 <= end; k++) {
        uint16_t h0, h1;
        memcpy(&h0, b + pos, 2); memcpy(&h1, b + pos + 2, 2); pos += 4;
        int start = h0 & 0x7fff;
        if (h0 & 0x8000) {
            float c[4]; if (pos + 16 > end) break;
            memcpy(c, b + pos, 16); pos += 16;
            if (!have || frame >= (float)start) {
                float f = frame;
                if (f > (float)h1) f = (float)h1;
                float dt = f - (float)start; if (dt < 0.0f) dt = 0.0f;
                val = c[0] + dt * (c[1] + dt * (c[2] + dt * c[3]));
                have = 1;
            }
        } else {
            int rng = (int)h1 - start + 1; if (rng < 0) rng = 0;
            if (pos + rng * 4 > end) break;
            if (rng > 0 && (!have || frame >= (float)start)) {
                int i = (int)frame - start;
                if (i < 0) i = 0;
                if (i >= rng) i = rng - 1;
                memcpy(&val, b + pos + i * 4, 4);
                have = 1;
            }
            pos += rng * 4;
        }
    }
    *out = val;
    return pos;
}

int aob_uvan_eval(const AOBModel *m, int a, float frame, float *out,
                  int *out_index, int cap)
{
    if (!m || a < 0 || a >= m->uvan_count || !m->uvan_blob) return 0;
    return aob_uvan_eval_raw(&m->uvan[a], m->uvan_blob, frame, out, out_index, cap);
}

int aob_uvan_eval_raw(const AobUvAnim *u, const uint8_t *blob, float frame,
                      float *out, int *out_index, int cap)
{
    if (!u || !blob) return 0;
    const uint8_t *b = blob + u->blob_off;
    int end = u->blob_len;
    int c = u->count;
    if (c > cap) c = cap;
    if (u->frames > 0) {
        frame = fmodf(frame, (float)u->frames);
        if (frame < 0.0f) frame += (float)u->frames;
    }
    int pos = 4 + u->count * 2;
    for (int k = 0; k < u->count; k++) {
        float uu, vv;
        pos = uvan_channel(b, pos, end, frame, &uu);
        pos = uvan_channel(b, pos, end, frame, &vv);
        if (k < c) {
            out[2 * k] = uu; out[2 * k + 1] = vv;
            if (out_index) {
                uint16_t idx; memcpy(&idx, b + 4 + k * 2, 2);
                out_index[k] = u->uv_start + idx;
            }
        }
    }
    return c;
}

/* (866) The animation clock: DC frames at 30/s (an ASSUMPTION, see
 * todo.md 865), advanced once per rendered frame. */
/* (1906) FUN_8c112e14 steps an object's counter from its own update
 * (0x8c0f1f76), i.e. in the level tick; the pause menu (0x8c087e52) and the VR
 * menu (0x8c119840..) update their own.  In the other modes without a level
 * tick -- choice menu, locks, bank puzzle, video call, licence result -- the
 * lasers and screens behind stand still.  HH_GAME_CLOCK_OLD=1 = alt. */
int game_mode_get(void); unsigned game_mode_tick_flags(int mode); int bankhack_ui_is_open(void);
static int uvan_runs(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_GAME_CLOCK_OLD"); old = (e && e[0] == '1'); }
    int mode = game_mode_get();
    return old || mode == 2 || mode == 3 || ((game_mode_tick_flags(mode) & 2) && !bankhack_ui_is_open());
}

static float uvan_clock(void)
{
    static uint32_t last = 0xffffffffu;
    static float t = 0.0f;
    uint32_t f = kmyGetFrameCount();
    if (f != last) {
        if (last != 0xffffffffu && uvan_runs()) t += kmyGetDeltaTime() * 30.0f;
        last = f;
    }
    return t;
}

/* (868) The frame FUN_8c112e14's counter shows after `ticks` object
 * updates, in closed form: wrap at the loop length, and once `rep` plays
 * are done (rep > 0) stay on the last frame. */
static int uvan_frame_for(long ticks, int rep, int len)
{
    if (len <= 0) return (int)ticks;
    if (rep > 0 && ticks >= (long)rep * len) return len - 1;
    return (int)(ticks % len);
}

/* HH_UVAN_TEST=1: the closed form against a literal transcription of
 * FUN_8c112e14 (pos += 1; at len: pos = 0, and with a play count:
 * plays += 1, if rep <= plays { pos = len - 1; plays -= 1 }). */
void aob_uvan_selftest(void)
{
    const char *e = getenv("HH_UVAN_TEST");
    if (!e || e[0] != '1') return;
    int bad = 0, cases = 0;
    for (int len = 1; len <= 7; len++)
        for (int rep = 0; rep <= 3; rep++) {
            int pos = 0, plays = 0;
            for (long k = 0; k < 60; k++) {
                int want = pos;
                int got = uvan_frame_for(k, rep, len);
                cases++;
                if (want != got) {
                    if (bad < 5)
                        fprintf(stderr, "[uvan-test] ABWEICHUNG len %d rep %d tick %ld: ROM %d, Formel %d\n",
                                len, rep, k, want, got);
                    bad++;
                }
                pos += 1;                                  /* FUN_8c112e14 */
                if (pos >= len) {
                    pos = 0;
                    if (rep != 0) {
                        plays += 1;
                        if (rep <= plays) { pos = len - 1; plays -= 1; }
                    }
                }
            }
        }
    fprintf(stderr, "[uvan-test] %d Faelle, %d Abweichungen; Beispiel len 4 rep 1: ", cases, bad);
    for (long k = 0; k < 8; k++) fprintf(stderr, "%d ", uvan_frame_for(k, 1, 4));
    fprintf(stderr, "| rep 0: ");
    for (long k = 0; k < 8; k++) fprintf(stderr, "%d ", uvan_frame_for(k, 0, 4));
    fprintf(stderr, "\n");
}

void aob_uvan_apply(AOBModel *m)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_UVAN_OFF"); off = (e && e[0] == '1'); }
    if (off || !m || m->uvan_count <= 0 || !m->uvan_blob) return;
    uint32_t f = kmyGetFrameCount();
    if (m->uvan_applied && m->uvan_frame == f) return;   /* once per frame */
    m->uvan_applied = 1; m->uvan_frame = f;
    /* (868) the DC evaluates at an integer frame, the counter of
     * FUN_8c112e14 */
    float ticks = m->uvan_paused ? m->uvan_pause_n : floorf(uvan_clock() - m->uvan_t0);
    if (ticks < 0.0f) ticks = 0.0f;
    for (int a = 0; a < m->uvan_count; a++) {
        float uv[2 * 64]; int idx[64];
        float fr = (float)uvan_frame_for((long)ticks, m->uvan_rep, m->uvan[a].frames);
        if (m->uvan_fixed_on[a] && m->uvan[a].frames > 0)
            fr = (float)(m->uvan_fixed_pos[a] % m->uvan[a].frames);   /* (1325) */
        int n = aob_uvan_eval(m, a, fr, uv, idx, 64);
        for (int k = 0; k < n; k++)
            if (idx[k] >= 0 && idx[k] < m->uv_count) {
                m->uvs[idx[k]].u = uv[2 * k];
                m->uvs[idx[k]].v = uv[2 * k + 1];
            }
    }
}

void aob_uvan_play(AOBModel *m, int n)
{
    if (!m) return;
    m->uvan_t0 = uvan_clock();
    m->uvan_rep = n > 0 ? n : 0;
    m->uvan_paused = 0;
    m->uvan_applied = 0;
}

int aob_uvan_set_frame_by_name(AOBModel *m, const char *name, int frame)
{
    int n = 0;
    if (!m || !name) return 0;
    for (int a = 0; a < m->uvan_count; a++) {
        int ni = m->uvan[a].obj_node;
        if (ni < 0 || ni >= m->node_count || strcasecmp(m->nodes[ni].name, name) != 0) continue;
        m->uvan_fixed_on[a] = frame >= 0;
        m->uvan_fixed_pos[a] = (uint16_t)(frame >= 0 ? frame : 0);
        n++;
    }
    if (n) m->uvan_applied = 0;
    return n;
}

void aob_uvan_pause(AOBModel *m)
{
    if (!m || m->uvan_paused) return;
    float t = floorf(uvan_clock() - m->uvan_t0);
    m->uvan_pause_n = t < 0.0f ? 0.0f : t;
    m->uvan_paused = 1;
}

int aob_skip_uvan(const uint8_t *data, int offset, int end)
{
    if (offset + 4 > end) return -1;
    uint16_t c;
    memcpy(&c, data + offset, 2);
    offset += 4;                        /* u16 C + u16 Zusatzwert */
    offset += (int)c * 2;
    if (offset > end) return -1;
    for (int i = 0; i < (int)c * 2; i++) {
        offset = aob_skip_rle_channel(data, offset, end);
        if (offset < 0) return -1;
    }
    return offset;
}

static int morph_reserve_vert(AOBModel *m, int need);
static int morph_reserve_delta(AOBModel *m, int need);

static int aob_load_data(const uint8_t *data, int file_size,
                         const char *dbgname, AOBModel *model)
{
    g_walk_resyncs = g_walk_bytes = g_walk_clean_end = 0;
    g_walk_first = -1;
    g_walk_first_tag[0] = 0;
    g_walk_last_tag[0] = 0;
    g_walk_end_off = 0;
    g_walk_size = file_size;
    memset(model, 0, sizeof(*model));
    model->surf_fill_cursor = -1;   /* no surface open until the first SURS */
    for (int i = 0; i < AOB_MAX_BONE_SLOTS; i++)
        model->slot_to_node[i] = -1;
    for (int i = 0; i < AOB_MAX_SURFACES; i++) {
        model->surf_argb[i] = 0xFFFFFFFF;
        model->surf_visible[i] = 1;
        model->surf_obj_node[i] = -1;
        model->surf_texa[i] = -1;   /* 0 is a valid animation index */
        model->surf_alpha_cut[i] = 0; /* (926) deckend */
    }
    memset(model->node_alpha_cut, 0, sizeof(model->node_alpha_cut));   /* (926) */
    model->first_obj_node = -1;                                         /* (964) */
    memset(model->node_row, -1, sizeof(model->node_row));              /* (1606) */
    model->row_count = 0;
    for (int i = 0; i < AOB_MAX_VERTICES; i++) {
        model->vert_owner_bone[i] = -1;
        model->vert_obli[i]       = -1;
    }

    if (!data || file_size < 8) return 0;

    // DOWM container header is placed before the tag stream but its entry
    // table can overlap with the beginning of tags. Scan from offset 0 for
    // the first known top-level tag to find the actual tag stream start.
    int offset = 0;
    while (offset + 4 <= file_size) {
        uint32_t probe;
        memcpy(&probe, data + offset, 4);
        if (IS_KNOWN_TOPLEVEL(probe))
            break;
        offset++;
    }
    /* The PSYS emitter currently open, or NULL. PSYS/PSYE bracket the block;
     * NAME, PPAR, POBJ and NODE inside it belong to this emitter. */
    AobEmitter *cur_emitter = NULL;
    int cur_hull = -1;     /* (1055) the COLS record being read */

    AOBParseCtx pc;
    aob_parse_ctx_init(&pc);
    /* The node OBJS/OBJ_ most recently created+named, independent of pc.cur
     * (which TREE/CHLD skeleton-bone processing constantly reassigns as it
     * walks the object's embedded skeleton -- using pc.cur directly at
     * SURF-time to find "which named object owns this surface" silently
     * picks up whatever unnamed skeleton bone node the parser last visited
     * instead, for any object whose NAME is followed by a TREE section
     * before its SURF tags, which is the common case for skinned bodies).
     * See surf_obj_node[]'s comment in aob_loader.h. */
    int cur_obj_node = -1;
    int cur_obj_2d = 0;             /* (670) 2DOB seen in the open OBJS */
    float cur_obj_2dps[3] = { 0.0f, 0.0f, 0.0f };   /* (1757) */
    model->last_link_bone = -1;
    model->link_count = 0;
    model->link_index = 0;
    /* Scratch buffer for tags whose vertex-like data we need to skip
     * correctly but don't otherwise use (NVER normals, BPNT bone points,
     * collision-hull VERT) — see parse_poin_verts(). */
    static AOBVertex tmp_scratch[AOB_MAX_VERTICES];

    // Skeleton hierarchy tracking: depth-first parent stack built from CHLD child counts
    int skel_parent[AOB_MAX_BONES]; // parent node index at each stack depth
    int skel_rem[AOB_MAX_BONES];    // remaining children at each stack depth
    int skel_depth   = 0;
    int skel_pending = 0;           // child count from most recent skel CHLD
    int in_skel      = 0;           // true while parsing TREE skeleton section
    int skel_base_ni = -1;          // node index of ROOT bone (first node created in TREE)
    /* (577) Der Knochenslot wird JE TREE ab 0 gezaehlt, nicht aus dem
     * Knotenindex genommen. Vorher stand hier `slot_to_node[ni] = ni` --
     * das stimmt nur, solange das TREE der erste Tag der Datei ist. Genau
     * das ist bei den Figuren der Fall (JACK/ANGELA beginnen mit TREE) und
     * bei keinem Menue-, Partikel- oder Effektmodell: die haben ein
     * fuehrendes `OBJ_`, das schon Knoten 0 belegt, und ab da war jeder
     * Slot um eins verschoben -- Slot 0 hatte gar keinen Knoten.
     * Gemessen ueber 72 Dateien: 67 daneben, die 5 mit Skelett richtig. */
    int skel_slot    = 0;

    while (offset + 4 <= file_size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        for (int i = 0; i < 4; i++) {
            unsigned char c = data[offset + i];
            g_walk_last_tag[i] = (c >= 32 && c < 127) ? (char)c : '.';
        }
        g_walk_last_tag[4] = 0;
        offset += 4;
        g_walk_end_off = offset;

        switch (tag) {
        case TAG('S','U','R','S'):
            if (model->surf_fill_next < model->surface_count)
                model->surf_fill_cursor = model->surf_fill_next++;
            break;

        case TAG('F','I','L','T'): {
            /* Keep in sync with the other parse path's FILT handler: peek at
             * the following mode tag (BILI/NONE) without consuming it. */
            if (offset + 4 <= file_size) {
                uint32_t mode; memcpy(&mode, data + offset, 4);
                int si = (model->surf_fill_cursor >= 0 &&
                          model->surf_fill_cursor < model->surface_count)
                         ? model->surf_fill_cursor : model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES) {
                    uint8_t bil = (mode == TAG('B','I','L','I')) ? 1 : 0;
                    if (model->surf_env_mode[si]) model->surf_env_filter[si] = bil;
                    else                          model->surf_filter[si] = bil;
                }
            }
            break;
        }

        case TAG('N','F','O','G'): {   /* (1220) keep in sync with the other parse path */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) model->surf_nofog[si] = 1;
            break;
        }

        case TAG('A','D','D','I'): {
            /* Keep in sync with the other parse path's ADDI handler. */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                if (model->surf_env_mode[si]) model->surf_env_additive[si] = 1;
                else                          model->surf_additive[si] = 1;
            }
            break;
        }

        case TAG('T','E','X','A'): {
            /* Keep in sync with the other parse path's TEXA handler. This
             * case was missing entirely: TEXA fell through to the unknown-tag
             * scan, so no model loaded through THIS loop ever got a texture
             * animation -- which is why ROCKET.AOB's `Firetrail` never
             * animated even after (89) landed. */
            AOBTexAnim *anim = (model->texa_anim_count < AOB_MAX_TEXA_ANIMS)
                             ? &model->texa_anims[model->texa_anim_count] : NULL;
            int next = aob_parse_texa(data, offset, file_size, anim);
            if (next < 0) break;
            offset = next;
            if (anim && anim->frame_count > 0) {
                int ai = model->texa_anim_count++;
                int si = (model->surf_fill_cursor >= 0 &&
                          model->surf_fill_cursor < model->surface_count)
                         ? model->surf_fill_cursor : model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES) {
                    model->surf_texa[si] = ai;
                    const char *t = aob_texa_current(anim, 0);
                    char *dst = model->surf_env_mode[si] ? model->surf_env_texture[si]
                                                         : model->surf_texture[si];
                    if (t && dst[0] == '\0') {
                        strncpy(dst, t, 63);
                        dst[63] = '\0';
                    }
                }
            }
            break;
        }

        case TAG('E','N','V','M'):
        case TAG('E','N','V','S'): {
            /* Keep in sync with the other parse path's ENVM/ENVS handler.
             * One payload byte: the reflection strength. Opens the surface's
             * second texture layer. */
            uint8_t strength = 0;
            if (buf_read(&strength, 1, 1, data, &offset, file_size)) {
                int si = (model->surf_fill_cursor >= 0 &&
                          model->surf_fill_cursor < model->surface_count)
                         ? model->surf_fill_cursor : model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES) {
                    model->surf_env_mode[si] = (tag == TAG('E','N','V','S')) ? 2 : 1;
                    model->surf_env_strength[si] = strength;
                    env_take_addi(model, si);   /* (1366) */
                }
                model->env_mode = (tag == TAG('E','N','V','S')) ? 2 : 1;
                if (strength > model->env_strength_max)
                    model->env_strength_max = strength;
            }
            break;
        }

        case TAG('S','U','R','E'):
        /* DYNA used to share the FILT case, which made it set the texture
         * filter. It cannot: FUN_8c0b935c's SURF tag table has no DYNA entry,
         * and FILT is the only tag that touches the filter bit. Marker only. */
        case TAG('D','Y','N','A'):
        case TAG('N','O','N','E'):
        case TAG('B','I','L','I'):
        case TAG('U','S','R','C'):
        case TAG('E','O','A','_'):
        case TAG('A','O','A','_'):
        case TAG('4','O','B','J'):
            // markers, no data
            break;

        // Hierarchy structure markers
        case TAG('O','B','J','_'):
        case TAG('O','B','J','S'): {
            in_skel = 0;
            pc.cur = -1;
            aob_node_enter_child(model, &pc);
            cur_obj_node = pc.cur;
            /* (964) Byte 0 von obj+0x1a4 = das erste UNTERobjekt (OBJS);
             * OBJ_ ist der Wurzelbehaelter ohne eigene Oberflaechen */
            if (model->first_obj_node < 0 && tag == TAG('O','B','J','S')) model->first_obj_node = pc.cur;
            if (tag == TAG('O','B','J','S')) {   /* (1606) */
                if (pc.cur >= 0 && pc.cur < AOB_MAX_BONES && model->row_count < 127) model->node_row[pc.cur] = (int8_t)model->row_count;
                model->row_count++;
            }
            cur_obj_2d = 0;
            cur_obj_2dps[0] = cur_obj_2dps[1] = cur_obj_2dps[2] = 0.0f;
            break;
        }

        case TAG('3','D','N','D'):
        case TAG('2','D','N','D'):
            // End of node scope
            aob_node_leave(&pc);
            break;

        case TAG('2','D','O','B'): {
            /* FUN_8c0b885a: u16, and if non-zero one more u16 (its low
             * byte to subobj+2).  The tag itself marks the sub-object as
             * 2D -- see AOBModel.link_block_2d. */
            uint16_t flag = 0;
            buf_read(&flag, 2, 1, data, &offset, file_size);
            if (flag != 0) offset += 2;
            cur_obj_2d = 1;
            break;
        }

        case TAG('2','D','P','S'): {                  /* (1757) */
            float p[3];
            if (buf_read(p, 4, 3, data, &offset, file_size)) memcpy(cur_obj_2dps, p, sizeof p);
            cur_obj_2d = 1;
            break;
        }

        case TAG('V','E','R','S'):
            offset += 4;
            break;

        case TAG('R','A','D','I'): {
            float r;
            if (buf_read(&r, 4, 1, data, &offset, file_size))
                model->radius = r;
            break;
        }

        case TAG('L','G','T','S'): {
            /* A light carried by the model itself. Same block format as the
             * .ASW's own LGTS -- only the container differs -- so the .ASW
             * loader's parser is reused rather than a second one written.
             *
             * These are what API[504] registers into the runtime static-light
             * table: the explosion flashes of the DSO_* props, CHECKPOINT,
             * the VR door lights. */
            AswLight l;
            int next = lgts_parse_block(data, offset, file_size, &l);
            if (next <= offset) break;              /* malformed: let the outer
                                                       scan resync */
            if (model->light_count < AOB_MAX_LIGHTS) {
                AobLight *d = &model->lights[model->light_count++];
                d->type = l.type;
                memcpy(d->pos,    l.pos,    sizeof(d->pos));
                memcpy(d->dir,    l.dir,    sizeof(d->dir));
                memcpy(d->colour, l.colour, sizeof(d->colour));
                d->hotspot   = l.hotspot;
                d->falloff   = l.falloff;
                d->intensity = l.intensity;
                d->far_start = l.far_start;
                d->far_end   = l.far_end;
                d->near_end  = l.near_end;
                d->node      = l.node;   /* (1226) */
                d->anim      = l.anim;   /* (1750) */
            }
            offset = next;
            break;
        }

        case TAG('A','S','L','F'): {
            /* The object type's script list -- see AOBModel.script_names.
             * `u16 count`, then per entry `u16 len` + `len` bytes, the
             * length INCLUDING the trailing NUL. */
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, file_size)) break;
            for (int i = 0; i < cnt; i++) {
                uint16_t len = 0;
                if (!buf_read(&len, 2, 1, data, &offset, file_size)) break;
                if (offset + len > file_size) break;
                if (model->script_count < AOB_MAX_SCRIPTS) {
                    int keep = len < (int)sizeof(model->script_names[0])
                             ? len : (int)sizeof(model->script_names[0]) - 1;
                    memcpy(model->script_names[model->script_count], data + offset, (size_t)keep);
                    /* The stored length counts the NUL, but truncation or a
                     * malformed entry must not leave the buffer unterminated. */
                    model->script_names[model->script_count][keep ? keep - 1 : 0] = '\0';
                    model->script_names[model->script_count]
                        [sizeof(model->script_names[0]) - 1] = '\0';
                    model->script_count++;
                }
                offset += len;
            }
            break;
        }

        case TAG('P','S','L','I'):
        case TAG('C','O','L','I'):
        case TAG('L','G','L','I'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            offset += cnt * 2;
            break;
        }

        case TAG('N','O','L','K'): {
            /* NOLK ("normal lookup") is what assigns each vertex its OBLI
             * shading record. Ground truth: case 14 of FUN_8c0bdd40 allocates
             * `count << 2` bytes -- 4 per entry, i.e. `(u16, u16)` pairs -- and
             * stores the pointer at model+44, which FUN_8c0c6dd8 walks taking
             * the first u16 as the OBLI index and the second as the vertex
             * count for that run (`mov.w @(2,r6),r0` at 0x8c0c6fba).
             *
             * This corrects an earlier note that had model+44 as LGLI. LGLI is
             * empty in 10335 of the 10443 corpus files, so it cannot be
             * carrying per-vertex data; NOLK is non-empty wherever OBLI is.
             *
             * Base is derived as `vertex_count - sum(counts)` rather than read
             * off the cursor: unlike LINK, NOLK appears AFTER its object's POIN
             * blocks (measured: OBJS -> OBLI -> POIN -> NOLK), so the running
             * vertex count has already advanced past the range it describes. */
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            int blk = model->n_nolk_blocks;
            int keep = (blk < AOB_MAX_LINK_BLOCKS)
                    && (offset + (int)cnt * 4 <= file_size);
            int np = 0, total = 0;
            for (int i = 0; keep && i < (int)cnt; i++) {
                uint16_t a = 0, b = 0;
                memcpy(&a, data + offset + i * 4,     2);
                memcpy(&b, data + offset + i * 4 + 2, 2);
                if (np < AOB_MAX_NOLK_PAIRS) {
                    model->nolk_block_pairs[blk][np][0] = a;
                    model->nolk_block_pairs[blk][np][1] = b;
                    np++; total += (int)b;
                }
            }
            if (keep && np > 0)   /* (1185) the owning object */
                model->nolk_block_node[blk] = (cur_obj_node >= 0 && cur_obj_node < AOB_MAX_BONES) ? cur_obj_node + 1 : 0;
            if (keep && np > 0) {
                int base = model->vertex_count - total;
                if (base < 0) base = 0;
                model->nolk_block_base[blk]      = base;
                model->nolk_block_obli_base[blk] = model->last_obli_base;
                model->nolk_block_n_pairs[blk]   = np;
                model->n_nolk_blocks++;
            }
            offset += cnt * 4;
            break;
        }

        case TAG('T','R','E','E'): {
            // TREE starts a bone hierarchy. u16 payload = bone count (CHLD+3DTM pairs).
            // TREE itself does not create a node; the flat parser finds CHLD/3DTM naturally.
            uint16_t count = 0;
            buf_read(&count, 2, 1, data, &offset, file_size);
            in_skel      = 1;
            skel_depth   = 0;
            skel_pending = 0;
            skel_base_ni = model->node_count; // ROOT will be the next node created
            skel_slot    = 0;
            break;
        }
        
        case TAG('C','H','L','D'): {
            // CHLD u16 payload = child count for this bone (NOT a slot number).
            // Bones are numbered sequentially in depth-first order (0..N-1).
            uint16_t child_count = 0;
            buf_read(&child_count, 2, 1, data, &offset, file_size);
            if (in_skel) {
                // Skel mode: create bone with parent from skel_parent stack.
                // When depth==0, ROOT (skel_base_ni) is the implicit parent — it is
                // never pushed onto the stack because the format emits its 3DTM without
                // a preceding CHLD, so we track its index separately.
                int parent_ni = (skel_depth > 0) ? skel_parent[skel_depth - 1]
                               : (skel_base_ni >= 0 && model->node_count > skel_base_ni)
                                 ? skel_base_ni : -1;
                int ni = model->node_count;
                if (ni < AOB_MAX_BONES) {
                    AOBNode *n = &model->nodes[ni];
                    memset(n, 0, sizeof(*n));
                    n->local_matrix[0] = 1; n->local_matrix[5] = 1; n->local_matrix[10] = 1;
                    n->parent = parent_ni;
                    if (parent_ni >= 0) {
                        AOBNode *pn = &model->nodes[parent_ni];
                        if (pn->child_count < AOB_MAX_CHILDREN)
                            pn->children[pn->child_count++] = ni;
                    }
                    model->node_count++;
                    n->bone_slot = skel_slot;
                    if (skel_slot < AOB_MAX_BONE_SLOTS)
                        model->slot_to_node[skel_slot] = ni;
                    skel_slot++;
                    pc.cur = ni;
                }
                skel_pending = (int)child_count;
            } else {
                // Non-skel CHLD (inside OBJS etc)
                aob_node_leave(&pc);
                aob_node_enter_child(model, &pc);
                int ni = pc.cur;
                if (ni >= 0) {
                    model->nodes[ni].bone_slot = ni;
                    if (ni < AOB_MAX_BONE_SLOTS)
                        model->slot_to_node[ni] = ni;
                }
            }
            break;
        }

        case TAG('3','D','T','M'): {
            /* (1223) Inside PSYS..PSYE the matrix is the EMITTER's: ROM
             * FUN_8c0bf76c case 4 reads it to record+8, and FUN_8c0cae12
             * places the emitter at record+8 (x) node world matrix
             * (FUN_8c011236).  It used to land on pc.cur -- the enclosing
             * object's node -- and overwrote that node's matrix (JACKHALF-
             * ACTION: 15 emitter matrices, 6 object nodes hit).  (764)'s
             * "no emitter carries a 3DTM" counted have_matrix, which this
             * case never set.  HH_PFX_3DTM=0 = old behaviour. */
            static int pfx3 = -1;
            if (pfx3 < 0) { const char *e = getenv("HH_PFX_3DTM"); pfx3 = !(e && e[0] == '0'); }
            if (pfx3 && cur_emitter) {
                if (offset + 48 <= file_size) { memcpy(cur_emitter->matrix, data + offset, 48); cur_emitter->have_matrix = 1; }
                offset += 48;
                break;
            }
            // 48 bytes = 12 floats, row-major 3x4 local transform
            int ni = pc.cur;
            if (ni < 0) {
                ni = aob_node_push(model, &pc);
                if (ni >= 0) pc.cur = ni;
            }
            if (ni >= 0 && ni < model->node_count) {
                AOBNode *n = &model->nodes[ni];
                memcpy(n->local_matrix, data + offset, 48);
                n->has_matrix = 1;
            }
            offset += 48;
            if (in_skel && ni >= 0) {
                if (skel_pending > 0) {
                    // This bone has children — push it onto the hierarchy stack
                    if (skel_depth < AOB_MAX_BONES) {
                        skel_parent[skel_depth] = ni;
                        skel_rem[skel_depth]    = skel_pending;
                        skel_depth++;
                    }
                    skel_pending = 0;
                } else {
                    // Leaf — cascade-decrement parents until one still has children
                    while (skel_depth > 0) {
                        skel_rem[skel_depth - 1]--;
                        if (skel_rem[skel_depth - 1] > 0)
                            break;
                        skel_depth--;
                    }
                }
            }
            break;
        }

        case TAG('N','A','M','E'): {
            uint16_t len = 0;
            if (buf_read(&len, 2, 1, data, &offset, file_size)) {
                /* An open PSYS also takes this name -- that is what
                 * API[408]/[409] look up. Copied IN ADDITION to the node/model
                 * assignment below, never instead of it: a PSYS sits inside an
                 * object whose own naming must not change. */
                if (cur_emitter && offset + len <= file_size) {
                    int keep = len < (int)sizeof(cur_emitter->name)
                             ? len : (int)sizeof(cur_emitter->name) - 1;
                    memcpy(cur_emitter->name, data + offset, (size_t)keep);
                    cur_emitter->name[keep] = '\0';
                }
                // Apply name to current node if active, else to model
                char *dst = model->name;
                int max_dst = (int)sizeof(model->name);
                /* (1179) A collision hull's NAME (COLS ... COLE/COLO) names
                 * the hull, not the node that happens to be open: JACK.AOB
                 * lists its ten All_Coll_* hulls right after the last OBJS
                 * (WP_NeuroCharge_02), and each NAME renamed that node in
                 * turn, ending as All_Coll_RU_Leg -- so the weapon table's
                 * name lookup never hid it and its NeuroShot glow showed on
                 * Jack's thigh. HH_AOB_COLS_NAME_OLD=1 = rename the node. */
                static int cols_old = -1;
                if (cols_old < 0) { const char *e = getenv("HH_AOB_COLS_NAME_OLD"); cols_old = (e && e[0] == '1'); }
                /* Same for an open particle emitter (PSYS ... PSYE): its
                 * NAME is the emitter's (copied above). JACK.AOB's six
                 * All_Water_Splash_* / All_Breath emitters renamed whatever
                 * node was open. Object names always follow their OBJS
                 * directly, before any PSYS or COLS. */
                if ((cur_hull >= 0 || cur_emitter) && !cols_old) {
                    offset += len;
                    break;
                }
                if (pc.cur >= 0) {
                    dst = model->nodes[pc.cur].name;
                    max_dst = (int)sizeof(model->nodes[pc.cur].name);
                }
                int copy = len;
                if (copy > max_dst - 1) copy = max_dst - 1;
                if (offset + copy <= file_size) {
                    memcpy(dst, data + offset, copy);
                    dst[copy] = '\0';
                }
                offset += len;
            }
            break;
        }

        case TAG('A','L','P','A'):
            /* (926) die Deckkraft des offenen Unterobjekts */
            if (offset < file_size && cur_obj_node >= 0 && cur_obj_node < AOB_MAX_BONES)
                model->node_alpha_cut[cur_obj_node] = (uint8_t)(255 - data[offset]);
            offset += 1;
            break;

        case TAG('L','I','N','K'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            model->link_count = (cnt < 64) ? cnt : 64;
            model->link_index = 0;
            /* Capture this LINK's raw run table (see AOBModel.link_block_*'s
             * comment) — base is wherever vertex_count sits right now, since
             * this object's own POIN block(s) will start growing it from
             * exactly this point onward. */
            int blk = model->n_link_blocks;
            int have_block = (blk < AOB_MAX_LINK_BLOCKS);
            int n_runs = 0;
            if (have_block) {
                model->link_block_base[blk] = model->vertex_count;
                model->link_block_2d[blk]   = (uint8_t)cur_obj_2d;
                memcpy(model->link_block_2dps[blk], cur_obj_2dps, sizeof cur_obj_2dps);
            }
            for (int i = 0; i < (int)cnt; i++) {
                uint32_t val = 0;
                buf_read(&val, 4, 1, data, &offset, file_size);
                if (i < 64) model->link_values[i] = val;
                if (have_block && n_runs < AOB_MAX_LINK_RUNS)
                    model->link_block_runs[blk][n_runs++] = val;
            }
            if (have_block) {
                model->link_block_n_runs[blk] = n_runs;
                model->n_link_blocks++;
            }
            // Set last_link_bone from first entry (backward compat fallback)
            if (cnt > 0)
                model->last_link_bone = (int)(model->link_values[0] & 0xFFFF);
            break;
        }

        case TAG('S','U','R','F'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            // Use next LINK entry if available, else fall back to last_link_bone
            int bone = model->last_link_bone;
            if (model->link_index < model->link_count) {
                bone = (int)(model->link_values[model->link_index] & 0xFFFF);
                model->link_index++;
            }
            model->surf_fill_next = model->surface_count;
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surf_bone[model->surface_count] = bone;
                model->surf_obj_node[model->surface_count] = cur_obj_node;
                model->surface_count++;
            }
            break;
        }

        case TAG('S','L','E','N'): {
            uint16_t strip_count = 0;
            if (!buf_read(&strip_count, 2, 1, data, &offset, file_size)) break;
            int slen_start = offset;
            /* The OPEN surface, not the last one created. SURF declares a
             * whole group at once (`cnt` surfaces in one go), so
             * `surface_count - 1` is the LAST of the group and every SLEN in
             * that group overwrote it -- leaving all the others at 0 strips,
             * which the draw path then renders as one giant strip spanning
             * the surface's entire index range. That is what made BIKEJACK a
             * see-through tangle. FILT/BILI/TEXT already target
             * surf_fill_cursor; SLEN was never converted with them.
             * todo.md (105). */
            int si = (model->surf_fill_cursor >= 0 &&
                      model->surf_fill_cursor < model->surface_count)
                     ? model->surf_fill_cursor : model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int cnt = (strip_count < AOB_MAX_STRIPS) ? (int)strip_count : AOB_MAX_STRIPS;
                model->surf_strip_count[si] = cnt;
                for (int i = 0; i < cnt && offset < file_size; i++)
                    model->surf_strip_lens[si][i] = data[offset++];
            }
            offset = slen_start + (int)strip_count;
            if (offset > file_size) offset = file_size;
            break;
        }

        case TAG('S','I','N','D'): {
            {
                int nb0 = model->n_sind_blocks;
                offset = parse_sind_points(data, offset, file_size, model);
                if (model->n_sind_blocks > nb0)   /* (1182) the owning object */
                    model->sind_block_node[model->n_sind_blocks - 1] =
                        (cur_obj_node >= 0 && cur_obj_node < AOB_MAX_BONES) ? cur_obj_node + 1 : 0;
            }
            break;
        }

        case TAG('T','E','X','T'): {
            uint16_t len = 0;
            if (buf_read(&len, 2, 1, data, &offset, file_size)) {
                /* See surf_fill_cursor in aob_loader.h. */
                int si = (model->surf_fill_cursor >= 0 &&
                          model->surf_fill_cursor < model->surface_count)
                         ? model->surf_fill_cursor : model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES) {
                    int copy = len;
                    if (copy > 63) copy = 63;
                    if (offset + copy <= file_size) {
                        /* After ENVM/ENVS this is the reflection layer -- see
                         * surf_env_mode[] in aob_loader.h. */
                        char *dst = model->surf_env_mode[si]
                                  ? model->surf_env_texture[si]
                                  : model->surf_texture[si];
                        memcpy(dst, data + offset, copy);
                        dst[copy] = '\0';
                    }
                }
                offset += len;
            }
            break;
        }

        case TAG('U','V','V','E'): {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, file_size)) break;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
            { int si = model->surface_count - 1;
              if (si >= 0 && si < AOB_MAX_SURFACES)
                  model->surf_uv_start[si] = model->uv_count; }
            model->last_uvve_start = model->uv_count;   /* (865) for UVAN */
            for (int i = 0; i < cnt && offset + 8 <= file_size; i++) {
                float u, v;
                memcpy(&u, data + offset, 4); offset += 4;
                memcpy(&v, data + offset, 4); offset += 4;
                model->uvs[model->uv_count].u = u;
                model->uvs[model->uv_count].v = v;
                model->uv_count++;
            }
            break;
        }

        case TAG('A','R','G','B'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            /* Keep in sync with the other ARGB handler above -- including
             * the unconditional table fill; see its comment. */
            {   /* (1224) owning object's own range */
                int nd = (cur_obj_node >= 0 && cur_obj_node < AOB_MAX_BONES) ? cur_obj_node + 1 : 0;
                if (model->node_argb_count[nd] == 0) model->node_argb_base[nd] = model->argb_count;
                int add = cnt; if (model->argb_count + add > AOB_MAX_ARGB) add = AOB_MAX_ARGB - model->argb_count;
                if (add > 0) model->node_argb_count[nd] += add;
            }
            int si = model->surface_count - 1;
            int vbase = (si >= 0 && si < AOB_MAX_SURFACES)
                        ? model->surf_vert_start[si] : -1;
            for (int i = 0; i < cnt && offset + 4 <= file_size; i++) {
                uint32_t col; memcpy(&col, data + offset, 4); offset += 4;
                if (i == 0 && si >= 0 && si < AOB_MAX_SURFACES)
                    model->surf_argb[si] = col;
                if (model->argb_count < AOB_MAX_ARGB)
                    model->argb_table[model->argb_count++] = col;
                if (vbase >= 0) {
                    int vi = vbase + i;
                    if (vi >= 0 && vi < AOB_MAX_VERTICES)
                        model->vert_argb[vi] = col;
                }
            }
            break;
        }

        case TAG('P','O','I','N'): {
            model->last_vert_start = model->vertex_count;
            int end_off;
            int max_verts = AOB_MAX_VERTICES - model->vertex_count;
            int n = parse_poin_verts(data, offset, file_size,
                                     &model->vertices[model->vertex_count], max_verts, &end_off);
            if (model->first_poin_count == 0 && n > 0) {     /* (874) */
                model->first_poin_start = model->vertex_count;
                model->first_poin_count = n;
            }
            model->vertex_count += n;
            offset = end_off;
            break;
        }

        case TAG('I','N','D', 0x04): {
            // IND\x04 is a container for surface sub-tags embedded inline.
            // The 2-byte field after the tag is a format descriptor;
            // skip it and search for known sub-tags (FILT, UVVE, POIN, etc.)
            // to find where the parseable sub-tag stream begins.
            int raw_start = offset + 2; // skip type field
            int sub_start = find_surf_subtag(data, raw_start, file_size);
            if (sub_start < 0) {
                // Fallback: scan for UVVE
                for (int i = raw_start; i < file_size - 4; i++) {
                    uint32_t t;
                    memcpy(&t, data + i, 4);
                    if (t == TAG('U','V','V','E') || t == TAG('P','O','I','N') ||
                        t == TAG('F','I','L','T') || t == TAG('T','E','X','T')) {
                        sub_start = i;
                        break;
                    }
                }
            }
            if (sub_start < 0) { offset = raw_start; break; }
            offset = parse_surf_subtags(data, sub_start, file_size, model, cur_obj_node);
            break;
        }

        /* (404) `COLA` und `UVAN` kannte dieser Lauf nicht und sprang
         * ueber sie hinweg -- zusammen die groessten ungelesenen Strecken im
         * ganzen `.AOB`-Korpus (1362 von 10 327 Dateien mussten deswegen
         * resynchronisieren, 2,8 % aller Bytes). Sie haben hier dasselbe
         * Format wie in `.ASW`; nachgerechnet an sechs Dateien aus vier
         * Archiven, die Rechnung endet jedes Mal genau auf der naechsten
         * Marke (`POIN` nach `COLA`, `ARGB` nach `UVAN`).
         *
         * Uebersprungen wird nur die richtige Laenge -- die Farbbank selbst
         * wird hier NICHT aufgehoben, anders als in `.ASW` (398). Wer sie
         * braucht, findet in `asw_loader.c` das Muster; ohne einen
         * Verbraucher waere sie hier nur Ballast, und das steht dabei, damit
         * die Zahl nicht fuer eine Wirkung gehalten wird. */
        case TAG('C','O','L','A'): {
            int next = aob_skip_cola(data, offset, file_size);
            if (next < 0) goto done;
            /* (1358) FUN_8c0bdd40 Fall 0x19: die Bank gehoert dem laufenden
             * Unterobjekt (+0x98), ihr Ziel ist dessen Farbfeld (+0x5c) --
             * hier der ARGB-Bereich desselben Knotens (1224). */
            {
                int nd = (cur_obj_node >= 0 && cur_obj_node < AOB_MAX_BONES) ? cur_obj_node + 1 : 0;
                aob_cola_add(model, data, offset, file_size, nd, 1);
            }
            offset = next;
            break;
        }
        case TAG('U','V','A','N'): {
            int next = aob_skip_uvan(data, offset, file_size);
            if (next < 0) goto done;
            aob_uvan_keep(model, data, offset, next, cur_obj_node);   /* (865) */
            offset = next;
            break;
        }

        case TAG('E','E','O','F'):
        case TAG('D','A','T','A'):
            g_walk_clean_end = 1;
            goto done;

        /* BWGT — ground truth (traced through the real engine's render
         * path, FUN_8c0bdd40/FUN_8c0105ac/FUN_8c0102d0, see aob_viewer's
         * aob_parser.c for the full derivation): NOT a skeleton bone-
         * weight table. It blends another vertex's own rigid POIN
         * position with BPNT ("bone point") positions, both independently
         * posed via their own run-length bone tables. Not applied here
         * (see aob_resolve_vertex_matrix's comment for why) — this just
         * walks the byte structure correctly to keep the tag stream
         * aligned, without storing anything (nothing reads vert_bones[]
         * anymore). */
        case TAG('B','W','G','T'): {
            /* (1234) stored now -- see AOBModel.bwgt_* */
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, file_size)) break;
            int vbase = model->last_vert_start, pbase = model->last_bpnt_start;
            for (uint16_t i = 0; i < cnt; i++) {
                uint16_t tgt = 0; float w0 = 0; uint16_t child_cnt = 0;
                if (!buf_read(&tgt, 2, 1, data, &offset, file_size)) break;
                if (!buf_read(&w0, 4, 1, data, &offset, file_size)) break;
                if (!buf_read(&child_cnt, 2, 1, data, &offset, file_size)) break;
                int e = (model->bwgt_count < AOB_MAX_BWGT) ? model->bwgt_count++ : -1;
                if (e >= 0) {
                    model->bwgt_target[e] = vbase + tgt;
                    model->bwgt_w0[e] = w0;
                    model->bwgt_ch_start[e] = model->bwgt_ch_count;
                    model->bwgt_ch_n[e] = 0;
                    if (vbase + tgt < AOB_MAX_VERTICES) model->vert_bwgt[vbase + tgt] = (uint16_t)(e + 1);
                }
                for (uint16_t j = 0; j < child_cnt; j++) {
                    uint16_t bp = 0; float w = 0;
                    if (!buf_read(&bp, 2, 1, data, &offset, file_size)) break;
                    if (!buf_read(&w, 4, 1, data, &offset, file_size)) break;
                    if (e >= 0 && model->bwgt_ch_count < AOB_MAX_BWGT_CH) {
                        model->bwgt_ch_bpnt[model->bwgt_ch_count] = pbase + bp;
                        model->bwgt_ch_w[model->bwgt_ch_count] = w;
                        model->bwgt_ch_count++;
                        model->bwgt_ch_n[e]++;
                    }
                }
            }
            break;
        }

        /* ── 27-entry SubObject dispatch additions ── ground truth citations
         * match aob_viewer's aob_parser.c (same tags, same byte formats). */
        case TAG('O','B','L','I'):
            offset = parse_obli_len(data, offset, file_size, model);
            break;

        case TAG('S','H','A','D'): {
            /* (869) FUN_8c0bdd40 Fall 3: u16, und wenn ungleich 0 die
             * Wurflaenge als u16 -- siehe AOBModel.shadow_len. */
            uint16_t flag = 0, len = 0;
            buf_read(&flag, 2, 1, data, &offset, file_size);
            if (flag != 0) buf_read(&len, 2, 1, data, &offset, file_size);
            if (flag != 0 && len != 0) {
                model->shadow_len  = len;
                model->shadow_node = cur_obj_node;
            }
            break;
        }

        case TAG('N','V','E','R'): {
            /* Vertex normals -- same stride-12 reader as POIN. Written onto
             * the POIN block just read (model->last_vert_start): measured over
             * a 400-file sample, 0 of 74 NVER blocks precede their own POIN,
             * so no deferral is needed. Keeps this parser in step with
             * aob_viewer's, which consumes them for real shading. */
            int end_off;
            int n = parse_poin_verts(data, offset, file_size, tmp_scratch,
                                     AOB_MAX_VERTICES, &end_off);
            /* (1182) and the table as the file has it -- see nver_tab */
            if (n > 0 && model->nver_count + n > model->nver_cap) {
                int cap = model->nver_cap ? model->nver_cap * 2 : 1024;
                while (cap < model->nver_count + n) cap *= 2;
                float *t = realloc(model->nver_tab, (size_t)cap * 3 * sizeof(float));
                if (t) { model->nver_tab = t; model->nver_cap = cap; }
            }
            if (model->nver_tab && model->nver_count + n <= model->nver_cap) {
                int nd = (cur_obj_node >= 0 && cur_obj_node < AOB_MAX_BONES) ? cur_obj_node + 1 : 0;
                if (model->node_nver_count[nd] == 0) model->node_nver_base[nd] = model->nver_count;
                model->node_nver_count[nd] += n;
            }
            if (model->nver_tab && model->nver_count + n <= model->nver_cap)
                for (int i = 0; i < n; i++) {
                    model->nver_tab[3 * model->nver_count + 0] = tmp_scratch[i].x;
                    model->nver_tab[3 * model->nver_count + 1] = tmp_scratch[i].y;
                    model->nver_tab[3 * model->nver_count + 2] = tmp_scratch[i].z;
                    model->nver_count++;
                }
            for (int i = 0; i < n; i++) {
                int vi = model->last_vert_start + i;
                if (vi < 0 || vi >= AOB_MAX_VERTICES) break;
                if (vi >= model->vertex_count) break;
                model->vert_normals[vi][0] = tmp_scratch[i].x;
                model->vert_normals[vi][1] = tmp_scratch[i].y;
                model->vert_normals[vi][2] = tmp_scratch[i].z;
            }
            offset = end_off;
            break;
        }

        case TAG('B','P','N','T'):
        case TAG('V','E','R','T'): {
            /* Bone points / collision-hull vertices — same reader as POIN,
             * but we don't consume the data (BWGT's BPNT-blend isn't applied
             * here, see aob_resolve_vertex_matrix's comment), only need to
             * stay aligned. */
            int end_off;
            int n = parse_poin_verts(data, offset, file_size, tmp_scratch, AOB_MAX_VERTICES, &end_off);
            if (tag == TAG('B','P','N','T')) {   /* (1234) keep the bone points */
                model->last_bpnt_start = model->bpnt_count;
                for (int k = 0; k < n && model->bpnt_count < AOB_MAX_BPNT; k++) {
                    model->bpnt[model->bpnt_count][0] = tmp_scratch[k].x;
                    model->bpnt[model->bpnt_count][1] = tmp_scratch[k].y;
                    model->bpnt[model->bpnt_count][2] = tmp_scratch[k].z;
                    model->bpnt_owner_bone[model->bpnt_count] = -1;
                    model->bpnt_count++;
                }
            }
            if (cur_hull >= 0) {   /* (1055) inside COLS: the hull's points */
                for (int k = 0; k < n && model->hull_nverts < AOB_MAX_HULL_VERTS; k++) {
                    model->hull_verts[model->hull_nverts][0] = tmp_scratch[k].x;
                    model->hull_verts[model->hull_nverts][1] = tmp_scratch[k].y;
                    model->hull_verts[model->hull_nverts][2] = tmp_scratch[k].z;
                    model->hull_nverts++;
                    model->hulls[cur_hull].nvert++;
                }
            }
            offset = end_off;
            break;
        }

        /* NOLK is handled separately above -- it is the OBLI assignment, not
         * a skip. NLNK/BLNK keep the same 4-bytes-per-entry shape. */
        case TAG('N','L','N','K'):
        case TAG('B','L','N','K'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            if (tag == TAG('B','L','N','K') && model->n_blnk_blocks < AOB_MAX_BLNK_BLOCKS) {   /* (1234) */
                int bb = model->n_blnk_blocks++;
                model->blnk_base[bb] = model->last_bpnt_start;
                int nr = 0;
                for (int i = 0; i < (int)cnt && offset + 4 * (i + 1) <= file_size; i++)
                    if (nr < AOB_MAX_LINK_RUNS) memcpy(&model->blnk_runs[bb][nr++], data + offset + 4 * i, 4);
                model->blnk_n_runs[bb] = nr;
            }
            offset += (int)cnt * 4;
            break;
        }

        case TAG('M','I','X','S'): {
            /* Vertex-Morph. Eigene Untertagschleife (NUMT/MELE/BMEL/MIXE),
             * Grundwahrheit `FUN_8c0bf1bc`, Untertabelle `0x8c13dd2c`.
             *
             * Bis (546) wurde dieser Block nur UEBERSPRUNGEN ("only length
             * matters"). Seit `.AMA` gelesen ist, steht fest, was er traegt:
             * die Ziel-Deltas, deren Gewichte die `.AMA` je Bild liefert
             * (siehe AOBModel.morph_* und `tools/mixs_ama_link.py`).
             *
             * Die Basis der Vertexindizes ist `model->last_vert_start`, der
             * Anfang des letzten POIN-Blocks VOR diesem MIXS -- gemessen an
             * der Ruhelage im MELE-Kopf, 6766 von 6766 Koepfen in 31 von 31
             * Bloecken. `morph_rest_mismatch` zaehlt jede Abweichung mit,
             * damit ein Modell, das die Regel bricht, sich meldet statt
             * still falsch zu morphen. */
            int mixs_base = model->last_vert_start;
            for (;;) {
                if (offset + 4 > file_size) break;
                uint32_t sub;
                memcpy(&sub, data + offset, 4);
                if (sub == TAG('M','I','X','E')) { offset += 4; break; }
                if (sub == TAG('N','U','M','T')) {
                    offset += 4;
                    uint16_t nt = 0;
                    if (!buf_read(&nt, 2, 1, data, &offset, file_size)) break;
                    if (nt <= AOB_MAX_MORPH_TARGETS) model->morph_target_count = (int)nt;
                } else if (sub == TAG('M','E','L','E') || sub == TAG('B','M','E','L')) {
                    /* `BMEL` ist der zweite Zielsatz, in 5 von 30 Dateien
                     * belegt (`JACK*`/`ANGELA`).  (1989) Er gilt den BPNT-
                     * Punkten: Ruhelage 48 von 48 gleich bpnt[Basis + Index]. */
                    int keep = (sub == TAG('M','E','L','E'));
                    offset += 4;
                    uint16_t ntop = 0;
                    if (!buf_read(&ntop, 2, 1, data, &offset, file_size)) break;
                    for (uint16_t i = 0; i < ntop && offset + 16 <= file_size; i++) {
                        uint16_t vidx = 0, subcount = 0;
                        float rest[3];
                        memcpy(&vidx, data + offset, 2);
                        memcpy(rest, data + offset + 2, 12);
                        memcpy(&subcount, data + offset + 14, 2);
                        offset += 16;
                        int gv = mixs_base + (int)vidx;
                        int gb = keep ? -1 : model->last_bpnt_start + (int)vidx;
                        if (gb >= 0 && gb < model->bpnt_count) {
                            void *q = realloc(model->morph_bp, (size_t)(model->morph_bp_count + 1) * sizeof *model->morph_bp);
                            if (q) {
                                model->morph_bp = q;
                                model->morph_bp[model->morph_bp_count].bp = gb;
                                memcpy(model->morph_bp[model->morph_bp_count++].rest, model->bpnt[gb], sizeof rest);
                            } else gb = -1;
                        } else gb = -1;
                        if (keep && gv >= 0 && gv < model->vertex_count &&
                            morph_reserve_vert(model, model->morph_vert_count + 1)) {
                            const AOBVertex *bv = &model->vertices[gv];
                            float dx = rest[0] - bv->x, dy = rest[1] - bv->y,
                                  dz = rest[2] - bv->z;
                            if (dx*dx + dy*dy + dz*dz > 1e-4f) model->morph_rest_mismatch++;
                            int mv = model->morph_vert_count++;
                            model->morph_vert[mv] = (uint16_t)gv;
                            model->morph_vert_rest[mv][0] = rest[0];
                            model->morph_vert_rest[mv][1] = rest[1];
                            model->morph_vert_rest[mv][2] = rest[2];
                        } else if (keep) {
                            model->morph_rest_mismatch++;
                        }
                        for (uint16_t k = 0; k < subcount && offset + 14 <= file_size; k++) {
                            uint16_t tgt = 0;
                            float d[3];
                            memcpy(&tgt, data + offset, 2);
                            memcpy(d, data + offset + 2, 12);
                            offset += 14;
                            if (!keep) {
                                if (gb < 0 || tgt >= (uint16_t)model->morph_target_count) continue;
                                void *q = realloc(model->morph_bpd, (size_t)(model->morph_bpd_count + 1) * sizeof *model->morph_bpd);
                                if (!q) continue;
                                model->morph_bpd = q;
                                model->morph_bpd[model->morph_bpd_count].bp = gb;
                                model->morph_bpd[model->morph_bpd_count].target = tgt;
                                memcpy(model->morph_bpd[model->morph_bpd_count++].d, d, sizeof d);
                                continue;
                            }
                            if (gv < 0 || gv >= model->vertex_count) continue;
                            if (tgt >= (uint16_t)model->morph_target_count) continue;
                            if (!morph_reserve_delta(model, model->morph_delta_count + 1)) continue;
                            int md = model->morph_delta_count++;
                            model->morph_delta_vert[md]   = (uint16_t)gv;
                            model->morph_delta_target[md] = tgt;
                            model->morph_delta_xyz[md][0] = d[0];
                            model->morph_delta_xyz[md][1] = d[1];
                            model->morph_delta_xyz[md][2] = d[2];
                        }
                    }
                } else {
                    /* Unrecognized MIXS sub-tag: bail to the outer fallback scan. */
                    break;
                }
            }
            break;
        }

        case TAG('C','2','N','I'):
        case TAG('N','2','C','I'):
        case TAG('O','B','J','E'):
        case TAG('V','A','L','P'):
            break;

        /* Collision-hull sub-format: COLS(marker+2) -> NODE(id,2) ->
         * VERT(handled above) -> FACE(u16 count + count*6, 3 u16 indices
         * per triangle) -> COLE(terminator). COLO is a bare terminator
         * variant seen once. */
        case TAG('C','O','L','S'): {
            uint16_t cf = 0;
            model->row_count++;   /* (1606) COLS belegt eine Zeile der Reihe */
            if (buf_read(&cf, 2, 1, data, &offset, file_size)) model->col_flags |= cf;
            /* (1055) open a hull record */
            cur_hull = -1;
            if (model->hull_count < AOB_MAX_HULLS) {
                cur_hull = model->hull_count++;
                model->hulls[cur_hull].flags = cf;
                model->hulls[cur_hull].node  = 0;
                model->hulls[cur_hull].vert0 = model->hull_nverts;
                model->hulls[cur_hull].nvert = 0;
                model->hulls[cur_hull].tri0  = model->hull_ntris;
                model->hulls[cur_hull].ntri  = 0;
            }
            break;
        }

        case TAG('N','O','D','E'): {
            /* Shared between COLS and PSYS -- a bare u16 either way; only an
             * open emitter keeps it. */
            uint16_t v = 0;
            if (buf_read(&v, 2, 1, data, &offset, file_size) && cur_emitter)
                cur_emitter->node = v;
            if (cur_hull >= 0) model->hulls[cur_hull].node = v;   /* (1055) */
            break;
        }

        case TAG('F','A','C','E'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            int face_start = offset;
            if (cur_hull >= 0) {   /* (1055) keep the hull's triangles */
                for (int k = 0; k < cnt && model->hull_ntris < AOB_MAX_HULL_TRIS; k++) {
                    uint16_t t3[3];
                    if (!buf_read(t3, 2, 3, data, &offset, file_size)) break;
                    memcpy(model->hull_tris[model->hull_ntris++], t3, sizeof t3);
                    model->hulls[cur_hull].ntri++;
                }
                offset = face_start + (int)cnt * 6;
            } else offset += (int)cnt * 6;
            break;
        }

        case TAG('C','O','L','E'):
        case TAG('C','O','L','O'):
            cur_hull = -1;
            break;

        /* Particle-effect emitter sub-format: PSYS/PSYE bare markers, PPAR
         * fixed 188-byte parameter struct, POBJ a TEXT-style u16-length
         * name (the particle sprite/texture). */
        case TAG('P','S','Y','S'):
            model->row_count++;   /* (1606) */
            /* Opens an emitter. The NAME that follows is what API[408]/[409]
             * match on, so the block is tracked instead of skipped. */
            if (model->emitter_count < AOB_MAX_EMITTERS) {
                cur_emitter = &model->emitters[model->emitter_count++];
                memset(cur_emitter, 0, sizeof(*cur_emitter));
            } else {
                cur_emitter = NULL;
            }
            break;

        case TAG('P','S','Y','E'):
            cur_emitter = NULL;
            break;

        case TAG('P','P','A','R'): {
            /* 47 u32 in a fixed, NON-ascending order -- see k_ppar_order. */
            for (int i = 0; i < 47; i++) {
                uint32_t v = 0;
                if (!buf_read(&v, 4, 1, data, &offset, file_size)) break;
                if (!cur_emitter) continue;
                int off = k_ppar_order[i];
                int idx = (off < 0 ? -off : off) / 4;
                if (idx < 0 || idx >= AOB_PPAR_WORDS) continue;
                cur_emitter->params[idx]     = (off < 0) ? (uint32_t)(v != 0) : v;
                cur_emitter->params_set[idx] = 1;
            }
            break;
        }

        case TAG('P','O','B','J'):
        case TAG('U','S','R','N'): {
            uint16_t len = 0;
            buf_read(&len, 2, 1, data, &offset, file_size);
            /* POBJ names the particle's own object; USRN is authoring
             * metadata and stays skipped. */
            if (tag == TAG('P','O','B','J') && cur_emitter && len > 0 &&
                offset + len <= file_size) {
                int keep = len < (int)sizeof(cur_emitter->sprite)
                         ? len : (int)sizeof(cur_emitter->sprite) - 1;
                memcpy(cur_emitter->sprite, data + offset, (size_t)keep);
                cur_emitter->sprite[keep] = '\0';
            }
            offset += len;
            break;
        }

        /* The old ENVM case here consumed its byte and threw the value away,
         * with no ENVS at all -- see the real handler earlier in this switch. */

        case TAG('E','O','F','_'):
            break;

        // BONE section marker — no payload
        case TAG('B','O','N','E'): {
            break;
        }

        // Animation tags — recognized but not yet parsed (stub)
        case TAG('M','A','N','I'):
        case TAG('A','N','I','M'):
        case TAG('L','O','O','P'): {
            char t[5] = { (char)(tag), (char)(tag>>8), (char)(tag>>16), (char)(tag>>24), 0 };
            fprintf(stderr, "[aob] animation tag '%.4s' at offset %d (unhandled)\n", t, offset - 4);
            // Skip to next known tag
            int next = find_known_tag(data, offset, file_size);
            if (next > offset) offset = next;
            break;
        }

        default: {
            int next = find_known_tag(data, offset, file_size);
            if (next > offset) {
                walk_note_resync(data, offset, next);
                offset = next;
            }
            break;
        }
        }
    }

done:
    if (offset > g_walk_end_off) g_walk_end_off = offset;
    // Rebase SIND's raw (object-local) vertex indices into global
    // model->indices[] slots, now that the whole file — and so every SIND
    // block's "vertex_count at parse time" base — is known. See
    // AOBModel.sind_block_*'s comment and parse_sind_points() for why this
    // can't be done inline (SIND commonly precedes its own object's POIN).
    /* (926) ALPA des Unterobjekts auf seine Oberflaechen */
    for (int si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        int ni = model->surf_obj_node[si];
        model->surf_alpha_cut[si] = (ni >= 0 && ni < AOB_MAX_BONES) ? model->node_alpha_cut[ni] : 0;
    }
    for (int b = 0; b < model->n_sind_blocks; b++) {
        int start     = model->sind_block_idx_start[b];
        int base      = model->sind_block_vert_base[b];
        int uv_base   = model->sind_block_uv_base[b];
        int argb_base = model->sind_block_argb_base[b];
        int nver_base = model->sind_block_nver_base[b];   /* (1182) */
        int cnt       = model->sind_block_count[b];
        for (int k = 0; k < cnt; k++) {
            int ii = start + k;
            if (ii < 0 || ii >= AOB_MAX_INDICES) continue;
            model->indices[ii] = (uint16_t)(model->indices[ii] + base);
            /* Same rebase for the UV index, clamped rather than trusted --
             * a stray index would otherwise sample a neighbouring object's
             * UVs and put a gun texture on someone's face. */
            int ui = (int)model->uv_indices[ii] + uv_base;
            model->uv_indices[ii] = (uint16_t)((ui >= 0 && ui < model->uv_count) ? ui : 0);
            /* ...and the colour index. Unlike the UV case this is NOT
             * clamped to 0: an out-of-range colour index means the file has
             * no ARGB data backing that corner (collision meshes such as
             * All_Coll_* carry argb_idx values with an empty ARGB table),
             * and inventing argb_table[0] there would paint real geometry a
             * colour the file never specified. AOB_ARGB_NONE sends the draw
             * sites to the per-surface fallback instead. Measured on a real
             * level load: every ordinary model rebases with ZERO
             * out-of-range corners; only the collision meshes hit this. */
            {   /* (1182) the corner's normal entry, +1 (0 = none): only for a
                 * corner of an object that carries NVER, within its count */
                int nd = model->sind_block_node[b], raw = (int)model->nrm_indices[ii], nk = -1;
                if (nd >= 0 && nd <= AOB_MAX_BONES && model->node_nver_count[nd] > 0 &&
                    raw < model->node_nver_count[nd])
                    nk = model->node_nver_base[nd] + raw;
                (void)nver_base;
                model->nrm_indices[ii] = (uint16_t)((nk >= 0 && nk < model->nver_count && nk < 0xFFFF) ? nk + 1 : 0);
            }
            static int argb_own = -1;
            if (argb_own < 0) { const char *e = getenv("HH_ARGB_OWN"); argb_own = !(e && e[0] == '0'); }
            int ci;
            if (argb_own) {   /* (1224) only within the owning object's own ARGB */
                int nd = model->sind_block_node[b], raw = (int)model->argb_indices[ii];
                ci = (nd >= 0 && nd <= AOB_MAX_BONES && raw < model->node_argb_count[nd])
                     ? model->node_argb_base[nd] + raw : -1;
            } else ci = (int)model->argb_indices[ii] + argb_base;
            model->argb_indices[ii] =
                (ci >= 0 && ci < model->argb_count) ? (uint16_t)ci : AOB_ARGB_NONE;
        }
    }

    // Resolve LINK's run-length bone tables into per-vertex vert_owner_bone[],
    // now that the whole file (and so every LINK block's own vertex range) is
    // known. See AOBModel.link_block_*'s comment for the ground truth.
    for (int b = 0; b < model->n_link_blocks; b++) {
        int cursor = 0;
        int base = model->link_block_base[b];
        for (int i = 0; i < model->link_block_n_runs[b]; i++) {
            uint32_t raw = model->link_block_runs[b][i];
            int slot = (int)(raw & 0xFFFF);
            int run_len = (int)((raw >> 16) & 0xFFFF);
            for (int j = 0; j < run_len; j++, cursor++) {
                int vi = base + cursor;
                if (vi >= 0 && vi < AOB_MAX_VERTICES) {
                    model->vert_owner_bone[vi] = slot;
                    model->vert_2d[vi] = model->link_block_2d[b];
                    model->vert_2dps[vi] = (int16_t)(model->link_block_2d[b] ? b + 1 : 0);
                }
            }
        }
    }

    /* (1234) BLNK runs -> bpnt_owner_bone[], exactly like LINK above */
    for (int b = 0; b < model->n_blnk_blocks; b++) {
        int cursor = 0, base = model->blnk_base[b];
        for (int i = 0; i < model->blnk_n_runs[b]; i++) {
            uint32_t raw = model->blnk_runs[b][i];
            int slot = (int)(raw & 0xFFFF), run_len = (int)((raw >> 16) & 0xFFFF);
            for (int j = 0; j < run_len; j++, cursor++)
                if (base + cursor >= 0 && base + cursor < model->bpnt_count)
                    model->bpnt_owner_bone[base + cursor] = (int16_t)slot;
        }
    }

    /* Resolve NOLK's (obli_idx, vertex_count) pairs into per-vertex
     * vert_obli[], the same way and for the same reason as the LINK pass
     * above. The index is LOCAL to the OBLI block of the same sub-object, so
     * it is rebased by the block's own obli_base -- a model with several
     * OBJS sub-objects accumulates all their records into one array here,
     * while the file numbers each from zero. */
    for (int b = 0; b < model->n_nolk_blocks; b++) {
        int cursor = 0;
        int base = model->nolk_block_base[b];
        int obase = model->nolk_block_obli_base[b];
        for (int i = 0; i < model->nolk_block_n_pairs[b]; i++) {
            int idx = obase + (int)model->nolk_block_pairs[b][i][0];
            int n   = (int)model->nolk_block_pairs[b][i][1];
            if (idx < 0 || idx >= model->n_obli) idx = -1;
            for (int j = 0; j < n; j++, cursor++) {
                int vi = base + cursor;
                if (vi >= 0 && vi < AOB_MAX_VERTICES)
                    model->vert_obli[vi] = (int16_t)idx;
            }
        }
    }

    /* (1185) ...and per NORMAL: the runs walk the owning object's NVER range */
    if (model->nver_count > 0) {
        int16_t *t = realloc(model->nver_obli, (size_t)model->nver_count * sizeof(int16_t));
        if (t) {
            model->nver_obli = t;
            for (int k = 0; k < model->nver_count; k++) t[k] = -1;
            for (int b = 0; b < model->n_nolk_blocks; b++) {
                int nd = model->nolk_block_node[b];
                if (nd < 0 || nd > AOB_MAX_BONES || model->node_nver_count[nd] <= 0) continue;
                int cursor = 0, nbase = model->node_nver_base[nd], ncount = model->node_nver_count[nd];
                int obase = model->nolk_block_obli_base[b];
                for (int i = 0; i < model->nolk_block_n_pairs[b]; i++) {
                    int idx = obase + (int)model->nolk_block_pairs[b][i][0];
                    int n   = (int)model->nolk_block_pairs[b][i][1];
                    if (idx < 0 || idx >= model->n_obli) idx = -1;
                    for (int j = 0; j < n; j++, cursor++)
                        if (cursor < ncount && nbase + cursor < model->nver_count)
                            t[nbase + cursor] = (int16_t)idx;
                }
            }
        }
    }

    // Compute world transforms from the scene-graph hierarchy
    aob_compute_world(model);

    if (model->vertex_count > 0 && model->index_count == 0) {
        for (int i = 0; i < model->vertex_count; i++)
            model->indices[model->index_count++] = i;
        for (int si = 0; si < model->surface_count; si++) {
            if (model->surf_idx_count[si] == 0)
                model->surf_idx_count[si] = model->index_count;
        }
    }

    // Compute bounding box from vertex data
    model->center[0] = model->center[1] = model->center[2] = 0;
    model->bbox_extent = 0;
    if (model->vertex_count > 0) {
        float min[3] = { 1e30f, 1e30f, 1e30f };
        float max[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < model->vertex_count; i++) {
            float x = model->vertices[i].x;
            float y = model->vertices[i].y;
            float z = model->vertices[i].z;
            if (x < min[0]) min[0] = x;
            if (x > max[0]) max[0] = x;
            if (y < min[1]) min[1] = y;
            if (y > max[1]) max[1] = y;
            if (z < min[2]) min[2] = z;
            if (z > max[2]) max[2] = z;
        }
        model->center[0] = (min[0] + max[0]) * 0.5f;
        model->center[1] = (min[1] + max[1]) * 0.5f;
        model->center[2] = (min[2] + max[2]) * 0.5f;
        float dx = max[0] - min[0];
        float dy = max[1] - min[1];
        float dz = max[2] - min[2];
        model->bbox_extent = dx > dy ? (dx > dz ? dx : dz) : (dy > dz ? dy : dz);
        if (model->bbox_extent < 0.001f) model->bbox_extent = 1.0f;
    }

    /* CHEAPSHADOW surfaces are shadow INPUT, not geometry to draw.
     *
     * Ground truth, the ROM's own strings: "vertices in cheap shadow point
     * buffer > CHEAPSHADOW_POINT_BUFFER_SIZE" (0x8c13dd06) shows the engine
     * gathers these vertices into a dedicated buffer to project them, and
     * "MISC OPTIONS MENU:CHEAPSHADOW SEGMENTS; 2:" (0x8c13681c) gives the
     * subsystem a debug-menu tunable. Nothing draws them in place.
     *
     * This port drew them as ordinary opaque bodywork, which is what put a
     * flat bike-shaped orange silhouette through the middle of BIKEJACK.AOB
     * from every angle -- isolated with `aob_preview --surf 31`. 22 models
     * carry such a surface (CheapShadow, CHEAPSHADOW_BIKE,
     * CHEAPSHADOW_Angela, CHEAPSHADOW_GREYWOLF), so this was never
     * bike-specific.
     *
     * Hidden rather than deleted, and hidden HERE rather than in the render
     * loops: there are three of those, and putting a rule in one of them is
     * exactly how SLEN ended up half-applied (todo.md (105)). When a real
     * shadow projector exists it wants this geometry, so it stays parsed.
     *
     * SUBSTRING, not prefix -- corrected 2026-08-12, todo.md (186). The
     * comment above already counted 22 models and already listed
     * "CheapShadow" among the spellings, but the test was
     * strncasecmp(..., "CHEAPSHADOW", 11), which only catches a name that
     * *starts* with it. The real name on Jack is `All_CheapShadow` ("All_" is
     * his own surface-namespace prefix), so the four models the player looks
     * at most -- JACK, JACKACTIONOUTFIT, JACKHALFACTION, JACK_WET -- kept
     * drawing their shadow silhouette as solid geometry, the exact defect this
     * block was written to fix on BIKEJACK. Counted over all 10443 .AOB files:
     * 18 prefix hits (CHEAPSHADOW_BIKE/_Angela/_GREYWOLF) plus 4 non-prefix
     * (All_CheapShadow) = the 22 the comment claimed. Substring is safe here
     * because those four names are the complete set: every name containing
     * "cheapshadow" in the whole corpus is a shadow object. */
    for (int si = 0; si < model->surface_count; si++) {
        int ni = model->surf_obj_node[si];
        if (ni < 0 || ni >= model->node_count) continue;
        if (strcasestr(model->nodes[ni].name, "CHEAPSHADOW") != NULL)
            model->surf_visible[si] = 0;
        /* (869) Das Schattennetz nach der ROM-Regel: die Flaechen des
         * SHAD-Unterobjekts. Im Korpus deckungsgleich mit der Namensregel
         * oben (22 SHAD-Tags, 22 CHEAPSHADOW-Unterobjekte). */
        if (model->shadow_len > 0 && ni == model->shadow_node)
            model->surf_shadow[si] = 1;
    }

    const char *slash = strrchr(dbgname, '\\');
    const char *fname = slash ? slash + 1 : dbgname;
    fprintf(stderr, "[aob] loaded %s vc=%d ic=%d uv=%d sc=%d bc=%d\n",
            fname, model->vertex_count, model->index_count,
            model->uv_count, model->surface_count, model->node_count);

    /* (405) Hier stand `return model->vertex_count > 0;`. Der Rueckgabewert
     * hiess damit "hat Geometrie", waehrend jede Aufrufstelle ihn als
     * "geladen" las -- und 116 der 10 443 `.AOB` im Korpus haben gar keine
     * Geometrie: Lichter (`GRENADEEXPLOSIONLIGHT`, `JACKFIRELIGHT`),
     * FX-Ziele (`VRRANGE09_SEARCHLIGHT_TARGET`), alle 140-357 Byte gross.
     * Sie parsen sauber -- der Korpuslauf aus (404) belegt das: 0
     * uebersprungene Bytes -- und tragen `LGTS`-Lichter und `ASLF`-
     * Skriptlisten, die so verlorengingen.
     *
     * Dass das ein Problem ist, war an EINER Stelle schon bemerkt: der
     * Lichtleser in `asb_api.c` umgeht `aob_load()` und scannt die Datei
     * byteweise nach `LGTS`, mit dem Kommentar "the full model loader has
     * nothing to build and rejects them". Diese Handumgehung galt fuer eine
     * API; die anderen 115 Dateien hatte niemand.
     *
     * Der Rueckgabewert heisst jetzt "geparst". Wer Geometrie braucht,
     * fragt `vertex_count > 0` -- das taten `asw_loader.c` (3 Stellen),
     * `asb_api.c` und `aob_preview` ohnehin schon ausdruecklich, und
     * `hud_radar.c`/`hud_sprite.c` tun es seit dieser Runde. */
    g_load_parsed++;
    if (model->vertex_count == 0) {
        g_load_empty++;
        if (model->light_count > 0)  g_load_empty_lights++;
        if (model->script_count > 0) g_load_empty_scripts++;
    }
    return 1;
}

void aob_load_stats(int *parsed, int *empty, int *empty_lights, int *empty_scripts)
{
    if (parsed)        *parsed        = g_load_parsed;
    if (empty)         *empty         = g_load_empty;
    if (empty_lights)  *empty_lights  = g_load_empty_lights;
    if (empty_scripts) *empty_scripts = g_load_empty_scripts;
}

/* (406) Ein Ruecksprung mit Schweigepflicht.
 *
 * `asw_loader.c` versucht fuer jedes INMA/INOB-Prop `OBJECT\<NAME>.AOB` zu
 * laden. Gemessen ueber alle 81 cd1-Archive: **7599 Versuche, 0 Treffer**,
 * und keiner der 3666 verschiedenen gesuchten Namen kommt unter den 1504
 * `.AOB`-Dateinamen des Korpus vor. Der Weg ist tot -- aber er hat 7599
 * Fehlerzeilen gedruckt, und die haben schon einmal eine Untersuchung in die
 * falsche Richtung geschickt (siehe todo (406)).
 *
 * Der Versuch bleibt stehen, weil ihn zu entfernen eine eigene Entscheidung
 * waere; die Meldung wird an diesen Stellen unterdrueckt und stattdessen je
 * Level EINMAL gezaehlt. */
static int g_aob_quiet;

int aob_load_quiet(const char *path, AOBModel *model)
{
    g_aob_quiet = 1;
    int r = aob_load(path, model);
    g_aob_quiet = 0;
    return r;
}

int aob_load(const char *path, AOBModel *model)
{
    if (!game_ahf_find_entry(path)) {
        if (!g_aob_quiet)
            fprintf(stderr, "[aob] not found: %s\n", path);
        memset(model, 0, sizeof(*model));
        return 0;
    }
    int file_size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || file_size < 8) {
        fprintf(stderr, "[aob] bad data for: %s\n", path);
        memset(model, 0, sizeof(*model));
        return 0;
    }
    int ok = aob_load_data(data, file_size, path, model);
    if (ok) aob_report_emitters(model, path);
    return ok;
}

int aob_emitter_world(const AOBModel *model, const char *name, float out[12])
{
    if (!model || !name || !name[0]) return 0;
    for (int i = 0; i < model->emitter_count; i++) {
        const AobEmitter *e = &model->emitters[i];
        if (strcasecmp(e->name, name) != 0) continue;
        int ni = (e->node >= 0 && e->node < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[e->node] : -1;
        if (ni < 0 || ni >= model->node_count) return 0;
        if (e->have_matrix) mul_3x4(out, e->matrix, model->nodes[ni].world_matrix);
        else memcpy(out, model->nodes[ni].world_matrix, 12 * sizeof(float));
        return 1;
    }
    return 0;
}

/* One line per model that carries emitters, gated on HH_PSYS_DEBUG so a normal
 * run stays quiet. Used to validate the PSYS walk over the whole corpus. */
void aob_report_emitters(const AOBModel *model, const char *path)
{
    if (!model || model->emitter_count <= 0 || !getenv("HH_PSYS_DEBUG")) return;
    int named = 0, sprited = 0, ppar = 0;
    for (int i = 0; i < model->emitter_count; i++) {
        if (model->emitters[i].name[0])   named++;
        if (model->emitters[i].sprite[0]) sprited++;
        for (int k = 0; k < AOB_PPAR_WORDS; k++)
            if (model->emitters[i].params_set[k]) { ppar++; break; }
    }
    fprintf(stderr, "[psys] %s: %d emitter(s), named=%d sprite=%d ppar=%d  first='%s'/'%s'\n",
            path ? path : "?", model->emitter_count, named, sprited, ppar,
            model->emitters[0].name, model->emitters[0].sprite);
}

/* (845) An AOB already in memory -- an entry of an archive other than the
 * level's (the pause menu's HIGHPOLY preview). */
int aob_load_mem(const uint8_t *data, int size, const char *name, AOBModel *model)
{
    if (!data || size <= 0) return 0;
    return aob_load_data(data, size, name, model);
}

/* (1221)-(1224), (1227) HH_AOB_SUM: what the parser KEPT, per array, as a
 * count + FNV-1a in file order -- compared by recomp's BENCH_AOB/BENCH_ASW
 * trace against the bytes the ROM loader reads (recomp/aob_cmp.py).
 * Streaming: several models (an .ASW's objects) accumulate in file order. */
#define HH_FNV(hh, p, nb) do { const uint8_t *q_ = (const uint8_t *)(p); for (size_t k_ = 0; k_ < (size_t)(nb); k_++) { hh ^= q_[k_]; hh *= 16777619u; } } while (0)
void aob_sum_init(AobSum *s) { for (int i = 0; i < AOB_SUM_N; i++) { s->h[i] = 2166136261u; s->n[i] = 0; } }
void aob_sum_accum(AobSum *s, const AOBModel *model)
{
    for (int i = 0; i < model->vertex_count; i++) { HH_FNV(s->h[0], &model->vertices[i].x, 4); HH_FNV(s->h[0], &model->vertices[i].y, 4); HH_FNV(s->h[0], &model->vertices[i].z, 4); }
    s->n[0] += model->vertex_count * 12;
    for (int i = 0; i < model->uv_count; i++) { HH_FNV(s->h[1], &model->uvs[i].u, 4); HH_FNV(s->h[1], &model->uvs[i].v, 4); }
    s->n[1] += model->uv_count * 8;
    HH_FNV(s->h[2], model->argb_table, (size_t)model->argb_count * 4); s->n[2] += model->argb_count * 4;
    if (model->nver_tab) HH_FNV(s->h[3], model->nver_tab, (size_t)model->nver_count * 12);
    s->n[3] += model->nver_count * 12;
    /* (1222) every SIND corner as the renderer resolves it */
    for (int ii = 0; ii < model->index_count; ii++) {
        int v = model->indices[ii], u = model->uv_indices[ii];
        if (v < model->vertex_count) { HH_FNV(s->h[4], &model->vertices[v].x, 4); HH_FNV(s->h[4], &model->vertices[v].y, 4); HH_FNV(s->h[4], &model->vertices[v].z, 4); }
        else { uint8_t m = 0xEE; HH_FNV(s->h[4], &m, 1); }
        if (u < model->uv_count) { HH_FNV(s->h[4], &model->uvs[u].u, 4); HH_FNV(s->h[4], &model->uvs[u].v, 4); }
        else { uint8_t m = 0xEE; HH_FNV(s->h[4], &m, 1); }
        /* (1224) and its colour */
        int ci = model->argb_indices[ii];
        if (ci != AOB_ARGB_NONE && ci < model->argb_count) HH_FNV(s->h[7], &model->argb_table[ci], 4);
        else { uint8_t m = 0xEE; HH_FNV(s->h[7], &m, 1); }
    }
    s->n[4] += model->index_count; s->n[7] += model->index_count;
    /* (1223) node matrices (raw, node order) and emitter matrices */
    for (int i = 0; i < model->node_count; i++) if (model->nodes[i].has_matrix) { HH_FNV(s->h[5], model->nodes[i].local_matrix, 48); s->n[5] += 48; }
    for (int i = 0; i < model->emitter_count; i++) if (model->emitters[i].have_matrix) { HH_FNV(s->h[6], model->emitters[i].matrix, 48); s->n[6] += 48; }
}
#undef HH_FNV
void aob_sum_print(const AobSum *s, const char *name)
{
    printf("SUM %s POIN %ld %08x UVVE %ld %08x ARGB %ld %08x NVER %ld %08x ECKE %ld %08x 3DTM %ld %08x E3DT %ld %08x FARB %ld %08x\n", name,
           s->n[0], s->h[0], s->n[1], s->h[1], s->n[2], s->h[2], s->n[3], s->h[3],
           s->n[4], s->h[4], s->n[5], s->h[5], s->n[6], s->h[6], s->n[7], s->h[7]);
}

int aob_load_disk(const char *disk_path, AOBModel *model)
{
    FILE *f = hh_fopen(disk_path, "rb");
    if (!f) { memset(model, 0, sizeof(*model)); return 0; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 8 || n > (64 << 20)) { fclose(f); memset(model, 0, sizeof(*model)); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)n);
    if (!buf) { fclose(f); memset(model, 0, sizeof(*model)); return 0; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    int ok = (got == (size_t)n) ? aob_load_data(buf, (int)n, disk_path, model) : 0;
    /* (1221) HH_AOB_SUM: what the parser KEPT, per array, as count + FNV-1a
     * over the raw 32-bit words in file order -- compared by recomp's
     * BENCH_AOB trace against the bytes the ROM loader reads per tag. */
    if (ok && getenv("HH_AOB_SUM")) {
        if (getenv("HH_AOB_EMIT_SLOT")) {   /* (1225) emitters whose NODE differs as slot vs node index */
            int diff = 0, bad = 0;
            for (int i = 0; i < model->emitter_count; i++) {
                int nd = model->emitters[i].node;
                int sn = (nd >= 0 && nd < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[nd] : -1;
                if (sn < 0) bad++; else if (sn != nd) diff++;
            }
            if (model->emitter_count) printf("EMIT %s %d Emitter, Platz!=Index %d, Platz ohne Knoten %d\n", strrchr(disk_path, '/') ? strrchr(disk_path, '/') + 1 : disk_path, model->emitter_count, diff, bad);
        }
        AobSum sm; aob_sum_init(&sm); aob_sum_accum(&sm, model);
        const char *b = strrchr(disk_path, '/');
        aob_sum_print(&sm, b ? b + 1 : disk_path);
    }
    if (ok) aob_report_emitters(model, disk_path);
    if (!ok) memset(model, 0, sizeof(*model));
    free(buf);
    return ok;
}


/* Both matchers below compare CASE-INSENSITIVELY, and that is ground truth,
 * not convenience. `API[39]`/`set_submeshes_visible_by_tag` is `FUN_8c021be0`,
 * which walks the model's sub-object list and compares the script's tag against
 * each sub-object's name at `+0x90` using `FUN_8c0dd3a4` -- the engine's
 * case-insensitive strcmp (length check, then `'A'-'Z'` folded by `0x20` on
 * both sides). There is no case-sensitive name compare anywhere in the engine's
 * data path: 27 functions call `FUN_8c0dd3a4` directly, plus the generic
 * named-list lookup `FUN_8c0a1c68`.
 *
 * These two used `strcmp`/`strncmp` until 2026-08-12 (todo.md (186)), and the
 * divergence had already left marks in this repo: `game_main.c` and
 * `aob_viewer/main.c` each call the prefix matcher *twice per concept*, once
 * for `"Wp_"` and once for `"WP_"`, once for `"CheapShadow"` and once for
 * `"CHEAPSHADOW"` -- local workarounds for a comparison that should never have
 * cared. Counted over all 10443 shipped `.AOB` files: `Wp_` 322x, `WP_` 14x,
 * `CHEAPSHADOW` 18x, `CheapShadow` **0x**, `Flame` **0x** against `flame` 18x.
 * So two of those call sites were matching nothing at all.
 *
 * What this does NOT do is change what the game currently hides: every surface
 * whose spelling differs lives on an *enemy* model (the bikers' `flame`,
 * `DOCKWORKER*`'s `Black_guardian`), and the callers only ever pass Jack's
 * model. This is a divergence-and-dead-code fix, not a visual one -- the live
 * hazard is `api_039`, which feeds a *script-supplied* tag straight in, where a
 * case difference would silently no-op. (No shipped mismatch is demonstrable
 * there: API[39]'s real corpus tags are Adam's `Armor_*` submeshes and the
 * boss's model is not in the extracted asset tree.)
 *
 * Note `sdk/external/aob_viewer/aob_parser.c` already used `strncasecmp` here,
 * so the viewer -- this project's rendering oracle -- was right and the game
 * was wrong, which is the reverse of the usual direction. */
int aob_set_surface_visible_by_name(AOBModel *model, const char *name, int visible)
{
    int matched = 0;
    for (int si = 0; si < model->surface_count; si++) {
        int ni = model->surf_obj_node[si];
        if (ni < 0 || ni >= model->node_count) continue;
        if (strcasecmp(model->nodes[ni].name, name) != 0) continue;
        model->surf_visible[si] = visible ? 1 : 0;
        matched++;
    }
    return matched;
}

/* (1311) obj+0x1a4[FUN_8c0ca38c(model, name)] = alpha: the run-time ALPA
 * byte of one named sub-object, here on the shared model (stored as the
 * 255 - alpha "cut", see surf_alpha_cut).  Returns the surfaces matched. */
int aob_set_surface_alpha_by_name(AOBModel *model, const char *name, int alpha)
{
    int matched = 0;
    if (alpha < 0) alpha = 0;
    if (alpha > 255) alpha = 255;
    for (int si = 0; si < model->surface_count; si++) {
        int ni = model->surf_obj_node[si];
        if (ni < 0 || ni >= model->node_count) continue;
        if (strcasecmp(model->nodes[ni].name, name) != 0) continue;
        model->surf_alpha_cut[si] = (uint8_t)(255 - alpha);
        matched++;
    }
    return matched;
}

/* API[29]'s half of the pair: ask, don't set.  See aob_loader.h for the
 * ROM reading (FUN_8c0219d4 -> FUN_8c056848) this mirrors. */
int aob_find_surface_by_name(const AOBModel *model, const char *name)
{
    if (!model || !name || !*name) return -1;
    for (int si = 0; si < model->surface_count; si++) {
        int ni = model->surf_obj_node[si];
        if (ni < 0 || ni >= model->node_count) continue;
        if (strcasecmp(model->nodes[ni].name, name) == 0) return si;
    }
    return -1;
}

int aob_set_surfaces_visible_by_prefix(AOBModel *model, const char *prefix, int visible)
{
    int matched = 0;
    size_t plen = strlen(prefix);
    for (int si = 0; si < model->surface_count; si++) {
        int ni = model->surf_obj_node[si];
        if (ni < 0 || ni >= model->node_count) continue;
        if (strncasecmp(model->nodes[ni].name, prefix, plen) != 0) continue;
        model->surf_visible[si] = visible ? 1 : 0;
        matched++;
    }
    return matched;
}

int aob_bind_textures(AOBModel *model)
{
    int loaded = 0;
    for (int si = 0; si < model->surface_count; si++) {
        char tex_path[256];
        {   /* HH_TEX_BIND_TRACE=<Texturname>: Stand der Flaeche VOR dem Binden */
            const char *bt = getenv("HH_TEX_BIND_TRACE");
            if (bt && strcasecmp(bt, model->surf_texture[si]) == 0)
                fprintf(stderr, "[texbind] '%s' Flaeche %d vram vorher %08x\n", model->surf_texture[si], si, (unsigned)model->surf_vram[si]);
        }

        if (model->surf_texture[si][0] != '\0' && model->surf_vram[si] == 0) {
            snprintf(tex_path, sizeof(tex_path), "HEADHUNTER\\TEXTURE\\%s.PVR",
                     model->surf_texture[si]);
            uint32_t vram = kmyTextureLoadFromAhf(tex_path);
            {   const char *bt = getenv("HH_TEX_BIND_TRACE");
                if (bt && strcasecmp(bt, model->surf_texture[si]) == 0)
                    fprintf(stderr, "[texbind]   -> %08x (%s)\n", (unsigned)vram, game_ahf_entry_path(-1) ? game_ahf_entry_path(-1) : "-");
            }
            if (vram) {
                model->surf_vram[si] = vram;
                /* 0=opaque, 1=blend (ARGB4444), 2=punch-through (ARGB1555) */
                model->surf_has_alpha[si] = kmyTextureHasAlpha(vram)
                    ? (kmyTextureIsPunchThrough(vram) ? 2 : 1) : 0;
                loaded++;
            } else {
                /* HH_TEX_TRACE=1: a surface that will draw untextured (white) */
                static int tr = -1;
                if (tr < 0) tr = getenv("HH_TEX_TRACE") ? 1 : 0;
                if (tr) fprintf(stderr, "[aob] texture missing: '%s' for surface %d of '%s'\n",
                                tex_path, si, model->name[0] ? model->name : "?");
            }
        }

        /* The ENVM/ENVS reflection layer. Loaded so the second pass has its
         * texture the moment that pass exists; nothing samples it yet.
         *
         * Deliberately not behind the base-texture guards above: a surface
         * whose skin is already resident, or which has no skin at all, still
         * needs its reflection map. */
        if (model->surf_env_texture[si][0] != '\0' && model->surf_env_vram[si] == 0) {
            snprintf(tex_path, sizeof(tex_path), "HEADHUNTER\\TEXTURE\\%s.PVR",
                     model->surf_env_texture[si]);
            model->surf_env_vram[si] = kmyTextureLoadFromAhf(tex_path);
        }
    }

    /* Every frame of every TEXA animation, so switching frames at draw time is
     * just picking a handle. The texture cache dedups by archive entry, so a
     * frame that is also some surface's plain texture costs nothing extra. */
    for (int ai = 0; ai < model->texa_anim_count; ai++) {
        AOBTexAnim *a = &model->texa_anims[ai];
        for (int f = 0; f < a->frame_count; f++) {
            if (a->frame_vram[f] != 0 || a->frames[f][0] == '\0') continue;
            char tex_path[256];
            snprintf(tex_path, sizeof(tex_path), "HEADHUNTER\\TEXTURE\\%s.PVR",
                     a->frames[f]);
            a->frame_vram[f] = kmyTextureLoadFromAhf(tex_path);
            if (a->frame_vram[f]) loaded++;
        }
    }
    return loaded;
}

/* Which texture a surface shows this frame.
 *
 * Ground truth for the rate: FUN_8c0eab7e, the per-frame animation stepper
 * called from the frame function FUN_8c04dc12, sets a record's sequence cursor
 * to `global_frame_counter % seq_len` (the counter is `_DAT_8c14a218`; the
 * modulo is the same FUN_8c123c94 the Backdrop uses). So it is exactly one
 * sequence entry per rendered frame, and looping is the normal case -- which
 * also explains the block's trailing u16: it is the initial cursor, and it is
 * 0 in all 786 real blocks.
 *
 * Not modelled: that stepper also handles a finite play-count at record+0x12
 * (-1 = forever, N = play N more times, then park on the last entry). Nothing
 * in the file sets it -- the SURF reader passes param_4 = 0, which takes the
 * branch that never writes it -- so every surface animation here loops. */
/* The sequence position a TEXA surface is at right now.  Derived, not
 * accumulated: `texa_start` is the frame playback began and `texa_hold`
 * how many frames each step is held, so this cannot drift and needs no
 * per-frame update.  A paused surface returns the position it froze at.
 * See AOBModel's texa_* fields for the ROM derivation. */
/* (878) FUN_8c0ecbb4, Zweig "nicht Typ 4" mit [+0xc] != 0xffff, in
 * geschlossener Form. Je Zeichnung: cursor = pos; pos += 1; war cursor >=
 * len, dann cursor = pos = 0 und count -= 1, bei count == 0 cursor = pos =
 * len-1 fuer immer. Daraus: der erste Lauf zeigt pos0..len-1, danach je
 * Lauf len+1 Zeichnungen -- 0, 0, 1, ..., len-1 (der Ruecksprung zeigt 0,
 * die naechste Zeichnung noch einmal 0). `t` = Zeichnungen seit dem Start. */
static int texa_count_frame(long t, int pos0, int count, int len)
{
    if (len <= 0) return 0;
    if (count <= 0) return pos0 < len ? pos0 : len - 1;   /* [+0xc] = 0: steht */
    long l1 = (long)len - pos0;
    if (l1 < 0) l1 = 0;
    if (t < l1) return pos0 + (int)t;
    long k = (t - l1) / (len + 1), j = (t - l1) % (len + 1);
    if (k + 1 >= count) return len - 1;
    return j == 0 ? 0 : (int)(j - 1);
}

static float uvan_clock(void);
static uint32_t texa_now(void);
/* (1357) dieselbe Spielbild-Uhr (DAT_8c14a218) fuer die COLA-Zeitsteuerung */
uint32_t aob_game_clock(void) { return texa_now(); }

AobCola *aob_cola_add(AOBModel *model, const uint8_t *data, int offset, int end, int nd, int with_rows)
{
    if (!model || offset + 16 > end) return NULL;
    uint16_t hw[8];
    memcpy(hw, data + offset, 16);
    int A = hw[0], n = hw[1];
    if (A <= 0 || n <= 0) return NULL;
    long long tail = offset + 16LL + (long long)n * 6;
    long long bytes = (long long)(n + 1) * A * 4;
    if (tail + bytes > end) return NULL;
    if (model->cola_count >= model->cola_cap) {
        int cap = model->cola_cap ? model->cola_cap * 2 : 4;
        AobCola *nc = (AobCola *)realloc(model->colas, sizeof(AobCola) * (size_t)cap);
        if (!nc) return NULL;
        model->colas = nc; model->cola_cap = cap;
    }
    AobCola *c = &model->colas[model->cola_count];
    memset(c, 0, sizeof *c);
    c->nd = nd; c->width = A; c->states = n + 1; c->group = hw[6];
    c->n = n > 16 ? 16 : n;
    for (int q = 0; q < c->n; q++) {
        memcpy(&c->flag[q],  data + offset + 16 + q * 6,     2);
        memcpy(&c->trans[q], data + offset + 16 + q * 6 + 2, 2);
        memcpy(&c->dwell[q], data + offset + 16 + q * 6 + 4, 2);
    }
    if (hw[2]) model->cola_blend = 1;   /* (2100) */
    c->loop = hw[3] != 0; c->pp = hw[4] != 0; c->gated = hw[5] != 0;
    c->frame = hw[7]; c->cur = -1;
    if (with_rows) {
        c->rows = (uint32_t *)malloc((size_t)bytes);
        if (!c->rows) return NULL;
        memcpy(c->rows, data + tail, (size_t)bytes);
    }
    model->cola_count++;
    return c;
}

/* (882) Die Uhr der freien TEXA. FUN_8c0ecbb4 nimmt `DAT_8c14a218 mod
 * Laenge`, und DAT_8c14a218 steigt einmal je DC-Spielbild (FUN_8c04d830),
 * also 30/s bei 60 Hz. Bisher stand hier kmyGetFrameCount() -- gezeichnete
 * Bilder, bei 60 Bildern/s doppelt so schnell. Werkzeuge ohne Logikschleife
 * treiben den Spielbildzaehler nicht; dort bleibt der Renderzaehler. */
static uint32_t texa_now(void)
{
    static int off = -1;   /* HH_TEXA_RENDER_CLOCK=1: Kontrollarm, alte Uhr */
    if (off < 0) { const char *e = getenv("HH_TEXA_RENDER_CLOCK"); off = (e && e[0] == '1'); }
    if (!off && video_frames_driven()) {
        /* (1904) DAT_8c14a218 is stepped by the level tick (0x8c04da76, only
         * with bit 1 of the mode's flags), by the pause menu (0x8c087e48) and
         * by the Game Over screen (0x8c07334a, which puts it back on leaving,
         * 0x8c07368a; the pause menu's own way back is video_clock_set()).
         * So a video call, a choice menu, the locks, the bank puzzle, the VR
         * menu and a licence result hold every colour bank, TEXA and light
         * still.  HH_GAME_CLOCK_OLD=1 = alt (runs always). */
        static uint32_t clock, last, over_from; static int init, over, old = -1;
        if (old < 0) { const char *e = getenv("HH_GAME_CLOCK_OLD"); old = (e && e[0] == '1'); }
        uint32_t f = (uint32_t)video_frames();
        if (old) return f;
        if (!init) { init = 1; clock = last = f; }
        int mode = game_mode_get();
        int step = (int)(f - last); last = f;
        if (over && mode != 0x1c) { over = 0; clock = over_from; }
        if (!over && mode == 0x1c) { over = 1; over_from = clock; }
        if (step < 0) clock += (uint32_t)step;               /* the pause menu closed */
        else if (mode == 2 || mode == 0x1c || ((game_mode_tick_flags(mode) & 2) && !bankhack_ui_is_open()))
            clock += (uint32_t)step;
        static int tr = -1, said = -99;
        if (tr < 0) tr = getenv("HH_GAME_CLOCK_TRACE") != NULL;
        if (tr && mode != said) { said = mode; fprintf(stderr, "[uhr] Modus %d: Spieluhr %u, Bilder %u\n", mode, clock, f); }
        return clock;
    }
    return kmyGetFrameCount();
}

/* (904) Partikelzeichner FUN_8c0cb494: Position +0x16 je TEXA-Satz des
 * Partikelmodells, je Partikel gesetzt. -1 = keine Vorgabe. Die Textur
 * wird beim Einreichen gewaehlt, also wirkt die Vorgabe genau fuer die
 * Streifen, die zwischen Setzen und Zuruecksetzen eingereicht werden. */
static int g_texa_force = -1;
void aob_texa_force_pos(int pos) { g_texa_force = pos; }

int aob_texa_first_len(const AOBModel *model)
{
    if (!model) return 0;
    for (int si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        int ai = model->surf_texa[si];
        if (ai >= 0 && ai < model->texa_anim_count) return model->texa_anims[ai].seq_len;
    }
    return 0;
}

static int texa_seq_pos(const AOBModel *model, int si, const AOBTexAnim *a)
{
    if (a->seq_len <= 0) return 0;
    if (g_texa_force >= 0) return g_texa_force >= a->seq_len ? a->seq_len - 1 : g_texa_force;
    /* (872) Typ 4 (Flag 1) laeuft NICHT: `FUN_8c0ecbb4` nimmt den Waehler
     * [+8] und kappt ihn auf Laenge-1. Bisher lief hier jede TEXA frei --
     * die Hondas wechselten staendig die Farbe, Tuerleuchten blinkten. */
    if (a->flag == 0 && model->texa_counted[si]) {          /* (878) */
        long t = (long)(uvan_clock() - model->texa_cstart[si]);
        if (t < 0) t = 0;
        int p = texa_count_frame(t, model->texa_index[si], model->texa_rep[si], a->seq_len);
        if (p >= a->seq_len) p = a->seq_len - 1;
        static int tr = -1; static uint32_t last = 0;
        if (tr < 0) tr = getenv("HH_TEXA_COUNT_TRACE") ? 1 : 0;
        if (tr && kmyGetFrameCount() / 60 != last) { last = kmyGetFrameCount() / 60;
            fprintf(stderr, "[texa] Bild %u Flaeche %d Takt %ld Position %d/%d Rahmen %d\n",
                    kmyGetFrameCount(), si, t, p, a->seq_len, a->seq[p]); }
        return p;
    }
    static int idx_off = -1;
    if (idx_off < 0) { const char *e = getenv("HH_TEXA_INDEX_OFF"); idx_off = (e && e[0] == '1'); }
    if (a->flag == 1 && !idx_off) {
        int idx = model->texa_index[si];
        return idx >= a->seq_len ? a->seq_len - 1 : idx;
    }
    if (model->texa_paused[si]) return model->texa_paused_pos[si] % a->seq_len;

    uint32_t hold  = model->texa_hold[si] ? model->texa_hold[si] : 1u;
    uint32_t now   = texa_now();
    uint32_t start = model->texa_start[si];
    uint32_t steps = (now - start) / hold;      /* wraps with the counter */
    return (int)(steps % (uint32_t)a->seq_len);
}

/* The surface's current sequence position and the frame index it selects,
 * or -1 when it has no animation.  Exists so the playback state can be
 * observed directly: the resolved texture id is a poor witness, since a
 * long sequence commonly maps many consecutive steps onto the same few
 * frames. */
/* Steps taken since playback began, WITHOUT the sequence wrap.  The
 * wrapped position is a bad witness for "is the hold delay honoured":
 * this port's first two attempts at that control both landed on an exact
 * multiple of the sequence length and read as "did not move at all". */
int aob_texa_steps(const AOBModel *model, int si)
{
    if (!model || si < 0 || si >= model->surface_count) return -1;
    if (model->surf_texa[si] < 0) return -1;
    if (model->texa_paused[si]) return -1;
    uint32_t hold = model->texa_hold[si] ? model->texa_hold[si] : 1u;
    return (int)((texa_now() - model->texa_start[si]) / hold);
}

int aob_texa_position(const AOBModel *model, int si, int *out_frame)
{
    if (!model || si < 0 || si >= model->surface_count) return -1;
    int ai = model->surf_texa[si];
    if (ai < 0 || ai >= model->texa_anim_count) return -1;
    const AOBTexAnim *a = &model->texa_anims[ai];
    if (a->seq_len <= 0) return -1;
    int pos = texa_seq_pos(model, si, a);
    if (out_frame) *out_frame = a->seq[pos];
    return pos;
}

uint32_t aob_surf_vram_now(const AOBModel *model, int si)
{
    if (si < 0 || si >= model->surface_count) return 0;
    int ai = model->surf_texa[si];
    if (ai >= 0 && ai < model->texa_anim_count) {
        const AOBTexAnim *a = &model->texa_anims[ai];
        if (a->seq_len > 0 && a->frame_count > 0) {
            int fi = a->seq[texa_seq_pos(model, si, a)];
            if (fi >= 0 && fi < a->frame_count && a->frame_vram[fi])
                return a->frame_vram[fi];
        }
    }
    return model->surf_vram[si];
}

/* FUN_8c113016: clear the pause byte, zero the position and the tick
 * accumulator, store the hold delay -- for every animated surface of the
 * model, which is what the DC's walk over all sub-objects amounts to. */
void aob_texa_play(AOBModel *model, int hold_delay)
{
    if (!model) return;
    uint16_t hold = (hold_delay > 0 && hold_delay < 0xffff)
                  ? (uint16_t)hold_delay : 1;
    uint32_t now = texa_now();
    for (int si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        if (model->surf_texa[si] < 0) continue;
        model->texa_paused[si]     = 0;
        model->texa_paused_pos[si] = 0;
        model->texa_hold[si]       = hold;
        model->texa_start[si]      = now;
    }
}

/* FUN_8c112fc4: set the pause byte.  The position is captured here so the
 * surface freezes on the frame it is actually showing. */
void aob_texa_count_play(AOBModel *model, int n)
{
    static int off = -1;   /* HH_TEXA_COUNT_OFF=1: Kontrollarm, API[42] wirkungslos */
    if (off < 0) { const char *e = getenv("HH_TEXA_COUNT_OFF"); off = (e && e[0] == '1'); }
    if (!model || off) return;
    float now = uvan_clock();
    for (int si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        if (model->surf_texa[si] < 0) continue;
        if (n != 0) { model->texa_index[si] = 0; model->texa_rep[si] = n; }
        else        { model->texa_rep[si] = 1; }
        model->texa_counted[si] = 1;
        model->texa_cstart[si]  = now;
        if (getenv("HH_TEXA_COUNT_TRACE")) {
            const AOBTexAnim *ta = &model->texa_anims[model->surf_texa[si]];
            fprintf(stderr, "[texa] Zaehlung: Flaeche %d Animation %d flag %d Laenge %d n %d\n",
                    si, model->surf_texa[si], ta->flag, ta->seq_len, model->texa_rep[si]);
        }
    }
}

void aob_texa_count_selftest(void)
{
    const char *e = getenv("HH_TEXA_COUNT_TEST");
    if (!e || e[0] != '1') return;
    int bad = 0, cases = 0, naive_bad = 0;
    for (int len = 1; len <= 7; len++)
        for (int cnt = 1; cnt <= 3; cnt++)
            for (int p0 = 0; p0 <= len; p0++) {
                int pos = p0, c = cnt;
                for (long t = 0; t < 60; t++) {
                    int cur = pos;                      /* FUN_8c0ecbb4, woertlich */
                    if (c != 0) {
                        pos += 1;
                        if (len <= cur) {
                            cur = 0; pos = 0; c -= 1;
                            if (c == 0) { cur = len - 1; pos = len - 1; }
                        }
                    }
                    int got = texa_count_frame(t, p0, cnt, len);
                    if (p0 == 0 && uvan_frame_for(t, cnt, len) != cur) naive_bad++;
                    cases++;
                    if (got != cur && bad++ < 5)
                        fprintf(stderr, "[texa-count-test] ABWEICHUNG len %d n %d pos0 %d t %ld: "
                                "ROM %d, Formel %d\n", len, cnt, p0, t, cur, got);
                }
            }
    fprintf(stderr, "[texa-count-test] len 3, n 2, ab 0: ");
    for (long t = 0; t < 12; t++) fprintf(stderr, "%d ", texa_count_frame(t, 0, 2, 3));
    fprintf(stderr, "\n[texa-count-test] %d Faelle, %d Abweichungen; Kontrolle (UVAN-Formel, "
            "ohne doppelte 0): %d Abweichungen\n", cases, bad, naive_bad);
}

void aob_texa_index_set(AOBModel *model, int nth, int value)
{
    int si, k = 0;
    if (!model || nth < 0) return;
    for (si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        if (model->surf_texa[si] < 0) continue;
        if (k++ == nth) { model->texa_index[si] = (uint16_t)value; return; }
    }
}

int aob_texa_index_get(const AOBModel *model, int nth)
{
    int si, k = 0;
    if (!model || nth < 0) return -1;
    for (si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        if (model->surf_texa[si] < 0) continue;
        if (k++ == nth) return model->texa_index[si];
    }
    return -1;
}

int aob_texa_select(AOBModel *model, int value)
{
    int si, n = 0, set = 0;
    if (!model) return 0;
    for (si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++)
        if (model->surf_texa[si] >= 0) n++;
    if (value > n) return 0;            /* der ROM-Vergleich, woertlich */
    for (si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        if (model->surf_texa[si] < 0) continue;
        model->texa_index[si] = (uint16_t)value;
        set++;
    }
    return set;
}

void aob_texa_pause(AOBModel *model)
{
    if (!model) return;
    for (int si = 0; si < model->surface_count && si < AOB_MAX_SURFACES; si++) {
        int ai = model->surf_texa[si];
        if (ai < 0 || ai >= model->texa_anim_count) continue;
        const AOBTexAnim *a = &model->texa_anims[ai];
        model->texa_paused_pos[si] = (uint16_t)texa_seq_pos(model, si, a);
        model->texa_paused[si]     = 1;
    }
}


/* (708) the cull mode for strips under a 3x4 matrix: the PVR culls by the
 * screen winding, which a reflecting matrix (det < 0) flips -- so mode 1
 * there, mode 2 (the un-culled scene, pixel for pixel) otherwise. */
int g_aob_billboard_nocull = 0;   /* (1618) set by obj_render around a 2DOB */
int g_aob_cull_ignore_mirror = 0;   /* (1626) set by obj_render around a MATR prop */
static int aob_cull_for_matrix(const float *m)
{
    if (g_aob_billboard_nocull) return 0;
    /* (713) RE-EXAMINED, kept: the DC's own strip contexts that are
     * readable set nCullingMode = 0 (the FMV head FUN_8c11e490 word [8],
     * six shadow heads in FUN_8c03f256) or 3 (the modifier head,
     * FUN_8c091ef0), and kmChangeStripCullingMode has no caller -- but the
     * MODEL surfaces' heads are built elsewhere, unread, so the winding
     * rule stands on its scenes (S05_LAB, FA gate camera 150, HQ_2's
     * camera 61 behind a wall).  HH_STRIPCULL=0 turns it off, 1/2 force
     * a mode.  What (708) broke instead: every text strip (subtitles,
     * level titles, the status line) was wound the culled way and vanished
     * -- the draw loop now leaves GL_CULL_FACE off (kamui2.c). */
    float det = m[0] * (m[5] * m[10] - m[6] * m[9])
              - m[1] * (m[4] * m[10] - m[6] * m[8])
              + m[2] * (m[4] * m[9]  - m[5] * m[8]);
    if (g_aob_cull_ignore_mirror) return 2;
    return det < 0.0f ? 1 : 2;
}

int g_aob_alpa0_override = -1;   /* (964) */
const uint8_t *g_aob_row_ovr = NULL;   /* (1606) */
unsigned g_aob_row_mask = 0;
const uint8_t *g_aob_alli;      /* (1722) */
int g_aob_alli_n;

int aob_alpa_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_AOB_ALPA"); on = (e && e[0] == '0') ? 0 : 1; }
    return on;
}

void aob_render_with_matrix(const AOBModel *model, const float *m)
{
    /* API[24]'s per-object SUN intensity applies to the vertices this
     * call is about to light -- see lighting.h. */
    hh_light_begin_model(model);
    aob_uvan_apply((AOBModel *)model);   /* (866) */

    if (model->vertex_count == 0) return;

    int base_ctx = kmyGetRenderContext();
    int cull_m = aob_cull_for_matrix(m);
    kmySetStripCull(cull_m);   /* (708) object strips are one-sided */
    for (int si = 0; si < model->surface_count; si++) {
        if (!model->surf_visible[si]) continue;
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = aob_surf_vram_now(model, si);
        /* Alpha textures go to CTX_TRANS0; ADDI additionally forces the
         * translucent path even for an opaque texture.
         *
         * Ground truth, now read in full: FUN_8c0c3fa4 decides its
         * force-translucent input (`local_64`, which becomes bit 25 of the TA
         * global word's list-type field) at 0x8c0c4520-0x8c0c4556, and takes
         * the opaque branch only when ALL THREE of these hold:
         *
         *   param4 == 0xff                     (the caller's object alpha)
         *   (surface flags & 0x10) == 0        (the ADDI bit)
         *   obj[0x98] == 0 || obj[0x98][0xdc] == 0
         *
         * `tst #16,r0 ; bf` at 0x8c0c4532 is the ADDI test, and it jumps
         * straight to the local_64 = 1 block. Separately, TSP bit 28 is
         * `~flags & 0x10`, so ADDI also selects DstAlphaInstr = One (additive)
         * rather than Inverse SRC Alpha -- that is what kmySetBlendAdditive()
         * below reproduces. The two effects are independent.
         *
         * Not modelled: the `param4 != 0xff` term is a per-object alpha the
         * port has no equivalent for, and obj[0x98][0xdc] is unidentified.
         *
         * (A change removing the ADDI term here was tried and reverted: it
         * came from reading only the TSP-word block and missing the guard
         * above. It turned the Halo2/Halo3 glow surfaces on BIKEJACK.AOB and
         * the muzzle-flash surfaces on all four JACK models opaque -- 89 of
         * 312 surfaces across RACE.AHF and HERO.AHF change list under that
         * rule.) */
        { int amode = model->surf_has_alpha[si];
          if ((model->surf_additive[si] || aob_cola_blend(model)) && amode == 0) amode = 1;   /* (2100) */
          /* Der `param4 != 0xff`-Term, den der Kommentar oben als "not
           * modelled" fuehrt: `FUN_8c0c3fa4` erzwingt bei einer Objekt-
           * deckkraft ungleich 255 den durchscheinenden Weg, gleich ob die
           * Textur Alpha hat. Quelle ist `.ASW`s `ALPA` (todo (370)).
           * `HH_ASW_ALPA=0` schaltet es ab. */
          if (AOB_SURF_ALPHA(model, si) != 255 && amode == 0) amode = 1;   /* (926) */
          if (model->model_alpha && model->model_alpha != 255 && amode == 0) {
              static int on = -1;
              if (on < 0) { const char *e = getenv("HH_ASW_ALPA"); on = (e && e[0]=='0') ? 0 : 1; }
              if (on) amode = 1;
          }
          kmySetRenderContext(amode == 2 ? HH_CTX_PUNCHTHROUGH : amode == 1 ? HH_CTX_TRANS0 : base_ctx);
          /* (1652) the cull belongs to the context just selected */
          if (!kmyCullCtxOld()) kmySetStripCull(cull_m); }
        /* Surface-level fallback color — used when no per-vertex baked color is set */
        uint32_t surf_col = model->surf_argb[si];
        uint32_t surf_fallback = vram ? 0xFFFFFFFF : (surf_col ? surf_col : 0xFFFFFFFF);

        if (idx_count < 3 && si == model->surface_count - 1) {
            idx_start = 0;
            idx_count = model->index_count;
        }
        if (idx_count < 3) continue;

        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        int n_strips = model->surf_strip_count[si];
        int strip_count_eff = (n_strips > 0) ? n_strips : 1;
        int idx = idx_start;

        for (int s = 0; s < strip_count_eff && idx < idx_end; s++) {
            int slen = (n_strips > 0) ? (int)model->surf_strip_lens[si][s] : idx_count;

            uint32_t header[8] = {0};
            if (vram) header[0] = (1 << 3);
            /* Per-surface filter, from FILT/BILI -- see surf_filter[] in
             * aob_loader.h. Must be set before the strip is recorded, since
             * the deferred renderer snapshots it per strip. */
            kmySetTextureFilter(model->surf_filter[si]);
            kmySetBlendAdditive(model->surf_additive[si]);
            kmySetStripNoFog(aob_surf_nofog(model, si));   /* (1220) */
            kmySetStripNoOffset(!aob_strip_lit(model, idx));   /* (1447) */
            kmStartStrip(NULL, header);

            int submitted = 0;
            for (int k = 0; k < slen && idx < idx_end && submitted < 8192; k++, idx++) {
                int vi = model->indices[idx];
                if (vi < 0 || vi >= model->vertex_count) continue;
                float x = model->vertices[vi].x;
                float y = model->vertices[vi].y;
                float z = model->vertices[vi].z;
                float tx = m[0]*x + m[4]*y + m[8]*z  + m[12];
                float ty = m[1]*x + m[5]*y + m[9]*z  + m[13];
                float tz = m[2]*x + m[6]*y + m[10]*z + m[14];
                float u = 0, v = 0;
                /* uv_indices[] is already rebased to a global UV index in
                 * aob_load()'s post-parse pass -- do NOT add
                 * surf_uv_start[si] on top of it (see sind_block_uv_base's
                 * comment in aob_loader.h). The sequential fallback still
                 * needs it, for geometry that carries no SIND UV stream. */
                int uv_abs = model->has_explicit_uvs
                    ? model->uv_indices[idx]
                    : model->surf_uv_start[si] + (idx - idx_start);
                if (uv_abs < model->uv_count) { u = model->uvs[uv_abs].u; v = model->uvs[uv_abs].v; }
                /* Colour comes from the strip CORNER via SIND's third index,
                 * the same way the UV above does -- ground truth
                 * FUN_8c010744, see argb_table[] in aob_loader.h. The
                 * per-vertex table is only the fallback for geometry that
                 * carries no SIND ARGB stream. */
                uint32_t vcol = aob_corner_argb(model, idx, vi);   /* (1154) */
                if (!vcol) vcol = surf_fallback;
                /* The level's real LGTS lights, via the ROM's own shading model
                 * (see lighting.h). The normal is rotated by the same matrix as
                 * the position, minus the translation -- the engine skins NVER
                 * with the identical routine it skins POIN with (todo.md (57)),
                 * so they must travel together. */
                if (hh_lighting_active() && vi < AOB_MAX_VERTICES) {
                    HhShadeConst sc; hh_shade_const_for_corner(model, idx, vi, &sc);   /* (1185) */
                    const float *nrm = aob_corner_normal(model, idx, vi);   /* (1182) */
                    float wn[3] = {
                        m[0]*nrm[0] + m[4]*nrm[1] + m[8]*nrm[2],
                        m[1]*nrm[0] + m[5]*nrm[1] + m[9]*nrm[2],
                        m[2]*nrm[0] + m[6]*nrm[1] + m[10]*nrm[2],
                    };
                    float wp[3] = { tx, ty, tz };
                    vcol = hh_light_vertex(vcol, wp, wn, &sc);
                }
                /* Die Objektdeckkraft geht multiplikativ in das Vertexalpha
                 * -- ein Fenster bei 145 wird damit halbdurchsichtig, statt
                 * nur den Kontext zu wechseln. `model_alpha == 0` heisst
                 * "nie gesetzt", nicht "unsichtbar" (siehe object.h). */
                unsigned va = (vcol >> 24) & 0xFF;
                if (model->model_alpha && model->model_alpha != 255)
                    va = (va * model->model_alpha) / 255u;
                va = (va * AOB_SURF_ALPHA(model, si)) / 255u;            /* (926) */
                kmySubmitVertex(tx, ty, tz, u, v,
                    (vcol >> 16) & 0xFF, (vcol >> 8) & 0xFF, vcol & 0xFF, (uint8_t)va);
                submitted++;
            }

            if (submitted >= 3) {
                uint32_t sd[8];
                memset(sd, 0, sizeof(sd));
                sd[2] = 0x00200000;
                sd[7] = vram;
                kmChangeStripTextureSurface(NULL, 0, sd);
                kmContinuePass(NULL);
            }
        }
    }
    kmySetRenderContext(base_ctx);

    aob_render_env_pass(model, m, 0);
    kmySetStripCull(0);
    kmyResetStripCullAll();   /* (1652) */
    kmySetStripNoFog(0);   /* (1220) */
}

/* ---------------------------------------------------------------------------
 * ENVM environment mapping -- the second pass
 *
 * Ground truth: FUN_8c0c3fa4 runs a second, complete pass over the object when
 * obj+0x88 is non-zero, drawing only the surfaces whose second texture slot is
 * filled and reading the second flag set (`flags >> 7`). Its vertex colour is
 * `(obj[0x89] << 24) | 0xffffff` -- white, with the ENVM/ENVS strength byte as
 * alpha. The UVs are generated, not read: the pass builds a fresh UV table and
 * renumbers the strip corners, because the model's own UVVE belongs to the
 * skin.
 *
 * The generator is FUN_8c0c7bd4, disassembled at 0x8c0c7bd4. Working in view
 * space, per vertex:
 *
 *     n  = normal transformed by the matrix at 0x8c26f2a0
 *     e  = the vertex's view-space position, which the ROM reconstructs from
 *          the screen vertex it already has: w = 1/vbuf[3],
 *          e.x = (vbuf[1] - cx) * w / (sx * F),  e.y = (cy - vbuf[2]) * w / (sy * F),
 *          e.z = w   -- cx/cy/sx/sy/F are the projection globals at
 *          0x8c23fcdc/e0/e4/e8/b0, the same ones the Backdrop uses
 *     n.z -= 1.1 ; normalize(n)
 *     d   = -(n . e)
 *     r   = e + 2*d*n ; normalize(r)            -- the reflection vector
 *     u   = 0.5 + r.x*0.5 + yaw/pi
 *     v   = 0.5 - r.y*0.5
 *
 * i.e. a sphere map, scrolled horizontally by the camera yaw so the reflection
 * stays world-locked. (The ROM passes `-(cam[0x94] * 360/pi)` and multiplies by
 * 1/360, which is where `yaw/pi` comes from -- a half turn of the camera scrolls
 * the map by one full texture width.) It skips the usual sphere-map denominator
 * and just normalises r, which is the cheaper approximation; that is what is
 * reproduced here.
 *
 * This port rebuilds the view basis from the camera itself (right/up/forward)
 * rather than going through a view matrix, so it cannot pick up a
 * row-vs-column convention error on the way in.
 *
 * ENVS (mode 2) shares this pass but has its own generator, FUN_8c0c7ea4,
 * disassembled at 0x8c0c7ea4. It is far simpler than the sphere map -- no
 * reflection vector at all:
 *
 *     p = the vertex POSITION transformed by the matrix at 0x8c26f2a0,
 *         translation INCLUDED
 *     n = the vertex normal through the same matrix, rotation only
 *     u = p.x * 0.0005 + n.x * 0.23
 *     v = p.z * 0.0005 + n.z * 0.23
 *
 * i.e. a planar projection onto the view-space XZ plane, tiling once every
 * 2000 units, perturbed by the normal. The two constants are literals in the
 * function (0x3e6b851f = 0.23, 0x3a03126f = 0.0005); the translation terms are
 * read straight out of the matrix as A[3] and A[11], which is what fixes the
 * layout as the port's own 3x4 row-major convention rather than a transpose of
 * it. Note u and v take the SAME component of position and normal (x with x,
 * z with z) -- y is never read.
 *
 * The translation is the one real difference between the two modes at the
 * setup site: for ENVM the caller runs the matrix through FUN_8c0110c0, which
 * zeroes m[3]/m[7]/m[11] (a sphere map must not translate), and for ENVS it
 * does not. Both then go through the same second pass, so ENVS gets the same
 * strength-as-alpha and the same second-layer texture and flags. */
/* Literals inside FUN_8c0c7ea4: 0x3a03126f and 0x3e6b851f. */
#define ENVS_POS_SCALE 0.0005f
#define ENVS_NRM_SCALE 0.23f

void aob_render_env_pass(const AOBModel *model, const float *m, int skinned)
{
    if (model->env_mode == 0 || model->vertex_count == 0) return;
    {   /* HH_ENV_OFF=1: Spiegelungsschicht weglassen (Diagnose) */
        static int off = -1;
        if (off < 0) { const char *e = getenv("HH_ENV_OFF"); off = (e && e[0] == '1'); }
        if (off) return;
    }

    Camera *cam = camera_get_active();
    if (!cam) return;

    /* View basis, built from the camera directly. */
    float fwd[3] = { cam->target[0] - cam->pos[0],
                     cam->target[1] - cam->pos[1],
                     cam->target[2] - cam->pos[2] };
    float fl = sqrtf(fwd[0]*fwd[0] + fwd[1]*fwd[1] + fwd[2]*fwd[2]);
    if (fl < 1e-6f) return;
    fwd[0] /= fl; fwd[1] /= fl; fwd[2] /= fl;

    float up[3] = { cam->up[0], cam->up[1], cam->up[2] };
    /* right = up x fwd, then re-orthogonalise up so the basis is exact even
     * when the camera's stored up drifts. */
    float right[3] = { up[1]*fwd[2] - up[2]*fwd[1],
                       up[2]*fwd[0] - up[0]*fwd[2],
                       up[0]*fwd[1] - up[1]*fwd[0] };
    float rl = sqrtf(right[0]*right[0] + right[1]*right[1] + right[2]*right[2]);
    if (rl < 1e-6f) return;
    right[0] /= rl; right[1] /= rl; right[2] /= rl;
    up[0] = fwd[1]*right[2] - fwd[2]*right[1];
    up[1] = fwd[2]*right[0] - fwd[0]*right[2];
    up[2] = fwd[0]*right[1] - fwd[1]*right[0];

    const float PI = 3.14159265358979f;
    float yaw = atan2f(fwd[0], -fwd[2]);
    float u_scroll = yaw / PI;

    int base_ctx = kmyGetRenderContext();

    for (int si = 0; si < model->surface_count; si++) {
        if (!model->surf_visible[si]) continue;
        int env_mode = model->surf_env_mode[si];
        if (env_mode != 1 && env_mode != 2) continue;
        /* (2099) 0x8c0c48aa: an object without NVER (+0x42 == 0) leaves the
         * second pass at once -- no reflection on the lab's glass cylinder, the
         * foyer panes, the glass shards and the two keys.  The port ran
         * it with a zero normal: a flat grey veil.  HH_ENV_NONRM_OLD=1 = alt. */
        {   static int old = -1;
            if (old < 0) { const char *e = getenv("HH_ENV_NONRM_OLD"); old = e && e[0] == '1'; }
            int vi0 = model->indices[model->surf_idx_start[si]];
            if (!old && model->surf_idx_count[si] > 0 && !model->nrm_indices[model->surf_idx_start[si]] &&
                vi0 >= 0 && vi0 < AOB_MAX_VERTICES && model->vert_normals[vi0][0] == 0.0f &&
                model->vert_normals[vi0][1] == 0.0f && model->vert_normals[vi0][2] == 0.0f) continue;
        }
        uint32_t vram = model->surf_env_vram[si];
        if (!vram) continue;

        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        if (idx_count < 3) continue;
        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        /* The reflection is a translucent overlay whatever the texture is:
         * its alpha comes from the strength byte, not from the image. */
        kmySetRenderContext(HH_CTX_TRANS0);
        /* (1652) explicit cull for the overlay instead of whatever TRANS0
         * last held: the object's hand (static), none (skinned -- the
         * overlay is depth-tested on its own opaque body) */
        if (!kmyCullCtxOld()) kmySetStripCull(skinned ? 0 : aob_cull_for_matrix(m));
        uint8_t alpha = model->surf_env_strength[si];

        int n_strips = model->surf_strip_count[si];
        int strip_count_eff = (n_strips > 0) ? n_strips : 1;
        int idx = idx_start;

        for (int s = 0; s < strip_count_eff && idx < idx_end; s++) {
            int slen = (n_strips > 0) ? (int)model->surf_strip_lens[si][s] : idx_count;

            uint32_t header[8] = {0};
            header[0] = (1 << 3);
            kmySetTextureFilter(model->surf_env_filter[si]);
            kmySetBlendAdditive(model->surf_env_additive[si]);
            kmStartStrip(NULL, header);

            int submitted = 0;
            for (int k = 0; k < slen && idx < idx_end && submitted < 8192; k++, idx++) {
                int vi = model->indices[idx];
                if (vi < 0 || vi >= model->vertex_count) continue;
                float x = model->vertices[vi].x;
                float y = model->vertices[vi].y;
                float z = model->vertices[vi].z;

                /* Mirror whichever transform the base pass used, or the
                 * reflection lands on the bind pose while the skin is posed.
                 * The two paths share the ROTATION indexing (0,4,8 / 1,5,9 /
                 * 2,6,10) and differ only in where the translation lives:
                 * aob_render_with_matrix takes a 4x4 column-major matrix with
                 * it at 12/13/14, the skinned path a 3x4 row-major one with it
                 * at 3/7/11. */
                const float *bm = skinned ? aob_resolve_vertex_matrix(model, vi, m) : m;
                float t0 = skinned ? bm[3]  : bm[12];
                float t1 = skinned ? bm[7]  : bm[13];
                float t2 = skinned ? bm[11] : bm[14];
                float tx = bm[0]*x + bm[4]*y + bm[8]*z  + t0;
                float ty = bm[1]*x + bm[5]*y + bm[9]*z  + t1;
                float tz = bm[2]*x + bm[6]*y + bm[10]*z + t2;

                const float *nrm = aob_corner_normal(model, idx, vi);   /* (1182) */
                float wn[3] = {
                    bm[0]*nrm[0] + bm[4]*nrm[1] + bm[8]*nrm[2],
                    bm[1]*nrm[0] + bm[5]*nrm[1] + bm[9]*nrm[2],
                    bm[2]*nrm[0] + bm[6]*nrm[1] + bm[10]*nrm[2],
                };

                /* Into view space. */
                float ev[3] = { tx - cam->pos[0], ty - cam->pos[1], tz - cam->pos[2] };
                float e[3] = { ev[0]*right[0] + ev[1]*right[1] + ev[2]*right[2],
                               ev[0]*up[0]    + ev[1]*up[1]    + ev[2]*up[2],
                               ev[0]*fwd[0]   + ev[1]*fwd[1]   + ev[2]*fwd[2] };
                float n[3] = { wn[0]*right[0] + wn[1]*right[1] + wn[2]*right[2],
                               wn[0]*up[0]    + wn[1]*up[1]    + wn[2]*up[2],
                               wn[0]*fwd[0]   + wn[1]*fwd[1]   + wn[2]*fwd[2] };

                float u, v;
                if (env_mode == 2) {
                    /* FUN_8c0c7ea4 -- planar view-space XZ projection. */
                    u = e[0] * ENVS_POS_SCALE + n[0] * ENVS_NRM_SCALE;
                    v = e[2] * ENVS_POS_SCALE + n[2] * ENVS_NRM_SCALE;
                } else {
                    n[2] -= 1.1f;
                    float nl = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
                    if (nl > 1e-6f) { n[0] /= nl; n[1] /= nl; n[2] /= nl; }

                    float d = -(n[0]*e[0] + n[1]*e[1] + n[2]*e[2]);
                    float r[3] = { e[0] + 2.0f*d*n[0],
                                   e[1] + 2.0f*d*n[1],
                                   e[2] + 2.0f*d*n[2] };
                    float rl2 = sqrtf(r[0]*r[0] + r[1]*r[1] + r[2]*r[2]);
                    if (rl2 > 1e-6f) { r[0] /= rl2; r[1] /= rl2; r[2] /= rl2; }

                    u = 0.5f + r[0]*0.5f + u_scroll;
                    v = 0.5f - r[1]*0.5f;
                }

                kmySubmitVertex(tx, ty, tz, u, v, 255, 255, 255, alpha);
                submitted++;
            }

            if (submitted >= 3) {
                uint32_t sd[8];
                memset(sd, 0, sizeof(sd));
                sd[2] = 0x00200000;
                sd[7] = vram;
                kmChangeStripTextureSurface(NULL, 0, sd);
                kmContinuePass(NULL);
            }
        }
    }
    kmySetRenderContext(base_ctx);
}

/* Resolve the world matrix a given vertex should be transformed by: its own
 * LINK-run-derived bone (vert_owner_bone[], see the LINK tag handler and the
 * post-parse resolve pass in aob_load()) if resolved, else `fallback_m`
 * (the owning surface's own bone, for vertices no LINK run covers).
 *
 * BWGT is deliberately NOT consulted here. Ground truth traced through the
 * real engine's render path shows BWGT isn't a skeleton bone-weight table —
 * it blends another vertex's own rigid position with BPNT ("bone point")
 * positions, both independently posed via their own run-length bone tables,
 * into a shared per-object scratch buffer (see aob_viewer's aob_parser.c
 * for the full derivation). Applying that blend to a static bind pose was
 * empirically tested there and made JACKHALFACTION.AOB's body render WORSE
 * (only 44/219 weighted vertices on HalfAction_Body reference their own
 * position; the other 175 reference a different, often distant vertex,
 * bridging unrelated body parts into long degenerate triangles) — it's
 * very likely a pose-space corrective effect (muscle bulge / cloth-style
 * secondary motion) meant to apply relative to an ANIMATED/bent skeleton,
 * not safe to apply unconditionally here. */
int aob_anim_node_for_slot(const AOBModel *model, int slot)
{
    int ni;
    if (!model || slot < 0 || slot >= AOB_MAX_BONE_SLOTS) return -1;
    ni = model->slot_to_node[slot];
    if (ni < 0 || ni >= model->node_count) return -1;
    return ni;
}

/* (670) The 2D sub-object's matrix: the node's origin, the camera's own
 * right/up/back as the axes -- a sprite that faces the camera and keeps
 * its raw size in world units (at the title camera's depth 500 with focal
 * length 500 that is 1 unit = 1 pixel, the layout the menu meshes are
 * drawn in).  The world is left-handed and the projection mirrors X
 * (661), so the view matrix's right is negated to get "screen right". */
/* (1757) FUN_8c0c3fa4 0x8c0c4088..0x8c0c41b2, M = the bone in view space:
 *   middle = M * 2DPS          (FUN_8c0cd2d2, only if the tag is there)
 *   corner = middle + M[0] * (raw x, raw y)
 * M[0] is the bone's X axis along the screen's right: 1 in the menus, and a
 * glow on a turned limb shrinks with it.  HH_SPRITE_2DPS=0 / HH_SPRITE_M0=0
 * = the old drawing (at the joint, full size). */
static const float *aob_sprite_matrix(const float *node_m, const float *ps)
{
    static float sm[12];
    const Camera *cam = camera_get_active();
    float r[3] = { 1, 0, 0 }, u[3] = { 0, 1, 0 }, b[3] = { 0, 0, -1 };
    if (cam) {
        r[0] = cam->view[0]; r[1] = cam->view[4]; r[2] = cam->view[8];
        u[0] = cam->view[1]; u[1] = cam->view[5]; u[2] = cam->view[9];
        b[0] = cam->view[2]; b[1] = cam->view[6]; b[2] = cam->view[10];
    }
    if (kmyWorldMirrored()) { r[0] = -r[0]; r[1] = -r[1]; r[2] = -r[2]; }
    /* row-major 3x4, row-vector convention: rows are the image axes.
     * (678) The raw z is dropped: MAINMENU's loadgame_select sits at raw
     * z 68 and, moved that much towards the title camera, lands 11 px too
     * high and 3/4 the size of its slot row; flat at the node's depth it
     * covers the row exactly (y 127 - 20 n over FUN_8c09c714's rows at
     * 179 + 20 n).  The depth is the node origin's alone. */
    (void)b;
    static int ps_on = -1, m0_on = -1;
    if (ps_on < 0) {
        const char *v = getenv("HH_SPRITE_2DPS"); ps_on = !(v && v[0] == '0');
        /* (2000) the M[0] size counts only under G_8c24000c (0x8c0c415a), which
         * the two particle drawers set around their call (0x8c0cb682,
         * 0x8c0cba44); a sprite of a figure or object is laid out raw,
         * upright and full size.  HH_SPRITE_M0=1 = (1757). */
        v = getenv("HH_SPRITE_M0"); m0_on = v && v[0] == '1';
    }
    float at[3] = { 0.0f, 0.0f, 0.0f };
    if (node_m) {
        at[0] = node_m[3]; at[1] = node_m[7]; at[2] = node_m[11];
        if (ps_on && ps) aob_xform_point(node_m, ps[0], ps[1], ps[2], &at[0], &at[1], &at[2]);
        if (m0_on) {
            float k = node_m[0] * r[0] + node_m[1] * r[1] + node_m[2] * r[2];
            static int tr = -1;
            if (tr < 0) { const char *v = getenv("HH_SPRITE_TRACE"); tr = v ? atoi(v) : 0; }
            if (tr && (int)kmyGetFrameCount() >= tr && (int)kmyGetFrameCount() < tr + 2)
                fprintf(stderr, "[sprite] M0 %.3f  X (%.2f %.2f %.2f)  rechts (%.2f %.2f %.2f)  Mitte (%.0f %.0f %.0f)\n", k,
                        node_m[0], node_m[1], node_m[2], r[0], r[1], r[2], at[0], at[1], at[2]);
            for (int i = 0; i < 3; i++) { r[i] *= k; u[i] *= k; }
        }
    }
    sm[0] = r[0]; sm[1] = r[1]; sm[2]  = r[2]; sm[3]  = at[0];
    sm[4] = u[0]; sm[5] = u[1]; sm[6]  = u[2]; sm[7]  = at[1];
    sm[8] = 0.0f; sm[9] = 0.0f; sm[10] = 0.0f; sm[11] = at[2];
    return sm;
}

const float *aob_resolve_vertex_matrix(const AOBModel *model, int vi, const float *fallback_m)
{
    int bone = (vi >= 0 && vi < AOB_MAX_VERTICES) ? model->vert_owner_bone[vi] : -1;
    int ni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bone] : -1;
    const float *m = (ni >= 0 && ni < model->node_count) ? model->nodes[ni].world_matrix : fallback_m;
    if (vi >= 0 && vi < AOB_MAX_VERTICES && model->vert_2d[vi])
        return aob_sprite_matrix(m, model->vert_2dps[vi] > 0 ? model->link_block_2dps[model->vert_2dps[vi] - 1] : NULL);
    return m;
}

int aob_bwgt_world(const AOBModel *model, int vi, const float *fallback_m, float out[3])
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BWGT"); on = !(e && e[0] == '0'); }
    if (!on || vi < 0 || vi >= AOB_MAX_VERTICES || vi >= model->vertex_count) return 0;
    int e = (int)model->vert_bwgt[vi] - 1;
    if (e < 0 || e >= model->bwgt_count) return 0;
    const float *bm = aob_resolve_vertex_matrix(model, vi, fallback_m);
    float t[3];
    aob_xform_point(bm, model->vertices[vi].x, model->vertices[vi].y, model->vertices[vi].z, &t[0], &t[1], &t[2]);
    float w0 = model->bwgt_w0[e];
    out[0] = w0 * t[0]; out[1] = w0 * t[1]; out[2] = w0 * t[2];
    for (int c = 0; c < model->bwgt_ch_n[e]; c++) {
        int k = model->bwgt_ch_start[e] + c;
        int bp = model->bwgt_ch_bpnt[k];
        if (bp < 0 || bp >= model->bpnt_count) continue;
        int slot = model->bpnt_owner_bone[bp];
        int ni = (slot >= 0 && slot < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[slot] : -1;
        const float *pm = (ni >= 0 && ni < model->node_count) ? model->nodes[ni].world_matrix : fallback_m;
        float p[3];
        aob_xform_point(pm, model->bpnt[bp][0], model->bpnt[bp][1], model->bpnt[bp][2], &p[0], &p[1], &p[2]);
        float w = model->bwgt_ch_w[k];
        out[0] += w * p[0]; out[1] += w * p[1]; out[2] += w * p[2];
    }
    if (getenv("HH_BWGT_TRACE")) {   /* (1234) one line per model: entries, weight sums, shift */
        static const AOBModel *said[8]; static int ns = 0; static double maxd[8]; static int cnt[8];
        int k2 = 0; for (; k2 < ns; k2++) if (said[k2] == model) break;
        if (k2 == ns && ns < 8) { said[ns] = model; maxd[ns] = 0; cnt[ns] = 0; ns++; }
        if (k2 < 8) {
            double d = sqrt((out[0]-t[0])*(out[0]-t[0]) + (out[1]-t[1])*(out[1]-t[1]) + (out[2]-t[2])*(out[2]-t[2]));
            if (d > maxd[k2]) maxd[k2] = d;
            if (++cnt[k2] == 20000) {
                double ws_min = 9, ws_max = -9;
                for (int q = 0; q < model->bwgt_count; q++) { double ws = model->bwgt_w0[q];
                    for (int c2 = 0; c2 < model->bwgt_ch_n[q]; c2++) ws += model->bwgt_ch_w[model->bwgt_ch_start[q] + c2];
                    if (ws < ws_min) ws_min = ws; if (ws > ws_max) ws_max = ws; }
                fprintf(stderr, "[bwgt] Modell %p: %d Eintraege, %d BPNT, Gewichtssumme %.4f..%.4f, groesste Verschiebung %.2f\n",
                        (const void *)model, model->bwgt_count, model->bpnt_count, ws_min, ws_max, maxd[k2]);
            }
        }
    }
    return 1;
}

void aob_render_skinned(const AOBModel *model)
{
    /* API[24]'s per-object SUN intensity applies to the vertices this
     * call is about to light -- see lighting.h. */
    hh_light_begin_model(model);
    aob_uvan_apply((AOBModel *)model);   /* (866) */

    if (model->vertex_count == 0) return;
    float identity[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };

    int base_ctx2 = kmyGetRenderContext();
    for (int si = 0; si < model->surface_count; si++) {
        if (!model->surf_visible[si]) continue;
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = aob_surf_vram_now(model, si);
        /* Same list rule as the static path -- see the derivation there. */
        { int amode2 = model->surf_has_alpha[si];
          if ((model->surf_additive[si] || aob_cola_blend(model)) && amode2 == 0) amode2 = 1;
          if (AOB_SURF_ALPHA(model, si) != 255 && amode2 == 0) amode2 = 1;   /* (926) */
          kmySetRenderContext(amode2 == 2 ? HH_CTX_PUNCHTHROUGH : amode2 == 1 ? HH_CTX_TRANS0 : base_ctx2); }
        uint32_t surf_col2 = model->surf_argb[si];
        uint32_t surf_fallback2 = vram ? 0xFFFFFFFF : (surf_col2 ? surf_col2 : 0xFFFFFFFF);
        int bone = model->surf_bone[si];

        if (idx_count < 3 && si == model->surface_count - 1) {
            idx_start = 0;
            idx_count = model->index_count;
        }
        if (idx_count < 3) continue;

        const float *m;
        int bni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bone] : -1;
        if (bni >= 0 && bni < model->node_count)
            m = model->nodes[bni].world_matrix;
        else
            m = identity;
        kmySetStripCull(aob_cull_for_matrix(m));   /* (708) by the bone's hand */

        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        int n_strips = model->surf_strip_count[si];
        int strip_count_eff = (n_strips > 0) ? n_strips : 1;
        int idx = idx_start;

        for (int s = 0; s < strip_count_eff && idx < idx_end; s++) {
            int slen = (n_strips > 0) ? (int)model->surf_strip_lens[si][s] : idx_count;

            uint32_t header[8] = {0};
            if (vram) header[0] = (1 << 3);
            /* Per-surface filter, from FILT/BILI -- see surf_filter[] in
             * aob_loader.h. Must be set before the strip is recorded, since
             * the deferred renderer snapshots it per strip. */
            kmySetTextureFilter(model->surf_filter[si]);
            kmySetBlendAdditive(model->surf_additive[si]);
            kmySetStripNoFog(aob_surf_nofog(model, si));   /* (1220) */
            kmySetStripNoOffset(!aob_strip_lit(model, idx));   /* (1447) */
            kmStartStrip(NULL, header);

            int submitted = 0;
            for (int k = 0; k < slen && idx < idx_end && submitted < 8192; k++, idx++) {
                int vi = model->indices[idx];
                if (vi < 0 || vi >= model->vertex_count) continue;

                float bx = model->vertices[vi].x;
                float by = model->vertices[vi].y;
                float bz = model->vertices[vi].z;

                /* Per-VERTEX bone from LINK's run-length table, not the
                 * per-surface `m` — a surface's vertices commonly span
                 * several different LINK runs/bones (e.g. a body mesh's
                 * single skin surface covers the whole skeleton). */
                const float *bm = aob_resolve_vertex_matrix(model, vi, m);
                float tx, ty, tz;
                aob_xform_point(bm, bx, by, bz, &tx, &ty, &tz);
                { float bw[3];   /* (1234) BWGT joint smoothing, ROM FUN_8c0102d0 */
                  if (aob_bwgt_world(model, vi, m, bw)) { tx = bw[0]; ty = bw[1]; tz = bw[2]; } }

                float u = 0, v = 0;
                /* uv_indices[] is already rebased to a global UV index in
                 * aob_load()'s post-parse pass -- do NOT add
                 * surf_uv_start[si] on top of it (see sind_block_uv_base's
                 * comment in aob_loader.h). The sequential fallback still
                 * needs it, for geometry that carries no SIND UV stream. */
                int uv_abs = model->has_explicit_uvs
                    ? model->uv_indices[idx]
                    : model->surf_uv_start[si] + (idx - idx_start);
                if (uv_abs < model->uv_count) { u = model->uvs[uv_abs].u; v = model->uvs[uv_abs].v; }
                /* Keep in sync with the rigid draw site above. */
                uint32_t vcol2 = aob_corner_argb(model, idx, vi);  /* (1154) */
                if (!vcol2) vcol2 = surf_fallback2;
                /* Same lighting as the rigid path, with the vertex's OWN bone
                 * matrix (`bm`) rotating the normal -- the engine skins the
                 * normal array with the same per-vertex LINK runs as the
                 * positions, so using the surface matrix here would light a
                 * posed limb by its bind-pose facing. */
                if (hh_lighting_active() && vi < AOB_MAX_VERTICES) {
                    HhShadeConst sc2; hh_shade_const_for_corner(model, idx, vi, &sc2);   /* (1185) */
                    const float *nrm2 = aob_corner_normal(model, idx, vi);   /* (1182) */
                    /* Rotation indices must match aob_xform_point's exactly
                     * (m[0],m[4],m[8] / ...), NOT the transpose -- getting this
                     * backwards is the bug that once laid Jack on his side. */
                    float wn2[3] = {
                        bm[0]*nrm2[0] + bm[4]*nrm2[1] + bm[8]*nrm2[2],
                        bm[1]*nrm2[0] + bm[5]*nrm2[1] + bm[9]*nrm2[2],
                        bm[2]*nrm2[0] + bm[6]*nrm2[1] + bm[10]*nrm2[2],
                    };
                    float wp2[3] = { tx, ty, tz };
                    vcol2 = hh_light_vertex(vcol2, wp2, wn2, &sc2);
                }
                kmySubmitVertex(tx, ty, tz, u, v,
                    (vcol2 >> 16) & 0xFF, (vcol2 >> 8) & 0xFF, vcol2 & 0xFF,
                    (uint8_t)((((vcol2 >> 24) & 0xFF) * AOB_SURF_ALPHA(model, si)) / 255u));   /* (926) */
                submitted++;
            }

            if (submitted >= 3) {
                uint32_t sd[8];
                memset(sd, 0, sizeof(sd));
                sd[2] = 0x00200000;
                sd[7] = vram;
                kmChangeStripTextureSurface(NULL, 0, sd);
                kmContinuePass(NULL);
            }
        }
    }
    kmySetRenderContext(base_ctx2);

    /* Same identity fallback the skinned loop above uses, in the same 3x4
     * row-major layout aob_resolve_vertex_matrix expects. */
    aob_render_env_pass(model, identity, 1);
    kmySetStripCull(0);
    kmyResetStripCullAll();   /* (1652) */
    kmySetStripNoFog(0);   /* (1220) */
}

void aob_render(const AOBModel *model)
{
    float identity[16] = {
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
    aob_render_with_matrix(model, identity);
}

void aob_draw_bones(const AOBModel *model)
{
    if (model->node_count == 0) return;

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glLineWidth(2.0f);

    // Draw connections (parent → child)
    // Only visit real bone nodes (those with a 3DTM matrix); OBJ_/OBJS container
    // nodes are left has_matrix=0 and must not appear in the bone overlay.
    glBegin(GL_LINES);
    glColor4f(1, 0, 0, 1);
    for (int i = 0; i < model->node_count; i++) {
        const AOBNode *n = &model->nodes[i];
        if (!n->has_matrix) continue;
        if (n->parent < 0 || n->parent >= model->node_count) continue;
        if (!model->nodes[n->parent].has_matrix) continue;
        const float *pw = model->nodes[n->parent].world_matrix;
        const float *cw = n->world_matrix;
        glVertex3f(pw[3], pw[7], pw[11]);
        glVertex3f(cw[3], cw[7], cw[11]);
    }
    glEnd();

    // Draw joint markers
    glPointSize(6.0f);
    glBegin(GL_POINTS);
    for (int i = 0; i < model->node_count; i++) {
        const AOBNode *n = &model->nodes[i];
        if (!n->has_matrix) continue;
        int is_root = (n->parent < 0 || !model->nodes[n->parent].has_matrix);
        if (is_root)
            glColor4f(0, 1, 0, 1);  // root = green
        else
            glColor4f(1, 1, 0, 1);  // child = yellow
        glVertex3f(n->world_matrix[3], n->world_matrix[7], n->world_matrix[11]);
    }
    glEnd();

    glPointSize(1.0f);
    glLineWidth(1.0f);
    glEnable(GL_DEPTH_TEST);
}

void aob_render_wireframe_gl(const AOBModel *model)
{
    if (!model || model->vertex_count == 0) return;

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glColor4f(0.7f, 0.8f, 1.0f, 1.0f);

    float identity[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };

    for (int si = 0; si < model->surface_count; si++) {
        if (!model->surf_visible[si]) continue;
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        if (idx_count < 3) continue;

        int bone = model->surf_bone[si];
        const float *m;
        int bni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bone] : -1;
        if (bni >= 0 && bni < model->node_count)
            m = model->nodes[bni].world_matrix;
        else
            m = identity;

        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        int n_strips = model->surf_strip_count[si];
        int strip_count_eff = (n_strips > 0) ? n_strips : 1;
        int idx = idx_start;

        for (int s = 0; s < strip_count_eff && idx < idx_end; s++) {
            int slen = (n_strips > 0) ? (int)model->surf_strip_lens[si][s] : idx_count;

            glBegin(GL_TRIANGLE_STRIP);
            for (int k = 0; k < slen && idx < idx_end; k++, idx++) {
                int vi = model->indices[idx];
                if (vi < 0 || vi >= model->vertex_count) continue;
                float bx = model->vertices[vi].x;
                float by = model->vertices[vi].y;
                float bz = model->vertices[vi].z;

                /* Per-VERTEX bone from LINK's run-length table, not the
                 * per-surface `m` — a surface's vertices commonly span
                 * several different LINK runs/bones (e.g. a body mesh's
                 * single skin surface covers the whole skeleton). */
                const float *bm = aob_resolve_vertex_matrix(model, vi, m);
                float tx, ty, tz;
                aob_xform_point(bm, bx, by, bz, &tx, &ty, &tz);
                { float bw[3];   /* (1234) BWGT joint smoothing, ROM FUN_8c0102d0 */
                  if (aob_bwgt_world(model, vi, m, bw)) { tx = bw[0]; ty = bw[1]; tz = bw[2]; } }
                glVertex3f(tx, ty, tz);
            }
            glEnd();
        }
    }

    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
}

int aob_render_named(const char *path)
{
    AOBModel model;
    if (!aob_load(path, &model)) return 0;
    aob_bind_textures(&model);
    aob_render_skinned(&model);
    return 1;
}

/* Resolve a vertex's own shading constants: its LGLI-assigned OBLI record, or
 * the corpus modes when the model carries no OBLI table (9793 of the 10443
 * corpus files) or when no LGLI pair covered this vertex.
 *
 * Declared in lighting.h but defined here, where AOBModel is complete. */
void hh_shade_const_for_corner(const AOBModel *model, int idx, int vi, HhShadeConst *out)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_OBLI_VERTEX"); old = (e && e[0] == '1'); }
    if (!old && model && model->nver_obli && idx >= 0 && idx < AOB_MAX_INDICES) {
        int k = (int)model->nrm_indices[idx] - 1;
        if (k >= 0 && k < model->nver_count) {
            int o = model->nver_obli[k];
            *out = HH_SHADE_DEFAULT;
            if (o >= 0 && o < model->n_obli) {
                const float *r = model->obli_records[o];
                out->diffuse = r[1]; out->intensity = r[2]; out->floor = r[3];
            }
            return;
        }
    }
    hh_shade_const_for_vertex(model, vi, out);
}

void hh_shade_const_for_vertex(const AOBModel *model, int vi, HhShadeConst *out)
{
    *out = HH_SHADE_DEFAULT;
    if (!model || model->n_obli <= 0) return;
    if (vi < 0 || vi >= AOB_MAX_VERTICES) return;
    int idx = model->vert_obli[vi];
    if (idx < 0 || idx >= model->n_obli) return;
    const float *r = model->obli_records[idx];
    /* Record order is (unused, diffuse, intensity, floor) -- see
     * AOBModel.obli_records. r[0] is 0.0 in every corpus record. */
    out->diffuse   = r[1];
    out->intensity = r[2];
    out->floor     = r[3];
}

/* ------------------------------------------------------------------ */
/* TEXA self-test (HH_TEXA_TEST=1)                                      */
/* ------------------------------------------------------------------ */
/* API[45] has ZERO call sites in the whole cd1 script corpus and every
 * one of API[46]'s 22 is a DSO prop script that only reaches it after
 * something has given the prop an object -- so neither can be exercised
 * by loading a script.  This drives aob_texa_play()/aob_texa_pause()
 * directly against the first model in the level that actually has a
 * TEXA-animated surface, and reports the texture id it resolves to, so
 * "the rate is honoured" and "a pause freezes it" are observed rather
 * than assumed.  The API handlers themselves are two-line pass-throughs
 * whose argument order was decoded out of FUN_8c021da0. */
void aob_texa_selftest(void)
{
    static int   phase;
    static float t;
    static AOBModel *target;
    static int   surf;

    if (phase == 4) return;
    if (phase == 0) {
        const char *env = getenv("HH_TEXA_TEST");
        if (!env || env[0] != '1') { phase = 4; return; }
        phase = 1;
    }

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;

    if (phase == 1) {
        for (int i = 0; i < mgr->count && !target; i++) {
            GameObject *o = mgr->slots[i];
            if (!o || !o->aob_model) continue;
            AOBModel *m = o->aob_model;
            for (int si = 0; si < m->surface_count && si < AOB_MAX_SURFACES; si++) {
                if (m->surf_texa[si] < 0) continue;
                const AOBTexAnim *a = &m->texa_anims[m->surf_texa[si]];
                if (a->seq_len < 2) continue;   /* a 1-frame "animation" shows nothing */
                target = m; surf = si;
                fprintf(stderr, "[texa] self-test: object %d surface %d, %d frame(s), "
                                "sequence length %d\n", i, si, a->frame_count, a->seq_len);
                break;
            }
        }
        if (!target) return;
        aob_texa_play(target, 6);   /* one step every 6 frames */
        {
            int f = -1, pos = aob_texa_position(target, surf, &f);
            fprintf(stderr, "[texa] play(hold=6) -> pos %d frame %d\n", pos, f);
        }
        phase = 2; t = 0.0f;
        return;
    }

    t += 1.0f / 30.0f;
    if (phase == 2) {
        if (t < 1.0f) return;
        {
            int f = -1, pos = aob_texa_position(target, surf, &f);
            fprintf(stderr, "[texa] after ~1s running -> pos %d frame %d (%d step(s))\n",
                    pos, f, aob_texa_steps(target, surf));
        }
        aob_texa_pause(target);
        {
            int f = -1, pos = aob_texa_position(target, surf, &f);
            fprintf(stderr, "[texa] pause() -> pos %d frame %d\n", pos, f);
        }
        phase = 3; t = 0.0f;
        return;
    }
    if (t < 1.0f) return;
    if (phase == 3) {
        int f = -1, pos = aob_texa_position(target, surf, &f);
        fprintf(stderr, "[texa] after ~1s paused -> pos %d frame %d (must be unchanged)\n",
                pos, f);
        /* A control at hold=1 over HALF the interval: it must land far
         * ahead of the hold=6 run, or the delay is being ignored and the
         * position only looked right by accident.  Half a second and not
         * a full one because this sequence is exactly 30 long -- at
         * hold=1 a full second is ~30 steps, which wraps to 0 and would
         * read as "did not move".  The first version of this control did
         * exactly that and reported a false failure. */
        aob_texa_play(target, 1);
        phase = 5; t = 0.0f;
        return;
    }
    if (t < 0.5f) return;
    {
        int f = -1, pos = aob_texa_position(target, surf, &f);
        fprintf(stderr, "[texa] control at hold=1 -> %d step(s) over %u frame(s) "
                        "(pos %d frame %d)\n",
                aob_texa_steps(target, surf),
                texa_now() - target->texa_start[surf], pos, f);
    }
    phase = 4;
}

/* ------------------------------------------------------------------ */
/* Vertex-Morph: `MIXS`-Deltas x `.AMA`-Gewichte  (todo.md 547)         */
/* ------------------------------------------------------------------ */

/* Waechst die beiden Morphreihen in Schritten. Ergebnis: 0 bei Speichernot. */
static int morph_reserve_vert(AOBModel *m, int need)
{
    int cap = m->morph_vert_cap;
    if (need <= cap) return 1;
    if (cap == 0) cap = 64;
    while (cap < need) cap *= 2;
    {
        uint16_t *v = (uint16_t *)realloc(m->morph_vert, (size_t)cap * sizeof(uint16_t));
        float (*r)[3];
        if (!v) return 0;
        m->morph_vert = v;
        r = (float (*)[3])realloc(m->morph_vert_rest, (size_t)cap * sizeof(*r));
        if (!r) return 0;
        m->morph_vert_rest = r;
    }
    m->morph_vert_cap = cap;
    return 1;
}

static int morph_reserve_delta(AOBModel *m, int need)
{
    int cap = m->morph_delta_cap;
    if (need <= cap) return 1;
    if (cap == 0) cap = 128;
    while (cap < need) cap *= 2;
    {
        uint16_t *a = (uint16_t *)realloc(m->morph_delta_vert, (size_t)cap * sizeof(uint16_t));
        uint16_t *b;
        float (*c)[3];
        if (!a) return 0;
        m->morph_delta_vert = a;
        b = (uint16_t *)realloc(m->morph_delta_target, (size_t)cap * sizeof(uint16_t));
        if (!b) return 0;
        m->morph_delta_target = b;
        c = (float (*)[3])realloc(m->morph_delta_xyz, (size_t)cap * sizeof(*c));
        if (!c) return 0;
        m->morph_delta_xyz = c;
    }
    m->morph_delta_cap = cap;
    return 1;
}

void aob_morph_free(AOBModel *model)
{
    if (!model) return;
    free(model->morph_bp);          model->morph_bp = NULL;  model->morph_bp_count = 0;
    free(model->morph_bpd);         model->morph_bpd = NULL; model->morph_bpd_count = 0;
    free(model->morph_vert);        model->morph_vert = NULL;
    free(model->morph_vert_rest);   model->morph_vert_rest = NULL;
    free(model->morph_delta_vert);  model->morph_delta_vert = NULL;
    free(model->morph_delta_target); model->morph_delta_target = NULL;
    free(model->morph_delta_xyz);   model->morph_delta_xyz = NULL;
    model->morph_vert_count = model->morph_vert_cap = 0;
    model->morph_delta_count = model->morph_delta_cap = 0;
    model->morph_target_count = 0;
    model->morph_rest_mismatch = 0;
    free(model->uvan_blob);         model->uvan_blob = NULL;   /* (865) */
    for (int ci = 0; ci < model->cola_count; ci++) free(model->colas[ci].rows);   /* (1358) */
    free(model->colas); model->colas = NULL; model->cola_count = model->cola_cap = 0;
    free(model->nver_tab);          model->nver_tab = NULL;    /* (1182) */
    free(model->nver_obli);         model->nver_obli = NULL;   /* (1185) */
    model->nver_count = model->nver_cap = 0;
    model->uvan_blob_len = model->uvan_blob_cap = 0;
    model->uvan_count = 0;
}

int aob_morph_apply(AOBModel *model, const float *weights, int count)
{
    int i;
    if (!model || model->morph_vert_count <= 0) return 0;

    /* Erst alles Betroffene auf die Ruhelage zuruecksetzen -- damit der
     * Aufruf wiederholbar ist und `weights = 0` exakt die Umkehrung. */
    for (i = 0; i < model->morph_vert_count; i++) {
        int v = model->morph_vert[i];
        if (v < 0 || v >= model->vertex_count) continue;
        model->vertices[v].x = model->morph_vert_rest[i][0];
        model->vertices[v].y = model->morph_vert_rest[i][1];
        model->vertices[v].z = model->morph_vert_rest[i][2];
    }
    for (i = 0; i < model->morph_bp_count; i++)                  /* (1989) BMEL */
        memcpy(model->bpnt[model->morph_bp[i].bp], model->morph_bp[i].rest, sizeof model->morph_bp[i].rest);
    if (!weights || count <= 0) return model->morph_vert_count;
    for (i = 0; i < model->morph_bpd_count; i++) {
        int t = model->morph_bpd[i].target;
        if (t < 0 || t >= count) continue;
        for (int a = 0; a < 3; a++)
            model->bpnt[model->morph_bpd[i].bp][a] += model->morph_bpd[i].d[a] * weights[t] / AMA_WEIGHT_SCALE;
    }

    for (i = 0; i < model->morph_delta_count; i++) {
        int v = model->morph_delta_vert[i];
        int t = model->morph_delta_target[i];
        float w;
        if (t < 0 || t >= count) continue;
        if (v < 0 || v >= model->vertex_count) continue;
        w = weights[t] / AMA_WEIGHT_SCALE;
        model->vertices[v].x += model->morph_delta_xyz[i][0] * w;
        model->vertices[v].y += model->morph_delta_xyz[i][1] * w;
        model->vertices[v].z += model->morph_delta_xyz[i][2] * w;
    }
    return model->morph_vert_count;
}

/* HH_MORPH_TEST=1 -- misst die Kette `.AOB MIXS` -> `.AMA`-Gewicht -> Vertex.
 *
 * Der Test braucht ein Paar, dessen Modell wirklich einen `MIXS`-Block
 * traegt; `PALM` ist das kleinste (1 Ziel, 29 Vertices, 401 Bilder). */
static int g_morph_fail;
static void morph_chk(int ok, const char *what)
{ if (!ok) { g_morph_fail++; fprintf(stderr, "[morph-test] ABWEICHUNG: %s\n", what); } }

void aob_morph_selftest(void)
{
    static AOBModel model;
    AmaClip clip;
    char aob_path[512], ama_path[512];
    int r, root, loaded = 0;
    float *vals = NULL;

    if (!getenv("HH_MORPH_TEST")) return;
    g_morph_fail = 0;

    for (root = 0; root < paths_asset_root_count() && !loaded; root++) {
        snprintf(aob_path, sizeof(aob_path),
                 "%s/BEACHAREA/OBJECT/BEACHAREA/PALM.AOB", paths_asset_root(root));
        snprintf(ama_path, sizeof(ama_path),
                 "%s/BEACHAREA/OBJECT/BEACHAREA/PALM.AMA", paths_asset_root(root));
        memset(&model, 0, sizeof(model));
        loaded = (aob_load_disk(aob_path, &model) != 0);
    }
    if (!loaded) { fprintf(stderr, "[morph-test] PALM.AOB nicht gefunden -- uebersprungen\n"); return; }

    fprintf(stderr, "[morph-test] PALM.AOB: %d Vertices, %d Morphziele, "
            "%d betroffene Vertices, %d Deltas, %d Ruhelagen daneben\n",
            model.vertex_count, model.morph_target_count,
            model.morph_vert_count, model.morph_delta_count,
            model.morph_rest_mismatch);
    morph_chk(model.morph_target_count == 1, "PALM hat genau ein Morphziel");
    morph_chk(model.morph_vert_count == 29, "29 betroffene Vertices");
    morph_chk(model.morph_delta_count == 29, "29 Deltas");
    morph_chk(model.morph_rest_mismatch == 0,
              "jede MELE-Ruhelage trifft ihren Vertex (Basisregel stimmt)");

    r = 0;
    {
        FILE *f = hh_fopen(ama_path, "rb");
        long n; unsigned char *buf;
        if (f) {
            fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
            buf = (n > 0) ? (unsigned char *)malloc((size_t)n) : NULL;
            if (buf && fread(buf, 1, (size_t)n, f) == (size_t)n)
                r = ama_parse(buf, (int)n, 1, &clip);
            free(buf); fclose(f);
        }
    }
    if (!r) { morph_chk(0, "PALM.AMA laesst sich lesen"); return; }

    fprintf(stderr, "[morph-test] PALM.AMA: %d Knoten, %d Spuren, %d Bilder\n",
            clip.node_count, clip.node_count ? clip.nodes[0].track_count : 0,
            ama_frame_count(&clip));
    morph_chk(clip.node_count == 1 &&
              clip.nodes[0].track_count == model.morph_target_count,
              "die .AMA hat genau so viele Spuren wie das Modell Ziele");

    {
        int frames = ama_frame_count(&clip);
        int t, fi, moved;
        float lo = 1e30f, hi = -1e30f;
        float base[3];
        vals = (float *)calloc((size_t)(frames > 0 ? frames : 1), sizeof(float));
        if (!vals) return;
        ama_track_values(&clip.nodes[0], 0, vals, frames);
        for (fi = 0; fi < frames; fi++) {
            if (vals[fi] < lo) lo = vals[fi];
            if (vals[fi] > hi) hi = vals[fi];
        }
        fprintf(stderr, "[morph-test] Spur 0 ueber %d Bilder: %.2f%% .. %.2f%%\n",
                frames, lo, hi);
        morph_chk(frames > 0 && hi > lo, "die Spur bewegt sich ueberhaupt");

        /* Kontrolle: Gewicht 0 darf NICHTS verschieben. */
        {
            int v = model.morph_vert[0];
            float w0 = 0.0f;
            base[0] = model.vertices[v].x;
            base[1] = model.vertices[v].y;
            base[2] = model.vertices[v].z;
            moved = aob_morph_apply(&model, &w0, 1);
            fprintf(stderr, "[morph-test] Kontrolle Gewicht 0: %d Vertices beruehrt, "
                    "Vertex %d verschoben um %.6f\n", moved, v,
                    (double)(model.vertices[v].x - base[0]));
            morph_chk(moved == model.morph_vert_count, "alle betroffenen Vertices angefasst");
            morph_chk(model.vertices[v].x == base[0] &&
                      model.vertices[v].y == base[1] &&
                      model.vertices[v].z == base[2],
                      "Gewicht 0 laesst den Vertex genau auf der Ruhelage");
        }

        /* Wirkung: das groesste Gewicht der Spur gegen die Ruhelage. */
        {
            float wmax = hi, dmax = 0.0f;
            int v;
            aob_morph_apply(&model, &wmax, 1);
            for (t = 0; t < model.morph_vert_count; t++) {
                float dx, dy, dz, d;
                v = model.morph_vert[t];
                dx = model.vertices[v].x - model.morph_vert_rest[t][0];
                dy = model.vertices[v].y - model.morph_vert_rest[t][1];
                dz = model.vertices[v].z - model.morph_vert_rest[t][2];
                d = dx*dx + dy*dy + dz*dz;
                if (d > dmax) dmax = d;
            }
            fprintf(stderr, "[morph-test] bei %.1f%%: groesste Verschiebung %.3f Einheiten\n",
                    wmax, (double)sqrt((double)dmax));
            morph_chk(dmax > 0.0f, "das groesste Gewicht verschiebt wirklich");

            /* Und zurueck: Gewicht 0 stellt die Ruhelage wieder her. */
            {
                float w0 = 0.0f;
                float back = 0.0f;
                aob_morph_apply(&model, &w0, 1);
                for (t = 0; t < model.morph_vert_count; t++) {
                    float dx, dy, dz;
                    v = model.morph_vert[t];
                    dx = model.vertices[v].x - model.morph_vert_rest[t][0];
                    dy = model.vertices[v].y - model.morph_vert_rest[t][1];
                    dz = model.vertices[v].z - model.morph_vert_rest[t][2];
                    back += dx*dx + dy*dy + dz*dz;
                }
                fprintf(stderr, "[morph-test] zurueck auf 0%%: Restabstand %.9f\n", (double)back);
                morph_chk(back == 0.0f, "der Morph ist umkehrbar");
            }
        }
        free(vals);
    }
    ama_free(&clip);

    /* Verallgemeinerung: dieselbe Basisregel ueber ALLE .AOB mit MIXS.
     * Ohne diesen Arm belegt der Test nur, dass PALM funktioniert -- und
     * PALM ist genau der einfachste Fall (ein Objekt, Basis 0). Neun der
     * 31 Bloecke im Korpus haben eine Basis ungleich 0. */
    {
        char cmd[1024], line[1024];
        int files = 0, with_mixs = 0, mismatch_files = 0;
        int targets = 0, deltas = 0, found = 0;
        FILE *fp;
        for (root = 0; root < paths_asset_root_count() && !found; root++) {
            (void)cmd;   /* (1665) find kennt den virtuellen Baum nicht */
            fp = vfs_find_stream(paths_asset_root(root), ".AOB");
            if (!fp) continue;
            while (fgets(line, sizeof(line), fp)) {
                size_t L = strlen(line);
                while (L && (line[L-1] == '\n' || line[L-1] == '\r')) line[--L] = 0;
                found++;
                memset(&model, 0, sizeof(model));
                if (!aob_load_disk(line, &model)) continue;
                files++;
                if (model.morph_vert_count == 0) continue;
                with_mixs++;
                targets += model.morph_target_count;
                deltas  += model.morph_delta_count;
                if (model.morph_rest_mismatch) {
                    mismatch_files++;
                    fprintf(stderr, "[morph-test] RUHELAGE DANEBEN: %s (%d von %d)\n",
                            line, model.morph_rest_mismatch, model.morph_vert_count);
                }
            }
            fclose(fp);
        }
        fprintf(stderr, "[morph-test] Korpus: %d .AOB gelesen, %d mit Morphdaten, "
                "%d Ziele, %d Deltas, %d Dateien mit falscher Ruhelage\n",
                files, with_mixs, targets, deltas, mismatch_files);
        morph_chk(with_mixs > 0, "der Korpus enthaelt ueberhaupt Morphdaten");
        morph_chk(mismatch_files == 0,
                  "die Basisregel haelt in JEDER Datei, nicht nur in PALM");
    }

    fprintf(stderr, "[morph-test] %s (%d Abweichungen)\n",
            g_morph_fail ? "FEHLER" : "in Ordnung", g_morph_fail);
}
