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
    g_tex_cache_count++;

    fprintf(stderr, "[tex] Loaded '%s' -> vram=0x%x tex=%u\n",
            ahf_path, vram, gl_tex);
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
    fprintf(stderr, "[kamui2] kmyInitializeDriver: SDL+GL window created\n");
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
    SDL_GL_SwapWindow(window);
}

// --- Geometry pipeline ---
#define MAX_BATCH_VERTS 8192
#define MAX_RECORDED_STRIPS 256

typedef struct {
    float x, y, z;
    float u, v;
    uint8_t r, g, b, a;
} BatchVertex;

static BatchVertex g_batch_verts[MAX_BATCH_VERTS];
static int g_batch_count = 0;
static int g_batch_tex_enabled = 1;
static int g_strip_ready = 0;

// Per-strip recording for deferred rendering (one per kmContinuePass)
typedef struct {
    int      start_vert;
    int      vert_count;
    uint32_t vram_addr;   // 0 = no texture
    int      tex_enabled;
} RecordedStrip;

static RecordedStrip g_strips[MAX_RECORDED_STRIPS];
static int           g_strip_count = 0;
static uint32_t      g_current_strip_vram = 0;

static int g_culling_mode = 0;     // 0=disabled, 1=back, 2=front, 3=both
static int g_modifier_inst = 0;    // 0=normal
static int g_ignore_tex_alpha = 0;
static int g_punch_through = 0x7F;

static void batch_flush(void)
{
    if (g_strip_count == 0) {
        g_batch_count = 0;
        return;
    }

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, 640, 480, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    for (int s = 0; s < g_strip_count; s++) {
        RecordedStrip *rs = &g_strips[s];
        if (rs->vert_count < 3) continue;

        if (rs->tex_enabled && rs->vram_addr) {
            CachedTexture *ct = texture_cache_lookup(rs->vram_addr);
            if (ct) {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, ct->tex_id);
            }
        }

        glBegin(GL_TRIANGLE_STRIP);
        for (int i = 0; i < rs->vert_count; i++) {
            int vi = rs->start_vert + i;
            glColor4ub(g_batch_verts[vi].r, g_batch_verts[vi].g,
                       g_batch_verts[vi].b, g_batch_verts[vi].a);
            if (rs->tex_enabled)
                glTexCoord2f(g_batch_verts[vi].u, g_batch_verts[vi].v);
            glVertex3f(g_batch_verts[vi].x, g_batch_verts[vi].y, g_batch_verts[vi].z);
        }
        glEnd();
        glDisable(GL_TEXTURE_2D);
    }

    g_batch_count = 0;
    g_strip_count = 0;
    g_strip_ready = 0;
    g_current_strip_vram = 0;
}

int kmStartStrip(int *buf, uint32_t *desc)
{
    (void)buf;
    g_batch_tex_enabled = desc ? ((desc[0] >> 3) & 1) : 1;
    g_strip_ready = 0;
    return 0;
}

int kmSetVertex(int *buf, int data)
{
    (void)buf;
    if (!data || g_batch_count >= MAX_BATCH_VERTS) return -1;
    uint32_t *v = (uint32_t *)(uintptr_t)(unsigned int)data;
    float x = *(float *)&v[1];
    float y = *(float *)&v[2];
    float z = *(float *)&v[3];
    float u = *(float *)&v[4];
    float vt = *(float *)&v[5];
    uint32_t col = v[6];
    g_batch_verts[g_batch_count].x = x;
    g_batch_verts[g_batch_count].y = y;
    g_batch_verts[g_batch_count].z = z;
    g_batch_verts[g_batch_count].u = u;
    g_batch_verts[g_batch_count].v = vt;
    g_batch_verts[g_batch_count].r = (col >> 16) & 0xFF;
    g_batch_verts[g_batch_count].g = (col >> 8) & 0xFF;
    g_batch_verts[g_batch_count].b = col & 0xFF;
    g_batch_verts[g_batch_count].a = (col >> 24) & 0xFF;
    g_batch_count++;
    return 0;
}

void kmContinuePass(int *pass)
{
    (void)pass;
    g_strip_ready = 1;
    if (g_strip_count >= MAX_RECORDED_STRIPS) return;

    // Compute the vertex range for this strip: from last_strip_end .. g_batch_count
    int start = (g_strip_count == 0)
        ? 0
        : g_strips[g_strip_count - 1].start_vert + g_strips[g_strip_count - 1].vert_count;
    int count = g_batch_count - start;

    if (count > 0) {
        g_strips[g_strip_count].start_vert  = start;
        g_strips[g_strip_count].vert_count  = count;
        g_strips[g_strip_count].vram_addr   = g_current_strip_vram;
        g_strips[g_strip_count].tex_enabled = g_batch_tex_enabled;
        g_strip_count++;
    }
}

void kmySubmitVertex(float x, float y, float z, float u, float v,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (g_batch_count >= MAX_BATCH_VERTS) return;
    g_batch_verts[g_batch_count].x = x;
    g_batch_verts[g_batch_count].y = y;
    g_batch_verts[g_batch_count].z = z;
    g_batch_verts[g_batch_count].u = u;
    g_batch_verts[g_batch_count].v = v;
    g_batch_verts[g_batch_count].r = r;
    g_batch_verts[g_batch_count].g = g;
    g_batch_verts[g_batch_count].b = b;
    g_batch_verts[g_batch_count].a = a;
    g_batch_count++;
}

int kmRender(int flip)
{
    if (!initialized) return -1;

    // Poll input once per frame
    input_poll();

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Flush geometry batch (submitted via kmStartStrip/kmSetVertex/kmContinuePass)
    batch_flush();

    SDL_GL_SwapWindow(window);
    frame_count++;
    fps_frame_count++;

    // Update FPS counter every second
    uint32_t now = SDL_GetTicks();
    if (now - fps_last_time >= 1000) {
        fps_current = fps_frame_count;
        if (fps_current > fps_peak) fps_peak = fps_current;
        char title[64];
        snprintf(title, sizeof(title), "Headhunter PC - %d FPS (peak %d)",
                 fps_current, fps_peak);
        SDL_SetWindowTitle(window, title);
        fps_frame_count = 0;
        fps_last_time = now;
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
void kmySetPunchThroughThreshold(int t) { (void)t; }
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
    g_culling_mode = m;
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
    g_ignore_tex_alpha = on;
    if (on)
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
    else
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
}

void kmChangeStripModifierInstruction(int m)
{
    g_modifier_inst = m;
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
    g_current_strip_vram = vram_addr;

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
