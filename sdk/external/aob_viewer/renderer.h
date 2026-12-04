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

/* ── Per-surface draw range (for multi-texture fallback) ─────────────────── */
typedef struct {
    int          draw_idx_start;
    int          draw_idx_count;
    unsigned int texture_id;   /* 0 = untextured */
    int          has_alpha;    /* 1 = ARGB1555/ARGB4444 — render with GL_BLEND */
    int          visible;      /* mirrors the owning surface's aob_surface_t.visible;
                                 * kept in sync via renderer_sync_visibility() so a
                                 * toggle doesn't need a full re-upload */
    int          additive;     /* from ADDI — DST blend factor One instead of
                                * Inverse Src Alpha, and forces the alpha pass
                                * even for an opaque texture. See aob_surface_t. */
    int          filter_bilinear; /* from FILT/BILI — point sampling is the default */
} aob_surf_range_t;

/* ── Scene ───────────────────────────────────────────────────────────────── */
#define MAX_GL_MESHES 512
#define MAX_SURF_RANGES 512

typedef struct {
    aob_gl_mesh_t meshes[MAX_GL_MESHES];
    int           n_meshes;

    /* Fallback (all-surfaces) mesh when per-surface data missing */
    unsigned int  fallback_vao, fallback_vbo, fallback_ebo;
    int           fallback_n_indices;
    int           fallback_n_vertices;
    int           has_fallback;

    /* Per-surface texture ranges within the fallback VAO (draw_indices slice + texture).
     * Populated when draw_verts are available (n_draw_verts > 0). */
    aob_surf_range_t surf_ranges[MAX_SURF_RANGES];
    int              n_surf_ranges;

    /* Bone joint positions (from 3DTM tags paired with CHLD slots) */
    unsigned int  bone_vao, bone_vbo;
    int           bone_count;

    /* Original POIN vertex positions for GL_POINTS overlay (always POIN order) */
    unsigned int  points_vao, points_vbo;
    int           points_count;

    /* Fallback texture: only used when n_surf_ranges == 0 */
    unsigned int  fallback_texture_id;  /* 0 = no texture */

    /* Proximity edges VBO (mode 5 wireframe) */
    unsigned int  prox_vao, prox_vbo;
    int           prox_n_verts;   /* 2 × n_prox_edges */

    /* Proximity triangles VBO (mode 5 solid) */
    unsigned int  prox_tri_vao, prox_tri_vbo;
    int           prox_tri_n_verts;  /* 3 × n_prox_tris */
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

/* Re-sync surf_ranges[].visible from model's current per-surface visible
 * flags, in the same object/surface traversal order used by renderer_upload
 * (so ranges line up index-for-index) -- cheap, no GL calls, no re-upload. */
void renderer_sync_visibility(aob_scene_t *scene, const aob_model_t *model);

/* Re-upload just the fallback VBO's vertex positions (xyz) from model's
 * CURRENT draw_verts[] -- same vertex count/order as when renderer_upload()
 * built it, so this is a plain glBufferSubData, no VAO/EBO changes. Used
 * once per frame while an animation is playing (see aob_apply_animation_frame
 * in aob_anim.c, which mutates draw_verts[] in place). No-op if there's no
 * fallback mesh. */
void renderer_update_fallback_vertices(aob_scene_t *scene, const aob_model_t *model);

/* Free all GL resources */
void renderer_free(aob_scene_t *scene);

/* Draw all meshes with given shader program and MVP matrix */
void renderer_draw(const aob_scene_t *scene, unsigned int shader,
                   const float mvp[16]);

/* Draw bone joints as yellow points (depth-ignored overlay).
 * Uses a flat-colour shader (FRAG_FLAT_SRC). */
void renderer_draw_bones(const aob_scene_t *scene, unsigned int flat_shader,
                         const float mvp[16]);

/* Draw all vertices (POIN data) as green points — Mode 1 debug view.
 * Uses the flat-colour shader. */
void renderer_draw_points(const aob_scene_t *scene, unsigned int flat_shader,
                          const float mvp[16]);

/* Draw POIN vertices as a line strip 0→1→2→…→N (test connectivity).
 * Uses the flat-colour shader. */
void renderer_draw_test_strip(const aob_scene_t *scene, unsigned int flat_shader,
                              const float mvp[16]);

/* Draw POIN vertices as GL_LINE_LOOP per ring_size consecutive vertices.
 * Each group of ring_size vertices becomes a closed polygon loop.
 * Remaining vertices (count % ring_size) are drawn as GL_LINE_STRIP. */
void renderer_draw_ring_loops(const aob_scene_t *scene, unsigned int flat_shader,
                              const float mvp[16], int ring_size);

/* Draw per-vertex index labels in screen space (toggle with L key).
 * Uses a 2D screen-space shader (VERT_LABEL_SRC + FRAG_FLAT_SRC). */
void renderer_draw_labels(const aob_model_t *model, unsigned int label_shader,
                          const float mvp[16], int win_w, int win_h);

/* Draw mode 5 brute-force: solid kNN triangles (main_shader) + edge overlay (flat_shader). */
void renderer_draw_proximity(const aob_scene_t *scene, unsigned int main_shader,
                             unsigned int flat_shader, const float mvp[16]);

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

/* ── Lichtquelle von aussen setzen (asset_debug, Taste L) ────────────────── *
 * set_default_lights() in renderer.c fuettert die vier ROM-geformten
 * Lichtzeilen des Fragmentshaders (xyz = Richtung * lgts[1], w =
 * Intensitaet * lgts[2]) plus uLightFloor. Die eingebauten Werte sind
 * Platzhalter (ein einzelnes .AOB kennt keine Zelle, aus der die echten
 * Werte kaemen) -- diese Funktion ersetzt genau diese Platzhalter, ohne den
 * Shader oder die Zeichenpfade anzufassen. `lights` sind 4 Zeilen zu 4
 * Floats. Aufruf mit NULL stellt die Vorgabe wieder her. */
void renderer_set_lights(const float lights[16], float light_floor);
