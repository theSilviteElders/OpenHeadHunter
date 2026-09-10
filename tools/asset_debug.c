/* asset_debug -- Sichtgeraet fuer die drei Asset-Familien, die dieser Port
 * bisher nur getrennt und meist kopflos pruefen konnte: Modelle (.AOB) samt
 * ihren Animationen (.AOA/.AIA), Klaenge (.ADP) und die Filme (.4XM).
 *
 *   ./asset_debug
 *
 * Es ist ausdruecklich NICHT `headhunter`: kein Spielzustand, kein Archiv,
 * keine Szenen -- es liest die entpackten Dateien unter `assets/` direkt vom
 * Dateisystem und zeigt genau eine davon.
 *
 * Aufbau (todo_2026-10-09.md):
 *
 *   Modus 0   laedt nichts, zeigt die Modi. Umschalten mit 0/1/2/3.
 *   Modus 1   .AOB + .AOA:  SPACE = naechstes Modell, A = Animation laden,
 *             LINKS/RECHTS = Animation wechseln, L = Lichtquelle wechseln.
 *   Modus 2   .ADP:         SPACE = naechste Klangdatei.
 *   Modus 3   .4XM:         SPACE = naechste Filmdatei.
 *
 * Warum auf dem Leser aus `sdk/external/aob_viewer` und nicht auf dem des
 * Spiels: `src/aob_loader.c`'s `aob_load()` geht ausschliesslich ueber
 * `game_ahf_find_entry()`, also durch ein geoeffnetes .AHF -- es gibt dort
 * keinen Dateisystempfad (siehe `src/paths.h`, Abschnitt "THE TWO DATA
 * SOURCES"). Ein Werkzeug, das "die erste .AOB unter assets" zeigen soll,
 * braucht den freistehenden Leser.
 *
 * Der Film laeuft ueber `ffmpeg` als Unterprozess. Das Format ist RIFF-`4XM`
 * und seit Jahren in FFmpeg enthalten (libavformat/4xm.c) -- eigener
 * Dekoder waere reine Doppelarbeit. Kein Bauabhaengigkeit daraus: gerufen
 * wird das Programm, nicht die Bibliothek.
 *
 * Kopfloser Selbsttest (kein Fenster, kein GL):
 *   ./asset_debug --selftest
 * Er zaehlt die drei Korpora und laedt je das erste Stueck wirklich durch.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <math.h>
#include <errno.h>
#include <limits.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <ctype.h>

#include <SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>

#include "aob_parser.h"
#include "aob_anim.h"
#include "renderer.h"
#include "shader.h"
#include "paths.h"
#include "config.h"
#include "audio64.h"

/* `sdk/impl/audio64.c` bringt den echten .ADP-Dekoder mit und ruft dafuer die
 * Archivschicht des Spiels. Dieses Werkzeug liest nur aus dem Dateisystem,
 * also dieselben Attrappen wie in `tools/adp_walk.c`. */
int   game_ahf_find_entry(const char *p) { (void)p; return 0; }
int   game_ahf_entry_size(void)          { return 0; }
void *game_ahf_entry_data(void)          { return NULL; }

#define WIN_W 1280
#define WIN_H  720

/* ───────────────────────── Dateilisten ──────────────────────────────────── */

typedef struct { char **v; int n, cap; } strlist_t;

static void sl_add(strlist_t *l, const char *s)
{
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 256;
        char **v = (char **)realloc(l->v, (size_t)cap * sizeof(char *));
        if (!v) return;
        l->v = v; l->cap = cap;
    }
    l->v[l->n] = strdup(s);
    if (l->v[l->n]) l->n++;
}

static void sl_free(strlist_t *l)
{
    for (int i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
    l->v = NULL; l->n = l->cap = 0;
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static strlist_t g_models;   /* .AOB          */
static strlist_t g_sounds;   /* .ADP          */
static strlist_t g_videos;   /* .4XM          */

static const char *ext_of(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot ? dot : "";
}

static void scan_tree(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[1024];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 12) scan_tree(p, depth + 1);
            continue;
        }
        const char *ex = ext_of(e->d_name);
        if      (!strcasecmp(ex, ".AOB")) sl_add(&g_models, p);
        else if (!strcasecmp(ex, ".ADP")) sl_add(&g_sounds, p);
        else if (!strcasecmp(ex, ".4XM")) sl_add(&g_videos, p);
    }
    closedir(d);
}

/* `assets` und `../assets` zeigen je nach Startverzeichnis auf denselben
 * Baum. Zweimal einlesen hiesse jede Datei doppelt in der Liste. */
static int already_scanned(const char *dir, char seen[][PATH_MAX], int *n)
{
    char real[PATH_MAX];
    if (!realpath(dir, real)) return 1;          /* gibt es nicht -> ueberspringen */
    for (int i = 0; i < *n; i++)
        if (strcmp(seen[i], real) == 0) return 1;
    if (*n < 32) snprintf(seen[(*n)++], PATH_MAX, "%s", real);
    return 0;
}

/* Die Filme liegen NICHT in einem .AHF und damit auch nicht unter `assets/`:
 * die `MOVIES`-Dateien sitzen direkt im GD-ROM-Dateisystem, neben `1ST_READ.BIN`.
 * Der Pfad dorthin steht schon in den konfigurierten Archivwurzeln
 * (".../dump_v2/cd1/AHFDATA/") -- daraus wird ".../dump_v2/cd1/MOVIES". */
static void movie_dirs_from_ahf_roots(strlist_t *out)
{
    for (int i = 0; i < paths_ahf_root_count(); i++) {
        const char *root = paths_ahf_root(i);
        size_t n = strlen(root);
        if (n < 9 || strcasecmp(root + n - 8, "AHFDATA/") != 0) continue;
        char p[1024];
        snprintf(p, sizeof(p), "%.*sMOVIES", (int)(n - 8), root);
        sl_add(out, p);
    }
}

static void scan_assets(void)
{
    static char seen[32][PATH_MAX];
    int seen_n = 0;

    for (int i = 0; i < paths_asset_root_count(); i++) {
        const char *root = paths_asset_root(i);
        if (already_scanned(root, seen, &seen_n)) continue;
        scan_tree(root, 0);
    }

    /* Erst wenn unter `assets/` kein Film liegt, die MOVIES-Verzeichnisse der
     * Datentraeger dazunehmen -- wer welche nach assets kopiert, bekommt die. */
    if (g_videos.n == 0) {
        strlist_t dirs = {0};
        movie_dirs_from_ahf_roots(&dirs);
        for (int i = 0; i < dirs.n; i++) {
            if (already_scanned(dirs.v[i], seen, &seen_n)) continue;
            scan_tree(dirs.v[i], 0);
            /* Nur die ERSTE Wurzel, die etwas hergibt. `dump_v2/cd1` und
             * `dump/cd1/data` sind dieselbe Extraktion in zwei Layouts (siehe
             * CLAUDE.md) -- beide einzulesen haette jeden Film doppelt in der
             * Liste, und die Sortierung stellt ausgerechnet das aeltere
             * Layout nach vorn ("../dump/" < "../dump_v2/"). Die Reihenfolge
             * der Archivwurzeln bevorzugt dump_v2 bereits. */
            if (g_videos.n > 0) break;
        }
        sl_free(&dirs);
    }

    qsort(g_models.v, (size_t)g_models.n, sizeof(char *), cmp_str);
    qsort(g_sounds.v, (size_t)g_sounds.n, sizeof(char *), cmp_str);
    qsort(g_videos.v, (size_t)g_videos.n, sizeof(char *), cmp_str);
}

/* ───────────────────────── Text (5x7, direkt gezeichnet) ────────────────── *
 * Dieselbe Glyphentabelle wie `kmyDrawText()` in `sdk/impl/kamui2.c`. Sie
 * dort auszuleihen ginge nicht: kamui2 baut sein eigenes Fenster und seinen
 * eigenen GL-Kontext auf, und genau die besitzt dieses Werkzeug selbst. */
typedef struct { unsigned char ch; unsigned char rows[7]; } glyph_t;

static const glyph_t g_font[] = {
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
    { '\\',{ 0x10,0x08,0x08,0x04,0x02,0x02,0x01 } },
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
#define FONT_COUNT (int)(sizeof(g_font) / sizeof(g_font[0]))

static const glyph_t *glyph_of(char c)
{
    char up = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    for (int i = 0; i < FONT_COUNT; i++)
        if (g_font[i].ch == (unsigned char)up) return &g_font[i];
    return NULL;
}

static int g_win_w = WIN_W, g_win_h = WIN_H;

/* 2D-Modus an: eigene Ortho-Projektion, Tiefentest aus, Programm 0.
 * (Der Modellpfad laesst ein Shaderprogramm und ein VAO gebunden zurueck --
 * beides muss weg, sonst zeichnet der feste Pfad nichts.) */
static void begin_2d(void)
{
    glUseProgram(0);
    glBindVertexArray(0);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, g_win_w, g_win_h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

static void end_2d(void)
{
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glEnable(GL_DEPTH_TEST);
}

static void draw_text(float x, float y, float scale,
                      float r, float g, float b, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    glColor4f(r, g, b, 1.0f);
    glBegin(GL_QUADS);
    float cx = x;
    for (const char *p = buf; *p; p++) {
        const glyph_t *gl = glyph_of(*p);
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
        cx += 6.0f * scale;
    }
    glEnd();
}

static void draw_panel(float x, float y, float w, float h, float a)
{
    glColor4f(0.0f, 0.0f, 0.0f, a);
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + w, y);
    glVertex2f(x + w, y + h); glVertex2f(x, y + h);
    glEnd();
}

/* Lange Pfade von hinten kuerzen -- der Dateiname ist die Information. */
static const char *tail(const char *path, int max_chars)
{
    int n = (int)strlen(path);
    if (n <= max_chars) return path;
    return path + (n - max_chars);
}

/* ───────────────────────── Modus 1: Modell + Animation ──────────────────── */

static aob_model_t  g_model;
static aob_scene_t  g_scene;
static aob_camera_t g_cam;
static int  g_model_idx   = -1;
static int  g_model_ok    = 0;

static strlist_t      g_anim_files;   /* .AOA/.AIA neben dem Modell */
static aob_aoa_anim_t g_anim;
static int   g_anim_file    = -1;
static int   g_anim_clip    = 0;
static int   g_anim_loaded  = 0;
static int   g_anim_playing = 0;
static float g_anim_time    = 0.0f;
static Uint32 g_anim_ticks  = 0;

static unsigned int g_sh_main, g_sh_flat;

/* Lichtvorgaben fuer die Taste L. Die Zeilen haben die Form, die der
 * Fragmentshader erwartet (xyz = Richtung, w = Eigenanteil des Lichts); der
 * Shader faltet sie mit max() gegen uLightFloor -- siehe
 * `sdk/external/aob_viewer/shader.c`, wo diese Rechenvorschrift aus dem ROM
 * belegt ist. Die WERTE hier sind Platzhalter wie die eingebauten auch: ein
 * einzelnes .AOB traegt keine Zelle, aus der die echten kaemen. */
typedef struct { const char *name; float rows[16]; float floor; int spin; } light_preset_t;

static const light_preset_t g_light_presets[] = {
    { "VORGABE (SCHLUESSEL + AUFHELLER)", {
        0.359f, 0.717f, 0.538f, 0.20f,
       -0.065f,-0.098f,-0.327f, 0.20f,
        0,0,0,0, 0,0,0,0 }, 0.30f, 0 },
    { "SCHLUESSELLICHT VON LINKS", {
       -0.800f, 0.400f, 0.300f, 0.25f,
        0,0,0,0, 0,0,0,0, 0,0,0,0 }, 0.18f, 0 },
    { "VON OBEN (ZENIT)", {
        0.000f, 1.000f, 0.000f, 0.25f,
        0,0,0,0, 0,0,0,0, 0,0,0,0 }, 0.15f, 0 },
    { "FRONTAL (KAMERANAH)", {
        0.000f, 0.150f, 1.000f, 0.30f,
        0,0,0,0, 0,0,0,0, 0,0,0,0 }, 0.20f, 0 },
    { "UMLAUFEND (1 UMDREHUNG / 6 S)", {
        1.000f, 0.350f, 0.000f, 0.25f,
        0,0,0,0, 0,0,0,0, 0,0,0,0 }, 0.20f, 1 },
    { "FLACH -- NUR TEXTUR, KEIN LICHT", {
        0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0 }, 1.00f, 0 },
};
#define LIGHT_PRESET_N (int)(sizeof(g_light_presets) / sizeof(g_light_presets[0]))

static int g_light_preset = 0;

static void apply_light_preset(float t_seconds)
{
    const light_preset_t *p = &g_light_presets[g_light_preset];
    float rows[16];
    memcpy(rows, p->rows, sizeof(rows));
    if (p->spin) {
        float a = t_seconds * (2.0f * (float)M_PI / 6.0f);
        rows[0] = cosf(a);
        rows[2] = sinf(a);
    }
    renderer_set_lights(rows, p->floor);
}

/* Alle .AOA/.AIA im Verzeichnis des Modells. Das ist die Ablage, die das
 * Spiel selbst benutzt (assets/HERO/OBJECT/JACK/ traegt 134 Dateien: ein
 * Modell und daneben seine Bewegungen). */
static void collect_anims_for(const char *model_path)
{
    sl_free(&g_anim_files);

    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", model_path);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = '\0'; else snprintf(dir, sizeof(dir), ".");

    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *ex = ext_of(e->d_name);
        if (strcasecmp(ex, ".AOA") && strcasecmp(ex, ".AIA")) continue;
        char p[2048];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        sl_add(&g_anim_files, p);
    }
    closedir(d);
    qsort(g_anim_files.v, (size_t)g_anim_files.n, sizeof(char *), cmp_str);
}

static void anim_unload(void)
{
    if (g_anim_loaded) aob_aoa_anim_free(&g_anim);
    memset(&g_anim, 0, sizeof(g_anim));
    g_anim_loaded = g_anim_playing = 0;
    g_anim_file = -1;
    g_anim_clip = 0;
    g_anim_time = 0.0f;
}

static int anim_load(int file_idx, int clip_idx)
{
    if (g_anim_files.n == 0) return 0;
    if (file_idx < 0) file_idx = g_anim_files.n - 1;
    if (file_idx >= g_anim_files.n) file_idx = 0;

    aob_aoa_anim_t next;
    memset(&next, 0, sizeof(next));
    if (aob_aoa_load_any(g_anim_files.v[file_idx], &next) != 0) {
        fprintf(stderr, "[anim] '%s' nicht lesbar\n", g_anim_files.v[file_idx]);
        return 0;
    }
    if (next.clip_count <= 0) {          /* sonst greift jedes Bild ins Leere */
        fprintf(stderr, "[anim] '%s' enthaelt keinen Clip\n", g_anim_files.v[file_idx]);
        aob_aoa_anim_free(&next);
        return 0;
    }
    if (g_anim_loaded) aob_aoa_anim_free(&g_anim);
    g_anim = next;
    g_anim_loaded = 1;
    g_anim_file = file_idx;
    g_anim_clip = (clip_idx < 0) ? g_anim.clip_count - 1 : clip_idx;
    if (g_anim_clip < 0) g_anim_clip = 0;
    if (g_anim_clip >= g_anim.clip_count) g_anim_clip = 0;
    g_anim_time = 0.0f;
    g_anim_ticks = SDL_GetTicks();
    g_anim_playing = 1;
    printf("[anim] %s  Clip %d/%d '%s'  %d Bilder, %d Knochen\n",
           g_anim_files.v[file_idx], g_anim_clip + 1, g_anim.clip_count,
           g_anim.clips[g_anim_clip].name,
           g_anim.clips[g_anim_clip].frame_count,
           g_anim.clips[g_anim_clip].bone_count);
    return 1;
}

/* Weiter/zurueck erst durch die Clips EINER Datei, dann zur naechsten Datei.
 * Eine .AOA kann mehrere ANIM-Bloecke tragen, eine .AIA immer genau einen --
 * wer nur die Dateien durchblaettert, ueberspringt Clips. */
static void anim_step(int dir)
{
    if (!g_anim_loaded) { anim_load(0, 0); return; }
    int clip = g_anim_clip + dir;
    if (clip >= 0 && clip < g_anim.clip_count) {
        g_anim_clip = clip;
        g_anim_time = 0.0f;
        g_anim_ticks = SDL_GetTicks();
        printf("[anim] Clip %d/%d '%s'\n", g_anim_clip + 1, g_anim.clip_count,
               g_anim.clips[g_anim_clip].name);
        return;
    }
    int file = g_anim_file + dir;
    if (file >= g_anim_files.n) file = 0;
    if (file < 0) file = g_anim_files.n - 1;
    anim_load(file, dir > 0 ? 0 : -1);
}

/* `dir` ist die Richtung, in der bei einer unlesbaren Datei WEITERGESUCHT
 * wird -- +1 vorwaerts, -1 rueckwaerts. Ohne das laeuft ein Rueckwaertsschritt
 * auf eine kaputte Datei sofort wieder vorwaerts und man kommt nie an ihr
 * vorbei. Gilt gleichlautend fuer Klang und Film. */
static int model_load(int idx, int dir)
{
    if (g_models.n == 0) return 0;

    for (int tries = 0; tries < g_models.n; tries++) {
        int i = ((idx % g_models.n) + g_models.n) % g_models.n;
        renderer_free(&g_scene);
        if (aob_load(&g_model, g_models.v[i])) {
            /* Wie in `aob_viewer`: Waffen/Muendungsfeuer und die
             * CHEAPSHADOW-Silhouetten sind kein Sichtbares, sondern
             * Eingaben anderer Teilsysteme -- sichtbar geschaltet wuerden
             * sie jedes Modell zudecken. */
            aob_set_surfaces_visible_by_prefix(&g_model, "Wp_", 0);
            aob_set_surfaces_visible_by_substr(&g_model, "CHEAPSHADOW", 0);
            renderer_upload(&g_scene, &g_model);
            camera_init(&g_cam, &g_model);
            g_model_idx = i;
            g_model_ok  = 1;
            anim_unload();
            collect_anims_for(g_models.v[i]);
            printf("[modell] %d/%d %s  %d Ecken, %d Objekte, %d Animationen daneben\n",
                   i + 1, g_models.n, g_models.v[i],
                   g_model.total_vertices, g_model.n_objects, g_anim_files.n);
            return 1;
        }
        idx = i + dir;
    }
    g_model_ok = 0;
    return 0;
}

static void mode1_update(void)
{
    if (!g_model_ok || !g_anim_loaded || !g_anim_playing) return;
    Uint32 now = SDL_GetTicks();
    float dt = (float)(now - g_anim_ticks) / 1000.0f;
    g_anim_ticks = now;
    g_anim_time += dt;
    if (aob_apply_animation_frame(&g_model, &g_anim.clips[g_anim_clip], g_anim_time))
        renderer_update_fallback_vertices(&g_scene, &g_model);
}

static void mode1_draw(void)
{
    if (!g_model_ok) return;
    float mvp[16];
    camera_matrix(&g_cam, g_win_w, g_win_h, mvp);
    glEnable(GL_DEPTH_TEST);
    glUseProgram(g_sh_main);
    glUniform1i(glGetUniformLocation(g_sh_main, "uHasTexture"), 0);
    renderer_draw(&g_scene, g_sh_main, mvp);
}

/* ───────────────────────── Modus 2: Klang ───────────────────────────────── */

static int16_t *g_pcm;
static int      g_pcm_samples;      /* verschraenkt, ueber alle Kanaele */
static int      g_pcm_rate, g_pcm_ch;
static int      g_sound_idx = -1;
static SDL_AudioDeviceID g_snd_dev;
static Uint32   g_snd_bytes;

#define WAVE_COLS 640
static float g_wave_lo[WAVE_COLS], g_wave_hi[WAVE_COLS];

static void sound_stop(void)
{
    if (g_snd_dev) { SDL_CloseAudioDevice(g_snd_dev); g_snd_dev = 0; }
    free(g_pcm); g_pcm = NULL;
    g_pcm_samples = g_pcm_rate = g_pcm_ch = 0;
    g_snd_bytes = 0;
}

static void wave_build(void)
{
    int frames = (g_pcm_ch > 0) ? g_pcm_samples / g_pcm_ch : 0;
    for (int c = 0; c < WAVE_COLS; c++) {
        int a = (int)((long long)c * frames / WAVE_COLS);
        int b = (int)((long long)(c + 1) * frames / WAVE_COLS);
        if (b <= a) b = a + 1;
        float lo = 0.0f, hi = 0.0f;
        for (int i = a; i < b && i < frames; i++) {
            float v = (float)g_pcm[(size_t)i * g_pcm_ch] / 32768.0f;
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        g_wave_lo[c] = lo; g_wave_hi[c] = hi;
    }
}

static int sound_load(int idx, int dir)
{
    if (g_sounds.n == 0) return 0;
    sound_stop();

    for (int tries = 0; tries < g_sounds.n; tries++) {
        int i = ((idx % g_sounds.n) + g_sounds.n) % g_sounds.n;
        int n = 0, rate = 0, ch = 0;
        int16_t *pcm = audio64_decode_adp_file(g_sounds.v[i], &n, &rate, &ch);
        if (pcm && n > 0 && rate > 0 && ch > 0) {
            g_pcm = pcm; g_pcm_samples = n; g_pcm_rate = rate; g_pcm_ch = ch;
            g_sound_idx = i;
            wave_build();

            SDL_AudioSpec want, have;
            SDL_zero(want);
            want.freq     = rate;
            want.format   = AUDIO_S16SYS;
            want.channels = (Uint8)ch;
            want.samples  = 1024;
            /* Ohne ALLOW_CHANGE: die Warteschlange erwartet genau dieses
             * Format, und dieser Port rechnet keine Rate um. */
            g_snd_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
            if (g_snd_dev) {
                g_snd_bytes = (Uint32)n * 2u;
                SDL_QueueAudio(g_snd_dev, g_pcm, g_snd_bytes);
                SDL_PauseAudioDevice(g_snd_dev, 0);
            } else {
                fprintf(stderr, "[klang] Geraet nicht zu oeffnen: %s\n", SDL_GetError());
            }
            printf("[klang] %d/%d %s  %d Hz, %d Kanal(e), %.2f s\n",
                   i + 1, g_sounds.n, g_sounds.v[i], rate, ch,
                   (double)n / (double)(rate * ch));
            return 1;
        }
        free(pcm);
        fprintf(stderr, "[klang] '%s' nicht dekodierbar\n", g_sounds.v[i]);
        idx = i + dir;
    }
    return 0;
}

static void sound_replay(void)
{
    if (!g_snd_dev || !g_pcm) return;
    SDL_ClearQueuedAudio(g_snd_dev);
    SDL_QueueAudio(g_snd_dev, g_pcm, g_snd_bytes);
}

static void mode2_draw(void)
{
    if (g_sound_idx < 0) return;

    float mid = g_win_h * 0.5f;
    float amp = g_win_h * 0.28f;
    float x0  = (g_win_w - WAVE_COLS) * 0.5f;

    glColor4f(0.20f, 0.24f, 0.28f, 1.0f);
    glBegin(GL_LINES);
    glVertex2f(x0, mid); glVertex2f(x0 + WAVE_COLS, mid);
    glEnd();

    glColor4f(0.35f, 0.85f, 0.55f, 1.0f);
    glBegin(GL_LINES);
    for (int c = 0; c < WAVE_COLS; c++) {
        glVertex2f(x0 + c, mid - g_wave_hi[c] * amp);
        glVertex2f(x0 + c, mid - g_wave_lo[c] * amp);
    }
    glEnd();

    /* Abspielmarke aus dem, was das Geraet noch NICHT gespielt hat. */
    if (g_snd_dev && g_snd_bytes) {
        Uint32 left = SDL_GetQueuedAudioSize(g_snd_dev);
        float  done = (float)(g_snd_bytes - left) / (float)g_snd_bytes;
        if (done < 0.0f) done = 0.0f;
        if (done > 1.0f) done = 1.0f;
        glColor4f(1.0f, 0.85f, 0.2f, 1.0f);
        glBegin(GL_LINES);
        glVertex2f(x0 + done * WAVE_COLS, mid - amp);
        glVertex2f(x0 + done * WAVE_COLS, mid + amp);
        glEnd();
    }
}

/* ───────────────────────── Modus 3: Film ────────────────────────────────── */

typedef struct { pid_t pid; int fd; } proc_t;

/* Unterprozess mit Rohr an stdout. Bewusst nicht popen(): zum Umschalten auf
 * die naechste Datei muss der laufende ffmpeg sofort sterben, und dafuer
 * braucht es seine PID. */
static int proc_spawn(proc_t *p, char *const argv[])
{
    int fds[2];
    p->pid = -1; p->fd = -1;
    if (pipe(fds) != 0) return 0;

    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return 0; }
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]); close(fds[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    p->pid = pid;
    p->fd  = fds[0];
    return 1;
}

static void proc_kill(proc_t *p)
{
    if (p->fd >= 0) { close(p->fd); p->fd = -1; }
    if (p->pid > 0) {
        kill(p->pid, SIGKILL);
        waitpid(p->pid, NULL, 0);
        p->pid = -1;
    }
}

/* Aus einem nichtblockierenden Rohr fuellen, mit Zeitbudget.
 * Rueckgabe: 1 = vollstaendig, 0 = noch nicht, -1 = Ende/Fehler. */
static int pipe_fill(int fd, unsigned char *buf, size_t need, size_t *have,
                     int budget_ms)
{
    Uint32 t0 = SDL_GetTicks();
    while (*have < need) {
        ssize_t r = read(fd, buf + *have, need - *have);
        if (r > 0) { *have += (size_t)r; continue; }
        if (r == 0) return -1;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (SDL_GetTicks() - t0 >= (Uint32)budget_ms) return 0;
            SDL_Delay(1);
            continue;
        }
        if (errno == EINTR) continue;
        return -1;
    }
    return 1;
}

static int  g_video_idx = -1;
static proc_t g_vproc = { -1, -1 }, g_aproc = { -1, -1 };
static int  g_vid_w, g_vid_h;
static float g_vid_fps = 30.0f;
static unsigned char *g_vid_frame;
static size_t g_vid_have;
static unsigned int g_vid_tex;
static int  g_vid_frames_shown;
static int  g_vid_ended;
static int  g_vid_have_picture;
static Uint32 g_vid_start;
static SDL_AudioDeviceID g_vid_dev;
static int    g_vid_loop = 1;          /* Wiederholung, mit `W` umschaltbar */
static Uint64 g_vid_audio_queued;      /* Bytes insgesamt eingereiht */
/* Stand der Tonuhr in dem Augenblick, in dem der Ton ausging -- ab da traegt
 * die Wanduhr weiter. Siehe video_audio_clock(). */
static int    g_vid_audio_done;
static double g_vid_audio_done_t;
static Uint32 g_vid_audio_done_ticks;
static int    g_ffmpeg_missing;

#define VID_AUDIO_RATE 44100
#define VID_AUDIO_CH   2

static void video_stop(void)
{
    proc_kill(&g_vproc);
    proc_kill(&g_aproc);
    if (g_vid_dev) { SDL_CloseAudioDevice(g_vid_dev); g_vid_dev = 0; }
    if (g_vid_tex) { glDeleteTextures(1, &g_vid_tex); g_vid_tex = 0; }
    free(g_vid_frame); g_vid_frame = NULL;
    g_vid_have = 0;
    g_vid_w = g_vid_h = 0;
    g_vid_frames_shown = 0;
    g_vid_ended = 0;
    g_vid_have_picture = 0;
    g_vid_audio_queued = 0;
    g_vid_audio_done = 0;
    g_vid_audio_done_t = 0.0;
}

/* Kopfdaten per ffprobe. Ohne sie ist die Rahmengroesse unbekannt, und ein
 * Rohvideostrom traegt sie nicht in sich. */
static int video_probe(const char *path, int *w, int *h, float *fps, int *has_audio)
{
    char cmd[2048], line[256];
    snprintf(cmd, sizeof(cmd),
             "ffprobe -v error -select_streams v:0 -show_entries "
             "stream=width,height,r_frame_rate -of csv=p=0 \"%s\" 2>/dev/null", path);
    FILE *f = popen(cmd, "r");
    if (!f) return 0;
    int ok = (fgets(line, sizeof(line), f) != NULL);
    pclose(f);
    if (!ok) return 0;

    int num = 0, den = 1;
    if (sscanf(line, "%d,%d,%d/%d", w, h, &num, &den) < 3) return 0;
    *fps = (den > 0 && num > 0) ? (float)num / (float)den : 30.0f;
    if (*w <= 0 || *h <= 0) return 0;

    snprintf(cmd, sizeof(cmd),
             "ffprobe -v error -select_streams a:0 -show_entries "
             "stream=codec_name -of csv=p=0 \"%s\" 2>/dev/null", path);
    *has_audio = 0;
    f = popen(cmd, "r");
    if (f) {
        if (fgets(line, sizeof(line), f) && line[0] && line[0] != '\n') *has_audio = 1;
        pclose(f);
    }
    return 1;
}

static int video_load(int idx, int dir)
{
    if (g_videos.n == 0) return 0;
    video_stop();

    for (int tries = 0; tries < g_videos.n; tries++) {
        int i = ((idx % g_videos.n) + g_videos.n) % g_videos.n;
        const char *path = g_videos.v[i];

        int w = 0, h = 0, has_audio = 0;
        float fps = 30.0f;
        if (!video_probe(path, &w, &h, &fps, &has_audio)) {
            fprintf(stderr, "[film] ffprobe liefert nichts fuer '%s'\n", path);
            idx = i + dir;
            continue;
        }

        char *vargv[] = { (char *)"ffmpeg", (char *)"-v", (char *)"error",
                          (char *)"-i", (char *)path,
                          (char *)"-f", (char *)"rawvideo",
                          (char *)"-pix_fmt", (char *)"rgb24",
                          (char *)"-", NULL };
        if (!proc_spawn(&g_vproc, vargv)) { idx = i + dir; continue; }

        if (has_audio) {
            char *aargv[] = { (char *)"ffmpeg", (char *)"-v", (char *)"error",
                              (char *)"-i", (char *)path, (char *)"-vn",
                              (char *)"-f", (char *)"s16le",
                              (char *)"-ar", (char *)"44100",
                              (char *)"-ac", (char *)"2",
                              (char *)"-", NULL };
            if (proc_spawn(&g_aproc, aargv)) {
                SDL_AudioSpec want, have;
                SDL_zero(want);
                want.freq     = VID_AUDIO_RATE;
                want.format   = AUDIO_S16SYS;
                want.channels = VID_AUDIO_CH;
                want.samples  = 2048;
                g_vid_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
                if (g_vid_dev) SDL_PauseAudioDevice(g_vid_dev, 0);
            }
        }

        g_vid_w = w; g_vid_h = h; g_vid_fps = fps;
        g_vid_frame = (unsigned char *)malloc((size_t)w * h * 3);
        g_vid_have  = 0;
        g_video_idx = i;
        g_vid_start = SDL_GetTicks();

        glGenTextures(1, &g_vid_tex);
        glBindTexture(GL_TEXTURE_2D, g_vid_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB,
                     GL_UNSIGNED_BYTE, NULL);
        glBindTexture(GL_TEXTURE_2D, 0);

        printf("[film] %d/%d %s  %dx%d @ %.2f fps%s\n",
               i + 1, g_videos.n, path, w, h, fps,
               has_audio ? ", mit Ton" : ", ohne Ton");
        return 1;
    }
    return 0;
}

/* Wie viele Sekunden Ton das Geraet wirklich schon gespielt hat. Das ist die
 * Uhr, an der das Bild haengt, solange es Ton gibt -- die Wanduhr driftet
 * gegen die Ausgabe des Geraets. */
static double video_audio_clock(void)
{
    if (!g_vid_dev) return -1.0;
    Uint64 left = SDL_GetQueuedAudioSize(g_vid_dev);
    Uint64 played = (left > g_vid_audio_queued) ? 0 : g_vid_audio_queued - left;
    double t = (double)played / (double)(VID_AUDIO_RATE * VID_AUDIO_CH * 2);

    /* Der dekodierte Ton ist regelmaessig ein Stueck KUERZER als das Bild.
     * Gemessen an SCENE34.4XM: 13,47 s Ton gegen 13,50 s Bild -- 0,03 s, und
     * genau daran hing alles. Ist der Ton zu Ende und die Warteschlange
     * leer, waechst `played` nicht mehr: die Uhr bleibt stehen, das letzte
     * Bild wird nie faellig, das Dateiende nie erkannt, und der Film friert
     * fuer immer ein (mit Wiederholung wie ohne). Ab diesem Punkt traegt die
     * Wanduhr weiter, nahtlos an den letzten Tonstand angesetzt.
     *
     * Die Containerangabe taeuscht hier: `ffprobe` meldet fuer dieselbe
     * Datei 14,49 s Tondauer -- der dekodierte Strom ist kuerzer. Gemessen
     * wird, was ankommt. */
    if (g_aproc.fd < 0 && left == 0) {
        if (!g_vid_audio_done) {
            g_vid_audio_done = 1;
            g_vid_audio_done_t = t;
            g_vid_audio_done_ticks = SDL_GetTicks();
        }
        return g_vid_audio_done_t
             + (double)(SDL_GetTicks() - g_vid_audio_done_ticks) / 1000.0;
    }
    return t;
}

static void video_pump_audio(void)
{
    if (g_aproc.fd < 0 || !g_vid_dev) return;
    static unsigned char chunk[32768];
    Uint32 t0 = SDL_GetTicks();
    /* Bis etwa eine halbe Sekunde Vorrat -- genug gegen Aussetzer, wenig
     * genug, dass ein Dateiwechsel sofort still ist. */
    const Uint32 want_bytes = VID_AUDIO_RATE * VID_AUDIO_CH * 2 / 2;
    while (SDL_GetQueuedAudioSize(g_vid_dev) < want_bytes) {
        ssize_t r = read(g_aproc.fd, chunk, sizeof(chunk));
        if (r > 0) {
            SDL_QueueAudio(g_vid_dev, chunk, (Uint32)r);
            g_vid_audio_queued += (Uint64)r;
            if (SDL_GetTicks() - t0 >= 4) break;
            continue;
        }
        if (r == 0) { proc_kill(&g_aproc); break; }
        break;                              /* EAGAIN: naechstes Bild wieder */
    }
}

static void video_pump(void)
{
    if (g_video_idx < 0 || !g_vid_frame) return;

    video_pump_audio();

    if (g_vid_ended) return;

    double clock = video_audio_clock();
    if (clock < 0.0) clock = (SDL_GetTicks() - g_vid_start) / 1000.0;
    double due = (double)g_vid_frames_shown / (double)g_vid_fps;
    if (g_vid_have_picture && clock < due) return;

    size_t need = (size_t)g_vid_w * g_vid_h * 3;
    int r = pipe_fill(g_vproc.fd, g_vid_frame, need, &g_vid_have, 8);
    if (r < 0) {
        proc_kill(&g_vproc);
        if (g_vid_loop && g_video_idx >= 0) {
            /* Von vorn. Neu geladen statt zurueckgespult, weil ein Rohr
             * keinen Rueckwaertsgang hat -- ffmpeg wird ohnehin neu
             * gestartet, und video_load() setzt Ton, Textur und Uhr
             * gemeinsam zurueck. */
            printf("[film] Wiederholung\n");
            video_load(g_video_idx, +1);
        } else {
            g_vid_ended = 1;
        }
        return;
    }
    if (r == 0) return;                     /* Rahmen noch unvollstaendig */

    glBindTexture(GL_TEXTURE_2D, g_vid_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g_vid_w, g_vid_h,
                    GL_RGB, GL_UNSIGNED_BYTE, g_vid_frame);
    glBindTexture(GL_TEXTURE_2D, 0);
    g_vid_have = 0;
    g_vid_frames_shown++;
    g_vid_have_picture = 1;
}

static void mode3_draw(void)
{
    if (!g_vid_have_picture || !g_vid_tex) return;

    /* Seitenverhaeltnis erhalten -- ein 4:3-Film in einem 16:9-Fenster darf
     * nicht gezerrt werden, sonst misst man beim Vergleich mit einem
     * Originalbildschirmfoto die Streckung mit. */
    float wa = (float)g_win_w / (float)g_win_h;
    float va = (float)g_vid_w / (float)g_vid_h;
    float w = (float)g_win_w, h = (float)g_win_h;
    if (va > wa) h = w / va; else w = h * va;
    float x = ((float)g_win_w - w) * 0.5f, y = ((float)g_win_h - h) * 0.5f;

    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, g_vid_tex);
    glColor4f(1, 1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x,     y);
    glTexCoord2f(1, 0); glVertex2f(x + w, y);
    glTexCoord2f(1, 1); glVertex2f(x + w, y + h);
    glTexCoord2f(0, 1); glVertex2f(x,     y + h);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_TEXTURE_2D);
}

/* ───────────────────────── Modusumschaltung ─────────────────────────────── */

static int g_mode = 0;

/* `--pick`: Startdatei nach Namensteil. Ohne so etwas ist ein Korpus dieser
 * Groesse nicht erreichbar -- bis JACKHALFACTION.AOB waeren es ueber 4000
 * SPACE-Anschlaege. Sucht ohne Ruecksicht auf Gross-/Kleinschreibung, weil
 * die entpackten Pfade durchweg gross, die Eingabe aber selten es ist. */
static const char *g_pick;

static int list_find(const strlist_t *l, const char *needle)
{
    if (!needle || !*needle) return 0;
    char up[256];
    size_t n = 0;
    for (; needle[n] && n < sizeof(up) - 1; n++)
        up[n] = (char)toupper((unsigned char)needle[n]);
    up[n] = '\0';
    for (int i = 0; i < l->n; i++) {
        char path[1024];
        size_t k = 0;
        for (; l->v[i][k] && k < sizeof(path) - 1; k++)
            path[k] = (char)toupper((unsigned char)l->v[i][k]);
        path[k] = '\0';
        if (strstr(path, up)) return i;
    }
    fprintf(stderr, "[pick] nichts passt auf '%s' -- nehme die erste Datei\n", needle);
    return 0;
}

static void mode_leave(int mode)
{
    if (mode == 2) sound_stop();
    if (mode == 3) { video_stop(); g_video_idx = -1; }
}

static void mode_enter(int mode)
{
    switch (mode) {
    case 1: if (!g_model_ok)   model_load(list_find(&g_models, g_pick), +1); break;
    case 2: if (g_sound_idx < 0) sound_load(list_find(&g_sounds, g_pick), +1); break;
    case 3:
        if (g_videos.n == 0) break;
        if (!video_load(list_find(&g_videos, g_pick), +1)) g_ffmpeg_missing = 1;
        break;
    default: break;
    }
}

static void mode_set(int mode)
{
    if (mode == g_mode) return;
    mode_leave(g_mode);
    g_mode = mode;
    mode_enter(mode);
}

/* ───────────────────────── Kopfzeilen / Hilfe ───────────────────────────── */

static void draw_hud(void)
{
    const float S = 2.0f;            /* 5x7-Glyphe * 2 = 10x14 Pixel */
    const float LH = 20.0f;

    switch (g_mode) {

    case 0: {
        draw_panel(40, 40, g_win_w - 80.0f, 340, 0.55f);
        float y = 60;
        draw_text(60, y, 3.0f, 1.0f, 0.9f, 0.4f, "ASSET DEBUG -- HEADHUNTER"); y += 46;
        draw_text(60, y, S, 0.75f, 0.78f, 0.82f,
                  "MODUS MIT 0 / 1 / 2 / 3 WECHSELN.  ESC ODER Q BEENDET."); y += LH * 1.6f;

        draw_text(60, y, S, (g_mode == 0) ? 1.0f : 0.6f, 1.0f, 0.6f,
                  "0  UEBERSICHT -- LAEDT NICHTS"); y += LH;
        draw_text(60, y, S, 0.85f, 0.9f, 1.0f,
                  "1  MODELL (.AOB) + ANIMATION (.AOA/.AIA)   %d DATEIEN", g_models.n); y += LH;
        draw_text(60, y, S, 0.85f, 0.9f, 1.0f,
                  "2  KLANG (.ADP)                            %d DATEIEN", g_sounds.n); y += LH;
        draw_text(60, y, S, 0.85f, 0.9f, 1.0f,
                  "3  FILM (.4XM)                             %d DATEIEN", g_videos.n); y += LH * 1.6f;

        draw_text(60, y, S, 0.7f, 0.72f, 0.75f,
                  "UEBERALL:  SPACE VOR, BACKSPACE ZURUECK"); y += LH;
        draw_text(60, y, S, 0.7f, 0.72f, 0.75f,
                  "MODUS 1:  A ANIMATION LADEN / ANHALTEN"); y += LH;
        draw_text(60, y, S, 0.7f, 0.72f, 0.75f,
                  "          < / > ANIMATION WECHSELN   L LICHTQUELLE"); y += LH;
        draw_text(60, y, S, 0.7f, 0.72f, 0.75f,
                  "          MAUS ZIEHEN = DREHEN, RAD = ZOOM, R = ZURUECK"); y += LH;
        draw_text(60, y, S, 0.7f, 0.72f, 0.75f,
                  "MODUS 2:  R NOCHMAL ABSPIELEN"); y += LH;
        draw_text(60, y, S, 0.7f, 0.72f, 0.75f,
                  "MODUS 3:  W WIEDERHOLUNG AN/AUS   R VON VORN"); y += LH * 1.4f;

        if (g_models.n == 0 && g_sounds.n == 0)
            draw_text(60, y, S, 1.0f, 0.5f, 0.4f,
                      "KEINE ASSETS GEFUNDEN -- LIEGT DIESES PROGRAMM NEBEN assets/ ?");
        break;
    }

    case 1: {
        draw_panel(0, 0, (float)g_win_w, 96, 0.45f);
        float y = 10;
        if (!g_model_ok) {
            draw_text(16, y, S, 1.0f, 0.5f, 0.4f, "MODUS 1 -- KEIN MODELL GELADEN");
            break;
        }
        draw_text(16, y, S, 1.0f, 0.9f, 0.4f, "MODUS 1  MODELL %d/%d",
                  g_model_idx + 1, g_models.n); y += LH;
        draw_text(16, y, S, 0.9f, 0.92f, 0.95f, "%s", tail(g_models.v[g_model_idx], 96)); y += LH;
        draw_text(16, y, S, 0.7f, 0.75f, 0.8f,
                  "%d ECKEN  %d OBJEKTE  %d KNOCHEN  LICHT: %s",
                  g_model.total_vertices, g_model.n_objects, g_scene.bone_count,
                  g_light_presets[g_light_preset].name); y += LH;
        if (g_anim_loaded) {
            const aob_aoa_clip_t *c = &g_anim.clips[g_anim_clip];
            float dur = (c->fps > 0) ? (float)c->frame_count / (float)c->fps : 0.0f;
            draw_text(16, y, S, 0.55f, 0.9f, 0.65f,
                      "ANIM %d/%d %s  CLIP %d/%d '%s'  %d BILDER  T=%.2f S",
                      g_anim_file + 1, g_anim_files.n,
                      tail(g_anim_files.v[g_anim_file], 28),
                      g_anim_clip + 1, g_anim.clip_count, c->name,
                      c->frame_count, dur > 0.0f ? fmodf(g_anim_time, dur) : g_anim_time);
        } else {
            draw_text(16, y, S, 0.7f, 0.72f, 0.75f,
                      "A = ANIMATION LADEN (%d DATEIEN DANEBEN)", g_anim_files.n);
        }
        break;
    }

    case 2: {
        draw_panel(0, 0, (float)g_win_w, 76, 0.45f);
        float y = 10;
        if (g_sound_idx < 0) {
            draw_text(16, y, S, 1.0f, 0.5f, 0.4f, "MODUS 2 -- KEINE KLANGDATEI GELADEN");
            break;
        }
        draw_text(16, y, S, 1.0f, 0.9f, 0.4f, "MODUS 2  KLANG %d/%d",
                  g_sound_idx + 1, g_sounds.n); y += LH;
        draw_text(16, y, S, 0.9f, 0.92f, 0.95f, "%s", tail(g_sounds.v[g_sound_idx], 96)); y += LH;
        draw_text(16, y, S, 0.7f, 0.75f, 0.8f,
                  "%d HZ  %d KANAL(E)  %.2f S  ADPCM",
                  g_pcm_rate, g_pcm_ch,
                  (double)g_pcm_samples / (double)(g_pcm_rate * (g_pcm_ch ? g_pcm_ch : 1)));
        break;
    }

    case 3: {
        draw_panel(0, 0, (float)g_win_w, 76, 0.45f);
        float y = 10;
        if (g_videos.n == 0) {
            draw_text(16, y, S, 1.0f, 0.5f, 0.4f,
                      "MODUS 3 -- KEINE .4XM GEFUNDEN (WEDER UNTER assets/ NOCH IN MOVIES/)");
            break;
        }
        if (g_video_idx < 0) {
            draw_text(16, y, S, 1.0f, 0.5f, 0.4f,
                      "MODUS 3 -- KEIN FILM GELADEN%s",
                      g_ffmpeg_missing ? " (IST FFMPEG INSTALLIERT?)" : "");
            break;
        }
        draw_text(16, y, S, 1.0f, 0.9f, 0.4f, "MODUS 3  FILM %d/%d",
                  g_video_idx + 1, g_videos.n); y += LH;
        draw_text(16, y, S, 0.9f, 0.92f, 0.95f, "%s", tail(g_videos.v[g_video_idx], 96)); y += LH;
        draw_text(16, y, S, 0.7f, 0.75f, 0.8f,
                  "%dX%d  %.2f FPS  BILD %d  %s  WIEDERHOLUNG %s",
                  g_vid_w, g_vid_h, g_vid_fps, g_vid_frames_shown,
                  g_vid_ended ? "ENDE -- SPACE FUER DEN NAECHSTEN" :
                                (g_vid_dev ? "MIT TON" : "OHNE TON"),
                  g_vid_loop ? "AN" : "AUS");
        break;
    }
    }
}

/* ───────────────────────── Ereignisse ───────────────────────────────────── */

static int g_running = 1;
static int g_mouse_left, g_mouse_right;
static float g_last_mx, g_last_my;

static void handle_events(void)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: g_running = 0; break;

        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_RESIZED) {
                g_win_w = e.window.data1 > 1 ? e.window.data1 : 1;
                g_win_h = e.window.data2 > 1 ? e.window.data2 : 1;
                glViewport(0, 0, g_win_w, g_win_h);
            }
            break;

        case SDL_KEYDOWN:
            switch (e.key.keysym.sym) {
            case SDLK_ESCAPE:
            case SDLK_q: g_running = 0; break;

            case SDLK_0: mode_set(0); break;
            case SDLK_1: mode_set(1); break;
            case SDLK_2: mode_set(2); break;
            case SDLK_3: mode_set(3); break;

            case SDLK_SPACE:
                if      (g_mode == 1) model_load(g_model_idx + 1, +1);
                else if (g_mode == 2) sound_load(g_sound_idx + 1, +1);
                else if (g_mode == 3) video_load(g_video_idx + 1, +1);
                break;

            case SDLK_BACKSPACE:
                if      (g_mode == 1) model_load(g_model_idx - 1, -1);
                else if (g_mode == 2) sound_load(g_sound_idx - 1, -1);
                else if (g_mode == 3) video_load(g_video_idx - 1, -1);
                break;

            case SDLK_w:
                if (g_mode == 3) {
                    g_vid_loop = !g_vid_loop;
                    printf("[film] Wiederholung %s\n", g_vid_loop ? "an" : "aus");
                    /* Steht der Film schon am Ende, faengt er sofort wieder
                     * an -- sonst muesste man erst `R` druecken, und der
                     * Schalter saehe wirkungslos aus. */
                    if (g_vid_loop && g_vid_ended && g_video_idx >= 0)
                        video_load(g_video_idx, +1);
                }
                break;

            case SDLK_a:
                if (g_mode != 1) break;
                if (!g_anim_loaded) {
                    /* Ohne Nachbardateien passiert hier gar nichts -- das
                     * gehoert gesagt, sonst sieht eine funktionierende Taste
                     * genauso aus wie eine tote. */
                    if (g_anim_files.n == 0)
                        printf("[anim] keine .AOA/.AIA neben diesem Modell\n");
                    else
                        anim_load(0, 0);
                } else {
                    g_anim_playing = !g_anim_playing;
                    g_anim_ticks = SDL_GetTicks();
                    printf("[anim] %s: '%s'\n",
                           g_anim_playing ? "laeuft" : "angehalten",
                           g_anim.clips[g_anim_clip].name);
                }
                break;

            case SDLK_LEFT:  if (g_mode == 1) anim_step(-1); break;
            case SDLK_RIGHT: if (g_mode == 1) anim_step(+1); break;

            case SDLK_l:
                if (g_mode == 1) {
                    g_light_preset = (g_light_preset + 1) % LIGHT_PRESET_N;
                    printf("[licht] %s\n", g_light_presets[g_light_preset].name);
                }
                break;

            case SDLK_r:
                if      (g_mode == 1 && g_model_ok) camera_init(&g_cam, &g_model);
                else if (g_mode == 2) sound_replay();
                else if (g_mode == 3 && g_video_idx >= 0) {
                    printf("[film] von vorn\n");
                    video_load(g_video_idx, +1);
                }
                break;
            }
            break;

        case SDL_MOUSEBUTTONDOWN:
            if (e.button.button == SDL_BUTTON_LEFT)  g_mouse_left  = 1;
            if (e.button.button == SDL_BUTTON_RIGHT) g_mouse_right = 1;
            g_last_mx = (float)e.button.x;
            g_last_my = (float)e.button.y;
            break;

        case SDL_MOUSEBUTTONUP:
            if (e.button.button == SDL_BUTTON_LEFT)  g_mouse_left  = 0;
            if (e.button.button == SDL_BUTTON_RIGHT) g_mouse_right = 0;
            break;

        case SDL_MOUSEMOTION: {
            float dx = (float)e.motion.x - g_last_mx;
            float dy = (float)e.motion.y - g_last_my;
            g_last_mx = (float)e.motion.x;
            g_last_my = (float)e.motion.y;
            if (g_mode != 1) break;
            if (g_mouse_left) {
                g_cam.yaw   -= dx * 0.005f;
                g_cam.pitch += dy * 0.005f;
                if (g_cam.pitch >  1.5f) g_cam.pitch =  1.5f;
                if (g_cam.pitch < -1.5f) g_cam.pitch = -1.5f;
            }
            if (g_mouse_right) g_cam.pos[1] += dy * g_cam.dist * 0.001f;
            break;
        }

        case SDL_MOUSEWHEEL:
            if (g_mode == 1) {
                g_cam.dist *= (e.wheel.y > 0) ? 0.85f : 1.18f;
                if (g_cam.dist < 0.1f) g_cam.dist = 0.1f;
            }
            break;
        }
    }
}

/* ───────────────────────── Selbsttest ───────────────────────────────────── */

/* Druckt WERTE, keine Haken: jede Zeile soll fuer sich pruefbar sein.
 * Braucht weder Fenster noch GL -- Parser, Animationsleser und der
 * .ADP-Dekoder haengen an keiner Grafik, und der Film wird ueber ffmpeg
 * geprueft, indem wirklich ein Rahmen ankommt. */
/* --slots -- dieselbe Zeile je Modell wie `aob_walk --slots`, nur mit dem
 * ANDEREN Leser (`sdk/external/aob_viewer/aob_parser.c`). Zwei unabhaengige
 * Leser desselben Formats muessen dieselbe Slot->Knoten-Abbildung liefern;
 * wo sie das nicht tun, ist einer falsch. Genau so ist (599) gefunden
 * worden -- ein Vergleich, den vorher niemand gezogen hatte, weil beide
 * Leser einzeln plausibel aussahen. */
static int dump_slots(const char *filter)
{
    scan_assets();
    int noskel = 0, ident = 0, shifted = 0, seen = 0;
    for (int i = 0; i < g_models.n; i++) {
        if (filter && !strstr(g_models.v[i], filter)) continue;
        seen++;
        static aob_model_t m;
        memset(&m, 0, sizeof(m));
        if (!aob_load(&m, g_models.v[i])) {
            printf("%s  NICHT GEPARST\n", g_models.v[i]);
            continue;
        }
        int slots = 0, bad = 0;
        for (int k = 0; k < AOB_MAX_BONE_SLOTS; k++) {
            if (m.slot_to_node[k] < 0) continue;
            slots++;
            if (m.slot_to_node[k] != k) bad = 1;
        }
        if (slots == 0) noskel++; else if (bad) shifted++; else ident++;
        printf("%s  knoten=%d  slots=%d  abbildung=%s\n", g_models.v[i], m.n_nodes,
               slots, slots == 0 ? "kein-skelett" : (bad ? "verschoben" : "identisch"));
    }
    printf("\n%d Dateien: %d ohne Skelett, %d identisch, %d VERSCHOBEN\n",
           seen, noskel, ident, shifted);
    return 0;
}

/* --posetest -- WELCHE Knoten eine Animation wirklich anfasst.
 *
 * Nicht hergeleitet, sondern gemessen: alle lokalen Matrizen vor dem
 * Setzen sichern, ein Bild setzen, vergleichen. Damit ist die Aussage
 * unabhaengig davon, ob der Animator ueber `nodes[bi]` oder ueber
 * `slot_to_node[bi]` geht -- sie zeigt nur, was hinterher anders ist.
 *
 * Gebraucht fuer (600): der Knochenindex eines Clips ist ein SLOT
 * (`FUN_8c0bfa3c` liest das Skelett in zwei flache, beim TREE bei 0
 * beginnende Felder). Wo Slot und Knotenindex auseinanderfallen -- bei
 * 10386 von 10443 Modellen -- posierte die alte Fassung die falschen. */
static int dump_posetest(const char *filter)
{
    scan_assets();
    int checked = 0, moved_total = 0;
    for (int i = 0; i < g_models.n; i++) {
        if (filter && !strstr(g_models.v[i], filter)) continue;
        static aob_model_t m;
        memset(&m, 0, sizeof(m));
        if (!aob_load(&m, g_models.v[i])) continue;
        collect_anims_for(g_models.v[i]);
        if (g_anim_files.n == 0) continue;

        aob_aoa_anim_t a;
        memset(&a, 0, sizeof(a));
        if (aob_aoa_load_any(g_anim_files.v[0], &a) != 0 || a.clip_count <= 0) continue;

        static float before[AOB_MAX_BONES][12];
        int n = m.n_nodes < AOB_MAX_BONES ? m.n_nodes : AOB_MAX_BONES;
        for (int k = 0; k < n; k++) memcpy(before[k], m.nodes[k].local_matrix, 48);

        aob_apply_animation_frame(&m, &a.clips[0], 0.25f);

        int lo = -1, hi = -1, moved = 0;
        for (int k = 0; k < n; k++)
            if (memcmp(before[k], m.nodes[k].local_matrix, 48) != 0) {
                moved++;
                if (lo < 0) lo = k;
                hi = k;
            }
        int slots = 0;
        for (int k = 0; k < AOB_MAX_BONE_SLOTS; k++) if (m.slot_to_node[k] >= 0) slots++;
        printf("%s\n  knoten=%d slots=%d clipknochen=%d -> %d Knoten bewegt, Bereich [%d..%d]\n",
               g_models.v[i], m.n_nodes, slots, a.clips[0].bone_count, moved, lo, hi);
        aob_aoa_anim_free(&a);
        checked++;
        moved_total += moved;
        if (checked >= 12) break;
    }
    printf("\n%d Modelle mit Clip geprueft, %d Knoten insgesamt bewegt\n",
           checked, moved_total);
    return 0;
}

static int selftest(void)
{
    printf("== asset_debug --selftest ==\n");
    printf("Wurzeln:\n");
    for (int i = 0; i < paths_asset_root_count(); i++)
        printf("  assets[%d] %s\n", i, paths_asset_root(i));

    scan_assets();
    printf("gefunden: %d .AOB, %d .ADP, %d .4XM\n",
           g_models.n, g_sounds.n, g_videos.n);

    int fails = 0;

    /* --- Modell + Animation --- */
    if (g_models.n == 0) { printf("MODELL: keine Datei -- uebersprungen\n"); }
    else {
        printf("MODELL[0] %s\n", g_models.v[0]);
        if (!aob_load(&g_model, g_models.v[0])) {
            printf("  FEHLER: aob_load\n"); fails++;
        } else {
            printf("  Ecken=%d Objekte=%d Knoten=%d Zeichenecken=%d\n",
                   g_model.total_vertices, g_model.n_objects, g_model.n_nodes,
                   g_model.n_draw_verts);
            if (g_model.total_vertices <= 0) { printf("  FEHLER: 0 Ecken\n"); fails++; }
        }
        collect_anims_for(g_models.v[0]);
        printf("  Animationen daneben: %d\n", g_anim_files.n);

        /* Ein Modell mit garantiert vorhandenen Clips zusaetzlich pruefen --
         * das erste .AOB der Liste hat oft keine Bewegung neben sich, und ein
         * Nullergebnis dort saegt am Mass, nicht an der Sache. */
        const char *jack = NULL;
        for (int i = 0; i < g_models.n; i++)
            if (strstr(g_models.v[i], "JACKHALFACTION.AOB")) { jack = g_models.v[i]; break; }
        if (jack) {
            printf("KONTROLLE %s\n", jack);
            if (!aob_load(&g_model, jack)) { printf("  FEHLER: aob_load\n"); fails++; }
            else printf("  Ecken=%d Objekte=%d Zeichenecken=%d\n",
                        g_model.total_vertices, g_model.n_objects, g_model.n_draw_verts);
            collect_anims_for(jack);
            printf("  Animationen daneben: %d\n", g_anim_files.n);
            if (g_anim_files.n > 0) {
                aob_aoa_anim_t a;
                memset(&a, 0, sizeof(a));
                if (aob_aoa_load_any(g_anim_files.v[0], &a) != 0) {
                    printf("  FEHLER: %s nicht lesbar\n", g_anim_files.v[0]); fails++;
                } else {
                    printf("  %s: %d Clip(s), Clip0 %d Bilder, %d Knochen, %d fps\n",
                           g_anim_files.v[0], a.clip_count, a.clips[0].frame_count,
                           a.clips[0].bone_count, a.clips[0].fps);
                    int posed = aob_apply_animation_frame(&g_model, &a.clips[0], 0.25f);
                    printf("  Pose bei t=0,25 s: %s\n", posed ? "gesetzt" : "NICHTS BEWEGT");
                    if (!posed) fails++;
                    aob_aoa_anim_free(&a);
                }
            }
        }
    }

    /* --- Klang --- */
    if (g_sounds.n == 0) { printf("KLANG: keine Datei -- uebersprungen\n"); }
    else {
        int n = 0, rate = 0, ch = 0;
        int16_t *pcm = audio64_decode_adp_file(g_sounds.v[0], &n, &rate, &ch);
        printf("KLANG[0] %s\n", g_sounds.v[0]);
        if (!pcm || n <= 0) { printf("  FEHLER: nicht dekodierbar\n"); fails++; }
        else printf("  %d Abtastwerte, %d Hz, %d Kanal(e), %.3f s\n",
                    n, rate, ch, (double)n / (double)(rate * (ch ? ch : 1)));
        free(pcm);
    }

    /* --- Film --- */
    if (g_videos.n == 0) { printf("FILM: keine .4XM gefunden -- uebersprungen\n"); }
    else {
        const char *path = g_videos.v[0];
        int w = 0, h = 0, has_audio = 0; float fps = 0.0f;
        printf("FILM[0] %s\n", path);
        if (!video_probe(path, &w, &h, &fps, &has_audio)) {
            printf("  FEHLER: ffprobe liefert nichts (ffmpeg installiert?)\n"); fails++;
        } else {
            printf("  %dx%d @ %.2f fps, Ton: %s\n", w, h, fps, has_audio ? "ja" : "nein");
            char *argv[] = { (char *)"ffmpeg", (char *)"-v", (char *)"error",
                             (char *)"-i", (char *)path,
                             (char *)"-f", (char *)"rawvideo",
                             (char *)"-pix_fmt", (char *)"rgb24",
                             (char *)"-", NULL };
            proc_t p;
            if (!proc_spawn(&p, argv)) { printf("  FEHLER: ffmpeg nicht startbar\n"); fails++; }
            else {
                /* Nicht EIN Rahmen, sondern die ersten 90 (drei Sekunden):
                 * "mittlere Helligkeit 0,0" im ersten Rahmen sieht genauso
                 * aus wie ein kaputter Dekoder, ist bei diesen Filmen aber
                 * der Normalfall. NACHGEMESSEN an SCENE0.4XM: die Aufblende
                 * dauert 44 Rahmen, also 1,5 s -- eine 30-Rahmen-Probe meldet
                 * dort "alles schwarz" und misst nur ihr eigenes Fenster.
                 * Gemessen wird das MAXIMUM ueber die Reihe. */
                size_t need = (size_t)w * h * 3;
                unsigned char *buf = (unsigned char *)malloc(need);
                int got = 0;
                double first = 0.0, best = 0.0;
                int best_at = -1;
                for (int fr = 0; fr < 90 && buf; fr++) {
                    size_t have = 0;
                    if (pipe_fill(p.fd, buf, need, &have, 5000) != 1) break;
                    long long sum = 0;
                    for (size_t k = 0; k < need; k++) sum += buf[k];
                    double mean = (double)sum / (double)need;
                    if (fr == 0) first = mean;
                    if (mean > best) { best = mean; best_at = fr; }
                    got++;
                }
                printf("  %d Rahmen a %zu Bytes gelesen; Helligkeit Rahmen 0 = %.1f, "
                       "hellster = %.1f (Rahmen %d)\n", got, need, first, best, best_at);
                if (got == 0)      { printf("  FEHLER: kein vollstaendiger Rahmen\n"); fails++; }
                else if (best <= 0.5) { printf("  FEHLER: alle %d Rahmen schwarz\n", got); fails++; }
                free(buf);
                proc_kill(&p);
            }
        }
    }

    printf("== %s ==\n", fails == 0 ? "alle Proben bestanden" : "PROBEN FEHLGESCHLAGEN");
    return fails == 0 ? 0 : 1;
}

/* ───────────────────────── main ─────────────────────────────────────────── */

int main(int argc, char **argv)
{
    int   want_selftest = 0;
    int   start_mode = 0;
    int   shot_frames = 0;
    float shot_after = 0.0f;
    const char *shot_path = NULL;

    for (int i = 1; i < argc; i++) {
        if      (!strcmp(argv[i], "--posetest"))
            return dump_posetest(i + 1 < argc && argv[i+1][0] != '-' ? argv[++i] : NULL);
        else if (!strcmp(argv[i], "--slots"))
            return dump_slots(i + 1 < argc && argv[i+1][0] != '-' ? argv[++i] : NULL);
        else if (!strcmp(argv[i], "--selftest")) want_selftest = 1;
        else if (!strcmp(argv[i], "--mode")  && i + 1 < argc) start_mode = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--shot")  && i + 1 < argc) shot_path = argv[++i];
        else if (!strcmp(argv[i], "--frames")&& i + 1 < argc) shot_frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--after") && i + 1 < argc) shot_after = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--pick")  && i + 1 < argc) g_pick = argv[++i];
        else if (!strcmp(argv[i], "--light") && i + 1 < argc) {
            g_light_preset = atoi(argv[++i]) % LIGHT_PRESET_N;
        }
        else {
            fprintf(stderr,
                "Aufruf: %s [--selftest] [--mode 0..3] [--pick NAMENSTEIL]\n"
                "        [--light 0..%d]\n"
                "        [--shot DATEI.ppm [--frames N] [--after SEKUNDEN]]\n",
                argv[0], LIGHT_PRESET_N - 1);
            return 1;
        }
    }

    /* Nur LESEN. `config_save()` wird hier bewusst nie gerufen -- die
     * `headhunter.cfg` gehoert dem Nutzer. Gebraucht werden daraus allein
     * asset_roots/ahf_roots (Suchwurzeln fuer die drei Korpora). */
    config_load("headhunter.cfg");
    paths_init();

    if (want_selftest) return selftest();

    scan_assets();
    printf("[scan] %d .AOB, %d .ADP, %d .4XM\n", g_models.n, g_sounds.n, g_videos.n);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    /* Kompatibilitaetsprofil, nicht Core: der Modellpfad kommt aus
     * `aob_viewer` und braucht Shader + VAOs (GLSL 3.30), die Kopfzeilen und
     * das Filmbild dagegen zeichnen ueber den festen Pfad. Beides gibt es
     * nur im Kompatibilitaetsprofil zusammen. */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    SDL_Window *win = SDL_CreateWindow(
        "Asset Debug -- Headhunter (Dreamcast)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        WIN_W, WIN_H, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }

    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    if (!ctx) { fprintf(stderr, "SDL_GL_CreateContext: %s\n", SDL_GetError()); return 1; }
    SDL_GL_MakeCurrent(win, ctx);
    SDL_GL_SetSwapInterval(1);

    printf("OpenGL: %s / GLSL %s\n", glGetString(GL_VERSION),
           glGetString(GL_SHADING_LANGUAGE_VERSION));

    g_sh_main = shader_compile(VERT_SRC, FRAG_SRC);
    g_sh_flat = shader_compile(VERT_SRC, FRAG_FLAT_SRC);
    if (!g_sh_main || !g_sh_flat) {
        fprintf(stderr, "Shader liessen sich nicht uebersetzen\n");
        return 1;
    }

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_PRIMITIVE_RESTART);
    glPrimitiveRestartIndex(0xFFFFFFFFu);
    glViewport(0, 0, g_win_w, g_win_h);

    printf("\nTasten:\n"
           "  0 / 1 / 2 / 3   Modus (Uebersicht / Modell / Klang / Film)\n"
           "  SPACE           naechste Datei im laufenden Modus\n"
           "  BACKSPACE       vorige Datei im laufenden Modus\n"
           "  A               Animation laden bzw. anhalten (Modus 1)\n"
           "  LINKS / RECHTS  Animation wechseln (Modus 1)\n"
           "  L               Lichtquelle wechseln (Modus 1)\n"
           "  W               Wiederholung an/aus (Modus 3)\n"
           "  R               Kamera zuruecksetzen (1) / nochmal abspielen (2)\n"
           "                  / Film von vorn (3)\n"
           "  Maus            ziehen = drehen, Rad = zoomen (Modus 1)\n"
           "  ESC / Q         beenden\n"
           "  (Start: --pick NAMENSTEIL waehlt die erste Datei, --light N das Licht)\n\n");

    if (start_mode >= 1 && start_mode <= 3) { g_mode = start_mode; mode_enter(g_mode); }

    Uint32 t_start = SDL_GetTicks();
    int frames = 0;

    while (g_running) {
        handle_events();

        if (g_mode == 1) { apply_light_preset((SDL_GetTicks() - t_start) / 1000.0f); mode1_update(); }
        if (g_mode == 3) video_pump();

        glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        if (g_mode == 1) mode1_draw();

        begin_2d();
        if (g_mode == 2) mode2_draw();
        if (g_mode == 3) mode3_draw();
        draw_hud();
        end_2d();

        frames++;
        /* `--shot`: ein Bild als PPM ablegen und beenden. Nur zum Pruefen
         * ohne Hand am Fenster -- der Normalbetrieb ist interaktiv.
         * `--after` gibt es, weil ein Zaehler ueber Schleifendurchlaeufe im
         * Modus 3 nichts ueber die Spielzeit sagt: das Bild haengt an der
         * Tonuhr, die in Echtzeit laeuft, waehrend die Schleife ohne
         * Bildsynchronisierung beliebig schnell dreht. */
        if (shot_path && frames >= (shot_frames > 0 ? shot_frames : 1) &&
            (SDL_GetTicks() - t_start) >= (Uint32)(shot_after * 1000.0f)) {
            glFinish();
            size_t n = (size_t)g_win_w * g_win_h * 3;
            unsigned char *px = (unsigned char *)malloc(n);
            if (px) {
                glReadPixels(0, 0, g_win_w, g_win_h, GL_RGB, GL_UNSIGNED_BYTE, px);
                FILE *f = fopen(shot_path, "wb");
                if (f) {
                    fprintf(f, "P6\n%d %d\n255\n", g_win_w, g_win_h);
                    for (int y = g_win_h - 1; y >= 0; y--)
                        fwrite(px + (size_t)y * g_win_w * 3, 1, (size_t)g_win_w * 3, f);
                    fclose(f);
                    printf("Bild geschrieben: %s (%dx%d)\n", shot_path, g_win_w, g_win_h);
                }
                free(px);
            }
            g_running = 0;
        }

        SDL_GL_SwapWindow(win);
    }

    mode_leave(g_mode);
    renderer_free(&g_scene);
    anim_unload();
    sl_free(&g_anim_files);
    sl_free(&g_models);
    sl_free(&g_sounds);
    sl_free(&g_videos);
    glDeleteProgram(g_sh_main);
    glDeleteProgram(g_sh_flat);
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
