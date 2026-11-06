/* ui_marker.c -- siehe ui_marker.h. */

#include "ui_marker.h"
#include "ui_text.h"
#include "hud_sprite.h"
#include "ahf_manager.h"
#include "kamui2.h"
#include <GL/gl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"

/* `HH_UIMARKER_LOG=1` -- jeden Aufsatz und jedes Entfernen melden.
 *
 * Ohne das laesst sich "die APIs feuern nicht" nicht von "sie feuern und
 * das Modul schweigt" unterscheiden -- genau der Fehlschluss aus (559),
 * wo eine Protokollzeile nur den interessanten Fall druckte. */
static int uimark_log(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_UIMARKER_LOG"); on = (e && *e != '0'); }
    return on;
}

static UiMarker g_m[UI_MARKER_MAX];
static int      g_n;
static int      g_current = -1;

int ui_marker_count(void) { return g_n; }

const UiMarker *ui_marker_at(int index)
{ return (index >= 0 && index < g_n) ? &g_m[index] : NULL; }

int ui_marker_find(int key)
{
    int i;
    for (i = 0; i < g_n; i++) if (g_m[i].key == key) return i;
    return -1;
}

static void um_forget_objects(void);

void ui_marker_reset(void)
{
    um_forget_objects();
    memset(g_m, 0, sizeof(g_m));
    g_n = 0;
    g_current = -1;
}

int ui_marker_set(int key, int b, const float pos[3], float e, float d)
{
    int i = ui_marker_find(key);
    if (i < 0) {
        if (g_n >= UI_MARKER_MAX) {
            fprintf(stderr, "[uimark] Reihe voll (%d) -- Schluessel %d nicht "
                    "aufgenommen\n", UI_MARKER_MAX, key);
            return -1;
        }
        i = g_n++;
        g_m[i].key = key;
    }
    /* Der DC schreibt beim Treffer dieselben drei Felder wie beim Anhaengen
     * (+0x04, der Vektor, +0x14/+0x18) und laesst den Schluessel stehen. */
    g_m[i].b = b;
    if (pos) { g_m[i].pos[0] = pos[0]; g_m[i].pos[1] = pos[1]; g_m[i].pos[2] = pos[2]; }
    g_m[i].e = e;
    g_m[i].d = d;
    if (uimark_log())
        fprintf(stderr, "[uimark] Aufsatz Schluessel %d -> Platz %d (jetzt %d)\n",
                key, i, g_n);
    return i;
}

int ui_marker_remove(int key)
{
    int i = ui_marker_find(key), j;
    if (i < 0) return 0;
    /* NACHRUECKEN, nicht "den letzten in die Luecke". Der DC tut dasselbe;
     * seine Schleifengrenze liest dabei ueber den lebenden Bereich hinaus
     * (siehe ui_marker.h) -- das Ergebnis fuer jeden lebenden Eintrag ist
     * identisch, der Ueberlauf wird hier nicht nachgebaut. */
    for (j = i; j < g_n - 1; j++) g_m[j] = g_m[j + 1];
    g_n--;
    memset(&g_m[g_n], 0, sizeof(g_m[g_n]));
    if (uimark_log())
        fprintf(stderr, "[uimark] Schluessel %d entfernt (jetzt %d)\n", key, g_n);
    return 1;
}

void ui_marker_set_current(int key)
{
    g_current = key;
    if (uimark_log()) fprintf(stderr, "[uimark] gewaehlt: %d\n", key);
}
int  ui_marker_current(void)        { return g_current; }

int ui_marker_mark_current(void)
{
    const float pos[3] = { 0.0f, 0.0f, UI_MARKER_CUR_Z };
    if (g_current < 0) return -1;
    return ui_marker_set(g_current, 0, pos, UI_MARKER_CUR_E, UI_MARKER_CUR_D);
}

int ui_marker_unmark_current(void)
{
    if (g_current < 0) return 0;
    return ui_marker_remove(g_current);
}

/* ------------------------------------------------------------------ */

static int g_um_fail;
static void um_chk(int ok, const char *what)
{ if (!ok) { g_um_fail++; fprintf(stderr, "[uimark-test] ABWEICHUNG: %s\n", what); } }

void ui_marker_selftest(void)
{
    if (!getenv("HH_UIMARKER_TEST")) return;
    g_um_fail = 0;
    ui_marker_reset();

    /* Aufsatz: derselbe Schluessel zweimal ergibt EINEN Eintrag. */
    {
        float a[3] = { 1.0f, 2.0f, 3.0f };
        float b[3] = { 9.0f, 8.0f, 7.0f };
        ui_marker_set(100, 5, a, 0.5f, 0.25f);
        ui_marker_set(101, 6, a, 0.5f, 0.25f);
        ui_marker_set(100, 7, b, 1.5f, 2.5f);
        fprintf(stderr, "[uimark-test] nach 3 Aufsaetzen (100, 101, 100): %d Eintraege\n",
                ui_marker_count());
        um_chk(ui_marker_count() == 2, "der zweite Aufsatz auf 100 haengt nicht an");
        {
            const UiMarker *m = ui_marker_at(ui_marker_find(100));
            fprintf(stderr, "[uimark-test] Schluessel 100: b=%d pos=(%.1f,%.1f,%.1f) "
                    "e=%.2f d=%.2f\n", m ? m->b : -1,
                    m ? m->pos[0] : 0, m ? m->pos[1] : 0, m ? m->pos[2] : 0,
                    m ? m->e : 0, m ? m->d : 0);
            um_chk(m && m->b == 7 && m->pos[0] == 9.0f && m->e == 1.5f && m->d == 2.5f,
                   "der Aufsatz hat alle fuenf Felder ueberschrieben");
            um_chk(ui_marker_find(100) == 0,
                   "der aktualisierte Eintrag bleibt an seinem Platz");
        }
    }

    /* Entfernen: der Rest muss NACHRUECKEN, in Reihenfolge. Ein Test, der
     * nur den Zaehler prueft, liesse "den letzten in die Luecke schieben"
     * durchgehen -- eine andere Semantik mit derselben Zahl. */
    {
        float p[3] = { 0, 0, 0 };
        int i;
        ui_marker_reset();
        for (i = 0; i < 5; i++) ui_marker_set(200 + i, i, p, 0.0f, 0.0f);
        um_chk(ui_marker_remove(202), "202 wird gefunden");
        fprintf(stderr, "[uimark-test] nach Entfernen von 202: %d Eintraege, "
                "Schluessel %d %d %d %d\n", ui_marker_count(),
                ui_marker_at(0) ? ui_marker_at(0)->key : -1,
                ui_marker_at(1) ? ui_marker_at(1)->key : -1,
                ui_marker_at(2) ? ui_marker_at(2)->key : -1,
                ui_marker_at(3) ? ui_marker_at(3)->key : -1);
        um_chk(ui_marker_count() == 4, "der Zaehler sinkt um eins");
        um_chk(ui_marker_at(0)->key == 200 && ui_marker_at(1)->key == 201 &&
               ui_marker_at(2)->key == 203 && ui_marker_at(3)->key == 204,
               "der Rest rueckt in der Reihenfolge nach");
        um_chk(ui_marker_at(4) == NULL, "hinter dem Ende steht nichts");
        um_chk(!ui_marker_remove(202), "ein zweites Entfernen findet nichts mehr");
    }

    /* Das gewaehlte Objekt (API[279]/[280]/[281]) samt seiner Festwerte. */
    {
        const UiMarker *m;
        ui_marker_reset();
        um_chk(ui_marker_mark_current() < 0, "ohne Auswahl wird nichts markiert");
        ui_marker_set_current(42);
        um_chk(ui_marker_current() == 42, "die Auswahl wird gemerkt");
        um_chk(ui_marker_mark_current() >= 0, "mit Auswahl wird markiert");
        m = ui_marker_at(ui_marker_find(42));
        fprintf(stderr, "[uimark-test] markiertes Objekt 42: b=%d pos=(%.0f,%.0f,%.0f) "
                "e=%.1f d=%.1f\n", m ? m->b : -1,
                m ? m->pos[0] : 0, m ? m->pos[1] : 0, m ? m->pos[2] : 0,
                m ? m->e : 0, m ? m->d : 0);
        um_chk(m && m->b == 0 && m->pos[2] == UI_MARKER_CUR_Z &&
               m->e == UI_MARKER_CUR_E && m->d == UI_MARKER_CUR_D,
               "die Festwerte aus FUN_8c0269e8 stehen im Satz");
        um_chk(ui_marker_unmark_current() == 1, "das gewaehlte Objekt laesst sich loesen");
        um_chk(ui_marker_count() == 0, "danach ist die Reihe leer");
    }

    /* Kapazitaet: die Reihe darf nicht ueberlaufen. */
    {
        float p[3] = { 0, 0, 0 };
        int i, last;
        ui_marker_reset();
        for (i = 0; i < UI_MARKER_MAX; i++) ui_marker_set(1000 + i, 0, p, 0, 0);
        last = ui_marker_set(9999, 0, p, 0, 0);
        fprintf(stderr, "[uimark-test] Kapazitaet %d voll -> set() = %d\n",
                UI_MARKER_MAX, last);
        um_chk(last == -1 && ui_marker_count() == UI_MARKER_MAX,
               "die Reihe laeuft nicht ueber");
        /* Ein Aufsatz auf einen VORHANDENEN Schluessel muss auch bei voller
         * Reihe noch gehen -- er haengt ja nichts an. */
        um_chk(ui_marker_set(1000, 3, p, 0, 0) == 0,
               "ein Aufsatz auf einen vorhandenen Schluessel geht auch bei voller Reihe");
    }
    ui_marker_reset();

    fprintf(stderr, "[uimark-test] %s (%d Abweichungen)\n",
            g_um_fail ? "FEHLER" : "in Ordnung", g_um_fail);
}


/* ---- (692) the drawer's port ---------------------------------------- */

__attribute__((weak)) const char *asb_named_res_model_path(int handle) { (void)handle; return NULL; }
__attribute__((weak)) int asb_named_res_swap_in(int handle) { (void)handle; return 0; }

typedef struct { int key; HudSprite sp; int failed; } MarkerSprite;
static MarkerSprite g_sp[UI_MARKER_MAX];
static int          g_sp_n;
static int          g_hooked;

static void um_forget_objects(void)
{
    for (int i = 0; i < g_sp_n; i++) hud_sprite_free(&g_sp[i].sp);
    memset(g_sp, 0, sizeof(g_sp)); g_sp_n = 0;
}

static MarkerSprite *um_sprite_for(int key)
{
    for (int i = 0; i < g_sp_n; i++) if (g_sp[i].key == key) return &g_sp[i];
    if (g_sp_n >= UI_MARKER_MAX) return NULL;
    const char *path = asb_named_res_model_path(key);
    if (!path) return NULL;
    MarkerSprite *m = &g_sp[g_sp_n++];
    memset(m, 0, sizeof(*m));
    m->key = key;
    /* hud_sprite_load matches the basename inside the OPEN archive */
    const char *bn = strrchr(path, '\\'); bn = bn ? bn + 1 : path;
    char base[64]; snprintf(base, sizeof(base), "%s", bn);
    char *dot = strrchr(base, '.'); if (dot) *dot = 0;
    int swapped = asb_named_res_swap_in(key);
    int ok = hud_sprite_load(&m->sp, base);
    if (swapped) game_ahf_swap_restore();
    m->failed = !ok;
    if (uimark_log() || !ok)
        fprintf(stderr, "[uimarker] key %d -> '%s': %s (%d tri-verts, %.0fx%.0f)\n", key, path,
                ok ? "loaded" : "NOT FOUND", m->sp.count, m->sp.hw * 2, m->sp.hh * 2);
    return m;
}

/* FUN_8c0c36b4, as an overlay: (0,0) is the screen centre, y up, model
 * units are DC pixels (the menu meshes' own layout). */
static void um_draw(void)
{
    if (kmyOverlaySuppressed()) return;

    int any = 0;
    for (int k = 0; k < g_n; k++) if (g_m[k].b == 0) any = 1;
    if (!any) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int k = 0; k < g_n; k++) {
        const UiMarker *m = &g_m[k];
        if (m->b != 0) continue;
        MarkerSprite *ms = um_sprite_for(m->key);
        if (!ms || ms->failed) continue;
        int a = (int)(255.0f * m->d); if (a < 0) a = 0; if (a > 255) a = 255;
        unsigned int mod = ((unsigned int)a << 24) | 0x00FFFFFFu;
        /* (697) FUN_8c0c57ec adds the POSITION's y as is (screen down) and
         * negates only the model's own vertices (0x8c0c58a6..b0) -- the
         * "y up" this drawer assumed in (692) held for y == 0 alone. */
        float px = hox + (320.0f + m->pos[0]) * sx, py = hoy + (240.0f + m->pos[1]) * sy;
        hud_sprite_draw(&ms->sp, px, py, (m->e > 0.0f ? m->e : 1.0f) * sy, mod);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* (1001) Unter dem Bildschirmtext, wie auf der DC (ui_text.c): FUN_8c0c36b4
 * laeuft im 2D-Durchgang FUN_8c04dc12, der Text danach in FUN_8c04ddb4.
 * Ohne Textschicht, oder mit HH_UIMARKER_OVER_TEXT=1, als eigener Haken
 * nach dem Text -- der alte Weg, auf dem 5060HZ seinen Countdown verdeckte. */
static int um_over_text(void)
{
    static int e = -1;
    if (e < 0) e = getenv("HH_UIMARKER_OVER_TEXT") ? 1 : 0;
    return e || !ui_text_installed();
}
static void um_under_text(void) { if (!um_over_text()) um_draw(); }
static void um_overlay(void)    { if (um_over_text())  um_draw(); }

void ui_marker_sync(void)
{
    if (!g_hooked) {
        g_hooked = 1;
        ui_text_add_underlay(um_under_text);
        kmyAddOverlayHook(um_overlay);
    }
}
