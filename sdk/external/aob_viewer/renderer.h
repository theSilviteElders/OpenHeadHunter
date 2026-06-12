#pragma once
/*
 * renderer.h — OpenGL mesh renderer for AOB models
 *
 * One aob_mesh_t per surface (one VAO/VBO/EBO).
 * aob_scene_t owns all meshes for a loaded model.
 */

#include "aob_parser.h"

/* ── GL mesh ─────────────────────────────────────────────────────────────── */
typedef struct {
    unsigned int vao, vbo, ebo;
    int          n_indices;
    char         texture_name[AOB_NAME_LEN];
    unsigned int texture_id;   /* 0 = use fallback colour */
    float        colour[4];    /* RGBA from ALPA / default white */
} aob_gl_mesh_t;

/* ── Scene ───────────────────────────────────────────────────────────────── */
#define MAX_GL_MESHES 512

typedef struct {
    aob_gl_mesh_t meshes[MAX_GL_MESHES];
    int           n_meshes;

    /* Fallback (all-surfaces) mesh when per-surface data missing */
    unsigned int  fallback_vao, fallback_vbo, fallback_ebo;
    int           fallback_n_indices;
    int           has_fallback;
} aob_scene_t;

/* ── Camera ──────────────────────────────────────────────────────────────── */
typedef struct {
    float pos[3];
    float yaw;    /* radians, around Y */
    float pitch;  /* radians */
    float dist;   /* orbit distance */
} aob_camera_t;

/* ── Public API ──────────────────────────────────────────────────────────── */

/* Upload model geometry to GPU. Returns 1 on success. */
int  renderer_upload(aob_scene_t *scene, const aob_model_t *model);

/* Free all GL resources */
void renderer_free(aob_scene_t *scene);

/* Draw all meshes with given shader program and MVP matrix */
void renderer_draw(const aob_scene_t *scene, unsigned int shader,
                   const float mvp[16]);

/* Camera helpers */
void camera_init   (aob_camera_t *cam, const aob_model_t *model);
void camera_matrix (const aob_camera_t *cam, int w, int h, float out[16]);

/* Maths helpers (column-major, OpenGL convention) */
void mat4_identity (float m[16]);
void mat4_multiply (const float a[16], const float b[16], float out[16]);
void mat4_perspective(float fovy_deg, float aspect, float znear, float zfar,
                      float out[16]);
void mat4_lookat   (const float eye[3], const float center[3],
                    const float up[3],  float out[16]);
void mat4_translate(float m[16], float tx, float ty, float tz);
void mat4_rotate_y (float m[16], float rad);
void mat4_rotate_x (float m[16], float rad);
