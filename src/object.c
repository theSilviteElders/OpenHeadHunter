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

void objman_update_all(ObjectManager *mgr, float dt)
{
    (void)dt;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        // Future: update animation, physics, AI, etc.
    }
}

static void obj_render_opaque(GameObject *obj)
{
    if (obj->aob_model) {
        aob_render(obj->aob_model);
    }
}

static void obj_render_transparent(GameObject *obj)
{
    (void)obj;
    // TODO: render with transparency sorting
}

void obj_render(GameObject *obj)
{
    if (!(obj->flags & OBJ_FLAG_VISIBLE)) return;
    if (!(obj->flags & OBJ_FLAG_ACTIVE)) return;

    // Push object transform as GL modelview
    float identity[16];
    memset(identity, 0, sizeof(identity));
    identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;

    // Build transform: translate * rotateZ * rotateY * rotateX * scale
    float mat[16] = {0};
    float cx = cosf(obj->rot[2]), sx = sinf(obj->rot[2]);
    float cy = cosf(obj->rot[1]), sy = sinf(obj->rot[1]);
    float cz = cosf(obj->rot[0]), sz = sinf(obj->rot[0]);
    float s = obj->scale;

    // Combined rotation matrix (ZYX order)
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

    glPushMatrix();
    glMultMatrixf(mat);

    switch (obj->draw_type) {
    case OBJ_DRAW_OPAQUE:
    case OBJ_DRAW_PUNCHTHROUGH:
        obj_render_opaque(obj);
        break;
    case OBJ_DRAW_TRANSPARENT:
    case OBJ_DRAW_ADDITIVE:
        obj_render_transparent(obj);
        break;
    default:
        break;
    }

    glPopMatrix();
}

void objman_render_all(const ObjectManager *mgr)
{
    // First pass: opaque
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->draw_type == OBJ_DRAW_OPAQUE || obj->draw_type == OBJ_DRAW_PUNCHTHROUGH) {
            kmySetRenderContext(HH_CTX_OPAQUE0);
            obj_render(obj);
        }
    }
    // Second pass: transparent (back-to-front)
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->draw_type == OBJ_DRAW_TRANSPARENT || obj->draw_type == OBJ_DRAW_ADDITIVE) {
            kmySetRenderContext(HH_CTX_TRANS0);
            obj_render(obj);
        }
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
