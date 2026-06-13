/*
 * aob_parser.c — Headhunter (Dreamcast) AOB format parser
 */

#include "aob_parser.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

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

/* All known tags */
static const char *KNOWN_TAGS[] = {
    "VERS","NAME","RADI","2DOB","ALPA","TREE","3DTM",
    "PSLI","COLI","LGLI","LINK","CHLD",
    "SURF","SURS","SURE","TEXT","TEXA","SLEN","SIND","UVVE","ARGB","POIN",
    "DYN_","OBJ_","OBJS","3DND","2DND","4OBJ","EOA_","AOA_",
    "ADDI","FILT","BILI","USRC","EEOF",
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
 * Header layout (matches game's aob_loader.c):
 *   byte[0] = vc_byte  (vertex count for simple mode)
 *   byte[1] = cc_byte  (mode indicator: 0 = simple, else complex)
 *   Simple mode  (cc==0, vc<=128): vc vertices, stride 12 (3 floats xyz)
 *   Complex mode (cc!=0):          u16 mode at [vc,cc], then format bytes,
 *                                  then u16 vert_count, u16 comp_count
 */
static int parse_poin(const uint8_t *data, size_t pos, size_t len,
                      float verts[][3], int max_verts, size_t *end_pos)
{
    if (pos + 6 > len) { *end_pos = pos; return 0; }
    uint8_t vc_byte = r8(data, pos + 4);
    uint8_t cc_byte = r8(data, pos + 5);
    size_t  p;
    int     vert_count, comp = 3;

    if (cc_byte == 0 && vc_byte > 0 && vc_byte <= 128) {
        /* Simple mode: vc_byte vertices, stride 12 (3 floats xyz) */
        vert_count = vc_byte;
        p = pos + 6;
    } else {
        /* Complex mode: re-read pos+4..5 as u16 mode indicator */
        uint16_t mode = r16(data, pos + 4);
        p = pos + 6;
        if (mode == 4) { if (p < len) p++; mode = 3; }
        p += (mode > 0 && mode < 4) ? (size_t)mode : 0;
        if (p + 4 > len) { *end_pos = pos + 6; return 0; }
        vert_count = (int)r16(data, p); p += 2;
        uint16_t nc = r16(data, p); p += 2;
        comp = (nc >= 3 && nc <= 4) ? (int)nc : 3;
    }

    if (vert_count > max_verts) vert_count = max_verts;
    int stride = comp * 4, n = 0;
    for (; n < vert_count && p + (size_t)stride <= len; n++, p += stride) {
        verts[n][0] = rf(data, p+0);
        verts[n][1] = rf(data, p+4);
        verts[n][2] = rf(data, p+8);
    }
    *end_pos = p;
    return n;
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
    int pending_bone_slot   = -1; /* slot from last CHLD tag, consumed by next 3DTM */

    /* Temporary POIN buffer */
    static float tmp_verts[AOB_MAX_VERTICES][3];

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
            }
            pos += 6 + n;

        /* ── ALPA ── */
        } else if (tag_eq(tag, "ALPA")) {
            if (cur_obj) cur_obj->alpha = (pos + 5 <= file_len) ? r8(data, pos+4) : 255;
            pos += 5;

        /* ── 3DTM ── (48 bytes = 12 floats) */
        } else if (tag_eq(tag, "3DTM")) {
            if (pos + 52 <= file_len) {
                aob_bone_t bone;
                for (int i = 0; i < 12; i++)
                    bone.m[i] = rf(data, pos + 4 + i * 4);
                bone.slot = pending_bone_slot;
                pending_bone_slot = -1;
                if (model->n_bones < AOB_MAX_BONES)
                    model->bones[model->n_bones++] = bone;
                if (cur_obj && !cur_obj->has_xform) {
                    cur_obj->local_xform = bone;
                    cur_obj->has_xform   = 1;
                }
            }
            pos += 52;

        /* ── TREE ── (u16 child count, 2 bytes only) */
        } else if (tag_eq(tag, "TREE")) {
            pending_bone_slot = -1;
            pos += 6;

        /* ── CHLD ── (u16 bone slot) — save slot; next 3DTM will consume it */
        } else if (tag_eq(tag, "CHLD")) {
            if (pos + 6 <= file_len)
                pending_bone_slot = (int)r16(data, pos + 4);
            pos += 6;

        /* ── LINK ── (uint16 count + count*uint32 bone references) */
        } else if (tag_eq(tag, "LINK")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + (size_t)n * 4;

        /* ── PSLI / COLI / LGLI ── (uint16 count + count*uint16) */
        } else if (tag_eq(tag, "PSLI") || tag_eq(tag, "COLI") ||
                   tag_eq(tag, "LGLI")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + (size_t)n * 2;

        /* ── SURF ── count of surfaces; actual creation deferred to SURS */
        } else if (tag_eq(tag, "SURF")) {
            if (pos + 6 > file_len) break;
            surf_n_remaining = (int)r16(data, pos + 4);
            pos += 6;  /* no descriptor bytes to skip at top level */

        /* ── TEXT ── */
        } else if (tag_eq(tag, "TEXT")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (cur_surf) {
                size_t copy = (n < AOB_NAME_LEN - 1) ? n : AOB_NAME_LEN - 1;
                memcpy(cur_surf->texture, data + pos + 6, copy);
                cur_surf->texture[copy] = '\0';
                /* Strip null */
                for (size_t i = 0; i < copy; i++)
                    if (cur_surf->texture[i] == '\0') break;
            }
            pos += 6 + n;

        /* ── TEXA ── */
        } else if (tag_eq(tag, "TEXA")) {
            if (pos + 6 > file_len) break;
            size_t p2 = pos + 4;
            texa_count = 0;
            /* Read names until we hit a known tag or run out */
            while (p2 + 2 < file_len && texa_count < AOB_MAX_TEXA_NAMES) {
                /* Peek: if next 4 bytes are a known tag, stop */
                if (p2 + 4 <= file_len && is_known_tag(data + p2)) break;
                uint16_t nlen = r16(data, p2); p2 += 2;
                if (nlen == 0 || p2 + nlen > file_len) break;
                size_t copy = (nlen < AOB_NAME_LEN) ? nlen : AOB_NAME_LEN - 1;
                memcpy(texa_names[texa_count], data + p2, copy);
                texa_names[texa_count][copy] = '\0';
                texa_count++;
                p2 += nlen;
                /* 4-byte padding after first entry in some files */
                if (texa_count == 1 && p2 + 4 <= file_len &&
                    !is_known_tag(data + p2)) {
                    /* skip padding if it doesn't look like a tag length */
                    uint16_t peek = r16(data, p2);
                    if (peek == 0 || peek > 128) p2 += 4;
                }
            }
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

        /* ── SIND ── */
        } else if (tag_eq(tag, "SIND")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            if (cur_surf) {
                int count = (n < AOB_MAX_INDICES) ? n : AOB_MAX_INDICES;
                for (int i = 0; i < count; i++)
                    cur_surf->indices[i] = r16(data, pos + 6 + i * 2);
                cur_surf->n_indices = count;
            }
            /* Detect DL section: untagged 4×n bytes immediately after SIND data.
             * Layout: DL_A[n×u16] + DL_B[n×u16].  DL_A is a full-domain index
             * buffer; comparing with SIND identifies UV-seam duplicate vertices
             * (DL_A value ≥ total_vertices, SIND value < total_vertices at same P).
             * We store hints now; build_seam_map() resolves them after POIN. */
            if (cur_surf && n > 0) {
                size_t sind_end = pos + 6 + (size_t)n * 2;
                size_t next_known = next_tag(data, sind_end, file_len);
                if (next_known > sind_end &&
                    (next_known - sind_end) == (size_t)n * 4) {
                    int cnt = (int)n;
                    for (int i = 0; i < cnt && model->n_seam_hints < 8192; i++) {
                        model->seam_hints_dl  [model->n_seam_hints] =
                            r16(data, sind_end + (size_t)i * 2);
                        model->seam_hints_sind[model->n_seam_hints] =
                            cur_surf->indices[i];
                        model->n_seam_hints++;
                    }
                }
            }
            pos += 6 + (size_t)n * 2;

        /* ── UVVE ── (skip for now; vertices use u=0,v=0 until UV support added) */
        } else if (tag_eq(tag, "UVVE")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            pos += 6 + (size_t)n * 8;

        /* ── ARGB ── per-vertex colour into global buffer */
        } else if (tag_eq(tag, "ARGB")) {
            if (pos + 6 > file_len) break;
            uint16_t n = r16(data, pos + 4);
            /* ARGB data is associated with the most recently parsed POIN block;
               indices into the global buffer start at total_vertices - last_poin_n.
               As a conservative approach just skip it — colour defaults to white. */
            pos += 6 + (size_t)n * 4;

        /* ── POIN ── append to global vertex buffer (indices are absolute) */
        } else if (tag_eq(tag, "POIN")) {
            size_t end_pos = pos;
            int n = parse_poin(data, pos, file_len,
                               tmp_verts, AOB_MAX_VERTICES, &end_pos);
            int cap = AOB_MAX_VERTICES * 4 - model->total_vertices;
            int count = (n < cap) ? n : cap;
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

        /* ── IND\x04 ── skip tag; sub-tags (SURF/SURS/SIND/POIN) parsed inline */
        } else if (tag[0]=='I' && tag[1]=='N' && tag[2]=='D' && tag[3]==0x04) {
            pos += 4;

        /* ── SURS ── start of next surface in the sequence set up by SURF */
        } else if (tag_eq(tag, "SURS")) {
            if (surf_n_remaining > 0 && cur_obj &&
                cur_obj->n_surfaces < AOB_MAX_SURFACES) {
                cur_surf = &cur_obj->surfaces[cur_obj->n_surfaces++];
                memset(cur_surf, 0, sizeof(*cur_surf));
                cur_surf->alpha = cur_obj->alpha;
                surf_n_remaining--;
            }
            pos += 4;

        /* ── Section markers (no payload) ── */
        } else if (tag_eq(tag, "BONE") || tag_eq(tag, "SURE") ||
                   tag_eq(tag, "FILT") || tag_eq(tag, "BILI") ||
                   tag_eq(tag, "DYN_") || tag_eq(tag, "OBJ_") ||
                   tag_eq(tag, "OBJS") || tag_eq(tag, "3DND") ||
                   tag_eq(tag, "2DND") || tag_eq(tag, "4OBJ") ||
                   tag_eq(tag, "EOA_") || tag_eq(tag, "AOA_") ||
                   tag_eq(tag, "ADDI") || tag_eq(tag, "USRC") ||
                   tag_eq(tag, "2DOB") || tag_eq(tag, "EEOF")) {
            pos += 4;

        } else {
            /* Unknown — advance 2 bytes and re-scan */
            pos += 2;
        }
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

/* ── Build UV-seam vertex map from DL hints ──────────────────────────────── */
/*
 * Called after parse_tagstream (which fills seam_hints_* and total_vertices).
 * For each hint where DL_A[P] >= total_vertices and SIND[P] < total_vertices,
 * the DL_A value is a UV-seam duplicate of the SIND value (same XYZ, diff UV).
 * Writes into seam_vertex_map[oob_idx] = base_vertex_idx.
 */
static void build_seam_map(aob_model_t *model)
{
    memset(model->seam_vertex_map, 0xFF, sizeof(model->seam_vertex_map));

    uint32_t nv = (uint32_t)model->total_vertices;
    for (int i = 0; i < model->n_seam_hints; i++) {
        uint16_t d = model->seam_hints_dl  [i];
        uint16_t s = model->seam_hints_sind[i];
        if (d >= nv && d < 512 &&
            s < nv &&
            model->seam_vertex_map[d] < 0) {
            model->seam_vertex_map[d] = (int16_t)s;
        }
    }

    int n_mapped = 0;
    for (int i = 0; i < 512; i++)
        if (model->seam_vertex_map[i] >= 0) n_mapped++;
    if (n_mapped)
        printf("  Seam vertices: %d resolved via DL section\n", n_mapped);
}

/* ── Build merged index array ────────────────────────────────────────────── */
/*
 * Vertices are already in model->all_vertices[] (filled by POIN in the tag
 * stream).  SIND indices are absolute into that buffer.  Indices that are
 * out-of-range (UV-seam duplicates with no stored POIN position) become
 * PRIM_RESTART to cut the strip cleanly rather than referencing zero memory.
 */
/* Sentinel used as GL_PRIMITIVE_RESTART index between surface strips. */
#define PRIM_RESTART_IDX 0xFFFFFFFFu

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
                 * Out-of-range indices (UV-seam duplicates with no stored position)
                 * become PRIM_RESTART to cut the strip cleanly. */
                int idx = 0;
                for (int s = 0; s < surf->n_strips && idx < surf->n_indices; s++) {
                    int slen = surf->strip_lens[s];
                    for (int i = 0; i < slen && idx < surf->n_indices; i++, idx++) {
                        if (model->total_indices + 1 >= cap) goto done;
                        uint32_t raw = (uint32_t)surf->indices[idx];
                        model->all_indices[model->total_indices++] =
                            (raw < (uint32_t)model->total_vertices)
                            ? raw
                            : (raw < 512 && model->seam_vertex_map[raw] >= 0)
                              ? (uint32_t)model->seam_vertex_map[raw]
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
                        : PRIM_RESTART_IDX;  /* UV-seam dup (DYNA, not yet parsed) */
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

/* ── Public: aob_load ────────────────────────────────────────────────────── */
int aob_load(aob_model_t *model, const char *path)
{
    memset(model, 0, sizeof(*model));
    strncpy(model->filename, path, sizeof(model->filename) - 1);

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

    build_seam_map(model);
    build_merged(model);
    compute_bbox(model);
    return 1;
}

void aob_free(aob_model_t *model)
{
    (void)model; /* fixed-size arrays — nothing to free */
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
