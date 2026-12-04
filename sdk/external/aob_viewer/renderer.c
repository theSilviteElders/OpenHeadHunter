/*
 * renderer.c — OpenGL mesh upload, draw, camera maths
 */

#include "renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>

#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>

/* PVR texture decoder (sdk/impl/pvr_texture.c, linked into aob_viewer) */
#include "../../include/pvr_texture.h"

/* ── Texture search ──────────────────────────────────────────────────────── */

/* Case-insensitive recursive search for <name>.PVR under root_dir.
 * Writes found path into out_path (size out_sz). Returns 1 on success. */
static int find_pvr_recursive(const char *root_dir, const char *name,
                               char *out_path, size_t out_sz, int depth)
{
    if (depth > 4) return 0;
    DIR *d = opendir(root_dir);
    if (!d) return 0;

    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;

        char full[1024];
        snprintf(full, sizeof(full), "%s/%s", root_dir, e->d_name);

        struct stat st;
        if (stat(full, &st) != 0) continue;

        if (S_ISDIR(st.st_mode)) {
            if (find_pvr_recursive(full, name, out_path, out_sz, depth + 1))
                { closedir(d); return 1; }
        } else if (S_ISREG(st.st_mode)) {
            /* Check if filename (sans extension) matches name (case-insensitive) */
            char base[256];
            strncpy(base, e->d_name, sizeof(base) - 1);
            base[sizeof(base)-1] = '\0';
            char *dot = strrchr(base, '.');
            if (!dot) continue;
            *dot = '\0';
            const char *ext = dot + 1;
            if (strcasecmp(ext, "pvr") != 0) continue;
            if (strcasecmp(base, name) == 0) {
                snprintf(out_path, out_sz, "%s", full);
                closedir(d);
                return 1;
            }
        }
    }
    closedir(d);
    return 0;
}

/* Walk up from aob_path looking for <name>.PVR anywhere under each ancestor.
 * Handles cases where the texture tree is a sibling of the model tree.
 * Sets *has_alpha_out to 1 if the texture has an alpha channel (ARGB1555/ARGB4444). */
static unsigned int load_pvr_for_name(const char *name, const char *aob_path,
                                      int *has_alpha_out)
{
    if (has_alpha_out) *has_alpha_out = 0;
    if (!name || !name[0]) return 0;

    char dir[1024];
    strncpy(dir, aob_path, sizeof(dir) - 1);
    dir[sizeof(dir)-1] = '\0';
    char *sl = strrchr(dir, '/');
    if (sl) *sl = '\0'; else dir[0] = '\0';

    for (int up = 0; up <= 6; up++) {
        char found[1024];
        if (find_pvr_recursive(dir, name, found, sizeof(found), 0)) {
            printf("  Texture: %s\n", found);
            FILE *f = fopen(found, "rb");
            if (!f) return 0;
            fseek(f, 0, SEEK_END);
            long fsz = ftell(f); rewind(f);
            if (fsz <= 0 || fsz > 16*1024*1024) { fclose(f); return 0; }
            uint8_t *buf = (uint8_t *)malloc((size_t)fsz);
            if (!buf) { fclose(f); return 0; }
            if (fread(buf, 1, (size_t)fsz, f) != (size_t)fsz)
                { free(buf); fclose(f); return 0; }
            fclose(f);
            if (has_alpha_out) *has_alpha_out = pvr_has_alpha(buf, (int)fsz);
            unsigned int tid = pvr_upload_texture(buf, (int)fsz);
            free(buf);
            return tid;
        }
        char *p = strrchr(dir, '/');
        if (!p) break;
        *p = '\0';
    }
    return 0;
}

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ── Upload ──────────────────────────────────────────────────────────────── */

/* Interleaved vertex layout sent to GPU:
   [x,y,z, u,v, r,g,b,a, nx,ny,nz]   (12 × float = 48 bytes)

   nx/ny/nz come from the AOB's NVER tag. Ground truth (todo.md (57)): the
   engine skins the normal array with the same routine as the positions --
   FUN_8c0c3fa4 calls FUN_8c0105ac twice, once with obj+0x50 and once with
   obj+0x4c. They replace the shader's old screen-space-derivative guess. */
typedef struct { float x,y,z, u,v, r,g,b,a, nx,ny,nz; } gl_vert_t;

static void argb_to_rgba(uint32_t argb, float *r, float *g, float *b, float *a)
{
    *a = ((argb >> 24) & 0xFF) / 255.0f;
    *r = ((argb >> 16) & 0xFF) / 255.0f;
    *g = ((argb >>  8) & 0xFF) / 255.0f;
    *b = ((argb      ) & 0xFF) / 255.0f;
}

static void upload_surface(aob_gl_mesh_t *mesh,
                            const aob_surface_t *surf)
{
    if (surf->n_vertices == 0 || surf->n_indices == 0) return;

    /* Build interleaved buffer */
    gl_vert_t *vbuf = (gl_vert_t *)malloc(
        (size_t)surf->n_vertices * sizeof(gl_vert_t));
    if (!vbuf) return;

    for (int i = 0; i < surf->n_vertices; i++) {
        const aob_vertex_t *v = &surf->vertices[i];
        vbuf[i].x = v->x; vbuf[i].y = v->y; vbuf[i].z = v->z;
        vbuf[i].u = v->u; vbuf[i].v = v->v;
        vbuf[i].nx = 0.0f; vbuf[i].ny = 0.0f; vbuf[i].nz = 0.0f;
        argb_to_rgba(v->argb,
                     &vbuf[i].r, &vbuf[i].g, &vbuf[i].b, &vbuf[i].a);
    }

    glGenVertexArrays(1, &mesh->vao);
    glGenBuffers(1, &mesh->vbo);
    glGenBuffers(1, &mesh->ebo);

    glBindVertexArray(mesh->vao);

    glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)(surf->n_vertices * sizeof(gl_vert_t)),
                 vbuf, GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 (GLsizeiptr)(surf->n_indices * sizeof(uint16_t)),
                 surf->indices, GL_STATIC_DRAW);

    /* Attribute 0: position (xyz) */
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                          sizeof(gl_vert_t), (void*)0);

    /* Attribute 1: UV */
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE,
                          sizeof(gl_vert_t), (void*)(3 * sizeof(float)));

    /* Attribute 2: colour */
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE,
                          sizeof(gl_vert_t), (void*)(5 * sizeof(float)));

    /* Attribute 3: NVER normal */
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE,
                          sizeof(gl_vert_t), (void*)(9 * sizeof(float)));

    glBindVertexArray(0);
    free(vbuf);

    mesh->n_indices    = surf->n_indices;
    mesh->texture_id   = 0; /* textures not loaded yet */
    strncpy(mesh->texture_name, surf->texture, AOB_NAME_LEN - 1);
    mesh->colour[0] = mesh->colour[1] = mesh->colour[2] = mesh->colour[3] = 1.0f;
}

int renderer_upload(aob_scene_t *scene, const aob_model_t *model)
{
    memset(scene, 0, sizeof(*scene));

    /* Per-surface meshes */
    for (int oi = 0; oi < model->n_objects; oi++) {
        const aob_object_t *obj = &model->objects[oi];
        float alpha = obj->alpha / 255.0f;
        for (int si = 0; si < obj->n_surfaces; si++) {
            if (scene->n_meshes >= MAX_GL_MESHES) break;
            aob_gl_mesh_t *mesh = &scene->meshes[scene->n_meshes];
            upload_surface(mesh, &obj->surfaces[si]);
            if (mesh->n_indices > 0) {
                mesh->colour[3] = alpha;
                scene->n_meshes++;
            }
        }
    }

    /* Fallback: merged mesh (UV-expanded draw_verts if available, else all_vertices) */
    {
        const aob_vertex_t *src_verts;
        int                 n_verts;
        const uint32_t     *src_idx;
        int                 n_idx;

        if (model->n_draw_verts > 0 && model->n_draw_indices > 0) {
            /* Prefer UV-expanded vertices (POIN + UVVE via DL_B) */
            src_verts = model->draw_verts;
            n_verts   = model->n_draw_verts;
            src_idx   = model->draw_indices;
            n_idx     = model->n_draw_indices;
        } else if (model->total_vertices > 0 && model->total_indices > 0) {
            /* Fallback: original POIN vertices (UV = 0) */
            src_verts = model->all_vertices;
            n_verts   = model->total_vertices;
            src_idx   = model->all_indices;
            n_idx     = model->total_indices;
        } else {
            goto after_fallback;
        }

        gl_vert_t *vbuf = (gl_vert_t *)malloc((size_t)n_verts * sizeof(gl_vert_t));
        if (vbuf) {
            for (int i = 0; i < n_verts; i++) {
                const aob_vertex_t *v = &src_verts[i];
                vbuf[i].x = v->x; vbuf[i].y = v->y; vbuf[i].z = v->z;
                vbuf[i].u = v->u; vbuf[i].v = v->v;
                { const float *nn = (src_verts == model->draw_verts)
                                    ? model->draw_vert_normals[i]
                                    : model->vert_normals[i];
                  vbuf[i].nx = nn[0]; vbuf[i].ny = nn[1]; vbuf[i].nz = nn[2]; }
                argb_to_rgba(v->argb,
                             &vbuf[i].r, &vbuf[i].g,
                             &vbuf[i].b, &vbuf[i].a);
            }
            glGenVertexArrays(1, &scene->fallback_vao);
            glGenBuffers(1, &scene->fallback_vbo);
            glGenBuffers(1, &scene->fallback_ebo);
            glBindVertexArray(scene->fallback_vao);
            glBindBuffer(GL_ARRAY_BUFFER, scene->fallback_vbo);
            glBufferData(GL_ARRAY_BUFFER,
                         (GLsizeiptr)(n_verts * sizeof(gl_vert_t)),
                         vbuf, GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, scene->fallback_ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                         (GLsizeiptr)(n_idx * sizeof(uint32_t)),
                         src_idx, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)0);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)(3*sizeof(float)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)(5*sizeof(float)));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)(9*sizeof(float)));
            glBindVertexArray(0);
            free(vbuf);
            scene->fallback_n_indices  = n_idx;
            scene->fallback_n_vertices = model->total_vertices; /* POIN count for point draw */
            scene->has_fallback = 1;
        }
    }
    after_fallback:;

    /* Load PVR textures per surface (for the fallback VAO draw_indices path) */
    if (scene->has_fallback && model->n_draw_verts > 0) {
        /* Flat name→(tid,alpha) cache to avoid reloading shared textures */
        struct { char name[AOB_NAME_LEN]; unsigned int tid; int has_alpha; }
            tcache[MAX_SURF_RANGES];
        int ncache = 0;

        int rn = 0;
        for (int oi = 0; oi < model->n_objects && rn < MAX_SURF_RANGES; oi++) {
            const aob_object_t *obj = &model->objects[oi];
            for (int si = 0; si < obj->n_surfaces && rn < MAX_SURF_RANGES; si++) {
                const aob_surface_t *surf = &obj->surfaces[si];
                if (surf->draw_idx_count <= 0) continue;
                scene->surf_ranges[rn].draw_idx_start = surf->draw_idx_start;
                scene->surf_ranges[rn].draw_idx_count  = surf->draw_idx_count;
                scene->surf_ranges[rn].visible          = surf->visible;

                unsigned int tid = 0;
                int has_alpha = 0;
                if (surf->texture[0]) {
                    /* Check cache first */
                    int found = 0;
                    for (int k = 0; k < ncache; k++) {
                        if (strcasecmp(tcache[k].name, surf->texture) == 0) {
                            tid = tcache[k].tid;
                            has_alpha = tcache[k].has_alpha;
                            found = 1; break;
                        }
                    }
                    if (!found) {
                        tid = load_pvr_for_name(surf->texture, model->filename,
                                                &has_alpha);
                        if (ncache < MAX_SURF_RANGES) {
                            strncpy(tcache[ncache].name, surf->texture,
                                    AOB_NAME_LEN - 1);
                            tcache[ncache].name[AOB_NAME_LEN-1] = '\0';
                            tcache[ncache].tid       = tid;
                            tcache[ncache].has_alpha = has_alpha;
                            ncache++;
                        }
                    }
                }
                scene->surf_ranges[rn].texture_id = tid;
                /* ADDI forces the translucent path even for an opaque texture
                 * -- FUN_8c0c3fa4 only takes its opaque branch when the ADDI
                 * bit is clear. See aob_surface_t. */
                scene->surf_ranges[rn].has_alpha   = has_alpha || surf->additive;
                scene->surf_ranges[rn].additive        = surf->additive;
                scene->surf_ranges[rn].filter_bilinear = surf->filter_bilinear;
                rn++;
            }
        }
        scene->n_surf_ranges = rn;
    } else if (scene->has_fallback) {
        /* No draw_verts: single-texture fallback for simple models */
        const char *tex_name = NULL;
        for (int oi = 0; oi < model->n_objects && !tex_name; oi++) {
            const aob_object_t *obj = &model->objects[oi];
            for (int si = 0; si < obj->n_surfaces; si++) {
                if (obj->surfaces[si].texture[0]) {
                    tex_name = obj->surfaces[si].texture;
                    break;
                }
            }
        }
        if (tex_name)
            scene->fallback_texture_id =
                load_pvr_for_name(tex_name, model->filename, NULL);
    }

    /* Dedicated points VAO from POIN data (always original vertex order for labels) */
    if (model->total_vertices > 0) {
        float *pts = (float *)malloc((size_t)model->total_vertices * 3 * sizeof(float));
        if (pts) {
            for (int i = 0; i < model->total_vertices; i++) {
                pts[i*3+0] = model->all_vertices[i].x;
                pts[i*3+1] = model->all_vertices[i].y;
                pts[i*3+2] = model->all_vertices[i].z;
            }
            glGenVertexArrays(1, &scene->points_vao);
            glGenBuffers(1, &scene->points_vbo);
            glBindVertexArray(scene->points_vao);
            glBindBuffer(GL_ARRAY_BUFFER, scene->points_vbo);
            glBufferData(GL_ARRAY_BUFFER,
                         (GLsizeiptr)(model->total_vertices * 3 * sizeof(float)),
                         pts, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
            glBindVertexArray(0);
            scene->points_count = model->total_vertices;
            free(pts);
        }
    }

    /* Bone joint positions — translation column of each 3DTM matrix.
     * Only bones from CHLD tags (slot >= 0) represent real skeleton joints. */
    int n_joints = 0;
    for (int i = 0; i < model->n_bones; i++)
        if (model->bones[i].slot >= 0) n_joints++;

    if (n_joints > 0) {
        float *pts = (float *)malloc((size_t)n_joints * 3 * sizeof(float));
        if (pts) {
            int k = 0;
            for (int i = 0; i < model->n_bones; i++) {
                const aob_bone_t *b = &model->bones[i];
                if (b->slot < 0) continue;
                /* bone translations already rotated in parse_tagstream if needed */
                pts[k*3+0] = b->m[3];
                pts[k*3+1] = b->m[7];
                pts[k*3+2] = b->m[11];
                k++;
            }
            glGenVertexArrays(1, &scene->bone_vao);
            glGenBuffers(1, &scene->bone_vbo);
            glBindVertexArray(scene->bone_vao);
            glBindBuffer(GL_ARRAY_BUFFER, scene->bone_vbo);
            glBufferData(GL_ARRAY_BUFFER,
                         (GLsizeiptr)(n_joints * 3 * sizeof(float)),
                         pts, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
            glBindVertexArray(0);
            scene->bone_count = n_joints;
            free(pts);
        }
    }

    /* Proximity edges VBO for mode 5 */
    if (model->n_prox_edges > 0) {
        int npe = model->n_prox_edges;
        float *pbuf = (float *)malloc((size_t)(npe * 6) * sizeof(float));
        if (pbuf) {
            for (int i = 0; i < npe; i++) {
                int a = model->prox_edges[i][0];
                int b = model->prox_edges[i][1];
                pbuf[i*6+0] = model->all_vertices[a].x;
                pbuf[i*6+1] = model->all_vertices[a].y;
                pbuf[i*6+2] = model->all_vertices[a].z;
                pbuf[i*6+3] = model->all_vertices[b].x;
                pbuf[i*6+4] = model->all_vertices[b].y;
                pbuf[i*6+5] = model->all_vertices[b].z;
            }
            glGenVertexArrays(1, &scene->prox_vao);
            glGenBuffers(1, &scene->prox_vbo);
            glBindVertexArray(scene->prox_vao);
            glBindBuffer(GL_ARRAY_BUFFER, scene->prox_vbo);
            glBufferData(GL_ARRAY_BUFFER,
                         (GLsizeiptr)(npe * 6 * sizeof(float)),
                         pbuf, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                                  3 * sizeof(float), (void*)0);
            glBindVertexArray(0);
            scene->prox_n_verts = npe * 2;
            free(pbuf);
        }
    }

    /* Proximity triangles (flat-shaded solid for mode 5) — carries UV +
     * vertex colour (from the representative UV/ARGB stashed onto each raw
     * POIN vertex by build_draw_verts) so the real texture can be tested
     * on the brute-force reconstructed geometry. */
    if (model->n_prox_tris > 0) {
        int nt = model->n_prox_tris;
        gl_vert_t *tbuf = (gl_vert_t *)malloc((size_t)(nt * 3) * sizeof(gl_vert_t));
        if (tbuf) {
            for (int i = 0; i < nt; i++) {
                for (int v = 0; v < 3; v++) {
                    int idx = model->prox_tris[i][v];
                    const aob_vertex_t *sv = &model->all_vertices[idx];
                    gl_vert_t *dv = &tbuf[i*3 + v];
                    dv->x = sv->x; dv->y = sv->y; dv->z = sv->z;
                    dv->u = sv->u; dv->v = sv->v;
                    argb_to_rgba(sv->argb, &dv->r, &dv->g, &dv->b, &dv->a);
                }
            }
            glGenVertexArrays(1, &scene->prox_tri_vao);
            glGenBuffers(1, &scene->prox_tri_vbo);
            glBindVertexArray(scene->prox_tri_vao);
            glBindBuffer(GL_ARRAY_BUFFER, scene->prox_tri_vbo);
            glBufferData(GL_ARRAY_BUFFER,
                         (GLsizeiptr)(nt * 3 * sizeof(gl_vert_t)),
                         tbuf, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)0);
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)(3*sizeof(float)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)(5*sizeof(float)));
            glEnableVertexAttribArray(3);
            glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE,
                                  sizeof(gl_vert_t), (void*)(9*sizeof(float)));
            glBindVertexArray(0);
            scene->prox_tri_n_verts = nt * 3;
            free(tbuf);
        }
    }

    printf("renderer_upload: %d meshes, fallback=%d (%d verts, %d idx), %d bone joints, draw_verts=%d surf_ranges=%d prox_edges=%d\n",
           scene->n_meshes, scene->has_fallback,
           model->total_vertices, model->total_indices, scene->bone_count,
           model->n_draw_verts, scene->n_surf_ranges, model->n_prox_edges);
    return 1;
}

void renderer_sync_visibility(aob_scene_t *scene, const aob_model_t *model)
{
    /* Same object/surface traversal order as the surf_ranges-building loop
     * in renderer_upload() above -- must stay in lockstep with it, since
     * this walks index-for-index without re-checking draw_idx_count. */
    int rn = 0;
    for (int oi = 0; oi < model->n_objects && rn < MAX_SURF_RANGES; oi++) {
        const aob_object_t *obj = &model->objects[oi];
        for (int si = 0; si < obj->n_surfaces && rn < MAX_SURF_RANGES; si++) {
            const aob_surface_t *surf = &obj->surfaces[si];
            if (surf->draw_idx_count <= 0) continue;
            scene->surf_ranges[rn].visible = surf->visible;
            rn++;
        }
    }
}

void renderer_update_fallback_vertices(aob_scene_t *scene, const aob_model_t *model)
{
    if (!scene->has_fallback || !scene->fallback_vbo || model->n_draw_verts <= 0)
        return;

    gl_vert_t *vbuf = (gl_vert_t *)malloc((size_t)model->n_draw_verts * sizeof(gl_vert_t));
    if (!vbuf) return;
    for (int i = 0; i < model->n_draw_verts; i++) {
        const aob_vertex_t *v = &model->draw_verts[i];
        vbuf[i].x = v->x; vbuf[i].y = v->y; vbuf[i].z = v->z;
        vbuf[i].u = v->u; vbuf[i].v = v->v;
        vbuf[i].nx = 0.0f; vbuf[i].ny = 0.0f; vbuf[i].nz = 0.0f;
        argb_to_rgba(v->argb, &vbuf[i].r, &vbuf[i].g, &vbuf[i].b, &vbuf[i].a);
    }
    glBindBuffer(GL_ARRAY_BUFFER, scene->fallback_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    (GLsizeiptr)(model->n_draw_verts * sizeof(gl_vert_t)), vbuf);
    free(vbuf);
}

void renderer_free(aob_scene_t *scene)
{
    for (int i = 0; i < scene->n_meshes; i++) {
        aob_gl_mesh_t *m = &scene->meshes[i];
        if (m->vao) glDeleteVertexArrays(1, &m->vao);
        if (m->vbo) glDeleteBuffers(1, &m->vbo);
        if (m->ebo) glDeleteBuffers(1, &m->ebo);
    }
    if (scene->has_fallback) {
        glDeleteVertexArrays(1, &scene->fallback_vao);
        glDeleteBuffers(1, &scene->fallback_vbo);
        glDeleteBuffers(1, &scene->fallback_ebo);
    }
    if (scene->bone_vao) {
        glDeleteVertexArrays(1, &scene->bone_vao);
        glDeleteBuffers(1, &scene->bone_vbo);
    }
    if (scene->points_vao) {
        glDeleteVertexArrays(1, &scene->points_vao);
        glDeleteBuffers(1, &scene->points_vbo);
    }
    if (scene->prox_vao) {
        glDeleteVertexArrays(1, &scene->prox_vao);
        glDeleteBuffers(1, &scene->prox_vbo);
    }
    if (scene->prox_tri_vao) {
        glDeleteVertexArrays(1, &scene->prox_tri_vao);
        glDeleteBuffers(1, &scene->prox_tri_vbo);
    }
    if (scene->fallback_texture_id)
        glDeleteTextures(1, &scene->fallback_texture_id);
    /* Free per-surface texture IDs, avoiding double-free for shared textures */
    for (int i = 0; i < scene->n_surf_ranges; i++) {
        unsigned int tid = scene->surf_ranges[i].texture_id;
        if (!tid) continue;
        int dupe = 0;
        for (int j = 0; j < i; j++)
            if (scene->surf_ranges[j].texture_id == tid) { dupe = 1; break; }
        if (!dupe) glDeleteTextures(1, &tid);
    }
    memset(scene, 0, sizeof(*scene));
}

/* ── Draw ────────────────────────────────────────────────────────────────── */

/* Feed the fragment shader's ROM-shaped light array (todo.md (69)-(71)).
 *
 * Layout is the one FUN_8c0c6dd8 packs per bone: xyz = light direction scaled by
 * the light-group's lgts[1], w = the light's intensity scaled by lgts[2]. The
 * shader folds them with max() against uLightFloor (= lgts[3]).
 *
 * These particular values are NOT from the ROM. The real ones are gathered per
 * object from the cell it occupies plus the global dynamic light array, and a
 * standalone .AOB carries no cell -- so a viewer can only ever supply stand-ins.
 * Two lights are enough to read shape; the remaining rows stay zero, which max()
 * discards exactly as the hardware pad rows do. */
static const float DEFAULT_LIGHTS[4][4] = {
    /* key, upper-front-right */ {  0.359f,  0.717f,  0.538f, 0.20f },
    /* fill, from behind      */ { -0.065f, -0.098f, -0.327f, 0.20f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
    { 0.0f, 0.0f, 0.0f, 0.0f },
};
#define DEFAULT_LIGHT_FLOOR 0.30f

/* Von renderer_set_lights() gesetzte Ersatzwerte. Solange niemand sie setzt,
 * verhaelt sich diese Datei exakt wie vorher -- aob_viewer ruft sie nie. */
static float g_lights[4][4];
static float g_light_floor = DEFAULT_LIGHT_FLOOR;
static int   g_lights_overridden = 0;

void renderer_set_lights(const float lights[16], float light_floor)
{
    if (!lights) { g_lights_overridden = 0; return; }
    memcpy(g_lights, lights, sizeof(g_lights));
    g_light_floor = light_floor;
    g_lights_overridden = 1;
}

static void set_default_lights(unsigned int shader)
{
    const float *rows = g_lights_overridden ? &g_lights[0][0]
                                            : &DEFAULT_LIGHTS[0][0];
    int lloc = glGetUniformLocation(shader, "uLights");
    if (lloc >= 0) glUniform4fv(lloc, 4, rows);
    int floc = glGetUniformLocation(shader, "uLightFloor");
    if (floc >= 0)
        glUniform1f(floc, g_lights_overridden ? g_light_floor
                                              : DEFAULT_LIGHT_FLOOR);
}

void renderer_draw_proximity(const aob_scene_t *scene, unsigned int main_shader,
                             unsigned int flat_shader, const float mvp[16])
{
    /* Solid pass: flat-lit proximity triangles using main shader.
     * Test-fits the model's real texture onto the brute-force reconstructed
     * geometry using the representative UV stashed per raw vertex. */
    if (scene->prox_tri_vao && scene->prox_tri_n_verts > 0) {
        glUseProgram(main_shader);
        int loc = glGetUniformLocation(main_shader, "uMVP");
        if (loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);
        float white[4] = {1,1,1,1};
        int cloc = glGetUniformLocation(main_shader, "uColour");
        if (cloc >= 0) glUniform4fv(cloc, 1, white);
        set_default_lights(main_shader);

        int tex_loc = glGetUniformLocation(main_shader, "uHasTexture");
        int tunit_loc = glGetUniformLocation(main_shader, "uTex");
        unsigned int tid = scene->fallback_texture_id;
        if (!tid && scene->n_surf_ranges > 0) tid = scene->surf_ranges[0].texture_id;
        if (tid) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tid);
            if (tunit_loc >= 0) glUniform1i(tunit_loc, 0);
            if (tex_loc   >= 0) glUniform1i(tex_loc, 1);
        } else if (tex_loc >= 0) {
            glUniform1i(tex_loc, 0);
        }

        glDisable(GL_CULL_FACE);
        glBindVertexArray(scene->prox_tri_vao);
        glDrawArrays(GL_TRIANGLES, 0, scene->prox_tri_n_verts);
        glBindVertexArray(0);
        if (tid) glBindTexture(GL_TEXTURE_2D, 0);
    }

    /* Edge overlay: yellow wireframe from kNN edges */
    if (scene->prox_vao && scene->prox_n_verts > 0) {
        glUseProgram(flat_shader);
        int loc = glGetUniformLocation(flat_shader, "uMVP");
        if (loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);
        float yellow[4] = {1.0f, 0.85f, 0.0f, 0.5f};
        int cloc = glGetUniformLocation(flat_shader, "uColour");
        if (cloc >= 0) glUniform4fv(cloc, 1, yellow);
        glBindVertexArray(scene->prox_vao);
        glLineWidth(1.0f);
        glDrawArrays(GL_LINES, 0, scene->prox_n_verts);
        glBindVertexArray(0);
    }
}

void renderer_draw(const aob_scene_t *scene, unsigned int shader,
                   const float mvp[16])
{
    /* Set MVP uniform */
    int loc = glGetUniformLocation(shader, "uMVP");
    if (loc >= 0)
        glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);

    /* Default: no texture */
    int tex_loc = glGetUniformLocation(shader, "uHasTexture");
    if (tex_loc >= 0) glUniform1i(tex_loc, 0);

    set_default_lights(shader);

    if (scene->n_meshes > 0) {
        for (int i = 0; i < scene->n_meshes; i++) {
            const aob_gl_mesh_t *m = &scene->meshes[i];
            if (!m->vao || m->n_indices == 0) continue;

            /* Per-mesh colour tint */
            int cloc = glGetUniformLocation(shader, "uColour");
            if (cloc >= 0)
                glUniform4fv(cloc, 1, m->colour);

            glBindVertexArray(m->vao);
            glDrawElements(GL_TRIANGLE_STRIP, m->n_indices,
                           GL_UNSIGNED_SHORT, 0);
        }
    } else if (scene->has_fallback) {
        float white[4] = {1,1,1,1};
        int cloc = glGetUniformLocation(shader, "uColour");
        if (cloc >= 0) glUniform4fv(cloc, 1, white);
        int tunit_loc = glGetUniformLocation(shader, "uTex");

        glDisable(GL_CULL_FACE);
        glBindVertexArray(scene->fallback_vao);

        if (scene->n_surf_ranges > 0) {
            /* Two-pass: opaque surfaces first, then alpha surfaces with blending */
            for (int pass = 0; pass < 2; pass++) {
                if (pass == 1) {
                    glEnable(GL_BLEND);
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                    glDepthMask(GL_FALSE);
                }
                for (int i = 0; i < scene->n_surf_ranges; i++) {
                    const aob_surf_range_t *r = &scene->surf_ranges[i];
                    if (!r->visible) continue;
                    if (pass == 0 && r->has_alpha) continue;
                    if (pass == 1 && !r->has_alpha) continue;
                    /* Blending is per-SURFACE on the DC, so one alpha pass
                     * legitimately mixes normal and additive strips. */
                    if (pass == 1)
                        glBlendFunc(GL_SRC_ALPHA,
                                    r->additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
                    if (r->texture_id) {
                        glActiveTexture(GL_TEXTURE0);
                        glBindTexture(GL_TEXTURE_2D, r->texture_id);
                        /* Filter is per-surface too, so it has to be set at
                         * draw time rather than at upload -- the same PVR can
                         * legitimately be sampled both ways. */
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                        r->filter_bilinear ? GL_LINEAR_MIPMAP_LINEAR
                                                           : GL_NEAREST_MIPMAP_NEAREST);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER,
                                        r->filter_bilinear ? GL_LINEAR : GL_NEAREST);
                        if (tunit_loc >= 0) glUniform1i(tunit_loc, 0);
                        if (tex_loc >= 0) glUniform1i(tex_loc, 1);
                    } else {
                        if (tex_loc >= 0) glUniform1i(tex_loc, 0);
                        glBindTexture(GL_TEXTURE_2D, 0);
                    }
                    glDrawElements(GL_TRIANGLE_STRIP, r->draw_idx_count, GL_UNSIGNED_INT,
                                   (void*)((size_t)r->draw_idx_start * sizeof(uint32_t)));
                }
                if (pass == 1) {
                    glDepthMask(GL_TRUE);
                    glDisable(GL_BLEND);
                }
            }
            glBindTexture(GL_TEXTURE_2D, 0);
        } else {
            /* Single-texture fallback for simple models without draw_verts */
            if (scene->fallback_texture_id) {
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, scene->fallback_texture_id);
                if (tunit_loc >= 0) glUniform1i(tunit_loc, 0);
                if (tex_loc >= 0) glUniform1i(tex_loc, 1);
            }
            glDrawElements(GL_TRIANGLE_STRIP, scene->fallback_n_indices,
                           GL_UNSIGNED_INT, 0);
            if (scene->fallback_texture_id)
                glBindTexture(GL_TEXTURE_2D, 0);
        }

    }
    glBindVertexArray(0);
}

void renderer_draw_bones(const aob_scene_t *scene, unsigned int flat_shader,
                         const float mvp[16])
{
    if (scene->bone_count == 0 || !scene->bone_vao) return;

    glUseProgram(flat_shader);
    int mvp_loc   = glGetUniformLocation(flat_shader, "uMVP");
    int col_loc   = glGetUniformLocation(flat_shader, "uColour");
    if (mvp_loc >= 0) glUniformMatrix4fv(mvp_loc, 1, GL_FALSE, mvp);

    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(scene->bone_vao);

    /* Yellow filled circles for bone joints */
    if (col_loc >= 0) glUniform4f(col_loc, 1.0f, 0.9f, 0.0f, 1.0f);
    glPointSize(10.0f);
    glDrawArrays(GL_POINTS, 0, scene->bone_count);
    glPointSize(1.0f);

    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

void renderer_draw_points(const aob_scene_t *scene, unsigned int shader,
                          const float mvp[16])
{
    if (!scene->points_vao || scene->points_count == 0) return;

    int loc = glGetUniformLocation(shader, "uMVP");
    if (loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);

    float col[4] = {0.25f, 1.0f, 0.45f, 1.0f};
    int cloc = glGetUniformLocation(shader, "uColour");
    if (cloc >= 0) glUniform4fv(cloc, 1, col);

    glBindVertexArray(scene->points_vao);
    glPointSize(5.0f);
    glDrawArrays(GL_POINTS, 0, scene->points_count);
    glPointSize(1.0f);
    glBindVertexArray(0);
}

void renderer_draw_ring_loops(const aob_scene_t *scene, unsigned int shader,
                              const float mvp[16], int ring_size)
{
    if (!scene->points_vao || scene->points_count == 0 || ring_size < 2) return;

    int loc  = glGetUniformLocation(shader, "uMVP");
    if (loc  >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);

    /* Cyan closed loops per group */
    float col[4] = {0.2f, 0.9f, 1.0f, 1.0f};
    int cloc = glGetUniformLocation(shader, "uColour");
    if (cloc >= 0) glUniform4fv(cloc, 1, col);

    glBindVertexArray(scene->points_vao);
    glLineWidth(1.8f);

    int n      = scene->points_count;
    int groups = n / ring_size;
    for (int g = 0; g < groups; g++)
        glDrawArrays(GL_LINE_LOOP, g * ring_size, ring_size);

    /* Remaining vertices (not a full group) — open line strip */
    int rem_start = groups * ring_size;
    if (rem_start < n)
        glDrawArrays(GL_LINE_STRIP, rem_start, n - rem_start);

    glLineWidth(1.0f);
    glBindVertexArray(0);
}

void renderer_draw_test_strip(const aob_scene_t *scene, unsigned int shader,
                              const float mvp[16])
{
    if (!scene->points_vao || scene->points_count == 0) return;

    int loc = glGetUniformLocation(shader, "uMVP");
    if (loc >= 0) glUniformMatrix4fv(loc, 1, GL_FALSE, mvp);

    /* Orange line strip: 0 → 1 → 2 → … → N */
    float col[4] = {1.0f, 0.6f, 0.1f, 1.0f};
    int cloc = glGetUniformLocation(shader, "uColour");
    if (cloc >= 0) glUniform4fv(cloc, 1, col);

    glBindVertexArray(scene->points_vao);
    glLineWidth(2.0f);
    glDrawArrays(GL_LINE_STRIP, 0, scene->points_count);
    glLineWidth(1.0f);
    glBindVertexArray(0);
}

/* ── Vertex label rendering ──────────────────────────────────────────────── */

/* 3×5 bitmap font for digits 0–9.
 * 15 bits: bits[14:12]=row0, bits[2:0]=row4. Within each 3-bit group bit2=left col.
 *
 * Visually:
 *   0=###/# #/# #/# #/###   1=.#./##./.#./.#./###   2=###/..#/.##/#../###
 *   3=###/..#/.##/..#/###   4=# #/# #/###/..#/..#   5=###/#../ ##/..#/ ##
 *   6=.##/#../###/# #/.##   7=###/..#/.#./.#./.#.   8=###/# #/###/# #/###
 *   9=###/# #/###/..#/..#
 */
static const uint16_t s_digit_font[10] = {
    0x7B6F, /* 0 */ 0x2C97, /* 1 */ 0x72E7, /* 2 */ 0x72CF, /* 3 */
    0x5BC9, /* 4 */ 0x798E, /* 5 */ 0x39EB, /* 6 */ 0x7292, /* 7 */
    0x7BCF, /* 8 */ 0x7BC9, /* 9 */
};

/* Project a 3-D point through the column-major MVP matrix to screen pixels.
 * Returns 0 if behind the camera or outside the frustum. */
static int project_point(const float mvp[16],
                         float x, float y, float z,
                         int win_w, int win_h,
                         float *sx, float *sy)
{
    float cx = mvp[0]*x + mvp[4]*y + mvp[8]*z  + mvp[12];
    float cy = mvp[1]*x + mvp[5]*y + mvp[9]*z  + mvp[13];
    float cw = mvp[3]*x + mvp[7]*y + mvp[11]*z + mvp[15];
    if (cw <= 0.0f) return 0;
    float nx = cx / cw, ny = cy / cw;
    if (nx < -1.0f || nx > 1.0f || ny < -1.0f || ny > 1.0f) return 0;
    *sx = (nx + 1.0f) * 0.5f * (float)win_w;
    *sy = (1.0f - ny) * 0.5f * (float)win_h;
    return 1;
}

/* Append two screen-space triangles (6 verts × 2 floats) for one font pixel. */
static int emit_pixel(float *buf, int n, int cap,
                      float px, float py, float s)
{
    if (n + 12 > cap) return n;
    float x1 = px + s, y1 = py + s;
    buf[n++]=px; buf[n++]=py;
    buf[n++]=x1; buf[n++]=py;
    buf[n++]=px; buf[n++]=y1;
    buf[n++]=x1; buf[n++]=py;
    buf[n++]=x1; buf[n++]=y1;
    buf[n++]=px; buf[n++]=y1;
    return n;
}

/* Append geometry for one ASCII digit at screen position (ox,oy). */
static int emit_digit(float *buf, int n, int cap,
                      int d, float ox, float oy, float scale)
{
    if (d < 0 || d > 9) return n;
    uint16_t bits = s_digit_font[d];
    for (int row = 0; row < 5; row++)
        for (int col = 0; col < 3; col++)
            if ((bits >> (14 - row*3 - col)) & 1)
                n = emit_pixel(buf, n, cap,
                               ox + (float)col * scale,
                               oy + (float)row * scale, scale);
    return n;
}

/* Append geometry for a non-negative integer label at screen position (ox,oy). */
static int emit_label(float *buf, int n, int cap,
                      int val, float ox, float oy, float scale)
{
    char tmp[8];
    int len = snprintf(tmp, sizeof(tmp), "%d", val);
    for (int i = 0; i < len; i++) {
        if (tmp[i] >= '0' && tmp[i] <= '9')
            n = emit_digit(buf, n, cap, tmp[i]-'0',
                           ox + (float)i * 4.0f * scale, oy, scale);
    }
    return n;
}

#define LABEL_SCALE 2.0f  /* font pixel size in screen pixels */

void renderer_draw_labels(const aob_model_t *model, unsigned int label_shader,
                          const float mvp[16], int win_w, int win_h)
{
    if (model->total_vertices == 0) return;

    /* Upper-bound: 4 digits × 15 lit pixels × 2 tris × 3 verts × 2 floats = 720 floats/vertex */
    int cap = model->total_vertices * 720;
    float *buf = (float *)malloc((size_t)cap * sizeof(float));
    if (!buf) return;
    int n = 0;

    for (int i = 0; i < model->total_vertices; i++) {
        const aob_vertex_t *v = &model->all_vertices[i];
        float sx, sy;
        if (!project_point(mvp, v->x, v->y, v->z, win_w, win_h, &sx, &sy))
            continue;
        /* Place label slightly above and to the right of the vertex dot */
        n = emit_label(buf, n, cap, i, sx + 4.0f, sy - 14.0f, LABEL_SCALE);
    }

    if (n == 0) { free(buf); return; }

    unsigned int vao, vbo;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n * sizeof(float)), buf, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2*sizeof(float), (void*)0);
    glBindVertexArray(0);
    free(buf);

    glUseProgram(label_shader);
    glUniform2f(glGetUniformLocation(label_shader, "uScreenSize"),
                (float)win_w, (float)win_h);
    glUniform4f(glGetUniformLocation(label_shader, "uColour"), 1.0f, 0.95f, 0.2f, 1.0f);

    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, n / 2);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);

    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
}

/* ── Maths ───────────────────────────────────────────────────────────────── */

void mat4_identity(float m[16])
{
    memset(m, 0, 64);
    m[0]=m[5]=m[10]=m[15]=1.0f;
}

void mat4_multiply(const float a[16], const float b[16], float out[16])
{
    float tmp[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            tmp[r + c*4] = 0.0f;
            for (int k = 0; k < 4; k++)
                tmp[r + c*4] += a[r + k*4] * b[k + c*4];
        }
    memcpy(out, tmp, 64);
}

void mat4_perspective(float fovy_deg, float aspect,
                      float znear, float zfar, float out[16])
{
    mat4_identity(out);
    float f = 1.0f / tanf(fovy_deg * (float)M_PI / 360.0f);
    out[0]  =  f / aspect;
    out[5]  =  f;
    out[10] = -(zfar + znear) / (zfar - znear);
    out[11] = -1.0f;
    out[14] = -(2.0f * zfar * znear) / (zfar - znear);
    out[15] =  0.0f;
}

static float v3dot(const float a[3], const float b[3])
{ return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }

static void v3cross(const float a[3], const float b[3], float o[3])
{
    o[0]=a[1]*b[2]-a[2]*b[1];
    o[1]=a[2]*b[0]-a[0]*b[2];
    o[2]=a[0]*b[1]-a[1]*b[0];
}

static void v3norm(float v[3])
{
    float l = sqrtf(v3dot(v,v));
    if (l > 1e-8f) { v[0]/=l; v[1]/=l; v[2]/=l; }
}

void mat4_lookat(const float eye[3], const float center[3],
                 const float up[3], float out[16])
{
    float f[3] = { center[0]-eye[0], center[1]-eye[1], center[2]-eye[2] };
    v3norm(f);
    float s[3]; v3cross(f, up, s); v3norm(s);
    float u[3]; v3cross(s, f, u);
    mat4_identity(out);
    out[0]=s[0]; out[4]=s[1]; out[8] =s[2];
    out[1]=u[0]; out[5]=u[1]; out[9] =u[2];
    out[2]=-f[0];out[6]=-f[1];out[10]=-f[2];
    out[12]=-v3dot(s,eye);
    out[13]=-v3dot(u,eye);
    out[14]= v3dot(f,eye);
}

/* ── Camera ──────────────────────────────────────────────────────────────── */

void camera_init(aob_camera_t *cam, const aob_model_t *model)
{
    /* Centre on bounding box */
    cam->pos[0] = (model->bbox_min[0] + model->bbox_max[0]) * 0.5f;
    cam->pos[1] = (model->bbox_min[1] + model->bbox_max[1]) * 0.5f;
    cam->pos[2] = (model->bbox_min[2] + model->bbox_max[2]) * 0.5f;

    float dx = model->bbox_max[0] - model->bbox_min[0];
    float dy = model->bbox_max[1] - model->bbox_min[1];
    float dz = model->bbox_max[2] - model->bbox_min[2];
    float size = sqrtf(dx*dx + dy*dy + dz*dz);
    cam->dist  = (size < 1e-3f) ? 200.0f : size * 1.5f;
    cam->yaw   = 0.0f;
    cam->pitch = -0.3f;
}

void camera_matrix(const aob_camera_t *cam, int w, int h, float out[16])
{
    /* Orbit camera: eye orbits around cam->pos at cam->dist */
    float cy = cosf(cam->yaw),   sy = sinf(cam->yaw);
    float cp = cosf(cam->pitch), sp = sinf(cam->pitch);

    float eye[3] = {
        cam->pos[0] + cam->dist * cy * cp,
        cam->pos[1] + cam->dist * sp,
        cam->pos[2] + cam->dist * sy * cp,
    };
    float up[3] = { 0, 1, 0 };

    float proj[16], view[16];
    float aspect = (h > 0) ? (float)w / (float)h : 1.0f;
    float far_plane = cam->dist * 10.0f;
    if (far_plane < 1000.0f) far_plane = 1000.0f;

    mat4_perspective(60.0f, aspect, 0.1f, far_plane, proj);
    mat4_lookat(eye, cam->pos, up, view);
    mat4_multiply(proj, view, out);
}
