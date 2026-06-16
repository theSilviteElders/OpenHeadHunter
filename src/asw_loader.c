#include "asw_loader.h"
#include "ahf_manager.h"
#include "aob_loader.h"
#include "kamui2.h"
#include "object.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int buf_read(void *dst, int size, int count, const uint8_t *buf, int *offset, int total)
{
    int needed = size * count;
    if (*offset + needed > total) return 0;
    memcpy(dst, buf + *offset, needed);
    *offset += needed;
    return 1;
}

static float read_float(const uint8_t *data, int *off, int total)
{
    float v = 0;
    buf_read(&v, 4, 1, data, off, total);
    return v;
}

static int parse_name_tag(const uint8_t *data, int offset, int total,
                           char *out, int out_max)
{
    uint16_t len = 0;
    if (!buf_read(&len, 2, 1, data, &offset, total)) return offset;
    if (len == 0) { if (out && out_max > 0) out[0] = '\0'; return offset; }
    int copy = len;
    if (copy > out_max - 1) copy = out_max - 1;
    if (offset + len > total) copy = total - offset;
    if (out && copy > 0) {
        memcpy(out, data + offset, copy);
        out[copy] = '\0';
    }
    offset += len;
    return offset;
}

static int is_mesh_subtag(uint32_t tag)
{
    switch (tag) {
    case TAG_POIN: case TAG_SIND: case TAG_UVVE:
    case TAG_TEXT: case TAG_SURS: case TAG_SLEN:
    case TAG_FILT: case TAG_BILI: case TAG_SURE:
    case TAG_ARGB: case TAG_EEOF: case TAG_RADI:
    case TAG_BBOX: case TAG_ALPA: case TAG_POS_:
    case TAG_LMAP: case TAG_SURF: case TAG_IND4:
    case TAG_OBJE: case TAG_3DTM: case TAG_TEXA:
    case TAG_MATR: case TAG_2DOB: case TAG_OMNI:
        return 1;
    default:
        return 0;
    }
}

static int find_mesh_subtag(const uint8_t *data, int offset, int total)
{
    for (int i = offset; i < total - 4; i++) {
        uint32_t tag;
        memcpy(&tag, data + i, 4);
        if (is_mesh_subtag(tag) || tag == TAG_OBJE || tag == TAG_EEOF)
            return i;
    }
    return -1;
}

static int parse_ind4_subtags(const uint8_t *data, int offset, int end, AOBModel *model)
{
    while (offset + 4 <= end) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG_SURS: case TAG_SURE:
        case TAG_FILT: case TAG_BILI:
            continue;

        case TAG_TEXT: {
            uint16_t len = 0;
            if (!buf_read(&len, 2, 1, data, &offset, end)) goto done;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int copy = len;
                if (copy > 63) copy = 63;
                if (offset + copy <= end) {
                    memcpy(model->surf_texture[si], data + offset, copy);
                    model->surf_texture[si][copy] = '\0';
                }
            }
            offset += len;
            continue;
        }

        case TAG_SLEN:
            offset += 6;
            continue;

        case TAG_SIND: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) goto done;
            int max = (end - offset) / 2;
            if (cnt > max) cnt = max;
            if (cnt > AOB_MAX_INDICES - model->index_count)
                cnt = AOB_MAX_INDICES - model->index_count;
            for (int i = 0; i < cnt && offset + 2 <= end; i++) {
                uint16_t idx;
                memcpy(&idx, data + offset, 2);
                offset += 2;
                model->indices[model->index_count++] = idx;
            }
            if (model->surface_count > 0)
                model->surf_idx_count[model->surface_count - 1] = cnt;
            continue;
        }

        case TAG_UVVE: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) goto done;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
            for (int i = 0; i < cnt && offset + 8 <= end; i++) {
                float u = read_float(data, &offset, end);
                float v = read_float(data, &offset, end);
                if (model->uv_count < AOB_MAX_UVS) {
                    model->uvs[model->uv_count].u = u;
                    model->uvs[model->uv_count].v = v;
                    model->uv_count++;
                }
            }
            continue;
        }

        case TAG_ARGB: {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, end);
            offset += cnt * 4;
            continue;
        }

        case TAG_POIN: {
            if (offset + 2 > end) continue;
            uint8_t vc_byte = data[offset];
            uint8_t cc_byte = data[offset + 1];
            offset += 2;

            uint16_t vert_count = 0, comp = 3;
            int data_off;
            if (cc_byte == 0 && vc_byte > 0 && vc_byte <= 128) {
                vert_count = vc_byte;
                data_off = offset;
            } else {
                uint16_t mode = 0;
                buf_read(&mode, 2, 1, data, &offset, end);
                if (mode == 4) { offset++; mode = 3; }
                int rf = (mode < 4) ? mode : 3;
                for (int i = 0; i < rf && offset < end; i++) offset++;
                if (offset + 4 <= end) {
                    memcpy(&vert_count, data + offset, 2); offset += 2;
                    memcpy(&comp, data + offset, 2); offset += 2;
                }
                if (comp == 0 || comp > 4) comp = 4;
                data_off = offset;
            }

            int stride = comp * 4;
            int data_end = data_off + vert_count * stride;
            if (data_end > end) data_end = end;
            if (vert_count > AOB_MAX_VERTICES - model->vertex_count)
                vert_count = AOB_MAX_VERTICES - model->vertex_count;

            offset = data_off;
            for (int i = 0; i < vert_count; i++) {
                if (offset + stride > end) break;
                float vals[4] = {0,0,0,0};
                for (int c = 0; c < (int)comp && c < 4 && offset + 4 <= end; c++) {
                    memcpy(&vals[c], data + offset, 4);
                    offset += 4;
                }
                model->vertices[model->vertex_count].x = vals[0];
                model->vertices[model->vertex_count].y = vals[1];
                model->vertices[model->vertex_count].z = vals[2];
                model->vertex_count++;
            }
            int consumed = vert_count * stride;
            offset = data_off + consumed;
            continue;
        }

        case TAG_TEXA: {
            model->texa_count = 0;
            offset += 2; // skip ambiguous count/field
            while (offset < end && model->texa_count < AOB_MAX_SURFACES) {
                uint32_t probe;
                if (offset + 4 > end) break;
                memcpy(&probe, data + offset, 4);
                // Check if we've hit a known sub-tag
                if (probe == TAG_FILT || probe == TAG_BILI ||
                    probe == TAG_TEXT || probe == TAG_SLEN ||
                    probe == TAG_SIND || probe == TAG_UVVE ||
                    probe == TAG_ARGB || probe == TAG_POIN ||
                    probe == TAG_SURS || probe == TAG_SURE ||
                    probe == TAG_EEOF || probe == TAG_3DTM) {
                    if (probe != TAG_TEXA) break;
                }
                int slen = (int)strnlen((const char *)data + offset, end - offset);
                if (slen < 3) { offset++; continue; }
                int copy = slen;
                if (copy > 63) copy = 63;
                memcpy(model->texa_names[model->texa_count], data + offset, copy);
                model->texa_names[model->texa_count][copy] = '\0';
                model->texa_count++;
                offset += slen + 1;
            }
            continue;
        }

        case TAG_IND4: {
            // Nested IND\x04 — skip u16 count, find first sub-tag, parse
            offset += 2;
            int sub_start = find_mesh_subtag(data, offset, end);
            if (sub_start < 0) goto done;
            offset = parse_ind4_subtags(data, sub_start, end, model);
            continue;
        }

        case TAG_3DTM:
            offset += 48;
            continue;

        case TAG_EEOF:
            goto done;

        default:
            // Unknown tag — stop to avoid scanning past object boundaries
            goto done;
        }
    }
done:
    return offset;
}

static int parse_inline_mesh(const uint8_t *data, int offset, int end,
                              AOBModel *model, float pos_out[3])
{
    memset(model, 0, sizeof(*model));
    pos_out[0] = pos_out[1] = pos_out[2] = 0;

    // Scan forward to first known mesh tag, skipping count bytes /
    // alignment padding / unknown leading metadata.
    int scan = offset;
    while (scan + 4 <= end) {
        uint32_t p;
        memcpy(&p, data + scan, 4);
        if (is_mesh_subtag(p)) break;
        scan++;
    }
    if (scan + 4 <= end) offset = scan;

    while (offset + 4 <= end) {
        uint32_t tag;
        if (offset + 4 > end) break;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG_3DTM:
            offset += 48;
            break;

        case TAG_RADI: {
            if (offset + 4 <= end) {
                float r;
                memcpy(&r, data + offset, 4);
                model->radius = r;
                offset += 4;
            }
            break;
        }

        case TAG_BBOX:
            offset += 24;
            break;

        case TAG_ALPA:
            offset += 1;
            break;

        case TAG_POS_:
            if (offset + 12 <= end) {
                memcpy(&pos_out[0], data + offset, 4);
                memcpy(&pos_out[1], data + offset + 4, 4);
                memcpy(&pos_out[2], data + offset + 8, 4);
                offset += 12;
            }
            break;

        case TAG_LMAP:
            offset += 4;
            break;

        case TAG_SURF: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            offset += cnt * 12;
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surf_bone[model->surface_count] = -1;
                model->surface_count++;
            }
            break;
        }

        case TAG_SIND: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            int max = (end - offset) / 2;
            if (cnt > max) cnt = max;
            if (cnt > AOB_MAX_INDICES - model->index_count)
                cnt = AOB_MAX_INDICES - model->index_count;
            for (int i = 0; i < cnt && offset + 2 <= end; i++) {
                uint16_t idx;
                memcpy(&idx, data + offset, 2);
                offset += 2;
                model->indices[model->index_count++] = idx;
            }
            if (model->surface_count > 0)
                model->surf_idx_count[model->surface_count - 1] = cnt;
            break;
        }

        case TAG_TEXT: {
            uint16_t len = 0;
            if (!buf_read(&len, 2, 1, data, &offset, end)) break;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int copy = len;
                if (copy > 63) copy = 63;
                if (offset + copy <= end) {
                    memcpy(model->surf_texture[si], data + offset, copy);
                    model->surf_texture[si][copy] = '\0';
                }
            }
            offset += len;
            break;
        }

        case TAG_UVVE: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
            for (int i = 0; i < cnt && offset + 8 <= end; i++) {
                float u, v;
                memcpy(&u, data + offset, 4); offset += 4;
                memcpy(&v, data + offset, 4); offset += 4;
                if (model->uv_count < AOB_MAX_UVS) {
                    model->uvs[model->uv_count].u = u;
                    model->uvs[model->uv_count].v = v;
                    model->uv_count++;
                }
            }
            break;
        }

        case TAG_ARGB: {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, end);
            offset += cnt * 4;
            break;
        }

        case TAG_POIN: {
            if (offset + 2 > end) break;
            uint8_t vc_byte = data[offset];
            uint8_t cc_byte = data[offset + 1];
            fprintf(stderr, "[asw_mesh] POIN vc=%u cc=%u\n", vc_byte, cc_byte);
            offset += 2;

            uint16_t vert_count = 0, comp = 3;
            int data_off;
            if (cc_byte == 0 && vc_byte > 0 && vc_byte <= 128) {
                vert_count = vc_byte;
                data_off = offset;
            } else {
                uint16_t mode = 0;
                buf_read(&mode, 2, 1, data, &offset, end);
                if (mode == 4) { offset++; mode = 3; }
                int rf = (mode < 4) ? mode : 3;
                for (int i = 0; i < rf && offset < end; i++) offset++;
                if (offset + 4 <= end) {
                    memcpy(&vert_count, data + offset, 2); offset += 2;
                    memcpy(&comp, data + offset, 2); offset += 2;
                }
                if (comp == 0 || comp > 4) comp = 4;
                data_off = offset;
            }

            int stride = comp * 4;
            int data_end = data_off + vert_count * stride;
            if (data_end > end) data_end = end;
            if (vert_count > AOB_MAX_VERTICES - model->vertex_count)
                vert_count = AOB_MAX_VERTICES - model->vertex_count;

            offset = data_off;
            for (int i = 0; i < vert_count; i++) {
                if (offset + stride > end) break;
                float vals[4] = {0,0,0,0};
                for (int c = 0; c < (int)comp && c < 4 && offset + 4 <= end; c++) {
                    memcpy(&vals[c], data + offset, 4);
                    offset += 4;
                }
                model->vertices[model->vertex_count].x = vals[0];
                model->vertices[model->vertex_count].y = vals[1];
                model->vertices[model->vertex_count].z = vals[2];
                model->vertex_count++;
            }
            int consumed = vert_count * stride;
            offset = data_off + consumed;
            break;
        }

        case TAG_IND4: {
            offset += 2;
            int sub_start = find_mesh_subtag(data, offset, end);
            if (sub_start < 0) break;
            offset = parse_ind4_subtags(data, sub_start, end, model);
            break;
        }

        case TAG_SLEN:
            offset += 6;
            break;
        case TAG_SURS: case TAG_SURE:
        case TAG_FILT: case TAG_BILI:
            break;

        case TAG_OBJE:
            goto done;

        case TAG_EEOF:
        case TAG_EOF_:
            goto done;

        case TAG_OBJS:
            goto done;

        // Non-geometry metadata tags — skip past their payload to reach POIN/SURF
        case TAG_SUN_:
            offset += 24;
            break;
        case TAG_NOPO:
            offset += 4;
            break;
        case TAG_HOTS:
            offset += 4;
            break;
        case TAG_FALL:
            offset += 4;
            break;
        case TAG_INTE:
            offset += 4;
            break;
        case TAG_CONT:
            offset += 4;
            break;
        case TAG_FSUR:
            offset += 3;
            break;
        case TAG_LODM:
            offset += 10;
            break;
        case TAG_COLA:
            offset += 4;
            break;
        case TAG_MATR:
            if (offset + 48 <= end) {
                memcpy(&pos_out[0], data + offset + 12, 4);
                memcpy(&pos_out[1], data + offset + 28, 4);
                memcpy(&pos_out[2], data + offset + 44, 4);
                offset += 48;
            }
            break;
        case TAG_2DOB:
            break;
        case TAG_OMNI:
            offset += 24;
            break;

        default:
            goto done;
        }
    }

done:
    if (model->vertex_count > 0 && model->index_count == 0) {
        for (int i = 0; i < model->vertex_count; i++)
            model->indices[model->index_count++] = i;
        for (int si = 0; si < model->surface_count; si++) {
            if (model->surf_idx_count[si] == 0)
                model->surf_idx_count[si] = model->index_count;
        }
    }
    return offset;
}

// 27 BSPG sub-object tags (from FUN_8c0bdd40 dispatch table)
const uint32_t bspg_sub_tags[27] = {
    TAG_NAME,  // 0  — object name (string)
    TAG_OBLI,  // 1  — oblique/transform data (FUN_8c0b8638)
    TAG_ALPA,  // 2  — alpha/transparency (1 byte)
    TAG_SHAD,  // 3  — shadow (u16 count + optional u16)
    TAG_2DOB,  // 4  — 2D object (FUN_8c0b885a)
    TAG_3DND,  // 5  — 3D node flag (local_28[1] = 0)
    TAG_2DND,  // 6  — 2D node flag (local_28[1] = 1)
    TAG_2DPS,  // 7  — 2D polygon strip (flags + 12 bytes)
    TAG_LINK,  // 8  — link/hierarchy (u16 count + u32 array of surface indices)
    TAG_UVVE,  // 9  — UV vertex data (u16 count + 8-byte entries)
    TAG_UVAN,  // 10 — UV animation (complex: u16 + alloc 0x18 struct + per-entry data)
    TAG_ARGB,  // 11 — alpha RGB color (u16 count + u32 array)
    TAG_NVER,  // 12 — normal vertex (u16 count + f32*3 array)
    TAG_NLNK,  // 13 — normal link (u16 count + u32 array)
    TAG_NOLK,  // 14 — normal lookup (u16 count + u32 array)
    TAG_POIN,  // 15 — points/vertices (u16 count + f32*3 array via FUN_8c0b8a06)
    TAG_BPNT,  // 16 — bone point (u16 count + data via FUN_8c0b8a06)
    TAG_BWGT,  // 17 — bone weight (u16 count + 16-byte bone-weight entries)
    TAG_BLNK,  // 18 — bone link (u16 count + u32 array)
    TAG_SURF,  // 19 — surface (u16 count + 16-byte surface entries)
    TAG_SURS,  // 20 — surface sub-data (increments counter, calls FUN_8c0b935c)
    TAG_MIXS,  // 21 — mix surface (FUN_8c0bf1bc)
    TAG_C2NI,  // 22 — C2 normal index (error: not supported)
    TAG_N2CI,  // 23 — normal-to-C2 index (error: not supported)
    TAG_OBJE,  // 24 — object entry marker (increments counter, terminates)
    TAG_COLA,  // 25 — collision data (0xf8-byte struct with vertex arrays)
    TAG_VALP,  // 26 — value palette (no-op)
};

void bspg_free(BSPGGeometry *geo)
{
    if (geo->vertices) { free(geo->vertices); geo->vertices = NULL; }
    if (geo->normals) { free(geo->normals); geo->normals = NULL; }
    if (geo->indices) { free(geo->indices); geo->indices = NULL; }
    if (geo->face_vert_counts) { free(geo->face_vert_counts); geo->face_vert_counts = NULL; }
    if (geo->face_indices_ptr) { free(geo->face_indices_ptr); geo->face_indices_ptr = NULL; }
    if (geo->pair8_data) { free(geo->pair8_data); geo->pair8_data = NULL; }
    if (geo->pair13_data) { free(geo->pair13_data); geo->pair13_data = NULL; }
    if (geo->pair14_data) { free(geo->pair14_data); geo->pair14_data = NULL; }
    if (geo->pair18_data) { free(geo->pair18_data); geo->pair18_data = NULL; }
    if (geo->pair8b_data) { free(geo->pair8b_data); geo->pair8b_data = NULL; }
    if (geo->pair9_data) { free(geo->pair9_data); geo->pair9_data = NULL; }
    if (geo->type_indices) { free(geo->type_indices); geo->type_indices = NULL; }
    if (geo->subobjs) {
        for (int i = 0; i < geo->subobj_count; i++)
            bspg_subobj_free(&geo->subobjs[i]);
        free(geo->subobjs);
        geo->subobjs = NULL;
    }
    if (geo->raw_payload) { free(geo->raw_payload); geo->raw_payload = NULL; }
    if (geo->compact_subobjs) { free(geo->compact_subobjs); geo->compact_subobjs = NULL; }
    if (geo->bspt_planes) { free(geo->bspt_planes); geo->bspt_planes = NULL; }
    if (geo->gbsp_raw) { free(geo->gbsp_raw); geo->gbsp_raw = NULL; }
    memset(geo, 0, sizeof(*geo));
}

// Match a 4-byte tag against the 27 entry dispatch table.
// Returns the case index (0-26) on match, or -1 if no match.
static int bspg_dispatch_match(uint32_t tag)
{
    for (int i = 0; i < 27; i++) {
        if (tag == bspg_sub_tags[i])
            return i;
    }
    return -1;
}

// Read a 4-byte tag from the data stream at *offset.
// Returns the tag value, advancing offset by 4.
static uint32_t read_tag(const uint8_t *data, int *offset)
{
    uint32_t tag;
    memcpy(&tag, data + *offset, 4);
    *offset += 4;
    return tag;
}

// Read a u16 from the data stream at *offset, advancing offset by 2.
static uint16_t read_u16(const uint8_t *data, int *offset, int total)
{
    if (*offset + 2 > total) return 0;
    uint16_t v;
    memcpy(&v, data + *offset, 2);
    *offset += 2;
    return v;
}

// Read a block of raw bytes from the stream.
static int read_block(const uint8_t *data, int *offset, int total, void *dst, int size)
{
    if (*offset + size > total) return -1;
    memcpy(dst, data + *offset, size);
    *offset += size;
    return 0;
}

// Allocate and copy a block from the stream, storing the pointer.
static void *read_alloc_block(const uint8_t *data, int *offset, int total, int elem_size, int count)
{
    int bytes = elem_size * count;
    if (bytes <= 0 || *offset + bytes > total) return NULL;
    void *p = malloc(bytes);
    if (p) {
        memcpy(p, data + *offset, bytes);
        *offset += bytes;
    }
    return p;
}

// Parse a tagged sub-object data stream (the 27-entry FUN_8c0bdd40 dispatch).
// Reads tags from 'data' starting at *offset, processes each tag's payload,
// and stores results in 'out'. Stops when TAG_OBJE (case 24) is encountered
// or the stream ends. Returns the bytes consumed, or <0 on error.
// 'out' must be zeroed before calling.
int bspg_parse_subobj_stream(const uint8_t *data, int size, int *offset,
                              BSPGSubObject *out)
{
    while (*offset + 4 <= size) {
        uint32_t tag = read_tag(data, offset);
        int idx = bspg_dispatch_match(tag);
        if (idx < 0) {
            // Unknown tag — rewind and stop
            *offset -= 4;
            return 0;
        }

        switch (idx) {
        case 0: // NAME
            out->name_count = read_u16(data, offset, size);
            if (out->name_count > 0) {
                out->name_data = (uint8_t *)read_alloc_block(data, offset, size, 1, out->name_count);
            }
            break;

        case 1: // OBLI — FUN_8c0b8638: u16 fc + 0..4 cond. bytes + u16 count2 + u16 num_floats + count2*num_floats*4
            {
                uint16_t fc = read_u16(data, offset, size);
                if (fc != 0) {
                    int extra = (fc == 4) ? 4 : (int)fc; // fc==4 reads 1 pre-byte + fc-1 = 4 total
                    if (extra > 4) extra = 4;
                    for (int ei = 0; ei < extra && *offset < size; ei++)
                        (*offset)++;
                }
                uint16_t count2    = read_u16(data, offset, size);
                uint16_t num_floats = read_u16(data, offset, size);
                if (num_floats > 4) num_floats = 4;
                out->obli_count = count2;
                out->obli_data = (float *)read_alloc_block(data, offset, size, 4, count2 * num_floats);
            }
            break;

        case 2: // ALPA — alpha byte
            read_block(data, offset, size, &out->alpha, 1);
            break;

        case 3: // SHAD — shadow data
            out->shadow_u1 = read_u16(data, offset, size);
            if (out->shadow_u1 != 0)
                out->shadow_u2 = read_u16(data, offset, size);
            break;

        case 4: // 2DOB — FUN_8c0b885a: read u16 flag; if != 0 read another u16
            {
                uint16_t flag = read_u16(data, offset, size);
                if (flag != 0)
                    read_u16(data, offset, size);
                out->has_2dob = 1;
            }
            break;

        case 5: // 3DND — 3D node flag (clear)
            out->is_3d = 0;
            break;

        case 6: // 2DND — 2D node flag (set)
            out->is_3d = 1;
            break;

        case 7: // 2DPS — 2D polygon strip
            out->is_3d = 1;
            out->is_2dps = 1;
            read_block(data, offset, size, out->ps_data, 12);
            break;

        case 8: // LINK — FUN_8c0ba380: count * 4 bytes (two u16s per slot)
            out->link_count = read_u16(data, offset, size);
            out->link_data = (uint16_t *)read_alloc_block(data, offset, size, 4, out->link_count);
            break;

        case 9: // UVVE — UV data (8-byte entries: u16 pair + 4-byte float pair)
            out->uvve_count = read_u16(data, offset, size);
            out->uvve_data = (uint8_t *)read_alloc_block(data, offset, size, 8, out->uvve_count);
            break;

        case 10: // UVAN — UV animation
            {
                int saved = *offset;
                // Complex: allocate 0x18 struct, read u16 pairs
                // For now, estimate size and skip
                uint16_t uvan_count = read_u16(data, offset, size);
                int skip = uvan_count * 8; // estimate
                *offset = saved + 2 + skip;
                if (*offset > size) *offset = size;
            }
            break;

        case 11: // ARGB — color data
            out->argb_count = read_u16(data, offset, size);
            out->argb_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->argb_count);
            break;

        case 12: // NVER — normal vectors
            out->nver_count = read_u16(data, offset, size);
            out->nver_data = (float *)read_alloc_block(data, offset, size, 12, out->nver_count);
            break;

        case 13: // NLNK — normal link
            out->nlnk_count = read_u16(data, offset, size);
            out->nlnk_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->nlnk_count);
            break;

        case 14: // NOLK — normal lookup
            out->nolk_count = read_u16(data, offset, size);
            out->nolk_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->nolk_count);
            break;

        case 15: // POIN — vertex positions
            out->poin_count = read_u16(data, offset, size);
            out->poin_data = (float *)read_alloc_block(data, offset, size, 12, out->poin_count);
            break;

        case 16: // BPNT — bone point
            out->bpnt_count = read_u16(data, offset, size);
            out->bpnt_data = (float *)read_alloc_block(data, offset, size, 12, out->bpnt_count);
            break;

        case 17: // BWGT — variable per entry: u16 + f32 + u16 child_cnt + child_cnt*(u16+f32) = 8+child*6
            {
                out->bwgt_count = read_u16(data, offset, size);
                for (uint16_t bwi = 0; bwi < out->bwgt_count && *offset + 8 <= size; bwi++) {
                    *offset += 2; // u16 bone_idx
                    *offset += 4; // f32 weight
                    uint16_t child_cnt = read_u16(data, offset, size);
                    int cbytes = (int)child_cnt * 6; // child_cnt * (u16 + f32)
                    if (*offset + cbytes > size) { *offset = size; break; }
                    *offset += cbytes;
                }
            }
            break;

        case 18: // BLNK — bone link
            out->blnk_count = read_u16(data, offset, size);
            out->blnk_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->blnk_count);
            break;

        case 19: // SURF — surface (16-byte entries)
            out->surf_count = read_u16(data, offset, size);
            out->surf_data = (uint8_t *)read_alloc_block(data, offset, size, 16, out->surf_count);
            break;

        case 20: // SURS — surface sub-data
            out->surs_count++;
            // FUN_8c0b935c processes surface; we skip its inline data
            break;

        case 21: // MIXS — mix surface
            // FUN_8c0bf1bc handles this; skip for now
            break;

        case 22: // C2NI — terminates sub-object (same as OBJE per Ghidra fall-through)
        case 23: // N2CI — terminates sub-object (same as OBJE per Ghidra fall-through)
            out->terminated = 1;
            return *offset;

        case 24: // OBJE — end of sub-object
            out->terminated = 1;
            return *offset; // success

        case 25: // COLA — collision data
            // Allocates 0xf8-byte struct, reads ~30 u16 fields + float arrays
            {
                // COLA reads: 7 u16 fields, then a loop, then a big float array
                uint16_t cola_u1 = read_u16(data, offset, size); // +4
                uint16_t cola_u2 = read_u16(data, offset, size); // +0
                read_u16(data, offset, size); // +0xdc
                read_u16(data, offset, size); // +0xc8
                read_u16(data, offset, size); // +0xcc
                read_u16(data, offset, size); // +0xd0
                read_u16(data, offset, size); // +0xec
                uint16_t cola_extra = read_u16(data, offset, size);
                // Loop: cola_u2 iterations, each reads 3 u16 values
                for (uint16_t ci = 0; ci < cola_u2 && *offset + 6 <= size; ci++) {
                    *offset += 6; // skip 3 u16s
                }
                // Big float array: (cola_u2 + 1) * cola_u1 * 4 bytes
                int float_count = (cola_u2 + 1) * cola_u1;
                *offset += float_count * 4;
                if (*offset > size) *offset = size;
                (void)cola_extra;
            }
            break;

        case 26: // VALP — no-op
            break;
        }
    }
    return *offset;
}

// Free a BSPGSubObject's dynamically allocated members
void bspg_subobj_free(BSPGSubObject *so)
{
    free(so->name_data);   so->name_data = NULL;
    free(so->obli_data);   so->obli_data = NULL;
    free(so->link_data);   so->link_data = NULL;
    free(so->uvve_data);   so->uvve_data = NULL;
    free(so->argb_data);   so->argb_data = NULL;
    free(so->nver_data);   so->nver_data = NULL;
    free(so->nlnk_data);   so->nlnk_data = NULL;
    free(so->nolk_data);   so->nolk_data = NULL;
    free(so->poin_data);   so->poin_data = NULL;
    free(so->bpnt_data);   so->bpnt_data = NULL;
    free(so->blnk_data);   so->blnk_data = NULL;
    free(so->surf_data);   so->surf_data = NULL;
    memset(so, 0, sizeof(*so));
}

int bspg_parse(const uint8_t *data, int size, BSPGGeometry *geo)
{
    memset(geo, 0, sizeof(*geo));
    if (size < 4) return -1;

    // BSPG header: two u16s
    //   sub_obj_count — number of sub-objects
    //   type_count — number of type-index u16s following the header
    // After header: type_count * u16 type indices, then per-sub-object data.
    // The per-object data may use either:
    //   - 27-entry FourCC tag dispatch (if the payload starts with ASCII tags)
    //   - Compact format (if payload starts with u16 resource indices)
    uint16_t sub_count = 0, type_count = 0;
    memcpy(&sub_count, data, 2);
    memcpy(&type_count, data + 2, 2);
    geo->sub_obj_count = sub_count;
    geo->type_count = type_count;

    int header_size = 4 + type_count * 2;
    if (size < header_size) return -1;

    // Store the type indices
    if (type_count > 0 && type_count <= 256) {
        geo->type_indices = (uint16_t *)malloc(type_count * 2);
        if (geo->type_indices)
            memcpy(geo->type_indices, data + 4, type_count * 2);
    }

    // Check if the payload starts with a FourCC tag
    int payload_off = header_size;
    if (payload_off + 4 <= size) {
        uint32_t first_word;
        memcpy(&first_word, data + payload_off, 4);
        int tag_idx = bspg_dispatch_match(first_word);
        if (tag_idx >= 0) {
            // Tagged format: parse each sub-object using the dispatch
            geo->subobj_count = sub_count;
            geo->subobjs = (BSPGSubObject *)calloc(sub_count > 0 ? sub_count : 1, sizeof(BSPGSubObject));
            if (!geo->subobjs) return -1;

            int count = 0;
            while (payload_off + 4 <= size && count < (int)sub_count) {
                int start = payload_off;
                int used = bspg_parse_subobj_stream(data, size, &payload_off, &geo->subobjs[count]);
                if (used <= start) break; // no progress
                // Accumulate totals
                if (geo->subobjs[count].poin_count > 0) {
                    geo->vertex_count += geo->subobjs[count].poin_count;
                }
                count++;
                geo->subobj_count_parsed = count;
            }
            geo->subobj_count = count;
        } else {
            // Compact format: 1-byte header + N × BSPG_COMPACT_STRIDE(42) sub-objects.
            // Actual count = type_indices[type_count-1]; may exceed sub_obj_count.
            // Layout confirmed by binary analysis of E1_ANGELA_INDOOR.ASW:
            //   239 sub-objects × 42 bytes = 10038 + 1 header = 10039 bytes (exact fit).
            int actual_count = (type_count > 0 && geo->type_indices)
                               ? (int)geo->type_indices[type_count - 1]
                               : (int)sub_count;
            int payload_avail    = size - payload_off;
            int expected_payload = 1 + actual_count * BSPG_COMPACT_STRIDE;

            if (actual_count > 0 && actual_count < 8192 &&
                payload_avail >= expected_payload) {
                geo->compact_hdr_byte = data[payload_off];
                geo->compact_count    = actual_count;
                geo->compact_subobjs  = (BSPGCompactSubObj *)calloc(
                                            actual_count, sizeof(BSPGCompactSubObj));
                if (geo->compact_subobjs) {
                    int cur_type = 0;
                    int base     = payload_off + 1;  // skip 1-byte header
                    for (int i = 0; i < actual_count; i++) {
                        // Advance type when sub-obj index reaches a type boundary
                        while (cur_type + 1 < (int)type_count &&
                               i >= (int)geo->type_indices[cur_type])
                            cur_type++;
                        geo->compact_subobjs[i].type = (uint8_t)cur_type;
                        memcpy(geo->compact_subobjs[i].raw,
                               data + base + i * BSPG_COMPACT_STRIDE,
                               BSPG_COMPACT_STRIDE);
                    }
                }
                payload_off += expected_payload;
            } else {
                // Fallback: store raw payload
                if (payload_avail > 0) {
                    geo->raw_payload = (uint8_t *)malloc(payload_avail);
                    if (geo->raw_payload) {
                        memcpy(geo->raw_payload, data + payload_off, payload_avail);
                        geo->raw_payload_size = payload_avail;
                    }
                }
                payload_off = size;
            }
        }
    }

    return payload_off; // bytes consumed
}

int asw_load(const char *path, ObjectManager *mgr)
{
    if (!game_ahf_find_entry(path)) {
        fprintf(stderr, "[asw] not found: %s\n", path);
        return -1;
    }
    int file_size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || file_size < 12) {
        fprintf(stderr, "[asw] bad data: %s\n", path);
        return -2;
    }

    int offset = 0;
    int objects_created = 0;
    int in_object = 0;
    int expect_name = 0;
    char current_name[128] = {0};
    int name_known = 0;
    int report_at = 0;

    while (offset + 4 <= file_size) {
        if (offset >= report_at) {
            fprintf(stderr, "[asw] progress offset=%d/%d objs=%d\n",
                    offset, file_size, objects_created);
            report_at = offset + 100000;
        }
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        // Trace first 5 NAME entries to understand OBJE flow
        if (objects_created < 5 && (tag == TAG_NAME || tag == TAG_OBJE || tag == TAG_OBJS))
            fprintf(stderr, "[asw_trace] offset=%d tag=%c%c%c%c expect=%d inobj=%d namek=%d\n",
                    offset - 4, (char)(tag&0xff), (char)((tag>>8)&0xff),
                    (char)((tag>>16)&0xff), (char)((tag>>24)&0xff),
                    expect_name, in_object, name_known);

        switch (tag) {
        case TAG_WRLD:
        case TAG_VERS:
            break;

        case TAG_OBJS:
            expect_name = 1;
            in_object = 0;
            break;

        case TAG_OBJE:
            if (in_object && name_known) {
                name_known = 0;
                in_object = 0;
                expect_name = 1;
                memset(current_name, 0, sizeof(current_name));
            }
            break;

        case TAG_NAME: {
            offset = parse_name_tag(data, offset, file_size,
                                     current_name, sizeof(current_name));

            // Always parse inline data to advance offset correctly
            AOBModel model;
            float tmp_pos[3];
            int after = parse_inline_mesh(data, offset, file_size, &model, tmp_pos);

            if (expect_name && current_name[0]) {
                in_object = 1;
                expect_name = 0;
                name_known = 1;
                if (objects_created % 20 == 0)
                    fprintf(stderr, "[asw] obj#%d '%s' offset=%d expect=%d inobj=%d namek=%d\n",
                            objects_created, current_name, offset,
                            expect_name, in_object, name_known);

                int has_geo = (model.vertex_count > 0);

                // If no inline geometry, try external AOB file
                if (!has_geo) {
                    char aob_path[512];
                    snprintf(aob_path, sizeof(aob_path),
                             "OBJECT\\%s.AOB", current_name);
                    if (aob_load(aob_path, &model) && model.vertex_count > 0)
                        has_geo = 1;
                }

                int has_pos = (tmp_pos[0] != 0 || tmp_pos[1] != 0 || tmp_pos[2] != 0);
                if (has_geo) {
                    GameObject *obj = objman_alloc(mgr);
                    if (obj) {
                        strncpy(obj->name, current_name, sizeof(obj->name)-1);
                        obj->data_tag = TAG_OBJE;
                        obj->flags |= OBJ_FLAG_STATIC;
                        if (has_pos) obj_set_pos(obj, tmp_pos[0], tmp_pos[1], tmp_pos[2]);
                        aob_bind_textures(&model);
                        AOBModel *m = malloc(sizeof(AOBModel));
                        if (m) {
                            memcpy(m, &model, sizeof(AOBModel));
                            obj->aob_model = m;
                            obj->bounds[0] = tmp_pos[0];
                            obj->bounds[1] = tmp_pos[1];
                            obj->bounds[2] = tmp_pos[2];
                            obj->bounds[3] = m->radius;
                        }
                        objects_created++;
                    }
                } else {
                    GameObject *obj = objman_alloc(mgr);
                    if (obj) {
                        strncpy(obj->name, current_name, sizeof(obj->name)-1);
                        obj->data_tag = TAG_OBJE;
                        obj->flags |= OBJ_FLAG_STATIC;
                        if (has_pos) obj_set_pos(obj, tmp_pos[0], tmp_pos[1], tmp_pos[2]);
                        objects_created++;
                    }
                }
            }

            // Advance past the inline data
            if (after > offset) {
                if (after - offset > 100000)
                    fprintf(stderr, "[asw] BIG ADVANCE: name='%s' offset %d -> %d (%d bytes)\n",
                            current_name, offset, after, after - offset);
                offset = after;
            }
            memset(current_name, 0, sizeof(current_name));
            name_known = 0;
            break;
        }

        case TAG_3DTM:
            offset += 48;
            break;

        case TAG_BSPG: {
            // BSPG section stores collision geometry metadata.
            // Header is two u16s (sub_count, type_count) followed by
            // type_count u16 type indices, then per-object data.
            // Two payload formats exist:
            //   - Tagged: sub-objects use 27-entry FourCC dispatch
            //   - Compact: u16 resource indices + packed data
            BSPGGeometry geo;
            int used = bspg_parse(data + offset, file_size - offset, &geo);
            if (used > 0) {
                offset += used;
                if (geo.subobj_count > 0) {
                    fprintf(stderr, "[asw] BSPG: %d sub-objects (tagged dispatch)\n",
                            geo.subobj_count);
                } else if (geo.compact_subobjs) {
                    fprintf(stderr,
                            "[asw] BSPG compact: hdr=0x%02x %d sub-objs"
                            " (%d types, stride=%d)\n",
                            geo.compact_hdr_byte, geo.compact_count,
                            geo.type_count, BSPG_COMPACT_STRIDE);
                } else if (geo.raw_payload) {
                    fprintf(stderr, "[asw] BSPG: %d sub-objs, %d raw bytes (compact fallback)\n",
                            geo.sub_obj_count, geo.raw_payload_size);
                }
                bspg_free(&geo);
            } else {
                offset += 4;
            }
            // Scan byte-by-byte (sections may not be 4-byte aligned) for next section
            int scan_max = offset + 1024 * 1024;
            if (scan_max > file_size) scan_max = file_size;
            while (offset + 4 <= scan_max) {
                uint32_t look;
                memcpy(&look, data + offset, 4);
                if (look == TAG_BSPT || look == TAG_WROA ||
                    look == TAG_WPED || look == TAG_HPL_ ||
                    look == TAG_GBSP || look == TAG_XUXK ||
                    look == TAG_GNDO || look == TAG_OBJS ||
                    look == TAG_EEOF || look == TAG_EOF_ ||
                    look == TAG_DATA) {
                    break;
                }
                offset++;
            }
            break;
        }

        case TAG_BSPT: {
            // BSPT: 469 BSP split planes, each 22 bytes.
            // Header: u16 plane_count. Body: plane_count × 22 bytes.
            // Each 22-byte entry is 11 u16s (mix of f16 spatial + u16 refs; format TBD).
            if (offset + 2 <= file_size) {
                uint16_t plane_count;
                memcpy(&plane_count, data + offset, 2);
                offset += 2;
                int plane_bytes = (int)plane_count * 22;
                if (plane_count > 0 && plane_count < 8192 &&
                    offset + plane_bytes <= file_size) {
                    fprintf(stderr, "[asw] BSPT: %u planes (%d bytes)\n",
                            plane_count, plane_bytes);
                    offset += plane_bytes;
                }
            }
            // Scan to next section
            int bspt_scan_max = offset + 65536;
            if (bspt_scan_max > file_size) bspt_scan_max = file_size;
            while (offset + 4 <= bspt_scan_max) {
                uint32_t look;
                memcpy(&look, data + offset, 4);
                if (look == TAG_HPL_ || look == TAG_WROA || look == TAG_WPED ||
                    look == TAG_GBSP || look == TAG_XUXK ||
                    look == TAG_GNDO || look == TAG_OBJS ||
                    look == TAG_EEOF || look == TAG_EOF_ || look == TAG_DATA) {
                    break;
                }
                offset++;
            }
            break;
        }

        case TAG_GBSP: {
            // GBSP: BSP geometry section following BSPT.
            // Header: u16 total_count + u16 0xFFFF sentinel.
            // Body: variable-length FFFF-terminated records (BSP nodes + poly lists).
            // Polygon indices in leaf records reference OBJE inline geometry faces.
            if (offset + 4 <= file_size) {
                uint16_t total_count, sentinel;
                memcpy(&total_count, data + offset, 2);
                memcpy(&sentinel,    data + offset + 2, 2);
                fprintf(stderr, "[asw] GBSP: count=%u sentinel=0x%04x\n",
                        total_count, sentinel);
            }
            // Scan to XUXK or EOF
            int gbsp_scan_max = offset + 2 * 1024 * 1024;
            if (gbsp_scan_max > file_size) gbsp_scan_max = file_size;
            while (offset + 4 <= gbsp_scan_max) {
                uint32_t look;
                memcpy(&look, data + offset, 4);
                if (look == TAG_XUXK || look == TAG_EEOF ||
                    look == TAG_EOF_ || look == TAG_DATA) {
                    break;
                }
                offset++;
            }
            break;
        }

        case TAG_XUXK:
            // XUXK: section after GBSP (purpose unknown) — scan to EOF
            {
                int xuxk_scan_max = offset + 2 * 1024 * 1024;
                if (xuxk_scan_max > file_size) xuxk_scan_max = file_size;
                while (offset + 4 <= xuxk_scan_max) {
                    uint32_t look;
                    memcpy(&look, data + offset, 4);
                    if (look == TAG_EEOF || look == TAG_EOF_ || look == TAG_DATA)
                        break;
                    offset++;
                }
            }
            break;

        case TAG_WROA:
        case TAG_WPED:
        case TAG_HPL_:
            // Each is a 4-byte FourCC followed by a 2-byte u16 (always 0) payload.
            // Skip the 2-byte payload to land at the next section boundary.
            if (offset + 2 <= file_size)
                offset += 2;
            break;

        case TAG_GNDO:
            break;

        case TAG_EEOF:
            fprintf(stderr, "[asw] TAG_EEOF at offset %d (tag %c%c%c%c)\n", offset,
                    data[offset-4], data[offset-3], data[offset-2], data[offset-1]);
            goto done;
        case TAG_EOF_:
            fprintf(stderr, "[asw] TAG_EOF_ at offset %d\n", offset);
            goto done;
        case TAG_DATA:
            fprintf(stderr, "[asw] TAG_DATA at offset %d\n", offset);
            goto done;

        default:
            if (expect_name && !name_known && !in_object) {
                // Metadata between OBJS/OBJE and the next NAME tag has
                // variable size (e.g. "LODM"+3 floats = 22 bytes, "LODE"+u32 = 8 bytes).
                // Scan byte-by-byte to avoid misalignment.
                while (offset + 4 <= file_size) {
                    uint32_t look;
                    memcpy(&look, data + offset, 4);
                    if (look == TAG_NAME || look == TAG_OBJS ||
                        look == TAG_BSPG || look == TAG_EEOF || look == TAG_EOF_) {
                        break;
                    }
                    offset++;
                }
            }
            break;
        }
    }

    fprintf(stderr, "[asw] reached end of file objs=%d\n", objects_created);

done:
    fprintf(stderr, "[asw] done at offset=%d objs=%d\n", offset, objects_created);
    return objects_created;
}

int asw_load_to_global(const char *path)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return -1;
    return asw_load(path, mgr);
}

int asw_info(const char *path, AswInfo *info)
{
    memset(info, 0, sizeof(*info));
    if (!game_ahf_find_entry(path)) return -1;
    int file_size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || file_size < 12) return -2;

    int offset = 0;
    int tag_count = 0;

    while (offset + 4 <= file_size && tag_count < 2000) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;
        switch (tag) {
        case TAG_WRLD: break;
        case TAG_VERS:
            if (offset + 4 <= file_size) {
                memcpy(info->version, data + offset, 4);
                info->version[4] = '\0';
                offset += 4;
            }
            break;
        case TAG_OBJS: break;
        case TAG_GNDO: break;
        case TAG_NAME:
            offset = parse_name_tag(data, offset, file_size, info->name, sizeof(info->name));
            break;
        case TAG_OBJE: info->object_count++; break;
        case TAG_3DTM: offset += 48; break;
        case TAG_EEOF: case TAG_EOF_: case TAG_DATA: goto done_info;
        default: break;
        }
    }
done_info:
    return 0;
}

GameObject *asw_parse_obje(const uint8_t *data, int size, const char *name)
{
    (void)data;
    (void)size;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return NULL;
    GameObject *obj = objman_alloc(mgr);
    if (!obj) return NULL;
    if (name) {
        strncpy(obj->name, name, sizeof(obj->name) - 1);
    }
    obj->data_tag = TAG_OBJE;
    return obj;
}
