#ifndef HH_KAMUI2_H
#define HH_KAMUI2_H

#include <stdint.h>

enum {
    KM_DISPLAY_320x240 = 0x8000,
    KM_DISPLAY_640x480 = 0x10000,
};

// --- Core renderer ---
int  kmyInitializeDriver(void);
void kmyAllocateFrameBuffer(int mode, uint32_t *hnd, uint32_t *shadow);
void kmyReleaseFrameBufferHandle(uint32_t hnd);
void kmyAllocateNativeCommandBuffer(int size, void *a, void *b);
void kmyConnectInterrupt(int irq, void (*cb)(void), int param);
void kmyEnableInterrupt(int level);
int  kmyGetInterruptLevel(void);
void kmyWaitVBlank(void);
int  kmRender(int flip);
float kmyGetDeltaTime(void);
void kmySetVsync(int enabled);
/* Cap the frame rate at `fps` frames per second; 0 or negative disables the
 * limiter. Driven by headhunter.cfg's max_fps (default 30, the Dreamcast's
 * own rate) -- see the limiter in kamui2.c for the pacing details. */
void kmySetMaxFPS(int fps);
uint32_t kmyGetFrameCount(void);

// --- Display ---
void kmySetBGPlane(uint32_t hnd);
void kmySetSkipCount(void *cmd, uint32_t flags);
void kmySetBorderColor(uint32_t color);
void kmySetControllerRumble(float strength, uint32_t duration_ms);
void kmyStopControllerRumble(void);
int  kmyControllerHasRumble(void);
void kmySetCheapShadowMode(int on);
void kmySetPixelClippingX(int x);
void kmySetCullingValue(int val);
int  kmyWorldMirrored(void);   /* (661) 1: the projection mirrors X (left-handed world) */
void kmySetStripCull(int mode);
void kmyResetStripCullAll(void); /* (1652) cull 0 in EVERY context (current_cull is per context) */
int  kmyCullCtxOld(void);        /* (1652) HH_CULL_CTX_OLD=1 */ /* (708) cull mode recorded per strip: 0 none, 2 = the DC's KM_CULLCW as GL sees it here */
void kmySetColorClampMIN(int clamp);
void kmySetPunchThroughThreshold(int thresh);
void kmySetStrideWidth(int w);
void kmySetTextureDMA(void *src, void *dst, int size);
void kmyCopyToFrameBuffer(void *src, void *dst, int size);
void kmyRequestDMA(void *src, void *dst, int size, int dir);
int  kmyGetCurrentDisplayMode(void);
void kmyGetDisplayRegionSize(int *w, int *h);
int  kmyGetNativeBufferStatus(void);
void kmyReleaseRenderPacket(int hnd);
void kmyUpdateFogParameter(float *table);
void kmyInitializeFogTable(void);
void kmySetFog(int enabled, float density, float r, float g, float b);
/* The DC keeps the fog SWITCH apart from the fog PARAMETERS: DAT_8c14b428
 * (API[165]) gates, at frame end (0x8c090c9c, after _kmEndScene), whether
 * the level's 128-entry table is applied or a flat "no fog" table is
 * written via _kmSetFogTable. API[166] only stages the parameters. (625) */
void kmySetFogEnabled(int on);
/* (1220) the next strips are drawn without fog (the surface's NFOG tag:
 * TSP FogControl = "no fog"); 0 = normal.  HH_NFOG=0 ignores it. */
void kmySetStripNoFog(int on);
/* (1447) an UNLIT sub-object (no NVER) is drawn with the packed header
 * 0x10A, which has no offset bit (FUN_8c0c3fa4: DAT_8c151c80 = obj+0x54 != 0) */
void kmySetStripNoOffset(int on);
/* (1318) strips recorded while on pass the depth test always (ISP compare 7) */
void kmySetStripDepthAlways(int on);
int  kmyFogEnabled(void);
/* Fog start/end as world distances -- API[166] carries both. */
void kmySetFogRange(float start, float end);
/* (919) Die 128er-Nebeltabelle des DC (FUN_8c071618): Nebelanteil `a` bis
 * zur Tiefe `near`, `b` ab `far`, dazwischen linear -- `b` ist eine
 * HOECHSTdeckung, nicht 1. Gerendert ueber eine Nebelkoordinate je Vertex;
 * Kontrollarm HH_FOG_TABLE=0 (altes GL_LINEAR 0..1 zwischen near/far). */
void kmySetFogCurve(float near_d, float a, float far_d, float b);
/* Tiefe des Tabelleneintrags i (0 = nah .. 127 = fern), 0x8c071624..65e. */
float kmyFogTableDepth(int i);
/* Nebelanteil fuer eine Augentiefe aus der aktuellen Tabelle (-1 = keine). */
float kmyFogTableLookup(float depth);
void  kmyGetFogColor(float rgb[3]);           /* (2069) */
/* (920) Nebelvolumen, API[167]/[168] -> FUN_8c071af8/FUN_8c071b78, Pool
 * 0x8c237590 (100 Saetze zu 0x28). `rec` = die 10 Floats des Satzes:
 * +0 Mitte xyz, +0xc Winkel, +0x10 Reichweite (gegen das QUADRAT des
 * XZ-Abstands, FUN_8c011542), +0x14 Staerke, +0x18 Wellenhub, +0x1c Phase,
 * +0x20 Phasentempo, +0x24 Wellenlaenge. Gibt die Kennung zurueck (0 = voll). */
int  kmyFogVolumeAdd(const float rec[10]);
void kmyFogVolumeRemove(int handle);
void kmyFogVolumesClear(void);              /* FUN_8c071c98, Levelstart */
int  kmyFogVolumeCount(void);
void kmySetLighting(int enabled);
int  kmyGetLightingEnabled(void);
void kmySetLightDir(float x, float y, float z);
void kmySetLightDiffuse(float r, float g, float b, float a);
void kmySetLightAmbient(float r, float g, float b, float a);
void kmyUseAnotherList(int on);
void kmyUnregisterCallback(int id);
int  kmyCheckNativeHandle(void);
uint32_t kmyAllocateArea(int type, int size, int align);
uint32_t kmyConvertAddress64to32(uint64_t addr);
void kmyEnablePassInfoPreSort(int on);
void kmyEnablePassInfoZClear(int on);
void kmyDisablePassInfoPreSort(int on);
void kmyDisablePassInfoZClear(int on);
void kmySeparatePassInfo(void *info);

// --- Texture ---
int  kmLoadTexturePart(uint32_t *tex, uint32_t offset, uint32_t size);
int  kmQueryFinishLastTextureDMA(void);
void kmFreeTexture(uint32_t tex);
int  kmGetFreeTextureMem(void);
int  kmtex_CheckTextureFormat(uint32_t fmt);
int  kmtex_ConfirmSmallVQ(uint32_t fmt);
int  kmtex_GetTextureLevel(uint32_t fmt);
void kmytex_FBEnQueueTop(uint32_t hnd);
void kmytex_FBFreeEntry(uint32_t entry);
int  kmytex_GetSmallVQprofile(uint32_t fmt);

// --- Strips / geometry ---
int  kmStartStrip(int *buf, uint32_t *desc);
int  kmSetVertex(int *buf, int data);
void kmContinuePass(int *pass);
void kmySubmitVertex(float x, float y, float z, float u, float v,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a);
/* (1155) the face offset colour added after texturing to the strips that
 * follow (0,0,0 = none) -- lit objects, lighting.c */
void kmySetOffsetColor(uint8_t r, uint8_t g, uint8_t b);

// --- Input ---
typedef struct {
    uint8_t keys[512];   // key down state (scancode index)
    int mouse_x, mouse_y;
    int mouse_dx, mouse_dy;
    int mouse_wheel;     // scroll delta this frame (+1 = up/away, -1 = down/toward)
    uint32_t mouse_buttons;
    int quit_requested;
    /* Gamepad (first connected SDL_GameController, all zero if none) */
    float    gp_left_x,    gp_left_y;    /* left stick  [-1, 1], deadzone applied */
    float    gp_right_x,   gp_right_y;   /* right stick [-1, 1], deadzone applied */
    float    gp_trigger_l, gp_trigger_r; /* triggers    [ 0, 1] */
    uint32_t gp_buttons;                 /* bitmask: (1u << SDL_CONTROLLER_BUTTON_*) */
    int      gp_connected;               /* 1 if a controller is open */
} InputState;
extern InputState g_input;

/* Suppresses the PLAYER-MOVEMENT inputs only -- WASD, the arrow keys and the
 * left stick -- while a scripted beat owns the character. Everything else
 * (mouse, buttons, debug keys) keeps working, which matches the DC: its
 * blocking modes still poll input, they just take the character away.
 *
 * The DC's own switch is a byte on the player object, `*(char*)(*0x8c2e1a38+3)`,
 * cleared on entry to every non-interactive mode and set again on exit --
 * see src/player_control.c for the eight setter sites that establish that. */
void kmySetPlayerInputSuppressed(int on);
int  kmyPlayerInputSuppressed(void);

// --- Texture manager ---
int  kmGenerateStripHead17(void);
void kmSetCullingRegister(uint32_t a, uint32_t b);
void kmSetGlobalClipping(int x, int y);
void kmSetWaitVsyncCount(int n);
void kmSetStrideWidth(int w);
void kmSetBorderColor(uint32_t c);
void kmSetCheapShadowMode(int on);
void kmResetRenderer(void);
void kmChangeDisplayAntiAliasMode(int on);
void kmChangeStripCullingMode(int mode);
void kmChangeStripIgnoreTextureAlpha(int on);
void kmChangeStripModifierInstruction(int mode);
/* Per-surface texture filtering, from the AOB FILT tag (BILI vs NONE).
 * Point sampling is the DC's default -- see todo.md (51). */
void kmySetTextureFilter(int bilinear);
void kmySetBlendAdditive(int additive);
/* (869) Schattenvolumen (opake Modifier-Volume-Liste), siehe kamui2.c.
 * Ein Volumen = Begin, beliebig viele Dreiecke in Weltkoordinaten, End;
 * ausgewertet je Bild nach Opak+Durchstanz, vor Durchscheinend. */
void kmyShadowVolumeBegin(void);
void kmyShadowVolumeTri(const float a[3], const float b[3], const float c[3]);
void kmyShadowVolumeEnd(void);
int  kmyShadowVolumesDrawn(void);
int  kmyShadowVolumesAvailable(void);   /* Stencilpuffer da? */
/* (1632) Reversed-Z: Szene in einem FBO mit 32-Bit-Float-Tiefe, glClipControl
 * ZERO_TO_ONE, Nahebene = Tiefe 1 (DC: 1/w als float). HH_REVERSED_Z=0 = alt.
 * Wer selbst Tiefenvergleiche oder Polygonversatz setzt, geht ueber diese
 * Helfer: kmyDepthFn tauscht LESS<->GREATER, LEQUAL<->GEQUAL; kmyPolygonOffset
 * dreht das Vorzeichen; kmyDepthClassic(1) schaltet fuer eigene glOrtho-/
 * glFrustum-Abschnitte auf die alte Tiefenkonvention (Clear 1, -1..1). */
int          kmyReversedZ(void);
unsigned int kmyDepthFn(unsigned int gl_func);
void         kmyPolygonOffset(float factor, float units);
void         kmyDepthClassic(int on);
/* _kmSetCheapShadowMode: Intensitaet 0..255 und ein/aus (API[153]). */
void kmySetShadowIntensity(int value, int enabled);
/* API[51]: folgende Streifen empfangen keinen Schatten (Oberflaechenbit 0x20). */
void kmySetStripNoShadow(int on);
/* Debug A/B override: 0 = per-surface (correct), 1 = force bilinear
 * (pre-(51) behaviour), 2 = force point sampling. */
void kmySaveScreenshotNumbered(void);
void kmySetFilterOverride(int mode);
int  kmyGetFilterOverride(void);
int  kmChangeStripTextureSurface(uint32_t *desc, int flag, uint32_t *buf);

// --- Flow control ---
int  kmiFLWCTRLCheckTimeOut(int t);
int  kmiFLWCTRLFindTailQueue(int q);
int  kmiFLWCTRLFindVacantQueue(void);
int  kmiFLWCTRLGetFBLockStatus(int idx);
int  kmiFLWCTRLLockNBuf(int n, int *out);
int  kmiGetITPCurrent(void);
void kmiInitVertexBufferDesc(void *desc);
void kmiSetupRender(int mode);

// --- Texture manager ---
uint32_t kmyTextureLoadFromAhf(const char *ahf_path);
void     kmyBindTextureVRAM(uint32_t vram_addr);
/* Returns 1 if the texture at vram_addr has an alpha channel (ARGB1555 or ARGB4444) */
int      kmyTextureHasAlpha(uint32_t vram_addr);
/* Returns 1 if the texture uses 1-bit punch-through alpha (ARGB1555); use CTX_PUNCHTHROUGH */
int      kmyTextureIsPunchThrough(uint32_t vram_addr);

// --- Texture cache introspection ---
int      kmyGetCachedTextureCount(void);
uint32_t kmyGetCachedTextureVRAM(int index);
void     kmyTextureCacheClear(void);

// --- Render context ---
int      kmyGetRenderContext(void);

// --- Window ---
void     kmySetWindowTitle(const char *title);
void     kmySetInitialWindowSize(int w, int h);  /* call before kmyInitializeDriver */

// --- Render contexts ---
enum {
    HH_CTX_LIST = 0,
    HH_CTX_OPAQUE0,
    HH_CTX_OPAQUE1,
    HH_CTX_OPAQUE2,
    HH_CTX_TRANS0,
    HH_CTX_TRANS1,
    HH_CTX_TRANS2,
    HH_CTX_PUNCHTHROUGH,
    HH_CTX_SHADOW,
    HH_CTX_COUNT
};

void kmySetRenderContext(int ctx);
void kmySetContextProjection(int ctx, const float *matrix);

// Post-render hook — called after context flush, before swap (for debug overlays etc.)
void kmySetPostRenderHook(void (*hook)(void));
/* (1449) called once per frame between the opaque/punch-through and the translucent lists */
void kmySetPreTranslucentHook(void (*hook)(void));
/* (1137) the night goggles (DAT_8c147b54): the DC masks every model / strip
 * vertex colour with 0xff00ff00 -- only green survives (0x8c0c48c2,
 * 0x8c0c53b0, 0x8c0f1ab0, the decals 0x8c0549e8).  The port masks the
 * 3D contexts' colour writes to green; the 2D list stays as it is. */
void kmySetNightVision(int on);
int  kmyNightVision(void);

/* (924) Der allererste Haken nach den 3D-Kontexten, VOR dem Post-Render-
 * Haken und allen 2D-Schichten: fuer Vollbildflaechen, die der DC im
 * Welt-Bilddurchgang (FUN_8c04dc12) zeichnet, also unter dem HUD. */
void kmySetSceneOverlayHook(void (*hook)(void));

/* Second per-frame hook, run immediately after the post-render hook above.
 * The post-render slot is a single pointer already taken by game_main.c;
 * this one lets an independent module (src/ui_text.c) draw a 2D overlay
 * without that file having to know about it. */
void kmySetOverlayHook(void (*hook)(void));

/* Additional overlay hooks, run in registration order after the one above.
 * Use this rather than kmySetOverlayHook when a second 2D module needs to
 * draw -- the setter is a single slot and would silently displace whoever
 * claimed it first. Registering the same hook twice is a no-op. */
void kmyAddOverlayHook(void (*hook)(void));

/* The LAST hook of the frame, run after every kmyAddOverlayHook() above and
 * immediately before the deferred screenshot capture.
 *
 * This exists because "draw over everything else" is a real ordering
 * requirement, not a registration accident. The DC's own frame proves it:
 * FUN_8c04ddb4 -- the 2D pass -- calls the radar (FUN_8c0b2758), then the
 * rest of the HUD block, then FUN_8c0e9fe0, and only then FUN_8c0701e0, the
 * screen fade. A fade-out on the DC covers the HUD.
 *
 * On this port the extra-overlay hooks register lazily from whichever ASB API
 * a script happens to call first, so the fade's position in that list was
 * accidental -- it landed before the radar or after it depending on the
 * level. This slot removes the question. */
void kmySetTopOverlayHook(void (*hook)(void));

/* (448) Das SPIEL-HUD waehrend einer Cutscene stummschalten.
 *
 * Die Konsole macht das ueber eine Prioritaetsschwelle: `FUN_8c04ad62` setzt
 * beim Betreten `_DAT_8c2ce854 = 4` und beim Verlassen wieder `0`, und der
 * 2D-Zeichner (`FUN_8c0d2a70`) laesst alles aus, dessen eigene Prioritaet
 * (`+0x4a`) darunter liegt. Dieser Port hat keine Prioritaeten je Widget,
 * also steht hier ein Schalter, und jedes HUD-Modul, das die DC in dieser
 * Lage ausblendet, fragt ihn selbst ab. Untertitel (`ui_text`) und Blenden
 * (`screen_fade`) fragen ihn ABSICHTLICH nicht: die Konsole schaltet die
 * Textschicht beim Betreten sogar erst ein (`FUN_8c0e3dd8`) und blendet um
 * die Szene herum. */
void kmySetOverlaySuppress(int on);
int  kmyOverlaySuppressed(void);

// --- Debug / HUD text ---
// Draws one printf-style line in screen pixels (top-left origin, matches
// CTX_LIST's ortho convention) using a built-in 5x7 bitmap font. Uppercase
// letters, digits, and common punctuation only — lowercase input is folded
// to uppercase for lookup; unsupported glyphs are skipped (cursor still
// advances). Self-contained: pushes/restores GL matrix + state, safe to
// call any number of times from a post-render hook.
void kmyDrawText(float x, float y, float scale,
                  uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                  const char *fmt, ...);

// Frame stats, valid for the frame just rendered when read from a
// post-render hook (reset at the top of the next kmRender call). Counts
// only strips flushed through the kamui2 render-context pipeline — ad-hoc
// immediate-mode drawing done directly in game code (markers, bone
// overlay, this HUD text itself) isn't included.
int kmyGetFPS(void);
int kmyGetDrawCallCount(void);
int kmyGetTriCount(void);

// --- Utility ---
int  kmuCalculateKamuiWorkareaSize(int mode);

// --- Screenshot ---
void kmySaveScreenshot(const char *path);

#endif
