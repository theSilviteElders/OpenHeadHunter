#include "object.h"
#include "memory.h"
#include "kamui2.h"
#include "ahf_manager.h"
#include "asb_vm.h"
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
        obj_stop_anim(obj);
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
    obj_stop_anim(obj);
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

    // Auto-load matching AOA/AIA animation (same base name, same AHF)
    char anim_path[256];
    strncpy(anim_path, aob_path, sizeof(anim_path) - 1);
    char *dot = strrchr(anim_path, '.');
    if (dot) {
        strcpy(dot, ".AOA");
        obj_play_anim(obj, anim_path, 0);
        if (!obj->anim) {
            strcpy(dot, ".AIA");
            obj_play_anim(obj, anim_path, 0);
        }
    }

    return obj;
}

// ─── Animation helpers ──────────────────────────────────────────────────────

// Build a 3x4 local matrix from a keyframe (quaternion + translation)
static void kf_to_matrix(float *m, const AoaBoneKeyframe *kf)
{
    float x = kf->qx, y = kf->qy, z = kf->qz, w = kf->qw;
    float xx = x*x, yy = y*y, zz = z*z;
    float xy = x*y, xz = x*z, yz = y*z;
    float wx = w*x, wy = w*y, wz = w*z;
    m[0] = 1 - 2*(yy + zz);
    m[1] = 2*(xy - wz);
    m[2] = 2*(xz + wy);
    m[3] = kf->tx;
    m[4] = 2*(xy + wz);
    m[5] = 1 - 2*(xx + zz);
    m[6] = 2*(yz - wx);
    m[7] = kf->ty;
    m[8] = 2*(xz - wy);
    m[9] = 2*(yz + wx);
    m[10] = 1 - 2*(xx + yy);
    m[11] = kf->tz;
}

// Quaternion SLERP between a and b by factor t
static void slerp_q(float *qx, float *qy, float *qz, float *qw,
                     float ax, float ay, float az, float aw,
                     float bx, float by, float bz, float bw, float t)
{
    float dot = ax*bx + ay*by + az*bz + aw*bw;
    float cx = bx, cy = by, cz = bz, cw = bw;
    if (dot < 0) { dot = -dot; cx = -cx; cy = -cy; cz = -cz; cw = -cw; }
    if (dot > 0.9999f) {
        *qx = ax + t*(cx - ax);
        *qy = ay + t*(cy - ay);
        *qz = az + t*(cz - az);
        *qw = aw + t*(cw - aw);
        float inv = 1.0f / sqrtf((*qx)*(*qx) + (*qy)*(*qy) + (*qz)*(*qz) + (*qw)*(*qw));
        *qx *= inv; *qy *= inv; *qz *= inv; *qw *= inv;
        return;
    }
    float theta = acosf(dot);
    float sin_t = sinf(theta);
    float s0 = sinf((1-t)*theta) / sin_t;
    float s1 = sinf(t*theta) / sin_t;
    *qx = ax*s0 + cx*s1;
    *qy = ay*s0 + cy*s1;
    *qz = az*s0 + cz*s1;
    *qw = aw*s0 + cw*s1;
}

// Load and start playing an AOA/AIA animation on an object
void obj_play_anim(GameObject *obj, const char *aoa_path, int clip_idx)
{
    obj_stop_anim(obj);
    strncpy(obj->aoa_path, aoa_path, sizeof(obj->aoa_path) - 1);
    obj->anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
    if (!obj->anim) return;

    int ret = aoa_parse(aoa_path, obj->anim);
    if (ret != 0) {
        // Try IANI format
        AoaClip single;
        memset(&single, 0, sizeof(single));
        if (aoa_parse_iani(aoa_path, &single) == 0) {
            free(obj->anim);
            obj->anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
            if (!obj->anim) return;
            strncpy(obj->anim->path, aoa_path, sizeof(obj->anim->path) - 1);
            obj->anim->clip_count = 1;
            obj->anim->clips = (AoaClip *)calloc(1, sizeof(AoaClip));
            if (obj->anim->clips) {
                memcpy(obj->anim->clips, &single, sizeof(AoaClip));
            }
        } else {
            free(obj->anim);
            obj->anim = NULL;
            return;
        }
    }

    if (clip_idx >= obj->anim->clip_count) clip_idx = 0;
    obj->anim_clip = clip_idx;
    obj->anim_time = 0;
    obj->anim_playing = 1;
}

void obj_stop_anim(GameObject *obj)
{
    if (obj->anim) {
        aoa_anim_free(obj->anim);
        free(obj->anim);
        obj->anim = NULL;
    }
    obj->anim_playing = 0;
    obj->anim_time = 0;
}

/* Evaluate clip at time t into interp (one bone, frame interpolated). */
static void eval_clip_bone(const AoaClip *clip, int bi, float t, AoaBoneKeyframe *out)
{
    float frame_float = t * clip->fps;
    int fa = (int)frame_float;
    int fb = fa + 1;
    float frac = frame_float - fa;
    if (fa >= clip->frame_count) { fa = 0; fb = 1; frac = 0; }
    if (fb >= clip->frame_count) fb = fa;

    AoaBoneKeyframe *ka = &clip->keyframes[bi * clip->frame_count + fa];
    AoaBoneKeyframe *kb = &clip->keyframes[bi * clip->frame_count + fb];
    if (fa == fb || frac < 0.001f) { *out = *ka; return; }
    out->tx = ka->tx + frac * (kb->tx - ka->tx);
    out->ty = ka->ty + frac * (kb->ty - ka->ty);
    out->tz = ka->tz + frac * (kb->tz - ka->tz);
    slerp_q(&out->qx, &out->qy, &out->qz, &out->qw,
            ka->qx, ka->qy, ka->qz, ka->qw,
            kb->qx, kb->qy, kb->qz, kb->qw, frac);
}

// Switch to clip_idx with a smooth blend from the current pose.
void obj_blend_to_clip(GameObject *obj, int clip_idx)
{
    if (!obj->anim || clip_idx == obj->anim_clip) return;
    obj->blend_prev_clip = obj->anim_clip;
    obj->blend_prev_time = obj->anim_time;
    obj->blend_alpha     = 0.0f;
    obj->anim_clip   = clip_idx;
    obj->anim_time   = 0.0f;
    obj->anim_playing = 1;
}

// Advance animation by dt seconds and apply keyframes to bone hierarchy.
// Returns 1 if animation is still playing, 0 if finished/not playing.
int obj_update_anim(GameObject *obj, float dt)
{
    if (!obj->anim_playing || !obj->anim || !obj->aob_model) return 0;
    if (obj->anim_clip >= obj->anim->clip_count) return 0;

    AoaClip *clip = &obj->anim->clips[obj->anim_clip];
    AOBModel *model = obj->aob_model;

    if (clip->frame_count <= 0 || clip->bone_count <= 0 || !clip->keyframes)
        return 0;

    float prev_anim_time = obj->anim_time;
    obj->anim_time += dt;
    float frame_float = obj->anim_time * clip->fps;
    int frame_a = (int)frame_float;
    int frame_b = frame_a + 1;
    float frac = frame_float - frame_a;

    // Loop animation
    if (frame_a >= clip->frame_count) {
        frame_a = 0;
        frame_b = 1;
        obj->anim_time = 0;
    }
    if (frame_b >= clip->frame_count) frame_b = frame_a;

    int bone_count = clip->bone_count;
    if (bone_count > model->node_count) bone_count = model->node_count;

    /* Advance and clamp blend progress */
    int blending = (obj->blend_alpha < 1.0f &&
                    obj->blend_prev_clip >= 0 &&
                    obj->blend_prev_clip < obj->anim->clip_count);
    if (blending) {
        obj->blend_alpha += dt / ANIM_BLEND_DURATION;
        if (obj->blend_alpha >= 1.0f) { obj->blend_alpha = 1.0f; blending = 0; }
    }

    AoaClip *old_clip = blending ? &obj->anim->clips[obj->blend_prev_clip] : NULL;

    for (int bi = 0; bi < bone_count; bi++) {
        int idx_a = bi * clip->frame_count + frame_a;
        int idx_b = bi * clip->frame_count + frame_b;
        AoaBoneKeyframe *ka = &clip->keyframes[idx_a];
        AoaBoneKeyframe *kb = &clip->keyframes[idx_b];

        float len = ka->qx*ka->qx + ka->qy*ka->qy + ka->qz*ka->qz + ka->qw*ka->qw;
        if (len < 0.001f) continue;

        AoaBoneKeyframe interp;
        if (frame_a == frame_b || frac < 0.001f) {
            interp = *ka;
        } else {
            interp.tx = ka->tx + frac * (kb->tx - ka->tx);
            interp.ty = ka->ty + frac * (kb->ty - ka->ty);
            interp.tz = ka->tz + frac * (kb->tz - ka->tz);
            slerp_q(&interp.qx, &interp.qy, &interp.qz, &interp.qw,
                    ka->qx, ka->qy, ka->qz, ka->qw,
                    kb->qx, kb->qy, kb->qz, kb->qw, frac);
        }

        /* Blend from old clip if transition is active */
        if (blending && old_clip &&
            bi < old_clip->bone_count && old_clip->keyframes) {
            AoaBoneKeyframe old_kf;
            eval_clip_bone(old_clip, bi, obj->blend_prev_time, &old_kf);
            float a = obj->blend_alpha;
            interp.tx = old_kf.tx + a * (interp.tx - old_kf.tx);
            interp.ty = old_kf.ty + a * (interp.ty - old_kf.ty);
            interp.tz = old_kf.tz + a * (interp.tz - old_kf.tz);
            slerp_q(&interp.qx, &interp.qy, &interp.qz, &interp.qw,
                    old_kf.qx, old_kf.qy, old_kf.qz, old_kf.qw,
                    interp.qx, interp.qy, interp.qz, interp.qw, a);
        }

        AOBNode *n = &model->nodes[bi];
        kf_to_matrix(n->local_matrix, &interp);
    }

    /* Root motion (POS2/HGT_ parsed into clip->root_pos) is available but not
       yet applied: POS2 block format needs Ghidra confirmation before applying
       XZ deltas — block 1 values (±0.89) look like heading direction, not Z pos. */
    (void)prev_anim_time;

    return 1;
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

static void objman_ground_snap_object(GameObject *obj, float dt);
static void objman_horizontal_collision_object(GameObject *obj);
static void objman_check_los_to_player(void);

void objman_update_all(ObjectManager *mgr, float dt)
{
    (void)dt;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;

        AOBModel *model = obj->aob_model;
        if (!model || model->node_count == 0) continue;

        // Static objects skip per-frame hierarchy update
        if (obj->flags & OBJ_FLAG_STATIC) continue;

        // Apply animation keyframes to bone hierarchy (if animation loaded)
        if (!obj_update_anim(obj, dt)) {
            // No animation — apply simple idle oscillation as fallback
            for (int ni = 0; ni < model->node_count; ni++) {
                AOBNode *n = &model->nodes[ni];
                if (n->parent < 0) continue;
                AOBNode *p = &model->nodes[n->parent];
                if (p->parent < 0 && p->child_count > 0 && n->has_matrix) {
                    static float idle_time = 0;
                    idle_time += dt;
                    float angle = sinf(idle_time * 0.7f) * 0.25f;
                    float c = cosf(angle), s_val = sinf(angle);
                    float m[12];
                    memcpy(m, n->local_matrix, sizeof(m));
                    n->local_matrix[0] = m[0]*c + m[8]*(-s_val);
                    n->local_matrix[1] = m[1]*c + m[9]*(-s_val);
                    n->local_matrix[2] = m[2]*c + m[10]*(-s_val);
                    n->local_matrix[8] = m[0]*s_val + m[8]*c;
                    n->local_matrix[9] = m[1]*s_val + m[9]*c;
                    n->local_matrix[10] = m[2]*s_val + m[10]*c;
                    break;
                }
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
        aob_bone_table_sync(model);
    }

    /* Ground-snap + wall-collision against the level's main world-collision
     * .ACT mesh (act_query_segment / API[218], asb_api.c) -- the first
     * gameplay consumers of that query. Applied to every dynamic, active,
     * bone-animated object (the same filter the loop above already used
     * to reach this point: non-static, has an AOB model with a bone
     * hierarchy) -- which covers the player *and* any spawned enemies
     * uniformly, not just Jack. A handful of non-enemy animated props
     * could in principle also match this filter and get incorrectly
     * pinned to the floor; none have been observed causing problems in
     * testing, but it's a known, undocumented-elsewhere risk of this
     * broad a filter rather than an explicit "is this an enemy" flag
     * (which this port doesn't have -- spawned NPCs aren't marked any
     * differently from other dynamic AOB objects, see api_368). */
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (obj->flags & OBJ_FLAG_STATIC) continue;
        if (!obj->aob_model || obj->aob_model->node_count == 0) continue;
        objman_ground_snap_object(obj, dt);
        objman_horizontal_collision_object(obj);
    }

    objman_check_los_to_player();
}

/* Max height difference between `obj` and the ground below it that's
 * treated as a "step" (stairs, curbs -- snap instantly) rather than a
 * real drop (a ledge -- fall with gravity). Estimated relative to this
 * port's world scale (Jack's waist-height wall-collision test offset is
 * 100 units above his feet), not a ground-truthed DC physics constant. */
#define OBJ_STEP_HEIGHT 50.0f
/* Fall acceleration, world units/s^2. Same caveat: an estimate tuned to
 * feel plausible at this port's scale, not extracted from the DC binary. */
#define OBJ_GRAVITY 1000.0f

/* Ground-snaps `obj` against the level's main world-collision .ACT mesh.
 * Casts a segment from well above its current position straight down.
 * If the hit is within OBJ_STEP_HEIGHT below (or anywhere above -- e.g.
 * spawned slightly embedded in the floor), snaps directly, matching
 * stairs/slopes/curbs. If the hit is further below than that (a real
 * ledge), falls instead: integrates phys_vel_y under OBJ_GRAVITY each
 * frame and moves down by vel*dt, clamped so it can't overshoot past the
 * ground (landing zeroes phys_vel_y). No-ops safely if no collision tree
 * is loaded (asb_collision_query_segment returns 0) -- in that case
 * phys_vel_y is left as-is rather than reset, so a fall in progress
 * doesn't visibly hitch when the query has nothing to hit for a frame.
 * For the player, this runs one frame behind that frame's own WASD
 * movement (objman_update_all is called before player input is applied
 * in game_main.c) -- imperceptible at 60 fps, and avoids coupling this
 * code to the player-movement block, which has unrelated in-progress
 * local changes. */
static void objman_ground_snap_object(GameObject *obj, float dt)
{
    float a[3] = { obj->pos[0], obj->pos[1] + 500.0f, obj->pos[2] };
    float b[3] = { obj->pos[0], obj->pos[1] - 500.0f, obj->pos[2] };
    ActHit hit;
    if (!asb_collision_query_segment(a, b, &hit)) return;

    float drop = obj->pos[1] - hit.point[1];   /* positive = ground is below us */
    if (drop <= OBJ_STEP_HEIGHT) {
        if (fabsf(drop) > 1.0f)
            fprintf(stderr, "[object] ground-snap: '%s' Y %.1f -> %.1f (poly=%d)\n",
                    obj->name[0] ? obj->name : "?", obj->pos[1], hit.point[1], hit.poly_index);
        obj->pos[1] = hit.point[1];
        obj->phys_vel_y = 0.0f;
        return;
    }

    /* Real drop -- fall under gravity instead of snapping instantly. */
    obj->phys_vel_y += OBJ_GRAVITY * dt;
    float new_y = obj->pos[1] - obj->phys_vel_y * dt;
    if (new_y <= hit.point[1]) {
        /* Would overshoot the ground this frame -- landed. */
        fprintf(stderr, "[object] ground-snap: '%s' landed at Y %.1f (poly=%d)\n",
                obj->name[0] ? obj->name : "?", hit.point[1], hit.poly_index);
        obj->pos[1] = hit.point[1];
        obj->phys_vel_y = 0.0f;
    } else {
        obj->pos[1] = new_y;
    }
}

/* Horizontal (wall) collision for `obj`: casts a segment at roughly waist
 * height from its last known unblocked XZ position (obj->phys_last_safe_*,
 * object.h) to its current one via the same act_query_segment used for
 * ground-snapping above.
 *
 * On a hit, slides along the wall instead of stopping dead: projects the
 * XZ movement vector onto the wall's own plane (using the hit polygon's
 * precomputed normal, flattened to XZ since this is a fixed-height
 * horizontal test) and retries that projected movement from the last-safe
 * position. If the slide is itself blocked too (e.g. a corner), falls
 * back to a full stop at the last-safe position -- never lets it clip
 * through geometry either way, just tries the softer response first.
 * No-ops safely if no collision tree is loaded. */
static void objman_horizontal_collision_object(GameObject *obj)
{
    if (!obj->phys_last_safe_valid) {
        obj->phys_last_safe_x = obj->pos[0];
        obj->phys_last_safe_z = obj->pos[2];
        obj->phys_last_safe_valid = 1;
        return;
    }

    float dx = obj->pos[0] - obj->phys_last_safe_x, dz = obj->pos[2] - obj->phys_last_safe_z;
    if (dx*dx + dz*dz < 0.01f) return;   /* hasn't moved meaningfully -- nothing to test */

    float test_y = obj->pos[1] + 100.0f;   /* roughly waist height above its (ground-snapped) feet */
    float a[3] = { obj->phys_last_safe_x, test_y, obj->phys_last_safe_z };
    float b[3] = { obj->pos[0], test_y, obj->pos[2] };
    ActHit hit;
    if (!asb_collision_query_segment(a, b, &hit)) {
        obj->phys_last_safe_x = obj->pos[0];
        obj->phys_last_safe_z = obj->pos[2];
        return;
    }

    float nx = hit.normal[0], nz = hit.normal[2];
    float nlen = sqrtf(nx*nx + nz*nz);
    if (nlen > 1e-4f) {
        nx /= nlen; nz /= nlen;
        float dot = dx*nx + dz*nz;
        float slide_x = dx - dot*nx, slide_z = dz - dot*nz;
        if (slide_x*slide_x + slide_z*slide_z > 0.01f) {
            float new_x = obj->phys_last_safe_x + slide_x, new_z = obj->phys_last_safe_z + slide_z;
            float sb[3] = { new_x, test_y, new_z };
            ActHit slide_hit;
            if (!asb_collision_query_segment(a, sb, &slide_hit)) {
                fprintf(stderr, "[object] horizontal-collision: '%s' sliding along wall to (%.1f,%.1f) (poly=%d)\n",
                        obj->name[0] ? obj->name : "?", new_x, new_z, hit.poly_index);
                obj->pos[0] = new_x;
                obj->pos[2] = new_z;
                obj->phys_last_safe_x = new_x;
                obj->phys_last_safe_z = new_z;
                return;
            }
        }
    }

    fprintf(stderr, "[object] horizontal-collision: '%s' blocked, reverting to (%.1f,%.1f) (poly=%d)\n",
            obj->name[0] ? obj->name : "?", obj->phys_last_safe_x, obj->phys_last_safe_z, hit.poly_index);
    obj->pos[0] = obj->phys_last_safe_x;
    obj->pos[2] = obj->phys_last_safe_z;
}

/* Checks line-of-sight from every other dynamic object (enemies) to the
 * player, logging on state transitions and, while visible, continuously
 * keeping the enemy facing the player -- a small, genuine, observable
 * "watching you" cue, deliberately simpler than the full alert/combat
 * FSM (which needs the still-unmapped 70-case AI subgoal dispatcher, see
 * todo.md's "Enemy combat FSM" row) but real gameplay behavior rather
 * than a pure diagnostic. Ground-truthed from FUN_8c09d03c/FUN_8c09d14c
 * (the DC's stealth/detection check, see todo.md's "systematic sweep
 * 5/10" row) via asb_line_of_sight() / act_query_segment -- the same
 * real .ACT collision query already validated against real geometry by
 * API[218]'s self-test and used for ground-snap/wall-collision above.
 * Tests at roughly chest height (feet Y + 100, matching the wall-
 * collision test height) rather than exactly at each object's origin,
 * since AOB origins are typically at the feet.
 *
 * The face-player yaw isn't guessed: derived directly from the root-
 * transform build a few lines above -- with only rot[1] (yaw) nonzero,
 * local +Z maps to world (sin(rot[1]), 0, cos(rot[1])), so facing world-
 * space direction (dx, 0, dz) needs rot[1] = atan2f(dx, dz). Updated
 * every frame while visible (not just on the transition moment) so the
 * enemy visibly tracks the player as he moves, not a one-shot snap. */
static void objman_check_los_to_player(void)
{
    int player_slot = asb_get_player_slot();
    if (player_slot < 0) return;
    ObjectManager *mgr = objman_get_global();
    if (player_slot >= mgr->count || !mgr->slots[player_slot]) return;
    GameObject *player = mgr->slots[player_slot];

    float player_pos[3] = { player->pos[0], player->pos[1] + 100.0f, player->pos[2] };

    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (obj == player) continue;
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (obj->flags & OBJ_FLAG_STATIC) continue;
        if (!obj->aob_model || obj->aob_model->node_count == 0) continue;

        float obj_pos[3] = { obj->pos[0], obj->pos[1] + 100.0f, obj->pos[2] };
        uint8_t visible = asb_line_of_sight(obj_pos, player_pos) ? 1 : 0;
        if (visible != obj->phys_had_los_to_player) {
            fprintf(stderr, "[object] line-of-sight: '%s' %s see the player\n",
                    obj->name[0] ? obj->name : "?", visible ? "can now" : "can no longer");
            obj->phys_had_los_to_player = visible;
            /* Play a "LOOKAROUND" clip on newly-gained sight, if this
             * object's loaded clip set has one -- a genuine, ground-
             * truthed "notices you" animation (FAT_LOOKAROUND.AOA etc.
             * really exist in the game's own enemy animation set,
             * confirmed present alongside the spawned PUBERTBIKER's other
             * FAT_*.AOA clips, see api_368/spawn_npc_at) rather than just
             * a bare rotation snap. Matched by substring since the exact
             * stored clip-name convention (with or without the "FAT_"/
             * "NORMAL_" prefix) isn't confirmed -- mirrors the existing
             * RUN-clip lookup convention in game_main.c, just looser. */
            if (visible && obj->anim) {
                for (int ci = 0; ci < obj->anim->clip_count; ci++) {
                    if (strcasestr(obj->anim->clips[ci].name, "LOOKAROUND")) {
                        obj_blend_to_clip(obj, ci);
                        break;
                    }
                }
            } else if (obj->anim) {
                /* Lost sight -- return to idle (clip 0, the same "load
                 * FAT_STAND as clip 0" convention api_368/spawn_npc_at
                 * already establishes for every spawned enemy). Without
                 * this the enemy would stay frozen in the LOOKAROUND pose
                 * forever after a single detection, even long after
                 * losing sight of the player. */
                obj_blend_to_clip(obj, 0);
            }
        }
        if (visible) {
            float dx = player->pos[0] - obj->pos[0];
            float dz = player->pos[2] - obj->pos[2];
            if (dx*dx + dz*dz > 1.0f)
                obj->rot[1] = atan2f(dx, dz);
        }
    }
}

static void obj_render_opaque_skinned(GameObject *obj)
{
    AOBModel *model = obj->aob_model;
    if (!model || model->vertex_count == 0) return;
    if (model->node_count == 0) { aob_render(model); return; }

    float identity[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };

    int base_ctx = kmyGetRenderContext();
    for (int si = 0; si < model->surface_count; si++) {
        if (!model->surf_visible[si]) continue;
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = model->surf_vram[si];
        { int amode = model->surf_has_alpha[si];
          kmySetRenderContext(amode == 2 ? HH_CTX_PUNCHTHROUGH : amode == 1 ? HH_CTX_TRANS0 : base_ctx); }
        uint32_t raw_argb = model->surf_argb[si];
        uint32_t surf_fallback = vram ? 0xFFFFFFFF : (raw_argb ? raw_argb : 0xFFFFFFFF);

        if (idx_count < 3 && si == model->surface_count - 1) {
            idx_start = 0;
            idx_count = model->index_count;
        }
        if (idx_count < 3) continue;

        int bone = model->surf_bone[si];
        int bni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bone] : -1;
        const float *m = (bni >= 0 && bni < model->node_count)
                       ? model->nodes[bni].world_matrix : identity;

        int idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        int n_strips = model->surf_strip_count[si];
        int strip_count_eff = (n_strips > 0) ? n_strips : 1;
        int idx = idx_start;

        for (int s = 0; s < strip_count_eff && idx < idx_end; s++) {
            int slen = (n_strips > 0) ? (int)model->surf_strip_lens[si][s] : idx_count;

            uint32_t header[8] = {0};
            if (vram) header[0] = (1 << 3);
            kmStartStrip(NULL, header);

            int submitted = 0;
            for (int k = 0; k < slen && idx < idx_end && submitted < 8192; k++, idx++) {
                int vi = model->indices[idx];
                if (vi < 0 || vi >= model->vertex_count) continue;

                float bx = model->vertices[vi].x;
                float by = model->vertices[vi].y;
                float bz = model->vertices[vi].z;
                float tx, ty, tz;

                const AOBVertexBone *vb = &model->vert_bones[vi];
                if (vb->count > 0) {
                    tx = 0; ty = 0; tz = 0;
                    for (int j = 0; j < vb->count && j < AOB_MAX_BONE_INFLUENCES; j++) {
                        uint16_t slot = vb->indices[j];
                        float w = vb->weights[j];
                        int ni = (slot < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[slot] : -1;
                        /* Unmapped slot: use surface bone (m) as fallback, not identity */
                        const float *bm = (ni >= 0 && ni < model->node_count)
                                        ? model->nodes[ni].world_matrix : m;
                        tx += w * (bm[0]*bx + bm[4]*by + bm[8]*bz + bm[3]);
                        ty += w * (bm[1]*bx + bm[5]*by + bm[9]*bz + bm[7]);
                        tz += w * (bm[2]*bx + bm[6]*by + bm[10]*bz + bm[11]);
                    }
                } else {
                    tx = m[0]*bx + m[4]*by + m[8]*bz + m[3];
                    ty = m[1]*bx + m[5]*by + m[9]*bz + m[7];
                    tz = m[2]*bx + m[6]*by + m[10]*bz + m[11];
                }

                float u = 0, v = 0;
                int uv_abs = model->has_explicit_uvs
                    ? model->surf_uv_start[si] + model->uv_indices[idx]
                    : model->surf_uv_start[si] + (idx - idx_start);
                if (uv_abs < model->uv_count) { u = model->uvs[uv_abs].u; v = model->uvs[uv_abs].v; }
                uint32_t vcol = (vi < AOB_MAX_VERTICES) ? model->vert_argb[vi] : 0;
                if (!vcol) vcol = surf_fallback;
                kmySubmitVertex(tx, ty, tz, u, v,
                    (vcol >> 16) & 0xFF, (vcol >> 8) & 0xFF, vcol & 0xFF, (vcol >> 24) & 0xFF);
                submitted++;
            }

            if (submitted >= 3) {
                uint32_t sd[8];
                memset(sd, 0, sizeof(sd));
                sd[2] = 0x00200000; sd[7] = vram;
                kmChangeStripTextureSurface(NULL, 0, sd);
                kmContinuePass(NULL);
            }
        }
    }
    kmySetRenderContext(base_ctx);
}

void obj_render(GameObject *obj)
{
    if (!(obj->flags & OBJ_FLAG_VISIBLE)) return;
    if (!(obj->flags & OBJ_FLAG_ACTIVE)) return;
    if (obj->render_mode == 2) return;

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

    float mat[16] = {0};

    if (obj->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
        /* Convert 3×4 row-major world_matrix to 4×4 column-major for aob_render_with_matrix.
           Row-major tx = r[0]*x + r[1]*y + r[2]*z + r[3] maps to column-major coefficients:
           mat[0]=r[0], mat[4]=r[1], mat[8]=r[2],   mat[12]=r[3]  (X row)
           mat[1]=r[4], mat[5]=r[5], mat[9]=r[6],   mat[13]=r[7]  (Y row)
           mat[2]=r[8], mat[6]=r[9], mat[10]=r[10], mat[14]=r[11] (Z row) */
        const float *r = obj->world_matrix;
        mat[0]  = r[0];  mat[4]  = r[1];  mat[8]  = r[2];  mat[12] = r[3];
        mat[1]  = r[4];  mat[5]  = r[5];  mat[9]  = r[6];  mat[13] = r[7];
        mat[2]  = r[8];  mat[6]  = r[9];  mat[10] = r[10]; mat[14] = r[11];
        mat[15] = 1.0f;
        switch (obj->draw_type) {
        case OBJ_DRAW_OPAQUE:
        case OBJ_DRAW_PUNCHTHROUGH:
            if (obj->aob_model)
                aob_render_with_matrix(obj->aob_model, mat);
            break;
        default:
            break;
        }
        return;
    }

    float s = (obj->scale != 0.0f) ? obj->scale : 1.0f;

    if (obj->flags & OBJ_FLAG_BILLBOARD) {
        /* Spherical billboard: cancel view rotation, keep world position.
           Read current modelview matrix rows to get camera axes in world space:
             row 0 → camera right  = (mv[0], mv[4], mv[8])
             row 1 → camera up     = (mv[1], mv[5], mv[9])
             row 2 → camera back   = (mv[2], mv[6], mv[10])
           Set local X/Y/Z to right/up/back respectively. */
        float mv[16];
        glGetFloatv(GL_MODELVIEW_MATRIX, mv);
        mat[0]  = mv[0]*s;  mat[1]  = mv[4]*s;  mat[2]  = mv[8]*s;
        mat[4]  = mv[1]*s;  mat[5]  = mv[5]*s;  mat[6]  = mv[9]*s;
        mat[8]  = mv[2]*s;  mat[9]  = mv[6]*s;  mat[10] = mv[10]*s;
        mat[12] = obj->pos[0];
        mat[13] = obj->pos[1];
        mat[14] = obj->pos[2];
        mat[15] = 1.0f;
    } else {
        // Build local-to-world matrix: translate * rotateZ * rotateY * rotateX * scale
        float cx = cosf(obj->rot[2]), sx = sinf(obj->rot[2]);
        float cy = cosf(obj->rot[1]), sy = sinf(obj->rot[1]);
        float cz = cosf(obj->rot[0]), sz = sinf(obj->rot[0]);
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
    }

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
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (obj->draw_type == OBJ_DRAW_OPAQUE || obj->draw_type == OBJ_DRAW_PUNCHTHROUGH)
            obj_render(obj);
    }
    // Second pass: transparent (back-to-front)
    kmySetRenderContext(HH_CTX_TRANS0);
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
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
