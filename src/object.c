#include "object.h"
#include "memory.h"
#include "kamui2.h"
#include <GL/gl.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

static ObjectManager g_obj_mgr;

void object_system_init(void)
{
    objman_init(&g_obj_mgr);
    fprintf(stderr, "[obj] system initialized (max %d slots)\n", MAX_OBJECTS);
}

ObjectManager *objman_get_global(void)
{
    return &g_obj_mgr;
}

void objman_init(ObjectManager *mgr)
{
    memset(mgr, 0, sizeof(*mgr));
}

void objman_clear(ObjectManager *mgr)
{
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (obj->aob_model) {
            free(obj->aob_model);
            obj->aob_model = NULL;
        }
        if (obj->mesh_table) free(obj->mesh_table);
        if (obj->bone_table) free(obj->bone_table);
        mem_free(obj);
    }
    mgr->count = 0;
}

int objman_count(const ObjectManager *mgr)
{
    return mgr->count;
}

GameObject *objman_alloc(ObjectManager *mgr)
{
    if (mgr->count >= MAX_OBJECTS) {
        fprintf(stderr, "[obj] max objects reached (%d)\n", MAX_OBJECTS);
        return NULL;
    }
    GameObject *obj = (GameObject *)mem_alloc(sizeof(GameObject));
    if (!obj) {
        fprintf(stderr, "[obj] alloc failed\n");
        return NULL;
    }
    memset(obj, 0, sizeof(GameObject));
    obj->flags = OBJ_FLAG_ACTIVE | OBJ_FLAG_VISIBLE;
    obj->draw_type = OBJ_DRAW_OPAQUE;
    obj->scale = 1.0f;
    mgr->slots[mgr->count++] = obj;
    return obj;
}

void objman_free(ObjectManager *mgr, GameObject *obj)
{
    if (!obj) return;
    obj->flags &= ~OBJ_FLAG_ACTIVE;
    // Remove from slot array
    int found = 0;
    for (int i = 0; i < mgr->count; i++) {
        if (mgr->slots[i] == obj) {
            found = 1;
        }
        if (found && i + 1 < mgr->count) {
            mgr->slots[i] = mgr->slots[i + 1];
        }
    }
    if (found) mgr->count--;
    if (obj->mesh_table) free(obj->mesh_table);
    if (obj->bone_table) free(obj->bone_table);
    if (obj->aob_model) free(obj->aob_model);
    mem_free(obj);
}

GameObject *objman_get(const ObjectManager *mgr, int idx)
{
    if (idx < 0 || idx >= mgr->count) return NULL;
    return mgr->slots[idx];
}

GameObject *objman_create_from_aob(ObjectManager *mgr, const char *aob_path,
                                   float x, float y, float z, float scale)
{
    GameObject *obj = objman_alloc(mgr);
    if (!obj) return NULL;

    obj_set_pos(obj, x, y, z);
    obj->scale = scale;
    strncpy(obj->aob_path, aob_path, sizeof(obj->aob_path) - 1);
    strncpy(obj->name, aob_path, sizeof(obj->name) - 1);

    // Load the AOB model into a malloc'd struct
    AOBModel *model = (AOBModel *)malloc(sizeof(AOBModel));
    if (model && aob_load(aob_path, model)) {
        aob_bind_textures(model);
        obj->aob_model = model;
    } else {
        if (model) free(model);
        obj->aob_model = NULL;
    }

    return obj;
}

// Multiply 3x4 column-major matrices: out = a * b
static void mul_3x4(float out[12], const float a[12], const float b[12])
{
    out[0] = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1] = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2] = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[3] = a[0]*b[3] + a[1]*b[7] + a[2]*b[11] + a[3];
    out[4] = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5] = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6] = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[7] = a[4]*b[3] + a[5]*b[7] + a[6]*b[11] + a[7];
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    out[11] = a[8]*b[3] + a[9]*b[7] + a[10]*b[11] + a[11];
}

void objman_update_all(ObjectManager *mgr, float dt)
{
    (void)dt;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;

        AOBModel *model = obj->aob_model;
        if (!model || model->node_count == 0) continue;

        // Static objects skip per-frame hierarchy update
        if (obj->flags & OBJ_FLAG_STATIC) continue;

        // Apply a simple idle oscillation: swing first child of root around Y
        // Uses sin(time) so the swing oscillates rather than accumulating rotation.
        for (int ni = 0; ni < model->node_count; ni++) {
            AOBNode *n = &model->nodes[ni];
            if (n->parent < 0) continue; // skip root

            // Check if this node has a parent with children (i.e., is a limb)
            AOBNode *p = &model->nodes[n->parent];
            if (p->parent < 0 && p->child_count > 0 && n->has_matrix) {
                static float anim_time = 0;
                anim_time += dt;
                float angle = sinf(anim_time * 0.7f) * 0.25f;
                float c = cosf(angle), s_val = sinf(angle);
                float m[12];
                memcpy(m, n->local_matrix, sizeof(m));
                // Apply Y-axis rotation to upper-left 3x3 part (rotation)
                n->local_matrix[0] = m[0]*c + m[8]*(-s_val);
                n->local_matrix[1] = m[1]*c + m[9]*(-s_val);
                n->local_matrix[2] = m[2]*c + m[10]*(-s_val);
                n->local_matrix[8] = m[0]*s_val + m[8]*c;
                n->local_matrix[9] = m[1]*s_val + m[9]*c;
                n->local_matrix[10] = m[2]*s_val + m[10]*c;
                break; // only animate one limb for now
            }
        }

        // Recompute world transforms from bone hierarchy
        for (int ni = 0; ni < model->node_count; ni++) {
            AOBNode *n = &model->nodes[ni];
            if (n->parent < 0) {
                float root[12];
                float cx = cosf(obj->rot[2]), sx = sinf(obj->rot[2]);
                float cy = cosf(obj->rot[1]), sy = sinf(obj->rot[1]);
                float cz = cosf(obj->rot[0]), sz = sinf(obj->rot[0]);
                float s = obj->scale;
                root[0]  = (cz*cy + sz*sx*sy) * s;
                root[1]  = sz*cy * s;
                root[2]  = (-sy + cz*sx*cy) * s;
                root[3]  = obj->pos[0];
                root[4]  = (-sz*cx) * s;
                root[5]  = cz*cx * s;
                root[6]  = sz*sx * s;
                root[7]  = obj->pos[1];
                root[8]  = (cz*sy - sz*sx*cy) * s;
                root[9]  = sz*sy * s;
                root[10] = (cy*cx + cz*sx*sy) * s;
                root[11] = obj->pos[2];
                mul_3x4(n->world_matrix, root, n->local_matrix);
            } else {
                AOBNode *parent = &model->nodes[n->parent];
                mul_3x4(n->world_matrix, parent->world_matrix, n->local_matrix);
            }
        }
    }
}

static void obj_render_opaque_skinned(GameObject *obj)
{
    AOBModel *model = obj->aob_model;
    if (!model || model->vertex_count == 0) return;
    if (model->node_count == 0) { aob_render(model); return; }

    for (int si = 0; si < model->surface_count; si++) {
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = model->surf_vram[si];

        if (idx_count < 3 && si == model->surface_count - 1) {
            idx_start = 0;
            idx_count = model->index_count;
        }
        if (idx_count < 3) continue;

        const float *m;
        float identity[12] = {
            1,0,0,0, 0,1,0,0, 0,0,1,0
        };
        int ni = model->surf_bone[si];
        if (ni >= 0 && ni < model->node_count)
            m = model->nodes[ni].world_matrix;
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
            float tx = m[0]*x + m[4]*y + m[8]*z  + m[3];
            float ty = m[1]*x + m[5]*y + m[9]*z  + m[7];
            float tz = m[2]*x + m[6]*y + m[10]*z + m[11];
            float u = 0, v = 0;
            if (vi < model->uv_count) { u = model->uvs[vi].u; v = model->uvs[vi].v; }
            kmySubmitVertex(tx, ty, tz, u, v, 255, 255, 255, 255);
            submitted++;
        }

        if (submitted >= 3) {
            uint32_t sd[8];
            memset(sd, 0, sizeof(sd));
            sd[2] = 0x00200000; sd[6] = 0x00000000; sd[7] = vram;
            kmChangeStripTextureSurface(NULL, 0, sd);
            kmContinuePass(NULL);
        }
    }
}

void obj_render(GameObject *obj)
{
    if (!(obj->flags & OBJ_FLAG_VISIBLE)) return;
    if (!(obj->flags & OBJ_FLAG_ACTIVE)) return;

    AOBModel *model = obj->aob_model;
    int has_bones = (model && model->node_count > 0);

    if (has_bones) {
        // Skinned: no root transform push, each surface sets its own bone matrix
        switch (obj->draw_type) {
        case OBJ_DRAW_OPAQUE:
        case OBJ_DRAW_PUNCHTHROUGH:
            obj_render_opaque_skinned(obj);
            break;
        case OBJ_DRAW_TRANSPARENT:
        case OBJ_DRAW_ADDITIVE:
            break; // TODO: skinned transparent
        default:
            break;
        }
        return;
    }

    // Build local-to-world matrix: translate * rotateZ * rotateY * rotateX * scale
    float mat[16] = {0};
    float cx = cosf(obj->rot[2]), sx = sinf(obj->rot[2]);
    float cy = cosf(obj->rot[1]), sy = sinf(obj->rot[1]);
    float cz = cosf(obj->rot[0]), sz = sinf(obj->rot[0]);
    float s = obj->scale;

    mat[0]  = (cz*cy + sz*sx*sy) * s;
    mat[1]  = sz*cy * s;
    mat[2]  = (-sy + cz*sx*cy) * s;
    mat[4]  = (-sz*cx) * s;
    mat[5]  = cz*cx * s;
    mat[6]  = sz*sx * s;
    mat[8]  = (cz*sy - sz*sx*cy) * s;
    mat[9]  = sz*sy * s;
    mat[10] = (cy*cx + cz*sx*sy) * s;
    mat[12] = obj->pos[0];
    mat[13] = obj->pos[1];
    mat[14] = obj->pos[2];
    mat[15] = 1.0f;

    switch (obj->draw_type) {
    case OBJ_DRAW_OPAQUE:
    case OBJ_DRAW_PUNCHTHROUGH:
        if (obj->aob_model)
            aob_render_with_matrix(obj->aob_model, mat);
        break;
    case OBJ_DRAW_TRANSPARENT:
    case OBJ_DRAW_ADDITIVE:
        break;
    default:
        break;
    }
}

void objman_render_all(const ObjectManager *mgr)
{
    // First pass: opaque
    kmySetRenderContext(HH_CTX_OPAQUE0);
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->draw_type == OBJ_DRAW_OPAQUE || obj->draw_type == OBJ_DRAW_PUNCHTHROUGH)
            obj_render(obj);
    }
    // Second pass: transparent (back-to-front)
    kmySetRenderContext(HH_CTX_TRANS0);
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->draw_type == OBJ_DRAW_TRANSPARENT || obj->draw_type == OBJ_DRAW_ADDITIVE)
            obj_render(obj);
    }
}

void obj_set_pos(GameObject *obj, float x, float y, float z)
{
    obj->pos[0] = x;
    obj->pos[1] = y;
    obj->pos[2] = z;
}

void obj_set_rot(GameObject *obj, float rx, float ry, float rz)
{
    obj->rot[0] = rx;
    obj->rot[1] = ry;
    obj->rot[2] = rz;
}

void obj_look_at(GameObject *obj, float tx, float ty, float tz)
{
    float dx = tx - obj->pos[0];
    float dy = ty - obj->pos[1];
    float dz = tz - obj->pos[2];
    float dist = sqrtf(dx*dx + dz*dz);
    obj->rot[1] = -atan2f(dx, dz);
    obj->rot[0] = atan2f(dy, dist);
}
