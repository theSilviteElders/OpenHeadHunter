#include "kamui2.h"
#include "pvr_texture.h"
#include "ahf_manager.h"
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static SDL_Window *window;
static SDL_GLContext ctx;
static int display_w = 640, display_h = 480;
static int initialized = 0;
static uint32_t frame_count = 0;
static float g_delta_time = 0.016f;
static int g_vsync_enabled = 1;
static uint64_t g_last_perf = 0;

// FPS tracking
static uint32_t fps_last_time = 0;
static uint32_t fps_frame_count = 0;
static int fps_current = 0;
static int fps_peak = 0;

// --- Input state ---
InputState g_input;

static void input_poll(void)
{
    SDL_Event ev;
    g_input.mouse_dx = 0;
    g_input.mouse_dy = 0;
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
        }
    }
}

// --- Texture cache ---
#define MAX_CACHED_TEXTURES 2048
#define VRAM_ADDR_BASE 0x100000
#define VRAM_ADDR_STEP 0x10000

typedef struct {
    uint32_t vram_addr;
    GLuint tex_id;
    int width, height;
    char path[256];
} CachedTexture;

static CachedTexture g_tex_cache[MAX_CACHED_TEXTURES];
static int g_tex_cache_count = 0;
static GLuint g_current_tex_id = 0;
static uint32_t g_next_vram_addr = VRAM_ADDR_BASE;

static CachedTexture *texture_cache_lookup(uint32_t vram_addr)
{
    for (int i = 0; i < g_tex_cache_count; i++) {
        if (g_tex_cache[i].vram_addr == vram_addr)
            return &g_tex_cache[i];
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
    if (!game_ahf_find_entry(ahf_path)) {
        fprintf(stderr, "[tex] AHF entry not found: %s\n", ahf_path);
        return 0;
    }

    // Get the AHF entry's actual path for dedup (considers subdirectory/case)
    const char *entry_path = game_ahf_entry_path(-1);
    for (int i = 0; i < g_tex_cache_count; i++) {
        if (entry_path && strcasecmp(g_tex_cache[i].path, entry_path) == 0)
            return g_tex_cache[i].vram_addr;
    }

    int data_size = game_ahf_entry_size();
    void *data = game_ahf_entry_data();
    if (!data || data_size < 16) {
        fprintf(stderr, "[tex] Bad AHF entry data for %s\n", ahf_path);
        return 0;
    }

    unsigned int gl_tex = pvr_upload_texture(data, data_size);
    if (!gl_tex) {
        fprintf(stderr, "[tex] Failed to decode/upload PVR from %s\n", ahf_path);
        return 0;
    }

    if (g_tex_cache_count >= MAX_CACHED_TEXTURES) {
        fprintf(stderr, "[tex] Texture cache full, can't load %s\n", ahf_path);
        return 0;
    }

    uint32_t vram = g_next_vram_addr;
    g_next_vram_addr += VRAM_ADDR_STEP;

    g_tex_cache[g_tex_cache_count].vram_addr = vram;
    g_tex_cache[g_tex_cache_count].tex_id = gl_tex;
    g_tex_cache[g_tex_cache_count].width = 0;
    g_tex_cache[g_tex_cache_count].height = 0;
    strncpy(g_tex_cache[g_tex_cache_count].path,
            entry_path ? entry_path : ahf_path,
            sizeof(g_tex_cache[g_tex_cache_count].path) - 1);
    g_tex_cache[g_tex_cache_count].path[sizeof(g_tex_cache[g_tex_cache_count].path) - 1] = '\0';
    g_tex_cache_count++;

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

#define MAX_BATCH_VERTS  8192
#define MAX_RECORDED_STRIPS 64

typedef struct {
    float    x, y, z;
    float    u, v;
    uint8_t  r, g, b, a;
} BatchVertex;

typedef struct {
    int      start_vert;
    int      vert_count;
    uint32_t vram_addr;
    int      tex_enabled;
} RecordedStrip;

typedef struct {
    BatchVertex    verts[MAX_BATCH_VERTS];
    int            vert_count;

    RecordedStrip  strips[MAX_RECORDED_STRIPS];
    int            strip_count;
    int            strip_ready;
    uint32_t       current_vram;
    int            tex_enabled;

    float          proj[16];

    int            culling_mode;
    int            modifier_inst;
    int            ignore_tex_alpha;
    int            punch_through;
} RenderContext;

static RenderContext g_ctx[CTX_COUNT];
static int g_active_ctx = CTX_LIST;

// Post-render hook — called after render_contexts() in kmRender, before swap
static void (*g_post_render_hook)(void) = NULL;

static void init_context_defaults(void)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, 640, 480, 0, -1, 1);
    glGetFloatv(GL_PROJECTION_MATRIX, g_ctx[CTX_LIST].proj);
    glMatrixMode(GL_MODELVIEW);

    for (int i = 1; i < CTX_COUNT; i++)
        g_ctx[i].proj[0] = g_ctx[i].proj[5] = g_ctx[i].proj[10] = g_ctx[i].proj[15] = 1.0f;
}

int kmyInitializeDriver(void)
{
    if (initialized) return 0;
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    window = SDL_CreateWindow("Headhunter PC",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    ctx = SDL_GL_CreateContext(window);
    glViewport(0, 0, 640, 480);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    initialized = 1;
    fps_last_time = SDL_GetTicks();
    init_context_defaults();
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
        SDL_GL_SwapWindow(window);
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

static void context_flush(int ctx)
{
    RenderContext *rc = &g_ctx[ctx];
    if (rc->strip_count == 0) {
        rc->vert_count = 0;
        return;
    }

    context_apply_projection(rc->proj);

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
    }

    // Apply culling
    switch (rc->culling_mode) {
    case 0: glDisable(GL_CULL_FACE); break;
    case 1: glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(GL_BACK); break;
    case 2: glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(GL_FRONT); break;
    case 3: glEnable(GL_CULL_FACE); glCullFace(GL_FRONT_AND_BACK); break;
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
    glDepthFunc(GL_LEQUAL);

    for (int s = 0; s < rc->strip_count; s++) {
        RecordedStrip *rs = &rc->strips[s];
        if (rs->vert_count < 3) continue;

        if (rs->tex_enabled && rs->vram_addr) {
            CachedTexture *ct = texture_cache_lookup(rs->vram_addr);
            if (ct) {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, ct->tex_id);
            } else {
                glDisable(GL_TEXTURE_2D);
            }
        } else {
            glDisable(GL_TEXTURE_2D);
        }

        glBegin(GL_TRIANGLE_STRIP);
        for (int i = 0; i < rs->vert_count; i++) {
            int vi = rs->start_vert + i;
            glColor4ub(rc->verts[vi].r, rc->verts[vi].g,
                       rc->verts[vi].b, rc->verts[vi].a);
            if (rs->tex_enabled)
                glTexCoord2f(rc->verts[vi].u, rc->verts[vi].v);
            glVertex3f(rc->verts[vi].x, rc->verts[vi].y, rc->verts[vi].z);
        }
        glEnd();
    }

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);

    rc->vert_count = 0;
    rc->strip_count = 0;
    rc->strip_ready = 0;
    rc->current_vram = 0;
}

// Render order: LIST → OPAQUE0→2 → TRANS0→2 → PUNCHTHROUGH → SHADOW
static const int g_render_order[CTX_COUNT] = {
    CTX_LIST,
    CTX_OPAQUE0, CTX_OPAQUE1, CTX_OPAQUE2,
    CTX_TRANS0, CTX_TRANS1, CTX_TRANS2,
    CTX_PUNCHTHROUGH,
    CTX_SHADOW
};

static void render_contexts(void)
{
    for (int i = 0; i < CTX_COUNT; i++)
        context_flush(g_render_order[i]);
}

void kmySetRenderContext(int ctx)
{
    if (ctx >= 0 && ctx < CTX_COUNT)
        g_active_ctx = ctx;
}

void kmySetContextProjection(int ctx, const float *matrix)
{
    if (ctx >= 0 && ctx < CTX_COUNT)
        memcpy(g_ctx[ctx].proj, matrix, sizeof(float) * 16);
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
        rc->strip_count++;
    }
}

void kmySubmitVertex(float x, float y, float z, float u, float v,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    RenderContext *rc = &g_ctx[g_active_ctx];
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

    // Poll input once per frame
    input_poll();

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Render all contexts in order (LIST → OPAQUE → TRANS → PUNCHTHROUGH → SHADOW)
    render_contexts();

    // User-defined post-render hook (e.g. debug overlays)
    if (g_post_render_hook) g_post_render_hook();

    SDL_GL_SwapWindow(window);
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

void kmySaveScreenshot(const char *path)
{
    int w = display_w, h = display_h;
    size_t n = (size_t)w * (size_t)h * 3;
    unsigned char *buf = malloc(n);
    if (!buf) return;
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, buf);
    for (int y = 0; y < h / 2; y++) {
        unsigned char *r0 = buf + (size_t)y * w * 3;
        unsigned char *r1 = buf + (size_t)(h - 1 - y) * w * 3;
        for (int x = 0; x < w * 3; x++) { unsigned char t = r0[x]; r0[x] = r1[x]; r1[x] = t; }
    }
    FILE *fp = fopen(path, "wb");
    if (fp) {
        fprintf(fp, "P6\n%d %d\n255\n", w, h);
        fwrite(buf, 1, n, fp);
        fclose(fp);
        fprintf(stderr, "[screenshot] Saved: %s\n", path);
    }
    free(buf);
}
