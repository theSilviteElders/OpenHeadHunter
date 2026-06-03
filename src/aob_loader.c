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

static int find_next_tag(const uint8_t *data, int offset, int total)
{
    for (int i = offset; i < total - 4; i++) {
        uint32_t tag;
        memcpy(&tag, data + i, 4);
        switch (tag) {
        case TAG('P','O','I','N'):
        case TAG('S','I','N','D'):
        case TAG('U','V','V','E'):
        case TAG('T','E','X','T'):
        case TAG('N','A','M','E'):
        case TAG('S','U','R','F'):
        case TAG('S','U','R','S'):
        case TAG('S','L','E','N'):
        case TAG('E','E','O','F'):
        case TAG('4','O','B','J'):
        case TAG('O','B','J','_'):
        case TAG('R','A','D','I'):
        case TAG('P','S','L','I'):
        case TAG('C','O','L','I'):
        case TAG('L','G','L','I'):
        case TAG('T','R','E','E'):
        case TAG('C','H','L','D'):
        case TAG('3','D','T','M'):
        case TAG('O','B','J','S'):
        case TAG('A','L','P','A'):
        case TAG('3','D','N','D'):
        case TAG('L','I','N','K'):
        case TAG('A','D','D','I'):
        case TAG('F','I','L','T'):
        case TAG('B','I','L','I'):
        case TAG('S','U','R','E'):
        case TAG('A','R','G','B'):
        case TAG('U','S','R','C'):
        case TAG('D','Y','N','A'):
        case TAG('V','E','R','S'):
        case TAG('E','O','A','_'):
        case TAG('2','D','O','B'):
        case TAG('2','D','N','D'):
        case TAG('D','A','T','A'):
        case TAG('B','O','N','E'):
        case TAG('E','X','P','L'):
        case TAG('A','O','A','_'):
        case TAG('A','N','I','M'):
        case TAG('M','A','N','I'):
        case TAG('L','O','O','P'):
        case TAG('L','O','C','L'):
        case TAG('N','U','M','_'):
        case TAG('A','L','L','I'):
        case TAG('C','O','M','P'):
        case TAG('P','O','S','2'):
        case TAG('H','G','T','_'):
        case TAG('I','N','D', 0x04):
            return i;
        }
    }
    return -1;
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
    int poin_vert_count_override = 0;

    fprintf(stderr, "[aob] tag trace for %s (%d bytes):\n", path, file_size);

    while (offset + 4 <= file_size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        char t[5] = { (char)(tag & 0xff), (char)((tag>>8)&0xff), (char)((tag>>16)&0xff), (char)((tag>>24)&0xff), 0 };
        fprintf(stderr, "[aob]   tag '%s' at %#x (data at %#x) raw=%02x%02x%02x%02x\n", t, offset-4, offset,
                (unsigned)(tag & 0xff), (unsigned)((tag>>8)&0xff), (unsigned)((tag>>16)&0xff), (unsigned)((tag>>24)&0xff));

        switch (tag) {
        case TAG('D','Y','N','A'):
            // marker, no data
            break;
        case TAG('2','D','O','B'):
            offset += 4; // uint32 data
            break;
        case TAG('2','D','N','D'):
            break;
        case TAG('3','D','N','D'):
        case TAG('S','U','R','S'):
        case TAG('S','U','R','E'):
        case TAG('A','D','D','I'):
        case TAG('F','I','L','T'):
        case TAG('B','I','L','I'):
        case TAG('U','S','R','C'):
        case TAG('4','O','B','J'):
        case TAG('E','O','A','_'):
        case TAG('O','B','J','_'):
        case TAG('O','B','J','S'):
        case TAG('C','H','L','D'):
            // markers, no data
            break;

        case TAG('I','N','D', 0x04): {
            fprintf(stderr, "[aob_debug] IND handler called\n");
            int ind_start = offset;
            // hex dump IND data region (up to 64 bytes)
            fprintf(stderr, "[aob_debug] IND raw (%#x):", ind_start);
            for (int i = 0; i < 48 && ind_start + i < file_size; i++) {
                if (i % 16 == 0) fprintf(stderr, "\n    ");
                fprintf(stderr, "%02x ", data[ind_start + i]);
            }
            fprintf(stderr, "\n");
            // Skip all data until next known tag
            int next_ind = find_next_tag(data, offset, file_size);
            if (next_ind > offset) {
                offset = next_ind;
            }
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

        case TAG('P','S','L','I'):
        case TAG('C','O','L','I'):
        case TAG('L','G','L','I'): {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, file_size);
            offset += cnt * 4;
            break;
        }

        case TAG('T','R','E','E'):
            offset += 8;
            break;

        case TAG('3','D','T','M'):
            offset += 48;
            break;

        case TAG('N','A','M','E'): {
            uint16_t len = 0;
            if (buf_read(&len, 2, 1, data, &offset, file_size)) {
                int copy = len;
                if (copy > (int)sizeof(model->name) - 1)
                    copy = (int)sizeof(model->name) - 1;
                if (offset + copy <= file_size) {
                    memcpy(model->name, data + offset, copy);
                    model->name[copy] = '\0';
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
            offset += cnt * 12;
            for (int i = 0; i < cnt && model->surface_count < AOB_MAX_SURFACES; i++) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surface_count++;
            }
            break;
        }

        case TAG('S','L','E','N'): {
            uint16_t a, b, c;
            buf_read(&a, 2, 1, data, &offset, file_size);
            buf_read(&b, 2, 1, data, &offset, file_size);
            buf_read(&c, 2, 1, data, &offset, file_size);
            (void)a; (void)b; (void)c;
            break;
        }

        case TAG('S','I','N','D'): {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, file_size)) break;
            int max = (file_size - offset) / 2;
            if (cnt > max) cnt = max;
            if (cnt > AOB_MAX_INDICES - model->index_count)
                cnt = AOB_MAX_INDICES - model->index_count;
            for (int i = 0; i < cnt; i++) {
                uint16_t idx;
                if (offset + 2 > file_size) break;
                buf_read(&idx, 2, 1, data, &offset, file_size);
                model->indices[model->index_count++] = idx;
            }
            // Update current surface's index count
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
                buf_read(&u, 4, 1, data, &offset, file_size);
                buf_read(&v, 4, 1, data, &offset, file_size);
                model->uvs[model->uv_count].u = u;
                model->uvs[model->uv_count].v = v;
                model->uv_count++;
            }
            break;
        }

        case TAG('A','R','G','B'):
            offset += 6;
            break;

        case TAG('P','O','I','N'): {
            int poin_start = offset;
            int next_known = find_next_tag(data, offset, file_size);
            if (next_known < 0) next_known = file_size;
            int total_poin = next_known - poin_start;

            fprintf(stderr, "[aob_debug] POIN at %#x next_known=%#x total_data=%d\n",
                    poin_start, next_known, total_poin);

            // hex dump POIN data
            fprintf(stderr, "[aob_debug]   raw:");
            for (int i = 0; i < total_poin && i < 64; i++) {
                if (i % 16 == 0) fprintf(stderr, "\n    ");
                fprintf(stderr, "%02x ", data[poin_start + i]);
            }
            fprintf(stderr, "\n");

            uint16_t mode = 0;
            if (offset + 2 > file_size) break;
            buf_read(&mode, 2, 1, data, &offset, file_size);

            uint16_t vert_count = 0;
            uint16_t comp_count = 0;
            int fmt_bytes = 0;
            int raw_vert_count = 0;

            if (mode != 0) {
                if (mode == 4) {
                    uint8_t skip_byte;
                    buf_read(&skip_byte, 1, 1, data, &offset, file_size);
                    fmt_bytes++;
                    mode = 3;
                }

                // Read up to 3 format bytes
                int read_fmt = (mode < 4) ? mode : 3;
                for (int i = 0; i < read_fmt; i++) {
                    if (offset >= file_size) break;
                    offset++;
                    fmt_bytes++;
                }

                // Read vertex count (2 bytes)
                if (offset + 2 <= file_size) {
                    memcpy(&vert_count, data + offset, 2);
                    offset += 2;
                }

                // Read components per vertex (2 bytes)
                if (offset + 2 <= file_size) {
                    memcpy(&comp_count, data + offset, 2);
                    offset += 2;
                }
            }
            raw_vert_count = vert_count;

            fprintf(stderr, "[aob_debug]   mode=%d fmt_bytes=%d raw_vert=%d raw_comp=%d\n",
                    (int)mode, fmt_bytes, raw_vert_count, (int)comp_count);

            // Determine real component count and vertex count
            int data_after_header = next_known - offset;
            int comp = (comp_count > 0 && comp_count <= 4) ? comp_count : 3;
            int stride = comp * 4;

            if (data_after_header > 0 && data_after_header < stride * AOB_MAX_VERTICES) {
                int computed = data_after_header / stride;
                if ((vert_count == 0 || vert_count > computed) && computed > 0 && computed <= AOB_MAX_VERTICES) {
                    vert_count = computed;
                }
            }
            if (vert_count > data_after_header / stride && data_after_header / stride > 0) {
                vert_count = data_after_header / stride;
            }
            if (vert_count > AOB_MAX_VERTICES) vert_count = 0;

            fprintf(stderr, "[aob_debug]   comp=%d stride=%d data=%d final_vert=%d\n",
                    comp, stride, data_after_header, vert_count);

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
            // Advance to the next known tag boundary
            if (offset < next_known) {
                offset = next_known;
            }
            break;
        }

        case TAG('E','E','O','F'):
        case TAG('D','A','T','A'):
            goto done;

        default: {
            int next = find_next_tag(data, offset, file_size);
            if (next > offset) {
                offset = next - 4;
            }
            break;
        }
        }
    }

done:
    if (model->vertex_count > 0 && model->index_count == 0) {
        for (int i = 0; i < model->vertex_count; i++) {
            model->indices[model->index_count++] = i;
        }
        for (int si = 0; si < model->surface_count; si++) {
            if (model->surf_idx_count[si] == 0) {
                model->surf_idx_count[si] = model->index_count;
            }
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
        } else {
            fprintf(stderr, "[aob] texture not found: %s\n", tex_path);
        }
    }
    return loaded;
}

void aob_dump(const AOBModel *model)
{
    printf("AOB: '%s'\n", model->name ? model->name : "(unnamed)");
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
