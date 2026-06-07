#include "game.h"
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
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <string.h>
#include <strings.h>
#include <stddef.h>
#include <stdio.h>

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
static int browser_prev_space = 0, browser_prev_r = 0, browser_prev_l = 0;
static int browser_cam_inited = 0;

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

    reload_ahf(0);

    const char *test_models[] = {
        "HEADHUNTER\\OBJECT\\VRMENU\\WNDMENU_GLOW01.AOB",
        "HEADHUNTER\\OBJECT\\HUD\\HUD_AMMO.AOB",
        "HEADHUNTER\\OBJECT\\INGAMEMENU\\INDICATORITEM.AOB",
    };
    for (int ti = 0; ti < 3; ti++) {
        AOBModel model;
        if (aob_load(test_models[ti], &model)) {
            aob_dump(&model);
            if (ti == 0) aob_bind_textures(&model);
        }
    }



    {
        float a[3] = {3, 4, 0};
        float b[3] = {1, 0, 0};
        float c[3];
        float dot = vec3_dot(a, b);
        vec3_cross(c, a, b);
        float len = vec3_length(a);
        vec3_normalize(a, a);
        fprintf(stderr, "[math] vec3_dot((3,4,0),(1,0,0)) = %.1f (expect 3)\n", dot);
        fprintf(stderr, "[math] vec3_cross((3,4,0)x(1,0,0)) z = %.1f (expect -4)\n", c[2]);
        fprintf(stderr, "[math] vec3_length(3,4,0) = %.1f (expect 5)\n", len);
        fprintf(stderr, "[math] vec3_normalize = (%.2f,%.2f,%.2f) (expect 0.6,0.8,0)\n",
                a[0], a[1], a[2]);

        float m[16] = MAT4_IDENTITY;
        float v[3] = {10, 20, 30};
        float out[3];
        mat4_mul_vec3(out, m, v);
        fprintf(stderr, "[math] identity * (10,20,30) = (%.0f,%.0f,%.0f) (expect 10,20,30)\n",
                out[0], out[1], out[2]);

        float eye[3] = {0, 0, 10};
        float target[3] = {0, 0, 0};
        float up[3] = {0, 1, 0};
        float view[16];
        mat4_look_at(view, eye, target, up);
        float p[3] = {1, 2, -5};
        mat4_mul_vec3(out, view, p);
        fprintf(stderr, "[math] look_at(0,0,10) * (1,2,-5) = (%.1f,%.1f,%.1f) (expect 1,2,-15: in front = -Z)\n",
                out[0], out[1], out[2]);

        float proj[16];
        mat4_perspective(proj, 90.0f * 3.14159f / 180.0f, 640.0f/480.0f, 0.1f, 100.0f);
        float inv[16];
        int invertible = mat4_invert(inv, proj);
        fprintf(stderr, "[math] perspective invertible = %d (expect 1)\n", invertible);

        float xmtrx[16] = MAT4_IDENTITY;
        xmtrx[12] = 5; xmtrx[13] = 10; xmtrx[14] = 15;
        _ftrv_load_matrix(xmtrx);
        float verts_in[6] = {0,0,0, 1,2,3};
        float verts_out[8];
        int ret = _ftrv(verts_out, verts_in, 2);
        fprintf(stderr, "[math] _ftrv: out0=(%.0f,%.0f,%.0f,%.0f) out1=(%.0f,%.0f,%.0f,%.0f) ret=0x%x\n",
                verts_out[0], verts_out[1], verts_out[2], verts_out[3],
                verts_out[4], verts_out[5], verts_out[6], verts_out[7], ret);

        float norm_data[6] = {3, 4, 0,  0, 0, 5};
        _dcnv(norm_data, 2);
        fprintf(stderr, "[math] _dcnv: (%.2f,%.2f,%.0f) (%.0f,%.0f,%.0f)\n",
                norm_data[0], norm_data[1], norm_data[2],
                norm_data[3], norm_data[4], norm_data[5]);
    }

    camera_init(&g_cam);
    camera_set_active(&g_cam);
    camera_set_type(&g_cam, CAMERA_FOLLOW);
    camera_set_perspective(&g_cam, 60.0f * 3.14159f / 180.0f, 640.0f/480.0f, 1.0f, 1000.0f);
    browser_cam_inited = 1;

    // Allocator verification
    {
        int psize = mem_get_pool_size();
        int used0 = mem_get_used_size();
        int cnt0  = mem_get_entry_count();
        void *a = mem_alloc(64);
        void *b = mem_alloc(128);
        void *c = mem_alloc(32);
        int cnt1 = mem_get_entry_count();
        int used1 = mem_get_used_size();
        mem_free(b);
        int cnt2 = mem_get_entry_count();
        void *d = mem_realloc(c, 64);
        int cnt3 = mem_get_entry_count();
        void *e = FUN_8c016a18(256);
        fprintf(stderr, "[mem] pool=%d  used=%d→%d  entries=%d→%d→%d→%d  ptrs=%p,%p,%p,%p,%p\n",
                psize, used0, used1, cnt0, cnt1, cnt2, cnt3,
                a, b, c, d, e);
        // Don't free — keep for use
    }

    return 1;
}

static int browser_scene_update(float dt)
{
    (void)dt;

    if (g_input.keys[SDL_SCANCODE_L]) {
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
            const char *names[] = {"PVR Grid", "AOB Viewer", "Combined"};
            fprintf(stderr, "[scene] Mode: %s\n", names[g_render_mode]);
        }
        browser_prev_r = 1;
    } else {
        browser_prev_r = 0;
    }

    if (g_input.keys[SDL_SCANCODE_SPACE]) {
        if (!browser_prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[scene] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            reload_ahf(g_current_ahf);
            g_render_mode = RENDER_PVR_GRID;
        }
        browser_prev_space = 1;
    } else {
        browser_prev_space = 0;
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

        if (g_input.keys[SDL_SCANCODE_RIGHT]) {
            if (!browser_prev_right && display_count > 0) {
                g_cursor = (g_cursor + 1) % display_count;
            }
            browser_prev_right = 1;
        } else if (g_input.keys[SDL_SCANCODE_LEFT]) {
            if (!browser_prev_left && display_count > 0) {
                g_cursor = (g_cursor - 1 + display_count) % display_count;
            }
            browser_prev_left = 1;
        } else {
            browser_prev_right = 0;
            browser_prev_left = 0;
        }
    } else {
        int pages = (display_count + g_tiles_per_page - 1) / g_tiles_per_page;
        if (g_input.keys[SDL_SCANCODE_TAB] || g_input.keys[SDL_SCANCODE_RIGHT]) {
            if (!browser_prev_tab && !browser_prev_right && pages > 0) {
                g_page = (g_page + 1) % pages;
                fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
            }
            browser_prev_tab = g_input.keys[SDL_SCANCODE_TAB];
            browser_prev_right = g_input.keys[SDL_SCANCODE_RIGHT];
        } else if (g_input.keys[SDL_SCANCODE_LEFT]) {
            if (!browser_prev_left && pages > 0) {
                g_page = (g_page - 1 + pages) % pages;
                fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
            }
            browser_prev_left = 1;
        } else {
            browser_prev_tab = 0; browser_prev_left = 0; browser_prev_right = 0;
        }
    }

    return 1;
}

static void browser_draw_tile(int x, int y, int w, int h)
{
    uint32_t header[8] = {0};
    header[0] = (1 << 3);
    kmStartStrip(NULL, header);
    kmySubmitVertex((float)x,    (float)y,    0, 0, 0, 255, 255, 255, 255);
    kmySubmitVertex((float)(x+w),(float)y,    0, 1, 0, 255, 255, 255, 255);
    kmySubmitVertex((float)x,    (float)(y+h),0, 0, 1, 255, 255, 255, 255);
    kmySubmitVertex((float)(x+w),(float)(y+h),0, 1, 1, 255, 255, 255, 255);
    uint32_t sd[8];
    memset(sd, 0, sizeof(sd));
    sd[2] = 0x00200000;
    sd[6] = 0x00000000;
    sd[7] = 0;
    kmChangeStripTextureSurface(g_scene.flags + 0x7d, 0, sd);
    kmContinuePass((int*)(g_scene.flags + 1));
}

static void browser_scene_render(void)
{
    if (g_render_mode == RENDER_AOB) {
        int aob_count = browser_entry_count(ENTRY_AOB);
        if (aob_count > 0 && g_cursor < aob_count) {
            int ai = browser_entry_index(ENTRY_AOB, g_cursor);
            if (ai >= 0) {
                camera_update(&g_cam);
                camera_apply(&g_cam);

                kmySetRenderContext(HH_CTX_OPAQUE0);
                AOBModel model;
                if (aob_load(g_entries[ai].path, &model)) {
                    aob_bind_textures(&model);
                    aob_render(&model);
                }
                kmySetRenderContext(HH_CTX_LIST);
            }
        }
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
            browser_draw_tile(x, y, tile_w, tile_h);
        }
    }
}

static void browser_scene_shutdown(void)
{
    game_ahf_close();
    kmyTextureCacheClear();
    fprintf(stderr, "[browser] Scene shutdown\n");
}

// ================================================================
// Level Scene — demonstrates object system + ASW loading
// ================================================================

static int level_inited = 0;
static int level_prev_space = 0;
static int level_prev_a = 0;
static int level_prev_j = 0;
static int level_prev_s = 0;
static int level_prev_up = 0;
static int level_prev_down = 0;
static int level_sound_ch = -1;
static int level_sound_index = 0;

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
    ObjectManager *mgr = objman_get_global();
    int oc = objman_count(mgr);
    float cx = 0, cy = 0, cz = 0;
    float max_extent = 10.0f;
    int valid = 0;
    for (int oi = 0; oi < MAX_OBJECTS && oi < oc; oi++) {
        GameObject *obj = objman_get(mgr, oi);
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        cx += obj->pos[0]; cy += obj->pos[1]; cz += obj->pos[2];
        valid++;
    }
    if (valid > 0) {
        cx /= valid; cy /= valid; cz /= valid;
    }
    for (int oi = 0; oi < MAX_OBJECTS && oi < oc; oi++) {
        GameObject *obj = objman_get(mgr, oi);
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        float dx = obj->pos[0] - cx, dy = obj->pos[1] - cy, dz = obj->pos[2] - cz;
        float r = obj->bounds[3];
        float dist = sqrtf(dx*dx + dy*dy + dz*dz) + r;
        if (dist > max_extent) max_extent = dist;
    }

    camera_set_type(cam, CAMERA_FOLLOW);
    float far_plane = max_extent * 4.0f;
    if (far_plane < 100.0f) far_plane = 100.0f;
    camera_set_perspective(cam, 60.0f * 3.14159f / 180.0f, 640.0f/480.0f, 1.0f, far_plane);
    float eye[3] = {cx, cy + max_extent * 0.3f, cz - max_extent * 1.5f};
    float tgt[3] = {cx, cy, cz};
    float up[3] = {0, 1, 0};
    cam->yaw = 0;
    cam->pitch = 0.3f;
    cam->distance = max_extent * 1.5f;
    if (cam->distance < 10.0f) cam->distance = 10.0f;
    camera_look_at(cam, eye, tgt, up);
}

static int level_scene_init(void)
{
    kmySetWindowTitle("Headhunter PC [Level Browser]");

    // Search all archives for one that contains an ASW file
    int found_asw = 0;
    char load_name[256];
    int saved_ahf = g_current_ahf;
    for (int try = 0; try < g_ahf_count && !found_asw; try++) {
        int idx = (saved_ahf + try) % g_ahf_count;
        snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[idx]);
        game_ahf_load(load_name);
        int ec = game_ahf_entry_count();
        for (int i = 0; i < ec; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            int len = strlen(p);
            if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
            g_current_ahf = idx;
            found_asw = 1;
            break;
        }
        if (!found_asw) continue;
    }

    // Clear old objects and try to load an ASW level file from archive
    objman_clear(objman_get_global());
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

    // Compute bounding box and frame camera on loaded objects
    camera_init(&g_cam);
    camera_set_active(&g_cam);
    level_frame_camera(&g_cam);

    level_inited = 1;
    return 1;
}

static int level_scene_update(float dt)
{
    (void)dt;

    if (g_input.keys[SDL_SCANCODE_SPACE]) {
        if (!level_prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[level] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            char load_name[256];
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[g_current_ahf]);
            if (game_ahf_load(load_name)) {
                objman_clear(objman_get_global());
                level_spawn_aobs(NULL);
            }
        }
        level_prev_space = 1;
    } else {
        level_prev_space = 0;
    }

    // A — load ASW level file from current archive
    if (g_input.keys[SDL_SCANCODE_A]) {
        if (!level_prev_a) {
            int count = game_ahf_entry_count();
            for (int i = 0; i < count; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5) continue;
                if (strcasecmp(p + len - 4, ".ASW") != 0) continue;
                objman_clear(objman_get_global());
                int n = asw_load_to_global(p);
                if (n <= 0) continue;
                fprintf(stderr, "[level] Loaded ASW: %s (%d objects)\n", p, n);
                level_frame_camera(&g_cam);
                break;
            }
        }
        level_prev_a = 1;
    } else {
        level_prev_a = 0;
    }

    // J — load JACK.AOB from HERO.AHF into the level scene
    if (g_input.keys[SDL_SCANCODE_J]) {
        if (!level_prev_j) {
            int saved_ahf = g_current_ahf;
            char load_name[256];
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[5]); // HERO.AHF
            if (game_ahf_load(load_name)) {
                g_current_ahf = 5;
                ObjectManager *mgr = objman_get_global();
                float cx = 0, cy = 0, cz = 0;
                int oc = objman_count(mgr), valid = 0;
                for (int oi = 0; oi < MAX_OBJECTS && oi < oc; oi++) {
                    GameObject *o = objman_get(mgr, oi);
                    if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
                    cx += o->pos[0]; cy += o->pos[1]; cz += o->pos[2];
                    valid++;
                }
                if (valid > 0) { cx /= valid; cy /= valid; cz /= valid; }
                GameObject *jack = objman_create_from_aob(mgr,
                    "OBJECT\\JACK\\JACK.AOB", cx, cy, cz - 3.0f, 1.0f);
                if (jack) {
                    jack->flags &= ~OBJ_FLAG_STATIC;
                    strncpy(jack->name, "JACK", sizeof(jack->name)-1);
                    fprintf(stderr, "[level] Loaded JACK.AOB at (%.1f, %.1f, %.1f)\n",
                            cx, cy, cz - 3.0f);
                }
                // Restore original archive
                snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[saved_ahf]);
                game_ahf_load(load_name);
                g_current_ahf = saved_ahf;
            }
        }
        level_prev_j = 1;
    } else {
        level_prev_j = 0;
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

    // UP/DOWN — cycle through ADP files in current archive
    int dir = 0;
    if (g_input.keys[SDL_SCANCODE_UP] && !level_prev_up) dir = -1;
    if (g_input.keys[SDL_SCANCODE_DOWN] && !level_prev_down) dir = 1;
    level_prev_up = g_input.keys[SDL_SCANCODE_UP];
    level_prev_down = g_input.keys[SDL_SCANCODE_DOWN];

    if (dir != 0) {
        // Scan current archive for ADP files
        int count = game_ahf_entry_count();
        int adp_indices[256];
        int adp_count = 0;
        for (int i = 0; i < count && adp_count < 256; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            int len = strlen(p);
            if (len < 5) continue;
            if (strcasecmp(p + len - 4, ".ADP") != 0) continue;
            adp_indices[adp_count++] = i;
        }

        if (adp_count > 0) {
            level_sound_index = (level_sound_index + dir + adp_count) % adp_count;
            const char *adp_path = game_ahf_entry_path(adp_indices[level_sound_index]);

            if (level_sound_ch >= 0) {
                acDigiClose(level_sound_ch);
                level_sound_ch = -1;
            }

            level_sound_ch = a64LoadSound(adp_path);
            if (level_sound_ch >= 0) {
                fprintf(stderr, "[audio] [%d/%d] Playing: %s\n",
                        level_sound_index + 1, adp_count, adp_path);
                acDigiRequestEvent(level_sound_ch, 0);
                char title[128];
                const char *base = strrchr(adp_path, '\\');
                base = base ? base + 1 : adp_path;
                snprintf(title, sizeof(title), "%s [%d/%d %s]",
                         g_ahf_list[g_current_ahf], level_sound_index + 1, adp_count, base);
                kmySetWindowTitle(title);
            }
        }
    }

    // Camera controls
    if (g_input.mouse_buttons & (1 << SDL_BUTTON_LEFT)) {
        camera_orbit(&g_cam, g_input.mouse_dx * 0.005f, g_input.mouse_dy * 0.005f);
    }
    if (g_input.mouse_dy != 0 && !(g_input.mouse_buttons & (1 << SDL_BUTTON_LEFT))) {
        camera_dolly(&g_cam, -g_input.mouse_dy * 0.1f);
    }

    objman_update_all(objman_get_global(), dt);
    return 1;
}

static void level_scene_render(void)
{
    camera_update(&g_cam);
    camera_apply(&g_cam);

    objman_render_all(objman_get_global());
}

static void level_scene_shutdown(void)
{
    objman_clear(objman_get_global());
    level_inited = 0;
}

// ================================================================
// Game loop — dispatches to scene manager
// ================================================================

int game_main_loop_tick(void)
{
    // One-time init
    if (!g_scene_inited) {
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
        scene_set(SCENE_BROWSER);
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
