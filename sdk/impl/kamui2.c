#include "kamui2.h"
#include "vfs.h"
#include "pvr_texture.h"
#include "ahf_manager.h"
#include "asset_index.h"
#include "paths.h"
#include "config.h"
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <stdarg.h>
#include <ctype.h>

static SDL_Window *window;
static SDL_GLContext ctx;
static SDL_GameController *g_controller = NULL;

/* (1954) A run without a window is a test: it must neither shake the pad the
 * user is playing with nor take his input.  HH_PAD_HEADLESS=1 = open it. */
static int pad_wanted(void)
{
    const char *vd = getenv("SDL_VIDEODRIVER");
    if (vd && (!strcmp(vd, "offscreen") || !strcmp(vd, "dummy")) && !getenv("HH_PAD_HEADLESS")) return 0;
    return g_config.gamepad;
}
static int display_w = 1280, display_h = 720;
static int init_w    = 1280, init_h    = 720;  /* overrideable before kmyInitializeDriver */
static int g_window_resized = 0;  /* set by input_poll; cleared after CTX_LIST proj rebuild */
static int initialized = 0;
static uint32_t frame_count = 0;
static float g_delta_time = 0.016f;
static int g_vsync_enabled = 1;
/* Frame-rate cap, 0 = uncapped. Set from headhunter.cfg's max_fps via
 * kmySetMaxFPS(); see the limiter at the end of kmyEndFrame-equivalent. */
static int g_max_fps = 0;
static Uint64 g_frame_deadline = 0;
static uint64_t g_last_perf = 0;

// FPS tracking
static uint32_t fps_last_time = 0;
static uint32_t fps_frame_count = 0;
static int fps_current = 0;
static int fps_peak = 0;

// Frame stats (draw calls / triangles), reset at the top of kmRender,
// accumulated during render_contexts() for the debug overlay.
static double km_phase_win(void);
static int g_stat_same_state;
static int g_stat_state_changes;
static int g_stat_strip_verts;
static int g_stat_draw_calls = 0;
static int g_stat_tri_count = 0;

// --- Input state ---
InputState g_input;

static float gp_axis_norm(int16_t raw, float dead)
{
    float v = raw / 32767.0f;
    if (v > dead)  return (v - dead) / (1.0f - dead);
    if (v < -dead) return (v + dead) / (1.0f - dead);
    return 0.0f;
}

/* See kmySetPlayerInputSuppressed(). */
static int g_player_input_suppressed = 0;
void kmySetPlayerInputSuppressed(int on) { g_player_input_suppressed = on ? 1 : 0; }
int  kmyPlayerInputSuppressed(void)      { return g_player_input_suppressed; }

/* The exact set the port's own control table calls "Move Jack": WASD, the four
 * arrows and the left stick. Deliberately not "all input" -- the DC's blocking
 * modes keep polling, they only take the character away. */
static void suppress_player_input(void)
{
    static const int keys[] = {
        SDL_SCANCODE_W, SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D,
        SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT
    };
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        g_input.keys[keys[i]] = 0;
    g_input.gp_left_x = 0.0f;
    g_input.gp_left_y = 0.0f;
}

static void input_poll(void)
{
    SDL_Event ev;
    g_input.mouse_dx = 0;
    g_input.mouse_dy = 0;
    g_input.mouse_wheel = 0;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_QUIT:
            g_input.quit_requested = 1;
            break;
        case SDL_KEYDOWN:
            if (ev.key.keysym.scancode < 512)
                g_input.keys[ev.key.keysym.scancode] = 1;
            if (ev.key.keysym.sym == SDLK_ESCAPE)
                g_input.quit_requested = 1;
            break;
        case SDL_KEYUP:
            if (ev.key.keysym.scancode < 512)
                g_input.keys[ev.key.keysym.scancode] = 0;
            break;
        case SDL_MOUSEMOTION:
            g_input.mouse_x = ev.motion.x;
            g_input.mouse_y = ev.motion.y;
            g_input.mouse_dx += ev.motion.xrel;
            g_input.mouse_dy += ev.motion.yrel;
            break;
        case SDL_MOUSEBUTTONDOWN:
            g_input.mouse_buttons |= (1u << ev.button.button);
            break;
        case SDL_MOUSEBUTTONUP:
            g_input.mouse_buttons &= ~(1u << ev.button.button);
            break;
        case SDL_MOUSEWHEEL:
            g_input.mouse_wheel += ev.wheel.y;
            break;
        case SDL_WINDOWEVENT:
            if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                display_w = ev.window.data1;
                display_h = ev.window.data2;
                glViewport(0, 0, display_w, display_h);
                g_window_resized = 1;
            }
            break;
        case SDL_CONTROLLERDEVICEADDED:
            /* Also gated: SDL posts an ADDED event for every device that was
             * already attached at SDL_Init time, so leaving this ungated
             * re-opened the very controller the startup scan had just been
             * told to skip. */
            if (!g_controller && pad_wanted()) {
                g_controller = SDL_GameControllerOpen(ev.cdevice.which);
                if (g_controller) {
                    g_input.gp_connected = 1;
                    fprintf(stderr, "[input] Gamepad connected: %s\n",
                            SDL_GameControllerName(g_controller));
                }
            }
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (g_controller &&
                ev.cdevice.which == SDL_JoystickInstanceID(
                    SDL_GameControllerGetJoystick(g_controller))) {
                SDL_GameControllerClose(g_controller);
                g_controller = NULL;
                g_input.gp_connected  = 0;
                g_input.gp_buttons    = 0;
                g_input.gp_left_x     = g_input.gp_left_y    = 0;
                g_input.gp_right_x    = g_input.gp_right_y   = 0;
                g_input.gp_trigger_l  = g_input.gp_trigger_r = 0;
                fprintf(stderr, "[input] Gamepad disconnected\n");
            }
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            if (ev.cbutton.button < 32)
                g_input.gp_buttons |= (1u << ev.cbutton.button);
            break;
        case SDL_CONTROLLERBUTTONUP:
            if (ev.cbutton.button < 32)
                g_input.gp_buttons &= ~(1u << ev.cbutton.button);
            break;
        }
    }

    /* Poll axes every frame for smooth analog response */
    if (g_controller) {
        g_input.gp_left_x    = gp_axis_norm(SDL_GameControllerGetAxis(g_controller, SDL_CONTROLLER_AXIS_LEFTX),  0.12f);
        g_input.gp_left_y    = gp_axis_norm(SDL_GameControllerGetAxis(g_controller, SDL_CONTROLLER_AXIS_LEFTY),  0.12f);
        g_input.gp_right_x   = gp_axis_norm(SDL_GameControllerGetAxis(g_controller, SDL_CONTROLLER_AXIS_RIGHTX), 0.12f);
        g_input.gp_right_y   = gp_axis_norm(SDL_GameControllerGetAxis(g_controller, SDL_CONTROLLER_AXIS_RIGHTY), 0.12f);
        g_input.gp_trigger_l = SDL_GameControllerGetAxis(g_controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT)  / 32767.0f;
        g_input.gp_trigger_r = SDL_GameControllerGetAxis(g_controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) / 32767.0f;
    }

    /* HH_KEYS="<frame>:<key>[:<frames>],..." -- headless key presses by
     * SDL scancode name ("V", "Return", "W"), held for <frames> (default
     * 1) from the given poll; the test aid for anything a key does */
    {
        static const char *spec = NULL; static int parsed = 0, frame = 0;
        static struct { int at, len, sc; } ev[32]; static int n = 0;
        if (!parsed) {
            parsed = 1; spec = getenv("HH_KEYS");
            if (spec) {
                char buf[512]; snprintf(buf, sizeof(buf), "%s", spec);
                for (char *tok = strtok(buf, ","); tok && n < 32; tok = strtok(NULL, ",")) {
                    char name[32] = {0}; int at = 0, len = 1;
                    if (sscanf(tok, "%d:%31[^:]:%d", &at, name, &len) >= 2) {
                        int sc = SDL_GetScancodeFromName(name);
                        if (sc != SDL_SCANCODE_UNKNOWN) { ev[n].at = at; ev[n].len = len; ev[n].sc = sc; n++; }
                        else fprintf(stderr, "[kamui2] HH_KEYS: unknown key '%s'\n", name);
                    }
                }
            }
        }
        frame++;
        for (int i = 0; i < n; i++)
            if (frame >= ev[i].at && frame < ev[i].at + ev[i].len) g_input.keys[ev[i].sc] = 1;
            else if (frame == ev[i].at + ev[i].len) g_input.keys[ev[i].sc] = 0;

        /* HH_STICK="<frame>:<frames>:<x>:<y>[:<right trigger>],..." -- the
         * left stick (and the right trigger) held from the given poll for
         * that many polls; y = up is positive here, the SDL sign is
         * applied.  (716): the test aid for the DC's stick shaping and its
         * run trigger, which HH_KEYS cannot reach. */
        static const char *sspec = NULL; static int sparsed = 0;
        static struct { int at, len; float x, y, rt; } sev[16]; static int sn = 0;
        if (!sparsed) {
            sparsed = 1; sspec = getenv("HH_STICK");
            if (sspec) {
                char buf[512]; snprintf(buf, sizeof(buf), "%s", sspec);
                for (char *tok = strtok(buf, ","); tok && sn < 16; tok = strtok(NULL, ",")) {
                    int at = 0, len = 1; float x = 0, y = 0, rt = 0;
                    if (sscanf(tok, "%d:%d:%f:%f:%f", &at, &len, &x, &y, &rt) >= 4) {
                        sev[sn].at = at; sev[sn].len = len; sev[sn].x = x; sev[sn].y = y; sev[sn].rt = rt; sn++;
                    }
                }
            }
        }
        for (int i = 0; i < sn; i++)
            if (frame >= sev[i].at && frame < sev[i].at + sev[i].len) {
                g_input.gp_left_x = sev[i].x; g_input.gp_left_y = -sev[i].y; g_input.gp_trigger_r = sev[i].rt;
            } else if (frame == sev[i].at + sev[i].len) {
                g_input.gp_left_x = g_input.gp_left_y = g_input.gp_trigger_r = 0.0f;
            }
        /* HH_PAD_BTN="<frame>:<button>[:<frames>],..." -- (2055) pad buttons
         * by SDL name ("a", "b", "start", "back", "dpdown", ...), held for
         * <frames> polls (default 1); what HH_KEYS cannot tell from a key */
        static int bparsed = 0, bn = 0;
        static struct { int at, len; uint32_t bit; } bev[32];
        if (!bparsed) {
            bparsed = 1;
            const char *bspec = getenv("HH_PAD_BTN");
            if (bspec) {
                char buf[512]; snprintf(buf, sizeof(buf), "%s", bspec);
                for (char *tok = strtok(buf, ","); tok && bn < 32; tok = strtok(NULL, ",")) {
                    char name[32] = {0}; int at = 0, len = 1;
                    if (sscanf(tok, "%d:%31[^:]:%d", &at, name, &len) < 2) continue;
                    int b = SDL_GameControllerGetButtonFromString(name);
                    if (b >= 0) { bev[bn].at = at; bev[bn].len = len; bev[bn].bit = 1u << b; bn++; }
                    else fprintf(stderr, "[kamui2] HH_PAD_BTN: unknown button '%s'\n", name);
                }
            }
        }
        for (int i = 0; i < bn; i++)
            if (frame >= bev[i].at && frame < bev[i].at + bev[i].len) g_input.gp_buttons |= bev[i].bit;
            else if (frame == bev[i].at + bev[i].len) g_input.gp_buttons &= ~bev[i].bit;
        {   /* (1876) HH_FUZZ: random pad input (src/hero_fuzz.c); weak, the tools link without it */
            extern int hero_fuzz_pad(long, float *, float *, float *, float *, uint32_t *) __attribute__((weak));
            float lx, ly, tl, tr; uint32_t bt;
            if (hero_fuzz_pad && hero_fuzz_pad((long)frame, &lx, &ly, &tl, &tr, &bt)) {
                g_input.gp_left_x = lx; g_input.gp_left_y = -ly; g_input.gp_trigger_l = tl; g_input.gp_trigger_r = tr; g_input.gp_buttons = bt;
            }
        }
    }

    if (g_player_input_suppressed) suppress_player_input();
}

// --- Texture cache ---
#define MAX_CACHED_TEXTURES 2048
#define VRAM_ADDR_BASE 0x100000
#define VRAM_ADDR_STEP 0x10000

typedef struct {
    uint32_t vram_addr;
    GLuint tex_id;
    int width, height;
    int has_alpha;
    int is_punch_through; /* 1 = ARGB1555 (alpha test), 0 = ARGB4444 (blend) */
    char path[256];
} CachedTexture;

static CachedTexture g_tex_cache[MAX_CACHED_TEXTURES];
static int g_tex_cache_count = 0;
static GLuint g_current_tex_id = 0;
static uint32_t g_next_vram_addr = VRAM_ADDR_BASE;

/* (654) The renderers ask for a texture's flags per STRIP
 * (kmyTextureHasAlpha / kmyTextureIsPunchThrough / the bind in
 * context_flush): 10 700 lookups a frame in S22_GS, each a linear walk
 * over a few hundred cache entries -- 16 % of the frame in gprof.  A
 * direct-mapped hint table in front of the walk makes a repeat lookup
 * O(1); a miss or a stale slot falls through to the walk and refreshes. */
#define TEX_HINT_SLOTS 4096
static int g_tex_hint[TEX_HINT_SLOTS];      /* cache index + 1, 0 = none */

static CachedTexture *texture_cache_lookup(uint32_t vram_addr)
{
    unsigned h = (unsigned)((vram_addr >> 5) ^ (vram_addr >> 17)) & (TEX_HINT_SLOTS - 1);
    int hint = g_tex_hint[h] - 1;
    if (hint >= 0 && hint < g_tex_cache_count && g_tex_cache[hint].vram_addr == vram_addr)
        return &g_tex_cache[hint];
    for (int i = 0; i < g_tex_cache_count; i++) {
        if (g_tex_cache[i].vram_addr == vram_addr) {
            g_tex_hint[h] = i + 1;
            return &g_tex_cache[i];
        }
    }
    return NULL;
}

static void texture_cache_bind(uint32_t vram_addr)
{
    CachedTexture *ct = texture_cache_lookup(vram_addr);
    if (ct) {
        glBindTexture(GL_TEXTURE_2D, ct->tex_id);
        g_current_tex_id = ct->tex_id;
    }
}

uint32_t kmyTextureLoadFromAhf(const char *ahf_path)
{
    /* Every caller builds a "...\\%s.PVR" path, because that is what the DC's
     * own literals say. A handful of textures ship as .AVQ instead -- the same
     * VQ pixel data in a 9-byte container (docs/formats.md's "AVQ" section).
     * Retrying the same basename with the sibling extension is enough to make
     * them reachable; pvr_upload_texture dispatches on the magic from there. */
    char alt[512];
    int  from_disk = 0;
    void *disk_data = NULL;
    int   disk_size = 0;
    char  disk_path[1024];

    if (!game_ahf_find_entry(ahf_path)) {
        size_t n = strlen(ahf_path);
        int retried = 0;
        if (n >= 4 && n < sizeof(alt) && strcasecmp(ahf_path + n - 4, ".PVR") == 0) {
            memcpy(alt, ahf_path, n - 3);
            memcpy(alt + n - 3, "AVQ", 4);
            retried = game_ahf_find_entry(alt);
            if (retried) ahf_path = alt;
        }
        if (!retried) {
            /* Not in the open archive. It may still be a real asset that
             * simply lives in a DIFFERENT archive -- the DC has them all
             * resident, this port keeps one primary plus one supplemental
             * open. Fall back to the extracted tree, exactly as ui_text.c's
             * load_font already does for font atlases. See asset_index.h. */
            if (asset_index_find(ahf_path, disk_path, sizeof(disk_path)) ||
                (n >= 4 && strcasecmp(ahf_path + n - 4, ".PVR") == 0 &&
                 asset_index_find(alt, disk_path, sizeof(disk_path)))) {
                FILE *f = hh_fopen(disk_path, "rb");
                if (f) {
                    fseek(f, 0, SEEK_END);
                    long sz = ftell(f);
                    fseek(f, 0, SEEK_SET);
                    if (sz > 16 && sz < 32 * 1024 * 1024) {
                        disk_data = malloc((size_t)sz);
                        if (disk_data && fread(disk_data, 1, (size_t)sz, f) == (size_t)sz) {
                            disk_size = (int)sz;
                            from_disk = 1;
                        } else { free(disk_data); disk_data = NULL; }
                    }
                    fclose(f);
                }
            }
            if (!from_disk) {
                /* Report each missing path ONCE. Before this the same handful
                 * of misses reprinted every frame (measured: 26 identical
                 * lines for Font_Estile.PVR in a 25-second run). */
                static char missed[64][256];
                static int  missed_n = 0;
                int seen = 0;
                for (int i = 0; i < missed_n; i++)
                    if (strcasecmp(missed[i], ahf_path) == 0) { seen = 1; break; }
                if (!seen) {
                    if (missed_n < 64)
                        snprintf(missed[missed_n++], sizeof(missed[0]), "%s", ahf_path);
                    fprintf(stderr, "[tex] not in archive or assets tree: %s\n", ahf_path);
                }
                return 0;
            }
        }
    }

    // Get the AHF entry's actual path for dedup (considers subdirectory/case)
    const char *entry_path = from_disk ? disk_path : game_ahf_entry_path(-1);
    for (int i = 0; i < g_tex_cache_count; i++) {
        if (entry_path && strcasecmp(g_tex_cache[i].path, entry_path) == 0) {
            if (disk_data) free(disk_data);
            return g_tex_cache[i].vram_addr;
        }
    }

    int data_size = from_disk ? disk_size : game_ahf_entry_size();
    void *data    = from_disk ? disk_data : game_ahf_entry_data();
    if (!data || data_size < 16) {
        fprintf(stderr, "[tex] Bad AHF entry data for %s\n", ahf_path);
        if (disk_data) free(disk_data);
        return 0;
    }

    unsigned int gl_tex = pvr_upload_texture(data, data_size);
    if (!gl_tex) {
        fprintf(stderr, "[tex] Failed to decode/upload PVR from %s\n", ahf_path);
        if (disk_data) free(disk_data);
        return 0;
    }

    if (g_tex_cache_count >= MAX_CACHED_TEXTURES) {
        fprintf(stderr, "[tex] Texture cache full, can't load %s\n", ahf_path);
        if (disk_data) free(disk_data);
        return 0;
    }

    uint32_t vram = g_next_vram_addr;
    g_next_vram_addr += VRAM_ADDR_STEP;

    g_tex_cache[g_tex_cache_count].vram_addr = vram;
    g_tex_cache[g_tex_cache_count].tex_id = gl_tex;
    g_tex_cache[g_tex_cache_count].width = 0;
    g_tex_cache[g_tex_cache_count].height = 0;
    g_tex_cache[g_tex_cache_count].has_alpha = pvr_has_alpha(data, data_size);
    g_tex_cache[g_tex_cache_count].is_punch_through = pvr_is_punch_through(data, data_size);
    strncpy(g_tex_cache[g_tex_cache_count].path,
            entry_path ? entry_path : ahf_path,
            sizeof(g_tex_cache[g_tex_cache_count].path) - 1);
    g_tex_cache[g_tex_cache_count].path[sizeof(g_tex_cache[g_tex_cache_count].path) - 1] = '\0';
    g_tex_cache_count++;

    if (disk_data) free(disk_data);      /* pvr_upload_texture copies to GL */
    return vram;
}

int kmyGetCachedTextureCount(void)
{
    return g_tex_cache_count;
}

uint32_t kmyGetCachedTextureVRAM(int index)
{
    if (index < 0 || index >= g_tex_cache_count) return 0;
    return g_tex_cache[index].vram_addr;
}

void kmyBindTextureVRAM(uint32_t vram_addr)
{
    texture_cache_bind(vram_addr);
}

int kmyTextureHasAlpha(uint32_t vram_addr)
{
    CachedTexture *ct = texture_cache_lookup(vram_addr);
    return ct ? ct->has_alpha : 0;
}

int kmyTextureIsPunchThrough(uint32_t vram_addr)
{
    CachedTexture *ct = texture_cache_lookup(vram_addr);
    return ct ? ct->is_punch_through : 0;
}

void kmyTextureCacheClear(void)
{
    for (int i = 0; i < g_tex_cache_count; i++)
        glDeleteTextures(1, &g_tex_cache[i].tex_id);
    g_tex_cache_count = 0;
    g_next_vram_addr = VRAM_ADDR_BASE;
    g_current_tex_id = 0;
}

void kmySetWindowTitle(const char *title)
{
    if (window) SDL_SetWindowTitle(window, title);
}

// --- Render contexts ---
enum {
    CTX_LIST = 0,
    CTX_OPAQUE0,
    CTX_OPAQUE1,
    CTX_OPAQUE2,
    CTX_TRANS0,
    CTX_TRANS1,
    CTX_TRANS2,
    CTX_PUNCHTHROUGH,
    CTX_SHADOW,
    CTX_COUNT
};

#define MAX_BATCH_VERTS     131072   /* 128K verts per context — supports full level scenes */
/* War 64, dann 4096 -- und 4096 war immer noch zu klein. Gemessen mit
 * `HH_VTX=1` (die Sonde zaehlt jetzt auch verworfene Streifen):
 *
 *     FACTORYAREA, Kontext OPAQUE0:  21449 von 25545 Streifen VERWORFEN
 *     BEACHAREA,   Kontext OPAQUE0:  10434 von 14530 Streifen VERWORFEN
 *
 * `kmStartStrip()` bricht bei voller Liste still ab, also fehlten in den
 * grossen Aussenlevels 72 bis 84 Prozent der Geometrie -- ohne Fehlermeldung
 * und ohne dass es je jemandem auffiel, weil die Levelszene aus anderen
 * Gruenden ohnehin nichts Deutbares zeigte (todo (355)-(358)).
 *
 * 32768 deckt den gemessenen Hoechstwert mit Luft. Kosten: die Streifenliste
 * waechst je Kontext auf das Achtfache; die Sonde druckt `sizeof` beim
 * ersten Bild, damit die Zahl nicht geraten werden muss. */
#define MAX_RECORDED_STRIPS  32768

typedef struct {
    float    x, y, z;
    float    u, v;
    uint8_t  r, g, b, a;
} BatchVertex;

/* See kmySetFilterOverride() below. Declared here because the flush loop
 * reads it long before the accessors are defined. */
static int g_filter_override = 0;
static uint32_t g_offset_rgb = 0;   /* (1155) kmySetOffsetColor */
int hh_lighting_active(void);       /* src/lighting.c */
/* (1155) GL 1.4, through the context like glFogCoordPointer -- a directly
 * linked call does not reach it here */
typedef void (*SecColor3ubFn)(GLubyte, GLubyte, GLubyte);
static SecColor3ubFn p_glSecondaryColor3ub;
static int           p_sec_tried;

typedef struct {
    int      start_vert;
    int      vert_count;
    uint32_t vram_addr;
    int      tex_enabled;
    /* Per-surface texture filter, from the AOB's FILT tag. Ground truth:
     * FUN_8c0b8e80 strcmp's the tag following FILT against "NONE" (-> 0) and
     * "BILI" (-> 4), and FUN_8c0b935c ORs that into the surface flag word,
     * whose bit 2 the polygon-header builder FUN_8c0c3fa4 shifts into the
     * TSP filter field (`(flags & 0xc) << 11`). The flag word initialises to
     * 3, so a surface with no FILT tag has the bit clear: point sampling is
     * the DEFAULT, bilinear is opt-in. See todo.md (50)/(51). */
    int      filter_bilinear;
    /* Per-surface additive blending, from the AOB's ADDI tag. Ground truth:
     * FUN_8c0b935c's tag table (pointer table at 0x8c13d6e8, entry 1) ORs
     * 0x10 into the surface flag word for ADDI. FUN_8c0c3fa4 then uses that
     * bit twice: it forces the translucent path (taking the opaque branch
     * requires `(*puStack_48 & 0x10) == 0`), and it selects the TSP DST blend
     * function via `~flags & 0x10` -- clear yields Inverse Src Alpha (normal),
     * set yields One (additive). SRC is Src Alpha either way. todo.md (54). */
    int      blend_additive;
    /* (708) the strip's own cull mode -- the DC decides per polygon header
     * (FUN_8c0c3fa4 inherits the template 0x8c2473f4's bits for the object
     * renderers, the 2D drawers build their own), so one mode per context
     * cannot say it (681).  0 = none; 2 = the mode that matched the
     * un-culled scene pixel for pixel, set by the object renderers. */
    int      cull;
    /* (1155) the PVR2 face OFFSET colour (0x00RRGGBB, 0 = none): lit
     * objects add it after texturing -- see kmySetOffsetColor() */
    uint32_t offset_rgb;
    /* (869) Bit 5 des Oberflaechenworts (`API[51]`): diese Flaeche EMPFAENGT
     * keinen Schatten. `FUN_8c0c3fa4` setzt sonst im Polygonkopf Bit 7 von
     * Obj Control (Modifier-Volume ein). Hier: das Stencilbit 0x80 bleibt 0. */
    int      no_modvol;
    /* (1220) NFOG: SURF tag 14 (FUN_8c0b935c 0x8c0b974c `or #64`) sets bit
     * 0x40 of the surface word; FUN_8c0c3fa4 turns it into TSP FogControl
     * = 10b ("no fog", bit 23 via `or #1` at 0x8c0c4638 and 8+4+11 shifts),
     * else 00b (table fog).  Explosions, rockets, muzzle FX carry it. */
    int      no_fog;
    /* (1318) ISP depth compare ALWAYS (bits 31..29 = 7 of the ISP word
     * template [0x8c150dfc]+4, FUN_8c0b02bc): the race arrow on top. */
    int      depth_always;
} RecordedStrip;

typedef struct {
    BatchVertex    verts[MAX_BATCH_VERTS];
    int            vert_count;

    RecordedStrip  strips[MAX_RECORDED_STRIPS];
    int            strip_count;
    int            strip_ready;
    uint32_t       current_vram;
    int            tex_enabled;
    int            current_filter;
    int            current_blend_additive;
    int            current_cull;              /* (708) kmySetStripCull */

    float          proj[16];

    int            culling_mode;
    int            modifier_inst;
    int            ignore_tex_alpha;
    int            punch_through;
} RenderContext;

static RenderContext g_ctx[CTX_COUNT];
static int g_active_ctx = CTX_LIST;

/* (869) Schattenvolumen -- siehe kmyShadowVolumeBegin() weiter unten. */
static int g_no_modvol = 0;
static int g_no_fog = 0;   /* (1220) kmySetStripNoFog */
static int g_no_offset = 0;   /* (1447) kmySetStripNoOffset */
static int g_depth_always = 0;   /* (1318) kmySetStripDepthAlways */
static int g_have_stencil = 0;
static int kmy_receiver_ctx(int ctx);

// Post-render hook — called after render_contexts() in kmRender, before swap
static void (*g_post_render_hook)(void) = NULL;
/* (1449) drawn after the opaque + punch-through lists, before the translucent ones */
static void (*g_pre_trans_hook)(void) = NULL;
static void (*g_scene_overlay_hook)(void) = NULL;   /* (924) */
void kmySetSceneOverlayHook(void (*hook)(void)) { g_scene_overlay_hook = hook; }

/* Second, independent per-frame hook, drawn right after g_post_render_hook.
 * Exists because that slot is a single pointer already claimed by
 * src/game_main.c's browser/level hooks; a UI overlay living in its own
 * module needs somewhere to draw from without editing that file. */
static void (*g_overlay_hook)(void) = NULL;

/* Runs after every kmyAddOverlayHook() -- see kmySetTopOverlayHook(). */
static void (*g_top_overlay_hook)(void) = NULL;

/* Deferred-screenshot state -- see kmySaveScreenshot() at the bottom of this
 * file for why the capture cannot happen where the caller asks for it. */
static char g_shot_path[512];
static int  g_shot_pending = 0;
static void kmy_capture_now(const char *path);

// Depth fog state (matches PVR hardware fog; applied to all 3D contexts)
static int   g_fog_enabled  = 0;
static float g_fog_density  = 0.005f;
static float g_fog_start    = 30.0f;
static float g_fog_end      = 400.0f;
static float g_fog_color[4] = { 0.03f, 0.04f, 0.07f, 1.0f };
/* (919) die DC-Tabelle 0x8c2371f4 (Index 0 = nah) und ihr Einsatz */
static float g_fog_tab[128];
static int   g_fog_tab_valid = 0;
static int   g_fog_tab_live  = 0;        /* dieser Kontext zeichnet mit der Tabelle */
static float g_fog_mv[16];
static float *g_batch_fog;
typedef void (*FogCoordPtrFn)(GLenum, GLsizei, const void *);
static FogCoordPtrFn p_glFogCoordPointer;
static float g_fog_base[4];              /* near, a, far, b fuer den Neuaufbau je Bild */
#define FOG_VOL_MAX 100                  /* FUN_8c071af8: >= 100 -> abgewiesen */
static float g_fog_vol[FOG_VOL_MAX][10]; /* 0x8c237590 */
static int   g_fog_vol_id[FOG_VOL_MAX];  /* 0x8c2373f8 */
static int   g_fog_vol_n, g_fog_vol_next;
static unsigned g_fog_vol_frame = ~0u;
static void fog_volumes_tick(void);
#ifndef GL_FOG_COORDINATE_SOURCE
#define GL_FOG_COORDINATE_SOURCE 0x8450
#define GL_FOG_COORDINATE        0x8451
#define GL_FRAGMENT_DEPTH        0x8452
#define GL_FOG_COORDINATE_ARRAY  0x8457
#endif

// Simple directional lighting (off by default; toggle with kmySetLighting)
// Vertex color drives GL_COLOR_MATERIAL diffuse; flat normal per strip computed from first triangle.
static int   g_lighting_enabled = 0;
static float g_light_dir[4]     = { 0.6f, 1.0f, 0.5f, 0.0f }; /* w=0 → directional */
static float g_light_ambient[4] = { 0.30f, 0.30f, 0.33f, 1.0f };
static float g_light_diffuse[4] = { 0.75f, 0.75f, 0.75f, 1.0f };

static void init_context_defaults(void)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, 640, 480, 0, -1, 1);
    glGetFloatv(GL_PROJECTION_MATRIX, g_ctx[CTX_LIST].proj);
    glMatrixMode(GL_MODELVIEW);

    for (int i = 1; i < CTX_COUNT; i++)
        g_ctx[i].proj[0] = g_ctx[i].proj[5] = g_ctx[i].proj[10] = g_ctx[i].proj[15] = 1.0f;
    /* Transparent contexts default to standard alpha blending (modifier_inst 4) */
    g_ctx[CTX_TRANS0].modifier_inst = 4;
    g_ctx[CTX_TRANS1].modifier_inst = 4;
    g_ctx[CTX_TRANS2].modifier_inst = 4;
    /* Punch-through: alpha test at 50% — ARGB1555 is either 0 or 255 so any mid threshold works */
    g_ctx[CTX_PUNCHTHROUGH].punch_through = 128;
}

void kmySetInitialWindowSize(int w, int h)
{
    if (initialized) return;  /* too late — window already created */
    if (w >= 320) init_w = w;
    if (h >= 240) init_h = h;
}

/* ── (1632) Reversed-Z ──────────────────────────────────────────────────
 *
 * Die DC speichert je Pixel 1/w als 32-Bit-Float (PowerVR ISP). Der Port
 * zeichnete in den Standard-Framebuffer mit 24 Bit Festkomma-Tiefe und
 * Nahebene 1,0: in 2000 Einheiten Abstand loest das nur ~0,24 Einheiten auf.
 * Flaechen, die die Modelle bewusst knapp voreinander legen, kaempften
 * darum, sobald sich die Kamera bewegte -- die Radscheiben der Vans (1,17
 * auseinander), das `carshadow`-Quad unter jedem Auto, Graffiti an Waenden.
 *
 * Nachbildung: Szene in ein FBO mit GL_DEPTH32F_STENCIL8, glClipControl
 * (LOWER_LEFT, ZERO_TO_ONE), Perspektive bildet Nah -> 1, Fern -> 0
 * (sh4math.c, Tiefe = A + B/w), Clear 0, Vergleich GEQUAL. Vor dem Tausch
 * wird die Farbe ins Fenster kopiert. HH_REVERSED_Z=0 = alt. */
#ifndef GL_ZERO_TO_ONE
#define GL_ZERO_TO_ONE 0x935F
#endif
#ifndef GL_NEGATIVE_ONE_TO_ONE
#define GL_NEGATIVE_ONE_TO_ONE 0x935E
#endif
extern int g_mat4_reversed_z;
static int    g_rz = 0;        /* Reversed-Z-Konvention aktiv */
static int    g_fbo_on = 0;    /* Szene laeuft im FBO */
static GLuint g_scene_fbo = 0, g_scene_color = 0, g_scene_depth = 0;
static int    g_scene_w = 0, g_scene_h = 0;
typedef void   (*RzGenFn)(GLsizei, GLuint *);
typedef void   (*RzBindFn)(GLenum, GLuint);
typedef void   (*RzRbStoreFn)(GLenum, GLenum, GLsizei, GLsizei);
typedef void   (*RzFbRbFn)(GLenum, GLenum, GLenum, GLuint);
typedef void   (*RzBlitFn)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef GLenum (*RzStatFn)(GLenum);
typedef void   (*RzClipFn)(GLenum, GLenum);
static RzGenFn rz_genfb, rz_genrb; static RzBindFn rz_bindfb, rz_bindrb;
static RzRbStoreFn rz_rbstore; static RzFbRbFn rz_fbrb; static RzBlitFn rz_blit;
static RzStatFn rz_stat; static RzClipFn rz_clip;
#define RZ_FB (g_fbo_on ? g_scene_fbo : 0)   /* Ziel statt Fenster-Framebuffer 0 */

int kmyReversedZ(void) { return g_rz; }

unsigned int kmyDepthFn(unsigned int f)
{
    if (!g_rz) return f;
    switch (f) {
    case GL_LESS:    return GL_GREATER;
    case GL_LEQUAL:  return GL_GEQUAL;
    case GL_GREATER: return GL_LESS;
    case GL_GEQUAL:  return GL_LEQUAL;
    default:         return f;
    }
}

/* Zur Kamera hin heisst bei Reversed-Z groessere Tiefe: Vorzeichen drehen. */
void kmyPolygonOffset(float factor, float units)
{
    glPolygonOffset(g_rz ? -factor : factor, g_rz ? -units : units);
}

void kmyDepthClassic(int on)
{
    if (!g_rz) return;
    rz_clip(GL_LOWER_LEFT, on ? GL_NEGATIVE_ONE_TO_ONE : GL_ZERO_TO_ONE);
    glClearDepth(on ? 1.0 : 0.0);
    /* (1907) the comparison belongs to the convention: left on GEQUAL against a
     * clear of 1.0 nothing at all passed, and the bank puzzle was black */
    glDepthFunc(on ? GL_LEQUAL : GL_GEQUAL);
}

/* FBO an die Zeichenflaeche anpassen und binden. */
static int rz_scene_bind(void)
{
    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    if (w <= 0 || h <= 0) return 0;
    if (!g_scene_fbo || w != g_scene_w || h != g_scene_h) {
        if (!g_scene_fbo) { rz_genfb(1, &g_scene_fbo); rz_genrb(1, &g_scene_color); rz_genrb(1, &g_scene_depth); }
        rz_bindrb(GL_RENDERBUFFER, g_scene_color);
        rz_rbstore(GL_RENDERBUFFER, GL_RGBA8, w, h);
        rz_bindrb(GL_RENDERBUFFER, g_scene_depth);
        rz_rbstore(GL_RENDERBUFFER, GL_DEPTH32F_STENCIL8, w, h);
        rz_bindrb(GL_RENDERBUFFER, 0);
        rz_bindfb(GL_FRAMEBUFFER, g_scene_fbo);
        rz_fbrb(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g_scene_color);
        rz_fbrb(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g_scene_depth);
        GLenum st = rz_stat(GL_FRAMEBUFFER);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            fprintf(stderr, "[kamui2] (1632) Szenen-FBO unvollstaendig (0x%x)\n", st);
            rz_bindfb(GL_FRAMEBUFFER, 0);
            return 0;
        }
        g_scene_w = w; g_scene_h = h;
    }
    rz_bindfb(GL_FRAMEBUFFER, g_scene_fbo);
    return 1;
}

static void rz_init(void)
{
    const char *e = getenv("HH_REVERSED_Z");
    if (e && e[0] == '0') { fprintf(stderr, "[kamui2] (1632) Reversed-Z aus (HH_REVERSED_Z=0)\n"); return; }
    rz_genfb   = (RzGenFn)SDL_GL_GetProcAddress("glGenFramebuffers");
    rz_genrb   = (RzGenFn)SDL_GL_GetProcAddress("glGenRenderbuffers");
    rz_bindfb  = (RzBindFn)SDL_GL_GetProcAddress("glBindFramebuffer");
    rz_bindrb  = (RzBindFn)SDL_GL_GetProcAddress("glBindRenderbuffer");
    rz_rbstore = (RzRbStoreFn)SDL_GL_GetProcAddress("glRenderbufferStorage");
    rz_fbrb    = (RzFbRbFn)SDL_GL_GetProcAddress("glFramebufferRenderbuffer");
    rz_blit    = (RzBlitFn)SDL_GL_GetProcAddress("glBlitFramebuffer");
    rz_stat    = (RzStatFn)SDL_GL_GetProcAddress("glCheckFramebufferStatus");
    rz_clip    = (RzClipFn)SDL_GL_GetProcAddress("glClipControl");
    if (!(rz_genfb && rz_genrb && rz_bindfb && rz_bindrb && rz_rbstore && rz_fbrb && rz_blit && rz_stat && rz_clip)) {
        fprintf(stderr, "[kamui2] (1632) Reversed-Z: GL-Einstiege fehlen (glClipControl?), alte Tiefe\n");
        return;
    }
    while (glGetError() != GL_NO_ERROR) {}
    if (!rz_scene_bind()) return;
    g_fbo_on = 1;
    if (getenv("HH_RZ_FBO_ONLY")) {   /* SONDE: FBO mit Float-Tiefe, alte Konvention -- trennt FBO- von Z-Wirkung */
        fprintf(stderr, "[kamui2] (1632) SONDE: nur FBO, alte Tiefenkonvention\n");
        return;
    }
    rz_clip(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    GLenum er = glGetError();
    if (er != GL_NO_ERROR) {
        fprintf(stderr, "[kamui2] (1632) Reversed-Z: GL-Fehler 0x%x, alte Tiefe\n", er);
        rz_bindfb(GL_FRAMEBUFFER, 0);
        g_fbo_on = 0;
        return;
    }
    glClearDepth(0.0);
    glDepthFunc(GL_GEQUAL);
    g_rz = 1;
    g_mat4_reversed_z = 1;
    fprintf(stderr, "[kamui2] (1632) Reversed-Z: Szenen-FBO %dx%d, Tiefe 32F, ClipControl 0..1\n", g_scene_w, g_scene_h);
}

/* Farbe des Szenen-FBO ins Fenster, tauschen, FBO wieder binden. */
static void rz_swap(void)
{
    if (g_fbo_on) {
        rz_bindfb(GL_READ_FRAMEBUFFER, g_scene_fbo);
        rz_bindfb(GL_DRAW_FRAMEBUFFER, 0);
        rz_blit(0, 0, g_scene_w, g_scene_h, 0, 0, g_scene_w, g_scene_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    SDL_GL_SwapWindow(window);
    if (g_fbo_on) rz_bindfb(GL_FRAMEBUFFER, g_scene_fbo);
}

int kmyInitializeDriver(void)
{
    if (initialized) return 0;
    /* The joystick/game-controller subsystems are left out entirely when
     * gamepad support is off, so no device is enumerated and no button event
     * is ever queued -- gating only the two SDL_GameControllerOpen() calls is
     * not enough on its own, but both are gated too so that the intent is
     * readable at each site. */
    Uint32 sdl_subsystems = SDL_INIT_VIDEO | SDL_INIT_AUDIO;
    if (pad_wanted())
        sdl_subsystems |= SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER;
    SDL_Init(sdl_subsystems);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    /* (869) Schattenvolumen brauchen einen Stencilpuffer. */
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    window = SDL_CreateWindow("Headhunter PC",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        init_w, init_h, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    ctx = SDL_GL_CreateContext(window);
    rz_init();
    {   GLint sb = 0;
        glGetIntegerv(GL_STENCIL_BITS, &sb);
        g_have_stencil = (sb >= 8);
        GLint db = 0; glGetIntegerv(GL_DEPTH_BITS, &db);
        fprintf(stderr, "[kamui2] Stencil: %d Bit%s, Tiefe %d Bit\n", (int)sb,
                g_have_stencil ? "" : " -- Schattenvolumen AUS", (int)db);
    }
    display_w = init_w;
    display_h = init_h;
    glViewport(0, 0, display_w, display_h);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    initialized = 1;
    fps_last_time = SDL_GetTicks();
    init_context_defaults();
    /* Open first available gamepad -- unless the run asked not to.
     *
     * `--gamepad 0` (config key `gamepad`) exists because SDL_VIDEODRIVER=
     * offscreen only disables *video*: the joystick/game-controller
     * subsystems keep enumerating real hardware and keep delivering button
     * events, so a controller attached to the machine keeps pressing the
     * level scene's bindings during an unattended run. See todo.md (172) --
     * that is what made repeated headless runs of one unchanged build report
     * 26, 5 and 9 level reloads. */
    if (!pad_wanted()) {
        fprintf(stderr, "[kamui2] Gamepad: disabled (%s)\n", g_config.gamepad ? "no window" : "--gamepad 0");
    } else {
        for (int i = 0; i < SDL_NumJoysticks(); i++) {
            if (SDL_IsGameController(i)) {
                g_controller = SDL_GameControllerOpen(i);
                if (g_controller) {
                    g_input.gp_connected = 1;
                    fprintf(stderr, "[kamui2] Gamepad connected: %s\n",
                            SDL_GameControllerName(g_controller));
                    break;
                }
            }
        }
        if (!g_controller)
            fprintf(stderr, "[kamui2] Gamepad: none attached\n");
    }
    fprintf(stderr, "[kamui2] kmyInitializeDriver: SDL+GL window created (%d render contexts)\n", CTX_COUNT);
    return 0;
}

void kmyAllocateFrameBuffer(int mode, uint32_t *hnd, uint32_t *shadow)
{
    *hnd = 1;
    *shadow = 0;
}
void kmyReleaseFrameBufferHandle(uint32_t hnd) { (void)hnd; }
void kmyAllocateNativeCommandBuffer(int size, void *a, void *b) { (void)size; (void)a; (void)b; }
void kmyConnectInterrupt(int irq, void (*cb)(void), int p) { (void)irq; (void)cb; (void)p; }
void kmyEnableInterrupt(int level) { (void)level; }
int  kmyGetInterruptLevel(void) { return 0; }

void kmyWaitVBlank(void)
{
    if (g_vsync_enabled)
        rz_swap();
}

float kmyGetDeltaTime(void)
{
    return g_delta_time;
}

void kmySetVsync(int enabled)
{
    g_vsync_enabled = enabled;
    SDL_GL_SetSwapInterval(enabled ? 1 : 0);
}

void kmySetMaxFPS(int fps)
{
    g_max_fps = (fps > 0) ? fps : 0;
}

uint32_t kmyGetFrameCount(void)
{
    return frame_count;
}

// --- Render context pipeline ---

// Forward declarations for functions used by context flush
static CachedTexture *texture_cache_lookup(uint32_t vram_addr);

static void context_apply_projection(const float *proj)
{
    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(proj);
    // Modelview is caller's responsibility — set before kmRender()
    glMatrixMode(GL_MODELVIEW);
}


/* ── Buendeln der Streifen zu wenigen Zeichenaufrufen (todo.md 557) ───
 *
 * Gemessen (556): 25 813 Zeichenaufrufe fuer 67 317 Dreiecke, und
 * ~0,5 us Treiber-Overhead je Aufruf ergeben genau die gemessenen 12,9 ms.
 * Der Umbau auf Vertexarrays half nichts, weil er die AUFRUFZAHL nicht
 * antastete -- das war die falsche Haelfte.
 *
 * Die Zahl, die den Weg weist: **24 023 der 25 813 Streifen teilen ihren
 * Zustand mit dem Vorgaenger** (gleiche Textur, gleicher Filter, gleicher
 * Blendmodus, gleicher Kontext). Zusammengelegt bleiben rund 1 800 Aufrufe.
 *
 * Zusammengelegt wird als `GL_TRIANGLES`, nicht als laengerer
 * `GL_TRIANGLE_STRIP`: Streifen aneinanderzuhaengen braucht entartete
 * Dreiecke und kehrt die Wickelrichtung um, `GL_TRIANGLES` nicht. Der
 * Preis sind 3 statt ~1,8 Vertices je Dreieck (201 951 statt 118 943 je
 * Bild) -- Daten gegen Aufrufe getauscht, und die Aufrufe sind das Teure.
 *
 * Die Wickelrichtung wird dabei genau so nachgebildet, wie ein
 * `GL_TRIANGLE_STRIP` sie erzeugt: bei ungeradem Dreieck sind die ersten
 * beiden Ecken vertauscht. Ohne das waere jede zweite Flaeche
 * rueckseitenkulliert. */
/* (1455) Schatten auf Durchscheinendem.  ROM: der Polygonkopf-Erbauer
 * FUN_8c0c3fa4 setzt das Schattenbit 0x80 (PCW Bit 7) auch im
 * durchscheinenden Zweig (local_50 = 1), ausser bei Oberflaechenbit 0x20
 * (API[51]); Durchgang 0 traegt KM_PASSINFO_UA_OPMOD_AS_TRMOD (1453) -- die
 * opaken Volumen gelten auch fuer die durchscheinende Liste.  Bis hierher
 * markierte der Port nur opake/Durchstanz-Empfaenger.  g_tsh_live: Stencil-
 * bit 0x02 ist fuer die naechste durchscheinende Empfaengerschicht neu
 * gebildet (trans_shadow_prepare); batch_flush teilt dann jedes empfangende
 * Buendel in "draussen" (normal) und "drinnen" (Farbe x Intensitaet ueber
 * Textureinheit 1, vor dem Nebel und vor dem Mischen -- wie der PVR2 den
 * zweiten Parametersatz waehlt). */
static int    g_tsh_live;
static int    g_tsh_cur;
static GLuint g_tsh_gray_tex;
typedef void (*ActTexFn)(GLenum);
static ActTexFn p_glActiveTexture;

static void tsh_unit1(int on)
{
    p_glActiveTexture(GL_TEXTURE1);
    if (on) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_tsh_gray_tex);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }
    p_glActiveTexture(GL_TEXTURE0);
}

#define KM_BATCH_MAX_VERTS (MAX_BATCH_VERTS * 3)
static BatchVertex *g_batch;
static float      (*g_batch_nrm)[3];
static int          g_batch_n;
static int          g_batch_has_nrm;

/* (1958) THE FOG TABLE PER PIXEL.  The PVR2 looks the table up with each
 * pixel's 1/w; (919) did it per vertex, and a wall that runs from beside the
 * camera to far away carried its far end's fog right up to the lens (S22_GS,
 * the red wall: 7 % at 200 units, where fog starts at 1000).  Unit 2 holds the
 * table as a 1D texture over the eye depth (texgen, perspective correct) and
 * lerps the finished colour towards the fog colour.
 * HH_FOG_PIXEL=0 = alt (per vertex). */
#define FOG_TEX_N 4096
static ActTexFn g_fogpx_at;
static GLuint   g_fogpx_tex;
static int      g_fogpx_live;           /* unit 2 fogs this context */

static int fogpx_ready(void)
{
    static int ok = -1;
    if (ok >= 0) return ok;
    const char *e = getenv("HH_FOG_PIXEL");
    GLint units = 0;
    glGetIntegerv(GL_MAX_TEXTURE_UNITS, &units);
    g_fogpx_at = (ActTexFn)SDL_GL_GetProcAddress("glActiveTexture");
    ok = !(e && e[0] == '0') && g_fogpx_at && units >= 3;
    fprintf(stderr, "[kamui2] Nebeltabelle %s (%d Textureinheiten)\n", ok ? "je Bildpunkt (1958)" : "je Vertex (919)", (int)units);
    return ok;
}

static void fogpx_enable(int on)
{
    g_fogpx_at(GL_TEXTURE2);
    if (on) glEnable(GL_TEXTURE_1D); else glDisable(GL_TEXTURE_1D);
    g_fogpx_at(GL_TEXTURE0);
}

static void fogpx_begin(void)
{
    static float have[128]; static int valid = 0;
    static const GLfloat plane[4] = { 0.0f, 0.0f, -1.0f / 30720.0f, 0.0f };
    g_fogpx_at(GL_TEXTURE2);
    if (!g_fogpx_tex) {
        glGenTextures(1, &g_fogpx_tex);
        glBindTexture(GL_TEXTURE_1D, g_fogpx_tex);
        glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    } else glBindTexture(GL_TEXTURE_1D, g_fogpx_tex);
    if (!valid || memcmp(have, g_fog_tab, sizeof have) != 0) {
        static unsigned short px[FOG_TEX_N];
        for (int i = 0; i < FOG_TEX_N; i++) {
            float f = kmyFogTableLookup(((float)i + 0.5f) * 30720.0f / (float)FOG_TEX_N);
            px[i] = (unsigned short)((f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f) * 65535.0f + 0.5f);
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
        glTexImage1D(GL_TEXTURE_1D, 0, GL_ALPHA16, FOG_TEX_N, 0, GL_ALPHA, GL_UNSIGNED_SHORT, px);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        memcpy(have, g_fog_tab, sizeof have); valid = 1;
    }
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix(); glLoadIdentity();
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_EYE_LINEAR);
    glTexGenfv(GL_S, GL_EYE_PLANE, plane);
    glPopMatrix();
    glEnable(GL_TEXTURE_GEN_S);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_CONSTANT);  glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PREVIOUS);  glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_TEXTURE);   glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PREVIOUS); glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, g_fog_color);
    glEnable(GL_TEXTURE_1D);
    g_fogpx_at(GL_TEXTURE0);
}

static void batch_flush(void)
{
    if (g_batch_n <= 0) return;
    glVertexPointer(3, GL_FLOAT, sizeof(BatchVertex), &g_batch[0].x);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(BatchVertex), &g_batch[0].r);
    glTexCoordPointer(2, GL_FLOAT, sizeof(BatchVertex), &g_batch[0].u);
    if (g_batch_has_nrm) {
        glEnableClientState(GL_NORMAL_ARRAY);
        glNormalPointer(GL_FLOAT, 0, &g_batch_nrm[0][0]);
    } else {
        glDisableClientState(GL_NORMAL_ARRAY);
    }
    if (g_fog_tab_live && g_batch_fog && !g_fogpx_live) {
        /* (919) Nebelanteil je Vertex aus der Augentiefe, wie der PVR2 ihn
         * je Pixel aus 1/w in der Tabelle nachschlaegt */
        for (int i = 0; i < g_batch_n; i++) {
            const BatchVertex *bv = &g_batch[i];
            float ez = g_fog_mv[2] * bv->x + g_fog_mv[6] * bv->y + g_fog_mv[10] * bv->z + g_fog_mv[14];
            g_batch_fog[i] = kmyFogTableLookup(-ez);
        }
        glEnableClientState(GL_FOG_COORDINATE_ARRAY);
        p_glFogCoordPointer(GL_FLOAT, 0, g_batch_fog);
    }
    if (g_tsh_live && g_tsh_cur) {                 /* (1455) */
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0x00);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glStencilFunc(GL_EQUAL, 0x00, 0x02);
        glDrawArrays(GL_TRIANGLES, 0, g_batch_n);
        glStencilFunc(GL_EQUAL, 0x02, 0x02);
        tsh_unit1(1);
        glDrawArrays(GL_TRIANGLES, 0, g_batch_n);
        tsh_unit1(0);
        glDisable(GL_STENCIL_TEST);
        glStencilMask(0xff);
    } else {
        glDrawArrays(GL_TRIANGLES, 0, g_batch_n);
    }
    if (g_fog_tab_live && g_batch_fog && !g_fogpx_live) glDisableClientState(GL_FOG_COORDINATE_ARRAY);
    g_batch_n = 0;
    g_stat_draw_calls++;
}

/* Haengt einen Streifen als Dreiecke an das Buendel.
 *
 * `nx/ny/nz` sind die drei GETRENNTEN Normalenfelder des Glattnormalen-
 * Zweigs oder NULL. Getrennt liegend kann `glNormalPointer` sie nicht
 * lesen -- deshalb werden sie hier beim Anhaengen verschachtelt. Genau
 * daran ist (556) gescheitert: dort blieb der Zweig im Immediate Mode,
 * weil ich ihn fuer selten hielt. Er ist der Normalfall. */
static void batch_add_strip(const BatchVertex *v, int nv,
                            const float *nx, const float *ny, const float *nz)
{
    int t;
    if (!g_batch) {
        g_batch = (BatchVertex *)malloc(sizeof(BatchVertex) * KM_BATCH_MAX_VERTS);
        g_batch_nrm = (float (*)[3])malloc(sizeof(float) * 3 * KM_BATCH_MAX_VERTS);
        g_batch_fog = (float *)malloc(sizeof(float) * KM_BATCH_MAX_VERTS);
        if (!g_batch || !g_batch_nrm || !g_batch_fog) return;
    }
    for (t = 0; t < nv - 2; t++) {
        int a, b, c;
        if (g_batch_n + 3 > KM_BATCH_MAX_VERTS) batch_flush();
        if (t & 1) { a = t + 1; b = t; } else { a = t; b = t + 1; }
        c = t + 2;
        g_batch[g_batch_n]     = v[a];
        g_batch[g_batch_n + 1] = v[b];
        g_batch[g_batch_n + 2] = v[c];
        if (nx) {
            int k, src[3]; src[0] = a; src[1] = b; src[2] = c;
            for (k = 0; k < 3; k++) {
                g_batch_nrm[g_batch_n + k][0] = nx[src[k]];
                g_batch_nrm[g_batch_n + k][1] = ny[src[k]];
                g_batch_nrm[g_batch_n + k][2] = nz[src[k]];
            }
        }
        g_batch_n += 3;
    }
}

/* (1454) Durchscheinendes der Welt je Dreieck von hinten nach vorn.
 * ROM: FUN_8c04e7de setzt fuer Durchgang 0 (die Welt) dwRegionArrayFlag =
 * 0xa0, KM_PASSINFO_AUTOSORT -- der PVR2 sortiert die durchscheinende Liste
 * je PIXEL nach Tiefe (1453).  Der Port zeichnete in Aufzeichnungsreihen-
 * folge.  Naeherung hier: jeder Streifen wird in Einzeldreiecke zerlegt
 * (Wickelung wie im Streifen), nach der Augentiefe des Schwerpunkts sortiert
 * und als Ein-Dreieck-"Streifen" mit dem Zustand des Ursprungs gezeichnet;
 * aufeinanderfolgende gleiche Zustaende buendelt die Schleife weiter.
 * Falsch nur bei sich durchdringenden Dreiecken.  HH_TRANS_SORT=0 = alt. */
typedef struct { float key; int strip; int tri; } TransTri;
static TransTri      *g_ts_tri;
static BatchVertex   *g_ts_verts;
static RecordedStrip *g_ts_strips;
static int            g_ts_cap;

static int ts_cmp(const void *a, const void *b)
{
    const TransTri *x = (const TransTri *)a, *y = (const TransTri *)b;
    if (x->key < y->key) return -1;          /* weiter hinten (ez kleiner) zuerst */
    if (x->key > y->key) return 1;
    if (x->strip != y->strip) return x->strip - y->strip;   /* stabil */
    return x->tri - y->tri;
}

static int trans_sort_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRANS_SORT"); on = !(e && e[0] == '0'); }
    return on;
}

/* Baut die sortierte Liste; gibt die Zahl der Ein-Dreieck-Streifen zurueck,
 * oder -1, wenn nichts zu tun ist (dann zeichnet der Aufrufer wie bisher). */
static int trans_sort_build(const RenderContext *rc)
{
    int ntri = 0;
    for (int s = 0; s < rc->strip_count; s++)
        if (rc->strips[s].vert_count >= 3) ntri += rc->strips[s].vert_count - 2;
    if (ntri <= 1) return -1;
    if (ntri > g_ts_cap) {
        int cap = ntri + ntri / 2 + 1024;
        TransTri *t = (TransTri *)realloc(g_ts_tri, sizeof(TransTri) * cap);
        if (t) g_ts_tri = t;
        BatchVertex *v = (BatchVertex *)realloc(g_ts_verts, sizeof(BatchVertex) * 3 * cap);
        if (v) g_ts_verts = v;
        RecordedStrip *r = (RecordedStrip *)realloc(g_ts_strips, sizeof(RecordedStrip) * cap);
        if (r) g_ts_strips = r;
        if (!t || !v || !r) return -1;
        g_ts_cap = cap;
    }
    float mv[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);
    int n = 0;
    for (int s = 0; s < rc->strip_count; s++) {
        const RecordedStrip *rs = &rc->strips[s];
        if (rs->vert_count < 3) continue;
        const BatchVertex *v = &rc->verts[rs->start_vert];
        for (int t = 0; t < rs->vert_count - 2; t++) {
            float cx = (v[t].x + v[t+1].x + v[t+2].x) * (1.0f / 3.0f);
            float cy = (v[t].y + v[t+1].y + v[t+2].y) * (1.0f / 3.0f);
            float cz = (v[t].z + v[t+1].z + v[t+2].z) * (1.0f / 3.0f);
            g_ts_tri[n].key = mv[2] * cx + mv[6] * cy + mv[10] * cz + mv[14];
            g_ts_tri[n].strip = s; g_ts_tri[n].tri = t; n++;
        }
    }
    qsort(g_ts_tri, n, sizeof(TransTri), ts_cmp);
    for (int i = 0; i < n; i++) {
        const RecordedStrip *rs = &rc->strips[g_ts_tri[i].strip];
        const BatchVertex *v = &rc->verts[rs->start_vert];
        int t = g_ts_tri[i].tri, a, b;
        if (t & 1) { a = t + 1; b = t; } else { a = t; b = t + 1; }
        g_ts_verts[3*i]     = v[a];
        g_ts_verts[3*i + 1] = v[b];
        g_ts_verts[3*i + 2] = v[t + 2];
        g_ts_strips[i] = *rs;
        g_ts_strips[i].start_vert = 3 * i;
        g_ts_strips[i].vert_count = 3;
    }
    if (getenv("HH_TRANS_SORT_TRACE")) {
        static unsigned long fr; if ((fr++ % 120) == 0)
            fprintf(stderr, "[tsort] %d Dreiecke aus %d Streifen sortiert, Tiefe %.0f..%.0f\n",
                    n, rc->strip_count, g_ts_tri[0].key, g_ts_tri[n-1].key);
    }
    return n;
}

static int g_km_night;   /* (1137) */
static void context_flush(int ctx)
{
    RenderContext *rc = &g_ctx[ctx];
    if (rc->strip_count == 0) {
        rc->vert_count = 0;
        return;
    }

    context_apply_projection(rc->proj);

    /* (1454) die Streifenquelle: die aufgezeichnete oder die sortierte */
    const BatchVertex   *SV = rc->verts;
    const RecordedStrip *SS = rc->strips;
    int                  SN = rc->strip_count;
    if ((ctx == CTX_TRANS0 || ctx == CTX_TRANS1) && trans_sort_on()) {
        int n = trans_sort_build(rc);
        if (n > 0) { SV = g_ts_verts; SS = g_ts_strips; SN = n; }
    }

    // Depth fog: enable on all 3D contexts; suppress on 2D list and transparent to avoid double-fog
    if (g_fog_enabled && ctx != CTX_LIST) {
        glEnable(GL_FOG);
        /* (649) LINEAR between the level's near and far distance (API[166]:
         * 1000..6000 in S22_GS), not EXP2 on the script's density.  The
         * PVR2 fog table FUN_8c071618 builds is 128 floats over a
         * depth index, shaped by (near, density, far, factor) through
         * powf -- a curve between two DISTANCES.  Fed to GL_EXP2 as a
         * per-unit density, 0.01 meant exp(-(0.01*d)^2): fully beige at
         * 200 units, and every fogged level was a blank wall of fog colour
         * from the moment API[165] switched it on. */
        static int tab_arm = -1;
        if (tab_arm < 0) {
            const char *e = getenv("HH_FOG_TABLE");
            p_glFogCoordPointer = (FogCoordPtrFn)SDL_GL_GetProcAddress("glFogCoordPointer");
            tab_arm = !(e && e[0] == '0') && p_glFogCoordPointer;
            fprintf(stderr, "[kamui2] Nebel: %s\n", tab_arm ? "DC-Tabelle je Vertex (919)"
                    : (p_glFogCoordPointer ? "GL_LINEAR (Kontrollarm HH_FOG_TABLE=0)" : "GL_LINEAR (kein glFogCoordPointer)"));
        }
        g_fog_tab_live = tab_arm && g_fog_tab_valid;
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_DENSITY, g_fog_density);
        if (g_fog_tab_live) {
            /* Koordinate c = Nebelanteil: f = (1 - c)/(1 - 0) */
            glGetFloatv(GL_MODELVIEW_MATRIX, g_fog_mv);
            if (g_fog_vol_n > 0 && g_fog_vol_frame != (unsigned)frame_count) {
                g_fog_vol_frame = (unsigned)frame_count;
                fog_volumes_tick();
            }
            glFogi(GL_FOG_COORDINATE_SOURCE, GL_FOG_COORDINATE);
            glFogf(GL_FOG_START, 0.0f);
            glFogf(GL_FOG_END, 1.0f);
        } else {
            if (p_glFogCoordPointer) glFogi(GL_FOG_COORDINATE_SOURCE, GL_FRAGMENT_DEPTH);
            glFogf(GL_FOG_START, g_fog_start);
            glFogf(GL_FOG_END, g_fog_end);
        }
        glFogfv(GL_FOG_COLOR, g_fog_color);
        glHint(GL_FOG_HINT, GL_NICEST);
        g_fogpx_live = g_fog_tab_live && fogpx_ready();              /* (1958) */
        if (g_fogpx_live) { glDisable(GL_FOG); fogpx_begin(); }
    } else {
        glDisable(GL_FOG);
        g_fog_tab_live = 0;
    }

    // Apply modifier (blend mode) for this context
    switch (rc->modifier_inst) {
    case 0:
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        break;
    case 1:
        glEnable(GL_BLEND);
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        break;
    case 2:
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        break;
    case 3:
        glEnable(GL_BLEND);
        glBlendFunc(GL_DST_COLOR, GL_ZERO);
        break;
    case 4: /* standard alpha blend — used for CTX_TRANS contexts */
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        break;
    }
    /* Transparent contexts: don't write to depth buffer so back-to-front order is irrelevant */
    int is_alpha_ctx = (rc->modifier_inst >= 1 && rc->modifier_inst <= 4);
    if (is_alpha_ctx) glDepthMask(GL_FALSE);

    // Apply culling
    /* (657) HH_CULL=<0..3> overrides every context's mode, for the
     * measurement of what the DC's default -- KM_CULLCW (3) in the strip
     * context FUN_8c091ef0 builds at 0x8c2473f4, the template every
     * renderer's header inherits its word-1 high bits from -- maps to in
     * GL's y-up winding. */
    static int cull_override = -2;
    if (cull_override == -2) { const char *e = getenv("HH_CULL"); cull_override = e ? atoi(e) : -1; }
    int cull = (cull_override >= 0 && rc != &g_ctx[CTX_LIST]) ? cull_override : rc->culling_mode;
    /* The mirrored projection flips GL's notion of the winding. */
    GLenum ff = kmyWorldMirrored() ? GL_CW : GL_CCW;
    GLenum fb = kmyWorldMirrored() ? GL_CCW : GL_CW;
    switch (cull) {
    case 0: glDisable(GL_CULL_FACE); break;
    case 1: glEnable(GL_CULL_FACE); glFrontFace(ff); glCullFace(GL_BACK); break;
    case 2: glEnable(GL_CULL_FACE); glFrontFace(ff); glCullFace(GL_FRONT); break;
    case 3: glEnable(GL_CULL_FACE); glFrontFace(fb); glCullFace(GL_FRONT); break;
    default: glDisable(GL_CULL_FACE); break;
    }

    // Punch-through: enable alpha test if threshold < 0xFF
    if (ctx == CTX_PUNCHTHROUGH && rc->punch_through < 0xFF) {
        glEnable(GL_ALPHA_TEST);
        glAlphaFunc(GL_GEQUAL, rc->punch_through / 255.0f);
    } else {
        glDisable(GL_ALPHA_TEST);
    }

    // Texture alpha mode
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE,
              rc->ignore_tex_alpha ? GL_REPLACE : GL_MODULATE);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(kmyDepthFn(GL_LEQUAL));

    /* (1155) The fixed GL sun (asw_loader.c switches it on for every level
     * with a SUN light, from before the ROM lighting model) used to light
     * the objects a SECOND time on top of hh_light_vertex: back faces kept
     * 30 % ambient, and GL lighting replaced the secondary colour, so the
     * face offset colour never showed.  (78) had turned it off for BSPG
     * only.  Off while the ROM model runs; HH_GL_SUN=1 = the old way. */
    static int gl_sun = -1;
    if (gl_sun < 0) { const char *e = getenv("HH_GL_SUN"); gl_sun = (e && e[0] == '1'); }
    /* (2101) the goggles switch the ROM light model off (unlit, 0x8c0c434c);
     * the old GL sun must not step in for it, it cut the picture to 0.3 */
    static int nv_sun = -1;
    if (nv_sun < 0) { const char *e = getenv("HH_NV_SUN_OLD"); nv_sun = (e && e[0] == '1'); }
    int use_lighting = g_lighting_enabled && (ctx != CTX_LIST) && (gl_sun || !hh_lighting_active())
                       && (nv_sun || !g_km_night);
    if (use_lighting) {
        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glEnable(GL_NORMALIZE);
        glEnable(GL_COLOR_MATERIAL);
        glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
        glLightModelfv(GL_LIGHT_MODEL_AMBIENT, g_light_ambient);
        glLightfv(GL_LIGHT0, GL_POSITION, g_light_dir);
        glLightfv(GL_LIGHT0, GL_DIFFUSE,  g_light_diffuse);
        static const float black[4] = { 0, 0, 0, 1 };
        glLightfv(GL_LIGHT0, GL_AMBIENT,  black);
        glLightfv(GL_LIGHT0, GL_SPECULAR, black);
    } else {
        glDisable(GL_LIGHTING);
    }

    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    g_batch_n = 0;
    g_batch_has_nrm = use_lighting;   /* je Kontext konstant */

    /* Der Zustand des laufenden Buendels. -2 heisst "noch keiner". */
    int b_vram = -2, b_tex = -2, b_filt = -2, b_blend = -2, b_cull = -2;
    uint32_t b_off = 0xffffffffu;   /* (1155) */
    int b_nomv = -2;
    int b_nofog = -2;   /* (1220) */
    int b_dalw = 0;     /* (1318) */
    static int nfog_arm = -1;
    if (nfog_arm < 0) { const char *e = getenv("HH_NFOG"); nfog_arm = !(e && e[0] == '0'); }
    const int fog_ctx = g_fog_enabled && ctx != CTX_LIST && nfog_arm;
    const int tsh_ctx = g_tsh_live && (ctx == CTX_TRANS0 || ctx == CTX_TRANS1);   /* (1455) */

    /* (869) Empfaenger markieren: jede opake/Durchstanz-Flaeche, die nicht
     * per `API[51]` ausgenommen ist, setzt Stencilbit 0x80 dort, wo sie die
     * Tiefe gewinnt. Der Schattenpass verdunkelt nur Pixel mit diesem Bit --
     * so wie auf dem PVR2 nur Polygone mit Modifier-Bit vom opaken Volumen
     * getroffen werden. Durchscheinendes bleibt unberuehrt (das Spiel wirft
     * nur opake Volumen, `shadow_volume.h` b). */
    int mark = g_have_stencil && kmy_receiver_ctx(ctx);
    if (mark) {
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0x80);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }

    for (int s = 0; s < SN; s++) {
        const RecordedStrip *rs = &SS[s];
        if (rs->vert_count < 3) continue;

        /* Zustandswechsel? Dann erst das Buendel loswerden -- danach darf
         * GL umgestellt werden, vorher nicht. */
        int st_changed = ((int)rs->vram_addr != b_vram) ||
                         (rs->tex_enabled != b_tex) ||
                         (rs->filter_bilinear != b_filt) ||
                         (rs->blend_additive != b_blend) ||
                         (rs->cull != b_cull) ||
                         (rs->offset_rgb != b_off) ||
                         (mark && rs->no_modvol != b_nomv) ||
                         (fog_ctx && rs->no_fog != b_nofog) ||
                         (rs->depth_always != b_dalw) ||
                         (tsh_ctx && rs->no_modvol != b_nomv);
        if (st_changed) { batch_flush(); g_stat_state_changes++; }
        if (tsh_ctx && st_changed) { g_tsh_cur = !rs->no_modvol; b_nomv = rs->no_modvol; }   /* (1455) */
        if (st_changed && rs->depth_always != b_dalw) {          /* (1318) */
            glDepthFunc(rs->depth_always ? GL_ALWAYS : kmyDepthFn(GL_LEQUAL));
            b_dalw = rs->depth_always;
        }
        if (fog_ctx && st_changed && rs->no_fog != b_nofog) {   /* (1220) NFOG */
            if (g_fogpx_live) fogpx_enable(!rs->no_fog);
            else if (rs->no_fog) glDisable(GL_FOG); else glEnable(GL_FOG);
            b_nofog = rs->no_fog;
            if (rs->no_fog && getenv("HH_NFOG_TRACE")) {
                static unsigned long n_nf; n_nf++;
                if (n_nf == 1 || n_nf % 500 == 0) fprintf(stderr, "[nfog] Streifengruppe ohne Nebel gezeichnet: %lu (ctx %d)\n", n_nf, ctx);
            }
        }
        if (mark && st_changed && rs->no_modvol != b_nomv) {
            glStencilFunc(GL_ALWAYS, rs->no_modvol ? 0x00 : 0x80, 0x80);
            b_nomv = rs->no_modvol;
        }
        /* (708) the per-strip cull, unless HH_CULL overrides the context */
        if (st_changed && rs->cull != b_cull) {
            if (cull_override < 0) switch (rs->cull) {
            case 1: glEnable(GL_CULL_FACE); glFrontFace(ff); glCullFace(GL_BACK); break;
            case 2: glEnable(GL_CULL_FACE); glFrontFace(ff); glCullFace(GL_FRONT); break;
            case 3: glEnable(GL_CULL_FACE); glFrontFace(fb); glCullFace(GL_FRONT); break;
            default: if (rc->culling_mode == 0) glDisable(GL_CULL_FACE); break;
            }
            b_cull = rs->cull;
        }

        /* Blending is a per-SURFACE property on the DC (the ADDI bit lives in
         * the surface flag word, not the display list), so a single translucent
         * context legitimately mixes normal and additive strips. Only override
         * inside an alpha context -- an opaque list has blending off entirely,
         * which matches the ROM's One/Zero for the opaque branch. */
        if (is_alpha_ctx && st_changed)
            glBlendFunc(GL_SRC_ALPHA,
                        rs->blend_additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);

        if (!st_changed) {
            /* Zustand unveraendert -- GL bleibt, wie es ist. */
        } else if (rs->tex_enabled && rs->vram_addr) {
            CachedTexture *ct = texture_cache_lookup(rs->vram_addr);
            if (ct) {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, ct->tex_id);
                /* Filter is a per-SURFACE property on the DC, not a per-texture
                 * one, so it has to be applied here rather than at upload --
                 * the same PVR can legitimately be sampled both ways. */
                int want_bilinear = rs->filter_bilinear;
                if (g_filter_override == 1)      want_bilinear = 1;
                else if (g_filter_override == 2) want_bilinear = 0;
                if (want_bilinear) {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                    GL_LINEAR_MIPMAP_LINEAR);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                } else {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                                    GL_NEAREST_MIPMAP_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                }
            } else {
                glDisable(GL_TEXTURE_2D);
            }
        } else {
            glDisable(GL_TEXTURE_2D);
        }

        if (st_changed && rs->offset_rgb != b_off) {   /* (1155) */
            if (!p_sec_tried) { p_sec_tried = 1; p_glSecondaryColor3ub = (SecColor3ubFn)SDL_GL_GetProcAddress("glSecondaryColor3ub"); }
            if (rs->offset_rgb && p_glSecondaryColor3ub) {
                glEnable(GL_COLOR_SUM);
                p_glSecondaryColor3ub((GLubyte)(rs->offset_rgb >> 16), (GLubyte)(rs->offset_rgb >> 8), (GLubyte)rs->offset_rgb);
            } else glDisable(GL_COLOR_SUM);
            b_off = rs->offset_rgb;
        }
        b_vram = (int)rs->vram_addr; b_tex = rs->tex_enabled;
        b_filt = rs->filter_bilinear; b_blend = rs->blend_additive;

        /* Per-vertex smooth normals: accumulate face normals from every triangle
           in the strip into each of its three vertices, then normalise.
           Triangle-strip alternates winding on odd triangles — account for that
           so all face normals point the same way before averaging. */
#define SMOOTH_N_MAX 4096
        static float s_nx[SMOOTH_N_MAX], s_ny[SMOOTH_N_MAX], s_nz[SMOOTH_N_MAX];
        int nv = rs->vert_count;
        int use_smooth = use_lighting && (nv <= SMOOTH_N_MAX);

        if (use_smooth) {
            memset(s_nx, 0, nv * sizeof(float));
            memset(s_ny, 0, nv * sizeof(float));
            memset(s_nz, 0, nv * sizeof(float));

            for (int t = 0; t < nv - 2; t++) {
                /* Swap first two local indices on odd triangles to keep CCW winding */
                int l0 = (t & 1) ? t + 1 : t;
                int l1 = (t & 1) ? t     : t + 1;
                int l2 = t + 2;
                int vi0 = rs->start_vert + l0;
                int vi1 = rs->start_vert + l1;
                int vi2 = rs->start_vert + l2;

                float ax = SV[vi1].x - SV[vi0].x;
                float ay = SV[vi1].y - SV[vi0].y;
                float az = SV[vi1].z - SV[vi0].z;
                float bx = SV[vi2].x - SV[vi0].x;
                float by = SV[vi2].y - SV[vi0].y;
                float bz = SV[vi2].z - SV[vi0].z;
                float fnx = ay * bz - az * by;
                float fny = az * bx - ax * bz;
                float fnz = ax * by - ay * bx;
                float flen = sqrtf(fnx*fnx + fny*fny + fnz*fnz);
                if (flen < 1e-8f) continue;
                fnx /= flen; fny /= flen; fnz /= flen;

                s_nx[l0] += fnx; s_ny[l0] += fny; s_nz[l0] += fnz;
                s_nx[l1] += fnx; s_ny[l1] += fny; s_nz[l1] += fnz;
                s_nx[l2] += fnx; s_ny[l2] += fny; s_nz[l2] += fnz;
            }

            for (int v = 0; v < nv; v++) {
                float vlen = sqrtf(s_nx[v]*s_nx[v] + s_ny[v]*s_ny[v] + s_nz[v]*s_nz[v]);
                if (vlen > 1e-8f) { s_nx[v] /= vlen; s_ny[v] /= vlen; s_nz[v] /= vlen; }
                else               { s_nx[v] = 0.0f;  s_ny[v] = 1.0f;  s_nz[v] = 0.0f; }
            }
        }

        if (use_smooth) batch_add_strip(&SV[rs->start_vert], nv, s_nx, s_ny, s_nz);
        else            batch_add_strip(&SV[rs->start_vert], nv, NULL, NULL, NULL);
        g_stat_tri_count += nv - 2;

        /* Wie viele Streifen teilen ihren Zustand mit dem Vorgaenger?
         * Ohne diese Zahl waere "buendeln" eine Wette: sie sagt, wie viele
         * der 25 813 Zeichenaufrufe ueberhaupt zusammenlegbar sind. */
        if (km_phase_win() > 0.0) {
            static int prev_vram = -1, prev_tex = -1, prev_filt = -1, prev_blend = -1;
            static int prev_ctx_id = -1;
            int same = (prev_ctx_id == ctx) &&
                       ((int)rs->vram_addr == prev_vram) &&
                       (rs->tex_enabled == prev_tex) &&
                       (rs->filter_bilinear == prev_filt) &&
                       (rs->blend_additive == prev_blend);
            if (same) g_stat_same_state++;
            g_stat_strip_verts += nv;
            prev_ctx_id = ctx; prev_vram = (int)rs->vram_addr;
            prev_tex = rs->tex_enabled; prev_filt = rs->filter_bilinear;
            prev_blend = rs->blend_additive;
        }
    }
    if (fog_ctx && b_nofog == 1 && !g_fogpx_live) { batch_flush(); glEnable(GL_FOG); }   /* (1220) leave fog as the context set it */
    if (b_dalw) { batch_flush(); glDepthFunc(kmyDepthFn(GL_LEQUAL)); }   /* (1318) */

    batch_flush();
    if (g_fogpx_live) { fogpx_enable(0); g_fogpx_live = 0; }          /* (1958) nothing after this context sees it */
    g_tsh_cur = 0;                     /* (1455) */
    glDisable(GL_COLOR_SUM);           /* (1155) never leak the offset */
    if (mark) {
        glDisable(GL_STENCIL_TEST);
        glStencilMask(0xff);
    }
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    /* (713) the per-strip cull of (708) left GL_CULL_FACE on after the
     * last strip; the immediate-mode text (kmyDrawText, ui_text.c's
     * subtitles and level titles, the status line) assumes it off and was
     * wound the culled way -- every text vanished since (708). */
    glDisable(GL_CULL_FACE);
    if (use_lighting) {
        glDisable(GL_LIGHTING);
        glDisable(GL_COLOR_MATERIAL);
        glDisable(GL_NORMALIZE);
    }
    if (is_alpha_ctx) glDepthMask(GL_TRUE);

    rc->vert_count = 0;
    rc->strip_count = 0;
    rc->strip_ready = 0;
    rc->current_vram = 0;
    rc->current_filter = 0;
    rc->current_blend_additive = 0;
}

/* Render order matches PowerVR pipeline: opaque → punch-through → translucent.
   Punch-through (alpha test + depth write) must finish before translucent (alpha blend,
   no depth write) so it correctly occludes back-facing blended polygons. */
static const int g_render_order[CTX_COUNT] = {
    CTX_LIST,
    CTX_OPAQUE0, CTX_OPAQUE1, CTX_OPAQUE2,
    CTX_PUNCHTHROUGH,
    CTX_TRANS0, CTX_TRANS1, CTX_TRANS2,
    CTX_SHADOW
};

/* Messsonde (`HH_VTX=1`): zaehlt je Kontext, wie viele Vertices ankommen, wie
 * viele verworfen werden und in welchem Wertebereich sie liegen. Sie
 * beantwortet die Frage aus todo (357) -- kommen aus der Levelszene ueberhaupt
 * Vertices an, und wenn ja, mit sinnvollen Koordinaten? Ausgabe einmal je Bild
 * in `render_contexts()`. */
static long  g_vtx_seen[CTX_COUNT], g_vtx_dropped[CTX_COUNT];
static long  g_strip_want[CTX_COUNT], g_strip_lost[CTX_COUNT];
static float g_vtx_lo[CTX_COUNT][3], g_vtx_hi[CTX_COUNT][3];
static int   g_vtx_any[CTX_COUNT];

static int hh_vtx_probe(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_VTX"); on = (e && e[0] == '1'); }
    return on;
}


/* ── (869) Schattenvolumen: die opake Modifier-Volume-Liste ────────────
 *
 * Auf der DC wirft `FUN_8c0c4ce0` je Objekt mit Schattensatz (`obj+0x1b8`)
 * Volumen in die Liste 1 (Opaque Modifier Volume), unter Kopf-Instruktion 0
 * fuer alle Dreiecke und "inside last polygon" fuer das Schlussdreieck
 * (`shadow_volume.h`). Der PVR2 wertet ein Volumen per PARITAET aus: ein
 * Pixel liegt drin, wenn ungerade viele Volumenflaechen VOR ihm liegen; die
 * Volumen werden danach vereinigt. Im Cheap-Shadow-Modus
 * (`_kmSetCheapShadowMode`) wird jedes getroffene Pixel eines Polygons mit
 * Modifier-Bit mit der Intensitaet skaliert.
 *
 * Hier mit dem Stencilpuffer, Wort fuer Wort dieselbe Regel:
 *   Bit 0x80  -- Empfaenger (gesetzt von den opaken Kontexten, s. oben)
 *   Bit 0x01  -- Paritaet des LAUFENDEN Volumens (GL_INVERT je Flaeche,
 *                die den Tiefentest besteht -- also VOR dem Pixel liegt)
 *   Bit 0x02  -- im Schatten irgendeines Volumens (die Vereinigung)
 * Nach jedem Volumen wird Bit 0x01 in Bit 0x02 umgelegt. Ohne diesen
 * Schritt hoebe sich die Ueberlappung zweier Schatten auf (XOR statt ODER).
 * Am Ende wird jedes Pixel mit 0x82 abgedunkelt.
 *
 * Die Paritaet ist unabhaengig von der Wickelrichtung -- wie auf der
 * Hardware, die keine kennt. Z-pass, also wie der PVR2: liegt die Kamera im
 * Volumen, kippt die Zaehlung. Dagegen klemmt `shadow_volume_step()` die
 * Spitze auf z = 70 (die ROM-Regel). */
#define KMY_SV_MAX_TRIS 16384
/* (889) War 64 -- eine Port-Grenze, keine der DC (der TA zaehlt keine
 * Volumen). S14_FA fuellte sie mit Jack, Motorrad und Kulissen; die spaeter
 * ausgegebenen Verkehrsquader (API[152]) fielen still weg. */
#define KMY_SV_MAX_VOLS 1024
static float g_sv_tri[KMY_SV_MAX_TRIS][9];
static int   g_sv_ntri;
static int   g_sv_vol_start[KMY_SV_MAX_VOLS + 1];
static int   g_sv_nvol;
static int   g_sv_open;
static int   g_sv_lost;
static int   g_sv_drawn;
static int   g_cheap_intensity = 0x99;   /* FUN_8c03f256: _kmSetCheapShadowMode(0x99) */
static int   g_cheap_on = 1;

static int kmy_receiver_ctx(int ctx)
{
    return ctx == CTX_OPAQUE0 || ctx == CTX_OPAQUE1 || ctx == CTX_OPAQUE2 ||
           ctx == CTX_PUNCHTHROUGH;
}

void kmySetStripNoShadow(int on) { g_no_modvol = on ? 1 : 0; }
void kmySetStripNoFog(int on) { g_no_fog = on ? 1 : 0; }   /* (1220) */
void kmySetStripNoOffset(int on) { g_no_offset = on ? 1 : 0; }   /* (1447) */
void kmySetStripDepthAlways(int on)                  /* (1318) */
{
    g_depth_always = on ? 1 : 0;
    if (on && g_active_ctx != CTX_LIST) g_active_ctx = CTX_TRANS2;
}

void kmySetShadowIntensity(int value, int enabled)
{
    g_cheap_intensity = value < 0 ? 0 : value > 255 ? 255 : value;
    g_cheap_on = enabled ? 1 : 0;
}

void kmyShadowVolumeBegin(void)
{
    if (g_sv_open) kmyShadowVolumeEnd();
    if (g_sv_nvol >= KMY_SV_MAX_VOLS) { g_sv_lost++; return; }
    g_sv_vol_start[g_sv_nvol] = g_sv_ntri;
    g_sv_open = 1;
}

void kmyShadowVolumeTri(const float a[3], const float b[3], const float c[3])
{
    if (!g_sv_open) return;
    if (g_sv_ntri >= KMY_SV_MAX_TRIS) { g_sv_lost++; return; }
    float *t = g_sv_tri[g_sv_ntri++];
    t[0] = a[0]; t[1] = a[1]; t[2] = a[2];
    t[3] = b[0]; t[4] = b[1]; t[5] = b[2];
    t[6] = c[0]; t[7] = c[1]; t[8] = c[2];
}

void kmyShadowVolumeEnd(void)
{
    if (!g_sv_open) return;
    g_sv_open = 0;
    if (g_sv_ntri > g_sv_vol_start[g_sv_nvol]) {
        g_sv_nvol++;
        g_sv_vol_start[g_sv_nvol] = g_sv_ntri;
    }
}

int kmyShadowVolumesDrawn(void) { return g_sv_drawn; }
int kmyShadowVolumesAvailable(void) { return g_have_stencil; }

static void sv_fullscreen_quad(void)
{
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glBegin(GL_QUADS);
    glVertex3f(-1.0f, -1.0f, 0.0f); glVertex3f( 1.0f, -1.0f, 0.0f);
    glVertex3f( 1.0f,  1.0f, 0.0f); glVertex3f(-1.0f,  1.0f, 0.0f);
    glEnd();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
}

/* Volumenparitaet in Bit 0x02 gegen die aktuelle Tiefe (aus (869)). */
static void sv_parity(void)
{
    for (int v = 0; v < g_sv_nvol; v++) {
        int first = g_sv_vol_start[v], n = g_sv_vol_start[v + 1] - first;
        /* Paritaet: jede Flaeche VOR dem Pixel kippt Bit 0x01. */
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(kmyDepthFn(GL_LESS));
        glStencilMask(0x01);
        glStencilFunc(GL_ALWAYS, 0, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
        glDrawArrays(GL_TRIANGLES, first * 3, n * 3);
        /* Umlegen: wo 0x01 steht, 0x02 setzen und 0x01 loeschen.
         * Test besteht bei (0x02 & 0x01) != (s & 0x01), also bei s&1 == 1;
         * REPLACE schreibt 0x02 unter Maske 0x03. */
        glDisable(GL_DEPTH_TEST);
        glStencilMask(0x03);
        glStencilFunc(GL_NOTEQUAL, 0x02, 0x01);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        sv_fullscreen_quad();
        g_sv_drawn++;
    }
}

/* (1455) Stencilbit 0x02 neu bilden, diesmal gegen die Tiefe der naechsten
 * durchscheinenden EMPFAENGERschicht: Tiefe sichern (FBO-Blit), die
 * Empfaenger aus TRANS0/TRANS1 nur in die Tiefe schreiben (Alpha > 0),
 * Paritaet, Tiefe zurueck.  Wo keine durchscheinende Flaeche liegt, ist die
 * Tiefe die opake und das Ergebnis dasselbe wie im opaken Durchgang.
 * Naeherung: hinter der naechsten Empfaengerschicht gilt deren Ergebnis.
 * HH_TRANS_SHADOW=0 = alt (durchscheinend nie im Schatten). */
typedef void (*GenFn)(GLsizei, GLuint *);
typedef void (*BindFn)(GLenum, GLuint);
typedef void (*RbStoreFn)(GLenum, GLenum, GLsizei, GLsizei);
typedef void (*FbRbFn)(GLenum, GLenum, GLenum, GLuint);
typedef void (*BlitFn)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef GLenum (*FbStatFn)(GLenum);
static void trans_shadow_prepare(float f)
{
    static int arm = -1;
    static GenFn genfb, genrb; static BindFn bindfb, bindrb; static RbStoreFn rbstore;
    static FbRbFn fbrb; static BlitFn blit; static FbStatFn fbstat;
    static GLuint fbo, rb; static int fw, fh;
    if (arm < 0) {
        const char *e = getenv("HH_TRANS_SHADOW");
        arm = !(e && e[0] == '0');
        genfb  = (GenFn)SDL_GL_GetProcAddress("glGenFramebuffers");
        genrb  = (GenFn)SDL_GL_GetProcAddress("glGenRenderbuffers");
        bindfb = (BindFn)SDL_GL_GetProcAddress("glBindFramebuffer");
        bindrb = (BindFn)SDL_GL_GetProcAddress("glBindRenderbuffer");
        rbstore= (RbStoreFn)SDL_GL_GetProcAddress("glRenderbufferStorage");
        fbrb   = (FbRbFn)SDL_GL_GetProcAddress("glFramebufferRenderbuffer");
        blit   = (BlitFn)SDL_GL_GetProcAddress("glBlitFramebuffer");
        fbstat = (FbStatFn)SDL_GL_GetProcAddress("glCheckFramebufferStatus");
        p_glActiveTexture = (ActTexFn)SDL_GL_GetProcAddress("glActiveTexture");
        if (arm && !(genfb && genrb && bindfb && bindrb && rbstore && fbrb && blit && fbstat && p_glActiveTexture)) {
            fprintf(stderr, "[kamui2] (1455) Schatten auf Durchscheinendem: GL-Einstiege fehlen, aus\n");
            arm = 0;
        }
    }
    if (!arm) return;
    int any = 0;
    for (int c = CTX_TRANS0; c <= CTX_TRANS1 && !any; c++)
        for (int s = 0; s < g_ctx[c].strip_count; s++)
            if (!g_ctx[c].strips[s].no_modvol && g_ctx[c].strips[s].vert_count >= 3) { any = 1; break; }
    if (!any) return;

    int w = 0, h = 0;
    SDL_GL_GetDrawableSize(window, &w, &h);
    if (w <= 0 || h <= 0) return;
    if (!fbo || w != fw || h != fh) {
        if (!fbo) { genfb(1, &fbo); genrb(1, &rb); }
        bindrb(GL_RENDERBUFFER, rb);
        rbstore(GL_RENDERBUFFER, g_fbo_on ? GL_DEPTH32F_STENCIL8 : GL_DEPTH24_STENCIL8, w, h);   /* (1632) Blit braucht gleiches Format */
        bindrb(GL_RENDERBUFFER, 0);
        bindfb(GL_FRAMEBUFFER, fbo);
        fbrb(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
        GLenum st = fbstat(GL_FRAMEBUFFER);
        bindfb(GL_FRAMEBUFFER, RZ_FB);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            fprintf(stderr, "[kamui2] (1455) Tiefen-FBO unvollstaendig (0x%x), aus\n", st);
            arm = 0; return;
        }
        fw = w; fh = h;
    }
    while (glGetError() != GL_NO_ERROR) {}
    bindfb(GL_READ_FRAMEBUFFER, RZ_FB); bindfb(GL_DRAW_FRAMEBUFFER, fbo);
    blit(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    bindfb(GL_FRAMEBUFFER, RZ_FB);
    {   GLenum er = glGetError();
        if (er != GL_NO_ERROR) {
            fprintf(stderr, "[kamui2] (1455) Tiefe sichern: GL-Fehler 0x%x, aus\n", er);
            arm = 0; return;
        }
    }

    /* Empfaenger nur in die Tiefe */
    context_apply_projection(g_ctx[CTX_TRANS0].proj);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(kmyDepthFn(GL_LEQUAL));
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_FOG);
    glDisable(GL_LIGHTING);
    glEnable(GL_ALPHA_TEST);
    glAlphaFunc(GL_GREATER, 0.0f);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    g_batch_has_nrm = 0; g_fog_tab_live = 0; g_batch_n = 0;
    int bv = -2, bt = -2, n_rcv = 0;
    for (int c = CTX_TRANS0; c <= CTX_TRANS1; c++) {
        const RenderContext *rc = &g_ctx[c];
        for (int s = 0; s < rc->strip_count; s++) {
            const RecordedStrip *rs = &rc->strips[s];
            if (rs->no_modvol || rs->vert_count < 3) continue;
            if ((int)rs->vram_addr != bv || rs->tex_enabled != bt) {
                batch_flush();
                CachedTexture *ct = (rs->tex_enabled && rs->vram_addr) ? texture_cache_lookup(rs->vram_addr) : NULL;
                if (ct) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, ct->tex_id); }
                else glDisable(GL_TEXTURE_2D);
                bv = (int)rs->vram_addr; bt = rs->tex_enabled;
            }
            batch_add_strip(&rc->verts[rs->start_vert], rs->vert_count, NULL, NULL, NULL);
            n_rcv++;
        }
    }
    batch_flush();
    glDisable(GL_ALPHA_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);

    /* Paritaet neu: nur die Bits 0x03 loeschen, 0x80 bleibt */
    context_apply_projection(g_ctx[CTX_OPAQUE0].proj);
    glVertexPointer(3, GL_FLOAT, 0, &g_sv_tri[0][0]);
    glDepthMask(GL_FALSE);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0x03);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);
    sv_parity();
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xff);

    /* Tiefe zurueck */
    glDepthMask(GL_TRUE);
    bindfb(GL_READ_FRAMEBUFFER, fbo); bindfb(GL_DRAW_FRAMEBUFFER, RZ_FB);
    blit(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    bindfb(GL_FRAMEBUFFER, RZ_FB);

    if (!g_tsh_gray_tex) glGenTextures(1, &g_tsh_gray_tex);
    {   GLubyte k = (GLubyte)(f * 255.0f + 0.5f), px[4] = { k, k, k, 255 };
        glBindTexture(GL_TEXTURE_2D, g_tsh_gray_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(kmyDepthFn(GL_LEQUAL));
    g_tsh_live = 1;
    if (getenv("HH_TRANS_SHADOW_TRACE") && frame_count % 60 == 0)
        fprintf(stderr, "[tshadow] Bild %lu: %d durchscheinende Empfaengerstreifen, Intensitaet %.2f\n",
                (unsigned long)frame_count, n_rcv, f);
}

static void shadow_volume_pass(void)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_SHADOW_OFF"); off = (e && e[0] == '1'); }

    g_tsh_live = 0;                    /* (1455) */
    if (g_sv_open) kmyShadowVolumeEnd();
    g_sv_drawn = 0;
    if (g_sv_lost) {
        static int told = 0;
        if (!told) { told = 1;
            fprintf(stderr, "[kamui2] Schattenvolumen: Puffer voll, %d verworfen\n", g_sv_lost); }
    }
    {   /* HH_SHADOW_TRACE=1: Volumen und Dreiecke je 60 Bilder. */
        static int tr = -1;
        if (tr < 0) { const char *e = getenv("HH_SHADOW_TRACE"); tr = (e && e[0] == '1'); }
        if (tr && frame_count % 60 == 0)
            fprintf(stderr, "[kamui2] Bild %lu: %d Schattenvolumen, %d Dreiecke%s\n",
                    (unsigned long)frame_count, g_sv_nvol, g_sv_ntri,
                    off ? " (HH_SHADOW_OFF)" : "");
    }
    if (!g_have_stencil || off || g_sv_nvol == 0) {
        g_sv_ntri = g_sv_nvol = g_sv_lost = 0;
        return;
    }

    context_apply_projection(g_ctx[CTX_OPAQUE0].proj);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_ALPHA_TEST);
    glEnableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, &g_sv_tri[0][0]);

    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glEnable(GL_STENCIL_TEST);

    sv_parity();

    /* HH_SV_SHOW=1: die Volumen rot; =2: Empfaenger (0x80) gruen;
     * =3: im Schatten (0x02) gruen; =4: beides (das, was abgedunkelt wird). */
    if (getenv("HH_SV_SHOW") && atoi(getenv("HH_SV_SHOW")) > 0) {
        int mode = atoi(getenv("HH_SV_SHOW"));
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glStencilMask(0x00);
        if (mode == 1) { glDisable(GL_STENCIL_TEST); glEnable(GL_DEPTH_TEST);
            glColor4f(1,0,0,1); glDrawArrays(GL_TRIANGLES, 0, g_sv_ntri * 3); glEnable(GL_STENCIL_TEST); }
        else { int ref = mode == 2 ? 0x80 : mode == 3 ? 0x02 : 0x82;
            glStencilFunc(GL_EQUAL, ref, ref); glColor4f(0,1,0,1); sv_fullscreen_quad(); }
        glColor4f(1,1,1,1);
    }
    /* Abdunkeln: nur Empfaenger (0x80) im Schatten (0x02). */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (g_cheap_on) {
        float f = (float)g_cheap_intensity / 255.0f;
        glStencilMask(0x00);
        glStencilFunc(GL_EQUAL, 0x82, 0x82);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        glColor4f(f, f, f, 1.0f);
        sv_fullscreen_quad();
        glDisable(GL_BLEND);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    }

    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xff);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(kmyDepthFn(GL_LEQUAL));
    if (g_cheap_on) trans_shadow_prepare((float)g_cheap_intensity / 255.0f);   /* (1455) */
    glDisableClientState(GL_VERTEX_ARRAY);
    g_sv_ntri = g_sv_nvol = g_sv_lost = 0;
}

void kmySetNightVision(int on) { g_km_night = on ? 1 : 0; }
int  kmyNightVision(void) { return g_km_night; }

static void render_contexts(void)
{
    if (hh_vtx_probe()) {
        static long shown = 0;
        {   static int mem_once = 0;
            if (!mem_once) {
                mem_once = 1;
                fprintf(stderr, "[vtx] RenderContext = %zu KiB je Kontext, "
                                "%zu Kontexte, zusammen %zu MiB\n",
                        sizeof(RenderContext) / 1024, (size_t)CTX_COUNT,
                        (sizeof(RenderContext) * CTX_COUNT) / (1024 * 1024));
            }
        }
        {   /* Die Modelview beim Flush. `context_apply_projection` setzt nur
             * die PROJEKTION; die Modelview ist laut Kommentar dort "caller's
             * responsibility -- set before kmRender()". Overlay-Haken laufen
             * aber NACH render_contexts() und ihr GL-Zustand ueberlebt ins
             * naechste Bild. Steht hier die Einheitsmatrix statt cam->view,
             * ist das die Ursache aus todo (357). */
            static int once = 0;
            const char *e2 = getenv("HH_VTX_AT");
            long at2 = e2 ? strtol(e2, NULL, 0) : 240;
            if ((long)frame_count == at2 && !once) {
                once = 1;
                float mv[16];
                glGetFloatv(GL_MODELVIEW_MATRIX, mv);
                int ident = 1;
                for (int r = 0; r < 4; r++)
                    for (int c = 0; c < 4; c++)
                        if (mv[c*4+r] != (r == c ? 1.0f : 0.0f)) ident = 0;
                fprintf(stderr, "[vtx] Modelview beim Flush: %s\n",
                        ident ? "EINHEITSMATRIX" : "belegt");
                for (int r = 0; r < 4; r++)
                    fprintf(stderr, "[vtx]   %8.2f %8.2f %8.2f %8.2f\n",
                            mv[0*4+r], mv[1*4+r], mv[2*4+r], mv[3*4+r]);
            }
        }
        const char *e = getenv("HH_VTX_AT");
        long at = e ? strtol(e, NULL, 0) : 240;
        if ((long)frame_count == at && !shown) {
            shown = 1;
            for (int c = 0; c < CTX_COUNT; c++) {
                if (!g_vtx_seen[c]) continue;
                /* `context_flush` kehrt bei `strip_count == 0` SOFORT zurueck
                 * und verwirft dabei die Vertices -- deshalb steht die Zahl
                 * hier neben der Vertexzahl. */
                fprintf(stderr, "[vtx] Kontext %d: %ld angekommen, %ld verworfen, "
                                "im Puffer %d, Streifen %d", c, g_vtx_seen[c],
                        g_vtx_dropped[c], g_ctx[c].vert_count,
                        g_ctx[c].strip_count);
                if (g_strip_lost[c])
                    fprintf(stderr, "  ** %ld von %ld Streifen VERWORFEN "
                            "(MAX_RECORDED_STRIPS=%d) **",
                            g_strip_lost[c], g_strip_want[c], MAX_RECORDED_STRIPS);
                if (g_vtx_any[c])
                    fprintf(stderr, "  x[%.0f..%.0f] y[%.0f..%.0f] z[%.0f..%.0f]",
                            g_vtx_lo[c][0], g_vtx_hi[c][0], g_vtx_lo[c][1],
                            g_vtx_hi[c][1], g_vtx_lo[c][2], g_vtx_hi[c][2]);
                fprintf(stderr, "\n");
            }
        }
        for (int c = 0; c < CTX_COUNT; c++) {
            g_vtx_seen[c] = g_vtx_dropped[c] = 0;
            g_strip_want[c] = g_strip_lost[c] = 0;
            g_vtx_any[c] = 0;
        }
    }
    int rb_cleared = 0;
    for (int i = 0; i < CTX_COUNT; i++) {
        int green = g_km_night && g_render_order[i] != CTX_LIST;   /* (1137) */
        if (green && !rb_cleared) {
            /* the mask keeps whatever red/blue lies underneath -- the clear
             * colour (a red 154 in S37_39_MALL_SHOP) and the 2D list: zero
             * them once, so only green remains, as on the DC */
            GLfloat cc[4]; glGetFloatv(GL_COLOR_CLEAR_VALUE, cc);
            glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glClearColor(cc[0], cc[1], cc[2], cc[3]);
            rb_cleared = 1;
        }
        if (green) glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
        {   /* HH_SKIP_CTX=<n>: drop context n's strips this frame (a probe:
             * which list draws a surface) */
            static int skip = -2;
            if (skip == -2) { const char *e = getenv("HH_SKIP_CTX"); skip = e ? atoi(e) : -1; }
            if (skip == g_render_order[i]) { g_ctx[skip].vert_count = 0; g_ctx[skip].strip_count = 0; }
        }
        context_flush(g_render_order[i]);
        if (green) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        /* (869) Opak und Durchstanz sind fertig, Durchscheinendes kommt
         * noch: hier liegt auf dem PVR2 die Auswertung der opaken
         * Modifier-Volume-Liste. */
        if (g_render_order[i] == CTX_PUNCHTHROUGH) {
            shadow_volume_pass();
            /* (1449) the sky: behind everything opaque, but UNDER the
             * translucent lists -- they write no depth, so a sky drawn after
             * them (the post hook) painted over every translucent surface
             * that had nothing opaque behind it (Stern Mansion's floor over
             * the openings of its mirror room) */
            if (g_pre_trans_hook) g_pre_trans_hook();
        }
    }
}

void kmySetRenderContext(int ctx)
{
    /* (1318) an "always on top" object goes into the last 3D list, TRANS2
     * (unused otherwise), so nothing translucent recorded later in TRANS0
     * draws over it -- the PVR sorts its translucent list, the port does not */
    static int no_reroute = -1;   /* (1479) probe: HH_DALW_NO_TRANS2=1 */
    if (no_reroute < 0) { const char *e = getenv("HH_DALW_NO_TRANS2"); no_reroute = (e && e[0] == '1'); }
    if (!no_reroute && g_depth_always && ctx != CTX_LIST && ctx >= 0 && ctx < CTX_COUNT) ctx = CTX_TRANS2;
    if (ctx >= 0 && ctx < CTX_COUNT)
        g_active_ctx = ctx;
}

int kmyGetRenderContext(void)
{
    return g_active_ctx;
}

/* (661) The world is LEFT-HANDED and this port's camera is GL's
 * right-handed look-at, so every 3D frame came out as the mirror image
 * of the Dreamcast's: signs painted on walls read backwards from their
 * front ("NO PARKING", "Car WASH" in S22_GS, todo.md (657)), and the
 * radar -- whose heading-up rotation is the left-handed one -- put an
 * enemy on the right that the 3D view showed on the left.  Negating the
 * projection's X row mirrors the image back; the 2D list context keeps
 * its own ortho and is untouched.  HH_NO_MIRROR=1 restores the old view
 * for comparison. */
static int g_mirror_x = -1;
int kmyWorldMirrored(void)
{
    if (g_mirror_x < 0) g_mirror_x = getenv("HH_NO_MIRROR") ? 0 : 1;
    return g_mirror_x;
}

void kmySetContextProjection(int ctx, const float *matrix)
{
    if (ctx >= 0 && ctx < CTX_COUNT) {
        memcpy(g_ctx[ctx].proj, matrix, sizeof(float) * 16);
        if (kmyWorldMirrored()) {
            float *m = g_ctx[ctx].proj;
            m[0] = -m[0]; m[4] = -m[4]; m[8] = -m[8]; m[12] = -m[12];
        }
    }
}

int kmStartStrip(int *buf, uint32_t *desc)
{
    (void)buf;
    RenderContext *rc = &g_ctx[g_active_ctx];
    rc->tex_enabled = desc ? ((desc[0] >> 3) & 1) : 1;
    rc->strip_ready = 0;
    return 0;
}

int kmSetVertex(int *buf, int data)
{
    (void)buf;
    RenderContext *rc = &g_ctx[g_active_ctx];
    if (!data || rc->vert_count >= MAX_BATCH_VERTS) return -1;
    uint32_t *v = (uint32_t *)(uintptr_t)(unsigned int)data;
    float x = *(float *)&v[1];
    float y = *(float *)&v[2];
    float z = *(float *)&v[3];
    float u = *(float *)&v[4];
    float vt = *(float *)&v[5];
    uint32_t col = v[6];
    rc->verts[rc->vert_count].x = x;
    rc->verts[rc->vert_count].y = y;
    rc->verts[rc->vert_count].z = z;
    rc->verts[rc->vert_count].u = u;
    rc->verts[rc->vert_count].v = vt;
    rc->verts[rc->vert_count].r = (col >> 16) & 0xFF;
    rc->verts[rc->vert_count].g = (col >> 8) & 0xFF;
    rc->verts[rc->vert_count].b = col & 0xFF;
    rc->verts[rc->vert_count].a = (col >> 24) & 0xFF;
    rc->vert_count++;
    return 0;
}

void kmContinuePass(int *pass)
{
    (void)pass;
    RenderContext *rc = &g_ctx[g_active_ctx];
    rc->strip_ready = 1;
    if (hh_vtx_probe()) {
        g_strip_want[g_active_ctx]++;
        if (rc->strip_count >= MAX_RECORDED_STRIPS) g_strip_lost[g_active_ctx]++;
    }
    if (rc->strip_count >= MAX_RECORDED_STRIPS) return;

    int start = (rc->strip_count == 0)
        ? 0
        : rc->strips[rc->strip_count - 1].start_vert + rc->strips[rc->strip_count - 1].vert_count;
    int count = rc->vert_count - start;

    if (count > 0) {
        rc->strips[rc->strip_count].start_vert  = start;
        rc->strips[rc->strip_count].vert_count  = count;
        rc->strips[rc->strip_count].vram_addr   = rc->current_vram;
        rc->strips[rc->strip_count].tex_enabled = rc->tex_enabled;
        rc->strips[rc->strip_count].filter_bilinear = rc->current_filter;
        rc->strips[rc->strip_count].blend_additive  = rc->current_blend_additive;
        rc->strips[rc->strip_count].cull            = rc->current_cull;
        rc->strips[rc->strip_count].offset_rgb      = g_no_offset ? 0u : g_offset_rgb;   /* (1447) */
        rc->strips[rc->strip_count].no_modvol       = g_no_modvol;
        rc->strips[rc->strip_count].no_fog          = g_no_fog;
        rc->strips[rc->strip_count].depth_always    = g_depth_always;
        rc->strip_count++;
    }
}

/* (1155) The intensity-mode polygon header of a lit object (PCW 0x42E from
 * the template 0x8c247358, FUN_8c090b7e) has the OFFSET bit set, and the
 * gather FUN_8c0c7216 writes the weighted mean of the lights' colour B into
 * the header's face offset colour (+0x30); every vertex carries offset
 * intensity 1.0 (FUN_8c010744's last word).  So the DC adds that colour
 * after texturing, once per object.  Set by lighting.c per object. */
void kmySetOffsetColor(uint8_t r, uint8_t g, uint8_t b)
{
    g_offset_rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

void kmySubmitVertex(float x, float y, float z, float u, float v,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    RenderContext *rc = &g_ctx[g_active_ctx];
    if (hh_vtx_probe()) {
        int c = g_active_ctx;
        g_vtx_seen[c]++;
        if (rc->vert_count >= MAX_BATCH_VERTS) g_vtx_dropped[c]++;
        else {
            const float v3[3] = { x, y, z };
            if (!g_vtx_any[c]) {
                for (int k = 0; k < 3; k++) g_vtx_lo[c][k] = g_vtx_hi[c][k] = v3[k];
                g_vtx_any[c] = 1;
            } else for (int k = 0; k < 3; k++) {
                if (v3[k] < g_vtx_lo[c][k]) g_vtx_lo[c][k] = v3[k];
                if (v3[k] > g_vtx_hi[c][k]) g_vtx_hi[c][k] = v3[k];
            }
        }
    }
    if (rc->vert_count >= MAX_BATCH_VERTS) return;
    rc->verts[rc->vert_count].x = x;
    rc->verts[rc->vert_count].y = y;
    rc->verts[rc->vert_count].z = z;
    rc->verts[rc->vert_count].u = u;
    rc->verts[rc->vert_count].v = v;
    rc->verts[rc->vert_count].r = r;
    rc->verts[rc->vert_count].g = g;
    rc->verts[rc->vert_count].b = b;
    rc->verts[rc->vert_count].a = a;
    rc->vert_count++;
}

void kmySetPostRenderHook(void (*hook)(void))
{
    g_post_render_hook = hook;
}

void kmySetPreTranslucentHook(void (*hook)(void))   /* (1449) */
{
    g_pre_trans_hook = hook;
}

static int g_overlay_suppress = 0;

void kmySetOverlaySuppress(int on) { g_overlay_suppress = on ? 1 : 0; }
int  kmyOverlaySuppressed(void)    { return g_overlay_suppress; }

void kmySetOverlayHook(void (*hook)(void))
{
    g_overlay_hook = hook;
}

/* Zehn Module wollen hier hinein (map_hud, skillpoint_hud, hud_radar,
 * interaction_ui, indicator, player_hp, object_type, loat_marker,
 * use_prompt, pause_menu). Bei 8 fiel der Rest still heraus -- eine
 * Grenze, die nichts sagt, kostet genau so viel Suche wie ein Fehler. */
/* (848) 16 war wieder zu knapp: 22 Aufrufstellen, und der 17. Haken --
 * im Medaillon-Raetsel der Meldungsbox nach einem falschen Muster --
 * fiel weg, sobald er sich spaet anmeldete. */
#define KMY_MAX_EXTRA_OVERLAYS 32
static void (*g_extra_overlay_hooks[KMY_MAX_EXTRA_OVERLAYS])(void);
static int    g_extra_overlay_count = 0;

void kmyAddOverlayHook(void (*hook)(void))
{
    if (!hook) return;
    for (int i = 0; i < g_extra_overlay_count; i++)
        if (g_extra_overlay_hooks[i] == hook) return;
    if (g_extra_overlay_count >= KMY_MAX_EXTRA_OVERLAYS) {
        fprintf(stderr, "[kmy] Overlay-Haken %p verworfen: %d ist voll\n",
                (void *)hook, KMY_MAX_EXTRA_OVERLAYS);
        return;
    }
    g_extra_overlay_hooks[g_extra_overlay_count++] = hook;
}

void kmySetTopOverlayHook(void (*hook)(void))
{
    g_top_overlay_hook = hook;
}

int kmyGetFPS(void)            { return fps_current; }
int kmyGetDrawCallCount(void)  { return g_stat_draw_calls; }
int kmyGetTriCount(void)       { return g_stat_tri_count; }

/* ---- Built-in 5x7 bitmap font for debug/HUD text -----------------------
 * Uppercase letters, digits, and common punctuation only (this is a debug
 * tool, not a localized in-game font — that's a separate, much larger,
 * unstarted subsystem, see todo.md Phase 7). Each glyph is 7 rows of 5
 * bits (bit4 = leftmost column, bit0 = rightmost). */
typedef struct { unsigned char ch; unsigned char rows[7]; } DbgGlyph;

static const DbgGlyph g_dbg_font[] = {
    { ' ', { 0x00,0x00,0x00,0x00,0x00,0x00,0x00 } },
    { 'A', { 0x0E,0x11,0x11,0x1F,0x11,0x11,0x11 } },
    { 'B', { 0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E } },
    { 'C', { 0x0F,0x10,0x10,0x10,0x10,0x10,0x0F } },
    { 'D', { 0x1E,0x11,0x11,0x11,0x11,0x11,0x1E } },
    { 'E', { 0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F } },
    { 'F', { 0x1F,0x10,0x10,0x1E,0x10,0x10,0x10 } },
    { 'G', { 0x0F,0x10,0x10,0x17,0x11,0x11,0x0F } },
    { 'H', { 0x11,0x11,0x11,0x1F,0x11,0x11,0x11 } },
    { 'I', { 0x1F,0x04,0x04,0x04,0x04,0x04,0x1F } },
    { 'J', { 0x07,0x02,0x02,0x02,0x02,0x12,0x0C } },
    { 'K', { 0x11,0x12,0x14,0x18,0x14,0x12,0x11 } },
    { 'L', { 0x10,0x10,0x10,0x10,0x10,0x10,0x1F } },
    { 'M', { 0x11,0x1B,0x15,0x11,0x11,0x11,0x11 } },
    { 'N', { 0x11,0x19,0x15,0x13,0x11,0x11,0x11 } },
    { 'O', { 0x0E,0x11,0x11,0x11,0x11,0x11,0x0E } },
    { 'P', { 0x1E,0x11,0x11,0x1E,0x10,0x10,0x10 } },
    { 'Q', { 0x0E,0x11,0x11,0x11,0x15,0x12,0x0D } },
    { 'R', { 0x1E,0x11,0x11,0x1E,0x14,0x12,0x11 } },
    { 'S', { 0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E } },
    { 'T', { 0x1F,0x04,0x04,0x04,0x04,0x04,0x04 } },
    { 'U', { 0x11,0x11,0x11,0x11,0x11,0x11,0x0E } },
    { 'V', { 0x11,0x11,0x11,0x11,0x11,0x0A,0x04 } },
    { 'W', { 0x11,0x11,0x11,0x15,0x15,0x15,0x0A } },
    { 'X', { 0x11,0x11,0x0A,0x04,0x0A,0x11,0x11 } },
    { 'Y', { 0x11,0x11,0x0A,0x04,0x04,0x04,0x04 } },
    { 'Z', { 0x1F,0x01,0x02,0x04,0x08,0x10,0x1F } },
    { '0', { 0x0E,0x11,0x13,0x15,0x19,0x11,0x0E } },
    { '1', { 0x04,0x0C,0x04,0x04,0x04,0x04,0x1F } },
    { '2', { 0x0E,0x11,0x01,0x02,0x04,0x08,0x1F } },
    { '3', { 0x0E,0x11,0x01,0x06,0x01,0x11,0x0E } },
    { '4', { 0x02,0x06,0x0A,0x12,0x1F,0x02,0x02 } },
    { '5', { 0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E } },
    { '6', { 0x06,0x08,0x10,0x1E,0x11,0x11,0x0E } },
    { '7', { 0x1F,0x01,0x02,0x04,0x08,0x08,0x08 } },
    { '8', { 0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E } },
    { '9', { 0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C } },
    { ':', { 0x00,0x04,0x00,0x00,0x00,0x04,0x00 } },
    { '.', { 0x00,0x00,0x00,0x00,0x00,0x04,0x00 } },
    { ',', { 0x00,0x00,0x00,0x00,0x00,0x04,0x08 } },
    { '-', { 0x00,0x00,0x00,0x1F,0x00,0x00,0x00 } },
    { '_', { 0x00,0x00,0x00,0x00,0x00,0x00,0x1F } },
    { '(', { 0x02,0x04,0x08,0x08,0x08,0x04,0x02 } },
    { ')', { 0x08,0x04,0x02,0x02,0x02,0x04,0x08 } },
    { '/', { 0x01,0x02,0x02,0x04,0x08,0x08,0x10 } },
    { '%', { 0x11,0x01,0x02,0x04,0x08,0x10,0x11 } },
    { '+', { 0x00,0x04,0x04,0x1F,0x04,0x04,0x00 } },
    { '=', { 0x00,0x00,0x1F,0x00,0x1F,0x00,0x00 } },
    { '[', { 0x06,0x04,0x04,0x04,0x04,0x04,0x06 } },
    { ']', { 0x0C,0x04,0x04,0x04,0x04,0x04,0x0C } },
    { '<', { 0x02,0x04,0x08,0x10,0x08,0x04,0x02 } },
    { '>', { 0x08,0x04,0x02,0x01,0x02,0x04,0x08 } },
    { '*', { 0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00 } },
    { '!', { 0x04,0x04,0x04,0x04,0x04,0x00,0x04 } },
    { '?', { 0x0E,0x11,0x01,0x02,0x04,0x00,0x04 } },
    { '\'',{ 0x04,0x04,0x00,0x00,0x00,0x00,0x00 } },
};
#define DBG_FONT_COUNT (int)(sizeof(g_dbg_font) / sizeof(g_dbg_font[0]))

static const DbgGlyph *dbg_font_lookup(char c)
{
    char up = (char)toupper((unsigned char)c);
    for (int i = 0; i < DBG_FONT_COUNT; i++)
        if (g_dbg_font[i].ch == up) return &g_dbg_font[i];
    return NULL;
}

void kmyDrawText(float x, float y, float scale,
                  uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                  const char *fmt, ...)
{
    if (!initialized || !fmt) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, display_w, display_h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    glDisable(GL_BLEND);

    glColor4ub(r, g, b, a);
    glBegin(GL_QUADS);
    float cx = x;
    for (const char *p = buf; *p; p++) {
        const DbgGlyph *gl = dbg_font_lookup(*p);
        if (gl) {
            for (int row = 0; row < 7; row++) {
                unsigned char bits = gl->rows[row];
                for (int col = 0; col < 5; col++) {
                    if (!((bits >> (4 - col)) & 1)) continue;
                    float px = cx + (float)col * scale;
                    float py = y + (float)row * scale;
                    glVertex2f(px, py);
                    glVertex2f(px + scale, py);
                    glVertex2f(px + scale, py + scale);
                    glVertex2f(px, py + scale);
                }
            }
        }
        cx += 6.0f * scale; /* 5px glyph + 1px spacing */
    }
    glEnd();

    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

/* `HH_KMPHASE=<sekunden>` -- die Unterphasen von `kmRender()` melden.
 * `HH_PHASE` (src/scene_manager.c) hat gezeigt, dass zwei Drittel des
 * Bildes WEDER im Aktualisieren NOCH im Zeichnen der Szene liegen; hier
 * steht der Rest. Ohne die Variable kostet es einen Vergleich. */
static double km_phase_win(void)
{
    static double w = -1.0;
    if (w < 0.0) { const char *e = getenv("HH_KMPHASE"); w = e ? atof(e) : 0.0; }
    return w;
}

static double km_now_ms(void)
{
    return (double)SDL_GetPerformanceCounter() * 1000.0
         / (double)SDL_GetPerformanceFrequency();
}

int kmRender(int flip)
{
    if (!initialized) return -1;

    // Compute delta time
    uint64_t now = SDL_GetPerformanceCounter();
    if (g_last_perf == 0)
        g_last_perf = now;
    uint64_t freq = SDL_GetPerformanceFrequency();
    g_delta_time = (float)((double)(now - g_last_perf) / (double)freq);
    g_last_perf = now;
    if (g_delta_time > 0.1f)   g_delta_time = 0.1f;  // cap to avoid spiral
    if (g_delta_time < 0.0001f) g_delta_time = 0.0001f;

    /* `HH_FIXED_DT=<bilder je sekunde>` -- die Bildzeit NICHT von der Uhr
     * nehmen, sondern fest.
     *
     * Warum das noetig war (todo.md 556): ein Bildvergleich zur Pruefung
     * einer Renderaenderung war in diesem Projekt gar nicht moeglich. Zwei
     * Laeufe DESSELBEN Baus, beide mit `HH_SHOT="200:..."`, liefern
     * verschiedene Bilder -- die Animationen laufen nach `dt`, und `dt`
     * kommt von der Wanduhr, also von der Maschinenlast. Ein Vergleich
     * zweier Baus misst damit das Wetter, nicht den Code. Genau daran ist
     * die Pruefung des Vertexarray-Umbaus gescheitert, und ohne die
     * Kontrolle „derselbe Bau zweimal" waere das Fehlurteil stehen
     * geblieben.
     *
     * Mit fester Bildzeit haengt Bild N nur noch von N ab. Das RNG-getriebene
     * Leerlaufverhalten (todo (477)) bleibt davon unberuehrt, wird aber
     * ebenfalls in Bildern getaktet, nicht in Sekunden. */
    {
        static float fixed_dt = -1.0f;
        if (fixed_dt < 0.0f) {
            const char *e = getenv("HH_FIXED_DT");
            double fps = e ? atof(e) : 0.0;
            fixed_dt = (fps > 0.0) ? (float)(1.0 / fps) : 0.0f;
            if (fixed_dt > 0.0f)
                fprintf(stderr, "[km] feste Bildzeit: %.6f s (%.1f Bilder/s)\n",
                        (double)fixed_dt, fps);
        }
        if (fixed_dt > 0.0f) g_delta_time = fixed_dt;
    }

    double kmp_t0 = km_phase_win() > 0.0 ? km_now_ms() : 0.0;
    static double kmp_input, kmp_clear, kmp_ctx, kmp_hooks, kmp_swap, kmp_base;
    static int    kmp_frames;

    // Poll input once per frame
    input_poll();
    if (km_phase_win() > 0.0) { kmp_input += km_now_ms() - kmp_t0; kmp_t0 = km_now_ms(); }

    // Rebuild 2D ortho projection when window was resized
    if (g_window_resized) {
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0, display_w, display_h, 0, -1, 1);
        glGetFloatv(GL_PROJECTION_MATRIX, g_ctx[CTX_LIST].proj);
        glMatrixMode(GL_MODELVIEW);
        g_window_resized = 0;
    }

    if (g_fbo_on) rz_scene_bind();
    if (g_rz) glClearDepth(0.0);   /* (1632) Groesse folgt dem Fenster */
    glClearStencil(0);
    glStencilMask(0xff);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (km_phase_win() > 0.0) { kmp_clear += km_now_ms() - kmp_t0; kmp_t0 = km_now_ms(); }

    // Reset per-frame stats before drawing so the post-render hook sees
    // exactly this frame's counts.
    g_stat_draw_calls = 0;
    g_stat_tri_count = 0;
    g_stat_same_state = 0;
    g_stat_state_changes = 0;
    g_stat_strip_verts = 0;

    // Render all contexts in order (LIST → OPAQUE → TRANS → PUNCHTHROUGH → SHADOW)
    render_contexts();
    if (km_phase_win() > 0.0) { kmp_ctx += km_now_ms() - kmp_t0; kmp_t0 = km_now_ms(); }

    if (g_scene_overlay_hook) g_scene_overlay_hook();   /* (924) unter allen 2D-Schichten */
    // User-defined post-render hook (e.g. debug overlays)
    if (km_phase_win() <= 0.0) {
        if (g_post_render_hook) g_post_render_hook();
        if (g_overlay_hook)     g_overlay_hook();
        for (int i = 0; i < g_extra_overlay_count; i++) g_extra_overlay_hooks[i]();
        if (g_top_overlay_hook) g_top_overlay_hook();
    } else {
        /* Je Haken einzeln, damit "die Overlays kosten 32 ms" nicht als
         * Sammelposten stehen bleibt. */
        static double h_each[32];
        static int    h_frames;
        double t = km_now_ms();
        if (g_post_render_hook) { g_post_render_hook(); h_each[0] += km_now_ms()-t; t = km_now_ms(); }
        if (g_overlay_hook)     { g_overlay_hook();     h_each[1] += km_now_ms()-t; t = km_now_ms(); }
        for (int i = 0; i < g_extra_overlay_count && i < 28; i++) {
            g_extra_overlay_hooks[i]();
            h_each[2+i] += km_now_ms()-t; t = km_now_ms();
        }
        if (g_top_overlay_hook) { g_top_overlay_hook(); h_each[31] += km_now_ms()-t; }
        if (++h_frames >= 300) {
            fprintf(stderr, "[hooks] ueber %d Bilder je Bild: post %.2f, overlay %.2f, top %.2f ms\n",
                    h_frames, h_each[0]/h_frames, h_each[1]/h_frames, h_each[31]/h_frames);
            for (int i = 0; i < g_extra_overlay_count && i < 28; i++)
                fprintf(stderr, "[hooks]   extra[%d] %p: %.2f ms\n",
                        i, (void *)g_extra_overlay_hooks[i], h_each[2+i]/h_frames);
            h_frames = 0;
            for (int i = 0; i < 32; i++) h_each[i] = 0.0;
        }
        kmp_hooks += km_now_ms() - kmp_t0; kmp_t0 = km_now_ms();
    }

    /* The one point in the frame where the back buffer holds everything --
     * world, then overlays, and the swap has not happened yet. See
     * kmySaveScreenshot(). */
    if (g_shot_pending) { g_shot_pending = 0; kmy_capture_now(g_shot_path); }

    /* ── Frame-rate limiter ──────────────────────────────────────────────
     * Paced against an absolute deadline rather than "sleep 1/fps after each
     * frame", so the render time of the frame just drawn is subtracted
     * instead of added -- otherwise a 20 ms frame at a 30 fps cap would take
     * 20 + 33 ms and settle at 18 fps.
     *
     * The deadline is only re-based when we are more than a WHOLE period
     * late (a genuinely slow frame, or the very first one). Being a little
     * late is normal and must be absorbed by the next frame sleeping less;
     * re-basing on every small overshoot is what made the first version of
     * this settle at 27-28 fps instead of 30, because each frame's sleep
     * error was folded into the next frame's start time and never cancelled.
     * Re-basing only on a full period behind still avoids banking real debt
     * and then running a burst of unthrottled frames to pay it back.
     *
     * Deliberately wakes ~1 ms EARLY rather than sleeping the full remainder.
     * SDL_Delay reliably oversleeps by up to a scheduler tick, and an
     * overshoot trips the "past the deadline" reset above -- so sleeping the
     * exact remainder makes every frame re-base the deadline on its own
     * oversleep, and the error compounds instead of cancelling. Measured: a
     * 30 fps cap settled at 27. Waking early costs at most 1 ms of jitter,
     * keeps the deadline chain intact, and the next frame simply sleeps 1 ms
     * longer, so the average lands on the target. No busy-spin -- not worth
     * burning a core for the last millisecond.
     *
     * Note the sleep lands BEFORE the swap and so before the next frame's
     * g_delta_time is measured, which is what keeps dt honest. */
    /* `HH_FPS=<sekunden>` -- alle N Sekunden Bildrate und Bildzeit melden.
     * Es gab bisher KEINE Messung dafuer; "es ruckelt" liess sich deshalb
     * nicht von "es ist gedeckelt" unterscheiden. Die Zahlen kommen VOR
     * dem Bildratendeckel, messen also die echte Arbeit je Bild und nicht
     * die Wartezeit. Kostet ohne die Variable zwei Vergleiche. */
    {
        static double fps_win = -1.0;
        static Uint64 fps_t0, fps_last;
        static int    fps_frames;
        static double fps_worst;
        if (fps_win < 0.0) {
            const char *e = getenv("HH_FPS");
            fps_win = e ? atof(e) : 0.0;
            if (fps_win > 0.0) { fps_t0 = SDL_GetPerformanceCounter(); fps_last = fps_t0; }
        }
        if (fps_win > 0.0) {
            Uint64 freq = SDL_GetPerformanceFrequency();
            Uint64 now  = SDL_GetPerformanceCounter();
            double ms   = (double)(now - fps_last) * 1000.0 / (double)freq;
            fps_last = now;
            fps_frames++;
            if (ms > fps_worst) fps_worst = ms;
            {
                double el = (double)(now - fps_t0) / (double)freq;
                if (el >= fps_win) {
                    fprintf(stderr, "[fps] %.1f Bilder/s ueber %.1f s "
                            "(%d Bilder, im Mittel %.1f ms, schlechtestes %.1f ms)\n",
                            fps_frames / el, el, fps_frames, el * 1000.0 / fps_frames,
                            fps_worst);
                    fps_t0 = now; fps_frames = 0; fps_worst = 0.0;
                }
            }
        }
    }

    if (g_max_fps > 0) {
        Uint64 freq   = SDL_GetPerformanceFrequency();
        Uint64 period = freq / (Uint64)g_max_fps;
        Uint64 now    = SDL_GetPerformanceCounter();
        if (g_frame_deadline == 0 || now > g_frame_deadline + period)
            g_frame_deadline = now;
        g_frame_deadline += period;
        now = SDL_GetPerformanceCounter();
        if (now < g_frame_deadline) {
            Uint64 remain_ms = ((g_frame_deadline - now) * 1000) / freq;
            if (remain_ms > 1) SDL_Delay((Uint32)(remain_ms - 1));
        }
    }

    /* `HH_SHOT="<bild>:<pfad>"` -- ein Bild aufnehmen, gleich welche Szene
     * laeuft. Der Haken sass frueher in `asb_vm.c`s Bildtakt und feuerte
     * damit NUR in der Levelszene; `--scene 0` erzeugte gar kein Bild, und
     * genau deshalb fehlte in todo (356) der entscheidende Kontrollarm.
     * Hier steht er vor dem Tausch, solange der Rueckpuffer noch das
     * fertige Bild haelt. */
    {
        static int shot_off = 0; static long shot_at = -1;
        static char shot_path[512];
        if (!shot_off) {
            if (shot_at < 0) {
                const char *e = getenv("HH_SHOT");
                if (!e || !e[0]) shot_off = 1;
                else {
                    const char *c = strchr(e, ':');
                    shot_at = strtol(e, NULL, 0);
                    snprintf(shot_path, sizeof(shot_path), "%s",
                             c ? c + 1 : "/tmp/hh_shot.ppm");
                    if (shot_at <= 0) shot_at = 120;
                }
            }
            if (!shot_off && (long)frame_count >= shot_at) {
                /* HH_SHOT_COUNT=<n>: n aufeinanderfolgende Bilder, der Pfad
                 * bekommt dann .<k> angehaengt -- fuer Flimmern zwischen
                 * zwei Bildern, das ein Einzelbild nie zeigt. */
                static int shot_n = -1, shot_k = 0;
                if (shot_n < 0) { const char *e = getenv("HH_SHOT_COUNT"); shot_n = e ? atoi(e) : 1; if (shot_n < 1) shot_n = 1; }
                char path[540];
                if (shot_n > 1) snprintf(path, sizeof(path), "%s.%d", shot_path, shot_k);
                else snprintf(path, sizeof(path), "%s", shot_path);
                kmySaveScreenshot(path);
                fprintf(stderr, "[shot] Bild %ld -> %s\n", (long)frame_count, path);
                if (++shot_k >= shot_n) shot_off = 1;
            }
        }
    }

    rz_swap();
    if (km_phase_win() > 0.0) {
        double w = km_phase_win();
        kmp_swap += km_now_ms() - kmp_t0;
        kmp_frames++;
        if (kmp_base == 0.0) kmp_base = km_now_ms();
        else if (km_now_ms() - kmp_base >= w * 1000.0) {
            double n = kmp_frames ? (double)kmp_frames : 1.0;
            fprintf(stderr, "[km] %d Bilder je Bild: input %.1f, clear %.1f, "
                    "render_contexts %.1f, hooks %.1f, swap %.1f ms "
                    "(%d Zeichenaufrufe, %d Dreiecke, %d Vertices; "
                    "%d teilen den Zustand, %d Zustandswechsel)\n",
                    kmp_frames, kmp_input/n, kmp_clear/n, kmp_ctx/n,
                    kmp_hooks/n, kmp_swap/n, g_stat_draw_calls, g_stat_tri_count,
                    g_stat_strip_verts, g_stat_same_state, g_stat_state_changes);
            kmp_base = km_now_ms(); kmp_frames = 0;
            kmp_input = kmp_clear = kmp_ctx = kmp_hooks = kmp_swap = 0.0;
        }
    }
    frame_count++;
    fps_frame_count++;

    // Update FPS counter every second
    uint32_t now_ms = SDL_GetTicks();
    if (now_ms - fps_last_time >= 1000) {
        fps_current = fps_frame_count;
        if (fps_current > fps_peak) fps_peak = fps_current;
        char title[64];
        snprintf(title, sizeof(title), "Headhunter PC - %d FPS (peak %d)",
                 fps_current, fps_peak);
        SDL_SetWindowTitle(window, title);
        fps_frame_count = 0;
        fps_last_time = now_ms;
    }

    return 0;
}

void kmySetBGPlane(uint32_t hnd) { (void)hnd; }
void kmySetSkipCount(void *cmd, uint32_t flags) { (void)cmd; (void)flags; }
void kmySetBorderColor(uint32_t color) { (void)color; }

/* Dreamcast "Jump Pack" vibration -> SDL_GameControllerRumble. strength is
 * 0.0-1.0; duration_ms 0 means "until stopped/replaced". */
void kmySetControllerRumble(float strength, uint32_t duration_ms)
{
    if (!g_controller) return;
    if (strength < 0.0f) strength = 0.0f;
    if (strength > 1.0f) strength = 1.0f;
    uint16_t mag = (uint16_t)(strength * 0xFFFF);
    SDL_GameControllerRumble(g_controller, mag, mag, duration_ms);
}

void kmyStopControllerRumble(void)
{
    if (!g_controller) return;
    SDL_GameControllerRumble(g_controller, 0, 0, 0);
}

int kmyControllerHasRumble(void)
{
    return g_controller && SDL_GameControllerHasRumble(g_controller);
}
void kmySetCheapShadowMode(int on) { (void)on; }
void kmySetPixelClippingX(int x) { (void)x; }
void kmySetCullingValue(int val) { (void)val; }
void kmySetColorClampMIN(int clamp) { (void)clamp; }
void kmySetPunchThroughThreshold(int t)
{
    if (t >= 0 && t <= 0xFF)
        g_ctx[g_active_ctx].punch_through = t;
}
void kmySetStrideWidth(int w) { (void)w; }
void kmySetTextureDMA(void *s, void *d, int sz) { (void)s; (void)d; (void)sz; }
void kmyCopyToFrameBuffer(void *s, void *d, int sz) { (void)s; (void)d; (void)sz; }
void kmyRequestDMA(void *s, void *d, int sz, int dir) { (void)s; (void)d; (void)sz; (void)dir; }
int  kmyGetCurrentDisplayMode(void) { return 0; }
void kmyGetDisplayRegionSize(int *w, int *h) { *w = display_w; *h = display_h; }
int  kmyGetNativeBufferStatus(void) { return 1; }
void kmyReleaseRenderPacket(int h) { (void)h; }
void kmyUpdateFogParameter(float *t) { (void)t; }
void kmyInitializeFogTable(void) {}

void kmySetLighting(int enabled)
{
    g_lighting_enabled = enabled;
}

int kmyGetLightingEnabled(void)
{
    return g_lighting_enabled;
}

void kmySetLightDir(float x, float y, float z)
{
    g_light_dir[0] = x;
    g_light_dir[1] = y;
    g_light_dir[2] = z;
    g_light_dir[3] = 0.0f;
}

void kmySetLightDiffuse(float r, float g, float b, float a)
{
    g_light_diffuse[0] = r;
    g_light_diffuse[1] = g;
    g_light_diffuse[2] = b;
    g_light_diffuse[3] = a;
}

void kmySetLightAmbient(float r, float g, float b, float a)
{
    g_light_ambient[0] = r;
    g_light_ambient[1] = g;
    g_light_ambient[2] = b;
    g_light_ambient[3] = a;
}

void kmySetFog(int enabled, float density, float r, float g, float b)
{
    g_fog_enabled = enabled;
    if (density > 0.0f) g_fog_density = density;
    g_fog_color[0] = r;
    g_fog_color[1] = g;
    g_fog_color[2] = b;
    g_fog_color[3] = 1.0f;
    /* (1732) The background stays BLACK: the DC's background plane is written
     * once, FUN_8c17bfc0 at device init, three vertices of colour 0xff000000
     * with the TSP fog bits at "no fog"; kmSetBackGround (0x8c17c25x) has no
     * caller in the ROM.  The port used to clear to the fog colour, so every
     * gap showed a lit, coloured sheet.  HH_CLEAR_FOG=1 = the old way. */
    static int clr_fog = -1;
    if (clr_fog < 0) { const char *e = getenv("HH_CLEAR_FOG"); clr_fog = (e && e[0] == '1'); }
    if (clr_fog) glClearColor(r, g, b, 1.0f);
    else         glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
}
void kmySetFogEnabled(int on) { g_fog_enabled = on ? 1 : 0; }
int  kmyFogEnabled(void)       { return g_fog_enabled; }
void kmyGetFogColor(float rgb[3]) { for (int i = 0; i < 3; i++) rgb[i] = g_fog_color[i]; }

/* The DC sets fog START and END as world distances (API[166], todo.md
 * (479)); kmySetFog only ever carried the density and the colour, so the
 * two distances had no way in and stayed at the file-scope defaults. */
void kmySetFogRange(float start, float end)
{
    if (!(end > start)) return;          /* the ROM's own order: near < far */
    g_fog_start = start;
    g_fog_end   = end;
}

/* (919) FUN_8c071618, gehoben: fuer i = 0..127
 *     t = 30720 / (2^((127-i)>>4) * (((127-i)&15) + 16) / 16)
 *     tab[i] = a              wenn t <= near   (G_8c14b438 / _440)
 *            = b              wenn t >= far    (G_8c14b43c / _444)
 *            = a + (b-a)(t-near)/(far-near) sonst
 * FUN_8c090882 dreht die Reihe fuer _kmSetFogTable nur um. */
float kmyFogTableDepth(int i)
{
    int k = 127 - i;
    return 1.0f / ((ldexpf(1.0f, k >> 4) * (float)((k & 15) + 16) / 16.0f) / 30720.0f);
}

void kmySetFogCurve(float near_d, float a, float far_d, float b)
{
    g_fog_base[0] = near_d; g_fog_base[1] = a; g_fog_base[2] = far_d; g_fog_base[3] = b;
    for (int i = 0; i < 128; i++) {
        float t = kmyFogTableDepth(i);
        if (!(t > near_d))      g_fog_tab[i] = a;
        else if (!(far_d > t))  g_fog_tab[i] = b;
        else                    g_fog_tab[i] = a + (b - a) * ((t - near_d) / (far_d - near_d));
    }
    g_fog_tab_valid = 1;
}

/* Umkehrung von kmyFogTableDepth: x = 30720/t = 2^e * (16+m)/16, Index
 * 127 - (16e + m), zwischen den Eintraegen linear. */
float kmyFogTableLookup(float depth)
{
    if (!g_fog_tab_valid) return -1.0f;
    if (!(depth > 30720.0f / 248.0f)) return g_fog_tab[0];     /* kmyFogTableDepth(0) */
    if (depth >= 30720.0f) return g_fog_tab[127];               /* kmyFogTableDepth(127) */
    int e; float x = 30720.0f / depth;
    float fr = frexpf(x, &e);                /* x = fr * 2^e, fr in [0.5, 1) */
    float j = (float)(e - 1) * 16.0f + (fr * 2.0f - 1.0f) * 16.0f;
    float fi = 127.0f - j;
    if (fi < 0.0f) fi = 0.0f;
    if (fi > 127.0f) fi = 127.0f;
    int i0 = (int)fi; int i1 = i0 < 127 ? i0 + 1 : 127;
    float w = fi - (float)i0;
    return g_fog_tab[i0] + (g_fog_tab[i1] - g_fog_tab[i0]) * w;
}

int kmyFogVolumeAdd(const float rec[10])
{
    if (g_fog_vol_n >= FOG_VOL_MAX) return 0;
    memcpy(g_fog_vol[g_fog_vol_n], rec, sizeof(g_fog_vol[0]));
    g_fog_vol_id[g_fog_vol_n] = ++g_fog_vol_next;
    return g_fog_vol_id[g_fog_vol_n++];
}

void kmyFogVolumeRemove(int handle)   /* FUN_8c071b78: suchen, dahinter nachruecken */
{
    for (int i = 0; i < g_fog_vol_n; i++)
        if (g_fog_vol_id[i] == handle) {
            memmove(&g_fog_vol[i], &g_fog_vol[i + 1], sizeof(g_fog_vol[0]) * (g_fog_vol_n - i - 1));
            memmove(&g_fog_vol_id[i], &g_fog_vol_id[i + 1], sizeof(int) * (g_fog_vol_n - i - 1));
            g_fog_vol_n--;
            return;
        }
}

void kmyFogVolumesClear(void) { g_fog_vol_n = 0; }
int  kmyFogVolumeCount(void)  { return g_fog_vol_n; }

/* FUN_8c071a18 je Bild: Grundkurve neu (FUN_8c071618), dann je Volumen
 * FUN_8c071700, gehoben (0x8c071700..0x8c0719ee):
 *   p = Kamera (G_8c148848+0x9c), Blick (sin, cos) des Kamerawinkels +0x94
 *   acc = 0; t_alt = 0
 *   fuer i = 0..127:  t = Tiefe(i)
 *     w0 = -(sin e * p.x) - (cos e * p.z) + e.phase       (vor dem Schritt)
 *     p.xz += (sin, cos)(gier) * (t - t_alt)
 *     w1 = dieselbe Projektion nach dem Schritt
 *     d  = Wurzel((p.x - e.x)^2 + (p.z - e.z)^2)          (FUN_8c011542)
 *     k  = e.reich > d ? 1 - d/e.reich : 0
 * (2045) Die Wurzel steht im Verzoegerungsplatz HINTER dem rts (0x8c011558);
 * (920) hatte sie uebersehen: Reichweite 2000 wirkte wie 44,7, und der Rauch
 * in der Mall war unsichtbar.  HH_FOG_VOL_SQ=1 = alt.
 *     acc += 0.01 * e.staerke * (t - t_alt) * k
 *     wenn e.hub != 0: acc += e.hub * (cos(w0*2grad/e.wl) - cos(w1*2grad/e.wl)) * k
 *     acc auf [0, 0.999]; tab[i] += acc, tab[i] <= 0.999
 *   e.phase += e.tempo / 27.5                              (je DC-Bild)
 * Die Blickrichtung nimmt der Port aus der Modelview (-Zeile 2 in XZ)
 * statt aus dem Kamerawinkel -- dieselbe Groesse, ohne Vorzeichenraten. */
static int fog_vol_sq(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_FOG_VOL_SQ"); v = (e && e[0] == '1'); }
    return v;
}

static void fog_volumes_tick(void)
{
    kmySetFogCurve(g_fog_base[0], g_fog_base[1], g_fog_base[2], g_fog_base[3]);
    const float *m = g_fog_mv;
    /* Augenpunkt = -R^T * t */
    float cx = -(m[0] * m[12] + m[1] * m[13] + m[2] * m[14]);
    float cz = -(m[8] * m[12] + m[9] * m[13] + m[10] * m[14]);
    float fx = -m[2], fz = -m[10];
    float fl = sqrtf(fx * fx + fz * fz);
    if (fl < 1e-6f) return;
    fx /= fl; fz /= fl;
    static int trace = -1;
    if (trace < 0) trace = getenv("HH_FOG_TRACE") != NULL;
    float before[128];
    if (trace) memcpy(before, g_fog_tab, sizeof before);
    for (int v = 0; v < g_fog_vol_n; v++) {
        float *e = g_fog_vol[v];
        float se = sinf(e[3]), ce = cosf(e[3]);
        float px = cx, pz = cz, acc = 0.0f, t_old = 0.0f;
        for (int i = 0; i < 128; i++) {
            float t = kmyFogTableDepth(i);
            float w0 = -(se * px) - (ce * pz) + e[7];
            px += fx * (t - t_old);
            pz += fz * (t - t_old);
            float w1 = -(se * px) - (ce * pz) + e[7];
            float dx = px - e[0], dz = pz - e[2];
            float d = fog_vol_sq() ? dx * dx + dz * dz : sqrtf(dx * dx + dz * dz);   /* (2045) */
            float k = e[4] > d ? 1.0f - d / e[4] : 0.0f;
            acc += 0.01f * (e[5] * (t - t_old)) * k;
            if (e[6] != 0.0f && e[9] != 0.0f)
                acc += e[6] * (-cosf(w1 * 0.03490659f / e[9]) + cosf(w0 * 0.03490659f / e[9])) * k;
            if (acc < 0.0f) acc = 0.0f;
            if (acc > 0.999f) acc = 0.999f;
            g_fog_tab[i] += acc;
            if (g_fog_tab[i] > 0.999f) g_fog_tab[i] = 0.999f;
            t_old = t;
        }
        e[7] += e[8] / 27.5f * (kmyGetDeltaTime() * 30.0f);
    }
    if (trace && frame_count % 60 == 0) {
        int n = 0, imax = 0; float dmax = 0.0f;
        for (int i = 0; i < 128; i++) {
            float d = g_fog_tab[i] - before[i];
            if (d > 1e-5f) n++;
            if (d > dmax) { dmax = d; imax = i; }
        }
        float best = 1e30f;
        for (int v = 0; v < g_fog_vol_n; v++) {
            float dx = cx - g_fog_vol[v][0], dz = cz - g_fog_vol[v][2];
            if (dx * dx + dz * dz < best) best = dx * dx + dz * dz;
        }
        fprintf(stderr, "[kamui2] Nebelvolumen: %d, Auge (%.0f, %.0f) Blick (%.2f, %.2f), naechste Mitte %.0f entfernt; "
                        "%d Eintraege erhoeht, groesste +%.4f bei Tiefe %.0f\n",
                g_fog_vol_n, cx, cz, fx, fz, sqrtf(best), n, dmax, kmyFogTableDepth(imax));
    }
}

void kmyUseAnotherList(int on) { (void)on; }
void kmyUnregisterCallback(int id) { (void)id; }
int  kmyCheckNativeHandle(void) { return 1; }
uint32_t kmyAllocateArea(int t, int sz, int al) { (void)t; (void)sz; (void)al; return 0; }
uint32_t kmyConvertAddress64to32(uint64_t a) { return (uint32_t)a; }
void kmyEnablePassInfoPreSort(int on) { (void)on; }
void kmyEnablePassInfoZClear(int on) { (void)on; }
void kmyDisablePassInfoPreSort(int on) { (void)on; }
void kmyDisablePassInfoZClear(int on) { (void)on; }
void kmySeparatePassInfo(void *info) { (void)info; }

int  kmLoadTexturePart(uint32_t *tex, uint32_t ofs, uint32_t sz) { (void)tex; (void)ofs; (void)sz; return 0; }
int  kmQueryFinishLastTextureDMA(void) { return 1; }
void kmFreeTexture(uint32_t tex) { (void)tex; }
int  kmGetFreeTextureMem(void) { return 0x100000; }
int  kmtex_CheckTextureFormat(uint32_t fmt) { (void)fmt; return 1; }
int  kmtex_ConfirmSmallVQ(uint32_t fmt) { (void)fmt; return 0; }
int  kmtex_GetTextureLevel(uint32_t fmt) { (void)fmt; return 1; }
void kmytex_FBEnQueueTop(uint32_t h) { (void)h; }
void kmytex_FBFreeEntry(uint32_t e) { (void)e; }
int  kmytex_GetSmallVQprofile(uint32_t f) { (void)f; return 0; }

int  kmGenerateStripHead17(void) { return 0; }
void kmSetCullingRegister(uint32_t a, uint32_t b) { (void)a; (void)b; }
void kmSetGlobalClipping(int x, int y) { (void)x; (void)y; }
void kmSetWaitVsyncCount(int n) { (void)n; }
void kmSetStrideWidth(int w) { (void)w; }
void kmSetBorderColor(uint32_t c) { (void)c; }
void kmSetCheapShadowMode(int on) { (void)on; }
void kmResetRenderer(void) {}
void kmChangeDisplayAntiAliasMode(int on) { (void)on; }

/* (708) the cull mode the next strips record; see RecordedStrip.cull */
void kmySetStripCull(int mode)
{
    /* HH_STRIPCULL=<n> substitutes the object renderers' mode (a measurement aid) */
    static int sub = -2;
    if (sub == -2) { const char *e = getenv("HH_STRIPCULL"); sub = e ? atoi(e) : -1; }
    if (mode != 0 && sub >= 0) mode = sub;
    g_ctx[g_active_ctx].current_cull = mode;
}

/* (1652) current_cull is per context: an object renderer that switches to
 * TRANS0/PUNCHTHROUGH for a surface and resets only its base context left
 * the last surface's cull in those lists -- inherited by every later
 * drawer there.  HH_CULL_CTX_OLD=1 = the old behaviour (no-op here). */
int kmyCullCtxOld(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_CULL_CTX_OLD"); v = (e && e[0] == '1'); }
    return v;
}
void kmyResetStripCullAll(void)
{
    if (kmyCullCtxOld()) return;
    for (int i = 0; i < CTX_COUNT; i++) g_ctx[i].current_cull = 0;
}

void kmChangeStripCullingMode(int m)
{
    g_ctx[g_active_ctx].culling_mode = m;
    switch (m) {
    case 0: glDisable(GL_CULL_FACE); break;
    case 1: glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(GL_BACK); break;
    case 2: glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(GL_FRONT); break;
    case 3: glEnable(GL_CULL_FACE); glCullFace(GL_FRONT_AND_BACK); break;
    default: glDisable(GL_CULL_FACE); break;
    }
}

void kmChangeStripIgnoreTextureAlpha(int on)
{
    g_ctx[g_active_ctx].ignore_tex_alpha = on;
    if (on)
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    else
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

void kmChangeStripModifierInstruction(int m)
{
    g_ctx[g_active_ctx].modifier_inst = m;
    switch (m) {
    case 0: // normal (no modifier)
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        break;
    case 1: // shadow / offset
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);
        glEnable(GL_BLEND);
        break;
    case 2: // bump map / specular
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glEnable(GL_BLEND);
        break;
    case 3: // volume shadow
        glBlendFunc(GL_DST_COLOR, GL_ZERO);
        glEnable(GL_BLEND);
        break;
    default:
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_BLEND);
        break;
    }
}
/* Per-surface additive blending, from the AOB's ADDI tag. Like the filter,
 * this is snapshotted into each RecordedStrip at record time -- see
 * RecordedStrip.blend_additive for the ROM derivation. */
void kmySetBlendAdditive(int additive)
{
    g_ctx[g_active_ctx].current_blend_additive = additive ? 1 : 0;
}

void kmySetTextureFilter(int bilinear)
{
    g_ctx[g_active_ctx].current_filter = bilinear ? 1 : 0;
}

/* Debug A/B for the per-surface filter (todo.md (51)/(53)).
 *   0 = KMY_FILTER_PER_SURFACE -- honour the AOB's FILT/BILI tag (correct)
 *   1 = KMY_FILTER_FORCE_BILINEAR -- what the port did before (51)
 *   2 = KMY_FILTER_FORCE_POINT -- exaggerates the difference for A/B
 * Exists because the filter is a sampling property: it cannot be checked
 * against a Flycast texture dump the way texture CONTENT can, so the only
 * way to judge it is to flip it live in one scene. */
/* Interactive screenshots get a running number so a comparison series isn't
 * lost to overwriting; the SIGUSR1 path deliberately keeps the fixed
 * hh_shot.ppm so scripted captures stay predictable. The directory is
 * headhunter.cfg's `screenshot_dir` (default /tmp, the previous hardcoded
 * location). */
void kmySaveScreenshotNumbered(void)
{
    static int seq = 0;
    char name[64], path[512];
    snprintf(name, sizeof(name), "hh_shot_%03d.ppm", ++seq);
    paths_output_file("screenshot", name, path, sizeof(path));
    kmySaveScreenshot(path);
}

void kmySetFilterOverride(int mode) { g_filter_override = (mode < 0 || mode > 2) ? 0 : mode; }
int  kmyGetFilterOverride(void)     { return g_filter_override; }

int  kmChangeStripTextureSurface(uint32_t *desc, int flag, uint32_t *buf)
{
    // desc = PVR texture surface array (scene + 0x7d)
    // flag = slot index (usually 0)
    // buf  = strip descriptor (scene + 0x49) 
    //   word[2] (byte 0x08) = texture flags high
    //   word[6] (byte 0x18) = texture control word
    //   word[7] (byte 0x1c) = VRAM address

    uint32_t vram_addr = buf ? buf[7] : 0;
    g_ctx[g_active_ctx].current_vram = vram_addr;

    // Bind GL texture for this VRAM address (immediate for state)
    if (vram_addr != 0)
        texture_cache_bind(vram_addr);

    // PVR-compatible descriptor update (matches original logic)
    if (desc && buf && flag >= 0 && flag < 4) {
        uint32_t tex_ctrl = buf[6];
        uint32_t tex_flags_hi = buf[2];
        desc[2 + flag * 2] = (desc[2 + flag * 2] & 0xffffffc0) | (tex_ctrl & 0x3f);
        desc[3 + flag * 2] = ((tex_ctrl | tex_flags_hi) & 0xffe00000) |
                             (vram_addr >> 3 & 0x1fffff);
    }

    return 0;
}

int  kmiFLWCTRLCheckTimeOut(int t) { (void)t; return 0; }
int  kmiFLWCTRLFindTailQueue(int q) { (void)q; return 0; }
int  kmiFLWCTRLFindVacantQueue(void) { return 0; }
int  kmiFLWCTRLGetFBLockStatus(int idx) { (void)idx; return 0; }
int  kmiFLWCTRLLockNBuf(int n, int *out) { (void)n; *out = 0; return 0; }
int  kmiGetITPCurrent(void) { return 0; }
void kmiInitVertexBufferDesc(void *d) { (void)d; }
void kmiSetupRender(int mode) { (void)mode; }

int  kmuCalculateKamuiWorkareaSize(int mode) { (void)mode; return 0x100000; }

/* Screenshots are DEFERRED, and that is the whole point of this indirection.
 *
 * The callers (game_main.c's P key and its SIGUSR1 handler) run during input
 * handling, i.e. at the top of a frame -- after the previous frame's
 * SDL_GL_SwapWindow. glReadPixels defaults to GL_BACK, and after a swap the
 * back buffer's contents are undefined; under SDL's `offscreen` driver what
 * came out was a partial, stale frame with NO overlay content at all.
 *
 * That silently invalidated every headless check of anything drawn by an
 * overlay hook -- the radar, the map, font2d text, subtitles, message boxes.
 * The symptom was found the honest way: a fully opaque magenta test quad at
 * (0,0)-(120,120) inside an overlay hook did not appear either, while world
 * geometry partially did, which separates "the capture is wrong" from "that
 * code draws nothing".
 *
 * So the request is recorded here and serviced inside kmyRender(), after the
 * overlay hooks and immediately before the swap. Cost: the image is the frame
 * that follows the keypress rather than the one before it -- which is also
 * what a user pressing P expects. */
static void kmy_capture_now(const char *path)
{
    int w = display_w, h = display_h;
    size_t n = (size_t)w * (size_t)h * 3;
    unsigned char *buf = malloc(n);
    if (!buf) return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);   /* (2043) else rows are padded to 4 bytes: a width of 853 overran buf */
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, buf);
    for (int y = 0; y < h / 2; y++) {
        unsigned char *r0 = buf + (size_t)y * w * 3;
        unsigned char *r1 = buf + (size_t)(h - 1 - y) * w * 3;
        for (int x = 0; x < w * 3; x++) { unsigned char t = r0[x]; r0[x] = r1[x]; r1[x] = t; }
    }
    FILE *fp = hh_fopen(path, "wb");
    if (fp) {
        fprintf(fp, "P6\n%d %d\n255\n", w, h);
        fwrite(buf, 1, n, fp);
        fclose(fp);
        fprintf(stderr, "[screenshot] Saved: %s\n", path);
    }
    free(buf);
}

void kmySaveScreenshot(const char *path)
{
    if (!path) return;
    snprintf(g_shot_path, sizeof(g_shot_path), "%s", path);
    g_shot_pending = 1;
}
