/* leila_help.c -- siehe leila_help.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#include "leila_help.h"
#include "game_mode.h"
#include "indicator.h"
#include "locale.h"
#include "pause_menu.h"
#include <GL/gl.h>
#include "asb_level.h"
#include "paths.h"
#include "config.h"
#include "font2d.h"
#include "ui_text.h"
#include "kamui2.h"
#include <SDL2/SDL.h>

#define LEILA_TEXT_MAX 2048

typedef struct {
    char line[LEILA_HELP_LINES][LEILA_TEXT_MAX];
    int  filled;
} LeilaEntry;

static LeilaEntry g_help[LEILA_HELP_COUNT];
static int  g_loaded;
static int  g_selected;
static int  g_active;
static int g_mode = 0;   /* (1908) */
static int  g_hold;

int leila_help_tracing(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_LEILA_HELP_TRACE") ? 1 : 0;
    return tr;
}

/* Die Mappennamen der Platte. `locale.h` fuehrt vier Felder, hier sind es
 * fuenf Mappen -- siehe Kopf. */
static const char *lang_dir(void)
{
    static const char *n[5] = { "ENGLISH", "GERMAN", "FRENCH", "SPANISH", "ITALIAN" };
    int l = g_config.language;
    if (l < 0 || l > 4) l = 0;
    return n[l];
}

void leila_help_reset(void)
{
    memset(g_help, 0, sizeof g_help);
    g_loaded = g_selected = g_active = g_hold = 0;
}

/* FUN_8c094454: an den ersten ZWEI Zeilenumbruechen teilen, der Rest ist die
 * dritte Zeile. Das abschliessende CR der Plattendateien faellt dabei weg --
 * die DC laesst es stehen, ihr Zeichner ueberliest es; hier wuerde es als
 * Kaestchen im Atlas landen. */
static void split_three(const char *data, LeilaEntry *e)
{
    int part = 0, n = 0;
    for (const char *p = data; *p && part < LEILA_HELP_LINES; p++) {
        if (*p == '\n' && part < 2) {
            e->line[part][n] = '\0';
            part++; n = 0;
            continue;
        }
        if (*p == '\r' && (p[1] == '\n' || p[1] == '\0')) continue;
        if (n < LEILA_TEXT_MAX - 1) e->line[part][n++] = *p;
    }
    if (part < LEILA_HELP_LINES) e->line[part][n] = '\0';
    e->filled = 1;
}

static int read_whole(const char *path, char *out, int out_size)
{
    FILE *f = hh_fopen(path, "rb");
    if (!f) return 0;
    int n = (int)fread(out, 1, (size_t)out_size - 1, f);
    fclose(f);
    if (n < 0) n = 0;
    out[n] = '\0';
    return 1;
}

/* Die Dateien liegen im Korpus nur in EINEM Archiv; statt den Pfad zu raten,
 * wird jede Archivmappe jeder Asset-Wurzel durchgesehen. Das laeuft einmal. */
static int find_dir(char *out, int out_size)
{
    for (int r = 0; r < paths_asset_root_count(); r++) {
        const char *root = paths_asset_root(r);
        HhDir *d = hh_opendir(root);
        if (!d) continue;
        struct dirent *de;
        while ((de = hh_readdir(d))) {
            if (de->d_name[0] == '.') continue;
            char probe[1024];
            snprintf(probe, sizeof probe, "%s/%s/%s/%s/LEILA_HELP",
                     root, de->d_name, paths_locale_subdir(), lang_dir());
            HhDir *t = hh_opendir(probe);
            if (!t) continue;
            hh_closedir(t);
            snprintf(out, (size_t)out_size, "%s", probe);
            hh_closedir(d);
            return 1;
        }
        hh_closedir(d);
    }
    return 0;
}

int leila_help_load(void)   /* API[600] -> FUN_8c094660 */
{
    leila_help_reset();
    char dir[1024];
    if (!find_dir(dir, sizeof dir)) {
        fprintf(stderr, "[leila] keine LEILA_HELP-Mappe fuer Sprache %s gefunden\n",
                lang_dir());
        return 0;
    }
    char data[LEILA_TEXT_MAX * 2];
    for (int i = 0; i < LEILA_HELP_COUNT; i++) {
        char path[1152];
        snprintf(path, sizeof path, "%s/LEILA_HELP_%d.TXT", dir, i);
        if (!read_whole(path, data, (int)sizeof data)) continue;
        split_three(data, &g_help[i]);
        g_loaded++;
        if (leila_help_tracing())
            fprintf(stderr, "[leila] %d: \"%s\" / \"%s\" / %d Zeichen Rumpf\n",
                    i, g_help[i].line[0], g_help[i].line[1],
                    (int)strlen(g_help[i].line[2]));
    }
    fprintf(stderr, "[leila] %d von %d Hilfetexten geladen (%s, FUN_8c094660)\n",
            g_loaded, LEILA_HELP_COUNT, lang_dir());
    return g_loaded;
}

void leila_help_select(int index)   /* API[601] -> DAT_8c150e54 = n */
{
    g_selected = index;
    if (leila_help_tracing())
        fprintf(stderr, "[leila] Satz %d gewaehlt\n", index);
}

int leila_help_selected(void) { return g_selected; }
int leila_help_active(void)   { return g_active; }
int leila_help_hold_left(void) { return g_hold; }

void leila_help_show(void)   /* API[602] -> FUN_8c094700 */
{
    leila_help_install();
    if (!g_mode && !getenv("HH_HOOK_FLAGS_OLD")) g_mode = game_mode_push_hook(0x207);   /* (1908) 0x8c09471a */
    if (locale_table_row_count("STRING_COLLECTION") == 0) locale_load_from_ahf("STRING_COLLECTION");
    {   /* (1909) 0x8c09472c: FUN_8c0822cc(109, 320, 389, 0, row 58) */
        const char *t = locale_table_row("STRING_COLLECTION", 58), *e = getenv("HH_LEILA_PANEL");
        if (!(e && e[0] == '0')) indicator_show(109, 320, 389, 0, t ? t : "");
    }
    g_active = 1;
    g_hold   = LEILA_HELP_HOLD;
    fprintf(stderr, "[leila] Fenster auf, Satz %d: \"%s\" (FUN_8c094700)\n",
            g_selected, leila_help_line(g_selected, 0));
}

void leila_help_dismiss(void)   /* FUN_8c094758 */
{
    if (!g_active) return;
    if (g_mode) { game_mode_pop(g_mode); g_mode = 0; }   /* 0x8c094760 */
    indicator_hide(109, 0, 0);   /* 0x8c09476c */
    g_active = 0;
    g_hold   = 0;
    if (leila_help_tracing()) fprintf(stderr, "[leila] Fenster zu\n");
}

int leila_help_tick(int confirm)
{
    if (!g_active) return 0;
    /* FUN_8c0948d2: erst zaehlen, DANN auf den Knopf hoeren -- in dieser
     * Reihenfolge, sonst liesse sich das Fenster im ersten Bild schliessen. */
    if (g_hold > 0) { g_hold -= asb_logic_steps(); return 0; }   /* (831) DC frames */
    if (!confirm) return 0;
    leila_help_dismiss();
    return 1;
}

const char *leila_help_line(int index, int line)
{
    if (index < 0 || index >= LEILA_HELP_COUNT) return "";
    if (line  < 0 || line  >= LEILA_HELP_LINES) return "";
    return g_help[index].line[line];
}

/* Ohne Messfunktion nach Zeichenzahl -- das reicht dem Selbsttest. */
static float wrap_width(const char *t, float (*measure)(const char *, void *), void *ctx)
{
    if (measure) return measure(t, ctx);
    return (float)strlen(t) * (LEILA_HELP_WRAP / 60.0f);
}

int leila_help_wrap(const char *text, char *buf, int buf_size,
                    const char **out, int max,
                    float (*measure)(const char *, void *), void *ctx)
{
    if (!text || !buf || !out || max <= 0 || buf_size <= 1) return 0;
    snprintf(buf, (size_t)buf_size, "%s", text);
    int n = 0;
    char *p = buf;
    while (*p && n < max) {
        out[n++] = p;
        /* Ein harter Umbruch im Text schlaegt jede Breite. */
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';

        /* FUN_8c0947ce sucht die letzte Wortgrenze, an der die gemessene
         * Breite noch unter 0x1d6 liegt. Die erste Fassung hier hat statt
         * dessen WIEDERHOLT abgeschnitten und dabei jedes Mal den Text hinter
         * dem vorigen Schnitt verloren -- im Bild war es zu sehen: von
         * "...an object you want to interact with and press X." blieben
         * "...an object" und "you" uebrig, der Rest fehlte. Deshalb wird die
         * Grenze jetzt GESUCHT und erst dann EINMAL geschnitten. */
        char *split = NULL;
        if (wrap_width(p, measure, ctx) > LEILA_HELP_WRAP) {
            for (char *q = p;;) {
                char *sp = strchr(q, ' ');
                if (!sp) break;
                *sp = '\0';
                float w = wrap_width(p, measure, ctx);
                *sp = ' ';
                if (w > LEILA_HELP_WRAP) break;
                split = sp;
                q = sp + 1;
            }
            if (!split) split = strchr(p, ' ');   /* ein Wort allein ist zu breit */
        }
        if (split) {
            *split = '\0';
            p = split + 1;
        } else if (nl) {
            p = nl + 1;
        } else {
            p += strlen(p);
        }
        while (*p == ' ') p++;
    }
    if (leila_help_tracing())
        fprintf(stderr, "[leila] Umbruch: %d Zeile(n) bei Breite %.0f\n",
                n, (double)LEILA_HELP_WRAP);
    return n;
}

/* ------------------------------------------------------------------ */
/* Der Zeichner -- FUN_8c0948d2, an seinem eigenen Bildhaken            */
/* ------------------------------------------------------------------ */

/* Die DC haengt ihn erst beim Anzeigen ein (`FUN_8c073eba(0x207, ...)` in
 * FUN_8c094700) und nimmt ihn beim Schliessen wieder heraus. Hier bleibt er
 * haengen und prueft selbst, ob etwas zu zeichnen ist -- `kmyAddOverlayHook`
 * kennt keinen Gegenpart, und ein Haken, der nichts tut, kostet nichts. */
static float s_ox, s_oy;   /* (1909) the centred 640x480 raster of the menus */

/* (1909) 0x8c094978..0x8c094b86, five quads through G_8c1899f4: the panel in
 * 0x80000000 and its four 2-unit edges in 0xff000000. */
static void draw_panel(float sc)
{
    static const float q[5][4] = { { 60, 90, 580, 360 }, { 60, 90, 62, 360 }, { 578, 90, 580, 360 },
                                   { 60, 90, 580, 92 }, { 60, 358, 580, 360 } };
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_TEXTURE_2D); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_QUADS);
    for (int i = 0; i < 5; i++) {
        glColor4ub(0, 0, 0, i ? 255 : 128);
        float x0 = s_ox + q[i][0] * sc, y0 = s_oy + q[i][1] * sc, x1 = s_ox + q[i][2] * sc, y1 = s_oy + q[i][3] * sc;
        glVertex2f(x0, y0); glVertex2f(x1, y0); glVertex2f(x1, y1); glVertex2f(x0, y1);
    }
    glEnd();
    glPopAttrib();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

static float leila_measure(const char *text, void *ctx)
{
    const Font2DFont *f = (const Font2DFont *)ctx;
    return f ? font2d_text_width(f, text, 1.0f) : (float)strlen(text) * 8.0f;
}

/* (2085) `step` is the distance of the block's own rows: title and question go
 * through FUN_8c0947ce, 20 a row; the body through the text box FUN_8c0e8854
 * (85, 20 * line + 115, 555, 500; 0x8c094c58), whose row is the font's cell
 * height (+0x212a), 17 for Font_Menu. */
static int draw_block(const Font2DFont *f, const char *text,
                      unsigned int argb, int line, float sc, int step)
{
    const int first = line;
    if (!f || !text || !*text) return line;
    char buf[LEILA_TEXT_MAX];
    const char *rows[24];
    int n = leila_help_wrap(text, buf, (int)sizeof buf, rows, 24,
                            leila_measure, (void *)f);
    for (int i = 0; i < n; i++) {
        float y = (float)(first * LEILA_HELP_STEP + LEILA_HELP_Y0 + i * step);
        font2d_draw(f, s_ox + (float)LEILA_HELP_X * sc, s_oy + y * sc, sc,
                    (unsigned char)((argb >> 16) & 0xff),
                    (unsigned char)((argb >> 8) & 0xff),
                    (unsigned char)(argb & 0xff),
                    (unsigned char)((argb >> 24) & 0xff), rows[i]);
        line++;
    }
    return line;
}

/* FUN_8c0948d2s Schluss: erst der Mindestzaehler, dann EINER VON DREI
 * Knoepfen (`FUN_8c08d910(pad, 6|2|3)`). Nach (711) ist 6 = Start; 2 und 3
 * sind die zwei Bestaetigungsknoepfe, hier A/B bzw. Eingabe. */
static int confirm_down(void)
{
    if (g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER] ||
        g_input.keys[SDL_SCANCODE_SPACE])
        return 1;
    if (g_input.gp_buttons & ((1u << 0) | (1u << 1) | (1u << 6))) return 1;
    return 0;
}

static void leila_overlay(void)
{
    if (!g_active) return;
    leila_help_tick(confirm_down());
    if (!g_active) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    static int bare = -1;
    if (bare < 0) { const char *e = getenv("HH_LEILA_PANEL"); bare = e && e[0] == '0'; }
    float sc = (float)vh / 480.0f;
    s_ox = s_oy = 0.0f;
    if (!bare) pause_menu_place_text(vw, vh, 0.0f, 0.0f, PM_ALIGN_L, 0.0f, &s_ox, &s_oy, &sc);
    const Font2DFont *ft = ui_text_font(LEILA_HELP_FONT_TITLE);
    const Font2DFont *fb = ui_text_font(LEILA_HELP_FONT_BODY);
    if (!ft) ft = fb;
    if (!fb) fb = ft;
    if (!ft) return;

    if (!bare) draw_panel(sc);
    int idx = g_selected, line = 0;
    line = draw_block(ft, leila_help_line(idx, 0), LEILA_HELP_COL_TITLE, line, sc, LEILA_HELP_STEP);
    line++;                                  /* local_c = local_c + 1 */
    line = draw_block(fb, leila_help_line(idx, 1), LEILA_HELP_COL_ASK, line, sc, LEILA_HELP_STEP);
    line++;
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_LEILA_STEP_OLD"); old = e && e[0] == '1'; }
    draw_block(fb, leila_help_line(idx, 2), LEILA_HELP_COL_TITLE, line, sc, old || fb->cell_h <= 0 ? LEILA_HELP_STEP : fb->cell_h);
}

void leila_help_install(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(leila_overlay);
    ui_text_init();     /* (1909) S01_04_MOVIE calls nothing else that would */
    indicator_init();
}

/* HH_LEILA_HELP_TEST=1: den Umbruch nachrechnen. Geprueft wird nicht die
 * Zeilenzahl, sondern dass KEIN WORT VERLOREN GEHT -- genau daran ist die
 * erste Fassung gescheitert, und im Bild war es nur zu sehen, weil der Satz
 * mitten im Wort aufhoerte. */
void leila_help_selftest(void)
{
    static int done = 0;
    const char *e = getenv("HH_LEILA_HELP_TEST");
    if (done || !e || e[0] == '0') return;
    done = 1;

    const char *src = "Use the analog stick to walk up to an object you want "
                      "to interact with and press the action button now";
    char buf[LEILA_TEXT_MAX];
    const char *rows[24];
    int n = leila_help_wrap(src, buf, (int)sizeof buf, rows, 24, NULL, NULL);

    char back[LEILA_TEXT_MAX]; int k = 0;
    for (int i = 0; i < n && k < (int)sizeof back - 1; i++) {
        if (i) back[k++] = ' ';
        k += snprintf(back + k, sizeof back - (size_t)k, "%s", rows[i]);
    }
    back[k < (int)sizeof back ? k : (int)sizeof back - 1] = '\0';
    fprintf(stderr, "[leila-test] %d Zeile(n), %d -> %d Zeichen -- %s\n",
            n, (int)strlen(src), (int)strlen(back),
            strcmp(src, back) == 0 ? "nichts verloren" : "TEXT VERAENDERT");
    if (strcmp(src, back) != 0)
        fprintf(stderr, "[leila-test]   war: \"%s\"\n[leila-test]   ist: \"%s\"\n", src, back);
    for (int i = 0; i < n; i++)
        fprintf(stderr, "[leila-test]   %d: \"%s\"\n", i, rows[i]);
}
