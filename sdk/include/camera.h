#ifndef HH_CAMERA_H
#define HH_CAMERA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CAMERA_FREE = 0,
    CAMERA_FIXED,
    CAMERA_FOLLOW,
    CAMERA_FIRST_PERSON,
    CAMERA_CINEMATIC,
    CAMERA_HELICOPTER,
    CAMERA_TYPE_COUNT
};

enum {
    CAMERA_FLAG_ACTIVE  = 1 << 0,
    CAMERA_FLAG_DIRTY   = 1 << 1,
    CAMERA_FLAG_LOCKED  = 1 << 2,
};

#define CAMERA_STRUCT_SIZE 0x178

typedef struct {
    float   pos[3];
    int32_t _pad0;

    float   target[3];
    int32_t _pad1;

    float   up[3];
    int32_t _pad2;

    float   right[3];
    int32_t _pad3;

    float   fov_y;
    float   aspect;
    float   near_clip;
    float   far_clip;

    float   view[16];
    float   proj[16];

    int32_t type;
    int32_t flags;

    int32_t vp_x, vp_y, vp_w, vp_h;

    float   yaw;
    float   pitch;
    float   roll;
    float   distance;

    float   shake_intensity;
    float   shake_speed;
    float   target_fov;
    float   lerp_speed;

    /* PC-port-only camera-shake envelope state, driving shake_intensity/
     * shake_speed above once per frame (see api_506/start_camera_shake in
     * asb_api.c). Not part of the real DC Camera struct -- appended after
     * the DC-mirrored fields, doesn't affect CAMERA_STRUCT_SIZE/_pad. */
    int32_t shake_active;
    int32_t shake_elapsed_frames;
    float   shake_magnitude;
    int32_t shake_ramp_up_frames;
    int32_t shake_sustain_frames;
    int32_t shake_ramp_down_frames;

    float   target_pos[3];
    int32_t _pad4;
    float   target_lookat[3];
    int32_t _pad5;
    float   target_up[3];
    int32_t _pad6;

    uint8_t _pad[0x178 - 0x138];
} Camera;

void  camera_init(Camera *cam);
void  camera_set_active(Camera *cam);
Camera *camera_get_active(void);
int   camera_set_type(Camera *cam, int type);
void  camera_look_at(Camera *cam, const float pos[3], const float target[3], const float up[3]);
void  camera_set_perspective(Camera *cam, float fov_y, float aspect, float near_clip, float far_clip);
void  camera_update(Camera *cam, float dt);
void  camera_apply(Camera *cam);
/* Per-frame driver hook for CAMERA_CINEMATIC.
 *
 * `camera_update` calls this (when installed) at the start of its
 * CAMERA_CINEMATIC case; if the hook returns non-zero it has fully placed
 * the camera and the built-in placeholder orbit is skipped for that frame.
 *
 * This exists so a scripted camera-path player can live in src/ (where the
 * file formats are parsed) and still be driven every frame, without
 * sdk/impl having to include a src/ header — the dependency would point the
 * wrong way — and without needing a new call site in the main loop.
 * `src/cani_loader.c` installs it when a `.AOA`/CANI path starts playing. */
typedef int (*CameraPathHook)(Camera *cam, float dt);
void  camera_set_path_hook(CameraPathHook hook);

void  camera_orbit(Camera *cam, float dyaw, float dpitch);
void  camera_dolly(Camera *cam, float delta);
void  camera_pan(Camera *cam, float dx, float dz);

#ifdef __cplusplus
}
#endif

#endif
