#include "game.h"
#include "kamui2.h"
#include "shinobi.h"
#include "ahf_manager.h"
#include "aob_loader.h"
#include <SDL2/SDL.h>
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

// --- Cache VRAM addresses for all loaded textures ---
#define MAX_SCENE_TEX 2048
static struct {
    uint32_t vram;
    char name[64];
} g_tex_refs[MAX_SCENE_TEX];
static int g_tex_count = 0;
static int g_page = 0;          // current grid page
static int g_grid_cols = 6;
static int g_grid_rows = 5;
static int g_tiles_per_page = 0;

static void cache_vram_list(void)
{
    // Load all textures into cache, then build our index from cache + AHF entries
    int ahf_count = game_ahf_entry_count();
    int pvr_idx = 0; // index into texture cache = count of PVRs loaded so far
    for (int i = 0; i < ahf_count && g_tex_count < MAX_SCENE_TEX; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int len = strlen(path);
        if (len < 5) continue;
        if (strcasecmp(path + len - 4, ".PVR") == 0) {
            // Load this PVR into the cache
            kmyTextureLoadFromAhf(path);

            // Retrieve VRAM from cache (it was just appended)
            uint32_t vram = kmyGetCachedTextureVRAM(pvr_idx);
            if (vram) {
                g_tex_refs[g_tex_count].vram = vram;
                const char *slash = strrchr(path, '\\');
                const char *base = slash ? slash + 1 : path;
                strncpy(g_tex_refs[g_tex_count].name, base,
                        sizeof(g_tex_refs[g_tex_count].name) - 1);
                g_tex_count++;
            }
            pvr_idx++;
        }
    }
    g_tiles_per_page = g_grid_cols * g_grid_rows;
    fprintf(stderr, "[scene] Cached %d PVR textures (%d per page)\n",
            g_tex_count, g_tiles_per_page);
    // Log non-PVR entries to show other file types
    int other_count = 0;
    for (int i = 0; i < ahf_count; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int len = strlen(path);
        if (len < 5 || strcasecmp(path + len - 4, ".PVR") != 0) {
            if (other_count < 10)
                fprintf(stderr, "[scene]   other: %s\n", path);
            other_count++;
        }
    }
    if (other_count > 10)
        fprintf(stderr, "[scene]   ... and %d more non-PVR entries\n", other_count - 10);
}

static void reload_ahf(int index)
{
    if (index < 0 || index >= g_ahf_count) return;
    game_ahf_close();
    kmyTextureCacheClear();
    g_tex_count = 0;
    g_page = 0;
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
    cache_vram_list();
}

// --- Stub implementations (declarations from game.h) ---

int FUN_8c11fdda(void *a, int b, int c, int d, int e, int f, int g, void *h, int i)
{
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)i;
    return 1;
}
void FUN_8c159fc0(void *a) { (void)a; }
void FUN_8c159e20(void *a) { (void)a; }
void FUN_8c11ff4c(void *a, float *b) { (void)a;(void)b; }
void FUN_8c0e4006(void) {}
void FUN_8c15a220(void *a) { (void)a; }
void FUN_8c15a3c0(void *a) { (void)a; }
void FUN_8c016df8(void) {}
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

// --- One iteration of the main game loop ---
int game_main_loop_tick(void)
{
    if (!g_scene_inited) {
        memset(&g_scene, 0, sizeof(g_scene));
        g_scene.flags[7] = 64;     // max objects
        g_scene.flags[3] = 640;    // width
        g_scene.flags[4] = 480;    // height
        g_scene.flags[0xcf] = 1;   // running flag
        g_scene.flags[0x7d + 1] = 0x00008000;

        // Load first AHF archive
        reload_ahf(0);

        // Auto-test AOB loading at startup
        fprintf(stderr, "\n=== AOB Auto-Test ===\n");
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
            } else {
                fprintf(stderr, "  FAILED: %s\n", test_models[ti]);
            }
        }
        fprintf(stderr, "=== Auto-Test Complete ===\n\n");

        g_scene_inited = 1;
        g_running = 1;
    }

    if (!g_running) return 0;
    if (g_scene.flags[0xcf] == 0) { g_running = 0; return 0; }

    // --- Input ---
    static int prev_tab = 0, prev_left = 0, prev_right = 0, prev_space = 0;
    int pages = (g_tex_count + g_tiles_per_page - 1) / g_tiles_per_page;

    // SPACE = cycle to next AHF archive
    if (g_input.keys[SDL_SCANCODE_SPACE]) {
        if (!prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[scene] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            reload_ahf(g_current_ahf);
        }
        prev_space = 1;
    } else {
        prev_space = 0;
    }

    if (g_input.keys[SDL_SCANCODE_TAB] || g_input.keys[SDL_SCANCODE_RIGHT]) {
        if (!prev_tab && !prev_right && pages > 0) {
            g_page = (g_page + 1) % pages;
            fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
        }
        prev_tab = g_input.keys[SDL_SCANCODE_TAB];
        prev_right = g_input.keys[SDL_SCANCODE_RIGHT];
    } else if (g_input.keys[SDL_SCANCODE_LEFT]) {
        if (!prev_left && pages > 0) {
            g_page = (g_page - 1 + pages) % pages;
            fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
        }
        prev_left = 1;
    } else {
        prev_tab = 0; prev_left = 0; prev_right = 0;
    }

    // --- Render grid of textures ---
    int tile_w = 80;
    int tile_h = 60;
    int gap_x = 16;
    int gap_y = 24;

    int grid_w = g_grid_cols * (tile_w + gap_x) - gap_x;
    int grid_h = g_grid_rows * (tile_h + gap_y) - gap_y;
    int ox = (640 - grid_w) / 2;
    int oy = (480 - grid_h) / 2 + 20; // shift down for FPS label space

    int start = g_page * g_tiles_per_page;

    for (int i = 0; i < g_tiles_per_page && (start + i) < g_tex_count; i++) {
        int idx = start + i;
        int col = i % g_grid_cols;
        int row = i / g_grid_cols;
        int x = ox + col * (tile_w + gap_x);
        int y = oy + row * (tile_h + gap_y);

        uint32_t header[8] = {0};
        header[0] = (1 << 3); // texture enable
        kmStartStrip(NULL, header);

        kmySubmitVertex((float)x,          (float)y,        0, 0, 0, 255,255,255,255);
        kmySubmitVertex((float)(x+tile_w), (float)y,        0, 1, 0, 255,255,255,255);
        kmySubmitVertex((float)x,          (float)(y+tile_h),0, 0, 1, 255,255,255,255);
        kmySubmitVertex((float)(x+tile_w), (float)(y+tile_h),0, 1, 1, 255,255,255,255);

        // Set up strip descriptor with the texture's VRAM address
        uint32_t strip_desc[8];
        memset(strip_desc, 0, sizeof(strip_desc));
        strip_desc[2] = 0x00200000;
        strip_desc[6] = 0x00000000;
        strip_desc[7] = g_tex_refs[idx].vram;

        kmChangeStripTextureSurface(g_scene.flags + 0x7d, 0, strip_desc);
        kmContinuePass((int*)(g_scene.flags + 1));
    }

    kmRender(0);

    g_state.frame_count++;
    return 1;
}

int game_main_loop(void)
{
    return game_main_loop_tick();
}
