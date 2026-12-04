/*
 * aob_export.c — split an already-parsed aob_model_t out to standalone files.
 *
 * Output layout, all written under out_dir:
 *
 *   manifest.json   -- structure: nodes (skeleton), objects, surfaces, and
 *                       the (offset,count) ranges each surface owns inside
 *                       the shared binary blobs below.
 *   positions.bin   -- total_vertices * 3 * float32 (x,y,z). RAW bind-pose
 *                       LOCAL-space positions (model->bind_vertices, i.e.
 *                       BEFORE apply_skinning()'s rigid per-vertex bone
 *                       transform) -- a runtime consumer multiplies each
 *                       vertex by its bone's CURRENT world matrix itself
 *                       (via vertex_bone.bin below), the same way
 *                       src/aob_loader.c's aob_render_skinned() already
 *                       does, so animated poses keep working. Purely
 *                       static (unrigged, vertex_bone == -1) vertices can
 *                       be used as-is with just the object's own placement
 *                       matrix.
 *   uv.bin          -- n_uv * 2 * float32 (u,v). model->uv_table.
 *   colors.bin      -- n_argb * uint32 (ARGB8888). model->argb_table.
 *   vertex_bone.bin -- total_vertices * int32. model->vert_owner_bone --
 *                       resolved LINK bone slot per vertex, -1 if none.
 *   surf_indices.bin -- concatenated per-surface point triples, uint16
 *                       (vertex_idx, uv_idx, argb_idx) each -- this is
 *                       exactly the post-rebase SIND data (already GLOBAL
 *                       indices into positions.bin/uv.bin/colors.bin, see
 *                       aob_parser.c's post-parse rebase pass). A strip of
 *                       N consecutive triples is one GL_TRIANGLE_STRIP
 *                       (boundaries given by strip_lens.bin).
 *   strip_lens.bin  -- concatenated per-surface uint8 strip lengths (SLEN).
 *
 * Deliberately NOT exported here -- see aob_export.h's header comment.
 *
 * To reconstruct a GPU-ready (position,uv,argb) vertex + index buffer for
 * one surface, walk its surf_indices.bin range: for each triple
 * (vi,ui,ai), the renderable vertex is
 *   position = positions[vi] (skinned by vertex_bone[vi]'s current world
 *              matrix if >= 0, else the object's own placement matrix),
 *   uv       = uv[ui],
 *   argb     = colors[ai].
 * This is the same per-point expansion aob_parser.c's build_draw_verts()
 * already does at load time -- just deferred to the runtime consumer, and
 * with no tag-stream byte parsing involved at all.
 */

#include "aob_export.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

static int mkdir_p(const char *path)
{
    char buf[1024];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof(buf)) return 0;
    memcpy(buf, path, len + 1);

    for (size_t i = 1; i < len; i++) {
        if (buf[i] == '/') {
            buf[i] = '\0';
            if (mkdir(buf, 0755) != 0 && errno != EEXIST) return 0;
            buf[i] = '/';
        }
    }
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) return 0;
    return 1;
}

static FILE *open_out(const char *out_dir, const char *name)
{
    char path[1280];
    snprintf(path, sizeof(path), "%s/%s", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) fprintf(stderr, "aob_export: cannot write '%s'\n", path);
    return f;
}

static void json_escape_fputs(const char *s, FILE *f)
{
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            fputc('\\', f);
            fputc(c, f);
        } else if (c >= 0x20 && c < 0x7f) {
            fputc(c, f);
        } else {
            /* Control chars, DEL, and any byte >= 0x80. Name/texture
             * strings occasionally contain non-ASCII bytes -- confirmed in
             * the wild ("STOL_V\xc4ND", "hatbr\xe4tte03_1") -- which are
             * Latin-1/CP1252, not UTF-8; emitting them raw produced
             * invalid UTF-8 inside a JSON string (found via a full-corpus
             * json.load() sweep after the first --export-split batch:
             * exactly 2/7091 AOBs hit this). \u00XX is a lossless escape
             * here since Latin-1 code points 0x80-0xFF map 1:1 onto the
             * same Unicode code points. */
            fprintf(f, "\\u%04x", c);
        }
    }
}

int aob_export_split(const aob_model_t *model, const char *out_dir)
{
    if (!mkdir_p(out_dir)) {
        fprintf(stderr, "aob_export: cannot create directory '%s'\n", out_dir);
        return 0;
    }

    /* ── positions.bin ── */
    {
        FILE *f = open_out(out_dir, "positions.bin");
        if (!f) return 0;
        for (int i = 0; i < model->total_vertices; i++) {
            const aob_vertex_t *v = &model->bind_vertices[i];
            float xyz[3] = { v->x, v->y, v->z };
            fwrite(xyz, sizeof(float), 3, f);
        }
        fclose(f);
    }

    /* ── uv.bin ── */
    {
        FILE *f = open_out(out_dir, "uv.bin");
        if (!f) return 0;
        for (int i = 0; i < model->n_uv; i++) {
            float uv[2] = { model->uv_table[i][0], model->uv_table[i][1] };
            fwrite(uv, sizeof(float), 2, f);
        }
        fclose(f);
    }

    /* ── colors.bin ── */
    {
        FILE *f = open_out(out_dir, "colors.bin");
        if (!f) return 0;
        fwrite(model->argb_table, sizeof(uint32_t), (size_t)model->n_argb, f);
        fclose(f);
    }

    /* ── vertex_bone.bin ── */
    {
        FILE *f = open_out(out_dir, "vertex_bone.bin");
        if (!f) return 0;
        for (int i = 0; i < model->total_vertices; i++) {
            int32_t bone = (int32_t)model->vert_owner_bone[i];
            fwrite(&bone, sizeof(int32_t), 1, f);
        }
        fclose(f);
    }

    /* ── surf_indices.bin / strip_lens.bin, recording each surface's
     *    (offset,count) range as we go for the manifest ── */
    FILE *fi = open_out(out_dir, "surf_indices.bin");
    if (!fi) return 0;
    FILE *fs = open_out(out_dir, "strip_lens.bin");
    if (!fs) { fclose(fi); return 0; }

    int index_cursor[AOB_MAX_OBJECTS][AOB_MAX_SURFACES];
    int strip_cursor[AOB_MAX_OBJECTS][AOB_MAX_SURFACES];
    int running_index = 0, running_strip = 0;

    for (int oi = 0; oi < model->n_objects; oi++) {
        const aob_object_t *obj = &model->objects[oi];
        for (int si = 0; si < obj->n_surfaces; si++) {
            const aob_surface_t *surf = &obj->surfaces[si];
            index_cursor[oi][si] = running_index;
            strip_cursor[oi][si] = running_strip;

            for (int k = 0; k < surf->n_indices; k++) {
                uint16_t triple[3] = { surf->indices[k], surf->uv_indices[k], (uint16_t)aob_surf_argb_abs(model, obj, surf->argb_indices[k]) };   /* (1182) still global */
                fwrite(triple, sizeof(uint16_t), 3, fi);
            }
            running_index += surf->n_indices;

            fwrite(surf->strip_lens, sizeof(uint8_t), (size_t)surf->n_strips, fs);
            running_strip += surf->n_strips;
        }
    }
    fclose(fi);
    fclose(fs);

    /* ── manifest.json ── */
    FILE *fm = open_out(out_dir, "manifest.json");
    if (!fm) return 0;

    fprintf(fm, "{\n");
    fprintf(fm, "  \"format\": \"aob_split_v1\",\n");
    fprintf(fm, "  \"source_file\": \"");
    json_escape_fputs(model->filename, fm);
    fprintf(fm, "\",\n");
    fprintf(fm, "  \"version\": %u,\n", model->version);
    fprintf(fm, "  \"bounding_radius\": %g,\n", model->bounding_radius);
    fprintf(fm, "  \"needs_z_rotation\": %s,\n", model->needs_z_rotation ? "true" : "false");
    fprintf(fm, "  \"total_vertices\": %d,\n", model->total_vertices);
    fprintf(fm, "  \"total_uv\": %d,\n", model->n_uv);
    fprintf(fm, "  \"total_colors\": %d,\n", model->n_argb);
    fprintf(fm, "  \"files\": {\n");
    fprintf(fm, "    \"positions\": \"positions.bin\",\n");
    fprintf(fm, "    \"uv\": \"uv.bin\",\n");
    fprintf(fm, "    \"colors\": \"colors.bin\",\n");
    fprintf(fm, "    \"vertex_bone\": \"vertex_bone.bin\",\n");
    fprintf(fm, "    \"surf_indices\": \"surf_indices.bin\",\n");
    fprintf(fm, "    \"strip_lens\": \"strip_lens.bin\"\n");
    fprintf(fm, "  },\n");

    /* Skeleton / scene-graph nodes */
    fprintf(fm, "  \"nodes\": [\n");
    for (int ni = 0; ni < model->n_nodes; ni++) {
        const aob_node_t *n = &model->nodes[ni];
        fprintf(fm, "    { \"index\": %d, \"name\": \"", ni);
        json_escape_fputs(n->name, fm);
        fprintf(fm, "\", \"parent\": %d, \"bone_slot\": %d, \"local_matrix\": [",
                n->parent, n->bone_slot);
        for (int k = 0; k < 12; k++)
            fprintf(fm, "%s%g", k ? ", " : "", n->local_matrix[k]);
        fprintf(fm, "] }%s\n", (ni + 1 < model->n_nodes) ? "," : "");
    }
    fprintf(fm, "  ],\n");

    /* slot -> node index map, only up to the highest slot actually used */
    int max_slot = -1;
    for (int s = 0; s < AOB_MAX_BONE_SLOTS; s++)
        if (model->slot_to_node[s] >= 0) max_slot = s;
    fprintf(fm, "  \"slot_to_node\": [");
    for (int s = 0; s <= max_slot; s++)
        fprintf(fm, "%s%d", s ? ", " : "", model->slot_to_node[s]);
    fprintf(fm, "],\n");

    /* Objects + surfaces */
    fprintf(fm, "  \"objects\": [\n");
    for (int oi = 0; oi < model->n_objects; oi++) {
        const aob_object_t *obj = &model->objects[oi];
        fprintf(fm, "    {\n");
        fprintf(fm, "      \"name\": \"");
        json_escape_fputs(obj->name, fm);
        fprintf(fm, "\",\n");
        fprintf(fm, "      \"alpha\": %d,\n", obj->alpha);
        fprintf(fm, "      \"vert_base\": %d, \"vert_count\": %d,\n", obj->vert_base, obj->vert_count);
        fprintf(fm, "      \"uv_base\": %d, \"uv_count\": %d,\n", obj->uv_base, obj->uv_count);
        fprintf(fm, "      \"argb_base\": %d, \"argb_count\": %d,\n", obj->argb_base, obj->argb_count);
        fprintf(fm, "      \"surfaces\": [\n");
        for (int si = 0; si < obj->n_surfaces; si++) {
            const aob_surface_t *surf = &obj->surfaces[si];
            fprintf(fm, "        { \"texture\": \"");
            json_escape_fputs(surf->texture, fm);
            /* The ENVM/ENVS reflection layer, when the surface has one. */
            fprintf(fm, "\", \"env_texture\": \"");
            json_escape_fputs(surf->env_texture, fm);
            fprintf(fm, "\", \"env_mode\": %d, \"env_strength\": %d",
                    surf->env_mode, surf->env_strength);
            fprintf(fm, ", \"alpha\": %d, \"bone\": %d, "
                    "\"index_offset\": %d, \"index_count\": %d, "
                    "\"strip_offset\": %d, \"strip_count\": %d }%s\n",
                    surf->alpha, surf->bone,
                    index_cursor[oi][si], surf->n_indices,
                    strip_cursor[oi][si], surf->n_strips,
                    (si + 1 < obj->n_surfaces) ? "," : "");
        }
        fprintf(fm, "      ]\n");
        fprintf(fm, "    }%s\n", (oi + 1 < model->n_objects) ? "," : "");
    }
    fprintf(fm, "  ]\n");
    fprintf(fm, "}\n");
    fclose(fm);

    fprintf(stderr, "aob_export: wrote %d vertices, %d uv, %d colors, %d objects to '%s'\n",
            model->total_vertices, model->n_uv, model->n_argb, model->n_objects, out_dir);
    return 1;
}
