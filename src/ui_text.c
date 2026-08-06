/* ui_text.c — on-screen subtitles and message boxes. See ui_text.h. */

#include "ui_text.h"
#include "font2d.h"
#include "paths.h"
#include "locale.h"
#include "ahf_manager.h"
#include "kamui2.h"

#include <GL/gl.h>
#include <stdio.h>
#include <string.h>

#define UI_TEXT_MAX 512

/* DELIBERATE FONT DIVERGENCE. The DC draws subtitles with Font_EstileSmall.
 * That atlas turns out to be ALL-CAPS -- it carries no lowercase glyphs at
 * all (9 columns, 'A' at slot 23, nothing past 'Z' but accented capitals) --
 * so routing mixed-case CSV text through it drops most of every line; the
 * first in-game capture of this module showed a subtitle rendered as two
 * stray marks. Subtitles therefore use FONT_ESTILE, which has a full
 * lowercase range, at a reduced scale. Whether the DC uppercases subtitle
 * text before drawing was not established -- if it does, switching back is a
 * one-line change plus an uppercasing pass. */
static Font2DFont g_font_small;     /* subtitles   — FONT_ESTILE, see above */
static Font2DFont g_font_msg;       /* message box — DC uses Font_Estile    */
static int        g_small_ok = 0;
static int        g_msg_ok   = 0;
static int        g_installed = 0;

static char g_subtitle[UI_TEXT_MAX];
static int  g_subtitles_enabled = 1;   /* DC boots with subtitles on */

static char g_msgbox_title[UI_TEXT_MAX];
static char g_msgbox_body[UI_TEXT_MAX];
static int  g_msgbox_active = 0;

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
    return -1;
}

/* ------------------------------------------------------------------ */
/* Screen-text stack (API[287]) -- see ui_text.h                        */
/* ------------------------------------------------------------------ */

#define UI_SCREEN_SLOTS 64          /* the DC's per-bank slot count       */
#define UI_SCREEN_TEXT  128         /* DC record field is 0x80 bytes      */
#define UI_SCREEN_FONT  64          /* DC record field is 0x20 bytes      */
#define UI_FONT_CACHE   8

typedef struct {
    int          active;
    char         font[UI_SCREEN_FONT];
    int          x, y;
    unsigned int argb;
    int          frames;            /* <= 0 never expires */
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

    if (g_fc_n >= UI_FONT_CACHE) return NULL;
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
    float sx = (float)vw / 640.0f;
    float sy = (float)vh / 480.0f;

    for (int i = 0; i < UI_SCREEN_SLOTS; i++) {
        if (!g_screen[i].active) continue;

        const Font2DFont *f = screen_font(g_screen[i].font);
        if (f) {
            unsigned int c = g_screen[i].argb;
            font2d_draw(f, (float)g_screen[i].x * sx, (float)g_screen[i].y * sy, sy,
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
        if (g_screen[i].frames > 0 && --g_screen[i].frames == 0)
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

static void ui_text_overlay(void)
{
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    if (g_small_ok && g_subtitles_enabled && g_subtitle[0]) {
        /* Fixed lower-centre position, matching the DC's own fixed-position
         * subtitle renderer. Scale is chosen so a 256px-wide atlas font reads
         * at 640x480 and above rather than being pinned to the DC's exact
         * pixel metrics, which were not recovered. */
        float scale = (float)vh / 480.0f * 0.8f;
        draw_centred(&g_font_small, (float)vh - 60.0f * scale, scale,
                     255, 255, 255, g_subtitle);
    }

    if (g_msg_ok && g_msgbox_active) {
        float scale = (float)vh / 480.0f;
        float y = (float)vh * 0.35f;
        if (g_msgbox_title[0]) {
            draw_centred(&g_font_msg, y, scale, 255, 220, 120, g_msgbox_title);
            y += (float)g_font_msg.cell_h * scale * 1.4f;
        }
        /* Body may carry embedded newlines from expand_escapes(). */
        const char *p = g_msgbox_body;
        while (*p) {
            char line[UI_TEXT_MAX];
            int  n = 0;
            while (*p && *p != '\n' && n < UI_TEXT_MAX - 1) line[n++] = *p++;
            line[n] = '\0';
            if (*p == '\n') p++;
            draw_centred(&g_font_msg, y, scale, 255, 255, 255, line);
            y += (float)g_font_msg.cell_h * scale * 1.2f;
        }
    }

    draw_screen_text(vw, vh);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void ui_text_init(void)
{
    if (!g_small_ok && load_font("FONT_ESTILE", &g_font_small) == 0) g_small_ok = 1;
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
    g_msgbox_active = 0;
}

void ui_text_set_subtitle(const char *key)
{
    if (!key || !*key) { g_subtitle[0] = '\0'; return; }
    snprintf(g_subtitle, sizeof(g_subtitle), "%s", locale_get(key));
}

void ui_text_set_subtitles_enabled(int enabled) { g_subtitles_enabled = enabled ? 1 : 0; }
int  ui_text_subtitles_enabled(void)            { return g_subtitles_enabled; }

void ui_text_show_message_box(const char *title_key, const char *body_key)
{
    /* DELIBERATELY NOT MODAL. The DC's API[351] runs a full blocking mode-10
     * loop that takes over input and stalls the caller until dismissed. This
     * port has no equivalent mode-switch mechanism, and inventing one would
     * mean guessing at how it interacts with the script VM's own yield
     * semantics -- a script that expects to resume after the box closes could
     * be left running or stalled. Showing the text non-blockingly is the
     * honest subset: the message is visible and correct, it just does not
     * pause the game. */
    if (title_key && *title_key)
        expand_escapes(locale_get(title_key), g_msgbox_title, sizeof(g_msgbox_title));
    else
        g_msgbox_title[0] = '\0';

    if (body_key && *body_key) {
        expand_escapes(locale_get(body_key), g_msgbox_body, sizeof(g_msgbox_body));
        g_msgbox_active = 1;
    } else {
        g_msgbox_body[0] = '\0';
        g_msgbox_active = g_msgbox_title[0] ? 1 : 0;
    }
}

void ui_text_dismiss_message_box(void) { g_msgbox_active = 0; }
int  ui_text_message_box_active(void)  { return g_msgbox_active; }
