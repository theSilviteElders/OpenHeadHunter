#include "camera.h"
#include "kamui2.h"
#include "sh4math.h"
#include <GL/gl.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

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

void camera_set_active(Camera *cam)
{
    g_active_cam = cam;
    if (cam) cam->flags |= CAMERA_FLAG_ACTIVE;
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
    // Sync viewport and aspect ratio to the actual window size each frame
    int win_w, win_h;
    kmyGetDisplayRegionSize(&win_w, &win_h);
    if (win_w > 0 && win_h > 0) {
        cam->vp_w = win_w;
        cam->vp_h = win_h;
        float new_aspect = (float)win_w / (float)win_h;
        if (fabsf(new_aspect - cam->aspect) > 0.0005f) {
            cam->aspect = new_aspect;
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
