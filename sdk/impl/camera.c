#include "camera.h"
#include "kamui2.h"
#include "sh4math.h"
#include "../../src/object.h"
#include <GL/gl.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
/* Die Matrizen des letzten camera_apply() -- siehe camera.h. */
static float g_world_proj[16];
static float g_world_view[16];
static int   g_world_valid = 0;


static Camera *g_active_cam = NULL;
static float g_time = 0;

/* Optional per-frame driver for CAMERA_CINEMATIC — see camera.h. */
static CameraPathHook g_path_hook = NULL;

void camera_set_path_hook(CameraPathHook hook) { g_path_hook = hook; }

void camera_init(Camera *cam)
{
    memset(cam, 0, sizeof(Camera));
    cam->pos[2]    = 10.0f;
    cam->target[1] = 0.0f;
    cam->up[1]     = 1.0f;
    cam->right[0]  = 1.0f;
    cam->fov_y     = 60.0f * 3.14159f / 180.0f;
    cam->aspect    = 640.0f / 480.0f;
    cam->near_clip = 1.0f;
    cam->far_clip  = 1000.0f;
    cam->distance  = 10.0f;
    cam->vp_x      = 0;
    cam->vp_y      = 0;
    cam->vp_w      = 640;
    cam->vp_h      = 480;
    cam->type      = CAMERA_FREE;
    cam->flags     = CAMERA_FLAG_DIRTY;
    cam->lerp_speed = 5.0f;
    cam->target_fov = cam->fov_y;
    mat4_perspective(cam->proj, cam->fov_y, cam->aspect, cam->near_clip, cam->far_clip);
    camera_look_at(cam, cam->pos, cam->target, cam->up);
}

static void cam_apply_slot0_fov(void);   /* see the camera-slot section below */

void camera_set_active(Camera *cam)
{
    g_active_cam = cam;
    if (cam) {
        cam->flags |= CAMERA_FLAG_ACTIVE;
        /* A level's init script sets the camera FOV before any camera is
           active, so replay whatever it asked for onto this one. */
        cam_apply_slot0_fov();
    }
    else fprintf(stderr, "[camera] set_active(NULL) — no active camera\n");
}

Camera *camera_get_active(void)
{
    return g_active_cam;
}

int camera_set_type(Camera *cam, int type)
{
    if (type < 0 || type >= CAMERA_TYPE_COUNT) return -1;
    cam->type = type;
    cam->flags |= CAMERA_FLAG_DIRTY;
    return 0;
}

/* (2001) The camera matrix in a savestate (S22_GS shop, cam+0x98 = -0.0451)
 * has the up row up0 * cos r - right0 * sin r, with right0 = (cos yaw, 0,
 * -sin yaw) and up0 = (sin p sin y, cos p, sin p cos y), the view direction
 * being (cos p sin y, -sin p, cos p cos y).  By the angles, not by the
 * direction: E2_HQ_1's camera 122 looks straight down with a roll of 165. */
void camera_set_roll(Camera *cam, float pitch, float yaw, float roll)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_CAM_ROLL"); on = !(e && e[0] == '0'); }
    cam->up[0] = 0.0f; cam->up[1] = 1.0f; cam->up[2] = 0.0f;
    if (!on) return;
    cam->roll = roll;
    if (roll == 0.0f && fabsf(cosf(pitch)) > 1e-3f) return;
    float sp = sinf(pitch), cp = cosf(pitch), sy = sinf(yaw), cy = cosf(yaw), c = cosf(roll), s = sinf(roll);
    cam->up[0] = sp * sy * c - cy * s;
    cam->up[1] = cp * c;
    cam->up[2] = sp * cy * c + sy * s;
}

void camera_look_at(Camera *cam, const float pos[3], const float target[3], const float up[3])
{
    memcpy(cam->pos,    pos,    3 * sizeof(float));
    memcpy(cam->target, target, 3 * sizeof(float));
    memcpy(cam->up,     up,     3 * sizeof(float));
    mat4_look_at(cam->view, pos, target, up);
    // Extract right vector from view matrix (column 0)
    cam->right[0] = cam->view[0];
    cam->right[1] = cam->view[4];
    cam->right[2] = cam->view[8];
    cam->flags &= ~CAMERA_FLAG_DIRTY;
}

void camera_set_perspective(Camera *cam, float fov_y, float aspect, float near_clip, float far_clip)
{
    cam->fov_y     = fov_y;
    cam->aspect    = aspect;
    cam->near_clip = near_clip;
    cam->far_clip  = far_clip;
    cam->target_fov = fov_y;
    mat4_perspective(cam->proj, fov_y, aspect, near_clip, far_clip);

    /* A FOV the game's own script asked for outranks this port's placeholder
       defaults. Without this, level_frame_camera() -- which runs three lines
       after camera_set_active() in level_scene_init() and hardcodes 60 deg to
       go with its auto-computed far plane -- silently undid the script's 80
       deg on every single level load. Handled here rather than in
       game_main.c so the fix doesn't sit in a file carrying unrelated
       uncommitted work.

       Known limitation, stated rather than hidden: the active slot is sticky,
       so once any level script has set a FOV it also applies to the browser
       scene, overriding headhunter.cfg's fov_degrees there. The browser is a
       dev asset viewer, so this is the cheaper side of the trade. */
    if (cam == g_active_cam) cam_apply_slot0_fov();
}

void camera_update(Camera *cam, float dt)
{
    g_time += dt;

    // Smooth FOV transitions — frame-rate independent: converges at same wall-clock speed
    // regardless of fps (rate≈6.32 ≡ 10% per frame at 60 fps)
    if (cam->fov_y != cam->target_fov) {
        float diff = cam->target_fov - cam->fov_y;
        float alpha = 1.0f - expf(-6.32f * dt);
        cam->fov_y += diff * alpha;
        if (fabsf(diff) < 0.001f) cam->fov_y = cam->target_fov;
        mat4_perspective(cam->proj, cam->fov_y, cam->aspect, cam->near_clip, cam->far_clip);
    }

    switch (cam->type) {
    case CAMERA_FIXED:
        // Fixed camera — no movement, just ensure view matrix is current
        mat4_look_at(cam->view, cam->pos, cam->target, cam->up);
        break;

    case CAMERA_FOLLOW: {
        // Third-person follow: position based on yaw/pitch/distance from target
        float sp = sinf(cam->pitch);
        float cp = cosf(cam->pitch);
        float sy = sinf(cam->yaw);
        float cy = cosf(cam->yaw);
        cam->pos[0] = cam->target[0] + cam->distance * cp * sy;
        cam->pos[1] = cam->target[1] + cam->distance * sp;
        cam->pos[2] = cam->target[2] + cam->distance * cp * cy;
        mat4_look_at(cam->view, cam->pos, cam->target, cam->up);
        break;
    }

    case CAMERA_FIRST_PERSON: {
        // Eye at target position, look in yaw/pitch direction
        float dir[3];
        dir[0] = cosf(cam->pitch) * sinf(cam->yaw);
        dir[1] = sinf(cam->pitch);
        dir[2] = cosf(cam->pitch) * cosf(cam->yaw);
        float look_at[3];
        look_at[0] = cam->pos[0] + dir[0];
        look_at[1] = cam->pos[1] + dir[1];
        look_at[2] = cam->pos[2] + dir[2];
        mat4_look_at(cam->view, cam->pos, look_at, cam->up);
        break;
    }

    case CAMERA_CINEMATIC: {
        // A scripted camera path (src/cani_loader.c) takes over when one is
        // playing; the orbit below is only the fallback for when none is.
        if (g_path_hook && g_path_hook(cam, dt))
            break;

        // Simple orbit around target at varying height
        float radius = cam->distance * (1.0f + 0.3f * sinf(g_time * 0.3f));
        float height = 5.0f + 3.0f * sinf(g_time * 0.5f);
        float angle  = g_time * 0.4f;
        cam->pos[0] = cam->target[0] + radius * sinf(angle);
        cam->pos[1] = cam->target[1] + height;
        cam->pos[2] = cam->target[2] + radius * cosf(angle);
        mat4_look_at(cam->view, cam->pos, cam->target, cam->up);
        break;
    }

    case CAMERA_HELICOPTER: {
        // Top-down helicopter view
        cam->pos[0] = cam->target[0];
        cam->pos[1] = cam->target[1] + cam->distance;
        cam->pos[2] = cam->target[2];
        float heli_up[3] = {0, 0, -1};
        mat4_look_at(cam->view, cam->pos, cam->target, heli_up);
        /* Recompute near/far each frame so they always bracket the current
           zoom level — avoids geometry clipping when panning or zooming. */
        float near = cam->distance * 0.001f;
        if (near < 0.05f) near = 0.05f;
        float far  = cam->distance * 20.0f;
        if (far < 500.0f) far = 500.0f;
        mat4_perspective(cam->proj, cam->fov_y, cam->aspect, near, far);
        break;
    }

    case CAMERA_FREE:
    default:
        mat4_look_at(cam->view, cam->pos, cam->target, cam->up);
        break;
    }

    // Extract right vector from updated view
    cam->right[0] = cam->view[0];
    cam->right[1] = cam->view[4];
    cam->right[2] = cam->view[8];

    // Camera-shake envelope (api_506/start_camera_shake): real DC algorithm
    // is a 3-phase attack/sustain/release magnitude ramp (FUN_8c038b10,
    // not byte-exact decoded -- heavy FPU-paired-single noise); this is a
    // close equivalent, not a byte-exact port. shake_speed is a chosen
    // constant since the DC call doesn't pass a frequency argument.
    if (cam->shake_active) {
        int f = cam->shake_elapsed_frames++;
        float env;
        if (f < cam->shake_ramp_up_frames) {
            env = cam->shake_ramp_up_frames > 0
                ? (float)f / (float)cam->shake_ramp_up_frames : 1.0f;
        } else if (f < cam->shake_sustain_frames) {
            env = 1.0f;
        } else if (f < cam->shake_ramp_down_frames) {
            int span = cam->shake_ramp_down_frames - cam->shake_sustain_frames;
            env = span > 0
                ? 1.0f - (float)(f - cam->shake_sustain_frames) / (float)span : 0.0f;
        } else {
            env = 0.0f;
            cam->shake_active = 0;
        }
        cam->shake_intensity = cam->shake_magnitude * env;
        cam->shake_speed = 25.0f;
    }

    // Camera shake
    if (cam->shake_intensity > 0.001f) {
        float sx = sinf(g_time * cam->shake_speed) * cam->shake_intensity;
        float sy = cosf(g_time * cam->shake_speed * 1.3f) * cam->shake_intensity;
        cam->view[12] += sx;
        cam->view[13] += sy;
    }
}

void camera_apply(Camera *cam)
{
    /* (1169) HH_CAM_FOV=<deg>: force the vertical field of view -- a probe
     * for same-camera comparisons with the original (focal 500 at 480 lines
     * = 51.28 deg); the script's camera slot otherwise overrides the cfg. */
    {
        static float fov = -2.0f;
        if (fov == -2.0f) { const char *e = getenv("HH_CAM_FOV"); fov = e ? (float)atof(e) : -1.0f; }
        if (fov > 0.0f) {
            float r = fov * 3.14159265f / 180.0f;
            int win_w0, win_h0; kmyGetDisplayRegionSize(&win_w0, &win_h0);
            float asp = (win_w0 > 0 && win_h0 > 0) ? (float)win_w0 / (float)win_h0 : cam->aspect;
            cam->fov_y = cam->target_fov = r;
            mat4_perspective(cam->proj, r, asp, cam->near_clip, cam->far_clip);
            cam->aspect = asp;
        }
    }
    // Sync viewport and aspect ratio to the actual window size each frame
    int win_w, win_h;
    kmyGetDisplayRegionSize(&win_w, &win_h);
    if (win_w > 0 && win_h > 0) {
        cam->vp_w = win_w;
        cam->vp_h = win_h;
        float new_aspect = (float)win_w / (float)win_h;
        if (fabsf(new_aspect - cam->aspect) > 0.0005f) {
            cam->aspect = new_aspect;
            /* A script-set FOV is a *horizontal* angle (see
               camera_slot_set_fov_deg), so the vertical one has to be
               re-derived when the window is resized. No-op if no script has
               set one. */
            if (cam == g_active_cam) cam_apply_slot0_fov();
            mat4_perspective(cam->proj, cam->fov_y, cam->aspect, cam->near_clip, cam->far_clip);
        }
    }

    // Set viewport from camera
    glViewport(cam->vp_x, cam->vp_y, cam->vp_w, cam->vp_h);

    // Set projection matrix for OPAQUE0 context
    kmySetContextProjection(HH_CTX_OPAQUE0, cam->proj);
    kmySetContextProjection(HH_CTX_OPAQUE1, cam->proj);
    kmySetContextProjection(HH_CTX_OPAQUE2, cam->proj);
    kmySetContextProjection(HH_CTX_TRANS0, cam->proj);
    kmySetContextProjection(HH_CTX_TRANS1, cam->proj);
    kmySetContextProjection(HH_CTX_TRANS2, cam->proj);
    kmySetContextProjection(HH_CTX_PUNCHTHROUGH, cam->proj);
    kmySetContextProjection(HH_CTX_SHADOW, cam->proj);

    // Set modelview matrix for OPAQUE0 rendering (will be used in kmRender)
    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(cam->view);

    /* Die Weltmatrizen dieses Bildes festhalten -- siehe camera.h. Ein
     * Modul, das nach dem 3D-Durchlauf noch etwas in die Welt zeichnen
     * will, soll sie BEKOMMEN und nicht im GL-Zustand vorfinden muessen. */
    memcpy(g_world_proj, cam->proj, sizeof(g_world_proj));
    memcpy(g_world_view, cam->view, sizeof(g_world_view));
    g_world_valid = 1;
}

int camera_get_world_matrices(float proj[16], float view[16])
{
    if (!g_world_valid) return 0;
    if (proj) memcpy(proj, g_world_proj, sizeof(g_world_proj));
    if (view) memcpy(view, g_world_view, sizeof(g_world_view));
    return 1;
}

void camera_invalidate_world_matrices(void) { g_world_valid = 0; }

/* ── Sichtkegel (Frustum) ────────────────────────────────────────────
 *
 * `objman_render_all()` transformiert je Bild JEDES Objekt in Software --
 * bei BEACHAREA 3567 Stueck, zweimal durchlaufen (opak und transparent),
 * ohne jede Sichtbarkeitspruefung. Die Bounding-Sphere liegt laengst in
 * `obj->bounds[0..3]` (Mittelpunkt + Radius), sie wurde nur nie benutzt.
 *
 * Die sechs Ebenen kommen aus der kombinierten Matrix `proj * view`
 * (Gribb/Hartmann): Zeile 4 plus/minus Zeile i gibt die Ebene, danach auf
 * Einheitslaenge des Normalenvektors bringen, damit der Abstand in
 * Welteinheiten herauskommt und mit dem Radius vergleichbar ist.
 *
 * Bewusst KONSERVATIV: die Kugel gilt als sichtbar, sobald sie irgendeine
 * Ebene schneidet. Ein zu grosszuegiger Test kostet nur Zeit; ein zu
 * strenger laesst Geometrie verschwinden -- und genau das wuerde der
 * Bildvergleich (todo.md 556) melden. */
static float g_frustum[6][4];
static int   g_frustum_valid;

void camera_frustum_update(void)
{
    float proj[16], view[16], m[16];
    int i, r, c;
    g_frustum_valid = 0;
    if (!camera_get_world_matrices(proj, view)) return;

    /* m = proj * view, beide spaltenweise wie in OpenGL. */
    for (c = 0; c < 4; c++)
        for (r = 0; r < 4; r++) {
            float sum = 0.0f;
            for (i = 0; i < 4; i++) sum += proj[i * 4 + r] * view[c * 4 + i];
            m[c * 4 + r] = sum;
        }

#define M(row, col) m[(col) * 4 + (row)]
    for (i = 0; i < 6; i++) {
        int row = i / 2;
        float sgn = (i & 1) ? -1.0f : 1.0f;
        float a = M(3, 0) + sgn * M(row, 0);
        float b = M(3, 1) + sgn * M(row, 1);
        float d = M(3, 2) + sgn * M(row, 2);
        float e = M(3, 3) + sgn * M(row, 3);
        float len = sqrtf(a * a + b * b + d * d);
        if (len < 1e-12f) return;          /* entartete Matrix: nicht kullen */
        g_frustum[i][0] = a / len; g_frustum[i][1] = b / len;
        g_frustum[i][2] = d / len; g_frustum[i][3] = e / len;
    }
#undef M
    g_frustum_valid = 1;
}

int camera_frustum_planes(float out[6][4])      /* (2008) left, right, bottom, top, near, far */
{
    if (!g_frustum_valid) return 0;
    memcpy(out, g_frustum, sizeof(g_frustum));
    return 1;
}

int camera_frustum_ready(void) { return g_frustum_valid; }

int camera_sphere_visible(const float centre[3], float radius)
{
    int i;
    /* `HH_NO_CULL=1` schaltet die Sichtbarkeitspruefung ab. Zwei Zwecke:
     * der Bildvergleich braucht ein Referenzbild OHNE Kullung, und wer je
     * ein fehlendes Objekt sieht, kann in einem Lauf pruefen, ob es an
     * dieser Pruefung liegt. */
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_NO_CULL"); off = (e && *e != '0') ? 1 : 0; }
    if (off) return 1;
    if (!g_frustum_valid) return 1;        /* ohne Ebenen nichts wegwerfen */
    if (radius <= 0.0f) return 1;          /* kein brauchbarer Radius */
    for (i = 0; i < 6; i++) {
        float d = g_frustum[i][0] * centre[0] + g_frustum[i][1] * centre[1]
                + g_frustum[i][2] * centre[2] + g_frustum[i][3];
        if (d < -radius) return 0;
    }
    return 1;
}



void camera_orbit(Camera *cam, float dyaw, float dpitch)
{
    if (cam->type == CAMERA_FOLLOW || cam->type == CAMERA_FIRST_PERSON) {
        cam->yaw   += dyaw;
        cam->pitch += dpitch;
        // Clamp pitch to avoid gimbal lock
        if (cam->pitch >  1.5f) cam->pitch =  1.5f;
        if (cam->pitch < -1.5f) cam->pitch = -1.5f;
        cam->flags |= CAMERA_FLAG_DIRTY;
    }
}

void camera_dolly(Camera *cam, float delta)
{
    cam->distance += delta;
    if (cam->distance < 1.0f)   cam->distance = 1.0f;
    if (cam->distance > 5000.0f) cam->distance = 5000.0f;
    cam->flags |= CAMERA_FLAG_DIRTY;
}

void camera_pan(Camera *cam, float dx, float dz)
{
    cam->target[0] += dx;
    cam->target[2] += dz;
    cam->flags |= CAMERA_FLAG_DIRTY;
}

/* --- Camera slots (see camera.h for the DC-side ground truth) ------------- */

typedef struct {
    float target[3];
    float rot[3];     /* radians, as the DC stores it after its own deg->rad scale */
    float fov_x_deg;  /* stored as the script passed it — see camera_slot_set_fov_deg */
    /* Das Anhaengsel: DC `inst+0xac` und das Versatztripel `inst+0x118..0x120`.
     * `attach` haelt das Objekt-Handle + 1, damit 0 "nichts" bleibt -- dieselbe
     * Handhabe wie ueberall sonst im Port, wo ein Index-plus-1 als Griff
     * dient. */
    int   attach;
    float attach_off[3];
    uint8_t has_target, has_rot, has_fov;
    uint8_t warned_missing;   /* rate-limits camera_slot_set_active's warning */
    /* `DAT_8c2051d0[slot] != 0` im DC: der Slot EXISTIERT. Modus und Flaggen
     * sind `FUN_8c0326fc`s Argument und sein `inst+0xa8`. */
    uint8_t created;
    int      mode;
    unsigned flags;
} CameraSlot;

static CameraSlot g_cam_slots[CAMERA_SLOT_COUNT];

/* Which slot currently drives the live camera -- the DC's _DAT_8c2055d0.
 *
 * This used to be hardcoded to 0, and camera.h still described that as a
 * known limitation. It is no longer one: API[143] sets this, API[144] sets it
 * with blend parameters and API[142] reads it back, all three having been
 * mislabeled "scene flag" accessors until 2026-07-29 (see asb_api.c's api_143
 * for the chain that identified them). 518 corpus call sites select a camera
 * this way. */
static int g_cam_active_slot = 0;

/* (2019) the level camera and its vertical angle for a 4:3 picture */
static Camera *g_base_cam;
static float   g_base_fov;
void camera_set_base_fov(Camera *cam, float fov_y) { g_base_cam = cam; g_base_fov = fov_y; }


#define CAM_SLOT_OK(i) ((i) >= 0 && (i) < CAMERA_SLOT_COUNT)

/* Horizontal full FOV (degrees) -> vertical full FOV (radians) at `aspect`. */
static float cam_fov_x_deg_to_fov_y(float fov_x_deg, float aspect)
{
    float fov_x = fov_x_deg * 3.14159265f / 180.0f;
    if (aspect <= 0.0f) aspect = 640.0f / 480.0f;
    return 2.0f * atanf(tanf(fov_x * 0.5f) / aspect);
}

/* Push the active slot's script-set FOV onto the live camera, re-deriving the
   vertical angle from the camera's current aspect. Called both when a script
   sets the FOV and when a camera becomes active or its aspect changes — the
   level's init script runs *before* camera_set_active(), so without the replay
   the game's own 80 deg would be silently dropped on every level load. */
static void cam_apply_slot0_fov(void)
{
    const CameraSlot *sl = &g_cam_slots[g_cam_active_slot];
    if (!g_active_cam) return;
    if (!sl->has_fov) {
        /* (2019) the level camera: the configured angle belongs to a 4:3 picture
         * (focal 500, 51.28 degrees); a narrower window keeps its width. */
        if (g_active_cam == g_base_cam && g_base_fov > 0.0f) {
            float a = g_active_cam->aspect;
            g_active_cam->target_fov = (a > 0.0f && a < 4.0f / 3.0f)
                ? 2.0f * atanf(tanf(g_base_fov * 0.5f) * (4.0f / 3.0f) / a) : g_base_fov;
        }
        return;
    }
    g_active_cam->target_fov =
        cam_fov_x_deg_to_fov_y(sl->fov_x_deg, g_active_cam->aspect);
}

void camera_slot_set_target(int idx, float x, float y, float z)
{
    if (!CAM_SLOT_OK(idx)) return;
    CameraSlot *sl = &g_cam_slots[idx];
    sl->target[0] = x; sl->target[1] = y; sl->target[2] = z;
    sl->has_target = 1;

    /* Unlike the rotation setter below, `target` is meaningful for every
       camera type this port has — FOLLOW/CINEMATIC/HELICOPTER all derive
       their eye position from it — so slot 0 writes through unconditionally.
       In practice no corpus script passes index 0 to API[125], so before the
       active-slot selector existed this path was never exercised at all. */
    if (idx == g_cam_active_slot && g_active_cam) {
        g_active_cam->target[0] = x;
        g_active_cam->target[1] = y;
        g_active_cam->target[2] = z;
        g_active_cam->flags |= CAMERA_FLAG_DIRTY;
    }
}

void camera_slot_set_rotation_deg(int idx, float rx_deg, float ry_deg, float rz_deg)
{
    if (!CAM_SLOT_OK(idx)) return;
    const float d2r = 3.14159265f / 180.0f;
    CameraSlot *sl = &g_cam_slots[idx];
    sl->rot[0] = rx_deg * d2r;
    sl->rot[1] = ry_deg * d2r;
    sl->rot[2] = rz_deg * d2r;
    sl->has_rot = 1;

    /* Narrower than the target setter above: pitch/yaw/roll only survive the
       frame on the camera types that don't derive orientation from a
       look-at. FOLLOW reads yaw/pitch but recomputes them from user input,
       and the look-at types overwrite the view matrix outright. */
    Camera *cam = g_active_cam;
    if (idx == g_cam_active_slot && cam &&
        (cam->type == CAMERA_FIXED || cam->type == CAMERA_FREE)) {
        cam->pitch = sl->rot[0];
        cam->yaw   = sl->rot[1];
        cam->roll  = sl->rot[2];
        cam->flags |= CAMERA_FLAG_DIRTY;
    }
}

void camera_slot_set_fov_deg(int idx, float fov_deg)
{
    if (!CAM_SLOT_OK(idx)) return;
    if (fov_deg <= 0.0f || fov_deg >= 180.0f) return;   /* tan() blows up */
    /* (2019) 0x8c0236d2: mov #10,r3; cmp/ge r3,r0; bt -> go on for slot >= 10,
     * otherwise return.  All 56 calls pass slot 0: they do NOTHING, and slot 0
     * holds focal 500 in all eight savestates.  The port gave them 80 degrees
     * (focal 381), a quarter too wide at 4:3.  HH_SLOT0_FOV80=1 = old. */
    static int s0 = -1;
    if (s0 < 0) { const char *e = getenv("HH_SLOT0_FOV80"); s0 = e && e[0] == '1'; }
    if (idx < 10 && !s0) return;

    /* The DC never stores an angle -- it stores a focal length:
     *     0.5 * DAT_8c23fcc4 / tanf(fov_deg * pi/360)
     * pi/360 halves the angle, so fov_deg is the *full* FOV, and
     * DAT_8c23fcc4 decides which axis it is on.
     *
     * DAT_8c23fcc4 is 640, the screen WIDTH, so this is a HORIZONTAL FOV.
     * Traced as fcc4 <- fc94 <- fca0, where the (fca0, fca4) pair is
     * initialised from a literal pair that appears twice in the ROM at
     * adjacent addresses -- 0x8c04e9ec = 640.0 / 0x8c04e9f4 = 480.0, and
     * again at 0x8c0ce1c4..0x8c0ce1cc -- lower address holding the width,
     * matching fca0 < fca4. Soft spot worth naming: the intermediate
     * assignments were read out of Ghidra's decompilation of SH4 paired-
     * single FP code, which garbles the *values*; what is relied on here is
     * only which symbol is assigned from which, plus the literal pair's own
     * ordering in the ROM.
     *
     * Sanity check that agrees: all 56 corpus call sites pass 80.0, which as
     * a horizontal angle is 64.4 deg vertical at 4:3 -- right next to this
     * port's own 60 deg default. Read as vertical it would be 96 deg
     * horizontal, a fish-eye no third-person game ships.
     *
     * The angle is stored as-is rather than pre-converted, so the vertical
     * FOV can be re-derived whenever the window aspect changes -- that is
     * what keeps the *horizontal* angle the invariant one, as on hardware. */
    CameraSlot *sl = &g_cam_slots[idx];
    sl->fov_x_deg = fov_deg;
    sl->has_fov = 1;

    /* Unlike target/rotation this is valid for every camera type, and
       camera_update() already eases fov_y toward target_fov. If no camera is
       active yet -- which is the normal case, since the level's init script
       runs first -- camera_set_active() replays it. */
    if (idx == g_cam_active_slot)
        cam_apply_slot0_fov();
}

int camera_slot_get_target(int idx, float out[3])
{
    if (!CAM_SLOT_OK(idx)) return 0;
    CameraSlot *sl = &g_cam_slots[idx];
    if (sl->has_target) {
        out[0] = sl->target[0]; out[1] = sl->target[1]; out[2] = sl->target[2];
        return 1;
    }
    if (idx == g_cam_active_slot && g_active_cam) {
        out[0] = g_active_cam->target[0];
        out[1] = g_active_cam->target[1];
        out[2] = g_active_cam->target[2];
        return 1;
    }
    return 0;
}

/* Make slot `idx` the one that drives the live camera — the port side of
 * API[143]/API[144].
 *
 * Mirrors the DC's own guard rather than switching blindly: FUN_8c032a72
 * looks the slot up in its table and, when the entry is null, prints
 * "%d No such camera!" and changes nothing. A slot here is "null" when no
 * script has ever written a target, rotation or FOV into it, so an activation
 * of an unconfigured slot is refused the same way. Without that, a script
 * selecting a camera this port never received data for would blank the view.
 *
 * Returns 1 if the active slot changed. */
int camera_slot_is_configured(int idx)
{
    if (!CAM_SLOT_OK(idx)) return 0;
    const CameraSlot *sl = &g_cam_slots[idx];
    return sl->has_target || sl->has_rot || sl->has_fov;
}

int camera_slot_list_configured(int *out, int max)
{
    int n = 0;
    for (int i = 0; i < CAMERA_SLOT_COUNT && n < max; i++)
        if (camera_slot_is_configured(i)) out[n++] = i;
    return n;
}

/* --- FUN_8c0326fc / FUN_8c032584: Konstruktor und Zehnersatz ------------- */

unsigned camera_mode_flags(int mode)
{
    unsigned f = 0;
    if (mode == 8)                f |= 0x40;
    if (mode == 0)                f |= 0x04;
    if (mode == 1 || mode == 2)   f |= 0x02;
    if (mode == 2 || mode == 4 || mode == 6 ||
        mode == 7 || mode == 8 || mode == 9) f |= 0x01;
    if (mode == 5)                f |= 0x08;
    if (mode == 6)                f |= 0x10;
    if (mode == 7)                f |= 0x20;
    if (mode == 10)               f |= 0x80;
    if (mode == 11)               f |= 0x100;
    if (mode == 12)               f |= 0x200;
    if (mode == 13)               f |= 0x401;
    if (mode == 14)               f |= 0x801;
    return f;
}

int camera_slot_created(int idx)
{ return CAM_SLOT_OK(idx) ? g_cam_slots[idx].created : 0; }

int camera_slot_mode(int idx)
{ return (CAM_SLOT_OK(idx) && g_cam_slots[idx].created) ? g_cam_slots[idx].mode : -1; }

unsigned camera_slot_flags(int idx)
{ return (CAM_SLOT_OK(idx) && g_cam_slots[idx].created) ? g_cam_slots[idx].flags : 0u; }

int camera_slot_create(int mode, int slot)
{
    if (slot < 0) {
        /* FUN_8c0326b4: den naechsten freien Platz suchen. */
        for (slot = 0; slot < CAMERA_SLOT_COUNT; slot++)
            if (!g_cam_slots[slot].created) break;
        if (slot >= CAMERA_SLOT_COUNT) {
            fprintf(stderr, "[camera] Can't create any more cameras!\n");
            return -1;
        }
    } else {
        if (!CAM_SLOT_OK(slot)) return -1;
        if (g_cam_slots[slot].created) {
            fprintf(stderr, "[camera] There are two cameras with the same "
                            "slot! (%d)\n", slot);
            return -1;
        }
    }
    g_cam_slots[slot].created = 1;
    g_cam_slots[slot].mode    = mode;
    g_cam_slots[slot].flags   = camera_mode_flags(mode);
    return slot;
}

int camera_slots_boot(void)
{
    /* FUN_8c032584: erst die ganze Tabelle nullen ... */
    static const struct { int mode, slot; } set[] = {
        { 0, 0 }, { 2, 1 }, { 2, 2 }, { 10, 4 }, { 1, 5 },
        { 11, 6 }, { 12, 7 }, { 13, 8 }, { 13, 9 }, { 14, 3 },
    };
    int i, n = 0;

    memset(g_cam_slots, 0, sizeof(g_cam_slots));
    camera_slot_switch_reset();
    /* ... dann die zehn festen Kameras, in genau dieser Reihenfolge. */
    for (i = 0; i < (int)(sizeof(set) / sizeof(set[0])); i++)
        if (camera_slot_create(set[i].mode, set[i].slot) >= 0) n++;
    return n;
}

/* (1961) While camera_script.c has placed this tick's camera, a slot change must
 * not write the slot's own place into the live camera: the scripts run after it,
 * and the frame was drawn from the zone camera with the aim camera's angles
 * (S22_GS, the shop's threshold, where zones 13 and 14 change every frame).  On
 * the DC the request only sets registers (FUN_8c037520); the camera step reads
 * them.  A change left over when nobody drives any more is applied then.
 * HH_SLOT_LIVE_OLD=1 = alt. */
static int g_slot_driven, g_slot_pending;
static void camera_slot_replay(const CameraSlot *sl);

void camera_slot_driven(int phase)
{
    if (phase == CAMERA_DRIVE_BEGIN)     g_slot_driven = 0;
    else if (phase == CAMERA_DRIVE_DONE) { g_slot_driven = 1; g_slot_pending = 0; }
    else if (!g_slot_driven && g_slot_pending) {
        g_slot_pending = 0;
        if (CAM_SLOT_OK(g_cam_active_slot)) camera_slot_replay(&g_cam_slots[g_cam_active_slot]);
    }
}

int camera_slot_set_active(int idx)
{
    if (!CAM_SLOT_OK(idx) || idx == g_cam_active_slot) return 0;

    CameraSlot *sl = &g_cam_slots[idx];
    /* Der DC prueft, ob der Slot EXISTIERT, nicht ob er bestueckt ist
     * (`DAT_8c2051d0[slot] != 0`) -- todo.md (543). Ein angelegter, aber noch
     * unbestueckter Slot wird also angenommen; die lebende Kamera behaelt
     * dabei ihre Lage, bis jemand den Slot bestueckt. */
    if (!sl->created && !sl->has_target && !sl->has_rot && !sl->has_fov) {
        /* Once per slot: scripts re-select the same camera every frame, so an
           unrate-limited warning here is ~1000 identical lines per level. */
        if (!sl->warned_missing) {
            sl->warned_missing = 1;
            fprintf(stderr, "[camera] slot %d selected but never configured "
                            "-- staying on slot %d\n", idx, g_cam_active_slot);
        }
        return 0;
    }

    g_cam_active_slot = idx;

    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_SLOT_LIVE_OLD"); old = e && e[0] == '1'; }
    if (g_slot_driven && !old) g_slot_pending = 1;      /* (1961) */
    else camera_slot_replay(sl);
    return 1;
}

/* Replay whatever the slot holds onto the live camera, in the same order
 * and under the same type conditions the individual setters use. */
static void camera_slot_replay(const CameraSlot *sl)
{
    Camera *cam = g_active_cam;
    if (cam) {
        if (sl->has_target) {
            cam->target[0] = sl->target[0];
            cam->target[1] = sl->target[1];
            cam->target[2] = sl->target[2];
            cam->flags |= CAMERA_FLAG_DIRTY;
        }
        if (sl->has_rot &&
            (cam->type == CAMERA_FIXED || cam->type == CAMERA_FREE)) {
            cam->pitch = sl->rot[0];
            cam->yaw   = sl->rot[1];
            cam->roll  = sl->rot[2];
            cam->flags |= CAMERA_FLAG_DIRTY;
        }
        if (sl->has_fov) cam_apply_slot0_fov();
    }
}

/* API[128] / FUN_8c033660. */
void camera_slot_attach(int idx, int obj_handle, float ox, float oy, float oz)
{
    if (!CAM_SLOT_OK(idx)) return;
    g_cam_slots[idx].attach = obj_handle + 1;
    g_cam_slots[idx].attach_off[0] = ox;
    g_cam_slots[idx].attach_off[1] = oy;
    g_cam_slots[idx].attach_off[2] = oz;
}

/* API[129] / FUN_8c0336c4 -- nur die Haelfte, die dieser Port fuehrt: das
 * Loesen. Die beiden 1.0-Schreibvorgaenge auf `inst+0x170`/`+0x174` haben
 * hier kein Gegenstueck, weil der Port die zugehoerigen Felder nicht fuehrt;
 * das ist im Handler vermerkt statt hier stillschweigend erfunden. */
void camera_slot_detach(int idx)
{
    if (!CAM_SLOT_OK(idx)) return;
    g_cam_slots[idx].attach = 0;
}

int camera_slot_attached_object(int idx)
{
    if (!CAM_SLOT_OK(idx)) return -1;
    return g_cam_slots[idx].attach - 1;
}

/* API[127] / FUN_8c0331f6: die Translationsspalte der Matrix des Angehaengten,
 * plus der Versatz. */
int camera_slot_attached_position(int idx, float out[3])
{
    if (!CAM_SLOT_OK(idx) || !out) return 0;
    int h = g_cam_slots[idx].attach - 1;
    if (h < 0) return 0;
    GameObject *o = objman_get(objman_get_global(), h);
    if (!o) return 0;
    /* 3x4 zeilenweise, Translation auf m[3]/m[7]/m[11] -- die DC liest
     * 12/28/44 einer 4x4, dieselben drei Werte. */
    out[0] = o->world_matrix[3]  + g_cam_slots[idx].attach_off[0];
    out[1] = o->world_matrix[7]  + g_cam_slots[idx].attach_off[1];
    out[2] = o->world_matrix[11] + g_cam_slots[idx].attach_off[2];
    return 1;
}

/* API[130] / FUN_8c033460. Radiant, wie die Spiegel 0x8c205950/54/58 sie
 * fuehren -- FUN_8c03335e schreibt dorthin, was API[131] nach der
 * Grad->Radiant-Umrechnung uebergibt. */
int camera_slot_get_rotation(int idx, float out[3])
{
    if (!CAM_SLOT_OK(idx) || !out) return 0;
    if (!g_cam_slots[idx].has_rot) return 0;
    out[0] = g_cam_slots[idx].rot[0];
    out[1] = g_cam_slots[idx].rot[1];
    out[2] = g_cam_slots[idx].rot[2];
    return 1;
}

int camera_slot_get_active(void)
{
    return g_cam_active_slot;
}

/* ---------------------------------------------------------------------------
 * FUN_8c037520 -- der Umschaltvorgang. Siehe camera.h fuer die Grundwahrheit.
 * ------------------------------------------------------------------------- */

static int g_cam_selected;    /* _DAT_8c2055d0 -- BSS, also 0 beim Start */
static int g_cam_switch_gate; /* _DAT_8c2051c8 -- dito */

int  camera_slot_selected(void)        { return g_cam_selected; }
int  camera_slot_switch_gate(void)     { return g_cam_switch_gate; }
void camera_slot_set_switch_gate(int v){ g_cam_switch_gate = v; }

/* (1939) the level's arrival: FUN_8c09568c's tail goes through FUN_8c037520 too, so
 * the register follows.  Without it the script's API[143](0) after an arrival on
 * slot 8 was "the same slot" and lost.  HH_ARRIVAL_SLOT_OLD=1 = alt. */
void camera_slot_arrive(int slot)
{
    const char *old = getenv("HH_ARRIVAL_SLOT_OLD");
    if (camera_slot_set_active(slot) && !(old && old[0] == '1')) g_cam_selected = slot;
}

void camera_slot_switch_reset(void)
{
    g_cam_selected    = 0;
    g_cam_switch_gate = 0;
}

CameraSwitchResult camera_slot_request(int slot, int game_mode)
{
    if (slot == g_cam_selected) return CAMERA_SWITCH_SAME;

    if (game_mode == CAMERA_MODE_BLOCKS_SWITCH && slot != CAMERA_SLOT_MODE14_ONLY)
        return CAMERA_SWITCH_MODE_BLOCKED;

    if (game_mode != 2 && game_mode != 3 && g_cam_switch_gate != 0) {
        g_cam_selected = slot;
        return CAMERA_SWITCH_DEFERRED;
    }

    /* `FUN_8c032a72`s eigener Fruehausstieg -- getrennt von der Absage, weil
     * `camera_slot_set_active()` fuer beides 0 liefert. */
    if (slot == camera_slot_get_active()) {
        g_cam_selected = slot;
        return CAMERA_SWITCH_ALREADY_ACTIVE;
    }

    /* Slot 8 laeuft im DC hier noch durch FUN_8c0339e4 + FUN_8c033d9c
     * (Kameramodus 13). Dieser Port hat den Handler nicht; die Umschaltung
     * findet trotzdem statt, nur ohne dessen Vorarbeit. */
    if (camera_slot_set_active(slot)) {
        g_cam_selected = slot;
        return CAMERA_SWITCH_APPLIED;
    }
    /* BENANNTE ABWEICHUNG, siehe camera.h: bei einer Absage bleibt das
     * Anforderungsregister stehen. */
    return CAMERA_SWITCH_DECLINED;
}

/* ------------------------------------------------------------------ */

static int g_cs_fail;
static void cs_chk(int ok, const char *what)
{ if (!ok) { g_cs_fail++; fprintf(stderr, "[camswitch-test] ABWEICHUNG: %s\n", what); } }

static const char *cs_name(CameraSwitchResult r)
{
    switch (r) {
    case CAMERA_SWITCH_APPLIED:      return "angewendet";
    case CAMERA_SWITCH_SAME:         return "schon gewaehlt";
    case CAMERA_SWITCH_MODE_BLOCKED: return "Modus 14 sperrt";
    case CAMERA_SWITCH_DEFERRED:     return "aufgeschoben";
    case CAMERA_SWITCH_ALREADY_ACTIVE: return "schon aktiv";
    case CAMERA_SWITCH_DECLINED:     return "Slot unbestueckt";
    }
    return "?";
}

void camera_slot_switch_selftest(void)
{
    CameraSwitchResult r;

    if (!getenv("HH_CAMSWITCH_TEST")) return;
    g_cs_fail = 0;

    /* Zwei bestueckte Slots anlegen, damit die Umschaltung etwas zu tun hat. */
    camera_slot_switch_reset();
    camera_slot_set_target(5,  1.0f, 2.0f, 3.0f);
    camera_slot_set_target(6,  4.0f, 5.0f, 6.0f);
    camera_slot_set_target(60, 4.0f, 5.0f, 6.0f);
    camera_slot_set_target(61, 4.0f, 5.0f, 6.0f);
    camera_slot_set_target(62, 4.0f, 5.0f, 6.0f);

    /* 1 -- Modus 14 laesst nur Slot 5 durch. Kontrollfall im selben Modus. */
    camera_slot_switch_reset();
    r = camera_slot_request(6, CAMERA_MODE_BLOCKS_SWITCH);
    fprintf(stderr, "[camswitch-test] Modus 14, Slot 6 -> %s (angefordert %d)\n",
            cs_name(r), camera_slot_selected());
    cs_chk(r == CAMERA_SWITCH_MODE_BLOCKED && camera_slot_selected() == 0,
           "Modus 14 sperrt Slot 6 UND schreibt das Register nicht");
    r = camera_slot_request(CAMERA_SLOT_MODE14_ONLY, CAMERA_MODE_BLOCKS_SWITCH);
    fprintf(stderr, "[camswitch-test] Modus 14, Slot 5 -> %s (angefordert %d)\n",
            cs_name(r), camera_slot_selected());
    cs_chk(r == CAMERA_SWITCH_APPLIED && camera_slot_selected() == 5,
           "Modus 14 laesst Slot 5 durch");

    /* 2 -- Derselbe Slot noch einmal ist ein Nichtstun. */
    r = camera_slot_request(5, 0);
    fprintf(stderr, "[camswitch-test] Slot 5 erneut -> %s\n", cs_name(r));
    cs_chk(r == CAMERA_SWITCH_SAME, "gleicher Slot = nichts");

    /* 3 -- Das Tor: gesetzt schiebt es auf, ausser in Modus 2 und 3. */
    camera_slot_switch_reset();
    camera_slot_set_switch_gate(1);
    r = camera_slot_request(62, 0);
    fprintf(stderr, "[camswitch-test] Tor=1, Modus 0, Slot 62 -> %s "
                    "(angefordert %d, angewendet %d)\n",
            cs_name(r), camera_slot_selected(), camera_slot_get_active());
    cs_chk(r == CAMERA_SWITCH_DEFERRED && camera_slot_selected() == 62
           && camera_slot_get_active() != 62,
           "aufgeschoben, aber angefordert");
    camera_slot_switch_reset();
    camera_slot_set_switch_gate(1);
    r = camera_slot_request(6, 2);
    fprintf(stderr, "[camswitch-test] Tor=1, Modus 2, Slot 6 -> %s\n", cs_name(r));
    cs_chk(r == CAMERA_SWITCH_APPLIED, "Modus 2 umgeht das Tor");
    camera_slot_switch_reset();
    camera_slot_set_switch_gate(1);
    r = camera_slot_request(60, 3);
    fprintf(stderr, "[camswitch-test] Tor=1, Modus 3, Slot 60 -> %s\n", cs_name(r));
    cs_chk(r == CAMERA_SWITCH_APPLIED, "Modus 3 umgeht das Tor");

    /* 4 -- Das Tor ist beim Start 0, und dann schiebt nichts auf. */
    camera_slot_switch_reset();
    fprintf(stderr, "[camswitch-test] Tor beim Start: %d\n", camera_slot_switch_gate());
    cs_chk(camera_slot_switch_gate() == 0, "Tor startet auf 0 (BSS)");
    r = camera_slot_request(61, 0);
    fprintf(stderr, "[camswitch-test] Tor=0, Modus 0, Slot 61 -> %s\n", cs_name(r));
    cs_chk(r == CAMERA_SWITCH_APPLIED, "Tor 0 laesst durch");
    /* Kontrollfall zum dritten Ausgang: derselbe Slot noch einmal, aber ueber
     * ein zurueckgesetztes Anforderungsregister -- die Anforderung kommt
     * durch, die Anwendung meldet "schon aktiv" statt "unbestueckt". */
    camera_slot_switch_reset();
    r = camera_slot_request(61, 0);
    fprintf(stderr, "[camswitch-test] Slot 61 erneut, Register frisch -> %s\n",
            cs_name(r));
    cs_chk(r == CAMERA_SWITCH_ALREADY_ACTIVE,
           "schon aktiv ist keine Absage");

    /* 5 -- Eine Absage laesst BEIDE Register stehen. Das ist die benannte
     *      Abweichung vom DC (siehe camera.h); Arm 3 zeigt getrennt davon,
     *      dass die zwei Register wirklich zwei sind. */
    camera_slot_switch_reset();
    r = camera_slot_request(199, 0);   /* nie bestueckt */
    fprintf(stderr, "[camswitch-test] unbestueckter Slot 199 -> %s "
                    "(angefordert %d, angewendet %d)\n",
            cs_name(r), camera_slot_selected(), camera_slot_get_active());
    cs_chk(r == CAMERA_SWITCH_DECLINED && camera_slot_selected() != 199
           && camera_slot_get_active() != 199,
           "Absage schreibt kein Register fest");

    /* 7 -- Die Modusflaggen, alle 15, gegen FUN_8c0326fc. */
    {
        static const unsigned want[CAMERA_MODE_COUNT] = {
            0x004, 0x002, 0x003, 0x000, 0x001, 0x008, 0x011, 0x021,
            0x041, 0x001, 0x080, 0x100, 0x200, 0x401, 0x801
        };
        int m, bad = 0;
        for (m = 0; m < CAMERA_MODE_COUNT; m++)
            if (camera_mode_flags(m) != want[m]) {
                bad++;
                fprintf(stderr, "[camswitch-test] Modus %d: 0x%03x statt 0x%03x\n",
                        m, camera_mode_flags(m), want[m]);
            }
        fprintf(stderr, "[camswitch-test] Modusflaggen: %d/%d stimmen, "
                        "Modus 3 = 0x%03x (kein Bit), Modus 13 = 0x%03x\n",
                CAMERA_MODE_COUNT - bad, CAMERA_MODE_COUNT,
                camera_mode_flags(3), camera_mode_flags(13));
        cs_chk(bad == 0, "Modus -> inst+0xa8");
        /* Kontrollfall: ein Modus ausserhalb 0..14 setzt nichts. */
        cs_chk(camera_mode_flags(15) == 0 && camera_mode_flags(-1) == 0,
               "Modus ausserhalb 0..14 setzt nichts");
    }

    /* 8 -- Der Zehnersatz aus FUN_8c032584, an den MODI gemessen. */
    {
        int n = camera_slots_boot();
        int i, created = 0;
        static const int want_mode[10] = { 0, 2, 2, 14, 10, 1, 11, 12, 13, 13 };
        int bad = 0;
        for (i = 0; i < CAMERA_SLOT_COUNT; i++) if (camera_slot_created(i)) created++;
        for (i = 0; i < 10; i++)
            if (camera_slot_mode(i) != want_mode[i]) { bad++;
                fprintf(stderr, "[camswitch-test] Slot %d: Modus %d statt %d\n",
                        i, camera_slot_mode(i), want_mode[i]); }
        fprintf(stderr, "[camswitch-test] Zehnersatz: %d angelegt, %d belegte Slots, "
                        "Slot 0 Modus %d, Slot 8 Modus %d (Flaggen 0x%03x)\n",
                n, created, camera_slot_mode(0), camera_slot_mode(8),
                camera_slot_flags(8));
        cs_chk(n == 10 && created == 10 && bad == 0, "Zehnersatz, Slot fuer Slot");
        cs_chk(camera_slot_mode(10) == -1 && !camera_slot_created(10),
               "Slot 10 bleibt leer");
    }

    /* 9 -- Ein zweites Mal denselben Slot anlegen wird abgelehnt, ein Platz
     *      ohne Wunsch bekommt den naechsten freien. */
    {
        int r2 = camera_slot_create(5, 8);          /* schon belegt */
        int r3 = camera_slot_create(5, -1);         /* naechster freier */
        fprintf(stderr, "[camswitch-test] Slot 8 doppelt -> %d, freier Platz -> %d\n",
                r2, r3);
        cs_chk(r2 == -1 && r3 == 10 && camera_slot_mode(10) == 5,
               "doppelter Slot abgelehnt, freier Platz ist 10");
    }

    /* 10 -- Und deshalb nimmt die Umschaltung Slot 0 und 8 jetzt an, obwohl
     *       sie unbestueckt sind: der DC prueft EXISTENZ, nicht Bestueckung. */
    camera_slots_boot();
    r = camera_slot_request(8, 0);
    fprintf(stderr, "[camswitch-test] Slot 8 unbestueckt, aber angelegt -> %s\n",
            cs_name(r));
    cs_chk(r == CAMERA_SWITCH_APPLIED, "angelegter Slot wird angenommen");
    /* Kontrollfall: Slot 10 ist nach dem Zehnersatz weder angelegt noch
     * bestueckt und wird weiter abgesagt. */
    r = camera_slot_request(10, 0);
    fprintf(stderr, "[camswitch-test] Slot 10 weder angelegt noch bestueckt -> %s\n",
            cs_name(r));
    cs_chk(r == CAMERA_SWITCH_DECLINED, "Kontrollfall: Slot 10 abgesagt");

    /* 6 -- Die benannte Abweichung, an ihrem Schadensfall gemessen: ein
     *      unbestueckter Slot darf sich nicht selbst dauerhaft sperren. */
    camera_slot_switch_reset();
    r = camera_slot_request(198, 0);
    cs_chk(r == CAMERA_SWITCH_DECLINED, "Slot 198 zunaechst unbestueckt");
    camera_slot_set_target(198, 9.0f, 9.0f, 9.0f);   /* jetzt bestueckt */
    r = camera_slot_request(198, 0);
    fprintf(stderr, "[camswitch-test] Slot 198: erst Absage, dann bestueckt -> %s "
                    "(angefordert %d, angewendet %d)\n",
            cs_name(r), camera_slot_selected(), camera_slot_get_active());
    cs_chk(r == CAMERA_SWITCH_APPLIED && camera_slot_get_active() == 198,
           "eine Absage sperrt den Slot nicht dauerhaft");

    /* Der Test hat die Slottabelle mehrfach geleert -- den Startzustand
     * wiederherstellen, sonst misst der naechste Lauf den Test statt das
     * Spiel. */
    camera_slots_boot();
    fprintf(stderr, "[camswitch-test] %s (%d Abweichungen)\n",
            g_cs_fail ? "FEHLER" : "in Ordnung", g_cs_fail);
}

/* HH_FRUSTUM_TEST=1 -- prueft die sechs Ebenen gegen bekannte Punkte.
 *
 * Ein Sichtbarkeitstest ist die eine Optimierung, die GEOMETRIE
 * VERSCHWINDEN LAESST, wenn sie falsch ist. Deshalb nicht nur "es ist
 * schneller", sondern: liegt ein Punkt vor der Kamera drin und einer weit
 * dahinter draussen -- und, der wichtigste Arm, wird eine Kugel mit
 * grossem Radius NICHT verworfen, auch wenn ihr Mittelpunkt draussen
 * liegt. Genau daran scheitert die naive Fassung, die nur den Mittelpunkt
 * prueft. */
static int g_fr_fail;
static void fr_chk(int ok, const char *what)
{ if (!ok) { g_fr_fail++; fprintf(stderr, "[frustum-test] ABWEICHUNG: %s\n", what); } }

void camera_frustum_selftest(void)
{
    static int done = 0;
    if (done || !getenv("HH_FRUSTUM_TEST")) return;
    if (!g_world_valid) return;     /* noch kein Bild gezeichnet */
    done = 1;
    g_fr_fail = 0;
    camera_frustum_update();
    if (!camera_frustum_ready()) {
        fprintf(stderr, "[frustum-test] keine gueltigen Matrizen -- Arm faellt aus\n");
        return;
    }
    {
        Camera *cam = camera_get_active();
        float fwd[3], p[3], len;
        int i;
        if (!cam) { fprintf(stderr, "[frustum-test] keine aktive Kamera\n"); return; }
        for (i = 0; i < 3; i++) fwd[i] = cam->target[i] - cam->pos[i];
        len = sqrtf(fwd[0]*fwd[0] + fwd[1]*fwd[1] + fwd[2]*fwd[2]);
        if (len < 1e-6f) { fprintf(stderr, "[frustum-test] Blickrichtung entartet\n"); return; }
        for (i = 0; i < 3; i++) fwd[i] /= len;

        /* 1. Punkt direkt vor der Kamera: drin. */
        for (i = 0; i < 3; i++) p[i] = cam->pos[i] + fwd[i] * 200.0f;
        fprintf(stderr, "[frustum-test] Punkt 200 vor der Kamera: %s\n",
                camera_sphere_visible(p, 1.0f) ? "sichtbar" : "VERWORFEN");
        fr_chk(camera_sphere_visible(p, 1.0f), "was vor der Kamera liegt, bleibt sichtbar");

        /* 2. Punkt hinter der Kamera: draussen. */
        for (i = 0; i < 3; i++) p[i] = cam->pos[i] - fwd[i] * 5000.0f;
        fprintf(stderr, "[frustum-test] Punkt 5000 HINTER der Kamera: %s\n",
                camera_sphere_visible(p, 1.0f) ? "sichtbar" : "verworfen");
        fr_chk(!camera_sphere_visible(p, 1.0f), "was hinter der Kamera liegt, faellt weg");

        /* 3. DERSELBE Punkt mit riesigem Radius: die Kugel reicht wieder
         *    herein, muss also sichtbar bleiben. Ohne diesen Arm wuerde
         *    eine Mittelpunktspruefung durchgehen und im Spiel grosse
         *    Objekte am Bildrand ausblenden. */
        fprintf(stderr, "[frustum-test] derselbe Punkt, Radius 20000: %s\n",
                camera_sphere_visible(p, 20000.0f) ? "sichtbar" : "VERWORFEN");
        fr_chk(camera_sphere_visible(p, 20000.0f),
               "eine grosse Kugel wird nicht nach ihrem Mittelpunkt verworfen");

        /* 4. Radius 0 heisst "kein brauchbarer Radius" -- nie verwerfen. */
        fr_chk(camera_sphere_visible(p, 0.0f), "Radius 0 wird nie verworfen");

        /* 5. Kontrolle: ohne gueltige Ebenen darf NICHTS verworfen werden. */
        camera_invalidate_world_matrices();
        camera_frustum_update();
        fprintf(stderr, "[frustum-test] Kontrolle ohne Matrizen: bereit=%d, "
                "Punkt hinter der Kamera: %s\n", camera_frustum_ready(),
                camera_sphere_visible(p, 1.0f) ? "sichtbar" : "VERWORFEN");
        fr_chk(!camera_frustum_ready(), "ohne Matrizen ist der Kegel ungueltig");
        fr_chk(camera_sphere_visible(p, 1.0f),
               "ohne gueltige Ebenen wird nichts verworfen");
    }
    fprintf(stderr, "[frustum-test] %s (%d Abweichungen)\n",
            g_fr_fail ? "FEHLER" : "in Ordnung", g_fr_fail);
}
