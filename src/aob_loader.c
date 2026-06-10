#include "aob_loader.h"
#include "ahf_manager.h"
#include "kamui2.h"
#include <GL/gl.h>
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
    (tag) == TAG('S','U','R','E') || \
    (tag) == TAG('A','R','G','B') || \
    (tag) == TAG('E','E','O','F') || \
    (tag) == TAG('4','O','B','J') || \
    (tag) == TAG('T','E','X','A'))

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
    (tag) == TAG('U','S','R','C') || \
    (tag) == TAG('2','D','O','B') || \
    (tag) == TAG('V','E','R','S') || \
    (tag) == TAG('R','A','D','I') || \
    (tag) == TAG('P','S','L','I') || \
    (tag) == TAG('C','O','L','I') || \
    (tag) == TAG('L','G','L','I') || \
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
    (tag) == TAG('D','A','T','A'))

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
// Returns the offset after the last consumed sub-tag.
static int parse_surf_subtags(const uint8_t *data, int offset, int end, AOBModel *model)
{
    while (offset + 4 <= end) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        if (tag == TAG('S','U','R','S') || tag == TAG('S','U','R','E') ||
            tag == TAG('F','I','L','T') || tag == TAG('B','I','L','I')) {
            continue;
        }

        if (tag == TAG('4','O','B','J')) {
            continue;
        }

        if (tag == TAG('S','U','R','F')) {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            offset += cnt * 12;
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surf_bone[model->surface_count] = model->last_link_bone;
                model->surface_count++;
            }
            continue;
        }

        if (tag == TAG('T','E','X','T')) {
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
            continue;
        }

        if (tag == TAG('S','L','E','N')) {
            offset += 6;
            continue;
        }

        if (tag == TAG('S','I','N','D')) {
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
            continue;
        }

        if (tag == TAG('U','V','V','E')) {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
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
            offset += cnt * 4;
            continue;
        }

        if (tag == TAG('P','O','I','N')) {
            if (offset + 2 > end) continue;
            uint8_t vc_byte = data[offset];
            uint8_t cc_byte = data[offset + 1];
            uint16_t vert_count = 0, comp_count = 0;
            int data_off = offset + 2;

            if (cc_byte == 0 && vc_byte > 0 && vc_byte <= 128) {
                vert_count = vc_byte;
                comp_count = 0;
            } else {
                uint16_t mode = 0;
                memcpy(&mode, data + offset, 2);
                data_off = offset + 2;
                if (mode != 0) {
                    if (mode == 4) { data_off++; }
                    int read_fmt = (mode < 4) ? mode : 3;
                    data_off += read_fmt;
                    if (data_off + 2 <= end) {
                        memcpy(&vert_count, data + data_off, 2);
                        data_off += 2;
                    }
                    if (data_off + 2 <= end) {
                        memcpy(&comp_count, data + data_off, 2);
                        data_off += 2;
                    }
                }
            }

            int comp = (comp_count > 0 && comp_count <= 4) ? comp_count : 3;
            int stride = comp * 4;
            int data_end = data_off + vert_count * stride;
            if (data_end > end) data_end = end;
            if (vert_count > AOB_MAX_VERTICES) vert_count = 0;

            offset = data_off;
            for (int i = 0; i < vert_count && model->vertex_count < AOB_MAX_VERTICES; i++) {
                if (offset + stride > end) break;
                float vals[4] = {0, 0, 0, 0};
                for (int c = 0; c < comp && c < 4 && offset + 4 <= end; c++) {
                    memcpy(&vals[c], data + offset, 4);
                    offset += 4;
                }
                model->vertices[model->vertex_count].x = vals[0];
                model->vertices[model->vertex_count].y = vals[1];
                model->vertices[model->vertex_count].z = vals[2];
                model->vertex_count++;
            }
            if (offset < data_end) offset = data_end;
            // Advance to next known sub-tag
            if (offset < end) {
                int next = find_surf_subtag(data, offset, end);
                if (next > 0) offset = next;
            }
            continue;
        }

        if (tag == TAG('E','E','O','F'))
            return offset;

        if (tag == TAG('T','E','X','A')) {
            // TEXA: texture atlas name table — skip to next known sub-tag
            int next = find_surf_subtag(data, offset, end);
            if (next > 0) offset = next;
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

// Multiply 3x4 row-major matrices: out = a * b
// Layout: 3 rows × 4 cols; translation at indices [3], [7], [11]
// Implicit 4th row = [0,0,0,1].
static void mul_3x4(float out[12], const float a[12], const float b[12])
{
    // Row 0
    out[0] = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1] = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2] = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[3] = a[0]*b[3] + a[1]*b[7] + a[2]*b[11] + a[3];
    // Row 1
    out[4] = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5] = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6] = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[7] = a[4]*b[3] + a[5]*b[7] + a[6]*b[11] + a[7];
    // Row 2
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    out[11] = a[8]*b[3] + a[9]*b[7] + a[10]*b[11] + a[11];
}

// Compute world transforms for all nodes in the hierarchy.
static void aob_compute_world(AOBModel *model)
{
    for (int i = 0; i < model->node_count; i++) {
        AOBNode *n = &model->nodes[i];
        if (n->parent < 0) {
            memcpy(n->world_matrix, n->local_matrix, sizeof(n->local_matrix));
        } else {
            mul_3x4(n->world_matrix, model->nodes[n->parent].world_matrix, n->local_matrix);
        }
    }
}

int aob_load(const char *path, AOBModel *model)
{
    memset(model, 0, sizeof(*model));

    if (!game_ahf_find_entry(path)) {
        fprintf(stderr, "[aob] not found: %s\n", path);
        return 0;
    }
    int file_size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || file_size < 8) {
        fprintf(stderr, "[aob] bad data for: %s\n", path);
        return 0;
    }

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
    AOBParseCtx pc;
    aob_parse_ctx_init(&pc);
    model->last_link_bone = -1;

    while (offset + 4 <= file_size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG('D','Y','N','A'):
        case TAG('S','U','R','S'):
        case TAG('S','U','R','E'):
        case TAG('A','D','D','I'):
        case TAG('F','I','L','T'):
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
            // Start of object scope — push a root-level node
            // so geometry objects are independent from the skeleton.
            pc.cur = -1;
            aob_node_enter_child(model, &pc);
            break;
        }

        case TAG('C','H','L','D'): {
            // CHLD introduces a sibling node; skip the 2-byte bone index/flags
            aob_node_leave(&pc);
            aob_node_enter_child(model, &pc);
            offset += 2;
            break;
        }

        case TAG('3','D','N','D'):
        case TAG('2','D','N','D'):
            // End of node scope
            aob_node_leave(&pc);
            break;

        case TAG('2','D','O','B'):
            offset += 4;
            break;

        case TAG('V','E','R','S'):
            offset += 4;
            break;

        case TAG('R','A','D','I'): {
            float r;
            if (buf_read(&r, 4, 1, data, &offset, file_size))
                model->radius = r;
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

        case TAG('T','R','E','E'): {
            // TREE introduces a child bone/node — 8 bytes (transform index/flags)
            aob_node_enter_child(model, &pc);
            offset += 8;
            break;
        }

        case TAG('3','D','T','M'): {
            // 48 bytes = 12 floats column-major 3x4 transform
            int ni = pc.cur;
            if (ni < 0) { // No active node — create one
                ni = aob_node_push(model, &pc);
                if (ni >= 0) pc.cur = ni;
            }
            if (ni >= 0 && ni < model->node_count) {
                AOBNode *n = &model->nodes[ni];
                memcpy(n->local_matrix, data + offset, 48);
                n->has_matrix = 1;
            }
            offset += 48;
            break;
        }

        case TAG('N','A','M','E'): {
            uint16_t len = 0;
            if (buf_read(&len, 2, 1, data, &offset, file_size)) {
                // Apply name to current node if active, else to model
                char *dst = model->name;
                int max_dst = (int)sizeof(model->name);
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
            offset += 1;
            break;

        case TAG('L','I','N','K'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            if (cnt > 0) {
                uint32_t link_val = 0;
                buf_read(&link_val, 4, 1, data, &offset, file_size);
                model->last_link_bone = (int)(link_val & 0xFFFF);
                offset += (cnt - 1) * 4;
            }
            break;
        }

        case TAG('S','U','R','F'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surf_bone[model->surface_count] = model->last_link_bone;
                model->surface_count++;
            }
            break;
        }

        case TAG('S','L','E','N'): {
            offset += 6;
            break;
        }

        case TAG('S','I','N','D'): {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, file_size)) break;
            int max = (file_size - offset) / 2;
            if (cnt > max) cnt = max;
            if (cnt > AOB_MAX_INDICES - model->index_count)
                cnt = AOB_MAX_INDICES - model->index_count;
            for (int i = 0; i < cnt && offset + 2 <= file_size; i++) {
                uint16_t idx;
                memcpy(&idx, data + offset, 2);
                offset += 2;
                model->indices[model->index_count++] = idx;
            }
            if (model->surface_count > 0) {
                int si = model->surface_count - 1;
                model->surf_idx_count[si] = cnt;
            }
            break;
        }

        case TAG('T','E','X','T'): {
            uint16_t len = 0;
            if (buf_read(&len, 2, 1, data, &offset, file_size)) {
                int si = model->surface_count - 1;
                if (si >= 0 && si < AOB_MAX_SURFACES) {
                    int copy = len;
                    if (copy > 63) copy = 63;
                    if (offset + copy <= file_size) {
                        memcpy(model->surf_texture[si], data + offset, copy);
                        model->surf_texture[si][copy] = '\0';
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
            offset += cnt * 4;
            break;
        }

        case TAG('P','O','I','N'): {
            if (offset + 2 > file_size) break;
            uint8_t vc_byte = data[offset];
            uint8_t cc_byte = data[offset + 1];

            uint16_t vert_count, comp_count;
            int data_off;

            if (cc_byte == 0 && vc_byte > 0 && vc_byte <= 128) {
                vert_count = vc_byte;
                comp_count = cc_byte;
                data_off = offset + 2;
            } else {
                uint16_t mode = 0;
                buf_read(&mode, 2, 1, data, &offset, file_size);
                vert_count = 0;
                comp_count = 0;
                data_off = offset;
                if (mode != 0) {
                    if (mode == 4) {
                        uint8_t skip_byte;
                        buf_read(&skip_byte, 1, 1, data, &offset, file_size);
                        mode = 3;
                    }
                    int read_fmt = (mode < 4) ? mode : 3;
                    for (int i = 0; i < read_fmt; i++) {
                        if (offset >= file_size) break;
                        offset++;
                    }
                    if (offset + 2 <= file_size) {
                        memcpy(&vert_count, data + offset, 2);
                        offset += 2;
                    }
                    if (offset + 2 <= file_size) {
                        memcpy(&comp_count, data + offset, 2);
                        offset += 2;
                    }
                    data_off = offset;
                }
            }

            int comp = (comp_count > 0 && comp_count <= 4) ? comp_count : 3;
            int stride = comp * 4;
            int data_end = data_off + vert_count * stride;
            if (data_end > file_size) data_end = file_size;
            if (vert_count > AOB_MAX_VERTICES) vert_count = 0;

            offset = data_off;
            for (int i = 0; i < vert_count && model->vertex_count < AOB_MAX_VERTICES; i++) {
                if (offset + stride > file_size) break;
                float vals[4] = {0, 0, 0, 0};
                for (int c = 0; c < comp && c < 4 && offset + 4 <= file_size; c++) {
                    memcpy(&vals[c], data + offset, 4);
                    offset += 4;
                }
                model->vertices[model->vertex_count].x = vals[0];
                model->vertices[model->vertex_count].y = vals[1];
                model->vertices[model->vertex_count].z = vals[2];
                model->vertex_count++;
            }
            // Advance past vertex data to next tag
            int consumed = vert_count * stride;
            offset = data_off + consumed;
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
            offset = parse_surf_subtags(data, sub_start, file_size, model);
            break;
        }

        case TAG('E','E','O','F'):
        case TAG('D','A','T','A'):
            goto done;

        // Bone weight data — per-vertex skinning (format unknown, skip)
        case TAG('B','O','N','E'): {
            // Skip past BONE payload by scanning to next known tag
            int next = find_known_tag(data, offset, file_size);
            if (next > offset) offset = next;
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
            if (next > offset)
                offset = next;
            break;
        }
        }
    }

done:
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

    const char *slash = strrchr(path, '\\');
    const char *fname = slash ? slash + 1 : path;
    fprintf(stderr, "[aob] loaded %s vc=%d ic=%d uv=%d sc=%d bc=%d\n",
            fname, model->vertex_count, model->index_count,
            model->uv_count, model->surface_count, model->node_count);

    return model->vertex_count > 0;
}

int aob_bind_textures(AOBModel *model)
{
    int loaded = 0;
    for (int si = 0; si < model->surface_count; si++) {
        if (model->surf_texture[si][0] == '\0') continue;
        if (model->surf_vram[si] != 0) continue;

        char tex_path[256];
        snprintf(tex_path, sizeof(tex_path), "HEADHUNTER\\TEXTURE\\%s.PVR",
                 model->surf_texture[si]);

        uint32_t vram = kmyTextureLoadFromAhf(tex_path);
        if (vram) {
            model->surf_vram[si] = vram;
            loaded++;
        }
    }
    return loaded;
}


void aob_render_with_matrix(const AOBModel *model, const float *m)
{
    // m is a 4x4 column-major GL matrix (e.g. object local-to-world)
    if (model->vertex_count == 0) return;

    for (int si = 0; si < model->surface_count; si++) {
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = model->surf_vram[si];

        if (idx_count < 3 && si == model->surface_count - 1) {
            idx_start = 0;
            idx_count = model->index_count;
        }
        if (idx_count < 3) continue;

        uint32_t header[8] = {0};
        if (vram) header[0] = (1 << 3);
        kmStartStrip(NULL, header);

        int submitted = 0;
        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        for (int i = idx_start; i < idx_end && submitted < 8192; i++) {
            int vi = model->indices[i];
            if (vi < 0 || vi >= model->vertex_count) continue;
            float x = model->vertices[vi].x;
            float y = model->vertices[vi].y;
            float z = model->vertices[vi].z;
            float tx = m[0]*x + m[4]*y + m[8]*z  + m[12];
            float ty = m[1]*x + m[5]*y + m[9]*z  + m[13];
            float tz = m[2]*x + m[6]*y + m[10]*z + m[14];
            float u = 0, v = 0;
            if (vi < model->uv_count) {
                u = model->uvs[vi].u;
                v = model->uvs[vi].v;
            }
            kmySubmitVertex(tx, ty, tz, u, v, 255, 255, 255, 255);
            submitted++;
        }

        if (submitted >= 3) {
            uint32_t sd[8];
            memset(sd, 0, sizeof(sd));
            sd[2] = 0x00200000;
            sd[6] = 0x00000000;
            sd[7] = vram;
            kmChangeStripTextureSurface(NULL, 0, sd);
            kmContinuePass(NULL);
        }
    }
}

void aob_render_skinned(const AOBModel *model)
{
    if (model->vertex_count == 0) return;

    for (int si = 0; si < model->surface_count; si++) {
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = model->surf_vram[si];
        int bone = model->surf_bone[si];

        if (idx_count < 3 && si == model->surface_count - 1) {
            idx_start = 0;
            idx_count = model->index_count;
        }
        if (idx_count < 3) continue;

        const float *m;
        float identity[12] = {
            1,0,0,0, 0,1,0,0, 0,0,1,0
        };
        if (bone >= 0 && bone < model->node_count)
            m = model->nodes[bone].world_matrix;
        else
            m = identity;

        uint32_t header[8] = {0};
        if (vram) header[0] = (1 << 3);
        kmStartStrip(NULL, header);

        int submitted = 0;
        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        for (int i = idx_start; i < idx_end && submitted < 8192; i++) {
            int vi = model->indices[i];
            if (vi < 0 || vi >= model->vertex_count) continue;

            float x = model->vertices[vi].x;
            float y = model->vertices[vi].y;
            float z = model->vertices[vi].z;
            float tx = m[0]*x + m[4]*y + m[8]*z + m[3];
            float ty = m[1]*x + m[5]*y + m[9]*z + m[7];
            float tz = m[2]*x + m[6]*y + m[10]*z + m[11];

            float u = 0, v = 0;
            if (vi < model->uv_count) {
                u = model->uvs[vi].u;
                v = model->uvs[vi].v;
            }
            kmySubmitVertex(tx, ty, tz, u, v, 255, 255, 255, 255);
            submitted++;
        }

        if (submitted >= 3) {
            uint32_t sd[8];
            memset(sd, 0, sizeof(sd));
            sd[2] = 0x00200000;
            sd[6] = 0x00000000;
            sd[7] = vram;
            kmChangeStripTextureSurface(NULL, 0, sd);
            kmContinuePass(NULL);
        }
    }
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
    glBegin(GL_LINES);
    glColor4f(1, 0, 0, 1);
    for (int i = 0; i < model->node_count; i++) {
        const AOBNode *n = &model->nodes[i];
        if (n->parent < 0 || n->parent >= model->node_count) continue;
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
        int is_root = (n->parent < 0);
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
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        if (idx_count < 3) continue;

        const float *m;
        int ni = model->surf_bone[si];
        if (ni >= 0 && ni < model->node_count)
            m = model->nodes[ni].world_matrix;
        else
            m = identity;

        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        glBegin(GL_TRIANGLE_STRIP);
        for (int i = idx_start; i < idx_end; i++) {
            int vi = model->indices[i];
            if (vi < 0 || vi >= model->vertex_count) continue;
            float x = model->vertices[vi].x;
            float y = model->vertices[vi].y;
            float z = model->vertices[vi].z;
            float tx = m[0]*x + m[4]*y + m[8]*z  + m[3];
            float ty = m[1]*x + m[5]*y + m[9]*z  + m[7];
            float tz = m[2]*x + m[6]*y + m[10]*z + m[11];
            glVertex3f(tx, ty, tz);
        }
        glEnd();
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
