#include "aob_loader.h"
#include "ahf_manager.h"
#include "kamui2.h"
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
    (tag) == TAG('4','O','B','J'))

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
    (tag) == TAG('B','O','N','E') || \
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
            int vc = data[offset];
            int cc = data[offset + 1];
            int vert_count, comp, stride;
            if (cc == 0 && vc > 0 && vc <= 128) {
                vert_count = vc;
                comp = 3;
            } else {
                vert_count = 0;
                comp = 3;
            }
            int data_start = offset + 2;
            stride = comp * 4;
            int data_end = data_start + vert_count * stride;
            if (data_end > end) data_end = end;
            if (vert_count > AOB_MAX_VERTICES) vert_count = AOB_MAX_VERTICES;

            offset = data_start;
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

// Multiply 3x4 column-major matrices: out = a * b
static void mul_3x4(float out[12], const float a[12], const float b[12])
{
    for (int col = 0; col < 3; col++) {
        int ci = col * 4;
        out[ci+0] = a[0]*b[ci+0] + a[4]*b[ci+1] + a[8]*b[ci+2];
        out[ci+1] = a[1]*b[ci+0] + a[5]*b[ci+1] + a[9]*b[ci+2];
        out[ci+2] = a[2]*b[ci+0] + a[6]*b[ci+1] + a[10]*b[ci+2];
        out[ci+3] = a[3]*b[ci+0] + a[7]*b[ci+1] + a[11]*b[ci+2];
    }
    // translation: out_trans = a_trans + a_rot * b_trans
    out[3]  += b[3];
    out[7]  += b[7];
    out[11] += b[11];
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

    int offset = 0;
    AOBParseCtx pc;
    aob_parse_ctx_init(&pc);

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
        case TAG('O','B','J','S'):
            // Start of object scope — push root node
            aob_node_enter_child(model, &pc);
            break;

        case TAG('C','H','L','D'):
            // Children follow — children of cur will be linked automatically
            break;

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
            offset += cnt * 4;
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
            offset += cnt * 4;
            break;
        }

        case TAG('S','U','R','F'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            // Skip per-surface descriptor (12 bytes each)
            offset += cnt * 12;
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surf_bone[model->surface_count] = pc.cur; // bone association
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

void aob_dump(const AOBModel *model)
{
    printf("AOB: '%s'\n", model->name[0] != '\0' ? model->name : "(unnamed)");
    printf("  Radius: %.2f\n", model->radius);
    printf("  Verts: %d  Indices: %d  UVs: %d\n",
           model->vertex_count, model->index_count, model->uv_count);
    printf("  Surfaces: %d\n", model->surface_count);
    for (int i = 0; i < model->surface_count && i < 10; i++) {
        printf("    [%d] %d idx tex='%s' vram=0x%x\n",
               i, model->surf_idx_count[i],
               model->surf_texture[i], model->surf_vram[i]);
    }
    if (model->vertex_count > 0) {
        printf("  First 3 verts:\n");
        for (int i = 0; i < 3 && i < model->vertex_count; i++)
            printf("    V%d: (%.2f, %.2f, %.2f)\n", i,
                   model->vertices[i].x, model->vertices[i].y,
                   model->vertices[i].z);
    }
    if (model->index_count > 0) {
        printf("  First 12 idx:");
        for (int i = 0; i < 12 && i < model->index_count; i++)
            printf(" %d", model->indices[i]);
        printf("\n");
    }

    if (model->node_count > 0) {
        printf("  Scene graph: %d nodes\n", model->node_count);
        for (int i = 0; i < model->node_count && i < 8; i++) {
            const AOBNode *n = &model->nodes[i];
            printf("    [%d] '%s' parent=%d children=%d has_mat=%d\n",
                   i, n->name[0] ? n->name : "(anon)",
                   n->parent, n->child_count, n->has_matrix);
        }
    }
}

void aob_render(const AOBModel *model)
{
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
            float u = 0, v = 0;
            if (vi < model->uv_count) {
                u = model->uvs[vi].u;
                v = model->uvs[vi].v;
            }
            kmySubmitVertex(
                model->vertices[vi].x,
                model->vertices[vi].y,
                model->vertices[vi].z,
                u, v, 255, 255, 255, 255);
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

int aob_render_named(const char *path)
{
    AOBModel model;
    if (!aob_load(path, &model)) return 0;
    aob_bind_textures(&model);
    aob_render(&model);
    return 1;
}
