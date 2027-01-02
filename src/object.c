#include "hero_hand.h"
#include "deck_boss.h"
#include "object.h"
#include "acm_play.h"
#include "enemy_freeze.h"   /* (1553) */
#include "hero_fall.h"
#include "hero_roll.h"
#include "hero_body.h"
#include "hero_action.h"
#include "asw_loader.h"
#include "head_look.h"
#include "bike.h"
#include "hero_aim_pose.h"
#include "morph_anim.h"
#include "camera.h"
#include "memory.h"
#include "kamui2.h"
#include "object_type.h"
#include "ahf_manager.h"
#include "asb_vm.h"
#include "lighting.h"
#include "asb_level.h"
#include "crate_push.h"
#include "spider_pool.h"
#include "shadow_volume.h"
#include "pose_root.h"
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
        /* (409) Ein geteiltes Modell gehoert dem Zielobjekt des LODO-
         * Verweises, nicht diesem hier -- zweimal freigeben waere ein
         * Absturz beim Levelwechsel. */
        if (obj->aob_model) {
            /* (554) Auch die Morphreihen -- sie liegen seit dem Umbau auf
             * dem Heap und haengen nicht mehr in der Struktur. */
            if (!obj->model_shared) { aob_morph_free(obj->aob_model); free(obj->aob_model); }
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
    if (obj->aob_model && !obj->model_shared) free(obj->aob_model);   /* (409) */
    mem_free(obj);
}

GameObject *objman_get(const ObjectManager *mgr, int idx)
{
    if (idx < 0 || idx >= mgr->count) return NULL;
    return mgr->slots[idx];
}

static GameObject *s_auto[1024]; static const void *s_auto_anim[1024]; static int s_auto_n;   /* HH_AUTO_ANIM_TRACE */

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
        if (obj->anim && getenv("HH_AUTO_ANIM_TRACE")) {
            fprintf(stderr, "[auto-anim] objman '%s' <- %s\n", obj->name, anim_path);
            if (s_auto_n < (int)(sizeof(s_auto)/sizeof(s_auto[0]))) { s_auto[s_auto_n] = obj; s_auto_anim[s_auto_n++] = obj->anim; }
        }
    }

    /* Und die dritte Klammerart: der Vertex-Morph (todo.md 548). Sie steht
     * NEBEN der Skelettanimation, nicht statt ihr -- eine Palme hat keine
     * Knochen, `BEATEN_GREYWOLF_BODY` beides. */
    morph_anim_attach(obj, aob_path);

    /* (877) FUN_8c09934a ruft auf seinem Erfolgsweg FUN_8c0559ae: die
     * Lichtsaetze des Modells kommen mit dem Objekt in die Lichttabelle. */
    asb_static_lights_register_object(obj);

    return obj;
}

// ─── Animation helpers ──────────────────────────────────────────────────────

/* Build a 3x3 rotation block from a keyframe's quaternion, in place inside a
 * 3x4 local matrix. Translation (m[3]/m[7]/m[11]) is deliberately left
 * UNTOUCHED -- ground truth (2026-07-15, see aoa_loader.c's aoa_parse()
 * header comment and parse_angl_channel()'s doc comment) found that .AOA's
 * ANGL tag carries NO per-bone translation channel at all, just 4
 * quaternion-component channels; AoaBoneKeyframe.tx/ty/tz are always 0 for
 * ANGL-sourced keyframes. Writing them into the matrix would zero out the
 * bone's bind-pose 3DTM translation (its length/offset from its parent),
 * destroying bone proportions exactly like the old code's garbage-decoded
 * 48-byte-record tx/ty/tz used to (see AGENTS.md's "ANGL keyframe format"
 * section for the full writeup and the visual "worse than bind pose"
 * regression that fix resolved). Applied uniformly to .AIA (IANI) keyframes
 * too, even though a couple of IANI's own unverified sub-format guesses do
 * populate tx/ty/tz: the same "child bone translation stays at bind pose"
 * invariant is a property of the skeletal rig, not of which container
 * format supplied the rotation, and IANI's translation values were never
 * Ghidra-confirmed either. */
#include "hero_gait.h"
static void kf_to_matrix(float *m, const AoaBoneKeyframe *kf)
{
    float x = kf->qx, y = kf->qy, z = kf->qz, w = kf->qw;
    float xx = x*x, yy = y*y, zz = z*z;
    float xy = x*y, xz = x*z, yz = y*z;
    float wx = w*x, wy = w*y, wz = w*z;
    m[0] = 1 - 2*(yy + zz);
    m[1] = 2*(xy - wz);
    m[2] = 2*(xz + wy);
    m[4] = 2*(xy + wz);
    m[5] = 1 - 2*(xx + zz);
    m[6] = 2*(yz - wx);
    m[8] = 2*(xz - wy);
    m[9] = 2*(yz + wx);
    m[10] = 1 - 2*(xx + yy);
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
    obj->anim_rate = 0.0f;                          /* (1700) */
    obj->anim_playing = 1;
    obj->anim_reverse = 0;
}

void obj_append_anim_clip(GameObject *obj, const char *aoa_path)
{
    if (!obj || !aoa_path) return;
    if (!obj->anim) {
        obj->anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
        if (!obj->anim) return;
    }
    aoa_append_clip_from_path(obj->anim, aoa_path);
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
    obj->blend_dur       = 0.0f;                    /* (1115) callers set it after */
    obj->anim_clip   = clip_idx;
    obj->anim_time   = 0.0f;
    obj->anim_rate   = 0.0f;                        /* (1700) */
    obj->anim_playing = 1;
    obj->anim_reverse = 0;
}

// Advance animation by dt seconds and apply keyframes to bone hierarchy.
// Returns 1 if animation is still playing, 0 if finished/not playing.
int obj_update_anim(GameObject *obj, float dt)
{
    if (!obj->anim_playing || !obj->anim || !obj->aob_model) return 0;
    if (s_auto_n) {   /* HH_AUTO_ANIM_TRACE: laeuft ein automatisch geladener Clip? */
        for (int k = 0; k < s_auto_n; k++)
            if (s_auto[k] == obj && s_auto_anim[k] == obj->anim) {
                fprintf(stderr, "[auto-anim] SPIELT: '%s' t=%.2f\n", obj->name, obj->anim_time);
                s_auto[k] = NULL;
            }
    }
    if (obj->anim_clip >= obj->anim->clip_count) return 0;

    AoaClip *clip = &obj->anim->clips[obj->anim_clip];
    AOBModel *model = obj->aob_model;

    if (clip->frame_count <= 0 || clip->bone_count <= 0 || !clip->keyframes)
        return 0;

    float blend_dt = dt;                   /* (1411) die Blende laeuft auch eingefroren weiter */
    if (obj->anim_frozen) dt = 0.0f;       /* (772) obj+0x1e2, enemy_freeze.h */
    {   /* (1411) Rolle und Hocke frieren das Objekt ein und setzen das Bild
         * selbst; mit dt = 0 blieb die Blende bei 0 stehen und zeigte bis zum
         * Ende den ALTEN Clip -- kein Zwischenzustand, dann ein Sprung.
         * HH_FROZEN_BLEND_OLD=1 = alt. */
        static int fb_old = -1;
        if (fb_old < 0) { const char *e = getenv("HH_FROZEN_BLEND_OLD"); fb_old = (e && e[0] == '1'); }
        if (fb_old) blend_dt = dt;
    }
    if (obj->anim_rate > 0.0f) dt *= obj->anim_rate;   /* (1700) */
    float prev_anim_time = obj->anim_time;
    obj->anim_time += dt;
    float frame_float = obj->anim_time * clip->fps;
    int frame_a = (int)frame_float;
    int frame_b = frame_a + 1;
    float frac = frame_float - frame_a;

    // Loop animation -- or, for a one-shot (642), hold the last frame and
    // stop advancing; the pose buffer keeps what this last update computed.
    if (frame_a >= clip->frame_count) {
        if (obj->anim_once) {
            frame_a = clip->frame_count - 1;
            frame_b = frame_a;
            obj->anim_time = (clip->fps > 0) ? (float)frame_a / (float)clip->fps : 0.0f;   /* (698) was an int division: 79/30 = 2 -> the held frame jumped back to 60 */
            obj->anim_playing = 0;
        } else {
            frame_a = 0;
            frame_b = 1;
            obj->anim_time = 0;
        }
    }
    if (frame_b >= clip->frame_count) frame_b = frame_a;
    /* (959) FUN_8c07eb2c's 6th argument (aiobj+0x128, set by FUN_8c0fb460):
     * frame = count - 1 - frame, and FUN_8c0a7a48 negates the root motion.
     * The DC's right roll is CROUCH_ROLL_LEFT played backwards. */
    if (obj->anim_reverse) {
        frame_a = clip->frame_count - 1 - frame_a;
        frame_b = clip->frame_count - 1 - frame_b;
    }

    /* (600) Der Knochenindex eines Clips ist ein SLOT, kein Knotenindex --
     * `aob_anim_node_for_slot()` traegt die Begruendung. Die Klemmung geht
     * deshalb NICHT mehr gegen die Knotenzahl: ein Slot ohne Knoten wird
     * unten uebersprungen. */
    int bone_count = clip->bone_count;

    /* Advance and clamp blend progress */
    int blending = (obj->blend_alpha < 1.0f &&
                    obj->blend_prev_clip >= 0 &&
                    obj->blend_prev_clip < obj->anim->clip_count);
    if (blending) {
        obj->blend_alpha += blend_dt / (obj->blend_dur > 0.0f ? obj->blend_dur : ANIM_BLEND_DURATION);   /* (1115) */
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

        {
            int ni = aob_anim_node_for_slot(model, bi);
            if (ni < 0) continue;
            /* (717) the hero's head look: bone slot 6 gets the extra
             * pitch/yaw (FUN_8c1112a0) -- head_look.c decides whether
             * this object is the player */
            /* (794) the hero's weapon layer, slots 0..14 (FUN_8c10fc30) */
            bike_rider_bone(obj, bi, &interp.qx, &interp.qy, &interp.qz, &interp.qw);   /* (912) */
            hero_gait_bone(obj, bi, &interp.qx, &interp.qy, &interp.qz, &interp.qw);   /* (1849) */
            hero_aim_pose_bone(obj, bi, &interp.qx, &interp.qy, &interp.qz, &interp.qw);
            asb_enemy_pose_bone(obj, bi, &interp.qx, &interp.qy, &interp.qz, &interp.qw);   /* (1101) */
            {   /* (1997) riding, slot 6 is the bike pose and nothing else: equal to
                 * the .AIA to 0.000 in the savestate, the bike tick
                 * 0x8c0f8a74 writes every slot. HH_BIKE_HEAD_LOOK=1 = alt. */
                static int bh = -1;
                if (bh < 0) { const char *e = getenv("HH_BIKE_HEAD_LOOK"); bh = e && e[0] == '1'; }
                if (bh || !bike_ridden_by(obj))
                    head_look_bone_rotation(obj, bi, &interp.qx, &interp.qy, &interp.qz, &interp.qw);
            }
            {   /* HH_HERO_BONE_TRACE=<deg>: hero bones that turn more than that between two drawn frames */
                static float lim = -1.0f, lq[32][4]; static unsigned lf[32];
                if (lim < 0.0f) { const char *e = getenv("HH_HERO_BONE_TRACE"); lim = e ? (float)atof(e) : 0.0f; }
                if (lim > 0.0f && bi < 32 && asb_get_player_slot() >= 0 &&
                    objman_get(objman_get_global(), asb_get_player_slot()) == obj) {
                    float d = fabsf(lq[bi][0]*interp.qx + lq[bi][1]*interp.qy + lq[bi][2]*interp.qz + lq[bi][3]*interp.qw);
                    float an = 2.0f * acosf(d > 1.0f ? 1.0f : d) * 57.29578f;
                    if (lf[bi] && an > lim) fprintf(stderr, "[heldenknochen] Bild %u Knochen %d um %.1f Grad\n", (unsigned)kmyGetFrameCount(), bi, an);
                    lq[bi][0] = interp.qx; lq[bi][1] = interp.qy; lq[bi][2] = interp.qz; lq[bi][3] = interp.qw; lf[bi] = 1;
                }
            }
            kf_to_matrix(model->nodes[ni].local_matrix, &interp);
            /* (1231) APOS YES_ clips carry one position track per bone, and
             * the ROM pose builder FUN_8c0ca488 puts track k into bone k's
             * translation for 0 < k < slot count (0x8c0ca544..0x8c0ca592,
             * matrix +12/+28/+44 = m[3]/m[7]/m[11]).  Only these clips: for
             * the usual POS2 (2 slots) slot 1 is the constant bind offset.
             * Debris of DSO_BARREL_EXPLOSION / FX_WOODBOX* / glass breaks.
             * HH_AOA_APOS=0 = old (rotation only). */
            if (clip->pos_tracks && clip->pos_slot_count > 2 && bi >= 1 && bi < clip->pos_slot_count) {
                const float *pt = clip->pos_tracks;
                int fc = clip->frame_count;
                float *lm = model->nodes[ni].local_matrix;
                for (int ax = 0; ax < 3; ax++) {
                    float va = pt[((size_t)bi * 3 + ax) * fc + frame_a], vb = pt[((size_t)bi * 3 + ax) * fc + frame_b];
                    lm[ax == 0 ? 3 : ax == 1 ? 7 : 11] = va + frac * (vb - va);
                }
                if (getenv("HH_AOA_APOS_TRACE")) {
                    static char seen[16][64]; static int ns = 0; int known = 0;
                    for (int q = 0; q < ns; q++) if (!strcmp(seen[q], clip->name)) known = 1;
                    if (!known && ns < 16) { snprintf(seen[ns++], 64, "%s", clip->name);
                        fprintf(stderr, "[apos] Spielbild %u: '%s' Objekt '%s': %d Knochenspuren, Knochen %d Bild %d -> (%.1f, %.1f, %.1f)\n", kmyGetFrameCount(),
                                clip->name, obj->name, clip->pos_slot_count, bi, frame_a, lm[3], lm[7], lm[11]); }
                }
            }
            /* (1129) The DC's object origin is the HIP: feet = position -
             * HGT_ of the clip frame (FUN_8c0ff994 0x8c0ffa66, (1058)), the
             * root bone hangs at the origin.  The port keeps the position at
             * the feet and took the hip height from the model's root node --
             * right for Jack (99.1 against HGT_ 98.0), the Swat, guards and
             * dockworkers (101-102 against FODDER's 102), but the twelve
             * biker models carry 19.9 or 33.2 there, and on the NORMAL / FAT
             * clips (HGT_ ~98) they stood knee-deep in every HQ level.  The
             * root node's height is now the clip's HGT_ (blended like the
             * rotation).  Only for the human rigs (23 bones): props carry
             * HGT_ too, with their root at 0 (MESS_FAN04 389, CAPTAIN_LOCKER
             * 458, GATEBOM_BA -96) -- there it is not a hip height.
             * HH_ROOT_HGT=0 = alt. */
            if (bi == 0 && model->nodes[ni].parent < 0 && clip->height_track && clip->bone_count >= 20) {
                static int hon = -1;
                if (hon < 0) { const char *he = getenv("HH_ROOT_HGT"); hon = !(he && he[0] == '0'); }
                float h = clip->height_track[frame_a] + frac * (clip->height_track[frame_b] - clip->height_track[frame_a]);
                h -= crate_push_clip_rise(obj, obj->anim_clip);                  /* (1698) */
                h = asb_enemy_gait_hip(obj, h);                                  /* (1700) */
                h = hero_gait_hip(obj, h);                                       /* (1849) */
                if (blending && old_clip && old_clip->height_track && old_clip->frame_count > 0) {
                    int of = (int)(obj->blend_prev_time * (float)(old_clip->fps > 0 ? old_clip->fps : 30));
                    of %= old_clip->frame_count; if (of < 0) of += old_clip->frame_count;
                    float oh = old_clip->height_track[of] - crate_push_clip_rise(obj, obj->blend_prev_clip);
                    h = oh + obj->blend_alpha * (h - oh);
                }
                h = hero_roll_hip(obj, h);                                       /* (1953) over the blend, like the bones */
                /* (1200) Cutscene clips carry HGT_ as an ABSOLUTE world height:
                 * CUTY_JACK_1 (Angelas_CutY) has 640.5 = villa floor 542 + hip
                 * 98.5, and the hip went to 542 + 640.5 = 1182 -- Jack floated
                 * 540 units up.  The DC hangs the root at the origin and uses
                 * HGT_ only for the feet, so a value no hip-above-feet can be
                 * (> 250 or < 0; humans 98-102, bikers 20-33, Adam 155) is
                 * taken as the hip's world height.  HH_HGT_ABS=0 = alt. */
                static int habs = -1;
                if (habs < 0) { const char *ha = getenv("HH_HGT_ABS"); habs = !(ha && ha[0] == '0'); }
                float hip_b;
                if (acm_actor_hip_base(obj, &hip_b)) {     /* (1697) a figure posed by the running scene */
                    h = clip->height_track[frame_a] + frac * (clip->height_track[frame_b] - clip->height_track[frame_a]);
                    if (hon) model->nodes[ni].local_matrix[7] = h + hip_b - obj->pos[1];
                    continue;
                }
                if (habs && (h > 250.0f || h < 0.0f)) h -= obj->pos[1];
                /* (1956) the roll's lowest frame has 9.9: left out, the hip kept the
                 * frame before (20.2) and he hung 10 units over the ground */
                if (hon && (h > 10.0f || (h > 0.0f && hero_roll_active()))) model->nodes[ni].local_matrix[7] = h;
                {   /* HH_HERO_CLIP_TRACE=1: the hero's clip, frame and hip height, every drawn change */
                    static int ct = -1; static float lh = -1.0f; static int lc = -1;
                    if (ct < 0) ct = getenv("HH_HERO_CLIP_TRACE") != NULL;
                    if (ct && asb_get_player_slot() >= 0 && objman_get(objman_get_global(), asb_get_player_slot()) == obj &&
                        (obj->anim_clip != lc || fabsf(h - lh) > 4.0f)) {
                        fprintf(stderr, "[heldenclip] Bild %u %s Bild %d (alt %d, Blende %.2f, eingefroren %d) Huefte %.1f y %.1f\n",
                                (unsigned)kmyGetFrameCount(), clip->name, frame_a, obj->blend_prev_clip, obj->blend_alpha, obj->anim_frozen, h, obj->pos[1]);
                        lc = obj->anim_clip; lh = h;
                    }
                }
            }
        }
    }

    /* Root motion (POSI/POS2, clip->pos_tracks) is parsed (see
     * docs/formats.md's "AOA/AIA" section) but deliberately NOT applied
     * here. Tried applying slot 0's channels 0/2 as an X/Z world-position
     * delta (assuming an X,Y,Z channel order matching IANI's own confirmed
     * world-XYZ preamble) and it does not hold up: dumping WALK.AOA's real
     * slot-0 values shows channel 0 is tiny noise (+-0.03, far too small to
     * be a meaningful per-frame walking distance), channel 1 oscillates
     * smoothly between -0.89 and +0.89 over exactly one gait cycle (much
     * more consistent with a heading/lean/direction component than a
     * position), and channel 2 sits nearly constant around -4.0. None of
     * the three looks like an accumulating forward-distance curve. The
     * byte LAYOUT is still solid (RLE decode, same shared decoder as
     * ANGL); the semantic assumption "channel order is X,Y,Z position"
     * is what's now shown to be wrong, not just unconfirmed. Left
     * unapplied rather than shipping a channel mapping known to not work --
     * see AGENTS.md/todo.md for this finding and the two plausible next
     * steps (find the real per-channel semantics via Ghidra, or fall back
     * to a simple name-heuristic constant-speed nudge while WALK/RUN clips
     * play, matching how player movement already works via WASD input). */
    (void)prev_anim_time;

    return 1;
}

// mul_3x4: compose in ROW-VECTOR order -- `a` applied first, `b` second, so
// v' = (v x a) x b.  For the bone hierarchy: world = local (x) parent_world.
// Must stay byte-for-byte identical to aob_loader.c's copy (and
// game_main.c's browser_mul_3x4); see aob_loader.c for the full derivation
// of why this is row-vector and not the transposed column-vector form that
// used to be here.
static void mul_3x4(float out[12], const float a[12], const float b[12])
{
    out[0]  = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1]  = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2]  = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[4]  = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5]  = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6]  = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    out[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    out[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    out[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
}

/* (1641) Menuevorschau (FUN_8c087354, Pausenmenue STAT): die Pose des
 * laufenden Clips zur Zeit t, im MODELLraum (Wurzel = Einheit), in
 * nodes[].world_matrix und bone_table.  Der Aufrufer sichert und setzt
 * diese beiden zurueck; die Animationsfelder setzt die Funktion selbst
 * zurueck.  t wird auf die Cliplaenge umgebrochen.  1 = gelungen. */
int obj_pose_model_space(GameObject *obj, float t)
{
    if (!obj || !obj->anim || !obj->aob_model || obj->aob_model->node_count == 0) return 0;
    if (obj->anim_clip < 0 || obj->anim_clip >= obj->anim->clip_count) return 0;
    const AoaClip *clip = &obj->anim->clips[obj->anim_clip];
    if (clip->fps <= 0 || clip->frame_count <= 1) return 0;
    float len = (float)(clip->frame_count - 1) / (float)clip->fps;
    if (len <= 0.0f) return 0;
    t = fmodf(t, len); if (t < 0.0f) t += len;
    float sv_t = obj->anim_time, sv_ba = obj->blend_alpha;
    int sv_play = obj->anim_playing; uint8_t sv_fr = obj->anim_frozen;
    obj->anim_time = t; obj->blend_alpha = 1.0f; obj->anim_playing = 1; obj->anim_frozen = 0;
    int ok = obj_update_anim(obj, 0.0f);
    obj->anim_time = sv_t; obj->blend_alpha = sv_ba; obj->anim_playing = sv_play; obj->anim_frozen = sv_fr;
    if (!ok) return 0;
    AOBModel *model = obj->aob_model;
    for (int ni = 0; ni < model->node_count; ni++) {
        AOBNode *n = &model->nodes[ni];
        if (n->parent < 0 || n->parent >= model->node_count) memcpy(n->world_matrix, n->local_matrix, sizeof n->world_matrix);
        else mul_3x4(n->world_matrix, n->local_matrix, model->nodes[n->parent].world_matrix);
    }
    aob_bone_table_sync(model);
    return 1;
}

/* (1622) Der Fahrer folgt dem SITZKNOTEN des Motorrads (Knochenplatz 1),
 * wie der DC dessen Matrix in die Fahrermatrix kopiert (0x8c0f892a..
 * 0x8c0f8a30, siehe (1421)).  Vorher hing Jack starr am Objektursprung: Der
 * Sitz bewegt sich aber mit Federung und Schraeglage (lokale Sitzhoehe 81 ->
 * 65 bei Rolle 0,41, 110 im Wheelie), Jack schwebte in Rechts- und hing in
 * Linkskurven seitlich herunter.  `root` kommt mit dem bisherigen Ergebnis
 * (Objektmatrix + Sitzversatz) herein; C = root0 * inv(sitz0) wird beim
 * ersten Aufruf festgehalten (Motorrad in Ruhe), danach root = C * sitz.
 * VORGABE AUS (kein sichtbarer Gewinn gemessen); HH_BIKE_SEAT_FOLLOW=2 = an; (1968) sonst der Rahmen. */
static void inv_3x4(float o[12], const float m[12])
{
    o[0] = m[0]; o[1] = m[4]; o[2] = m[8];
    o[4] = m[1]; o[5] = m[5]; o[6] = m[9];
    o[8] = m[2]; o[9] = m[6]; o[10] = m[10];
    o[3]  = -(m[3] * m[0] + m[7] * m[1] + m[11] * m[2]);
    o[7]  = -(m[3] * m[4] + m[7] * m[5] + m[11] * m[6]);
    o[11] = -(m[3] * m[8] + m[7] * m[9] + m[11] * m[10]);
}
/* (1968) the rider rides in the bike BODY's frame: its pitch and its height
 * over the spring line, turned about the body's cross axis.  Roll and heading
 * are already in `root`; the steered handle node ((1622), =2) threw Jack
 * sideways off the seat in a bend.  HH_BIKE_SEAT_FOLLOW=0 = alt. */
static void bk_euler(float m[12], float a, float b, float c);
static int rider_follow_body(const GameObject *rider, float root[12])
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_SEAT_FOLLOW"); on = !(e && (e[0] == '0' || e[0] == '2')); }
    if (!on) return 0;
    const GameObject *bike = bike_ridden_by(rider);
    if (!bike) return 1;
    float X[12], Y[12], Yi[12], a[12], b[12];
    bk_euler(X, bike->rot[0], 0.0f, 0.0f); bk_euler(Y, 0.0f, bike->rot[1], 0.0f);
    X[3] = X[7] = X[11] = Y[3] = Y[7] = Y[11] = 0.0f;
    inv_3x4(Yi, Y);
    memcpy(a, root, sizeof a);
    a[3] -= rider->pos[0]; a[7] -= rider->pos[1]; a[11] -= rider->pos[2];
    mul_3x4(b, a, Yi); mul_3x4(a, b, X); mul_3x4(b, a, Y);
    b[3] += bike->pos[0]; b[7] += bike->pos[1]; b[11] += bike->pos[2];
    memcpy(root, b, sizeof b);
    return 1;
}
static void rider_follow_seat(const GameObject *rider, float root[12])
{
    if (rider_follow_body(rider, root)) return;
    static int on = -1; static int have = 0; static float C[12]; static const GameObject *cb = NULL;
    if (on < 0) { const char *e = getenv("HH_BIKE_SEAT_FOLLOW"); on = (e && e[0] == '2'); }
    if (!on) return;
    const GameObject *bike = bike_ridden_by(rider);
    if (!bike || !bike->aob_model) return;
    const AOBModel *bm = bike->aob_model;
    int sn = bm->slot_to_node[1];
    if (sn < 0 || sn >= bm->node_count) return;
    /* Sitz = Knotenkette (lokal, aktuelle Pose) x AKTUELLE Motorradmatrix --
     * die world_matrix der Knoten stammt aus dem vorigen Bild (das Motorrad
     * wird nach dem Fahrer posiert) und liess Jack um einen Bildweg hinterher
     * haengen. */
    float B[12], seatbuf[12], chain[12], tmp[12];
    {   /* dieselbe Wurzelformel wie der Skinned-Weg in obj_update (rot -> root) */
        float sa = sinf(bike->rot[0]), ca = cosf(bike->rot[0]);
        float sb = sinf(bike->rot[1]), cb = cosf(bike->rot[1]);
        float sc = sinf(bike->rot[2]), cc = cosf(bike->rot[2]);
        float sk = bike->scale != 0.0f ? bike->scale : 1.0f;
        B[0] = (cb*cc) * sk;            B[1] = (cb*sc) * sk;            B[2] = (-sb) * sk;     B[3] = bike->pos[0];
        B[4] = (sa*sb*cc - ca*sc) * sk; B[5] = (sa*sb*sc + ca*cc) * sk; B[6] = (sa*cb) * sk;   B[7] = bike->pos[1];
        B[8] = (ca*sb*cc + sa*sc) * sk; B[9] = (ca*sb*sc - sa*cc) * sk; B[10] = (ca*cb) * sk;  B[11] = bike->pos[2];
    }
    memcpy(chain, bm->nodes[sn].local_matrix, sizeof chain);
    for (int ni = bm->nodes[sn].parent, g = 0; ni >= 0 && ni < bm->node_count && g < 32; ni = bm->nodes[ni].parent, g++) {
        mul_3x4(tmp, chain, bm->nodes[ni].local_matrix); memcpy(chain, tmp, sizeof chain);
    }
    mul_3x4(seatbuf, chain, B);
    const float *seat = seatbuf;
    {   /* Sitz muss am Motorrad liegen (sonst stammt die Pose noch vom Ursprung) */
        float dx = seat[3] - bike->pos[0], dy = seat[7] - bike->pos[1], dz = seat[11] - bike->pos[2];
        if (dx * dx + dy * dy + dz * dz > 300.0f * 300.0f) return;
    }
    if (!have || cb != bike) {
        float dx = root[3] - bike->pos[0], dz = root[11] - bike->pos[2];
        if (dx * dx + dz * dz > 300.0f * 300.0f) return;
        if (fabsf(bike->rot[0]) > 0.01f || fabsf(bike->rot[2]) > 0.01f) return;   /* in Ruhe festhalten */
        {   static int wait = 0; if (++wait < 60) return; }   /* erst nach der ersten Animationspose */
        float is[12]; inv_3x4(is, seat);
        mul_3x4(C, root, is);
        have = 1; cb = bike;
        fprintf(stderr, "[bike] (1622) Fahrer folgt dem Sitzknoten: C t (%.1f %.1f %.1f)\n", C[3], C[7], C[11]);
        return;
    }
    mul_3x4(root, C, seat);
}

/* (1312) The bike's wheels and handlebar, the rider tick 0x8c0f7ee8..
 * 0x8c0f8276: FUN_8c09a69c(m, x, y, z) writes the 3x3 of m from the same
 * Euler terms as the object root below (0x8c011434) and leaves the
 * translation; FUN_8c011236(dst, a, b) = mul_3x4 (a first).
 *   wheel_front (bone 3): rot (0, -front, -pi/2)
 *   wheel_rear  (bone 5): rot (pi, rear, 0)
 *   Handle      (bone 1): rot (0, -satz+0x2c, 0) (x) the file's pose
 * Front_fender (2) hangs under Handle, wheel_front under the fender.  The
 * file poses fit: bone 3 = (0, 1.169, -pi/2), bone 5 = (pi, -0.0349, 0).
 * The bases are taken the first time the bike is posed. */
static void bk_euler(float m[12], float a, float b, float c)
{
    float sa = sinf(a), ca = cosf(a), sb = sinf(b), cb = cosf(b), sc = sinf(c), cc = cosf(c);
    m[0] = cb * cc;                m[1] = cb * sc;                m[2] = -sb;
    m[4] = sa * sb * cc - ca * sc; m[5] = sa * sb * sc + ca * cc; m[6] = sa * cb;
    m[8] = ca * sb * cc + sa * sc; m[9] = ca * sb * sc - sa * cc; m[10] = ca * cb;
}

static const AOBModel *g_bk_base_of;
static float g_bk_base[6][12];

/* (1968) the two axles in the bike's own space with the springs at kf/kr:
 * node 3 under 2 under 1, node 5 under 4, all under 0 -- what FUN_8c0f8d9c
 * reads with FUN_8c0f9588(.., 3) from the unpitched matrix.  y up, d = along. */
int bike_axles(const GameObject *obj, float kf, float kr, float *yf, float *df, float *yr, float *dr)
{
    const AOBModel *m = obj ? obj->aob_model : NULL;
    if (!m || m != g_bk_base_of) return 0;
    float L[6][12], a[12], b[12];
    for (int k = 0; k < 6; k++) {
        int ni = aob_anim_node_for_slot(m, k);
        if (ni < 0) return 0;
        memcpy(L[k], m->nodes[ni].local_matrix, sizeof L[k]);
    }
    L[2][7] = g_bk_base[2][7] + 9.68f - 19.36f * kf;
    bk_euler(L[4], 0.0f, -0.13962634f + 0.31415927f * kr + 1.5271630f, 1.5707963f);
    mul_3x4(a, L[3], L[2]); mul_3x4(b, a, L[1]); mul_3x4(a, b, L[0]);
    *yf = a[7]; *df = sqrtf(a[3] * a[3] + a[11] * a[11]);
    mul_3x4(b, L[5], L[4]); mul_3x4(a, b, L[0]);
    *yr = a[7]; *dr = -sqrtf(a[3] * a[3] + a[11] * a[11]);
    return 1;
}

static void bike_pose_nodes(GameObject *obj, AOBModel *model, float af, float ar, float ln)
{
#define base_of g_bk_base_of
#define base    g_bk_base
    int ni[6];
    for (int k = 0; k < 6; k++) ni[k] = aob_anim_node_for_slot(model, k);
    if (base_of != model) {
        for (int k = 0; k < 6; k++) if (ni[k] >= 0) memcpy(base[k], model->nodes[ni[k]].local_matrix, sizeof base[k]);
        base_of = model;
        if (getenv("HH_BIKE_POSE_TRACE"))
            fprintf(stderr, "[bike] Posengrundlage '%s': Knochen 1 Zeile1 (%.4f %.4f %.4f), Knochen 3 Zeile0 (%.4f %.4f %.4f)\n",
                    obj->name, base[1][4], base[1][5], base[1][6], base[3][0], base[3][1], base[3][2]);
    }
    float m[12];
    if (ni[3] >= 0) { float *l = model->nodes[ni[3]].local_matrix; bk_euler(l, 0.0f, -af, -1.5707963f); }
    if (ni[5] >= 0) { float *l = model->nodes[ni[5]].local_matrix; bk_euler(l, 3.1415927f, ar, 0.0f); }
    if (ni[1] >= 0) {
        float r[12] = { 0 };
        bk_euler(r, 0.0f, -ln, 0.0f);
        mul_3x4(m, r, base[1]);
        memcpy(model->nodes[ni[1]].local_matrix, m, sizeof m);
    }
    /* (1387) the rider tick 0x8c0f7b52..0x8c0f7be8 ((1314)):
     *   Front_fender (bone 2): m[7] = file pose m[7] + 9.68 - 19.36 * satz+0x64
     *   rear_flap    (bone 4): FUN_8c09a69c(m, 0, S + 1.52716, pi/2),
     *                          S = -0.13963 + 0.31416 * satz+0x68 */
    float kf, kr;
    if (bike_model_susp(obj, &kf, &kr)) {
        if (ni[2] >= 0) model->nodes[ni[2]].local_matrix[7] = base[2][7] + 9.68f - 19.36f * kf;
        if (ni[4] >= 0) bk_euler(model->nodes[ni[4]].local_matrix, 0.0f,
                                 -0.13962634f + 0.31415927f * kr + 1.5271630f, 1.5707963f);
        static int said = 0;
        if (!said++ && getenv("HH_BIKE_POSE_TRACE"))
            fprintf(stderr, "[bike] Federung am Modell: Schutzblech y %+.2f (Datei %.2f), Schwinge %.4f rad, k %.3f/%.3f\n",
                    model->nodes[ni[2] >= 0 ? ni[2] : 0].local_matrix[7] - base[2][7], base[2][7],
                    -0.13962634f + 0.31415927f * kr + 1.5271630f, kf, kr);
    }
#undef base_of
#undef base
}

static void objman_ground_snap_object(GameObject *obj, float dt);
static void snap_scan(void);
static void objman_horizontal_collision_object(GameObject *obj);
static void objman_check_los_to_player(void);

void objman_update_all(ObjectManager *mgr, float dt)
{
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;

        AOBModel *model = obj->aob_model;
        if (!model) continue;
        pose_root_test(obj, i);                            /* (1106) HH_POSE_TEST */

        /* Der Vertex-Morph laeuft VOR den beiden Abbruechen darunter: eine
         * Palme ist statisch und hat keine Knochen, soll sich aber trotzdem
         * biegen (todo.md 548). */
        morph_anim_update(obj, dt);
        if (i == asb_get_player_slot()) hero_hand_tick(obj, dt);   /* (1989) */

        if (model->node_count == 0) continue;

        // Static objects skip per-frame hierarchy update
        if (obj->flags & OBJ_FLAG_STATIC) continue;

        // Apply animation keyframes to bone hierarchy (if animation loaded)
        int animated = obj_update_anim(obj, dt);
        pose_root_tick(obj, i);                            /* (1106) the pose path's root motion */
        float bk_af, bk_ar, bk_ln;
        int bk_pose = bike_model_angles(obj, &bk_af, &bk_ar, &bk_ln);   /* (1312) */
        /* (1313) The "idle oscillation" below is no DC behaviour -- a
         * placeholder from the port's first skeleton.  It turned (and, the
         * matrix being rotated in place, kept turning) node 2 of every
         * unanimated model with a root child: the map models
         * (MapTargetPrimary/Reference, HQ_n_MAP, one surface each), doors,
         * Lab\ESCAPE_SMOKE.  Off; HH_IDLE_WOBBLE=1 = old, HH_WOBBLE_TRACE
         * lists the hit objects. */
        static int wobble = -1;
        if (wobble < 0) { const char *e = getenv("HH_IDLE_WOBBLE"); wobble = (e && e[0] == '1'); }
        if (!animated && !bk_pose && wobble) {
            // No animation — apply simple idle oscillation as fallback
            for (int ni = 0; ni < model->node_count; ni++) {
                AOBNode *n = &model->nodes[ni];
                if (n->parent < 0) continue;
                AOBNode *p = &model->nodes[n->parent];
                if (p->parent < 0 && p->child_count > 0 && n->has_matrix) {
                    if (getenv("HH_WOBBLE_TRACE")) {
                        static char seen[64][96]; static int ns = 0; int known = 0;
                        for (int q = 0; q < ns; q++) if (!strcmp(seen[q], obj->name)) known = 1;
                        if (!known && ns < 64) { snprintf(seen[ns++], 96, "%s", obj->name);
                        { int ns2 = 0, slot = n->bone_slot; for (int si = 0; si < model->surface_count; si++) if (model->surf_bone[si] == slot || model->surf_obj_node[si] == ni) ns2++;
                            fprintf(stderr, "[wobble] '%s' Knoten %d '%s' (Eltern %d, Platz %d, %d von %d Flaechen) Zeile0 %.3f %.3f %.3f\n", obj->name, ni, n->name, n->parent, slot, ns2, model->surface_count,
                                    n->local_matrix[0], n->local_matrix[1], n->local_matrix[2]); } }
                    }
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

        if (bk_pose) bike_pose_nodes(obj, model, bk_af, bk_ar, bk_ln);   /* (1312) */

        // Recompute world transforms from bone hierarchy
        for (int ni = 0; ni < model->node_count; ni++) {
            AOBNode *n = &model->nodes[ni];
            if (n->parent < 0) {
                float root[12];
                /* Ground truth: the DC's own euler->3x4 builder at
                 * 0x8c011434 (found via its three back-to-back `fsca`
                 * instructions). It reads angle[0..2], scales each by
                 * +65536/(2*pi) (the float at 0x8c0114a8 = 10430.3779,
                 * so the unit is RADIANS and the sign is positive), and
                 * writes exactly the terms below -- skipping byte offsets
                 * 12/28/44 via two `add #-4,r4`, i.e. leaving the
                 * translation column untouched, which is a fifth
                 * independent confirmation of the 3x4 layout.
                 *
                 * angle[0]->X, angle[1]->Y(yaw), angle[2]->Z. The old
                 * hand-rolled formula that used to sit here mapped
                 * rot[0] to the *Z* angle (while obj_look_at writes a
                 * pitch into it) and, worse, was not a rotation matrix at
                 * all: for combined angles its row norms drifted by up to
                 * 0.98 and its rows were up to 0.96 non-orthogonal, so
                 * any object turned about more than one axis was sheared.
                 * The terms below are orthonormal to 1e-16. It also flips
                 * the yaw sign back to the ROM's: the old code was written
                 * transposed to keep placement bit-identical through the
                 * row-vector change, and that silently mirrored every Y
                 * rotation (Port(+b) == ROM(-b)) -- which matters as soon
                 * as an angle comes from game data rather than from the
                 * port's own atan2 (e.g. API[256]). */
                float sa = sinf(obj->rot[0]), ca = cosf(obj->rot[0]);
                float sb = sinf(obj->rot[1]), cb = cosf(obj->rot[1]);
                float sc = sinf(obj->rot[2]), cc = cosf(obj->rot[2]);
                float s = obj->scale;
                root[0]  = (cb*cc)            * s;
                root[1]  = (cb*sc)            * s;
                root[2]  = (-sb)              * s;
                root[3]  = obj->pos[0];
                root[4]  = (sa*sb*cc - ca*sc) * s;
                root[5]  = (sa*sb*sc + ca*cc) * s;
                root[6]  = (sa*cb)            * s;
                root[7]  = obj->pos[1];
                root[8]  = (ca*sb*cc + sa*sc) * s;
                root[9]  = (ca*sb*sc - sa*cc) * s;
                root[10] = (ca*cb)            * s;
                root[11] = obj->pos[2];
                {   /* (1623) Motorrad und Fahrer: Rollen um die EIGENE Laengsachse.
                     * Die Formel oben ist v x Rx x Ry x Rz -- die Rolle wirkt
                     * zuletzt, um die WELT-z-Achse.  Nur bei Kurs ~0 ist das eine
                     * Schraeglage; Richtung -z kippte das Motorrad aus der Kurve
                     * heraus, entlang +-x wurde die Rolle zum NICKEN (Unterseite
                     * sichtbar).  Daher das Hin und Her von (1424)/(1436): die
                     * Tests liefen in verschiedenen Fahrtrichtungen.  Hier
                     * v x Rz x Rx x Ry (Rollen, Nicken, Gieren).
                     * HH_BIKE_ROLL_LOCAL=0 = alt. */
                    static int rl = -1;
                    if (rl < 0) { const char *e = getenv("HH_BIKE_ROLL_LOCAL"); rl = !(e && e[0] == '0'); }
                    if (rl && obj->rot[2] != 0.0f && (bike_ridden_by(obj) || bike_is_vehicle(obj) ||
                                                    obj == objman_get(objman_get_global(), asb_get_player_slot()))) {   /* (1848) */
                        const float Z[3][3] = { { cc, sc, 0 }, { -sc, cc, 0 }, { 0, 0, 1 } };
                        const float X[3][3] = { { 1, 0, 0 }, { 0, ca, sa }, { 0, -sa, ca } };
                        const float Y[3][3] = { { cb, 0, -sb }, { 0, 1, 0 }, { sb, 0, cb } };
                        float ZX[3][3], M[3][3];
                        for (int r = 0; r < 3; r++) for (int c2 = 0; c2 < 3; c2++) {
                            ZX[r][c2] = Z[r][0] * X[0][c2] + Z[r][1] * X[1][c2] + Z[r][2] * X[2][c2]; }
                        for (int r = 0; r < 3; r++) for (int c2 = 0; c2 < 3; c2++) {
                            M[r][c2] = ZX[r][0] * Y[0][c2] + ZX[r][1] * Y[1][c2] + ZX[r][2] * Y[2][c2]; }
                        for (int r = 0; r < 3; r++) for (int c2 = 0; c2 < 3; c2++) root[r * 4 + c2] = M[r][c2] * s;
                    }
                }
                {   /* (1421) der Fahrer sitzt auf dem SITZKNOTEN des Motorrads
                     * (BikeJack Knoten 1, lokal (-0.4, 89.8, -40.3)); der DC
                     * kopiert dessen Matrix in die Fahrermatrix (0x8c0f892a..
                     * 0x8c0f8a30).  obj->pos bleibt der Physikpunkt zwischen
                     * den Raedern.  Versatz in Modellkoordinaten, Zeilenvektor. */
                    float so[3];
                    if (bike_rider_seat_offset(obj, so)) {
                        root[3]  += so[0] * root[0] + so[1] * root[4] + so[2] * root[8];
                        root[7]  += so[0] * root[1] + so[1] * root[5] + so[2] * root[9];
                        root[11] += so[0] * root[2] + so[1] * root[6] + so[2] * root[10];
                        rider_follow_seat(obj, root);
                    }
                }
                {   /* (1327) a DYNO object's file angles: transposed, as the
                     * non-skinned path (M x v) has them.  The S52 bomb case
                     * (0, -pi/2, 0.724) lay edge-on to its own CAMS camera;
                     * transposed it sits square in slot 20, handle forward.
                     * HH_DYNO_ROOT_OLD=1 = untransposed. */
                    static int dold = -1;
                    if (dold < 0) { const char *e = getenv("HH_DYNO_ROOT_OLD"); dold = (e && e[0] == '1'); }
                    /* (2063) only 1 = a DYNO file angle.  2 = API[19]: FUN_8c09a69c
                     * builds P itself (0x8c09a7c0: m[2] = -sin b) and v x P is
                     * what stands here -- (1330) said so, but the test took any
                     * non-zero value and mirrored the yaw: the L.E.I.L.A clerk
                     * turned her back to the counter.  HH_SCRIPT_ROOT_OLD=1 = alt. */
                    static int sro = -1;
                    if (sro < 0) { const char *e = getenv("HH_SCRIPT_ROOT_OLD"); sro = (e && e[0] == '1'); }
                    if ((sro ? obj->rot_from_file != 0 : obj->rot_from_file == 1) && !dold) { float q;
                        q = root[1]; root[1] = root[4]; root[4] = q;
                        q = root[2]; root[2] = root[8]; root[8] = q;
                        q = root[6]; root[6] = root[9]; root[9] = q; }
                }
                {   /* (1196) origin = root: drop the root node's translation */
                    static int rold = -1;
                    if (rold < 0) { const char *e = getenv("HH_ROOT_ORIGIN_OLD"); rold = (e && e[0] == '1'); }
                    if ((obj->flags & OBJ_FLAG_ORIGIN_IS_ROOT) && !rold) {
                        float lm[12]; memcpy(lm, n->local_matrix, sizeof(lm));
                        lm[3] = lm[7] = lm[11] = 0.0f;
                        mul_3x4(n->world_matrix, lm, root);
                    } else
                        mul_3x4(n->world_matrix, n->local_matrix, root);
                }
            } else {
                AOBNode *parent = &model->nodes[n->parent];
                mul_3x4(n->world_matrix, n->local_matrix, parent->world_matrix);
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
    int player_slot = asb_get_player_slot();
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (obj->flags & OBJ_FLAG_STATIC) continue;
        if (!obj->aob_model || obj->aob_model->node_count == 0) continue;
        /* (659) Only CHARACTERS walk on the floor and slide along walls:
         * the player, the roster enemies and anything with a clip set
         * (a spawned NPC).  A bone hierarchy alone is not a character --
         * S28_30_HQ_4's RainCylinder (3 nodes, an FX prop the script moves
         * with the camera) was ground-snapped and wall-blocked 1200 times
         * a run, and its collision reverts fought the script's placement. */
        if (i != player_slot && !obj->anim && asb_enemy_index_for_object(i) < 0) continue;
        /* (973) "anything with a clip set" meinte die gespawnten NPCs -- deren
         * Typ traegt ein .AAD-Clipset (API[82]).  Ein Requisit hat seine
         * Animation nur, weil objman_create_from_aob() das gleichnamige .AOA
         * selbst laedt; DSO-Effekte (FX_Basket_*, MALL_SHOP) wurden so an
         * eine Empore 427 hoeher gefangen.  HH_PROP_SNAP=1 = Kontrollarm. */
        {
            static int prop_snap = -1;
            if (prop_snap < 0) { const char *e = getenv("HH_PROP_SNAP"); prop_snap = (e && e[0] == '1'); }
            if (!prop_snap && i != player_slot && asb_enemy_index_for_object(i) < 0 &&
                objtype_type_clip_count(obj->type_handle) == 0 &&
                !objtype_find_clip(obj->name, NULL)) {          /* Clipset im Modellverzeichnis (Greywolf) */
                if (getenv("HH_PROP_SNAP_LIST") && !obj->phys_block_log) {
                    obj->phys_block_log = 1;
                    fprintf(stderr, "[prop-snap] %d '%s' Typ %d ohne Clipset -> kein Bodenfang\n", i, obj->name, obj->type_handle);
                }
                continue;
            }
        }
        if (deck_boss_owns(i)) continue;        /* (1747) he sits on the gun */
        if (spider_pool_owns(i)) continue;      /* the pool moves its spiders itself */
        if (i == player_slot && crate_push_climbing()) continue;   /* (696) the climb clip carries him */
        if (i == player_slot && hero_action_no_collision()) continue;   /* (1042) Held+0x1e3 = 0: door/ladder */
        if (i == player_slot && bike_active() && bike_air_rom()) continue;   /* (1307) bike.c sets the height */
        /* (699) the room tier (GBSP ground, crate boxes) for characters only */
        int character = (i == player_slot) || asb_enemy_index_for_object(i) >= 0;
        asb_collision_room_tier(character);
        if (character) snap_scan();
        {   /* HH_ENEMY_HOLD_AT="<frame>:<i>:<x>:<y>:<z>": enemy i put there at
             * that frame and kept at x, z (his height is his own) */
            static int hf = -2, hi; static float hx, hy, hz;
            if (hf == -2) { const char *e = getenv("HH_ENEMY_HOLD_AT"); if (!e || sscanf(e, "%d:%d:%f:%f:%f", &hf, &hi, &hx, &hy, &hz) != 5) hf = -1; }
            if (hf >= 0 && asb_enemy_index_for_object(i) == hi && (int)kmyGetFrameCount() >= hf) {
                if ((int)kmyGetFrameCount() == hf) obj->pos[1] = hy;
                obj->pos[0] = hx; obj->pos[2] = hz; obj->phys_last_safe_valid = 0;
            }
        }
        objman_ground_snap_object(obj, dt);
        if (i == player_slot && bike_active() && bike_col_rom())
            ;                                           /* (1297) bike_tick swept the vehicle body */
        else if (i == player_slot && hero_walk_sweep_on())
            hero_body_offset_tick(obj, dt), hero_walk_sweep(obj);   /* (1273) FUN_8c044e1c, the ROM's swept body */
        else if (i != player_slot && asb_enemy_index_for_object(i) >= 0 && enemy_walk_sweep_on()) {
            /* (1553) FUN_8c044f08 runs inside the enemy tick FUN_8c058dce, which
             * skips a record its cutscene holds (810, record +0 = 0): the
             * scene's root motion moves him unswept, and FUN_8c058cfc puts him
             * where the scene left him (ai+0x58 included).  The port swept
             * every frame and undid the motion -- Greywolf stayed at CUT12's
             * first frame against a wall.  HH_SCENE_SWEEP_OLD=1 = alt. */
            static int sso = -1;
            if (sso < 0) { const char *e = getenv("HH_SCENE_SWEEP_OLD"); sso = (e && e[0] == '1'); }
            /* (1554) FUN_8c044f08 sits in the enemy TICK (30/s, 25/s at 50 Hz),
             * so it sweeps a whole tick's step from ai+0x58 at once; the
             * port swept every drawn frame, half steps at 60 Hz.  From a
             * contact (the start touches) only a step that ENDS clear is
             * taken (0x8c0443a0) -- 35 from a wall, 2.3 never is, 4.6/5.5
             * may be.  Between ticks the step waits (phys_last_safe_* stays).
             * HH_ENEMY_SWEEP_FRAME=1 = alt (every frame). */
            static int swf = -1;
            if (swf < 0) { const char *e = getenv("HH_ENEMY_SWEEP_FRAME"); swf = (e && e[0] == '1'); }
            /* (2035) FUN_8c044f08 returns at once for a body with +0x1e3 = 0
             * (0x8c044f24), and FUN_8c058dcc clears it while he is throttled
             * (state 0x16): the choke clip pulls him onto Jack, wall or not.
             * HH_THROTTLED_SWEEP_OLD=1 = alt. */
            extern int asb_enemy_throttled(const struct GameObject *o);
            static int tso = -1;
            if (tso < 0) { const char *e = getenv("HH_THROTTLED_SWEEP_OLD"); tso = (e && e[0] == '1'); }
            if ((!sso && enemy_scene_held(i)) || (!tso && asb_enemy_throttled(obj))) obj->phys_last_safe_valid = 0;
            else if (swf || asb_enemy_tick_this_frame())
                enemy_walk_sweep(obj);                  /* (1274) FUN_8c044f08, mask 0x200 */
        }
        else {
            objman_horizontal_collision_object(obj);
            if (i == player_slot) hero_body_resolve(obj);   /* (714)/(1039) the 40-unit body sphere */
        }
        asb_collision_room_tier(1);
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
/* (2048) HH_SNAP_SCAN="x0:x1:z0:z1:y:step": once, over a grid -- where the
 * enemies' ground snap at feet height y differs from the GBSP ground alone. */
static void snap_scan(void)
{
    static int done = 0; float x0, x1, z0, z1, y, st;
    const char *e = done ? NULL : getenv("HH_SNAP_SCAN");
    if (!e || kmyGetFrameCount() < 200) return;
    done = 1;
    if (sscanf(e, "%f:%f:%f:%f:%f:%f", &x0, &x1, &z0, &z1, &y, &st) != 6 || st <= 0.0f) return;
    int n = 0, bad = 0;
    for (float x = x0; x <= x1; x += st) for (float z = z0; z <= z1; z += st) {
        float a[3] = { x, y + OBJ_STEP_HEIGHT + 1.0f, z }, b[3] = { x, y - 500.0f, z }, g = 0.0f; ActHit h; int s = 0, up = 0;
        int have = asw_ground_probe(x, y, z, &g, &s);
        int hit = asb_collision_query_segment(a, b, &h);
        if (!hit) { a[1] = y + 500.0f; up = 1; hit = asb_collision_query_segment(a, b, &h); }
        n++;
        if (hit && fabsf(h.point[1] - y) < 60.0f && !up) continue;
        if (have && fabsf(g - y) < 60.0f && !(hit && h.point[1] > y + 60.0f)) continue;
        if (!hit || h.point[1] < y + 60.0f) continue;          /* only where he would be lifted */
        if (bad++ < 400) fprintf(stderr, "[snap-scan] (%.0f, %.0f) GBSP %s %.0f | Fang %s %.0f%s poly %d\n", x, z,
                                have ? "ja" : "NEIN", g, hit ? "ja" : "NEIN", hit ? h.point[1] : 0.0f, up ? " VON OBEN" : "", hit ? h.poly_index : 0);
    }
    fprintf(stderr, "[snap-scan] %d Punkte, %d wuerden ihn heben\n", n, bad);
}

static void objman_ground_snap_object(GameObject *obj, float dt)
{
    /* (1284) THE HERO'S HEIGHT, as the controller sets it (0x8c10a1fe..
     * 0x8c10a366): ground = FUN_8c0791f2(matrix) = FUN_8c077d9c, the GBSP
     * ground ONLY (no .ACT); standing: hip = ground + HGT_ (pose+0x418,
     * FUN_8c02026a) -- the port's feet = ground, any height up; a ground
     * more than 20 below the tick's reference (ctx+0x3c8 = ctx+0x6c,
     * 0x8c103730) starts the fall (ctx+0xc4 = 1, ctx+0xc8 = 0), which adds
     * 2*G a tick (hero_fall_gravity) and lands at ground + HGT_.  No GBSP
     * ground at all (FUN_8c077d9c's -9999999): he keeps falling -- the 15-
     * tick fall death (1272) follows.  The port had the .ACT ray plus the
     * GBSP ground and a 50 step.  HH_HERO_GROUND_ROM=0 = alt. */
    {
        static int hrom = -1;
        if (hrom < 0) { const char *e = getenv("HH_HERO_GROUND_ROM"); hrom = !(e && e[0] == '0'); }
        if (hrom && asw_ground_tri_count() > 0 &&
            obj == objman_get(objman_get_global(), asb_get_player_slot())) {
            {   /* (1287) HH_EDGE_FIND=<radius>: once (frame 300) the places
                 * round Jack where the GBSP ground drops 20..400 between two
                 * points 25 apart -- ledges for the fall test */
                static int calls = 0, done = 0;
                const char *ef = getenv("HH_EDGE_FIND");
                if (ef && !done && ++calls >= 300) {
                    done = 1; float R = (float)atof(ef); int found = 0;
                    for (float x = obj->pos[0] - R; x <= obj->pos[0] + R && found < 10; x += 25.0f)
                        for (float z = obj->pos[2] - R; z <= obj->pos[2] + R && found < 10; z += 25.0f) {
                            float g0, g1; int s0, s1;
                            if (!asw_ground_probe(x, obj->pos[1], z, &g0, &s0)) continue;
                            for (int d = 0; d < 4 && found < 10; d++) {
                                float dx = d == 0 ? 25.0f : d == 1 ? -25.0f : 0.0f, dz = d == 2 ? 25.0f : d == 3 ? -25.0f : 0.0f;
                                if (!asw_ground_probe(x + dx, g0, z + dz, &g1, &s1)) continue;
                                if (g0 - g1 > 20.0f && g0 - g1 < 400.0f && fabsf(g0 - obj->pos[1]) < 60.0f) {
                                    found++;
                                    fprintf(stderr, "[edge] Kante bei (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f), Abfall %.0f\n",
                                            x, g0, z, x + dx, g1, z + dz, g0 - g1);
                                }
                            }
                        }
                    if (!found) fprintf(stderr, "[edge] keine Kante im Umkreis %.0f\n", R);
                }
            }
            float gy; int surf = 0;
            int have = asw_ground_probe(obj->pos[0], obj->pos[1], obj->pos[2], &gy, &surf);
            if (have) obj->phys_ground_material = (uint8_t)(surf & 0xf);
            /* the reference ctx+0x3c8 = ctx+0x6c = FUN_8c077d9c at the END of
             * the previous tick (0x8c10a6da) -- the previous GROUND, not the
             * feet; after a placement (phys_last_safe_valid == 0) the ground
             * here */
            static int ref_ok = 0; static float ref = 0.0f;
            if (!ref_ok || !obj->phys_last_safe_valid) { ref = have ? gy : obj->pos[1]; ref_ok = 1; }
            float ref_now = ref;
            ref = have ? gy : -9999999.0f;
            int falling = obj->phys_vel_y > 0.0f || obj->phys_falling;
            if (!falling) {
                if (have && !(-20.0f > gy - ref_now)) {              /* 0x8c10a21c */
                    obj->pos[1] = gy;                              /* 0x8c10a29c */
                    return;
                }
                obj->phys_falling = 1; obj->phys_vel_y = 0.0f;     /* 0x8c10a232/0x8c10a23c */
                if (getenv("HH_HERO_GROUND_TRACE"))
                    fprintf(stderr, "[hero_ground] Sturz bei (%.0f, %.0f, %.0f), Boden %s %.1f\n", obj->pos[0], obj->pos[1], obj->pos[2],
                            have ? "bei" : "FEHLT", have ? gy : 0.0f);
            }
            obj->phys_vel_y += hero_fall_gravity() * dt;          /* 0x8c10a2c6 */
            float ny = obj->pos[1] - obj->phys_vel_y * dt;         /* 0x8c10a2de */
            if (have && !(ny > gy)) {                              /* 0x8c10a302 */
                obj->pos[1] = gy;
                if (getenv("HH_HERO_GROUND_TRACE"))
                    fprintf(stderr, "[hero_ground] gelandet bei y %.1f (v %.0f)\n", gy, obj->phys_vel_y);
                obj->phys_vel_y = 0.0f; obj->phys_falling = 0;     /* 0x8c10a318 */
                hero_fall_landed(obj);                             /* 0x8c10a334 */
            } else obj->pos[1] = ny;
            return;
        }
    }
    /* (1050) FUN_8c077d9c's order: first the highest surface at or below
     * y + 50 (the step), only without one a surface higher up.  The ray used
     * to start at y + 500 and take the first hit -- under a _col ceiling
     * less than 500 above, that was the ceiling, and `drop <= 50` let him
     * jump up onto it (S27_HQ_3: 1050 -> 1392, the roof).
     * HH_SNAP_FROM_500=1 = alt. */
    static int old_snap = -1;
    if (old_snap < 0) { const char *e = getenv("HH_SNAP_FROM_500"); old_snap = (e && e[0] == '1'); }
    float a[3] = { obj->pos[0], obj->pos[1] + (old_snap ? 500.0f : OBJ_STEP_HEIGHT + 1.0f), obj->pos[2] };
    float b[3] = { obj->pos[0], obj->pos[1] - 500.0f, obj->pos[2] };
    ActHit hit;
    if (!asb_collision_query_segment(a, b, &hit)) {
        if (old_snap) return;
        /* (2048) FUN_8c077d9c's "surface higher up" is GBSP ground only
         * ((1285): both ROM ways to an enemy's height).  A door sill without a
         * ground triangle (S48_HQ_2, x -11064) found the .ACT lintel 214 above
         * and threw the guard onto it, he fell, and so on.  Without any GBSP
         * ground he keeps his height.  HH_ENEMY_SNAP_ABOVE_OLD=1 = alt. */
        static int above_old = -1;
        if (above_old < 0) { const char *e = getenv("HH_ENEMY_SNAP_ABOVE_OLD"); above_old = (e && e[0] == '1'); }
        if (!above_old && asw_ground_tri_count() > 0 &&
            obj != objman_get(objman_get_global(), asb_get_player_slot())) {
            float gy; int surf = 0;
            if (asw_ground_probe(obj->pos[0], obj->pos[1], obj->pos[2], &gy, &surf) && fabsf(gy - obj->pos[1]) <= 500.0f) {
                obj->pos[1] = gy; obj->phys_ground_material = (uint8_t)(surf & 0xf);
            }
            obj->phys_vel_y = 0.0f;
            return;
        }
        a[1] = obj->pos[1] + 500.0f;          /* nothing below: then from above */
        if (!asb_collision_query_segment(a, b, &hit)) return;
    }
    /* (1050) the GBSP ground list (FUN_8c077d9c, the DC's own hero ground)
     * as a second floor: where it lies above the .ACT hit and within the
     * step, it wins -- S27_HQ_3's arrival floor (1000) is only there, the
     * .ACT has the slab's underside (938) */
    if (!old_snap) {
        float gy; int surf = 0;
        if (asw_ground_probe(obj->pos[0], obj->pos[1], obj->pos[2], &gy, &surf) &&
            gy <= obj->pos[1] + OBJ_STEP_HEIGHT + 1.0f && gy > hit.point[1]) {
            hit.point[1] = gy;
            hit.poly_index = -2;
        }
    }

    obj->phys_ground_material = (uint8_t)(hit.surface_mask & 0xfu);   /* (658) footsteps */
    float drop = obj->pos[1] - hit.point[1];   /* positive = ground is below us */
    /* (701) the room tier (poly -1: GBSP ground, crate tops) is coarse; an
     * enemy whose path keeps it 1-2 units above that ground would be pulled
     * down and lifted back every frame */
    if (hit.poly_index < 0 && fabsf(drop) < 5.0f) { obj->phys_vel_y = 0.0f; return; }
    int is_hero = obj == objman_get(objman_get_global(), asb_get_player_slot());
    if (drop <= OBJ_STEP_HEIGHT) {
        if (fabsf(drop) > 1.0f)
            fprintf(stderr, "[object] ground-snap: '%s' Y %.1f -> %.1f (poly=%d)\n",
                    obj->name[0] ? obj->name : "?", obj->pos[1], hit.point[1], hit.poly_index);
        obj->pos[1] = hit.point[1];
        if (is_hero && obj->phys_vel_y > 0.0f) hero_fall_landed(obj);   /* (1072) a fall caught by the step */
        obj->phys_vel_y = 0.0f;
        return;
    }

    /* Real drop -- fall under gravity instead of snapping instantly.
     * (1072) the hero falls at the DC's 2 units/frame^2 (hero_fall.c) */
    obj->phys_vel_y += (is_hero ? hero_fall_gravity() : OBJ_GRAVITY) * dt;
    float new_y = obj->pos[1] - obj->phys_vel_y * dt;
    if (new_y <= hit.point[1]) {
        /* Would overshoot the ground this frame -- landed. */
        fprintf(stderr, "[object] ground-snap: '%s' landed at Y %.1f (poly=%d)\n",
                obj->name[0] ? obj->name : "?", hit.point[1], hit.poly_index);
        obj->pos[1] = hit.point[1];
        obj->phys_vel_y = 0.0f;
        if (is_hero) hero_fall_landed(obj);            /* (1072) 0x8c10a334 */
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
                if (obj->phys_block_log < 3 || (obj->phys_block_log % 300) == 0)
                    fprintf(stderr, "[object] horizontal-collision: '%s' sliding along wall to (%.1f,%.1f) (poly=%d)%s\n",
                            obj->name[0] ? obj->name : "?", new_x, new_z, hit.poly_index, obj->phys_block_log >= 3 ? " (repeating)" : "");
                obj->phys_block_log++;
                obj->pos[0] = new_x;
                obj->pos[2] = new_z;
                obj->phys_last_safe_x = new_x;
                obj->phys_last_safe_z = new_z;
                return;
            }
        }
    }

    /* (702) an enemy that keeps pushing a wall printed this every frame
     * (LICENCE_AA03: 5457 lines in 40 s); the first few, then every 300th */
    if (obj->phys_block_log < 3 || (obj->phys_block_log % 300) == 0)
        fprintf(stderr, "[object] horizontal-collision: '%s' blocked, reverting to (%.1f,%.1f) (poly=%d)%s\n",
                obj->name[0] ? obj->name : "?", obj->phys_last_safe_x, obj->phys_last_safe_z, hit.poly_index,
                obj->phys_block_log >= 3 ? " (repeating)" : "");
    obj->phys_block_log++;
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
 * The face-player yaw goes through obj_yaw_for_direction() (object.h),
 * which is where the derivation now lives. The version that used to be
 * described here -- "local +Z maps to world (sin(rot[1]), 0, cos(rot[1]))"
 * -- was wrong in both the axis (a character's forward is -Z) and the sign
 * of X, so enemies faced a direction mirrored through the X axis. Updated
 * every frame while visible (not just on the transition moment) so the
 * enemy visibly tracks the player as he moves, not a one-shot snap. */
static void objman_check_los_to_player(void)
{
    /* (1739) OFF.  This was the port's own stand-in for enemies; since (654)
     * they have the ROM's perception, and what was left to it were the
     * animated PROPS: every one that "saw" Jack turned to face him and fell
     * back to clip 0 when it lost him.  Nothing in the ROM does that.  The
     * container carriers of SXX_LAB_ELEVATOR drove their 100 s loop turned
     * by 178 degrees and missed all five laser gates.  HH_PROP_LOOK_OLD=1 = alt. */
    static int look_old = -1;
    if (look_old < 0) { const char *e = getenv("HH_PROP_LOOK_OLD"); look_old = (e && e[0] == '1'); }
    if (!look_old) return;

    int player_slot = asb_get_player_slot();
    if (player_slot < 0) return;
    ObjectManager *mgr = objman_get_global();
    if (player_slot >= mgr->count || !mgr->slots[player_slot]) return;
    GameObject *player = mgr->slots[player_slot];

    float player_pos[3] = { player->pos[0], player->pos[1] + 100.0f, player->pos[2] };
    static uint32_t frame_no = 0;
    frame_no++;

    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (obj == player) continue;
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (obj->flags & OBJ_FLAG_STATIC) continue;
        if (!obj->aob_model || obj->aob_model->node_count == 0) continue;
        /* (654) The roster enemies have their own perception now
         * (asb_enemy_perceive, the .PPF directive machine); this older
         * stand-in would turn a patrolling biker to face Jack from
         * behind.  What is left -- other animated props -- is checked
         * every eighth frame: 126 segment queries a frame were 8 % of
         * the frame in S22_GS. */
        if (asb_enemy_index_for_object(i) >= 0) continue;
        if (((frame_no + (uint32_t)i) & 7u) != 0u) continue;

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
        /* (754) `obj->anim` als Bedingung, nicht nur `visible`. Der Absatz
         * oben sagt selbst, welche Population hier noch uebrig ist -- "other
         * animated props" --, aber gedreht wurde jedes nicht-statische Objekt
         * mit einem Modell. Gemessen an `Gasstation\Store_fan01`: die
         * Deckenventilatoren der Tankstelle sind DYNO-Requisiten ohne
         * Animation, und diese Zeile hat ihre Gier alle acht Bilder auf den
         * Spieler zurueckgesetzt -- also genau die Achse ueberschrieben, die
         * `API[216]` je Bild weiterdreht (obj_tween.h). Ein gdb-Watchpoint auf
         * `rot[1]` hat die Zeile gezeigt; die Blockade war vorher als
         * "fremd ueberschrieben 75x" in der Spur des Ventilators sichtbar. */
        if (visible && obj->anim) {
            float dx = player->pos[0] - obj->pos[0];
            float dz = player->pos[2] - obj->pos[2];
            if (dx*dx + dz*dz > 1.0f)
                obj->rot[1] = obj_yaw_for_direction(dx, dz);
        }
    }
}

static void obj_render_opaque_skinned(GameObject *obj)
{
    /* API[24]'s per-object SUN intensity -- see lighting.h.  This call
     * site is in a file this pass does not commit, so the skinned path
     * carries the binding only in the local tree; aob_loader.c's two
     * paths carry it in the committed one. */
    hh_light_begin_model(obj->aob_model);
    /* (708) NOT culled: this path's strips come out wound the other way
     * round from aob_loader.c's (S05_LAB's floors and ceilings vanish
     * under mode 2, Jack's face under mode 1) -- a handedness question in
     * the LINK matrices that is not settled; HH_SKINCULL=<n> tries a mode. */
    static int skin_cull = -2;
    if (skin_cull == -2) { const char *e = getenv("HH_SKINCULL"); skin_cull = e ? atoi(e) : -1; }

    AOBModel *model = obj->aob_model;
    if (!model || model->vertex_count == 0) return;
    aob_uvan_apply(model);   /* (866) */
    if (model->node_count == 0) { aob_render(model); return; }

    float identity[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };

    int base_ctx = kmyGetRenderContext();
    for (int si = 0; si < model->surface_count; si++) {
        if (!model->surf_visible[si]) continue;
        int idx_start = model->surf_idx_start[si];
        int idx_count = model->surf_idx_count[si];
        uint32_t vram = aob_surf_vram_now(model, si);
        { int amode = model->surf_has_alpha[si];
          /* ADDI forces the translucent path even for an opaque texture --
           * FUN_8c0c3fa4's `tst #16,r0 ; bf` at 0x8c0c4532; see the full
           * three-term condition in aob_loader.c's aob_render_with_matrix(). */
          if ((model->surf_additive[si] || aob_cola_blend(model)) && amode == 0) amode = 1;   /* (2100) */
          if (AOB_SURF_ALPHA(model, si) != 255 && amode == 0) amode = 1;   /* (926) */
          {   /* (1366) HH_SURF_MODE_TRACE=<objektname-teil>: warum eine Flaeche wohin geht, einmal je Flaeche */
              static const char *mt = (const char *)1; static int said = 0;
              if (mt == (const char *)1) mt = getenv("HH_SURF_MODE_TRACE");
              if (mt && said < 200 && strcasestr(obj->name, mt) && (long)kmyGetFrameCount() == 300) {
                  said++;
                  fprintf(stderr, "[surfmode] %s Flaeche %d: Texturalpha %d ADDI %d ALPA %d -> Modus %d vram %x\n",
                          obj->name, si, model->surf_has_alpha[si], model->surf_additive[si],
                          AOB_SURF_ALPHA(model, si), amode, (unsigned)vram);
              }
          }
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
            /* Per-surface texture filter (FILT/BILI) and additive blending
             * (ADDI). This is the path the GAME uses for skinned models, so
             * it needs both -- aob_loader.c's own two draw sites are the
             * viewer/static paths. See surf_filter[]/surf_additive[]. */
            kmySetTextureFilter(model->surf_filter[si]);
            kmySetBlendAdditive(model->surf_additive[si]);
            kmySetStripNoFog(aob_surf_nofog(model, si));   /* (1220) NFOG */
            kmySetStripNoOffset(!aob_strip_lit(model, idx));   /* (1447) */
            /* (708) one-sided like aob_loader.c's paths, but by the HAND of
             * the surface's bone matrix: a reflecting matrix (det < 0)
             * flips the screen winding, and the PVR culls by that winding
             * -- S05_LAB's floors sit under such matrices, Jack does not. */
            {
                float det = m[0] * (m[5] * m[10] - m[6] * m[9])
                          - m[1] * (m[4] * m[10] - m[6] * m[8])
                          + m[2] * (m[4] * m[9]  - m[5] * m[8]);
                /* (1625) a mirror inside the FILE's node chain (BikeJack's Pipe
                 * and Windshield, nodes 19/20, det -1) is baked into the strip
                 * winding by the exporter: flipping for it showed the pipe's
                 * INSIDE.  Only the object's own hand counts -- det(world) /
                 * det(node chain).  HH_CULL_NODE_MIRROR=1 = old (whole det). */
                static int nm = -1;
                if (nm < 0) { const char *e = getenv("HH_CULL_NODE_MIRROR"); nm = (e && e[0] == '1'); }
                if (!nm && bni >= 0 && bni < model->node_count) {
                    float chain = 1.0f; int guard = 0;
                    for (int q = bni; q >= 0 && q < model->node_count && guard++ < 64; q = model->nodes[q].parent) {
                        const float *l = model->nodes[q].local_matrix;
                        float dl = l[0] * (l[5] * l[10] - l[6] * l[9]) - l[1] * (l[4] * l[10] - l[6] * l[8]) + l[2] * (l[4] * l[9] - l[5] * l[8]);
                        if (dl < 0.0f) chain = -chain;
                    }
                    det *= chain;
                }
                kmySetStripCull(skin_cull >= 0 ? skin_cull : (det < 0.0f ? 1 : 2));
            }
            kmStartStrip(NULL, header);

            int submitted = 0;
            for (int k = 0; k < slen && idx < idx_end && submitted < 8192; k++, idx++) {
                int vi = model->indices[idx];
                if (vi < 0 || vi >= model->vertex_count) continue;

                float bx = model->vertices[vi].x;
                float by = model->vertices[vi].y;
                float bz = model->vertices[vi].z;

                /* Per-VERTEX bone from LINK's run-length table, not the
                 * per-surface `m` — see aob_resolve_vertex_matrix's comment
                 * in aob_loader.c for the full derivation (this used to
                 * duplicate a since-corrected per-surface/BWGT-blend copy
                 * of aob_render_skinned's logic; now shares the fix). */
                const float *bm = aob_resolve_vertex_matrix(model, vi, m);
                float tx, ty, tz;
                aob_xform_point(bm, bx, by, bz, &tx, &ty, &tz);
                { float bw[3];   /* (1234) BWGT joint smoothing, ROM FUN_8c0102d0 */
                  if (aob_bwgt_world(model, vi, m, bw)) { tx = bw[0]; ty = bw[1]; tz = bw[2]; } }

                float u = 0, v = 0;
                /* uv_indices[] is already rebased to a global UV index in
                 * aob_load()'s post-parse pass -- do NOT add
                 * surf_uv_start[si] on top of it (see sind_block_uv_base's
                 * comment in aob_loader.h). The sequential fallback still
                 * needs it, for geometry that carries no SIND UV stream. */
                int uv_abs = model->has_explicit_uvs
                    ? model->uv_indices[idx]
                    : model->surf_uv_start[si] + (idx - idx_start);
                if (uv_abs < model->uv_count) { u = model->uvs[uv_abs].u; v = model->uvs[uv_abs].v; }
                /* (1153) The colour from the strip CORNER via SIND's third
                 * index, as aob_loader.c's two draw sites do (FUN_8c010744).
                 * vert_argb[] is only the fallback for geometry without a
                 * SIND ARGB stream: loadgame_frame's 3-entry ARGB block put
                 * colour 0 on vertices 0..2 and the fallback (colour 0
                 * again) on the other 451 -- the whole table turned teal.
                 * HH_OBJ_ARGB_OLD=1 = the per-vertex way. */
                static int argb_old = -1;
                if (argb_old < 0) { const char *e = getenv("HH_OBJ_ARGB_OLD"); argb_old = (e && e[0] == '1'); }
                uint32_t vcol = argb_old ? ((vi < AOB_MAX_VERTICES) ? model->vert_argb[vi] : 0)
                                         : aob_corner_argb(model, idx, vi);   /* (1153)/(1154) */
                if (!vcol) vcol = surf_fallback;
                /* The level's real LGTS lights, via the ROM's own shading
                 * model -- see lighting.h. This is the path the GAME uses, so
                 * it must stay in sync with aob_loader.c's two draw sites.
                 * Rotation indices match aob_xform_point's exactly. */
                if (hh_lighting_active() && vi < AOB_MAX_VERTICES) {
                    HhShadeConst sc; hh_shade_const_for_corner(model, idx, vi, &sc);   /* (1185) */
                    const float *nr = aob_corner_normal(model, idx, vi);   /* (1182) */
                    float wn[3] = {
                        bm[0]*nr[0] + bm[4]*nr[1] + bm[8]*nr[2],
                        bm[1]*nr[0] + bm[5]*nr[1] + bm[9]*nr[2],
                        bm[2]*nr[0] + bm[6]*nr[1] + bm[10]*nr[2],
                    };
                    float wp[3] = { tx, ty, tz };
                    vcol = hh_light_vertex(vcol, wp, wn, &sc);
                    {   /* (1189) HH_INTEN_DUMP=<frame>[:<node>]: per NVER entry the intensity, to
                         * compare with the DC's 0x8c25f3a0 buffer (dc_inten.py) */
                        static long at = -2; static char nodef[32] = "Normal_Body";
                        if (at == -2) { const char *e = getenv("HH_INTEN_DUMP"); at = e ? atol(e) : -1;
                            const char *c = e ? strchr(e, ':') : NULL; if (c) { strncpy(nodef, c + 1, 31); nodef[31] = 0; } }
                        static float acc[8192], wnn[8192][3], wpp[8192][3]; static int has[8192]; static long fr_seen = -1;
                        int ni2 = model->surf_obj_node[si];
                        if (at >= 0 && (long)kmyGetFrameCount() == at && ni2 >= 0 && ni2 < model->node_count &&
                            strcasecmp(model->nodes[ni2].name, nodef) == 0) {
                            if (fr_seen != at) { memset(has, 0, sizeof(has)); fr_seen = at; }
                            int k = (int)model->nrm_indices[idx] - 1;
                            int nd = ni2 + 1, kb = (nd <= AOB_MAX_BONES) ? model->node_nver_base[nd] : 0;
                            if (k >= kb && k - kb < 8192) { acc[k - kb] = hh_light_last_best; has[k - kb] = 1; memcpy(wnn[k - kb], wn, sizeof(wnn[0])); memcpy(wpp[k - kb], wp, sizeof(wpp[0])); }
                        }
                        if (at >= 0 && (long)kmyGetFrameCount() == at + 1 && fr_seen == at) {
                            fr_seen = -2; int n = 0; double sm = 0; float mn = 9, mx = 0;
                            fprintf(stderr, "[inten] %s:", nodef);
                            for (int k = 0; k < 8192; k++) if (has[k]) { n++; sm += acc[k]; if (acc[k] < mn) mn = acc[k]; if (acc[k] > mx) mx = acc[k]; }
                            fprintf(stderr, " %d Normalen, mittel %.3f min %.3f max %.3f\n[inten] erste:", n, n ? sm / n : 0, mn, mx);
                            for (int k = 0, c = 0; k < 8192 && c < 12; k++) if (has[k]) { fprintf(stderr, " %d=%.3f", k, acc[k]); c++; }
                            fprintf(stderr, "\n");
                            FILE *f = fopen(".claude/work/port_inten.txt", "w");
                            if (f) { for (int k = 0; k < 8192; k++) fprintf(f, "%d %.4f %.4f %.4f %.4f %.1f %.1f %.1f\n", k, has[k] ? acc[k] : -1.0f, wnn[k][0], wnn[k][1], wnn[k][2], wpp[k][0], wpp[k][1], wpp[k][2]); fclose(f); }
                        }
                    }
                }
                kmySubmitVertex(tx, ty, tz, u, v,
                    (vcol >> 16) & 0xFF, (vcol >> 8) & 0xFF, vcol & 0xFF,
                    (uint8_t)((((vcol >> 24) & 0xFF) * AOB_SURF_ALPHA(model, si)) / 255u));   /* (926) */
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

    /* ENVM reflection overlay. The per-surface `m` above is scoped to the
     * loop; the fallback matrix for vertices no LINK run covers is the same
     * 3x4 row-major identity the loop starts from. */
    aob_render_env_pass(model, identity, 1);
    kmySetStripCull(0);
    kmyResetStripCullAll();   /* (1652) */
    kmySetStripNoFog(0);   /* (1220) */
}

static void obj_render_inner(GameObject *obj);

void obj_render(GameObject *obj)
{
    if (!(obj->flags & OBJ_FLAG_VISIBLE)) return;
    if (!(obj->flags & OBJ_FLAG_ACTIVE)) return;
    if (obj->render_mode == 2) return;
    /* (654) The lights offered to this object's vertices: those that
     * reach its bounding sphere (lighting.c) -- the ROM's cell gather. */
    if (obj->bounds[3] > 0.0f) {
        hh_light_begin_object(obj->bounds);
    } else if (obj->aob_model) {
        /* A spawned object (enemy, Jack, prop) has no ASW bounds: the
         * model's bind-pose radius around its position, with a margin
         * for the pose -- a larger sphere only keeps more lights, so the
         * result stays exact. */
        float r = obj->aob_model->radius;
        if (r < 200.0f) r = 200.0f;
        float b[4] = { obj->pos[0], obj->pos[1] + r * 0.5f, obj->pos[2], r * 1.5f };
        hh_light_begin_object(b);
        /* (1191) the DC evaluates each light once, at the object's origin */
        float org[3] = { obj->pos[0], obj->pos[1], obj->pos[2] };
        if (obj->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
            org[0] = obj->world_matrix[3]; org[1] = obj->world_matrix[7]; org[2] = obj->world_matrix[11];
        }
        {   /* The DC's obj+8 sits on the figure's ROOT (Flycast, Villa: Jack's
             * obj+8 y = 639.68 = this port's slot-0 node, while obj->pos is at
             * the feet, 541.7). The root's world matrix from the last pose. */
            const AOBModel *am = obj->aob_model;
            int rn = am->slot_to_node[0];
            if (rn < 0 || rn >= am->node_count) rn = am->node_count > 0 ? 0 : -1;
            if (rn >= 0) {
                const float *w = am->nodes[rn].world_matrix;
                if (w[0] != 0.0f || w[5] != 0.0f || w[10] != 0.0f) { org[0] = w[3]; org[1] = w[7]; org[2] = w[11]; }
            }
        }
        hh_light_set_origin(org);
        hh_light_set_cell(org);
        if (getenv("HH_LIGHT_ORIGIN_TRACE") && obj->aob_model && strstr(obj->name, "Jack")) {
            static long said; if (++said == 400) fprintf(stderr, "[light] Ursprung %s (%.1f, %.1f, %.1f)\n", obj->name, org[0], org[1], org[2]);
            if (said % 400 == 0) hh_light_print_active(org);
        }
    }
    /* (869) API[51]: Oberflaechenbit 0x20 -- dieser Typ empfaengt keinen
     * Schatten. Und `FUN_8c0c3c54` ruft nach dem Modell `FUN_8c0c4ce0`,
     * wenn der Typ ein Schattennetz traegt: das Schattenvolumen. */
    kmySetStripNoShadow(!shadow_volume_receives(obj));
    obj_render_inner(obj);
    kmySetStripNoShadow(0);
    shadow_volume_emit(obj);
    hh_light_end_object();
}

static void obj_render_inner(GameObject *obj)
{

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
        /* (1626) placed props (INMA/INOB MATR): a MIRRORED placement keeps
         * the strips' own winding -- the parked Audis of S36_FA (det -9..-11,
         * template and instances alike) showed their inside (far wheels,
         * bumper backs) under the (708) mirror rule; mode 2 = the car of the
         * Flycast frame.  HH_WM_CULL_MIRROR=1 = old. */
        extern int g_aob_cull_ignore_mirror;
        static int wm_old = -1;
        if (wm_old < 0) { const char *e = getenv("HH_WM_CULL_MIRROR"); wm_old = (e && e[0] == '1'); }
        if (!wm_old) g_aob_cull_ignore_mirror = 1;
        switch (obj->draw_type) {
        case OBJ_DRAW_OPAQUE:
        case OBJ_DRAW_PUNCHTHROUGH:
            if (obj->aob_model)
                aob_render_with_matrix(obj->aob_model, mat);
            break;
        default:
            break;
        }
        g_aob_cull_ignore_mirror = 0;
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
        { const char *bt = getenv("HH_BB_TRACE"); static int n; if (bt && strstr(obj->name, bt) && n++ < 3) fprintf(stderr, "[bb] '%s' mv %.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f | t %.0f %.0f %.0f\n", obj->name, mv[0], mv[4], mv[8], mv[1], mv[5], mv[9], mv[2], mv[6], mv[10], mv[12], mv[13], mv[14]); }
        mat[0]  = mv[0]*s;  mat[1]  = mv[4]*s;  mat[2]  = mv[8]*s;
        mat[4]  = mv[1]*s;  mat[5]  = mv[5]*s;  mat[6]  = mv[9]*s;
        mat[8]  = mv[2]*s;  mat[9]  = mv[6]*s;  mat[10] = mv[10]*s;
        /* (1169) The world is left-handed and the projection mirrors X (661):
         * as aob_sprite_matrix() does for 2D sprites, the view's right is
         * negated to get screen right -- else the quad shows the camera its
         * back, the one-sided cull drops it (Stern Mansion's chandelier
         * flares) and the texture would be mirrored. HH_BB_MIRROR_OLD=1 =
         * the old way. */
        { static int old = -1; if (old < 0) { const char *e = getenv("HH_BB_MIRROR_OLD"); old = (e && e[0] == '1'); }
          if (!old && kmyWorldMirrored()) { mat[0] = -mat[0]; mat[1] = -mat[1]; mat[2] = -mat[2]; } }
        mat[12] = obj->pos[0];
        mat[13] = obj->pos[1];
        mat[14] = obj->pos[2];
        mat[15] = 1.0f;
    } else {
        /* Same ROM-derived euler->rotation terms as the skinned root
         * transform above (DC builder at 0x8c011434), written into the
         * 4x4 column-major layout aob_render_with_matrix expects: the
         * row-major 3x4 element m[r*4+c] goes to mat[c*4+r], matching the
         * OBJ_FLAG_USE_WORLD_MATRIX branch's conversion. */
        float sa = sinf(obj->rot[0]), ca = cosf(obj->rot[0]);
        float sb = sinf(obj->rot[1]), cb = cosf(obj->rot[1]);
        float sc = sinf(obj->rot[2]), cc = cosf(obj->rot[2]);
        mat[0]  = (cb*cc)            * s;   /* m[0] */
        mat[4]  = (cb*sc)            * s;   /* m[1] */
        mat[8]  = (-sb)              * s;   /* m[2] */
        mat[1]  = (sa*sb*cc - ca*sc) * s;   /* m[4] */
        mat[5]  = (sa*sb*sc + ca*cc) * s;   /* m[5] */
        mat[9]  = (sa*cb)            * s;   /* m[6] */
        mat[2]  = (ca*sb*cc + sa*sc) * s;   /* m[8] */
        mat[6]  = (ca*sb*sc - sa*cc) * s;   /* m[9] */
        mat[10] = (ca*cb)            * s;   /* m[10] */
        if (obj->rot_from_file == 2 && !rot_script_old()) {   /* (1330) v x P */
            float q;
            q = mat[1]; mat[1] = mat[4]; mat[4] = q;
            q = mat[2]; mat[2] = mat[8]; mat[8] = q;
            q = mat[6]; mat[6] = mat[9]; mat[9] = q;
        }
        mat[12] = obj->pos[0];
        mat[13] = obj->pos[1];
        mat[14] = obj->pos[2];
        mat[15] = 1.0f;
    }

    { const char *bt = getenv("HH_BB_TRACE"); static int n2;
      if (bt && (obj->flags & OBJ_FLAG_BILLBOARD) && strstr(obj->name, bt) && obj->aob_model && n2++ < 2)
          for (int v = 0; v < obj->aob_model->vertex_count && v < 4; v++) {
              const float *q = &obj->aob_model->vertices[v].x;
              fprintf(stderr, "[bb]   Ecke %d lokal (%.0f %.0f %.0f) -> Welt (%.0f %.0f %.0f), Typ %d\n", v, q[0], q[1], q[2],
                      mat[0]*q[0] + mat[4]*q[1] + mat[8]*q[2] + mat[12], mat[1]*q[0] + mat[5]*q[1] + mat[9]*q[2] + mat[13],
                      mat[2]*q[0] + mat[6]*q[1] + mat[10]*q[2] + mat[14], (int)obj->draw_type);
          } }
    /* (1618) A 2DOB is drawn by the ROM's screen-space branch of
     * FUN_8c0c3fa4 (satz+1 == 1, 0x8c0c4000..: centre projected with F =
     * *0x8c23fcb0, quad laid out around it in the view plane), not through
     * the winding rule (708) -- under the camera-basis matrix every quad
     * showed the cull side (the mirror fix and the det rule cancel), so
     * sign poles and lamp masts vanished.  Billboards are drawn unculled.
     * HH_BB_CULL_OLD=1 = the old way. */
    static int bb_old = -1;
    if (bb_old < 0) { const char *e = getenv("HH_BB_CULL_OLD"); bb_old = (e && e[0] == '1'); }
    extern int g_aob_billboard_nocull;
    if ((obj->flags & OBJ_FLAG_BILLBOARD) && !bb_old) g_aob_billboard_nocull = 1;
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
    g_aob_billboard_nocull = 0;
}

/* (558) Sichtbarkeitspruefung ueber die Bounding-Sphere, die `asw_loader.c`
 * ohnehin in `obj->bounds[0..3]` ablegt (Mittelpunkt + Radius). Ohne
 * gueltigen Kegel oder ohne Radius liefert `camera_sphere_visible()` 1 --
 * es wird also im Zweifel gezeichnet, nie im Zweifel verworfen. */
static int obj_visible(const GameObject *obj)
{
    if (obj->bounds[3] <= 0.0f) return 1;
    return camera_sphere_visible(obj->bounds, obj->bounds[3]);
}

/* (1722) FUN_8c0c3c54 0x8c0c3f..: the running clip's ALLI row (aoa_loader.h)
 * over the object's opacities.  HH_ALLI_OLD=1 = alt (the channel unread). */
static void obj_alli_begin(const GameObject *obj)
{
    static int old = -1;
    if (old < 0) { const char *v = getenv("HH_ALLI_OLD"); old = (v && v[0] == '1'); }
    g_aob_alli = NULL;
    if (old || !obj->anim || obj->anim_clip < 0 || obj->anim_clip >= obj->anim->clip_count) return;
    const AoaClip *c = &obj->anim->clips[obj->anim_clip];
    if (!c->alli || c->frame_count <= 0) return;
    int f = (int)(obj->anim_time * (float)c->fps);
    if (f < 0) f = 0;
    if (f >= c->frame_count) f = c->frame_count - 1;
    g_aob_alli = c->alli + (size_t)f * (size_t)c->bone_count;
    g_aob_alli_n = c->bone_count;
}


void objman_render_all(const ObjectManager *mgr)
{
    // First pass: opaque
    kmySetRenderContext(HH_CTX_OPAQUE0);
    static const char *probe = (const char *)-1;   /* HH_RENDER_PROBE=<Namensteil>: kommt es hier an? */
    if (probe == (const char *)-1) probe = getenv("HH_RENDER_PROBE");
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (probe && strstr(obj->name, probe) && getenv("HH_RENDER_PROBE_POS") && i == atoi(getenv("HH_RENDER_PROBE_POS")))
            fprintf(stderr, "[render-probe] Bild %u: %d pos (%.0f %.0f %.0f)\n", (unsigned)kmyGetFrameCount(), i,
                    obj->pos[0], obj->pos[1], obj->pos[2]);
        if (probe && strstr(obj->name, probe)) {
            static int n = 0;
            if ((n++ % 31) == 0)
                fprintf(stderr, "[render-probe] %d '%s' flags 0x%x rm %d sichtbar %d modell %p bounds r %.0f knoten0 (%.0f %.0f %.0f) anim %p\n", i, obj->name,
                        (unsigned)obj->flags, obj->render_mode, obj_visible(obj), (void *)obj->aob_model, obj->bounds[3],
                        obj->aob_model && obj->aob_model->node_count ? obj->aob_model->nodes[0].world_matrix[3] : 0.0f,
                        obj->aob_model && obj->aob_model->node_count ? obj->aob_model->nodes[0].world_matrix[7] : 0.0f,
                        obj->aob_model && obj->aob_model->node_count ? obj->aob_model->nodes[0].world_matrix[11] : 0.0f,
                        (void *)obj->anim);
            if (probe && obj->aob_model && obj->aob_model->node_count && (n % 31) == 1) {
                const float *L = obj->aob_model->nodes[0].local_matrix;
                fprintf(stderr, "[render-probe]   pos (%.0f %.0f %.0f) rot (%.3f %.3f %.3f) parent0 %d lokal0 t (%.1f %.1f %.1f) r0 (%.2f %.2f %.2f)\n",
                        obj->pos[0], obj->pos[1], obj->pos[2], obj->rot[0], obj->rot[1], obj->rot[2],
                        obj->aob_model->nodes[0].parent, L[3], L[7], L[11], L[0], L[1], L[2]);
            }
        }
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (!asw_slot_visible(i) || !obj_visible(obj)) continue;
        if (obj->draw_type == OBJ_DRAW_OPAQUE || obj->draw_type == OBJ_DRAW_PUNCHTHROUGH) {
            g_aob_alpa0_override = obj->alpa0_set ? obj->alpa0 : -1;   /* (964) */
            g_aob_row_ovr = obj->row_ovr; g_aob_row_mask = obj->row_ovr_mask;   /* (1606) */
            obj_alli_begin(obj);                           /* (1722) */
            if (obj->alpa0_set && obj->aob_model && getenv("HH_MINE_TRACE")) {
                static int n = 0;
                const AOBModel *mm = obj->aob_model;
                if ((n++ % 120) == 0) {
                    int hit = 0;
                    for (int si = 0; si < mm->surface_count && si < AOB_MAX_SURFACES; si++)
                        if (AOB_SURF_ALPHA(mm, si) == (unsigned)obj->alpa0) hit++;
                    fprintf(stderr, "[mine] '%s' gezeichnet: ALPA %d auf %d/%d Oberflaechen (erstes Unterobjekt %d, Oberflaeche 1 -> %d)\n",
                            obj->name, obj->alpa0, hit, mm->surface_count, mm->first_obj_node,
                            mm->surface_count > 1 ? mm->surf_obj_node[1] : -9);
                }
            }
            if (obj->depth_always) kmySetStripDepthAlways(1);   /* (1318) */
            obj_render(obj);
            if (obj->depth_always) kmySetStripDepthAlways(0);
            g_aob_alpa0_override = -1;
            g_aob_row_mask = 0;
            g_aob_alli = NULL;
        }
    }
    // Second pass: transparent (back-to-front)
    kmySetRenderContext(HH_CTX_TRANS0);
    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) continue;
        if (!asw_slot_visible(i) || !obj_visible(obj)) continue;
        if (obj->draw_type == OBJ_DRAW_TRANSPARENT || obj->draw_type == OBJ_DRAW_ADDITIVE) {
            g_aob_alpa0_override = obj->alpa0_set ? obj->alpa0 : -1;   /* (964) */
            g_aob_row_ovr = obj->row_ovr; g_aob_row_mask = obj->row_ovr_mask;   /* (1606) */
            obj_alli_begin(obj);                           /* (1722) */
            if (obj->depth_always) kmySetStripDepthAlways(1);   /* (1318) */
            obj_render(obj);
            if (obj->depth_always) kmySetStripDepthAlways(0);
            g_aob_alpa0_override = -1;
            g_aob_row_mask = 0;
            g_aob_alli = NULL;
        }
    }
}

/* (1330) HH_ROT_SCRIPT_OLD=1: API[19] angles drawn as before */
int rot_script_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_ROT_SCRIPT_OLD"); v = (e && e[0] == '1'); }
    return v;
}

void obj_set_pos(GameObject *obj, float x, float y, float z)
{
    obj->pos[0] = x;
    obj->pos[1] = y;
    obj->pos[2] = z;
}

/* (2025) move an object after objman_update_all() has built its nodes: a pure
 * shift, so it goes onto the finished world matrices as well.  The follow job
 * runs in the draw pass (follow_job.h). */
void obj_move_late(GameObject *obj, float x, float y, float z)
{
    float d[3] = { x - obj->pos[0], y - obj->pos[1], z - obj->pos[2] };
    obj_set_pos(obj, x, y, z);
    AOBModel *m = obj->aob_model;
    if (!m || m->node_count == 0) return;
    for (int i = 0; i < m->node_count; i++)
        for (int k = 0; k < 3; k++) m->nodes[i].world_matrix[3 + 4 * k] += d[k];
    aob_bone_table_sync(m);
}

/* (2098) An object placed by its own world matrix (OBJ_FLAG_USE_WORLD_MATRIX,
 * v' = W * v) whose model has NODES: the draw path of such models reads only
 * the nodes, and objman_update_all() builds those from pos/rot/scale -- so the
 * matrix was lost.  The scan cameras' light cones hung straight down, 1000
 * units long, instead of following the beam.  Called right after the matrix is
 * written; the nodes' row-vector roots are its transpose.
 * HH_WM_NODES_OLD=1 = alt. */
void obj_world_matrix_to_nodes(GameObject *obj)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_WM_NODES_OLD"); old = e && e[0] == '1'; }
    AOBModel *m = obj ? obj->aob_model : NULL;
    if (old || !m || m->node_count == 0 || !(obj->flags & OBJ_FLAG_USE_WORLD_MATRIX)) return;
    const float *w = obj->world_matrix;
    const float root[12] = { w[0], w[4], w[8], w[3], w[1], w[5], w[9], w[7], w[2], w[6], w[10], w[11] };
    for (int i = 0; i < m->node_count; i++) {
        AOBNode *n = &m->nodes[i];
        mul_3x4(n->world_matrix, n->local_matrix, n->parent < 0 ? root : m->nodes[n->parent].world_matrix);
    }
    aob_bone_table_sync(m);
}

void obj_local_to_world(const GameObject *obj, const float in[3], float out[3])
{
    const float x = in[0], y = in[1], z = in[2];
    if (obj->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
        const float *r = obj->world_matrix;
        out[0] = r[0] * x + r[1] * y + r[2]  * z + r[3];
        out[1] = r[4] * x + r[5] * y + r[6]  * z + r[7];
        out[2] = r[8] * x + r[9] * y + r[10] * z + r[11];
        return;
    }
    /* obj_render(): world = mat * v, mat[c*4+r] = m[r*4+c] -- hier die
     * Spalten der dortigen 4x4 ausgeschrieben. */
    float s = (obj->scale != 0.0f) ? obj->scale : 1.0f;
    float sa = sinf(obj->rot[0]), ca = cosf(obj->rot[0]);
    float sb = sinf(obj->rot[1]), cb = cosf(obj->rot[1]);
    float sc = sinf(obj->rot[2]), cc = cosf(obj->rot[2]);
    float m0 = cb*cc, m1 = cb*sc, m2 = -sb;
    float m4 = sa*sb*cc - ca*sc, m5 = sa*sb*sc + ca*cc, m6 = sa*cb;
    float m8 = ca*sb*cc + sa*sc, m9 = ca*sb*sc - sa*cc, m10 = ca*cb;
    /* mat[0]=m0 mat[4]=m1 mat[8]=m2 / mat[1]=m4 mat[5]=m5 mat[9]=m6 /
     * mat[2]=m8 mat[6]=m9 mat[10]=m10; out_r = mat[r]*x + mat[4+r]*y + mat[8+r]*z */
    if (obj->rot_from_file == 2 && !rot_script_old()) {      /* (1330) v x P, as drawn */
        out[0] = s * (m0 * x + m4 * y + m8  * z) + obj->pos[0];
        out[1] = s * (m1 * x + m5 * y + m9  * z) + obj->pos[1];
        out[2] = s * (m2 * x + m6 * y + m10 * z) + obj->pos[2];
        return;
    }
    /* (2021) A model with nodes is drawn by the skinned path, whose root is
     * v x M; only a file angle (rot_from_file) is transposed there (1327).
     * Without this the hull turned AGAINST the drawn object: right at yaw 0
     * and 180, back to front at 90, across it at 45.  Four savestates have the
     * bike's outline (0x8c148cf4) equal to v x M to 0.0.
     * HH_LOCAL_WORLD_OLD=1 = old. */
    static int lw_old = -1;
    if (lw_old < 0) { const char *e = getenv("HH_LOCAL_WORLD_OLD"); lw_old = e && e[0] == '1'; }
    if (!lw_old && obj->rot_from_file == 0 && obj->aob_model && obj->aob_model->node_count > 0) {
        static int tr = -1;
        if (tr < 0) tr = getenv("HH_LOCAL_WORLD_TRACE") ? 1 : 0;
        if (tr && fabsf(sb) > 0.05f) {
            static const GameObject *seen[64]; static int ns; int k = 0;
            while (k < ns && seen[k] != obj) k++;
            if (k == ns && ns < 64) { seen[ns++] = obj;
                /* the drawn root (node 0's world matrix less its local one) against both readings */
                const AOBModel *md = obj->aob_model; const float *w = md->nodes[0].world_matrix, *l = md->nodes[0].local_matrix;
                float rx0 = l[0]*m0 + l[1]*m4 + l[2]*m8, rz0 = l[0]*m2 + l[1]*m6 + l[2]*m10;       /* v x M */
                float tx0 = l[0]*m0 + l[1]*m1 + l[2]*m2, tz0 = l[0]*m8 + l[1]*m9 + l[2]*m10;       /* M x v */
                fprintf(stderr, "[ltw]   gezeichnet x-Achse (%.2f %.2f), vxM (%.2f %.2f), Mxv (%.2f %.2f), Flaggen %#x\n", w[0], w[2], rx0, rz0, tx0, tz0, (unsigned)obj->flags);
                fprintf(stderr, "[ltw] '%s' (%.0f %.0f %.0f) rot %.2f %.2f %.2f Huellen %d\n", obj->name, obj->pos[0], obj->pos[1], obj->pos[2],
                        obj->rot[0], obj->rot[1], obj->rot[2], obj->aob_model->hull_count); }
        }
        out[0] = s * (m0 * x + m4 * y + m8  * z) + obj->pos[0];
        out[1] = s * (m1 * x + m5 * y + m9  * z) + obj->pos[1];
        out[2] = s * (m2 * x + m6 * y + m10 * z) + obj->pos[2];
        return;
    }
    out[0] = s * (m0 * x + m1 * y + m2  * z) + obj->pos[0];
    out[1] = s * (m4 * x + m5 * y + m6  * z) + obj->pos[1];
    out[2] = s * (m8 * x + m9 * y + m10 * z) + obj->pos[2];
}

void obj_set_rot(GameObject *obj, float rx, float ry, float rz)
{
    obj->rot_from_file = 0;                         /* (1327) */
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
    /* Was `-atan2f(dx, dz)` -- a third, mutually inconsistent spelling of
     * the same facing formula (the other two sites had it unnegated). See
     * obj_yaw_for_direction() in object.h. */
    obj->rot[1] = obj_yaw_for_direction(dx, dz);
    obj->rot[0] = atan2f(dy, dist);
}

#include "hero_crouch.h"
float obj_hip_height(const GameObject *o)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HIP_OLD"); old = e && e[0] == '1'; }
    if (old || !o) return 0.0f;
    int ps = asb_get_player_slot();
    if (ps >= 0 && objman_get(objman_get_global(), ps) == o) return hero_hip_height();
    if (o->anim && o->anim_clip >= 0 && o->anim_clip < o->anim->clip_count) {
        const AoaClip *c = &o->anim->clips[o->anim_clip];
        if (c->height_track && c->frame_count > 0) {
            int f = (int)(o->anim_time * (float)(c->fps > 0 ? c->fps : 30)) % c->frame_count;
            float h = c->height_track[f < 0 ? 0 : f];
            if (h >= 5.0f && h <= 250.0f) return h;
        }
    }
    return 97.6f;
}
