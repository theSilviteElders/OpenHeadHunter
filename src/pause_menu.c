/* pause_menu.c -- siehe pause_menu.h. */

#include "pause_menu.h"
#include "aob_loader.h"
#include "game_mode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *dir, *name; float pos[3]; } PmWidget;

/* Erzeugt mit `python3 tools/extract_menu_layout.py --csv` aus
 * `FUN_8c083bcc`s 95 Aufrufen von `FUN_8c09ccac`. Reihenfolge ist die
 * AUFRUFreihenfolge des ROM -- sie ist zugleich die Zeichenreihenfolge,
 * denn jeder Aufruf schiebt sein Objekt auf denselben 2D-Stapel. */
static const PmWidget k_widgets[] = {
    { "IngameMenu\\", "BACK_neurolines_top", { 4.706999778747559f, 169.25999450683594f, -0.009999999776482582f } },
    { "IngameMenu\\", "BACK_Beehive", { 0.0f, 0.0f, 0.019999999552965164f } },
    { "IngameMenu\\", "BACK_panlayer", { 0.0f, 0.0f, 0.019999999552965164f } },
    { "IngameMenu\\", "BACK_ring", { 346.8290100097656f, -23.141000747680664f, 0.10000000149011612f } },
    { "IngameMenu\\", "TOP_frame", { -93.5999984741211f, 187.80299377441406f, -0.009999999776482582f } },
    { "IngameMenu\\", "TOP_plate", { -93.5999984741211f, 187.80299377441406f, -0.009999999776482582f } },
    { "IngameMenu\\", "TOP_submenu", { -227.10000610351562f, 131.30299377441406f, -0.009999999776482582f } },
    { "IngameMenu\\", "TOP_submenu", { -137.10000610351562f, 131.30299377441406f, -0.009999999776482582f } },
    { "IngameMenu\\", "TOP_submenu", { -47.099998474121094f, 131.30299377441406f, -0.009999999776482582f } },
    { "IngameMenu\\", "TOP_submenu", { 43.099998474121094f, 131.30299377441406f, -0.009999999776482582f } },
    { "IngameMenu\\", "TOP_submenu_plate", { -227.10000610351562f, 131.30299377441406f, -0.029999999329447746f } },
    { "IngameMenu\\", "TOP_submenu_plate", { -137.10000610351562f, 131.30299377441406f, -0.029999999329447746f } },
    { "IngameMenu\\", "TOP_submenu_plate", { -47.099998474121094f, 131.30299377441406f, -0.029999999329447746f } },
    { "IngameMenu\\", "TOP_submenu_plate", { 43.099998474121094f, 131.30299377441406f, -0.029999999329447746f } },
    { "IngameMenu\\", "TOP_text_data", { -138.60000610351562f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_data_hi", { -139.60000610351562f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_item", { -49.099998474121094f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_item_hi", { -49.099998474121094f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_map", { -227.10000610351562f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_map_hi", { -226.60000610351562f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_stat", { 39.900001525878906f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "TOP_text_stat_hi", { 39.400001525878906f, 186.30299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "BOTTOM_blue_bottom", { -4.099999904632568f, -195.19700622558594f, -0.019999999552965164f } },
    { "IngameMenu\\", "BOTTOM_blue_middle", { -4.099999904632568f, 129.80299377441406f, -0.019999999552965164f } },
    { "IngameMenu\\", "BOTTOM_blue_top", { -4.099999904632568f, 195.80299377441406f, -0.029999999329447746f } },
    { "IngameMenu\\", "BOTTOM_info_line", { -86.5999984741211f, -184.19700622558594f, -0.029999999329447746f } },
    { "IngameMenu\\", "BOTTOM_info_plate", { -86.5999984741211f, -184.19700622558594f, -0.03999999910593033f } },
    { "IngameMenu\\", "TOP_left", { 0.0f, 0.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "TOP_right", { 0.0f, 0.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "DATA_frame", { 0.0f, 0.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "DATA_frame_objective", { 0.0f, 0.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "DATA_button_a", { 90.0f, 87.0f, -0.029999999329447746f } },
    { "IngameMenu\\", "DATA_button_y", { 90.0f, -123.0f, -0.029999999329447746f } },
    { "IngameMenu\\", "ITEM_bluefade", { -182.5989990234375f, -18.69700050354004f, -0.029999999329447746f } },
    { "IngameMenu\\", "ITEM_frame", { -3.5999999046325684f, -17.69700050354004f, -0.019999999552965164f } },
    { "IngameMenu\\", "MAP_frame", { -3.5999999046325684f, -17.69700050354004f, -0.009999999776482582f } },
    { "IngameMenu\\", "MAP_arrows", { 0.0f, 0.0f, 0.0f } },
    { "IngameMenu\\", "savegame_frame", { 0.0f, 0.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "savegame_bottom", { 0.0f, 0.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, 71.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "SELECT_frame", { -227.10000610351562f, 102.0f, -0.029999999329447746f } },
    { "IngameMenu\\", "SELECT_frame", { -137.10000610351562f, 102.0f, -0.029999999329447746f } },
    { "IngameMenu\\", "SELECT_frame", { -47.099998474121094f, 102.0f, -0.029999999329447746f } },
    { "IngameMenu\\", "SELECT_frame", { 43.099998474121094f, 102.0f, -0.029999999329447746f } },
    { "IngameMenu\\", "SELECT_glow", { -227.10000610351562f, 131.30299377441406f, -0.05000000074505806f } },
    { "IngameMenu\\", "SELECT_glow", { -137.10000610351562f, 131.30299377441406f, -0.05000000074505806f } },
    { "IngameMenu\\", "SELECT_glow", { -47.099998474121094f, 131.30299377441406f, -0.05000000074505806f } },
    { "IngameMenu\\", "SELECT_glow", { 43.099998474121094f, 131.30299377441406f, -0.05000000074505806f } },
    { "IngameMenu\\", "SELECT_top_glow", { -227.10000610351562f, 188.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "SELECT_top_glow", { -138.10000610351562f, 188.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "SELECT_top_glow", { -49.099998474121094f, 188.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "SELECT_top_glow", { 40.0f, 188.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "SELECT_glow_long", { -182.0f, -8.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "SELECT_long", { -182.0f, -8.0f, -0.05000000074505806f } },
    { "IngameMenu\\", "DATA_arrow_up", { -183.0f, 73.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_down", { -183.0f, -126.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_up", { -138.0f, 73.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_up", { -228.0f, 73.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_down", { -138.0f, -128.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_down", { -228.0f, -128.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_up", { -235.0f, 0.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "DATA_arrow_down", { -235.0f, 0.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "STAT_frame", { -3.5999999046325684f, -17.69700050354004f, -0.03999999910593033f } },
    { "IngameMenu\\", "STAT_license", { 43.45500183105469f, 3.8489999771118164f, -0.019999999552965164f } },
    { "IngameMenu\\", "STAT_license_angela", { 43.45500183105469f, 3.8489999771118164f, -0.019999999552965164f } },
    { "IngameMenu\\", "EquippedWeapon", { 221.0f, 55.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -227.0f, 50.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -138.0f, 50.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "ITEM_select_bottom", { -227.0f, -27.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "ITEM_select_bottom", { -138.0f, -27.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "EquippedWeapon", { -227.0f, 33.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -227.0f, -27.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -227.0f, -87.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -227.0f, -147.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -138.0f, 33.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -138.0f, -27.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -138.0f, -87.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "EquippedWeapon", { -138.0f, -147.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "Cross", { -227.0f, 33.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -227.0f, -27.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -227.0f, -87.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -227.0f, -147.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -138.0f, 33.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -138.0f, -27.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -138.0f, -87.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "Cross", { -138.0f, -147.0f, -0.019999999552965164f } },
    { "IngameMenu\\", "submenu_arrow_right", { 0.0f, 130.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "submenu_arrow_left", { 0.0f, 130.0f, -0.03999999910593033f } },
    { "IngameMenu\\", "EquippedWeapon", { 221.0f, -105.0f, -0.009999999776482582f } },
    { "IngameMenu\\", "map_zoom_x", { -20.0f, 0.0f, 1.0f } },
    { "IngameMenu\\", "map_zoom_a", { 175.0f, 0.0f, 1.0f } },
    { "IngameMenu\\", "map_zoom_x", { 15.0f, 0.0f, 1.0f } },
    { "IngameMenu\\", "map_zoom_a", { 185.0f, 0.0f, 1.0f } },
    { "IngameMenu\\", "EquippedWeapon", { 221.0f, -27.0f, -0.009999999776482582f } },
    { "hud\\", "infinite", { 221.0f, -27.0f, 1.0f } },
};
#define PM_WIDGET_COUNT ((int)(sizeof(k_widgets) / sizeof(k_widgets[0])))

/* Die Meshes. Ein Modell je EINDEUTIGEM Namen -- `TOP_submenu` kommt
 * viermal vor (die vier Reiterknoepfe), `TOP_submenu_plate` ebenso, und
 * viermal dasselbe Mesh zu laden waere vierfacher Speicher fuer dieselben
 * Dreiecke. Die Tabelle behaelt trotzdem alle 95 Eintraege: sie ist die
 * Zeichenreihenfolge, und die Position gehoert zum Eintrag, nicht zum
 * Modell. */
#define PM_MODEL_MAX 64
static AOBModel *g_model[PM_MODEL_MAX];
static char      g_model_name[PM_MODEL_MAX][64];
static int       g_model_count;
static int       g_widget_model[PM_WIDGET_COUNT];   /* Index in g_model, -1 */
static int       g_loaded;

static int  g_open;
static PmTab g_tab = PM_TAB_DATA;
static float g_slide;          /* verbleibender Weg in Bildschirmbreiten */

int pause_menu_widget_count(void) { return PM_WIDGET_COUNT; }
int pause_menu_open(void)         { return g_open; }
PmTab pause_menu_tab(void)        { return g_tab; }
float pause_menu_slide(void)      { return g_slide; }

const char *pause_menu_widget_name(int i)
{ return (i >= 0 && i < PM_WIDGET_COUNT) ? k_widgets[i].name : NULL; }

int pause_menu_widget_pos(int i, float out[3])
{
    if (i < 0 || i >= PM_WIDGET_COUNT || !out) return 0;
    out[0] = k_widgets[i].pos[0];
    out[1] = k_widgets[i].pos[1];
    out[2] = k_widgets[i].pos[2];
    return 1;
}

int pause_menu_loaded_count(void)
{
    int i, n = 0;
    for (i = 0; i < PM_WIDGET_COUNT; i++) if (g_widget_model[i] >= 0) n++;
    return n;
}

void pause_menu_reset(void)
{
    int i;
    for (i = 0; i < g_model_count; i++) {
        if (g_model[i]) { aob_morph_free(g_model[i]); free(g_model[i]); g_model[i] = NULL; }
        g_model_name[i][0] = 0;
    }
    g_model_count = 0;
    for (i = 0; i < PM_WIDGET_COUNT; i++) g_widget_model[i] = -1;
    g_loaded = 0;
    g_open = 0;
    g_tab = PM_TAB_DATA;
    g_slide = 0.0f;
}

/* Findet oder laedt das Modell zu einem Namen. Ergebnis: Index oder -1. */
static int model_for(const char *dir, const char *name)
{
    char path[256];
    int i;
    AOBModel *m;
    for (i = 0; i < g_model_count; i++)
        if (strcmp(g_model_name[i], name) == 0) return i;
    if (g_model_count >= PM_MODEL_MAX) return -1;

    /* Derselbe Pfadbau wie im ROM: `OBJECT\` + verzeichnis + name. */
    snprintf(path, sizeof(path), "OBJECT\\%s%s.AOB", dir, name);
    m = (AOBModel *)malloc(sizeof(AOBModel));
    if (!m) return -1;
    if (!aob_load_quiet(path, m) || m->vertex_count == 0) {
        aob_morph_free(m); free(m);
        return -1;
    }
    i = g_model_count++;
    g_model[i] = m;
    snprintf(g_model_name[i], sizeof(g_model_name[i]), "%s", name);
    return i;
}

int pause_menu_init(int full_init)
{
    int i, n = 0;
    /* `full_init == 0` ist die "schon aufgebaut"-Fassung: das ROM ruft sie
     * in den Fortsetzungslevels eines Lizenzkapitels. Wenn schon geladen
     * ist, nichts noch einmal laden. */
    if (g_loaded && !full_init) return pause_menu_loaded_count();
    pause_menu_reset();
    for (i = 0; i < PM_WIDGET_COUNT; i++) {
        g_widget_model[i] = model_for(k_widgets[i].dir, k_widgets[i].name);
        if (g_widget_model[i] >= 0) n++;
    }
    g_loaded = 1;
    fprintf(stderr, "[pause] Widgetsatz: %d von %d Eintraegen haben ein Mesh "
            "(%d eindeutige Modelle, full_init=%d)\n",
            n, PM_WIDGET_COUNT, g_model_count, full_init);
    return n;
}

void pause_menu_set_tab(PmTab t)
{
    if (t < 0 || t >= PM_TAB_COUNT || t == g_tab) return;
    /* `FUN_8c087d28` schiebt den Anker um eine volle Bildschirmbreite je
     * Reiterwechsel -- der Weg ist also |neu - alt| Breiten, nicht eine. */
    {
        int d = (int)t - (int)g_tab;
        g_slide = (float)(d < 0 ? -d : d);
    }
    g_tab = t;
}

void pause_menu_tick(float dt)
{
    int mode = game_mode_get();
    int now  = (mode == PAUSE_MENU_GAME_MODE);
    if (now != g_open) {
        g_open = now;
        if (now) {
            /* Beim Oeffnen steht das Menue, es schiebt nicht. */
            g_slide = 0.0f;
            if (!g_loaded) pause_menu_init(1);
        }
    }
    if (!g_open) return;
    if (g_slide > 0.0f) {
        /* Der DC schiebt in Bildschritten; hier zeitbasiert, damit die
         * Geschwindigkeit nicht an der Bildrate haengt. Benannte
         * Abweichung -- die Dauer ist geschaetzt, nicht gemessen: das ROM
         * legt sie in FUN_8c087d28 fest, und die Zahl steht noch aus. */
        g_slide -= dt * 4.0f;
        if (g_slide < 0.0f) g_slide = 0.0f;
    }
}

/* ------------------------------------------------------------------ */

static int g_pm_fail;
static void pm_chk(int ok, const char *what)
{ if (!ok) { g_pm_fail++; fprintf(stderr, "[pause-test] ABWEICHUNG: %s\n", what); } }

/* HH_PAUSEMENU_TEST=1.
 *
 * Der Test prueft ZWEI Dinge getrennt: die Tabelle (die aus dem ROM
 * gezogen ist und ohne Archiv stimmen muss) und das Laden (das ein Archiv
 * mit `OBJECT/INGAMEMENU/` braucht). Ohne die Trennung wuerde ein Lauf im
 * falschen Archiv wie ein Tabellenfehler aussehen. */
void pause_menu_selftest(void)
{
    if (!getenv("HH_PAUSEMENU_TEST")) return;
    g_pm_fail = 0;

    /* --- die Tabelle, archivunabhaengig --- */
    fprintf(stderr, "[pause-test] Tabelle: %d Eintraege\n", pause_menu_widget_count());
    pm_chk(pause_menu_widget_count() == 95, "95 Eintraege, wie FUN_8c083bcc Aufrufe hat");

    {   /* Die vier Reiterknoepfe: gleicher Name, exakt PM_TAB_SPACING Abstand.
         * Das ist die Zahl, aus der die Reiterordnung ueberhaupt abgelesen
         * wurde -- steht sie nicht mehr, stimmt die Tabelle nicht. */
        int i, seen = 0;
        float x[PM_TAB_COUNT];
        for (i = 0; i < pause_menu_widget_count(); i++) {
            const char *n = pause_menu_widget_name(i);
            float p[3];
            if (!n || strcmp(n, "TOP_submenu") != 0) continue;
            if (seen < PM_TAB_COUNT && pause_menu_widget_pos(i, p)) x[seen++] = p[0];
        }
        fprintf(stderr, "[pause-test] TOP_submenu x: %.1f %.1f %.1f %.1f\n",
                seen > 0 ? x[0] : 0, seen > 1 ? x[1] : 0,
                seen > 2 ? x[2] : 0, seen > 3 ? x[3] : 0);
        pm_chk(seen == PM_TAB_COUNT, "genau vier Reiterknoepfe");
        if (seen == PM_TAB_COUNT) {
            int k, bad = 0;
            for (k = 1; k < PM_TAB_COUNT; k++) {
                float d = x[k] - x[k - 1];
                if (d < PM_TAB_SPACING - 0.2f || d > PM_TAB_SPACING + 0.2f) bad++;
            }
            pm_chk(bad == 0, "die vier Reiter stehen exakt PM_TAB_SPACING auseinander");
        }
    }

    {   /* Der Koordinatenraum ist um 0 zentriert -- ein Layout, das bei 0
         * anfinge, waere ein Vorzeichenfehler beim Ausziehen. */
        int i, neg_x = 0, neg_y = 0;
        float lo = 1e9f, hi = -1e9f;
        for (i = 0; i < pause_menu_widget_count(); i++) {
            float p[3];
            if (!pause_menu_widget_pos(i, p)) continue;
            if (p[0] < 0.0f) neg_x++;
            if (p[1] < 0.0f) neg_y++;
            if (p[0] < lo) lo = p[0];
            if (p[0] > hi) hi = p[0];
        }
        fprintf(stderr, "[pause-test] x von %.1f bis %.1f; %d Eintraege mit x<0, "
                "%d mit y<0\n", lo, hi, neg_x, neg_y);
        pm_chk(neg_x > 0 && neg_y > 0, "das Layout ist um 0 zentriert, nicht linksbuendig");
        pm_chk(lo > -400.0f && hi < 400.0f, "alles liegt in einer halben Bildbreite");
    }

    /* --- der Reiterzustand --- */
    {
        pause_menu_reset();
        pm_chk(pause_menu_tab() == PM_TAB_DATA, "es beginnt auf DATA");
        pm_chk(pause_menu_slide() == 0.0f, "und steht");
        pause_menu_set_tab(PM_TAB_MAP);
        fprintf(stderr, "[pause-test] DATA -> MAP: Reiter %d, Weg %.1f Breiten\n",
                (int)pause_menu_tab(), pause_menu_slide());
        pm_chk(pause_menu_tab() == PM_TAB_MAP, "der Reiter wechselt");
        pm_chk(pause_menu_slide() == 2.0f,
               "zwei Reiter weiter heisst zwei Bildschirmbreiten Weg");
        pause_menu_set_tab(PM_TAB_MAP);
        pm_chk(pause_menu_slide() == 2.0f, "derselbe Reiter startet nichts neu");
        pause_menu_set_tab((PmTab)99);
        pm_chk(pause_menu_tab() == PM_TAB_MAP, "ein ungueltiger Reiter tut nichts");
    }

    /* --- das Laden, nur wenn das Archiv es hergibt --- */
    {
        int n = pause_menu_init(1);
        if (n == 0) {
            fprintf(stderr, "[pause-test] kein Widget geladen -- das laufende Archiv "
                    "hat kein OBJECT/INGAMEMENU/, der Ladearm faellt aus\n");
        } else {
            fprintf(stderr, "[pause-test] geladen: %d von %d\n",
                    n, pause_menu_widget_count());
            /* 94 von 95 in BEACHAREA. Der eine Fehlende ist `hud\\infinite`
             * -- das einzige Widget ausserhalb von `IngameMenu\\`, und es
             * liegt im Archiv `HEADHUNTER`, nicht im Level. Eine echte
             * Archivgrenze, kein Ladefehler. */
            pm_chk(n >= 94, "94 der 95 Widgets finden ihr Mesh im Levelarchiv");
            /* Ein zweiter Aufruf mit full_init=0 darf NICHT neu laden --
             * genau dafuer gibt es das Argument. */
            {
                int again = pause_menu_init(0);
                pm_chk(again == n, "full_init=0 laedt nicht noch einmal");
            }
        }
    }
    pause_menu_reset();

    fprintf(stderr, "[pause-test] %s (%d Abweichungen)\n",
            g_pm_fail ? "FEHLER" : "in Ordnung", g_pm_fail);
}
