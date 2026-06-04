#include "asw_loader.h"
#include "ahf_manager.h"
#include "memory.h"
#include "aob_loader.h"
#include "kamui2.h"
#include "object.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// Helper: read from buffer with bounds checking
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

// Parse a NAME tag: read uint16 length, then the string.
// Returns new offset.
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

// Surface sub-tag check (tags that can appear inline in an AOB/ASW mesh block)
static int is_mesh_subtag(uint32_t tag)
{
    switch (tag) {
    case TAG_POIN: case TAG_SIND: case TAG_UVVE:
    case TAG_TEXT: case TAG_SURS: case TAG_SLEN:
    case TAG_FILT: case TAG_BILI: case TAG_SURE:
    case TAG_ARGB: case TAG_EEOF: case TAG_RADI:
    case TAG_BBOX: case TAG_ALPA: case TAG_POS_:
    case TAG_LMAP: case TAG_SURF: case TAG_IND4:
    case TAG_OBJE:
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

// Parse sub-tags inside an IND\x04 container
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
                if (comp == 0 || comp > 4) comp = 3;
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

        case TAG_EEOF:
            goto done;

        default:
            int next = find_mesh_subtag(data, offset, end);
            if (next < 0) goto done;
            offset = next;
            continue;
        }
    }
done:
    return offset;
}

// Parse inline mesh data from a NAME→OBJE block.
// Fills model and returns offset after the OBJE tag.
static int parse_inline_mesh(const uint8_t *data, int offset, int end,
                              AOBModel *model, float pos_out[3])
{
    memset(model, 0, sizeof(*model));
    pos_out[0] = pos_out[1] = pos_out[2] = 0;

    while (offset + 4 <= end) {
        uint32_t tag;
        if (offset + 4 > end) break;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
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
            // 6 floats: min_x, min_y, min_z, max_x, max_y, max_z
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
                if (comp == 0 || comp > 4) comp = 3;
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
            offset = data_off + vert_count * stride;
            break;
        }

        case TAG_IND4: {
            offset += 2;
            int sub_start = find_mesh_subtag(data, offset, end);
            if (sub_start < 0) break;
            offset = parse_ind4_subtags(data, sub_start, end, model);
            break;
        }

        case TAG_SURS: case TAG_SURE:
        case TAG_FILT: case TAG_BILI:
        case TAG_SLEN:
            break;

        case TAG_OBJE:
            goto done;

        case TAG_EEOF:
        case TAG_EOF_:
            goto done;

        default:
            int next = find_mesh_subtag(data, offset, end);
            if (next <= offset) { offset = end; goto done; }
            offset = next;
            break;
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

// ------------------------------------------------------------------
// Main ASW load function
// ------------------------------------------------------------------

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
    char current_name[128] = {0};

    while (offset + 4 <= file_size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG_WRLD:
        case TAG_VERS:
            break;

        case TAG_OBJS:
            // Marks start of object section
            break;

        case TAG_GNDO:
            break;

        case TAG_NAME: {
            offset = parse_name_tag(data, offset, file_size,
                                     current_name, sizeof(current_name));
            // Inline mesh data follows NAME, terminated by OBJE
            AOBModel mesh;
            float pos[3];
            int after = parse_inline_mesh(data, offset, file_size, &mesh, pos);
            if (after > offset && mesh.vertex_count > 0) {
                GameObject *obj = objman_alloc(mgr);
                if (obj) {
                    strncpy(obj->name, current_name, sizeof(obj->name)-1);
                    obj_set_pos(obj, pos[0], pos[1], pos[2]);
                    obj->data_tag = TAG_OBJE;
                    AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
                    if (m) {
                        memcpy(m, &mesh, sizeof(AOBModel));
                        aob_bind_textures(m);
                        obj->aob_model = m;
                    }
                    objects_created++;
                    fprintf(stderr, "[asw] OBJ '%s' pos=(%.1f,%.1f,%.1f) "
                            "%d verts %d idx %d surfs\n",
                            current_name, pos[0], pos[1], pos[2],
                            mesh.vertex_count, mesh.index_count,
                            mesh.surface_count);
                }
            }
            offset = after;
            break;
        }

        case TAG_3DTM:
            offset += 48;
            break;

        case TAG_OBJE:
            // Skip lone OBJE (should be caught by parse_inline_mesh)
            break;

        case TAG_WROA:
        case TAG_WPED:
        case TAG_HPL_:
        case TAG_BSPG:
        case TAG_BSPT:
            break;

        case TAG_EEOF:
        case TAG_EOF_:
        case TAG_DATA:
            goto done;

        default:
            break;
        }
    }

done:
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
        tag_count++;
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
