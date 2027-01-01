/* ui_text.c — on-screen subtitles and message boxes. See ui_text.h. */

#include "ui_text.h"
#include "game_mode.h"
#include "counter_widget.h"
#include "font2d.h"
#include "paths.h"
#include "asset_index.h"
#include "locale.h"
#include "txt_loader.h"
#include "ahf_manager.h"
#include "kamui2.h"
#include "asb_level.h"

#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"
#include "letterbox.h"
#include "redfight.h"
#include "ship_puzzle.h"
#include "safe_puzzle.h"

#define UI_TEXT_MAX 512

/* (1744) Subtitles are set in Font_Big: FUN_8c0e3dd8 copies that name
 * (0x8c13f9e8) into the sticky font buffer when a track starts, and no
 * subtitle file names another font.  The port had FONT_ESTILE, a third wider:
 * long German lines ran off both sides of the screen. */
static Font2DFont g_font_small;     /* subtitles   -- Font_Big */
static Font2DFont g_font_msg;       /* message box — DC uses Font_Estile    */
static int        g_small_ok = 0;
static int        g_msg_ok   = 0;
static int        g_installed = 0;

static char g_subtitle[UI_TEXT_MAX];
static int  g_subtitles_enabled = 1;   /* DC boots with subtitles on */

/* Active timed subtitle track -- see ui_text.h. Mirrors the DC's pair of
 * globals: the track pointer (DAT_8c151e10) and the start timestamp
 * (_DAT_8c2d345c) that FUN_8c0e3dd8 samples when playback begins. */
static const TxtSubtitleTrack *g_track       = NULL;
static uint32_t                g_track_start = 0;

static char g_msgbox_font[64];   /* DC: the 0x20-byte name buffer at 0x8c25abb4 */
static char g_msgbox_body[UI_TEXT_MAX];
static int  g_msgbox_active = 0;
/* (852) FUN_8c0a8600: prev = get_mode(); set_mode(10); ...; set_mode(prev).
 * (853) ueber den Modusstapel (game_mode.h); 0 = die Box ist zu. */
static int  g_msgbox_mode_handle = 0;
static void msgbox_mode_enter(void)
{
    if (g_msgbox_mode_handle) return;
    int prev = game_mode_get();
    g_msgbox_mode_handle = game_mode_push(10);
    fprintf(stderr, "[msgbox] Modus %d -> 10 (Bild %u)\n", prev, kmyGetFrameCount());
}
static void msgbox_close(void)
{
    g_msgbox_active = 0;
    if (g_msgbox_mode_handle) {
        game_mode_pop(g_msgbox_mode_handle);
        g_msgbox_mode_handle = 0;
        fprintf(stderr, "[msgbox] zu, Modus %d (Bild %u)\n", game_mode_get(), kmyGetFrameCount());
    }
}

/* The typewriter reveal counter, DC `_DAT_8c25ac54`.  Ground truth is
 * `FUN_8c0a8740`, the mode-10 per-frame callback `FUN_8c0a8600` installs:
 *
 *   if (input(pad, 2)) {                       // 0x8c0a8750..0x8c0a875a
 *       len = strlen(text);
 *       if (_DAT_8c25ac54 >= len) return 0;    // -> the blocking loop ends
 *       _DAT_8c25ac54 = len;                   // first press: reveal it all
 *   }
 *   ...
 *   if (_DAT_8c25ac54 < strlen(text))          // 0x8c0a8804..0x8c0a8810
 *       _DAT_8c25ac54 += 2;                    // TWO characters per frame
 *
 * So one press completes the line, the next dismisses it, and nothing else
 * ends the box.  `FUN_8c0a8600` zeroes the counter at 0x8c0a8702 right before
 * entering the loop, which is why it is reset in show_message_box() here.
 *
 * Kept as a float only so the rate survives a frame cap other than the DC's
 * 30 fps; the integer it feeds is the DC's own counter. */
static float g_msgbox_reveal   = 0.0f;
static int   g_msgbox_prev_btn = 0;
static int   g_msgbox_frames   = 0;
static long  g_msgbox_auto     = -1;   /* HH_MSGBOX_AUTO, see below */

/* Expand the escape sequences the DC's message-box path handles
 * (`FUN_8c0a8600` expands \n, \t and \\ before staging the text). Subtitles
 * go through a different, non-expanding path on the DC, so this is applied
 * only where the DC applies it. */
static void expand_escapes(const char *in, char *out, int out_size)
{
    int o = 0;
    for (const char *p = in; *p && o < out_size - 1; p++) {
        if (*p != '\\') { out[o++] = *p; continue; }
        p++;
        if (!*p) break;
        switch (*p) {
        case 'n': out[o++] = '\n'; break;
        case 't': out[o++] = '\t'; break;
        case '\\': out[o++] = '\\'; break;
        default:  out[o++] = *p;   break;
        }
    }
    out[o] = '\0';
}

/* Where the shipped font atlases live on disk. The fonts are NOT bundled into
 * per-level archives -- they sit in HEADHUNTER.AHF, which is not the archive
 * open during a level -- so an AHF-only lookup finds nothing once a level is
 * loaded.
 *
 * The two hardcoded directories that used to be here are now the asset roots
 * crossed with `font_subdir` (paths.c), so a relocated data set only has to be
 * configured once instead of once per consumer. */

/* Resolve a font by basename: the current AHF first (so a level that does
 * bundle its own font wins), then the extracted assets tree. */
static int load_font(const char *basename, Font2DFont *out)
{
    char want[128];
    snprintf(want, sizeof(want), "%s.pvr", basename);
    int wlen = (int)strlen(want);

    const char *found = NULL;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen >= wlen && strcasecmp(p + plen - wlen, want) == 0) { found = p; break; }
    }
    if (found && game_ahf_find_entry(found)) {
        const void *data = game_ahf_entry_data();
        int          len = game_ahf_entry_size();
        if (data && len > 0 &&
            font2d_load_from_memory((const unsigned char *)data, len,
                                    basename, NULL, out) == 0)
            return 0;
    }

    for (int i = 0; i < paths_font_dir_count(); i++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.PVR", paths_font_dir(i), basename);
        if (font2d_load(path, out) == 0) return 0;
    }

    /* Last resort: the whole extracted tree, by basename. The configured font
     * directories only cover HEADHUNTER\TEXTURE\FONTS; a font named by a
     * script mid-level can live anywhere (FONT_ESTILEEX2.PVR, for one, sits
     * under S37_39_MALL_SHOP\TEXTURE\INTERFACE\ELEVATOR). This is what
     * makes API[351]'s `font_big` resolve -- FONT_BIG.PVR does ship, it just
     * is not in the archive that happens to be open. See asset_index.h. */
    {
        char want[256], disk[1024];
        snprintf(want, sizeof(want), "HEADHUNTER\\TEXTURE\\FONTS\\%s.PVR", basename);
        if (asset_index_find(want, disk, sizeof(disk)) &&
            font2d_load(disk, out) == 0)
            return 0;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Screen-text stack (API[287]) -- see ui_text.h                        */
/* ------------------------------------------------------------------ */

#define UI_SCREEN_SLOTS 64          /* the DC's per-bank slot count       */
#define UI_SCREEN_TEXT  128         /* DC record field is 0x80 bytes      */
#define UI_SCREEN_FONT  64          /* DC record field is 0x20 bytes      */
/* (2056) every font name of the disc fits.  With 8 the race plus its menus
 * filled the cache for good and font_menu came back empty: the licence
 * page lost its C B A AAA and 1..4. */
#define UI_FONT_CACHE   40

typedef struct {
    int          active;
    char         font[UI_SCREEN_FONT];
    int          x, y;
    unsigned int argb;
    int          frames;            /* <= 0 never expires */
    unsigned int born;              /* (1001) Bild, in dem der Satz kam */
    char         text[UI_SCREEN_TEXT];
} UiScreenText;

static UiScreenText g_screen[UI_SCREEN_SLOTS];

/* Fonts arrive by name and vary per record, so they are cached rather than
 * loaded once at init like the subtitle pair. A failed load is remembered as
 * a negative entry so a missing atlas is not retried every frame. */
static struct { char name[UI_SCREEN_FONT]; Font2DFont f; int ok; } g_fc[UI_FONT_CACHE];
static int g_fc_n = 0;

static const Font2DFont *screen_font(const char *name)
{
    if (!name || !*name) return NULL;
    for (int i = 0; i < g_fc_n; i++)
        if (strcasecmp(g_fc[i].name, name) == 0)
            return g_fc[i].ok ? &g_fc[i].f : NULL;

    static int cap = 0;                 /* HH_FONT_CACHE_OLD=1 = 8 fonts */
    if (!cap) { const char *e = getenv("HH_FONT_CACHE_OLD"); cap = e && e[0] == '1' ? 8 : UI_FONT_CACHE; }
    if (g_fc_n >= cap) {
        static int said = 0;
        if (!said) { said = 1; fprintf(stderr, "[ui_text] font cache full (%d): '%s' not drawn\n", cap, name); }
        return NULL;
    }
    int i = g_fc_n++;
    snprintf(g_fc[i].name, sizeof(g_fc[i].name), "%s", name);
    g_fc[i].ok = (load_font(name, &g_fc[i].f) == 0);
    if (!g_fc[i].ok)
        fprintf(stderr, "[ui_text] screen text: no atlas for font '%s'\n", name);
    return g_fc[i].ok ? &g_fc[i].f : NULL;
}


void ui_text_push_screen_text(const char *font, int x, int y,
                              unsigned int argb, int frames, const char *text)
{
    if (!text || !*text) return;

    /* First few only -- scripts can push per-frame, and this runs under the
     * whole-archive regression sweep. Enough to tell "the path fired" from
     * "the path is unreachable", which is what it was added for. */
    static int logged = 0;
    if (logged < 8) {
        logged++;
        printf("[ui_text] screen text %d: font='%s' at (%d,%d) frames=%d \"%s\"\n",
               logged, font ? font : "", x, y, frames, text);
    }

    for (int i = 0; i < UI_SCREEN_SLOTS; i++) {
        if (g_screen[i].active) continue;
        g_screen[i].active = 1;
        g_screen[i].x = x;
        g_screen[i].y = y;
        g_screen[i].argb = argb;
        g_screen[i].frames = frames;
        g_screen[i].born = (unsigned)kmyGetFrameCount();
        snprintf(g_screen[i].font, sizeof(g_screen[i].font), "%s", font ? font : "");
        snprintf(g_screen[i].text, sizeof(g_screen[i].text), "%s", text);
        return;
    }
    /* The DC silently drops the record when all slots are taken (its
     * allocator just falls out of the scan loop); same here. */
}

void ui_text_clear_screen_text(void)
{
    for (int i = 0; i < UI_SCREEN_SLOTS; i++) g_screen[i].active = 0;
}

static void draw_screen_text(int vw, int vh)
{
    /* DC coordinates are 640x480 screen pixels. */
    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    static int per_frame = -1;
    if (per_frame < 0) per_frame = getenv("HH_SCREEN_TEXT_PER_FRAME") ? 1 : 0;
    int steps = asb_logic_steps();
    unsigned int now = (unsigned)kmyGetFrameCount();

    for (int i = 0; i < UI_SCREEN_SLOTS; i++) {
        if (!g_screen[i].active) continue;

        /* (1001) Die Lebensdauer zaehlt DC-Bilder, und ein DC-Bild ist hier
         * ein LOGIKtakt (fps >> 1): bei 60 Bildern/s schob 5060HZ.ASB seinen
         * Countdown (frames = 1) nur jedes zweite Bild nach, und der Satz
         * lebte ein Bild -- die Zahl flackerte und fehlte auf jedem Foto.
         * Jetzt altert ein Satz erst in den Takten NACH seinem Eintrag, vor
         * dem Zeichnen; frames = N bleibt N Takte stehen.
         * HH_SCREEN_TEXT_PER_FRAME=1 = alter Weg (je Bild, nach dem Zeichnen). */
        if (!per_frame && g_screen[i].frames > 0 && steps > 0 && g_screen[i].born != now) {
            g_screen[i].frames -= steps;
            if (g_screen[i].frames <= 0) { g_screen[i].active = 0; continue; }
        }
        const Font2DFont *f = screen_font(g_screen[i].font);
        if (f) {
            unsigned int c = g_screen[i].argb;
            font2d_draw(f, hox + (float)g_screen[i].x * sx, hoy + (float)g_screen[i].y * sy, sy,
                        (unsigned char)((c >> 16) & 0xff),
                        (unsigned char)((c >>  8) & 0xff),
                        (unsigned char)( c        & 0xff),
                        (unsigned char)((c >> 24) & 0xff),
                        g_screen[i].text);
        }

        /* Retire on the same rule as FUN_8c0e9fe0: count down only while the
         * field is strictly positive, and clear the slot when it hits 0. A
         * record with a missing font still ages out, so a bad font name
         * cannot wedge a slot forever. */
        if (per_frame && g_screen[i].frames > 0 && --g_screen[i].frames == 0)
            g_screen[i].active = 0;
    }
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

/* Draw one line centred horizontally at screen y. */
static void draw_centred(const Font2DFont *f, float y, float scale,
                         unsigned char r, unsigned char g, unsigned char b,
                         const char *text)
{
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float w = font2d_text_width(f, text, scale);
    font2d_draw(f, ((float)vw - w) * 0.5f, y, scale, r, g, b, 255, text);
}

/* Timed subtitle track (FUN_8c0e4006 + FUN_8c0e3e74).
 *
 * The DC's layout constants are literal in FUN_8c0e3e74 and reproduced here
 * in its 640x480 space, then scaled to the current display region: lines are
 * 0x1c (28) px apart, the LAST line sits at y = 0x19a (410), and each line is
 * centred on x = 0x140 (320) by measuring it first and starting at
 * 320 - width/2. Colour and font are STICKY globals on the DC
 * (DAT_8c151e18 / the Font_Big name buffer): a cue that carries neither keeps
 * whatever the previous one set, which is why they are hoisted out of the
 * loop here too. */
/* Subtitle box origin in the DC's 640x480 screen space -- see ui_text.h.
 * Nothing on the DC moves it (1727): API[254]/[255] place the hero.  The
 * target/ease half only serves HH_API254_OLD=1. */
static float g_sub_org[2]    = { 320.0f, 410.0f };
static float g_sub_target[2] = { 320.0f, 410.0f };

void ui_text_set_subtitle_origin(float x, float y, int ease)
{
    g_sub_target[0] = x;
    g_sub_target[1] = y;
    if (!ease) { g_sub_org[0] = x; g_sub_org[1] = y; }
}

void ui_text_reset_subtitle_origin(void)
{
    g_sub_org[0] = g_sub_target[0] = 320.0f;
    g_sub_org[1] = g_sub_target[1] = 410.0f;
}

/* (1477) The subtitle clock.  The DC runs it off the hardware timer
 * (FUN_8c0e4006: _syTmrGetCount, (1472)), so normal play uses wall time.
 * Under HH_FIXED_DT every other clock is game time, and a wall-clock
 * subtitle made headless captures depend on machine load (the S22_GS radio
 * line in tools/refshots.py): there, count displayed frames instead. */
static uint32_t sub_clock_ms(void)
{
    static int fixed = -1;
    if (fixed < 0) { const char *e = getenv("HH_FIXED_DT"); fixed = (e && atoi(e) > 0) ? atoi(e) : 0; }
    if (fixed) return (uint32_t)((unsigned long long)kmyGetFrameCount() * 1000ull / (unsigned)fixed);
    return SDL_GetTicks();
}

static void draw_subtitle_track(int vw, int vh)
{
    if (!g_track || !g_subtitles_enabled) return;

    /* The ease step, run here rather than in a tick function so it only costs
     * anything while a track is actually on screen. */
    for (int a = 0; a < 2; a++)
        g_sub_org[a] += (g_sub_target[a] - g_sub_org[a]) * 0.25f;

    int elapsed = (int)((sub_clock_ms() - g_track_start) / 1000u);
    int first = 0, lines = 0;
    int r = txt_subtitle_at(g_track, elapsed, &first, &lines);
    if (r < 0) { g_track = NULL; return; }   /* FUN_8c0e3fb8 */
    if (r == 0) return;
    {   /* (2076) HH_SUB_TRACE=1: each new line with its clock and the wall time */
        static int tr = -1, was = -1; static const void *wt;
        if (tr < 0) tr = getenv("HH_SUB_TRACE") ? 1 : 0;
        if (tr && (first != was || wt != g_track)) {
            was = first; wt = g_track;
            fprintf(stderr, "[untertitel] %.2f s (Programmzeit %.2f s): Zeile %d '%s'\n", (sub_clock_ms() - g_track_start) / 1000.0, SDL_GetTicks() / 1000.0, first, g_track->cues[first].text);
        }
    }

    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);

    /* DC defaults, set by FUN_8c0e3dd8 at playback start. */
    const Font2DFont *font = g_small_ok ? &g_font_small : NULL;
    uint32_t argb = 0xffffffffu;

    for (int l = 0; l < lines; l++) {
        int start = 0, n = 0;
        if (!txt_subtitle_line(g_track, first, l, &start, &n)) break;

        float width = 0.0f;
        const Font2DFont *lf = font;
        for (int i = start; i < start + n; i++) {
            if (g_track->cues[i].font) {
                const Font2DFont *f = screen_font(g_track->cues[i].font);
                if (f) lf = f;
            }
            if (lf) width += font2d_text_width(lf, g_track->cues[i].text, sy);
        }

        float x = hox + g_sub_org[0] * sx - width * 0.5f;
        float y = hoy + (g_sub_org[1] - (float)(lines - l - 1) * 28.0f) * sy;

        for (int i = start; i < start + n; i++) {
            if (g_track->cues[i].font) {
                const Font2DFont *f = screen_font(g_track->cues[i].font);
                if (f) font = f;
            }
            if (g_track->cues[i].argb) argb = g_track->cues[i].argb;
            if (!font) continue;
            font2d_draw(font, x, y, sy,
                        (uint8_t)((argb >> 16) & 0xff),
                        (uint8_t)((argb >> 8) & 0xff),
                        (uint8_t)(argb & 0xff),
                        (uint8_t)((argb >> 24) & 0xff),
                        g_track->cues[i].text);
            x += font2d_text_width(font, g_track->cues[i].text, sy);
        }
    }
}

/* HH_TEXT_TEST=1 stages a known subtitle and forces subtitles on, so the text
 * layer can be seen headlessly at all. Everything in this file is script- or
 * cutscene-driven, so on a bare level start it draws nothing -- and "draws
 * nothing because nothing asked it to" is indistinguishable from "draws
 * nothing because it is broken" without a switch like this. Same role as
 * HH_MAP_SHOW and HH_RADAR_SHOW. Re-stages every frame rather than once, so
 * a later clear cannot be mistaken for a draw failure.
 *
 * WHAT IT FOUND, 2026-08-20/21: a defect -- but NOT in the text layer.
 *
 * With the screenshot path fixed (see kmySaveScreenshot) the map and the
 * radar both verified and the text layer did not: not one near-white pixel
 * anywhere in the frame. Everything upstream was measured and ruled out one
 * at a time -- the overlay hook runs; the atlas parses (FONT_ESTILE.PVR,
 * 256x256, cell 21x20, 122 glyphs, 10868 opaque texels); the GL texture
 * exists and is bound; font2d_draw sets up its own pixel ortho over the full
 * 1280x720 viewport; the position is on screen (x=376.6 y=648.0 scale 1.20);
 * 27 quads are emitted for 27 non-space characters with none skipped; GL
 * state at the draw is clean (cull off, scissor off, alpha test off, blend
 * SRC_ALPHA/ONE_MINUS_SRC_ALPHA, stencil off, colour mask 1111); the quad
 * coordinates and UVs are correct; ui_text_overlay IS kmyRender's single
 * g_overlay_hook, two lines before the deferred capture; re-staging every
 * frame changes nothing; and switching registration to kmyAddOverlayHook
 * changes nothing either.
 *
 * Two of those conclusions were themselves too narrow, and saying so is the
 * point of keeping this note: "an untextured magenta quad drawn from inside
 * font2d_draw never appears, so the problem is downstream of the quads" and
 * "the remaining difference is the registration path" were both read off
 * experiments whose control was missing.
 *
 * WHAT ACTUALLY SETTLED IT was an A/B with one variable: the SAME quad-
 * drawing helper called from four points in one frame -- from inside
 * ui_text_overlay, from kmyRender right after g_overlay_hook, from kmyRender
 * right after the g_extra_overlay_hooks loop, and from the end of
 * hud_radar_draw. GL state was queried at each site and was byte-identical.
 * The first two never landed; the last two always did. So the discriminator
 * was neither the hook slot nor anything about text: it was simply BEFORE
 * versus AFTER the extra-overlay loop -- something in that loop was painting
 * over the whole frame.
 *
 * It was screen_fade_overlay, and the cause was a single inverted sign in
 * screen_fade.c: style 0 was implemented as "ramp alpha up to opaque" when
 * FUN_8c070114 ramps it DOWN to transparent. A level script opens with
 * API[4](0x00000000, 20) -- fade in from black -- so the port faded TO opaque
 * black and, with nothing to fade back, repainted the entire framebuffer
 * black every frame for the rest of the run. The world, the subtitles and the
 * message box were all drawn correctly and then buried; only the two overlays
 * registered after the fade (radar, map) survived, which is exactly what
 * every screenshot had been showing. See screen_fade.c for the ground truth.
 *
 * FIXED. The subtitle, the message box and the world all render.
 *
 * The side observation from probing held up and has been fixed too: the
 * message box was drawing the literal string `font_big` as a title. That
 * argument is the FONT NAME, not a title -- see ui_text_show_message_box(). */

static int g_text_test;   /* (1681) HH_TEXT_TEST zeigt die Zeile weiter */
static void ui_text_selftest_stage(void)
{
    static int off = 0;
    if (off) return;
    const char *e = getenv("HH_TEXT_TEST");
    if (!e || e[0] != '1') { off = 1; return; }
    g_subtitles_enabled = 1;
    g_text_test = 1;
    snprintf(g_subtitle, sizeof(g_subtitle), "%s", "HEADHUNTER TEXT LAYER TEST 0123");
}

static void (*g_underlay)(void);
void ui_text_set_underlay(void (*fn)(void)) { g_underlay = fn; }
/* (1001) Weitere Unterlagen in Anmeldereihenfolge -- die Bildschirmaufsaetze
 * (ui_marker.c): der DC zeichnet sie im 2D-Durchgang FUN_8c04dc12
 * (FUN_8c0c36b4 bei 0x8c04dcec), den Bildschirmtext erst danach in
 * FUN_8c04ddb4 (FUN_8c0e9fe0 bei 0x8c04de5c). */
static void (*g_underlays[4])(void);
void ui_text_add_underlay(void (*fn)(void))
{
    for (int i = 0; i < 4; i++) if (g_underlays[i] == fn) return;
    for (int i = 0; i < 4; i++) if (!g_underlays[i]) { g_underlays[i] = fn; return; }
}
int ui_text_installed(void) { return g_installed; }

static void ui_text_overlay(void)
{
    ui_text_selftest_stage();
    for (int i = 0; i < 4; i++) if (g_underlays[i]) g_underlays[i]();   /* (1001) */
    redfight_draw();                /* (1740) the model pass, under the bars */
    ship_puzzle_draw();             /* (1745) */
    safe_puzzle_draw();             /* (1746) */
    letterbox_draw();               /* (1699) end of FUN_8c04dc12, before the text */
    if (g_underlay) g_underlay();   /* (864) */

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    draw_subtitle_track(vw, vh);

    /* (1681) Die Zeile aus API[237] ist der ORTSNAME des Levels, und das
     * ROM zeichnet ihn nur im LADEBILDSCHIRM: FUN_8c08e9b2 laeuft nur,
     * solange DAT_8c14dadc steht (das Intermission-Bild), und FUN_8c08ec7a
     * loescht _DAT_8c2461c0 beim Abschalten.  Im Spiel steht er nicht
     * (Nutzer-Video 2026-12-14: waehrend des Funkspruchs kein Ortsname).
     * Der Port hat keinen Ladebildschirm (todo 775); der Text bleibt
     * gespeichert fuer Pausenmenue und Spielstand.  HH_LEVEL_CAPTION=1 =
     * alt (im Spiel unten mittig). */
    static int caption_old = -1;
    if (caption_old < 0) { const char *e = getenv("HH_LEVEL_CAPTION"); caption_old = (e && e[0] == '1'); }
    if ((caption_old || g_text_test) && g_small_ok && g_subtitles_enabled && g_subtitle[0]) {
        /* Fixed lower-centre position, matching the DC's own fixed-position
         * subtitle renderer. Scale is chosen so a 256px-wide atlas font reads
         * at 640x480 and above rather than being pinned to the DC's exact
         * pixel metrics, which were not recovered. */
        float scale = (float)vh / 480.0f * 0.8f;
        draw_centred(&g_font_small, (float)vh - 60.0f * scale, scale,
                     255, 255, 255, g_subtitle);
    }

    if (g_msgbox_active) ui_text_msgbox_tick();

    if (g_msg_ok && g_msgbox_active) {
        /* The first argument is the FONT, not a title -- see
         * ui_text_show_message_box(). Fall back to the built-in message font
         * when the named atlas is missing. */
        const Font2DFont *mf = g_msgbox_font[0] ? screen_font(g_msgbox_font) : NULL;
        if (!mf) mf = &g_font_msg;
        float scale = (float)vh / 480.0f;
        float y = (float)vh * 0.35f;
        float step = (float)mf->cell_h * scale * 1.2f;
        {   /* (1411) FUN_8c0a8740 (0x8c0a87e2..0x8c0a8902): Hoehe = Zeilen x
             * Zellhoehe der Schrift (FUN_8c0e9c08, font+0x212a), erste Zeile bei
             * y = 448 - Hoehe, je Zeile +28, x mittig -- UNTEN im Bild, keine
             * Flaeche darunter. Der Port stand bei 35 % ueber der Szene.
             * HH_MSGBOX_POS_OLD=1 = alt. */
            static int pos_old = -1;
            if (pos_old < 0) { const char *e = getenv("HH_MSGBOX_POS_OLD"); pos_old = (e && e[0] == '1'); }
            if (!pos_old) {
                int lines = 1;
                for (const char *q = g_msgbox_body; *q; q++) if (*q == '\n') lines++;
                y = (448.0f - (float)(lines * mf->cell_h)) * scale;
                step = 28.0f * scale;
            }
        }
        /* Only the revealed prefix is drawn -- the DC passes the same buffer
         * truncated at `_DAT_8c25ac54` to its own text call. */
        char shown[UI_TEXT_MAX];
        int  cut = (int)g_msgbox_reveal;
        int  len = (int)strlen(g_msgbox_body);
        if (cut > len) cut = len;
        if (cut < 0)   cut = 0;
        memcpy(shown, g_msgbox_body, (size_t)cut);
        shown[cut] = '\0';
        /* Body may carry embedded newlines from expand_escapes(). */
        const char *p = shown;
        while (*p) {
            char line[UI_TEXT_MAX];
            int  n = 0;
            while (*p && *p != '\n' && n < UI_TEXT_MAX - 1) line[n++] = *p++;
            line[n] = '\0';
            if (*p == '\n') p++;
            draw_centred(mf, y, scale, 255, 255, 255, line);
            y += step;
        }
    }

    /* (756) Das Hilfefenster liegt ueber dem uebrigen Text, so wie sein
     * Bildhaken auf der DC nach dem HUD laeuft (FUN_8c073eba(0x207, ...)). */
    draw_screen_text(vw, vh);

    /* The counter-widget text system draws last, over everything else --
     * matching the DC, where API[67]-[69] submit their glyphs through the
     * same late TA pass the HUD uses. */
    counter_widget_render();
}

/* Die Breite einer Zeile im 640x480-Raster, mit derselben Schriftauswahl
 * wie `ui_text_draw_now()`. Gebraucht wird sie, um zu pruefen, ob eine
 * Menuezeile in ihre Spalte passt -- eine Frage, die sich aus einem
 * Differenzbild nicht beantworten laesst. 0, wenn die Schrift fehlt. */
float ui_text_measure(const char *font, const char *text)
{
    const Font2DFont *f;
    if (!text || !*text) return 0.0f;
    f = screen_font(font ? font : "");
    if (!f) return 0.0f;
    return font2d_text_width(f, text, 1.0f);
}

/* Wie `ui_text_draw_now()`, aber in GERAETEPIXELN und mit eigener
 * Glyphengroesse.
 *
 * `ui_text_draw_now()` rechnet anisotrop (`x*vw/640`, `y*vh/480`) und
 * setzt die Glyphen mit `vh/480`. Fuer eine Untertitelzeile ist das
 * vertretbar; fuer etwas, das zu verhaeltnistreu gezeichneter Geometrie
 * passen muss, nicht -- und fuer eine AUSRICHTUNG erst recht nicht: die
 * gemessene Breite kommt in Atlas-Einheiten, die tatsaechlich belegte
 * Breite ist `breite * groesse`. Wer beides in verschiedenen Rastern
 * verrechnet, zieht bei 16:9 ein Drittel zu viel ab.
 *
 * Diese Fassung nimmt alles im selben Raster entgegen: Ort in
 * Geraetepixeln, Groesse als Faktor. Der Aufrufer entscheidet damit auch
 * ueber die Schriftgroesse -- `ui_text_draw_now()` konnte das nicht, und
 * genau daran hingen die beiden benannten Einschraenkungen in (586). */
/* Zeilenhoehe einer Schrift -- das Gegenstueck zu `FUN_8c0ea1f6`, das im
 * ROM das Byte bei `+0x212a` des 0x2130-Byte-Laufzeitsatzes liefert. Hier
 * ist es `cell_h` des Atlas; DASSELBE ist es nur, wenn Rasterzelle und
 * DC-Zeilenhoehe uebereinstimmen -- gemessen ist das nicht, und wo es
 * darauf ankommt, steht es dabei. */
float ui_text_line_height(const char *font)
{
    const Font2DFont *f = screen_font(font ? font : "");
    return f ? (float)f->cell_h : 0.0f;
}

void ui_text_draw_scaled(const char *font, float px, float py, float scale,
                         unsigned int argb, const char *text)
{
    const Font2DFont *f;
    if (!text || !*text) return;
    f = screen_font(font ? font : "");
    if (!f) return;
    font2d_draw(f, px, py, scale,
                (unsigned char)((argb >> 16) & 0xff),
                (unsigned char)((argb >>  8) & 0xff),
                (unsigned char)( argb        & 0xff),
                (unsigned char)((argb >> 24) & 0xff),
                text);
}

void ui_text_draw_now(const char *font, int x, int y,
                      unsigned int argb, const char *text)
{
    if (!text || !*text) return;
    const Font2DFont *f = screen_font(font ? font : "");
    if (!f) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);

    font2d_draw(f, hox + (float)x * sx, hoy + (float)y * sy, sy,
                (unsigned char)((argb >> 16) & 0xff),
                (unsigned char)((argb >>  8) & 0xff),
                (unsigned char)( argb        & 0xff),
                (unsigned char)((argb >> 24) & 0xff),
                text);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

/* (756) Das Hilfefenster (leila_help.c) haengt an seinem EIGENEN
 * Overlay-Haken, so wie die DC ihren Zeichner erst beim Anzeigen einhaengt
 * (FUN_8c073eba(0x207, ...)). Es braucht dafuer nur den Schriftzugang dieser
 * Datei -- die Atlanten werden bei Bedarf geladen, unabhaengig von
 * ui_text_init(). */
const Font2DFont *ui_text_font(const char *name)
{
    return screen_font(name);
}

void ui_text_init(void)
{
    if (!g_small_ok) {
        const char *e = getenv("HH_SUBTITLE_ESTILE");   /* (1744) =1: the old font */
        const char *fn = (e && e[0] == '1') ? "FONT_ESTILE" : "FONT_BIG";
        if (load_font(fn, &g_font_small) == 0 || load_font("FONT_ESTILE", &g_font_small) == 0) g_small_ok = 1;
    }
    if (!g_msg_ok   && load_font("FONT_ESTILE",      &g_font_msg)   == 0) g_msg_ok   = 1;

    if (!g_installed) {
        kmySetOverlayHook(ui_text_overlay);
        g_installed = 1;
    }
    if (!g_small_ok && !g_msg_ok)
        fprintf(stderr, "[ui_text] no font atlas found in the current archive; "
                        "text will not draw\n");
}

void ui_text_shutdown(void)
{
    if (g_installed) { kmySetOverlayHook(NULL); g_installed = 0; }
    if (g_small_ok) { font2d_free(&g_font_small); g_small_ok = 0; }
    if (g_msg_ok)   { font2d_free(&g_font_msg);   g_msg_ok   = 0; }
    for (int i = 0; i < g_fc_n; i++)
        if (g_fc[i].ok) font2d_free(&g_fc[i].f);
    g_fc_n = 0;
    ui_text_clear_screen_text();
    g_subtitle[0] = '\0';
    msgbox_close();
    g_track = NULL;
}

const char *ui_text_subtitle(void) { return g_subtitle; }

void ui_text_set_subtitle(const char *key)
{
    if (!key || !*key) { g_subtitle[0] = '\0'; return; }
    snprintf(g_subtitle, sizeof(g_subtitle), "%s", locale_get(key));
}

void ui_text_set_subtitles_enabled(int enabled) { g_subtitles_enabled = enabled ? 1 : 0; }
int  ui_text_subtitles_enabled(void)            { return g_subtitles_enabled; }

void ui_text_play_subtitle_track(const struct TxtSubtitleTrack *track)
{
    /* (1910) S01_04_MOVIE plays L.E.I.L.A.'s lines without any call that hangs
     * the text layer in, and they stayed invisible.  HH_SUB_INIT_OLD=1 = alt. */
    if (!g_installed && !getenv("HH_SUB_INIT_OLD")) ui_text_init();
    g_track = (const TxtSubtitleTrack *)track;
    /* FUN_8c0e3dd8 samples the timer here, not at load time -- the clock runs
     * from activation, which is why the same track can be replayed. */
    g_track_start = sub_clock_ms();
}

static const TxtSubtitleTrack *g_track_armed;   /* (2076) G_8c151e10 before G_8c151e14 is raised */
void ui_text_stop_subtitle_track(void) { g_track = NULL; g_track_armed = NULL; }
void ui_text_arm_subtitle_track(const struct TxtSubtitleTrack *track)
{
    /* HH_SUB_ARM_OLD=1 = alt: the clock ran from API[598] on, so every line of
     * a scene came 20 ticks early (the black pre-roll), a film's by its start-up. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_SUB_ARM_OLD"); old = e && e[0] == '1'; }
    if (old) { ui_text_play_subtitle_track(track); return; }
    g_track_armed = (const TxtSubtitleTrack *)track;
}
void ui_text_start_armed_subtitle_track(void)
{
    const TxtSubtitleTrack *t = g_track_armed;
    g_track_armed = NULL;
    if (t) ui_text_play_subtitle_track(t);
}
int  ui_text_subtitle_track_playing(void) { return g_track != NULL; }

void ui_text_show_message_box(const char *font_name, const char *body_key)
{
    /* CORRECTED 2026-08-21: the first argument is the FONT NAME, not a title.
     * The old reading ("an optional title/speaker key") was flagged as
     * unconfirmed in asb_api.c and it was wrong -- the very first frame the
     * text layer became visible showed the literal string `font_big` sitting
     * above the message as if it were content.
     *
     * Ground truth, hand-decoded from FUN_8c0a8600 (Ghidra drops the argument
     * registers of its `__slow_strcpy` call, which is why reading the C alone
     * left the parameter's role open):
     *
     *     FUN_8c0272f4:  a = pop(); b = pop(); FUN_8c0a8600(b, a);
     *     FUN_8c0a8600(param_1, param_2):
     *         text = locale_lookup(&DAT_8c14b658, param_2) ?: param_2;
     *         expand \n \t \\ into the text buffer at 0x8c25abd4;
     *         strcpy(0x8c25abb4, param_1);      <-- 8c0a86e4..8c0a86ec
     *         enter blocking mode 10.
     *
     * 0x8c25abb4 is a 0x20-byte name buffer immediately below the text
     * buffer, and the only thing param_1 is ever used for. So the call shape
     * is show_message(font_name, text_key): the SECOND popped value picks the
     * font the modal box is drawn in, exactly like API[287]'s screen-text
     * records name theirs. There is no title line at all.
     *
     * (852) MODE 10 NOW. The calling script was already held (asb_api.c,
     * 2026-08-22); what was missing is the mode switch itself. The port has
     * a mode now and its consumers read the DC's flag table: mode 10 =
     * 0x21f has no 0x20 (the enemy manager FUN_8c0582f4 stops), no 0x40
     * (the world HUD goes, indicators stay -- game_mode_flags.c) and no
     * 0x80 (no pause menu). The mode is restored on every way the box can
     * close, and only if nobody changed it meanwhile. */
    if (font_name && *font_name)
        snprintf(g_msgbox_font, sizeof(g_msgbox_font), "%s", font_name);
    else
        g_msgbox_font[0] = '\0';

    if (body_key && *body_key) {
        expand_escapes(locale_get(body_key), g_msgbox_body, sizeof(g_msgbox_body));
        g_msgbox_active = g_msgbox_body[0] ? 1 : 0;
        if (g_msgbox_active) msgbox_mode_enter();
        else msgbox_close();
        g_msgbox_reveal = 0.0f;      /* DC 0x8c0a8702: _DAT_8c25ac54 = 0 */
        g_msgbox_frames = 0;
        g_msgbox_prev_btn = 1;       /* a button already held must be released first */
    } else {
        g_msgbox_body[0] = '\0';
        msgbox_close();
    }
}

void ui_text_dismiss_message_box(void) { msgbox_close(); }
int  ui_text_message_box_active(void)  { return g_msgbox_active; }

/* Whether the player is asking the box to move on.  The DC reads one specific
 * pad entry (`FUN_8c08d890(pad, 2)`), the A button; on the keyboard RETURN and
 * E stand for it.  The hero's own input rests meanwhile, see mode_pad_filter()
 * in game_main.c. */
static int msgbox_confirm_down(void)
{
    if (g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER])
        return 1;
    if (g_input.keys[SDL_SCANCODE_E]) return 1;      /* (1959) E is the port's A: it opened the box */
    /* (1959) key 2 is A: FUN_8c08dce8 binds it to 0x65, pad bit 4.  B is
     * registered in mode 10 too (key 3) but FUN_8c0a8740 never asks for it. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_MODE_PAD_OLD"); old = e && e[0] == '1'; }
    if (g_input.gp_buttons & ((1u << 0) | (old ? 1u << 1 : 0u))) return 1;
    return 0;
}

int ui_text_msgbox_revealed(void) { return (int)g_msgbox_reveal; }
int ui_text_msgbox_length(void)   { return (int)strlen(g_msgbox_body); }

void ui_text_msgbox_tick(void)
{
    if (!g_msgbox_active) return;
    g_msgbox_frames++;

    if (g_msgbox_auto < 0) {
        const char *e = getenv("HH_MSGBOX_AUTO");
        g_msgbox_auto = (e && e[0]) ? strtol(e, NULL, 0) : 0;
        if (g_msgbox_auto < 0) g_msgbox_auto = 0;
    }

    int len = (int)strlen(g_msgbox_body);

    /* Input first, then the advance -- FUN_8c0a8740's own order. */
    int down = msgbox_confirm_down();
    if (down && !g_msgbox_prev_btn) {
        if ((int)g_msgbox_reveal >= len) { msgbox_close(); g_msgbox_prev_btn = down; return; }
        g_msgbox_reveal = (float)len;
    }
    g_msgbox_prev_btn = down;

    if ((int)g_msgbox_reveal < len)
        g_msgbox_reveal += 2.0f * (kmyGetDeltaTime() * 30.0f);
    if ((int)g_msgbox_reveal > len) g_msgbox_reveal = (float)len;

    /* PORT-ONLY, OFF BY DEFAULT.  The DC has no timeout: the box stays until
     * the player presses the button, and so does this one.  An unattended
     * headless run has no player, so a script that opens a box would block
     * for the whole run -- set HH_MSGBOX_AUTO=<frames> to close it anyway.
     * Left at 0 so the shipped behaviour stays the DC's. */
    if (g_msgbox_auto > 0 && g_msgbox_frames >= g_msgbox_auto)
        msgbox_close();
}
