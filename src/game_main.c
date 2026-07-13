#include "game.h"
#include "config.h"
#include <math.h>
#include "kamui2.h"
#include "shinobi.h"
#include "ahf_manager.h"
#include "aob_loader.h"
#include "sh4math.h"
#include "camera.h"
#include "scene_manager.h"
#include "memory.h"
#include "object.h"
#include "asw_loader.h"
#include "audio64.h"
#include "positional_audio.h"
#include "asb_vm.h"
#include "debug_overlay.h"
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <string.h>
#include <strings.h>
#include <stddef.h>
#include <stdio.h>
#include <signal.h>

static volatile int g_save_screenshot_flag = 0;
static void sig_usr1(int s) { (void)s; g_save_screenshot_flag = 1; }

// Scene context — mirrors the `param_1` layout in FUN_8c11eca4
typedef struct {
    uint32_t flags[0x100];
} SceneContext;

static SceneContext g_scene;

static int g_scene_inited = 0;
static int g_running = 0;

// AHF archives to cycle through
static const char *g_ahf_list[] = {
    "HEADHUNTER.AHF",
    "MAINMENU.AHF",
    "VRMENU.AHF",
    "HIGHPOLY.AHF",
    "INTERMISSION.AHF",
    "HERO.AHF",
    "ENEMIES.AHF",
    "BEACHAREA.AHF",
    "FACTORYAREA.AHF",
    "RACE.AHF",
    "ANGELA_F1.AHF",
    // Level-specific archives (ASW + textures bundled together)
    "S05_LAB.AHF",
    "S22_GS.AHF",
    "S27_HQ_1.AHF",
    "S27_HQ_2.AHF",
    "S27_HQ_3.AHF",
    "S28_30_HQ_4.AHF",
    "S37_39_MALL_MF.AHF",
    "S37_39_MALL_BAS.AHF",
    "S37_39_MALL_GAR.AHF",
    "S37_39_MALL_SEWER.AHF",
    "S37_39_MALL_SF.AHF",
    "S37_39_MALL_SHOP.AHF",
    "S37_39_MALL_STAIRS.AHF",
    "S41_46_BANK.AHF",
    "S47_FA.AHF",
    "S48_HQ_1.AHF",
    "S48_HQ_2.AHF",
    "S48_HQ_3.AHF",
    "S48_HQ_4.AHF",
    "S52_BOMB_SEWER_1.AHF",
};
static int g_ahf_count = sizeof(g_ahf_list) / sizeof(g_ahf_list[0]);
static int g_current_ahf = 0;

// Render modes
enum { RENDER_PVR_GRID = 0, RENDER_AOB, RENDER_COMBINED };

static Camera g_cam;

// --- Combined browser entry list ---
#define MAX_SCENE_BROWSER 2048
typedef enum { ENTRY_PVR, ENTRY_AOB } BrowserEntryType;
typedef struct {
    BrowserEntryType type;
    char name[64];
    char path[256];          // AHF path (for AOB)
    uint32_t vram;           // VRAM handle (for PVR)
} BrowserEntry;

static BrowserEntry g_entries[MAX_SCENE_BROWSER];
static int g_entry_count = 0;
static int g_page = 0;
static int g_cursor = 0;     // cursor within current page
static int g_grid_cols = 6;
static int g_grid_rows = 5;
static int g_tiles_per_page = 0;

static int g_render_mode = RENDER_PVR_GRID;
static int g_jack_view = 0; // J loaded JACK.AOB — render cached model directly
static int g_show_bones = 0; // B toggles bone hierarchy overlay

// Used by post-render hook to draw bones after context flush, before swap
static const AOBModel *g_bone_draw_model = NULL;

// Browser scene animation state (for single AOB viewer mode)
static AoaAnim *g_browser_anim = NULL;
static float g_browser_anim_time = 0;
static int g_browser_anim_playing = 0;
static char g_browser_anim_path[256] = "";

// Cached AOB model for the browser viewer (avoid reloading every frame)
// Multi-slot AOB model cache for browser viewer (avoids reloading every frame)
#define AOB_CACHE_SIZE 48
static struct {
    char path[256];
    AOBModel *model;
} g_aob_cache[AOB_CACHE_SIZE];

// Quaternion SLERP and keyframe-to-matrix (local copies of object.c statics)
static void browser_slerp_q(float *qx, float *qy, float *qz, float *qw,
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

static void browser_kf_to_matrix(float *m, const AoaBoneKeyframe *kf)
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

// browser_mul_3x4: compose a (parent) × b (child).  See aob_loader.c for derivation.
static void browser_mul_3x4(float out[12], const float a[12], const float b[12])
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
    out[3]  = a[0]*b[3] + a[1]*b[7] + a[2]*b[11] + a[3];
    out[7]  = a[4]*b[3] + a[5]*b[7] + a[6]*b[11] + a[7];
    out[11] = a[8]*b[3] + a[9]*b[7] + a[10]*b[11] + a[11];
}

// Apply browser animation state to an AOBModel (bone matrices only, no object wrapper)
static void browser_update_anim_model(AOBModel *model, float dt)
{
    if (!g_browser_anim_playing || !g_browser_anim || !model)
        return;
    if (g_browser_anim->clip_count <= 0) return;
    AoaClip *clip = &g_browser_anim->clips[0];
    if (!clip->keyframes || clip->frame_count <= 0 || clip->bone_count <= 0) return;

    g_browser_anim_time += dt;
    float frame_float = g_browser_anim_time * clip->fps;
    int frame_a = (int)frame_float;
    int frame_b = frame_a + 1;
    float frac = frame_float - frame_a;

    if (frame_a >= clip->frame_count) {
        frame_a = 0;
        frame_b = 1;
        g_browser_anim_time = 0;
    }
    if (frame_b >= clip->frame_count) frame_b = frame_a;

    int bone_count = clip->bone_count;
    if (bone_count > model->node_count) bone_count = model->node_count;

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
            browser_slerp_q(&interp.qx, &interp.qy, &interp.qz, &interp.qw,
                    ka->qx, ka->qy, ka->qz, ka->qw,
                    kb->qx, kb->qy, kb->qz, kb->qw, frac);
        }

        browser_kf_to_matrix(model->nodes[bi].local_matrix, &interp);
    }
}

// Recompute world transforms for a model's bone hierarchy (standalone, no GameObject)
static void browser_update_bone_world(AOBModel *model)
{
    if (!model) return;
    for (int ni = 0; ni < model->node_count; ni++) {
        AOBNode *n = &model->nodes[ni];
        if (n->parent < 0) {
            memcpy(n->world_matrix, n->local_matrix, sizeof(float) * 12);
        } else {
            AOBNode *parent = &model->nodes[n->parent];
            browser_mul_3x4(n->world_matrix, parent->world_matrix, n->local_matrix);
        }
    }
    aob_bone_table_sync(model);
}

static void browser_clear_aob_cache(void)
{
    for (int i = 0; i < AOB_CACHE_SIZE; i++) {
        if (g_aob_cache[i].model) {
            free(g_aob_cache[i].model);
            g_aob_cache[i].model = NULL;
        }
        g_aob_cache[i].path[0] = '\0';
    }
}

static AOBModel *browser_get_aob(const char *path)
{
    if (!path) return NULL;
    // Search existing slots
    for (int i = 0; i < AOB_CACHE_SIZE; i++) {
        if (g_aob_cache[i].model && strcmp(g_aob_cache[i].path, path) == 0)
            return g_aob_cache[i].model;
    }
    // Load into first free slot
    for (int i = 0; i < AOB_CACHE_SIZE; i++) {
        if (!g_aob_cache[i].model) {
            AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
            if (m && aob_load(path, m)) {
                aob_bind_textures(m);
                strncpy(g_aob_cache[i].path, path, sizeof(g_aob_cache[i].path) - 1);
                g_aob_cache[i].model = m;
                return m;
            }
            free(m);
            return NULL;
        }
    }
    // All slots full — replace slot 0 (oldest)
    if (g_aob_cache[0].model) {
        free(g_aob_cache[0].model);
        g_aob_cache[0].model = NULL;
    }
    g_aob_cache[0].path[0] = '\0';
    AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
    if (m && aob_load(path, m)) {
        aob_bind_textures(m);
        strncpy(g_aob_cache[0].path, path, sizeof(g_aob_cache[0].path) - 1);
        g_aob_cache[0].model = m;
        return m;
    }
    free(m);
    return NULL;
}

static void cache_browser_list(void)
{
    int ahf_count = game_ahf_entry_count();
    int pvr_idx = 0;
    g_entry_count = 0;

    for (int i = 0; i < ahf_count && g_entry_count < MAX_SCENE_BROWSER; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int len = strlen(path);
        if (len < 5) continue;

        if (strcasecmp(path + len - 4, ".PVR") == 0) {
            kmyTextureLoadFromAhf(path);
            uint32_t vram = kmyGetCachedTextureVRAM(pvr_idx);
            if (vram) {
                BrowserEntry *e = &g_entries[g_entry_count++];
                e->type = ENTRY_PVR;
                e->vram = vram;
                const char *slash = strrchr(path, '\\');
                const char *base = slash ? slash + 1 : path;
                strncpy(e->name, base, sizeof(e->name) - 1);
            }
            pvr_idx++;
        } else if (strcasecmp(path + len - 4, ".AOB") == 0) {
            BrowserEntry *e = &g_entries[g_entry_count++];
            e->type = ENTRY_AOB;
            e->vram = 0;
            strncpy(e->path, path, sizeof(e->path) - 1);
            const char *slash = strrchr(path, '\\');
            const char *base = slash ? slash + 1 : path;
            strncpy(e->name, base, sizeof(e->name) - 1);
        }
    }

    g_tiles_per_page = g_grid_cols * g_grid_rows;
    fprintf(stderr, "[scene] Cached %d browser entries (%d per page)\n",
            g_entry_count, g_tiles_per_page);
}

static int browser_entry_count(BrowserEntryType type)
{
    if (type < 0) return g_entry_count;
    int count = 0;
    for (int i = 0; i < g_entry_count; i++)
        if (g_entries[i].type == type) count++;
    return count;
}

static int browser_entry_index(BrowserEntryType type, int nth)
{
    int found = 0;
    for (int i = 0; i < g_entry_count; i++) {
        if (g_entries[i].type == type) {
            if (found == nth) return i;
            found++;
        }
    }
    return -1;
}

static void reload_ahf(int index)
{
    if (index < 0 || index >= g_ahf_count) return;
    game_ahf_close();
    kmyTextureCacheClear();
    browser_clear_aob_cache();
    g_entry_count = 0;
    g_page = 0;
    g_cursor = 0;
    char buf[256];
    snprintf(buf, sizeof(buf), "Headhunter PC [%s]", g_ahf_list[index]);
    kmySetWindowTitle(buf);
    char load_name[256];
    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[index]);
    if (!game_ahf_load(load_name)) {
        fprintf(stderr, "[scene] Failed to load %s\n", g_ahf_list[index]);
        kmySetWindowTitle("Headhunter PC");
        return;
    }
    cache_browser_list();
}

// --- Stub implementations (declarations from game.h) ---

int FUN_8c11fdda(void *a, int b, int c, int d, int e, int f, int g, void *h, int i)
{
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;
    return 1;
}
void FUN_8c159fc0(void *a) { (void)a; }
void FUN_8c159e20(void *a) { (void)a; }
void FUN_8c11ff4c(void *a, float *b) { (void)a;(void)b; }
void FUN_8c0e4006(void) {}
void FUN_8c15a220(void *a) { (void)a; }
void FUN_8c15a3c0(void *a) { (void)a; }
void FUN_8c016df8(void)
{
    // Set projection FOV based on TV region flag.
    // Original Dreamcast code: DAT_8c149f5c == 0 → 50° (PAL), else → 60° (NTSC).
    // Also wrote to DAT_8c147b28-44 globals used by the PVR hardware renderer.
    // On PC we update the active camera instead.
    static int prev_flag = -1;
    if (DAT_8c149f5c != prev_flag) {
        Camera *cam = camera_get_active();
        if (cam) {
            float fov_deg = DAT_8c149f5c ? 60.0f : 50.0f;
            camera_set_perspective(cam, fov_deg * 3.14159f / 180.0f,
                                   cam->aspect, cam->near_clip, cam->far_clip);
        }
        prev_flag = DAT_8c149f5c;
    }
}
int  FUN_8c11ec78(void *a, int i) { (void)a;(void)i; return 0; }
int  FUN_8c11fe12(void *a, int i) { (void)a;(void)i; return 0; }
void FUN_8c11fe2e(void *a, int i, void *b, int s, int x, int y)
    { (void)a;(void)i;(void)b;(void)s;(void)x;(void)y; }
void FUN_8c15f1a6(void *b, int s) { (void)b;(void)s; }
void FUN_8c122784(void *a, void *b, int s) { (void)a;(void)b;(void)s; }
void FUN_8c11e482(void *a) { (void)a; }
int  FUN_8c11fef2(void *a) { (void)a; return 1; }
int  FUN_8c11fed4(void *a) { (void)a; return 1; }
void FUN_8c11ec14(void *a, int i) { (void)a;(void)i; }

void FUN_8c11eca4(uint32_t *ctx, void (*callback)(uint32_t*))
{
    // --- Audio buffer computation (original Ghidra lines 74-310) ---
    int w   = (int)ctx[3];
    int h   = (int)ctx[4];
    int st  = (w + 15) & ~15;       // 16-byte aligned stride
    float r = w >= h ? (float)w / (float)h : (float)h / (float)w;

    _DAT_8c30f724 = (uint32_t)((float)st * r * 0.5f + 0.5f);
    _DAT_8c30f728 = (uint32_t)((float)st * r * 0.5f + 0.5f);
    _DAT_8c30f72c = (uint32_t)((float)st * r * 0.5f + 0.5f);
    _DAT_8c30f730 = (uint32_t)((float)st * (float)h * 0.125f + 0.5f);
    // --- end audio buf section ---

    void *scene_ctx = (void*)(intptr_t)ctx[2];
    ctx[0xcf] = 1;  // running flag

    // Main render loop — delegates to our existing scene system.
    // On Dreamcast this loop constructed TA command buffers, issued QACR
    // store-queue burst writes, and drove AICA audio DMA from circular
    // buffers; all of that is handled by kamui2/audio64/SDL on PC.
    do {
        if (ctx[0xcf] == 0) break;

        int ready = FUN_8c11fdda(scene_ctx, 0, 0, 0, w, h, 0x280,
                                 &ctx[ctx[0x3c] * 8 + 0x49], 2);
        ctx[0x3c] = (ctx[0x3c] + 1) & 1;

        if (ready) {
            game_main_loop();
            FUN_8c016df8();
        }

        // Scene object processing (audio DMA on DC — stubbed for now)
        for (uint32_t i = 0; i < ctx[7]; i++) {
            if (!FUN_8c11ec78(ctx, (int)i)) continue;
            FUN_8c11fe12(scene_ctx, (int)i);
            // original body: AICA circular-buffer DMA via FUN_8c122784
        }

        FUN_8c11e482(ctx);
        if (callback) callback(ctx);
        while (!FUN_8c11fef2(scene_ctx)) {}
    } while (FUN_8c11fed4(scene_ctx));

    // Cleanup all objects
    for (uint32_t i = 0; i < ctx[7]; i++) {
        if (FUN_8c11ec78(ctx, (int)i))
            FUN_8c11ec14(ctx, (int)i);
    }
}

// ================================================================
// Browser Scene — wraps the original texture/AHF/AOB browser
// ================================================================

static int browser_prev_tab = 0, browser_prev_left = 0, browser_prev_right = 0;
static int browser_prev_space = 0, browser_prev_r = 0, browser_prev_l = 0, browser_prev_j = 0, browser_prev_b = 0;
static int browser_prev_p = 0;
static int browser_prev_f1 = 0;
static uint32_t browser_gp_prev_buttons = 0;
static int browser_cam_inited = 0;

static void browser_post_render_hook(void); // forward decl

static int browser_scene_init(void)
{
    memset(&g_scene, 0, sizeof(g_scene));
    g_scene.flags[7] = 64;
    g_scene.flags[3] = 640;
    g_scene.flags[4] = 480;
    g_scene.flags[0xcf] = 1;
    g_scene.flags[0x7d + 1] = 0x00008000;

    // Compute audio buffer sizes from display dims (mirrors FUN_8c11eca4 init)
    {
        int w = (int)g_scene.flags[3], h = (int)g_scene.flags[4];
        int st = (w + 15) & ~15;
        float r = w >= h ? (float)w / (float)h : (float)h / (float)w;
        _DAT_8c30f724 = (uint32_t)((float)st * r * 0.5f + 0.5f);
        _DAT_8c30f728 = (uint32_t)((float)st * r * 0.5f + 0.5f);
        _DAT_8c30f72c = (uint32_t)((float)st * r * 0.5f + 0.5f);
        _DAT_8c30f730 = (uint32_t)((float)st * (float)h * 0.125f + 0.5f);
    }

    g_current_ahf = g_config.ahf_index;
    if (g_current_ahf < 0 || g_current_ahf >= g_ahf_count) g_current_ahf = 0;
    reload_ahf(g_current_ahf);

    camera_init(&g_cam);
    camera_set_active(&g_cam);
    camera_set_type(&g_cam, CAMERA_FOLLOW);
    {
        float fov = g_config.fov_degrees * 3.14159f / 180.0f;
        camera_set_perspective(&g_cam, fov, 640.0f/480.0f, 1.0f, 1000.0f);
    }
    browser_cam_inited = 1;

    kmySetPostRenderHook(browser_post_render_hook);

    return 1;
}

// Track dt for browser animation (render doesn't get dt, but update does)
static float g_last_browser_dt = 0;

// Load matching AOA animation for a browser AOB path
static void browser_load_aoa_for_path(const char *aob_path)
{
    if (!aob_path) return;
    // Build AOA path from AOB path (replace extension)
    char aoa_path[256];
    strncpy(aoa_path, aob_path, sizeof(aoa_path) - 1);
    char *dot = strrchr(aoa_path, '.');
    if (!dot) return;

    // Skip if already loaded
    if (strcmp(g_browser_anim_path, aoa_path) == 0) return;

    // Free old animation
    if (g_browser_anim) {
        aoa_anim_free(g_browser_anim);
        free(g_browser_anim);
        g_browser_anim = NULL;
    }
    g_browser_anim_path[0] = '\0';

    // Try .AOA first, then .AIA
    strcpy(dot, ".AOA");
    g_browser_anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
    if (g_browser_anim && aoa_parse(aoa_path, g_browser_anim) != 0) {
        aoa_anim_free(g_browser_anim);
        free(g_browser_anim);
        g_browser_anim = NULL;
        strcpy(dot, ".AIA");
        g_browser_anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
        if (g_browser_anim && aoa_parse(aoa_path, g_browser_anim) != 0) {
            aoa_anim_free(g_browser_anim);
            free(g_browser_anim);
            g_browser_anim = NULL;
        }
    }

    if (g_browser_anim) {
        strncpy(g_browser_anim_path, aoa_path, sizeof(g_browser_anim_path) - 1);
        g_browser_anim_time = 0;
        g_browser_anim_playing = 1;
        fprintf(stderr, "[browser] Loaded anim: %s (%d clips)\n",
                aoa_path, g_browser_anim->clip_count);
    }
}

static int browser_scene_update(float dt)
{
    g_last_browser_dt = dt;

    /* Gamepad button edge detection */
    uint32_t gp_pressed = g_input.gp_buttons & ~browser_gp_prev_buttons;
    browser_gp_prev_buttons = g_input.gp_buttons;
#define GP_BTN(b) ((uint32_t)1u << (b))

    if (g_input.keys[SDL_SCANCODE_L] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_START))) {
        if (!browser_prev_l) {
            int cur = scene_get_current();
            int next = (cur == SCENE_BROWSER) ? SCENE_LEVEL : SCENE_BROWSER;
            scene_set(next);
            fprintf(stderr, "[scene] Switched to %s\n", scene_get_name(next));
        }
        browser_prev_l = 1;
    } else {
        browser_prev_l = 0;
    }

    if (g_input.keys[SDL_SCANCODE_R]) {
        if (!browser_prev_r) {
            g_render_mode = (g_render_mode + 1) % 3;
            g_cursor = 0;
            g_jack_view = 0;
            g_browser_anim_path[0] = '\0';
            const char *names[] = {"PVR Grid", "AOB Viewer", "Combined"};
            fprintf(stderr, "[scene] Mode: %s\n", names[g_render_mode]);
        }
        browser_prev_r = 1;
    } else {
        browser_prev_r = 0;
    }

    if (g_input.keys[SDL_SCANCODE_SPACE] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_LEFTSHOULDER))) {
        if (!browser_prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[scene] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            reload_ahf(g_current_ahf);
            g_render_mode = RENDER_PVR_GRID;
            g_jack_view = 0;
            g_browser_anim_path[0] = '\0';

        }
        browser_prev_space = 1;
    } else {
        browser_prev_space = 0;
    }

    // J — load JACK.AOB from HERO.AHF for bone hierarchy inspection
    if (g_input.keys[SDL_SCANCODE_J]) {
        if (!browser_prev_j) {
            int saved_ahf = g_current_ahf;
            char load_name[256];
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[5]); // HERO.AHF
            if (game_ahf_load(load_name)) {
                g_current_ahf = 5;
                AOBModel *jack_model = browser_get_aob("OBJECT\\JACK\\JACKHALFACTION.AOB");
                if (jack_model) {
                    /* JACKHALFACTION.AOB bundles every weapon Jack can ever carry as
                     * submeshes (see AGENTS.md); the real game hides them all via an
                     * ASB script call this raw inspection path never runs, so without
                     * this they'd all render at once (the "starburst" look). */
                    aob_set_surfaces_visible_by_prefix(jack_model, "Wp_", 0);
                    aob_set_surfaces_visible_by_prefix(jack_model, "WP_", 0);
                }
                snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[saved_ahf]);
                game_ahf_load(load_name);
                g_current_ahf = saved_ahf;
                g_render_mode = RENDER_AOB;
                g_jack_view = 1;
                g_browser_anim_path[0] = '\0';
                fprintf(stderr, "[browser] JACKHALFACTION.AOB loaded for inspection\n");
            }
        }
        browser_prev_j = 1;
    } else {
        browser_prev_j = 0;
    }

    // B — toggle bone hierarchy overlay (AOB viewer only)
    if (g_input.keys[SDL_SCANCODE_B]) {
        if (!browser_prev_b) {
            g_show_bones = !g_show_bones;
            fprintf(stderr, "[browser] Bones %s\n", g_show_bones ? "ON" : "OFF");
        }
        browser_prev_b = 1;
    } else {
        browser_prev_b = 0;
    }

    // P — save screenshot (also SIGUSR1, for scripted testing)
    if (g_save_screenshot_flag) {
        g_save_screenshot_flag = 0;
        kmySaveScreenshot("/tmp/hh_shot.ppm");
    }
    if (g_input.keys[SDL_SCANCODE_P]) {
        if (!browser_prev_p) {
            kmySaveScreenshot("/tmp/hh_shot.ppm");
        }
        browser_prev_p = 1;
    } else {
        browser_prev_p = 0;
    }

    // F1 — toggle debug overlay (entity inspector, script trace, draw-call stats)
    if (g_input.keys[SDL_SCANCODE_F1]) {
        if (!browser_prev_f1) {
            debug_overlay_toggle();
            fprintf(stderr, "[browser] Debug overlay %s\n", debug_overlay_enabled() ? "ON" : "OFF");
        }
        browser_prev_f1 = 1;
    } else {
        browser_prev_f1 = 0;
    }

    int display_count;
    switch (g_render_mode) {
    case RENDER_PVR_GRID: display_count = browser_entry_count(ENTRY_PVR); break;
    case RENDER_AOB:      display_count = browser_entry_count(ENTRY_AOB); break;
    default:              display_count = g_entry_count; break;
    }

    if (g_render_mode == RENDER_AOB) {
        if (g_input.mouse_buttons & (1 << SDL_BUTTON_LEFT)) {
            camera_orbit(&g_cam, g_input.mouse_dx * 0.005f, g_input.mouse_dy * 0.005f);
        }
        if (g_input.mouse_dy != 0 && !(g_input.mouse_buttons & (1 << SDL_BUTTON_LEFT))) {
            camera_dolly(&g_cam, -g_input.mouse_dy * 0.1f);
        }
        /* Right stick — orbit */
        if (g_input.gp_right_x != 0.0f || g_input.gp_right_y != 0.0f)
            camera_orbit(&g_cam, g_input.gp_right_x * 2.0f * dt, g_input.gp_right_y * 2.0f * dt);
        /* Triggers — zoom */
        {
            float trig = g_input.gp_trigger_r - g_input.gp_trigger_l;
            if (trig != 0.0f)
                camera_dolly(&g_cam, trig * g_cam.distance * 3.0f * dt);
        }

        if (g_input.keys[SDL_SCANCODE_RIGHT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))) {
            if (!browser_prev_right && display_count > 0) {
                g_cursor = (g_cursor + 1) % display_count;
                g_jack_view = 0;
                g_browser_anim_path[0] = '\0';
            }
            browser_prev_right = 1;
        } else if (g_input.keys[SDL_SCANCODE_LEFT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_LEFT))) {
            if (!browser_prev_left && display_count > 0) {
                g_cursor = (g_cursor - 1 + display_count) % display_count;
                g_jack_view = 0;
                g_browser_anim_path[0] = '\0';
            }
            browser_prev_left = 1;
        } else {
            browser_prev_right = 0;
            browser_prev_left = 0;
        }

        // Advance animation in AOB viewer mode
        if (!g_jack_view && g_render_mode == RENDER_AOB) {
            int aob_count = browser_entry_count(ENTRY_AOB);
            if (aob_count > 0 && g_cursor < aob_count) {
                int ai = browser_entry_index(ENTRY_AOB, g_cursor);
                if (ai >= 0) {
                    browser_load_aoa_for_path(g_entries[ai].path);
                    AOBModel *model = browser_get_aob(g_entries[ai].path);
                    if (model) {
                        browser_update_anim_model(model, g_last_browser_dt);
                        browser_update_bone_world(model);
                    }
                }
            }
        }
    } else {
        int pages = (display_count + g_tiles_per_page - 1) / g_tiles_per_page;
        if (g_input.keys[SDL_SCANCODE_TAB] || g_input.keys[SDL_SCANCODE_RIGHT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))) {
            if (!browser_prev_tab && !browser_prev_right && pages > 0) {
                g_page = (g_page + 1) % pages;
                fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
            }
            browser_prev_tab = g_input.keys[SDL_SCANCODE_TAB];
            browser_prev_right = g_input.keys[SDL_SCANCODE_RIGHT];
        } else if (g_input.keys[SDL_SCANCODE_LEFT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_LEFT))) {
            if (!browser_prev_left && pages > 0) {
                g_page = (g_page - 1 + pages) % pages;
                fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
            }
            browser_prev_left = 1;
        } else {
            browser_prev_tab = 0; browser_prev_left = 0; browser_prev_right = 0;
        }
    }

#undef GP_BTN
    return 1;
}

static void browser_draw_placeholder(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t header[8] = {0};
    header[0] = (1 << 3);
    kmStartStrip(NULL, header);
    kmySubmitVertex((float)x,    (float)y,    0, 0, 0, r, g, b, 255);
    kmySubmitVertex((float)(x+w),(float)y,    0, 1, 0, r, g, b, 255);
    kmySubmitVertex((float)x,    (float)(y+h),0, 0, 1, r, g, b, 255);
    kmySubmitVertex((float)(x+w),(float)(y+h),0, 1, 1, r, g, b, 255);
    uint32_t sd[8];
    memset(sd, 0, sizeof(sd));
    sd[2] = 0x00200000;
    sd[6] = 0x00000000;
    sd[7] = 0;
    kmChangeStripTextureSurface(g_scene.flags + 0x7d, 0, sd);
    kmContinuePass((int*)(g_scene.flags + 1));
}

// Post-render hook — bone overlay + AOB thumbnails after context flush, before swap
static void browser_post_render_hook(void)
{
    // --- Bone hierarchy overlay ---
    if (g_show_bones && g_bone_draw_model)
        aob_draw_bones(g_bone_draw_model);

    debug_overlay_draw();

    // --- AOB thumbnails in combined-mode grid ---
    if (g_render_mode != RENDER_COMBINED) return;

    int tile_w = 80, tile_h = 60, gap_x = 16, gap_y = 24;
    int grid_w = g_grid_cols * (tile_w + gap_x) - gap_x;
    int grid_h = g_grid_rows * (tile_h + gap_y) - gap_y;
    int ox = (640 - grid_w) / 2;
    int oy = (480 - grid_h) / 2 + 20;

    int pages = (g_entry_count + g_tiles_per_page - 1) / g_tiles_per_page;
    if (pages == 0) return;
    if (g_page >= pages) return;
    int start = g_page * g_tiles_per_page;

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    // Save viewport, we'll restore at end
    GLint old_vp[4];
    glGetIntegerv(GL_VIEWPORT, old_vp);

    for (int i = 0; i < g_tiles_per_page && (start + i) < g_entry_count; i++) {
        int entry_idx = start + i;
        if (entry_idx < 0) continue;
        BrowserEntry *e = &g_entries[entry_idx];
        if (e->type != ENTRY_AOB) continue;

        int col = i % g_grid_cols;
        int row = i / g_grid_cols;
        int tx = ox + col * (tile_w + gap_x);
        int ty = oy + row * (tile_h + gap_y);

        AOBModel *model = browser_get_aob(e->path);
        if (!model || model->vertex_count == 0) continue;

        // Per-tile viewport (OpenGL Y=0 at BOTTOM, grid uses Y=0 at TOP)
        glViewport(tx, old_vp[3] - ty - tile_h, tile_w, tile_h);

        // Orthographic projection centered on model, scaled to fit
        float extent = model->bbox_extent;
        float half = extent * 0.6f;
        float aspect = (float)tile_w / (float)tile_h;
        float left = -half * aspect, right = half * aspect;
        float bottom = -half, top = half;
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(left, right, bottom, top, -extent * 2, extent * 2);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        // Center model in view
        glTranslatef(-model->center[0], -model->center[1], -model->center[2]);

        // Rotate for a 3/4 view
        glRotatef(-30.0f, 1.0f, 0.0f, 0.0f);
        glRotatef(45.0f, 0.0f, 1.0f, 0.0f);

        aob_render_wireframe_gl(model);
    }

    // Restore state
    glViewport(old_vp[0], old_vp[1], old_vp[2], old_vp[3]);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

static void browser_scene_render(void)
{
    g_bone_draw_model = NULL;

    if (g_render_mode == RENDER_AOB) {
        camera_update(&g_cam, kmyGetDeltaTime());
        camera_apply(&g_cam);

        kmySetRenderContext(HH_CTX_OPAQUE0);

        if (g_jack_view) {
            AOBModel *m = browser_get_aob("OBJECT\\JACK\\JACKHALFACTION.AOB");
            if (m) {
                aob_render_skinned(m);
                g_bone_draw_model = m;
            }
        } else {
            int aob_count = browser_entry_count(ENTRY_AOB);
            if (aob_count > 0 && g_cursor < aob_count) {
                int ai = browser_entry_index(ENTRY_AOB, g_cursor);
                if (ai >= 0) {
                    AOBModel *model = browser_get_aob(g_entries[ai].path);
                    if (model) {
                        aob_render_skinned(model);
                        g_bone_draw_model = model;
                    }
                }
            }
        }

        kmySetRenderContext(HH_CTX_LIST);
        return;
    }

    // Grid render (PVR_GRID or COMBINED)
    int pvr_count = browser_entry_count(ENTRY_PVR);
    int total_count = (g_render_mode == RENDER_PVR_GRID) ? pvr_count : g_entry_count;
    int pages = (total_count + g_tiles_per_page - 1) / g_tiles_per_page;
    if (pages == 0) return;
    if (g_page >= pages) g_page = pages - 1;

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    int tile_w = 80, tile_h = 60, gap_x = 16, gap_y = 24;
    int grid_w = g_grid_cols * (tile_w + gap_x) - gap_x;
    int grid_h = g_grid_rows * (tile_h + gap_y) - gap_y;
    int ox = (640 - grid_w) / 2;
    int oy = (480 - grid_h) / 2 + 20;
    int start = g_page * g_tiles_per_page;

    for (int i = 0; i < g_tiles_per_page && (start + i) < total_count; i++) {
        int entry_idx;
        if (g_render_mode == RENDER_PVR_GRID) {
            entry_idx = browser_entry_index(ENTRY_PVR, start + i);
        } else {
            entry_idx = start + i;
        }

        if (entry_idx < 0) continue;
        BrowserEntry *e = &g_entries[entry_idx];

        int col = i % g_grid_cols;
        int row = i / g_grid_cols;
        int x = ox + col * (tile_w + gap_x);
        int y = oy + row * (tile_h + gap_y);

        if (e->type == ENTRY_PVR) {
            uint32_t sd[8];
            memset(sd, 0, sizeof(sd));
            sd[2] = 0x00200000;
            sd[6] = 0x00000000;
            sd[7] = e->vram;

            uint32_t header[8] = {0};
            header[0] = (1 << 3);
            kmStartStrip(NULL, header);
            kmySubmitVertex((float)x,          (float)y,        0, 0, 0, 255,255,255,255);
            kmySubmitVertex((float)(x+tile_w), (float)y,        0, 1, 0, 255,255,255,255);
            kmySubmitVertex((float)x,          (float)(y+tile_h),0, 0, 1, 255,255,255,255);
            kmySubmitVertex((float)(x+tile_w), (float)(y+tile_h),0, 1, 1, 255,255,255,255);
            kmChangeStripTextureSurface(g_scene.flags + 0x7d, 0, sd);
            kmContinuePass((int*)(g_scene.flags + 1));
        } else {
            browser_draw_placeholder(x, y, tile_w, tile_h, 64, 96, 160);
        }
    }
}

static void browser_scene_shutdown(void)
{
    game_ahf_close();
    kmyTextureCacheClear();
    browser_clear_aob_cache();
    if (g_browser_anim) {
        aoa_anim_free(g_browser_anim);
        free(g_browser_anim);
        g_browser_anim = NULL;
    }
    g_browser_anim_path[0] = '\0';
    fprintf(stderr, "[browser] Scene shutdown\n");
}

// ================================================================
// Level Scene — demonstrates object system + ASW loading
// ================================================================

static int level_inited = 0;
static asb_manager_t g_level_scripts;

/* Screen flash: set by API[143]/API[144] on state transitions */
static float g_flash_r = 1.0f, g_flash_g = 1.0f, g_flash_b = 1.0f;
static float g_flash_alpha = 0.0f;   /* current alpha (decays each frame) */
static float g_flash_decay = 4.0f;   /* alpha units per second */

void level_trigger_flash(float r, float g, float b, float peak, float decay)
{
    g_flash_r = r; g_flash_g = g; g_flash_b = b;
    g_flash_alpha = peak;
    g_flash_decay = (decay > 0.0f) ? decay : 4.0f;
}
static uint32_t level_gp_prev_buttons = 0;
static int level_prev_space = 0;
static int level_prev_a = 0;
static int level_prev_c = 0;
static int level_prev_f = 0;
static int level_prev_h = 0;
static int level_prev_j = 0;
static int level_prev_m = 0;
static int level_prev_n = 0;
static int level_prev_o = 0;
static int level_prev_s = 0;
static int level_prev_p = 0;
static int level_prev_5 = 0;
static int level_prev_f1 = 0;
static int g_show_markers = 0;
static int level_sound_ch = -1;
static int level_sound_index = 0;

#define MAX_AMBIENT_CHANNELS 4
static int g_ambient_chs[MAX_AMBIENT_CHANNELS] = {-1, -1, -1, -1};

static void stop_ambient_loops(void)
{
    for (int i = 0; i < MAX_AMBIENT_CHANNELS; i++) {
        if (g_ambient_chs[i] >= 0) {
            acDigiClose(g_ambient_chs[i]);
            g_ambient_chs[i] = -1;
        }
    }
}

static void start_ambient_loops(void)
{
    stop_ambient_loops();
    int slot = 0;
    int count = game_ahf_entry_count();
    for (int i = 0; i < count && slot < MAX_AMBIENT_CHANNELS; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = strlen(p);
        if (len < 9) continue;
        /* match *_LOOP.ADP (case-insensitive) */
        if (strcasecmp(p + len - 9, "_LOOP.ADP") != 0) continue;
        int ch = a64LoadSound(p);
        if (ch < 0) continue;
        acDigiRequestEvent(ch, 4); /* CH_LOOPING */
        fprintf(stderr, "[audio] Ambient loop: %s (ch=%d)\n", p, ch);
        g_ambient_chs[slot++] = ch;
    }
    if (slot == 0)
        fprintf(stderr, "[audio] No *_LOOP.ADP found in current archive\n");
}

static void level_spawn_aobs(const char *filter)
{
    ObjectManager *mgr = objman_get_global();
    int count = game_ahf_entry_count();
    int spawned = 0;
    float grid_x = 0, grid_z = 0;
    int per_row = 5;
    float spacing = 3.0f;

    for (int i = 0; i < count && spawned < MAX_OBJECTS; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int len = strlen(path);
        if (len < 5) continue;
        if (strcasecmp(path + len - 4, ".AOB") != 0) continue;
        if (filter && strcasestr(path, filter) == NULL) continue;

        // Position in a grid
        float x = (grid_x - (per_row-1) * spacing * 0.5f);
        float z = grid_z;
        GameObject *obj = objman_create_from_aob(mgr, path, x, 0, z, 1.0f);
        if (obj) {
            spawned++;
            const char *base = strrchr(path, '\\');
            if (base) base++; else base = path;
            strncpy(obj->name, base, sizeof(obj->name)-1);
        }
        grid_x += spacing;
        if (++grid_x >= per_row) { grid_x = 0; grid_z += spacing; }
    }
    fprintf(stderr, "[level] Spawned %d AOB objects\n", spawned);
}

static void level_frame_camera(Camera *cam)
{
    // Frame exactly like aob_viewer's camera_init(): find the first geo object,
    // compute its world-space vertex bbox, dist = diagonal * 1.5, pitch = +0.3.
    // This gives a tight, predictable view of the first loaded building/mesh,
    // from which the user can orbit to explore the rest of the level.
    ObjectManager *mgr = objman_get_global();
    int oc = objman_count(mgr);

    float minx = 1e30f, miny = 1e30f, minz = 1e30f;
    float maxx = -1e30f, maxy = -1e30f, maxz = -1e30f;
    int geo_seen = 0;

    for (int oi = 0; oi < oc; oi++) {
        GameObject *obj = objman_get(mgr, oi);
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        const AOBModel *m = obj->aob_model;
        if (!m || m->vertex_count == 0) continue;

        // World-space vertex bbox for THIS object
        for (int vi = 0; vi < m->vertex_count; vi++) {
            float wx = m->vertices[vi].x + obj->pos[0];
            float wy = m->vertices[vi].y + obj->pos[1];
            float wz = m->vertices[vi].z + obj->pos[2];
            if (wx < minx) minx = wx;
            if (wx > maxx) maxx = wx;
            if (wy < miny) miny = wy;
            if (wy > maxy) maxy = wy;
            if (wz < minz) minz = wz;
            if (wz > maxz) maxz = wz;
        }
        geo_seen++;
    }

    float cx = 0, cz = 0, dist = 200.0f;
    float top_y = 10.0f;
    if (geo_seen > 0) {
        cx = (minx + maxx) * 0.5f;
        cz = (minz + maxz) * 0.5f;
        float dx = maxx - minx, dy = maxy - miny, dz = maxz - minz;
        float size = sqrtf(dx*dx + dy*dy + dz*dz);
        dist = (size < 1e-3f) ? 200.0f : size * 1.5f;
        top_y = maxy;
    }

    float far_plane = dist * 50.0f;
    if (far_plane < 2000.0f) far_plane = 2000.0f;

    camera_set_type(cam, CAMERA_FOLLOW);
    camera_set_perspective(cam, 60.0f * 3.14159f / 180.0f, 640.0f/480.0f, 0.1f, far_plane);

    int player_slot = asb_get_player_slot();
    if (player_slot >= 0) {
        /* Third-person: pitch ~45°, target at player's feet, distance ≈ 1500 units */
        GameObject *player = objman_get(objman_get_global(), player_slot);
        cam->pitch    = 0.65f;  /* ~37° — slightly above horizon for third-person */
        cam->yaw      = 0.0f;
        cam->distance = 2000.0f;
        cam->target[0] = player ? player->pos[0] : cx;
        cam->target[1] = player ? player->pos[1] : miny;
        cam->target[2] = player ? player->pos[2] : cz;
    } else {
        /* No player — near-top-down exploration camera */
        cam->pitch    = 1.48f;
        cam->yaw      = 0.0f;
        cam->distance = dist;
        cam->target[0] = cx;
        cam->target[1] = top_y;
        cam->target[2] = cz;
    }
}

static void level_reload_scripts(void)
{
    asb_manager_clear(&g_level_scripts);
    asb_manager_init(&g_level_scripts);
    asb_set_manager(&g_level_scripts);
    asb_trigger_zones_reset();
    asb_entity_registry_clear();
    asb_flags_reset();
    g_asb_script_spawns = 0;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < 5 || strcasecmp(p + plen - 4, ".ASB") != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        asb_script_t *sc = asb_manager_load(&g_level_scripts,
                                             (const uint8_t *)game_ahf_entry_data(),
                                             (size_t)game_ahf_entry_size(), p);
        /* DSO scripts (script_class==36) are per-object templates: they are
           instantiated by API[88] per game entity, NOT run by the global scheduler.
           Remove them from g_level_scripts immediately after loading. */
        if (sc && sc->script_class == 36) {
            asb_script_destroy(sc);
            g_level_scripts.scripts[--g_level_scripts.count] = NULL;
        }
    }
    if (g_level_scripts.count > 0) {
        fprintf(stderr, "[level] %d ASB script(s) loaded\n", g_level_scripts.count);

        /* The DC script manager pre-pushes one value onto each script's stack
           before the startup code runs:
           - Level scripts (first instr = CALL_API 224): push 0 → consumed by
             API[224] immediately.  The mode-check cascade after that is self-
             contained: PUSH_INT 189 at instr 37 starts the first check, and
             JMP_IF_Z lands on PUSH_INT 189 (instr 78) for the second check —
             no ambient descriptor needed.
           Jump targets in ASB bytecode are 1-based (both JMP/JMP_IF_Z operands
           and jump-table entry indices); the VM subtracts 1 in all cases. */
        for (int si = 0; si < g_level_scripts.count; si++) {
            asb_script_t *sc = g_level_scripts.scripts[si];
            if (!sc || sc->instr_count < 2) continue;
            uint32_t op0 = 0, arg0 = 0;
            memcpy(&op0,  sc->instr_buf,     4);
            memcpy(&arg0, sc->instr_buf + 4, 4);
            if (op0 == 0x07 && arg0 == 224) {
                /* Level script (class=0): push 0 for API[224] to consume. */
                asb_push_int(sc, 0);
            } else if (op0 == 0x00) {
                /* Action script (class=1): DC scheduler pre-pushes float dt=0
                   before startup; script's first PUSH_INT + CALL_API[386] then
                   pops (int mode, float dt). */
                uint32_t op1 = 0, arg1 = 0;
                if (sc->instr_count >= 2) {
                    memcpy(&op1,  sc->instr_buf + 8,  4);
                    memcpy(&arg1, sc->instr_buf + 12, 4);
                }
                if (op1 == 0x07 && arg1 == 386)
                    asb_push_float(sc, 0.0f);
            }
        }

        /* DC scripts run from instr 0 on load (startup / global init code). */
        asb_manager_execute_all(&g_level_scripts);
    }
}

/* Spawn or re-spawn Jack (player character) from HERO.AHF at the scene center.
   Returns 1 on success; restores previously loaded AHF on both success and failure. */
static int level_spawn_jack(void)
{
    int saved_ahf = g_current_ahf;
    char load_name[256];
    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[5]); /* HERO.AHF */
    if (!game_ahf_load(load_name)) return 0;
    g_current_ahf = 5;

    ObjectManager *mgr = objman_get_global();
    /* Compute spawn point: XZ centroid of non-Jack active objects,
     * Y = minimum object Y (floor level) rather than centroid (which overshoots). */
    float cx = 0, cy = 1e30f, cz = 0;
    int valid = 0;
    int cnt = objman_count(mgr);
    for (int i = 0; i < MAX_OBJECTS && i < cnt; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
        if (strcasecmp(o->name, "JackHalfAction") == 0) continue;
        cx += o->pos[0]; cz += o->pos[2];
        if (o->pos[1] < cy) cy = o->pos[1];
        valid++;
    }
    if (valid > 0) { cx /= valid; cz /= valid; }
    if (cy > 1e29f) cy = 0.0f;

    /* Remove old Jack if present */
    for (int i = 0; i < MAX_OBJECTS && i < cnt; i++) {
        GameObject *o = objman_get(mgr, i);
        if (o && strcasecmp(o->name, "JackHalfAction") == 0) {
            objman_free(mgr, o);
            break;
        }
    }

    GameObject *jack = objman_create_from_aob(mgr,
        "OBJECT\\JACK\\JACKHALFACTION.AOB", cx, cy, cz - 3.0f, 1.0f);
    int ok = 0;
    if (jack) {
        jack->flags &= ~OBJ_FLAG_STATIC;
        strncpy(jack->name, "JackHalfAction", sizeof(jack->name)-1);
        if (jack->aob_model) {
            /* Same fix as the browser scene's inspection path: JACKHALFACTION.AOB
             * bundles every weapon Jack can ever carry as submeshes (see AGENTS.md).
             * The real game hides them via an ASB script call this port doesn't
             * model, so without this they'd all render at once (the "starburst"
             * look) instead of only the currently-equipped weapon. */
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "Wp_", 0);
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "WP_", 0);
        }
        obj_play_anim(jack, "OBJECT\\JACK\\STAND.AOA", 0);
        /* Append all remaining OBJECT\JACK\*.AOA from HERO.AHF as named clips */
        {
            int nhero = game_ahf_entry_count();
            for (int hi = 0; hi < nhero; hi++) {
                const char *hp = game_ahf_entry_path(hi);
                if (!hp) continue;
                int hplen = (int)strlen(hp);
                if (hplen < 5 || strcasecmp(hp + hplen - 4, ".AOA") != 0) continue;
                if (strncasecmp(hp, "OBJECT\\JACK\\", 12) != 0) continue;
                const char *hfn = strrchr(hp, '\\');
                if (!hfn) hfn = hp; else hfn++;
                if (strcasecmp(hfn, "STAND.AOA") == 0) continue;
                obj_append_anim_clip(jack, hp);
            }
            fprintf(stderr, "[level] Jack clips=%d\n",
                    jack->anim ? jack->anim->clip_count : 0);
        }
        for (int si = 0; si < MAX_OBJECTS; si++) {
            if (objman_get(objman_get_global(), si) == jack) {
                asb_set_player_slot(si);
                break;
            }
        }
        fprintf(stderr, "[level] Jack slot=%d at (%.1f,%.1f,%.1f)\n",
                asb_get_player_slot(), cx, cy, cz - 3.0f);
        ok = 1;
    }

    /* Scan ENEMIES.AHF to populate the API[368] enemy model registry */
    asb_clear_enemy_models();
    if (game_ahf_load("AHFDATA_ENEMIES.AHF")) {
        int ne = game_ahf_entry_count();
        for (int ei = 0; ei < ne; ei++) {
            const char *ep = game_ahf_entry_path(ei);
            if (!ep) continue;
            int eplen = (int)strlen(ep);
            if (eplen < 5 || strcasecmp(ep + eplen - 4, ".AOB") != 0) continue;
            if (strncasecmp(ep, "OBJECT\\ENEMIES\\", 15) != 0) continue;
            asb_register_enemy_model(ep);
        }
        fprintf(stderr, "[level] Scanned ENEMIES.AHF for enemy models\n");
    }

    /* Restore level archive */
    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[saved_ahf]);
    game_ahf_load(load_name);
    g_current_ahf = saved_ahf;
    return ok;
}

/* Spawn NPC enemies by parsing ENEMYPROFILES PPF files in the current AHF.
   Called after level_reload_scripts() as a PC-side fallback for the DC action
   script NPC placement (API[368]/[371]) that can't run without DC runtime ptrs. */
static void level_spawn_enemies(void)
{
    /* Skip if the action script already spawned enemies via API[368] */
    if (g_asb_script_spawns > 0) return;

    /* First pass: find character model + animation paths in current AHF */
    char aob_path[256] = {0};
    char aoa_path[256] = {0};
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        const char *fn = strrchr(p, '\\');
        if (!fn) fn = p; else fn++;
        if (!aob_path[0] && strcasecmp(fn, "PUBERTBIKER.AOB") == 0)
            strncpy(aob_path, p, sizeof(aob_path)-1);
        if (!aoa_path[0] && strcasecmp(fn, "FAT_STAND.AOA") == 0)
            strncpy(aoa_path, p, sizeof(aoa_path)-1);
    }
    if (!aob_path[0]) return;  /* No PUBERTBIKER in this AHF — skip */

    ObjectManager *mgr = objman_get_global();
    int spawned = 0;

    /* Second pass: parse PPF enemy profiles for spawn positions */
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        const char *fn = strrchr(p, '\\');
        if (!fn) fn = p; else fn++;
        int flen = (int)strlen(fn);
        if (flen < 5 || strcasecmp(fn + flen - 4, ".PPF") != 0) continue;
        /* Only use level-specific profiles (skip DEFAULTBIKER.PPF template) */
        if (strncasecmp(fn, "DEFAULT", 7) == 0) continue;
        if (!game_ahf_find_entry(p)) continue;

        const char *data = (const char *)game_ahf_entry_data();
        int size = game_ahf_entry_size();
        if (!data || size < 20) continue;

        /* Parse: find first "8 1 , 0 , X , 0 , Z" movement command */
        float sx = 0.0f, sz = 0.0f;
        int got = 0;
        for (int j = 0; j < size - 20 && !got; j++) {
            if (data[j] != '8' || data[j+1] != ' ') continue;
            int a, b, x, c, z;
            if (sscanf(data + j, "8 %d , %d , %d , %d , %d",
                       &a, &b, &x, &c, &z) == 5 && x > 1000) {
                sx = (float)x;
                sz = (float)z;
                got = 1;
            }
        }
        if (!got) continue;

        float sy = 624.0f;  /* S22_GS floor height from GASSTATION.APT */
        GameObject *enemy = objman_create_from_aob(mgr, aob_path, sx, sy, sz, 1.0f);
        if (!enemy) continue;
        enemy->flags &= ~OBJ_FLAG_STATIC;
        snprintf(enemy->name, sizeof(enemy->name), "PubertBiker%d", spawned);
        if (aoa_path[0])
            obj_play_anim(enemy, aoa_path, 0);
        fprintf(stderr, "[level] spawn enemy[%d] '%.14s' at (%.0f,%.0f,%.0f) anim=%s\n",
                spawned, fn, sx, sy, sz, enemy->anim ? "OK" : "NONE");
        spawned++;
    }
    if (spawned)
        fprintf(stderr, "[level] %d NPC(s) placed from PPF profiles\n", spawned);
}

static int level_scene_init(void)
{
    fprintf(stderr, "[level_scene] init\n");
    kmySetWindowTitle("Headhunter PC [Level Browser]");

    // Search all archives for one that contains a real ASW level file
    int found_asw = 0;
    char load_name[256];
    int saved_ahf = g_current_ahf;
    for (int try = 0; try < g_ahf_count && !found_asw; try++) {
        int idx = (saved_ahf + try) % g_ahf_count;
        snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[idx]);
        game_ahf_load(load_name);
        int ec = game_ahf_entry_count();
        for (int i = 0; i < ec && !found_asw; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            int len = strlen(p);
            if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
            // Prefer real levels over DUMMY.ASW
            if (strstr(p, "DUMMY.ASW")) continue;
            g_current_ahf = idx;
            found_asw = 1;
        }
    }
    // Fallback: accept DUMMY.ASW
    if (!found_asw) {
        for (int try = 0; try < g_ahf_count; try++) {
            int idx = (saved_ahf + try) % g_ahf_count;
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[idx]);
            game_ahf_load(load_name);
            int ec = game_ahf_entry_count();
            for (int i = 0; i < ec && !found_asw; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
                g_current_ahf = idx;
                found_asw = 1;
            }
        }
    }

    // Clear old objects and try to load an ASW level file from archive
    pos_audio_clear_sources();
    objman_clear(objman_get_global()); asb_set_player_slot(-1);
    int asw_loaded = 0;
    int ec = game_ahf_entry_count();
    for (int i = 0; i < ec && !asw_loaded; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = strlen(p);
        if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
        int n = asw_load_to_global(p);
        if (n > 0) {
            fprintf(stderr, "[level] Loaded ASW: %s (%d objects)\n", p, n);
            asw_loaded = 1;
        }
    }
    if (!asw_loaded) level_spawn_aobs(NULL);

    start_ambient_loops();

    /* Spawn Jack first so API[14] returns a valid slot in the single script run,
     * and so level_spawn_jack() populates the ENEMIES.AHF model registry before
     * API[368] NPC spawning executes. */
    level_spawn_jack();
    level_reload_scripts();
    level_spawn_enemies();  /* PPF fallback — skipped when scripts already spawned NPCs */

    // Compute bounding box and frame camera on loaded objects
    camera_init(&g_cam);
    camera_set_active(&g_cam);
    g_cam.fov_y = g_config.fov_degrees * 3.14159f / 180.0f;
    g_cam.target_fov = g_cam.fov_y;
    level_frame_camera(&g_cam);

    signal(SIGUSR1, sig_usr1);
    level_inited = 1;
    return 1;
}

static int level_scene_update(float dt)
{
    objman_update_all(objman_get_global(), dt);

    /* Gamepad button edge detection (pressed this frame, not last) */
    uint32_t gp_pressed = g_input.gp_buttons & ~level_gp_prev_buttons;
    level_gp_prev_buttons = g_input.gp_buttons;

#define GP_BTN(b) ((uint32_t)1u << (b))
    /* Gamepad mapping:
       LB  → cycle archive (SPACE)   RB  → cycle anim clip (N)
       A   → load ASW                B   → toggle animation (M)
       Y   → toggle fog (F)          X   → toggle markers (O)
       Start → switch scene (L) */

    if (g_input.keys[SDL_SCANCODE_SPACE] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_LEFTSHOULDER))) {
        if (!level_prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[level] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            char load_name[256];
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[g_current_ahf]);
            if (game_ahf_load(load_name)) {
                objman_clear(objman_get_global()); asb_set_player_slot(-1);
                level_spawn_aobs(NULL);
                level_reload_scripts();
            }
        }
        level_prev_space = 1;
    } else {
        level_prev_space = 0;
    }

    // A / gp-A — load ASW level file from current archive
    if (g_input.keys[SDL_SCANCODE_A] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_A))) {
        if (!level_prev_a) {
            int count = game_ahf_entry_count();
            for (int i = 0; i < count; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5) continue;
                if (strcasecmp(p + len - 4, ".ASW") != 0) continue;
                pos_audio_clear_sources();
                objman_clear(objman_get_global()); asb_set_player_slot(-1);
                int n = asw_load_to_global(p);
                if (n <= 0) continue;
                fprintf(stderr, "[level] Loaded ASW: %s (%d objects)\n", p, n);
                start_ambient_loops();
                level_spawn_jack();
                level_reload_scripts();
                level_spawn_enemies();
                level_frame_camera(&g_cam);
                break;
            }
        }
        level_prev_a = 1;
    } else {
        level_prev_a = 0;
    }

    // C — toggle collision mesh wireframe overlay
    if (g_input.keys[SDL_SCANCODE_C]) {
        if (!level_prev_c) {
            asw_toggle_collision_render();
            fprintf(stderr, "[level] Collision mesh toggled\n");
        }
        level_prev_c = 1;
    } else {
        level_prev_c = 0;
    }

    // H — toggle directional lighting (flat per-strip shading)
    if (g_input.keys[SDL_SCANCODE_H]) {
        if (!level_prev_h) {
            static int lighting_on = 0;
            lighting_on ^= 1;
            kmySetLighting(lighting_on);
            fprintf(stderr, "[level] Lighting %s\n", lighting_on ? "ON" : "OFF");
        }
        level_prev_h = 1;
    } else {
        level_prev_h = 0;
    }

    // F / gp-Y — toggle depth fog
    if (g_input.keys[SDL_SCANCODE_F] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_Y))) {
        if (!level_prev_f) {
            static int fog_on = 0;
            fog_on ^= 1;
            if (fog_on)
                kmySetFog(1, 0.005f, 0.03f, 0.04f, 0.07f);
            else
                kmySetFog(0, 0.005f, 0.0f, 0.0f, 0.0f);
            fprintf(stderr, "[level] Fog %s\n", fog_on ? "ON" : "OFF");
        }
        level_prev_f = 1;
    } else {
        level_prev_f = 0;
    }

    // J — re-spawn Jack from HERO.AHF at scene center, re-run scripts
    if (g_input.keys[SDL_SCANCODE_J]) {
        if (!level_prev_j) {
            if (level_spawn_jack() && asb_get_player_slot() >= 0)
                level_reload_scripts();
        }
        level_prev_j = 1;
    } else {
        level_prev_j = 0;
    }

    // M / gp-B — toggle animation pause on all animated objects
    if (g_input.keys[SDL_SCANCODE_M] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_B))) {
        if (!level_prev_m) {
            ObjectManager *mgr = objman_get_global();
            int count = objman_count(mgr);
            int toggled = 0;
            for (int oi = 0; oi < count; oi++) {
                GameObject *o = objman_get(mgr, oi);
                if (!o || !o->anim) continue;
                o->anim_playing = !o->anim_playing;
                toggled++;
            }
            fprintf(stderr, "[level] Toggled animation on %d object(s)\n", toggled);
        }
        level_prev_m = 1;
    } else {
        level_prev_m = 0;
    }

    // N / gp-RB — cycle animation clip on the first animated object
    if (g_input.keys[SDL_SCANCODE_N] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))) {
        if (!level_prev_n) {
            ObjectManager *mgr = objman_get_global();
            int count = objman_count(mgr);
            for (int oi = 0; oi < count; oi++) {
                GameObject *o = objman_get(mgr, oi);
                if (!o || !o->anim || o->anim->clip_count < 2) continue;
                obj_blend_to_clip(o, (o->anim_clip + 1) % o->anim->clip_count);
                fprintf(stderr, "[level] Blend to clip %d/%d on '%s'\n",
                        o->anim_clip + 1, o->anim->clip_count, o->name);
                break;
            }
        }
        level_prev_n = 1;
    } else {
        level_prev_n = 0;
    }

    // O / gp-X — toggle position markers for non-geometry objects
    if (g_input.keys[SDL_SCANCODE_O] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_X))) {
        if (!level_prev_o) {
            g_show_markers = !g_show_markers;
            fprintf(stderr, "[level] Object markers %s\n", g_show_markers ? "ON" : "OFF");
        }
        level_prev_o = 1;
    } else {
        level_prev_o = 0;
    }

    // F1 — toggle debug overlay (entity inspector, script trace, draw-call stats)
    if (g_input.keys[SDL_SCANCODE_F1]) {
        if (!level_prev_f1) {
            debug_overlay_toggle();
            fprintf(stderr, "[level] Debug overlay %s\n", debug_overlay_enabled() ? "ON" : "OFF");
        }
        level_prev_f1 = 1;
    } else {
        level_prev_f1 = 0;
    }

    // S — play first ADP in current archive (or cycle archives to find one)
    if (g_input.keys[SDL_SCANCODE_S]) {
        if (!level_prev_s) {
            if (level_sound_ch >= 0) {
                acDigiClose(level_sound_ch);
                level_sound_ch = -1;
            }
            level_sound_index = 0;
            // Find first ADP file — scan current archive, then cycle through
            // all archives until we find one with ADP files
            int count = game_ahf_entry_count();
            const char *found_adp = NULL;
            int found_archive = g_current_ahf;
            for (int i = 0; i < count; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5) continue;
                if (strcasecmp(p + len - 4, ".ADP") != 0) continue;
                found_adp = p;
                break;
            }

            if (!found_adp) {
                int saved_idx = g_current_ahf;
                for (int a = 1; a <= g_ahf_count; a++) {
                    int try_idx = (saved_idx + a) % g_ahf_count;
                    char load_name[256];
                    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[try_idx]);
                    if (game_ahf_load(load_name)) {
                        int ec = game_ahf_entry_count();
                        for (int i = 0; i < ec; i++) {
                            const char *p = game_ahf_entry_path(i);
                            if (!p) continue;
                            int len = strlen(p);
                            if (len < 5) continue;
                            if (strcasecmp(p + len - 4, ".ADP") != 0) continue;
                            found_adp = p;
                            found_archive = try_idx;
                            break;
                        }
                    }
                    if (found_adp) {
                        g_current_ahf = found_archive;
                        break;
                    }
                }
            }

            if (found_adp) {
                level_sound_ch = a64LoadSound(found_adp);
                if (level_sound_ch >= 0) {
                    fprintf(stderr, "[audio] Playing: %s (ch=%d)\n", found_adp, level_sound_ch);
                    acDigiRequestEvent(level_sound_ch, 0);
                    char title[128];
                    const char *base = strrchr(found_adp, '\\');
                    base = base ? base + 1 : found_adp;
                    snprintf(title, sizeof(title), "%s [%s]", g_ahf_list[found_archive], base);
                    kmySetWindowTitle(title);
                }
            } else {
                fprintf(stderr, "[audio] No ADP file found in any archive\n");
            }
        }
        level_prev_s = 1;
    } else {
        level_prev_s = 0;
    }

    // 5 — dispatch test event=9 (state 8) to all level scripts
    if (g_input.keys[SDL_SCANCODE_5]) {
        if (!level_prev_5) {
            fprintf(stderr, "[level] test: dispatch event=9 arg0=8 (cur state=%d)\n",
                    asb_get_game_state());
            asb_manager_dispatch_all(&g_level_scripts, 9, 8, 0);
        }
        level_prev_5 = 1;
    } else {
        level_prev_5 = 0;
    }

    // P — save screenshot (also SIGUSR1)
    if (g_save_screenshot_flag) {
        g_save_screenshot_flag = 0;
        kmySaveScreenshot("/tmp/hh_shot.ppm");
    }
    if (g_input.keys[SDL_SCANCODE_P]) {
        if (!level_prev_p) {
            kmySaveScreenshot("/tmp/hh_shot.ppm");
        }
        level_prev_p = 1;
    } else {
        level_prev_p = 0;
    }

    /* Arrow keys / WASD + left stick — move player or pan camera.
     * If a player object is spawned (Jack), move Jack in XZ and lock the
     * camera target to follow him.  Without Jack, fall back to camera pan. */
    {
        static int jack_was_moving = 0;
        int    player_slot = asb_get_player_slot();
        GameObject *player = (player_slot >= 0)
                             ? objman_get(objman_get_global(), player_slot) : NULL;

        float sy = sinf(g_cam.yaw), cy_yaw = cosf(g_cam.yaw);
        float fwd_x = -sy, fwd_z = -cy_yaw;
        float rgt_x =  cy_yaw, rgt_z = -sy;

        if (player) {
            /* Player mode: move Jack at ~500 units/s in camera-forward/right direction */
            float speed = 500.0f * dt;
            float dx = 0.0f, dz = 0.0f;

            /* WASD */
            if (g_input.keys[SDL_SCANCODE_W] || g_input.keys[SDL_SCANCODE_UP])    { dx += fwd_x; dz += fwd_z; }
            if (g_input.keys[SDL_SCANCODE_S] || g_input.keys[SDL_SCANCODE_DOWN])  { dx -= fwd_x; dz -= fwd_z; }
            if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT])  { dx -= rgt_x; dz -= rgt_z; }
            if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT]) { dx += rgt_x; dz += rgt_z; }
            float lx = g_input.gp_left_x, ly = -g_input.gp_left_y;
            if (lx != 0.0f || ly != 0.0f) { dx += rgt_x*lx + fwd_x*ly; dz += rgt_z*lx + fwd_z*ly; }

            int moving = (dx != 0.0f || dz != 0.0f);
            if (moving) {
                /* Normalize diagonal movement */
                float mag = sqrtf(dx*dx + dz*dz);
                if (mag > 1.0f) { dx /= mag; dz /= mag; }
                player->pos[0] += dx * speed;
                player->pos[2] += dz * speed;
            }

            /* Lock camera target to Jack's XYZ */
            g_cam.target[0] = player->pos[0];
            g_cam.target[1] = player->pos[1];
            g_cam.target[2] = player->pos[2];

            /* Animation: switch between STAND (clip 0) and RUN when movement changes */
            if (moving != jack_was_moving && player->anim) {
                if (moving) {
                    /* Find a RUN clip */
                    int run_idx = 0;
                    for (int ci = 0; ci < player->anim->clip_count; ci++) {
                        if (strncasecmp(player->anim->clips[ci].name, "RUN", 3) == 0 &&
                            player->anim->clips[ci].name[3] == '\0') {
                            run_idx = ci; break;
                        }
                    }
                    obj_blend_to_clip(player, run_idx);
                } else {
                    obj_blend_to_clip(player, 0); /* STAND */
                }
            }
            jack_was_moving = moving;
        } else {
            /* No player object — fall back to camera pan */
            float pan_speed = g_cam.distance * 1.5f * dt;
            if (g_input.keys[SDL_SCANCODE_UP])    camera_pan(&g_cam,  fwd_x * pan_speed,  fwd_z * pan_speed);
            if (g_input.keys[SDL_SCANCODE_DOWN])  camera_pan(&g_cam, -fwd_x * pan_speed, -fwd_z * pan_speed);
            if (g_input.keys[SDL_SCANCODE_LEFT])  camera_pan(&g_cam, -rgt_x * pan_speed, -rgt_z * pan_speed);
            if (g_input.keys[SDL_SCANCODE_RIGHT]) camera_pan(&g_cam,  rgt_x * pan_speed,  rgt_z * pan_speed);
            float lx = g_input.gp_left_x, ly = -g_input.gp_left_y;
            if (lx != 0.0f || ly != 0.0f)
                camera_pan(&g_cam, (rgt_x*lx + fwd_x*ly) * pan_speed,
                                   (rgt_z*lx + fwd_z*ly) * pan_speed);
        }
    }

    // Left mouse drag + right stick — orbit (yaw + pitch around target)
    if ((g_input.mouse_buttons & (1u << SDL_BUTTON_LEFT)) &&
        (g_input.mouse_dx != 0 || g_input.mouse_dy != 0)) {
        camera_orbit(&g_cam, g_input.mouse_dx * 0.005f, -g_input.mouse_dy * 0.005f);
    }
    if (g_input.gp_right_x != 0.0f || g_input.gp_right_y != 0.0f)
        camera_orbit(&g_cam, g_input.gp_right_x * 2.0f * dt, g_input.gp_right_y * 2.0f * dt);

    // Mouse wheel + triggers — zoom in/out
    {
        float zoom_delta = 0.0f;
        if (g_input.mouse_wheel != 0)
            zoom_delta -= g_input.mouse_wheel * (g_cam.distance * 0.15f);
        float trig = g_input.gp_trigger_r - g_input.gp_trigger_l;
        if (trig != 0.0f)
            zoom_delta += trig * g_cam.distance * 3.0f * dt;
        if (zoom_delta != 0.0f) {
            camera_dolly(&g_cam, zoom_delta);
            float near = g_cam.distance * 0.01f;
            if (near < 0.1f) near = 0.1f;
            float far = g_cam.distance * 50.0f;
            if (far < 1000.0f) far = 1000.0f;
            camera_set_perspective(&g_cam, g_cam.fov_y, g_cam.aspect, near, far);
        }
    }

#undef GP_BTN
    objman_update_all(objman_get_global(), dt);

    /* Automatic room-trigger detection (API[565] connected to the grid) --
     * classify the camera target against every registered room-trigger
     * point's grid each frame; transitions the current room via the same
     * core enter_room() uses on a match. See asb_room_check_triggers(). */
    {
        float room_check_pos[3] = { g_cam.target[0], g_cam.target[1], g_cam.target[2] };
        asb_room_check_triggers(room_check_pos);
        asb_ambience_zone_dispatch_events(room_check_pos);
        asb_actionpoint_zone_dispatch_events(room_check_pos);
    }

    /* Fire trigger zone events when camera target enters a zone.
     * Zones registered by the DC engine may be plane/line zones (zero width in one
     * dimension).  Expand degenerate dimensions so they can actually be entered.
     * DC always fires event=9; the arg selects the transition (zone 13=outside,
     * zone 14=inside for the gas-station door). */
    {
        static int in_zone[ASB_MAX_TRIGGER_ZONES] = {0};
        static float prev_cx = 0.0f;
        float cx = g_cam.target[0], cy = g_cam.target[1], cz = g_cam.target[2];
        for (int zi = 0; zi < g_asb_trigger_zone_count; zi++) {
            AsbTriggerZone *z = &g_asb_trigger_zones[zi];
            /* Expand zero-width dimensions; treat y=0 zones as ground-plane (ignore Y) */
            float xmin = z->min_x, xmax = z->max_x;
            float ymin = z->min_y, ymax = z->max_y;
            float zmin = z->min_z, zmax = z->max_z;
            if (xmax - xmin < 1.0f) { xmin -= 200.0f; xmax += 200.0f; }
            if (ymax - ymin < 1.0f) { ymin = -1e6f;   ymax = 1e6f; }
            if (zmax - zmin < 1.0f) { zmin -= 200.0f; zmax += 200.0f; }
            int inside = (cx >= xmin && cx <= xmax &&
                          cy >= ymin && cy <= ymax &&
                          cz >= zmin && cz <= zmax);
            if (inside && !in_zone[zi]) {
                /* Determine zone arg from crossing direction:
                 * For a plane-zone at x=thresh (min_x==max_x), crossing from
                 * high x to low x enters the interior (arg0=14); the reverse exits (arg0=13). */
                int arg0 = 14;
                if (z->max_x - z->min_x < 1.0f) {
                    float thresh = z->min_x;
                    if (prev_cx > thresh && cx <= thresh) arg0 = 14;
                    else if (prev_cx < thresh && cx >= thresh) arg0 = 13;
                }
                fprintf(stderr, "[level] entered zone[%d] '%s' → event=9/arg0=%d\n", zi,
                        (z->label && *z->label) ? z->label : "(null)", arg0);
                asb_manager_dispatch_all(&g_level_scripts, 9, arg0, 0);
            }
            in_zone[zi] = inside;
        }
        prev_cx = cx;
    }

    /* zone_state=1 once trigger zones are registered: activates NPC animation block */
    int zone_state = (g_asb_trigger_zone_count > 0) ? 1 : 0;
    asb_manager_dispatch_all(&g_level_scripts, 0 /* EVENT_UPDATE */, zone_state, 0);
    asb_manager_execute_all(&g_level_scripts);
    return 1;
}

static void render_object_markers(void)
{
    if (!g_show_markers) return;
    ObjectManager *mgr = objman_get_global();
    int count = objman_count(mgr);
    if (count <= 0) return;

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glPointSize(5.0f);

    glBegin(GL_POINTS);
    for (int i = 0; i < count; i++) {
        GameObject *obj = objman_get(mgr, i);
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->aob_model) continue; /* skip — already has visible geometry */
        glColor4f(0.0f, 1.0f, 0.8f, 1.0f);
        glVertex3fv(obj->pos);
    }
    glEnd();

    glPointSize(1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
}

static void level_post_render_hook(void)
{
    render_bspg_geometry();   /* solid level mesh — always visible */
    render_bspg_collision();  /* wireframe overlay — toggle with C key */
    render_object_markers();  /* position dots for non-geometry objects — O key */

    /* Full-screen flash overlay for state transitions (API[143]/[144]) */
    if (g_flash_alpha > 0.01f) {
        float a = g_flash_alpha < 1.0f ? g_flash_alpha : 1.0f;
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_LIGHTING);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
        glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
        glDisable(GL_TEXTURE_2D);
        glBegin(GL_QUADS);
            glColor4f(g_flash_r, g_flash_g, g_flash_b, a);
            glVertex2f(-1.0f, -1.0f); glVertex2f(1.0f, -1.0f);
            glVertex2f( 1.0f,  1.0f); glVertex2f(-1.0f, 1.0f);
        glEnd();
        glMatrixMode(GL_PROJECTION); glPopMatrix();
        glMatrixMode(GL_MODELVIEW);  glPopMatrix();
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
    }

    debug_overlay_draw();
}

static void level_scene_render(void)
{
    float dt = kmyGetDeltaTime();
    if (g_flash_alpha > 0.0f) {
        g_flash_alpha -= g_flash_decay * dt;
        if (g_flash_alpha < 0.0f) g_flash_alpha = 0.0f;
    }

    camera_update(&g_cam, dt);
    camera_apply(&g_cam);

    /* Update OpenAL listener — follows the camera by default, or a
     * script-driven override (API[381]-[384]: player / fixed pos / object). */
    if (pos_audio_enabled()) {
        float ovr_pos[3], ovr_fwd[3], ovr_up[3];
        if (asb_get_audio_listener_override(ovr_pos, ovr_fwd, ovr_up)) {
            pos_audio_update_listener(ovr_pos[0], ovr_pos[1], ovr_pos[2],
                                       ovr_fwd[0], ovr_fwd[1], ovr_fwd[2],
                                       ovr_up[0], ovr_up[1], ovr_up[2]);
        } else {
            float *cp = g_cam.pos;
            float *ct = g_cam.target;
            float *cu = g_cam.up;
            float fx = ct[0]-cp[0], fy = ct[1]-cp[1], fz = ct[2]-cp[2];
            float flen = sqrtf(fx*fx + fy*fy + fz*fz);
            if (flen > 0.0001f) { fx /= flen; fy /= flen; fz /= flen; }
            pos_audio_update_listener(cp[0], cp[1], cp[2], fx, fy, fz, cu[0], cu[1], cu[2]);
        }
    }

    kmySetPostRenderHook(level_post_render_hook);
    objman_render_all(objman_get_global());
}

static void level_scene_shutdown(void)
{
    kmySetPostRenderHook(NULL);
    objman_clear(objman_get_global()); asb_set_player_slot(-1);
    asb_manager_clear(&g_level_scripts);
    level_inited = 0;
}

// ================================================================
// Game loop — dispatches to scene manager
// ================================================================

int game_main_loop_tick(void)
{
    // One-time init
    if (!g_scene_inited) {
        /* Was only registered in level_scene_init(), so SIGUSR1 (the P-key
         * screenshot's scripted-testing equivalent) fell back to its default
         * disposition (terminate the process) whenever the browser scene was
         * active instead of the level scene. Register it once here instead. */
        signal(SIGUSR1, sig_usr1);
        g_current_ahf = g_config.ahf_index;
        if (g_current_ahf < 0 || g_current_ahf >= g_ahf_count) g_current_ahf = 0;

        object_system_init();
        scene_manager_init();
        scene_register(SCENE_BROWSER, &(SceneDescriptor){
            .name = "browser",
            .init = browser_scene_init,
            .update = browser_scene_update,
            .render = browser_scene_render,
            .shutdown = browser_scene_shutdown,
        });
        scene_register(SCENE_LEVEL, &(SceneDescriptor){
            .name = "level",
            .init = level_scene_init,
            .update = level_scene_update,
            .render = level_scene_render,
            .shutdown = level_scene_shutdown,
        });
        scene_set(g_config.starting_scene == 0 ? SCENE_BROWSER : SCENE_LEVEL);
        g_scene_inited = 1;
        g_running = 1;

    }

    if (!g_running) return 0;

    scene_update(kmyGetDeltaTime());
    scene_render();

    kmRender(0);

    // Signal FUN_8c11eca4 loop to exit on quit request
    if (g_input.quit_requested)
        g_scene.flags[0xcf] = 0;

    g_state.frame_count++;
    return 1;
}

int game_main_loop(void)
{
    // First call: bootstrap scene context, then hand off to FUN_8c11eca4
    // which drives the main render loop on the Dreamcast's original model.
    static int entered_primary = 0;
    if (!entered_primary) {
        entered_primary = 1;
        // Init scene system first so g_scene context is valid
        game_main_loop_tick();
        // FUN_8c11eca4 enters its own do-while loop calling
        // game_main_loop() per frame (second+ calls → game_main_loop_tick).
        FUN_8c11eca4(g_scene.flags, NULL);
        return 0;
    }
    return game_main_loop_tick();
}

int game_get_current_ahf(void)
{
    return g_current_ahf;
}
