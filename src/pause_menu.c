/* pause_menu.c -- siehe pause_menu.h. */

#include "hero_crouch.h"
#include "asset_index.h"
#include "document_db.h"
#include "licence_test.h"
#include "pause_menu.h"
#include "rumble.h"
#include "hud_sprite.h"   /* (1464) hud_sprite_bind_filter */
#include "hero_gear.h"
#include "asb_vm.h"
#include "object.h"
#include "obj_use.h"
#include "ahf_archive.h"
#include "paths.h"
#include "ahf_manager.h"
#include "inventory.h"
#include "punch_grid.h"
#include "quick_select.h"
#include "hero_weapon.h"
#include "objectives.h"
#include "document_screen.h"
#include "menu_options.h"
#include "skillpoint_hud.h"
#include "aob_loader.h"
#include "asw_loader.h"
#include "game_mode.h"
#include "kamui2.h"
#include "asb_level.h"
#include "title_screen.h"
#include <SDL2/SDL.h>
#include "interaction_mode.h"
#include "ui_text.h"
#include "locale.h"
#include "screen_fade.h"
#include "save_game.h"
#include "map_hud.h"
#include "seq_puzzle.h"
#include "hud_gauge.h"
#include "player_hp.h"
#include "lighting.h"   /* (1645) */
#include "video_mode.h"
#include "positional_audio.h"
#include "bike.h"

#include <GL/gl.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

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

    /* Eintrag 39 (`savegame_select`) ist der Rumpf einer SCHLEIFE, nicht
     * ein Widget: `FUN_8c083bcc` laeuft ihn achtmal
     * (`0x8c084254..0x8c084290`, `cmp/ge #8`) und legt die Zeiger als
     * Array bei `0x8c246100[i]` ab -- y = 71 - 20*i. Ein linearer
     * Befehlsscan sieht davon einen Aufruf; der Widgetsatz ist also 102
     * gross, nicht 95. Die sieben fehlenden stehen HINTEN, damit die
     * Indizes 0..94 und mit ihnen `k_widget_tabs` gueltig bleiben. */
    { "IngameMenu\\", "savegame_select", { -4.0f, 51.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, 31.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, 11.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, -9.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, -29.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, -49.0f, -0.10000000149011612f } },
    { "IngameMenu\\", "savegame_select", { -4.0f, -69.0f, -0.10000000149011612f } },
};
#define PM_WIDGET_COUNT ((int)(sizeof(k_widgets) / sizeof(k_widgets[0])))

/* Welcher Reiter zeichnet welches Widget -- Bit 0 MAP, 1 DATA, 2 ITEM,
 * 3 STAT (die ROM-Reihenfolge, siehe `PmTab`). Erzeugt mit `tools/extract_menu_layout.py --mask`, das jeden
 * `jsr FUN_8c0837ac` im ROM auf sein Widgetglobal zurueckrechnet.
 *
 * Eine 0 heisst NICHT "unsichtbar", sondern "von keinem der acht
 * gefundenen Zeichner angefasst" -- der Rahmen (`TOP_frame`, `BACK_*`,
 * `BOTTOM_*`) gehoert dazu und wird offenbar anderswo gezeichnet. Der
 * Zeichenpass behandelt 0 deshalb als "immer zeigen": eine offene Frage
 * darf nicht als Antwort auftreten. */
static const unsigned char k_widget_tabs[95] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x02, 0x02, 0x02, 0x07, 0x02,
    0x02, 0x02, 0x0d, 0x02, 0x0b, 0x04, 0x0e, 0x01, 0x07, 0x08, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x10, 0x10, 0x04, 0x04, 0x01,
    0x01, 0x02, 0x02, 0x00, 0x05, 0x0f, 0x0f, 0x0f, 0x05, 0x0f, 0x0f, 0x0f,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x10, 0x10, 0x04, 0x04, 0x04, 0x04,
    0x10, 0x10, 0x08, 0x08, 0x08, 0x04, 0x00, 0x00, 0x04, 0x04, 0x04, 0x04,
    0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04,
    0x04, 0x04, 0x02, 0x02, 0x0c, 0x02, 0x02, 0x01, 0x01, 0x0c, 0x0c,
};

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
static int       g_model_tex[PM_MODEL_MAX];   /* gebundene Texturen je Modell */
static int       g_pm_tex_noname, g_pm_tex_nofile;
static int       g_widget_model[PM_WIDGET_COUNT];   /* Index in g_model, -1 */
static int       g_loaded;
static int       g_pm_load_no;         /* counts pause_menu_init(), for pm_sort_widgets() */

static int  g_open;
static PmTab g_tab = PM_TAB_DATA;
/* Der Menueanker in Menueeinheiten -- die Portfassung von `DAT_8c14b73c`.
 * 0 heisst "steht"; ein Reiterwechsel setzt ihn auf +-PM_SLIDE_WIDTH, und
 * er laeuft in PM_SLIDE_STEP-Schritten je Bild auf 0 zu. */
static float g_anchor;
static float g_anchor_hold;    /* HH_PAUSEMENU_ANCHOR, nur zum Messen */
/* (1685) FUN_8c087ff4: waehrend eines Wechsels zeichnet das ROM ZWEI Seiten,
 * die alte (DAT_8c14b740) mit ihrem Anker b748 und die neue mit b74c; die
 * gemeinsamen Teile (Hintergrund, Reiterleiste, Ortsfeld, Anzeige) ohne
 * Anker.  Hier: der alte Reiter und die Richtung; der alte Anker ist
 * g_anchor - Richtung * 640. */
static int g_prev_tab = -1, g_slide_dir, g_pm_old_pass;
static int pm_twopage_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_TWOPAGE_OLD"); v = (e && e[0] == '1'); }
    return v;
}

int pause_menu_widget_count(void) { return PM_WIDGET_COUNT; }
int pause_menu_open(void)         { return g_open; }
PmTab pause_menu_tab(void)        { return g_tab; }
float pause_menu_slide(void)
{
    float a = g_anchor < 0.0f ? -g_anchor : g_anchor;
    return a / PM_SLIDE_WIDTH;      /* weiterhin in Bildschirmbreiten */
}
float pause_menu_anchor(void)     { return g_anchor; }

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

/* Nur die Meshes. Getrennt von `pause_menu_reset()`, weil `pause_menu_init()`
 * bis (582) das volle Reset rief -- und damit `g_open` und `g_tab` wieder
 * einriss, die `pause_menu_tick()` eine Zeile zuvor gerade gesetzt hatte.
 * Sichtbare Folge: beim ALLERERSTEN Oeffnen (Meshes noch nicht geladen)
 * blieb das Menue ein Bild lang zu, und der Reiter sprang auf MAP zurueck.
 * Gefunden hat das der Selbsttest aus (582), weil er die Taste wirklich
 * drueckt statt die Logik nachzubauen. */
static void pm_free_models(void)
{
    int i;
    g_pm_tex_noname = g_pm_tex_nofile = 0;
    for (i = 0; i < g_model_count; i++) {
        if (g_model[i]) { aob_morph_free(g_model[i]); free(g_model[i]); g_model[i] = NULL; }
        g_model_name[i][0] = 0;
    }
    g_model_count = 0;
    for (i = 0; i < PM_WIDGET_COUNT; i++) g_widget_model[i] = -1;
    g_loaded = 0;
}

void pause_menu_reset(void)
{
    pm_free_models();
    g_open = 0;
    g_tab = PM_TAB_MAP;
    g_anchor = 0.0f;
}

/* Findet oder laedt das Modell zu einem Namen. Ergebnis: Index oder -1. */
static int pm_equip_old(void);
static int pm_flash_old(void);
static int pm_is_stat_title(int i);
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
        /* (2003) hud\\infinite lies in HEADHUNTER.AHF, not in the menu's
         * archive: the on-disk index, as in hud_sprite_load() */
        char want[96], disk[1024];
        snprintf(want, sizeof(want), "%s.aob", name);
        if (pm_equip_old() || !asset_index_find(want, disk, sizeof(disk)) || !aob_load_disk(disk, m) || m->vertex_count == 0) {
            aob_morph_free(m); free(m);
            return -1;
        }
    }
    /* (579) Texturen gleich mitbinden. `aob_bind_textures()` baut denselben
     * Pfad wie das ROM (`HEADHUNTER\\TEXTURE\\<name>.PVR`) und faellt auf
     * den entpackten Baum zurueck, wenn die Datei in einem anderen Archiv
     * liegt -- was bei den Menue-Texturen der Normalfall ist. */
    aob_bind_textures(m);
    {   /* SELBST zaehlen, nicht den Rueckgabewert nehmen: der zaehlt auch
         * die TEXA-Rahmen mit und meldete "108 von 73 Oberflaechen" -- eine
         * Zahl, die auf den ersten Blick nach Erfolg aussieht und beim
         * zweiten gar nichts bedeutet. Gezaehlt wird, was der Zeichenpass
         * wirklich binden kann. */
        int t = 0, q;
        for (q = 0; q < m->surface_count; q++) {
            if (m->surf_vram[q]) { t++; continue; }
            /* Die Luecke trennen, nicht zaehlen: "kein NAME" ist ein
             * Parserbefund, "Name da, Datei nicht gefunden" ein
             * Archivbefund. Eine Summe aus beidem waere unbrauchbar. */
            if (m->surf_texture[q][0] == '\0') g_pm_tex_noname++;
            else {
                g_pm_tex_nofile++;
                if (g_pm_tex_nofile <= 12)
                    fprintf(stderr, "[pause] keine Textur fuer '%s' (%s, Oberflaeche %d)\n",
                            m->surf_texture[q], name, q);
            }
        }
        g_model_tex[g_model_count] = t;
    }
    i = g_model_count++;
    g_model[i] = m;
    snprintf(g_model_name[i], sizeof(g_model_name[i]), "%s", name);
    return i;
}

/* ── Stufe 2: der Zeichendurchgang (todo.md 566) ──────────────────────
 *
 * DIE MESHES LIEGEN IN DER XZ-EBENE. Gemessen an vier Widgets: `y` ist
 * ueberall exakt 0, die Ausdehnung steckt in `x` und `z`
 * (`TOP_FRAME` x -173,5..173,5, z -26,5..26,5). Also ist **Mesh-z die
 * Senkrechte** -- dasselbe, was `map_hud.c` fuer die Karte tut.
 *
 * Und die drei Positionsfloats teilen sich so auf:
 *
 *     pos[0]  waagerecht, zur Mesh-x addiert
 *     pos[1]  senkrecht,  zur Mesh-z addiert
 *     pos[2]  die Ebene (-0,1 bis 1,0) -- nur Reihenfolge, kein Ort
 *
 * Die Probe: `TOP_frame` steht bei pos[1] = 187,8, das ergibt bei 480
 * Zeilen `240 - 187,8 = 52` -- oben. Die vier Reiter bei 131,3 landen auf
 * 108,7, also darunter. Das ist die Anordnung, die die Namen versprechen.
 *
 * MASSSTAB: die Zahlen sind fuer 640x480. Skaliert wird mit
 * `min(breite/640, hoehe/480)`, damit das Seitenverhaeltnis bleibt und das
 * Menue auf jedem Fenster gleich aussieht.
 *
 * DIE EIGENE ORTHO ist nicht wahlfrei: ein Overlay-Haken erbt die
 * Matrizen, die `render_contexts()` hinterlassen hat, und das ist eine
 * 3D-Projektion. Genau daran hat `map_hud.c`s erste Fassung nichts
 * gezeichnet. */
#define PM_REF_W 640.0f
#define PM_REF_H 480.0f

static int g_draw_installed;

/* `HH_PAUSEMENU_FORCE=1` -- das Menue ohne Spielmodus 2 zeigen. Es LAEDT
 * dabei auch: der erste Anlauf zeichnete nichts, weil der Schalter nur das
 * Zeichnen erzwang, `API[289]` beim Kaltstart aber nie feuert und der
 * Selbsttest am Ende `pause_menu_reset()` ruft. Ein Erzwingen-Schalter, der
 * die halbe Kette erzwingt, zeigt nichts und sagt nicht warum. */
static int pm_force(void)
{
    static int on = -1;                                       /* 1 = at once, larger = from that frame */
    if (on < 0) { const char *e = getenv("HH_PAUSEMENU_FORCE"); on = e ? atoi(e) : 0; }
    return on > 0 && (on == 1 || (long)kmyGetFrameCount() >= on);
}

/* `HH_PAUSEMENU_TAB=0..3` waehlt beim Erzwingen den Reiter -- ohne das
 * zeigt der Schalter immer nur DATA, und die Reitermaske waere nicht zu
 * sehen, also auch nicht zu widerlegen. */
static void pm_force_tab(void)
{
    static int done;
    const char *e;
    if (done) return;
    done = 1;
    e = getenv("HH_PAUSEMENU_TAB");
    if (e && *e >= '0' && *e <= '3') g_tab = (PmTab)(*e - '0');
    /* `HH_PAUSEMENU_ANCHOR=<einheiten>` haelt den Anker fest, damit sich
     * ein Bild MITTEN im Schiebevorgang aufnehmen laesst. Ohne das waere
     * der Anker beim Aufnahmebild laengst 0 -- acht Bilder, und die
     * Aufnahme steht bei 60. */
    e = getenv("HH_PAUSEMENU_ANCHOR");
    if (e && *e) g_anchor_hold = (float)atof(e);
    /* (679) `HH_PAUSEMENU_SUB=0..3` the DATA sub-page when forcing */
    e = getenv("HH_PAUSEMENU_SUB");
    if (e && *e >= '0' && *e <= '3') pause_menu_set_data_submode(*e - '0');
}
/* ── Die Lizenztafel: `FUN_8c0877f6` ──────────────────────────────────
 *
 * (575). Der STAT-Zeichner `FUN_8c087998` ruft bei `0x8c087ab8` per `bsr`
 * die Funktion `FUN_8c0877f6`. Die zeichnet nichts -- sie schreibt in
 * `obj+0x1a4`, die **Sichtbarkeitsreihe je Oberflaeche** des Objekts, das
 * am Widget `STAT_license` (`0x8c246124`) haengt. Dasselbe Feld, das
 * `map_hud.c` fuer die Kartensymbole und `searchlight.h` fuer die
 * Kegelscheiben nennt; hier heisst es `AOBModel::surf_visible`.
 *
 * Der ROM-Rumpf, Befehl fuer Befehl:
 *
 *     stufe = (signed char)FUN_8c07107e(12)      // Zahlenflagge 12
 *     for (i = 0; i < objtyp->[6]; i++) reihe[i] = 0
 *     reihe[0]        = 0xff
 *     reihe[stufe+1]  = 0xff
 *     switch (stufe) {
 *       case -1:                       break;
 *       case 0:  reihe[6] = reihe[7] = 0xff;                       break;
 *       case 1:
 *       case 2:  reihe[6] = reihe[7] = reihe[8] = 0xff;            break;
 *       case 3:
 *       case 4:  reihe[6] = reihe[7] = reihe[8] = reihe[9] = 0xff; break;
 *     }
 *
 * Zahlenflagge 12 ist die Lizenzstufe -- dieselbe, die
 * `licence_progress_evaluate()` in `licence.c` fortschreibt (Gruppen 0..3,
 * Startwert -1). Die Faelle 0..3 sind also die im Spiel erreichbaren; der
 * Fall 4 steht im ROM, wird aber von `licence.c` nie erzeugt.
 *
 * `STAT_LICENSE.AOB` hat GENAU zehn Oberflaechen, und der Spiel-Parser
 * liefert sie in dieser Reihenfolge (gemessen mit `./aob_walk --surfaces`,
 * Indexzahlen 20/4/4/4/12/4/4/4/4/12 -- dieselbe Signatur wie im
 * Vorabexport, also stimmen beide Parser ueberein):
 *
 *     0 STAT_license        der Rahmen       (immer sichtbar)
 *     1 stat_license_c      Rang C  \
 *     2 stat_license_b      Rang B   |  vier schmale Zeichen, alle am
 *     3 stat_license_a      Rang A   |  selben Ort (x -40, z -4)
 *     4 stat_license_aa     Rang AA /
 *     5 stat_license_star1  \
 *     6 stat_license_star2   |  eine Reihe von vier Sternen darueber
 *     7 stat_license_star3   |  (z +44), star1 rechts, star4 links
 *     8 stat_license_star4  /
 *     9 "arne bana"         so breit und so platziert wie `aa`
 *
 * ZWEI STELLEN, DIE NICHT AUFGEHEN, und die hier als offene Frage stehen
 * statt als Deutung: `stat_license_star1` wird in keiner erreichbaren
 * Stufe gesetzt (nur im ROM-Fall 4), und `arne bana` liegt genau auf
 * `stat_license_aa`, wird aber in Stufe 3 zusaetzlich zu ihm eingeblendet.
 * Beides ist unverdaechtig NICHT durch eine schoenere Zuordnung zu
 * beheben: die Oberflaechenreihenfolge ist an den Indexzahlen gemessen,
 * die Byteversaetze stehen als `mov.b r0,@(disp,rN)` im ROM. Was hier
 * fehlt, ist eine ANSICHT -- deshalb `HH_PAUSEMENU_TIER`. */
#define PM_TIER_ALL 99      /* Messwert, keine ROM-Stufe: alles sichtbar */

static int pm_licence_tier(void)
{
    const char *e = getenv("HH_PAUSEMENU_TIER");
    /* `HH_PAUSEMENU_TIER=all` ist die KONTROLLE, nicht eine weitere Stufe:
     * sie blendet alle zehn Oberflaechen ein. Ohne sie misst ein Vergleich
     * zweier Stufen nur den Unterschied zwischen zwei Auswahlen -- und wenn
     * der (wie hier) im Bildrauschen verschwindet, ist nicht zu sagen, ob
     * die Regel wirkt oder ob an dieser Stelle ueberhaupt nichts steht.
     * Der Arm, der ANSCHLAGEN MUSS. */
    if (e && !strcmp(e, "all")) return PM_TIER_ALL;
    if (e && *e) return atoi(e);
    return (signed char)asb_numbered_flag_query(12);
}

/* Fuellt `out` mit der Sichtbarkeit je Oberflaeche und gibt zurueck, wie
 * viele gesetzt sind. Getrennt von der Anwendung, damit der Selbsttest die
 * Regel ohne geladenes Archiv pruefen kann -- ohne Mesh gaebe es sonst
 * nichts zu messen, und der Test wuerde still bestehen. */
int pause_menu_licence_mask(int tier, unsigned char out[PM_LICENCE_SURFACES])
{
    int i, n = 0;
    memset(out, 0, PM_LICENCE_SURFACES);
    if (tier == PM_TIER_ALL) {
        memset(out, 1, PM_LICENCE_SURFACES);
        return PM_LICENCE_SURFACES;
    }
    out[0] = 1;
    if (tier + 1 >= 0 && tier + 1 < PM_LICENCE_SURFACES) out[tier + 1] = 1;
    switch (tier) {
    case 0:            out[6] = out[7] = 1; break;
    case 1: case 2:    out[6] = out[7] = out[8] = 1; break;
    case 3: case 4:    out[6] = out[7] = out[8] = out[9] = 1; break;
    default:           break;                     /* -1 und alles daneben */
    }
    for (i = 0; i < PM_LICENCE_SURFACES; i++) n += out[i];
    return n;
}

static int g_licence_tier_applied = -99;

static void pm_apply_licence_tier(void)
{
    unsigned char want[PM_LICENCE_SURFACES];
    AOBModel *m;
    int mi = g_widget_model[PM_WIDGET_STAT_LICENSE], tier, si;

    if (mi < 0) return;
    m = g_model[mi];
    if (!m) return;
    tier = pm_licence_tier();
    if (tier == g_licence_tier_applied) return;
    g_licence_tier_applied = tier;
    pause_menu_licence_mask(tier, want);
    for (si = 0; si < m->surface_count && si < PM_LICENCE_SURFACES; si++)
        m->surf_visible[si] = want[si];
    /* Mehr Oberflaechen als die zehn erwarteten waeren ein anderes Asset --
     * dann lieber alles zeigen als still die Haelfte schlucken. */
    for (; si < m->surface_count; si++)
        m->surf_visible[si] = 1;
    fprintf(stderr, "[pause] Lizenzstufe %d: Oberflaechen", tier);
    for (si = 0; si < PM_LICENCE_SURFACES; si++) if (want[si]) fprintf(stderr, " %d", si);
    fprintf(stderr, "\n");
}

/* ── Die Textschicht der Reiter (todo.md 583) ─────────────────────────
 *
 * Die vier Reiterzeichner rufen drei Funktionen mit derselben Signatur:
 *
 *     FUN_8c0e8460(schriftNAME, x, y, farbe, text)
 *     FUN_8c0e9168(...)   FUN_8c0e9598(...)
 *
 * `param_1` ist ein Zeiger auf einen NAMEN, kein Handle -- an den neun
 * beobachteten Adressen stehen Zeichenketten. `ui_text_draw_now()` hat
 * genau diese Signatur, inklusive des 640x480-Raums.
 *
 * Erhoben mit `python3 tools/extract_menu_layout.py --text` (49 Stellen).
 * Was daraus im ROM steht und hier drinsteht: SCHRIFT, y und FARBE. Was
 * NICHT drinsteht: der Text. Er ist das fuenfte Argument, liegt auf dem
 * Stack und zeigt durchweg nach `0x8c2e....` -- RAM, zur Laufzeit gefuellt.
 * Ihn zu erraten waere genau der Fehler aus [[project_api_name_is_not_evidence]];
 * die Slots bleiben leer, bis eine Quelle sie fuellt.
 *
 * BERICHTIGT gegenueber (583): x ist sehr wohl aufloesbar, und die
 * vermutete "Laufzeitrechnung zur Zentrierung" steht nicht in x. Sie
 * steckt in der WAHL DES ZEICHNERS -- die drei sind kein Zufall, sie
 * sind die drei Ausrichtungen:
 *
 *     FUN_8c0e8460   x_start = x                  linksbuendig
 *     FUN_8c0e9168   x_start = x - breite/2       zentriert
 *     FUN_8c0e9598   x_start = x - breite         rechtsbuendig
 *
 * Bodenprobe im Maschinencode, nicht in Ghidras C: bei `8c0e920c` steht
 * `cmp/gt r0,r3 ; addc r3,r0 ; shar r0` (Division durch 2, zur Null hin)
 * vor dem `sub r0,r2`; bei `8c0e963c` fehlt genau dieses Trio und `sub`
 * kommt direkt. Die Breite kommt aus `FUN_8c0e9c70` (eine Zeile), nicht
 * aus `FUN_8c0e9ab4` (Maximum ueber alle Zeilen) -- letzteres benutzen
 * die Aufrufer fuer etwas anderes, siehe unten.
 *
 * `-1` heisst weiterhin "im ROM nicht aufloesbar"; gezeichnet wird dann
 * bei 320.
 *
 * Was `FUN_8c0e9ab4` (die 256-Byte-Breitentabelle bei `+0x202a`) dann
 * tut, war die offene Frage aus (586). Sie hat vier Antworten, alle im
 * ROM belegt, KEINE davon Zentrierung -- die macht ja der Zeichner:
 *
 *   FLIESSSATZ  `FUN_8c0866a4`: `x = anker + breite(etikett) + 0x131`
 *               -- der Wert steht 5 Pixel hinter seinem Etikett, das bei
 *               anker+300 beginnt. Auch `FUN_8c0e3e74`, `FUN_8c0ea794`.
 *   KASTENMASS  `FUN_8c0854c0`: Kastenbreite = max(breite(z1), breite(z2)),
 *               weitergereicht an `FUN_8c084f94` -- der Modaldialog waechst
 *               mit seinem Text. Auch `FUN_8c0c8130`.
 *   UMBRUCH     `FUN_8c0947ce`: `while (breite > 0x1d6) letztes Wort
 *               abschneiden` -- 470 Pixel, Zeilenabstand 0x14.
 *   ZENTRIERUNG `FUN_8c11bba8`: `x = ((0xa2 - breite) >> 1) + basis + 0x38`
 *               -- von Hand, in einem 162 Pixel breiten Kasten, weil dieser
 *               Aufrufer den linksbuendigen Zeichner benutzt.
 *
 * NEBENBEFUND, unbehoben: `FUN_8c0e9598` rechnet nur fuer die ERSTE Zeile
 * `x - breite`; nach jedem `\n` nimmt es `x - breite/2`. Das ist im
 * Maschinencode so (8c0e9644 gegen 8c0e97f0), also ein echter ROM-Fehler
 * und kein Ghidra-Artefakt. Er faellt nirgends auf, weil beide
 * rechtsbuendigen Stellen des Pausenmenues einzeilig sind.
 *
 * ZWEI FARBEN, mehr gibt es nicht: `ffffffff` weiss und `ff73c5bb` tuerkis.
 * Tuerkis sitzt durchgehend auf den Abschnittsueberschriften (y 140, 219,
 * 220, 298, 299, 318), weiss auf allem anderen.
 *
 * y 100 und y 415 kommen in ALLEN VIER Reitern vor -- Kopf- und Fusszeile.
 * Die Fusszeile ist ueberall dieselbe: `Font_menu`, x 233, y 415, weiss. */
/* PM_ALIGN_L/C/R: pause_menu.h (670) */

/* `flow_from`: -1, oder der Index des Slots, HINTER den diese Zeile
 * gesetzt wird -- `x = anker + 300 + breite(etikett) + 5`. Vier Stellen im
 * DATA-Reiter: die Optionswerte haengen hinter ihrem Etikett
 * (`VIBRATION   on off`). Eine Tabelle fester x-Werte kann das nicht
 * ausdruecken; ohne dieses Feld stand dort ein Wert, der nur der feste
 * Summand war -- eine Untergrenze, die sich als Wert ausgab. */
typedef struct { unsigned char tab; const char *font; short x, y;
                 unsigned char anchored; unsigned int argb; short row;
                 unsigned char align; short flow_from; } PmTextSlot;

#define PM_CYAN 0xff73c5bbu
#define PM_WHITE 0xffffffffu

static const PmTextSlot k_text_slots[] = {
    /* MAP -- 4 Zeilen */
    { PM_TAB_MAP, "font_small",  92, 100, 1, PM_WHITE,  14, PM_ALIGN_C, -1 },   /* Map */
    { PM_TAB_MAP, "font_estilesmall", 455, 354, 1, PM_WHITE, 159, PM_ALIGN_L, -1 },   /* IN */
    { PM_TAB_MAP, "font_estilesmall", 524, 354, 1, PM_WHITE, 160, PM_ALIGN_L, -1 },   /* OUT */
    { PM_TAB_MAP, "font_menu", 233, 415, 0, PM_WHITE,  -1, PM_ALIGN_C, -1 },
    /* DATA -- 26 Zeilen */
    { PM_TAB_DATA, "font_small",  92, 100, 1, PM_WHITE,   4, PM_ALIGN_C, -1 },   /* Database */
    { PM_TAB_DATA, "font_small", 183, 100, 1, PM_WHITE,  16, PM_ALIGN_C, -1 },   /* Objective */
    { PM_TAB_DATA, "font_small", 273, 100, 1, PM_WHITE,  21, PM_ALIGN_C, -1 },   /* Save */
    { PM_TAB_DATA, "font_small", 361, 100, 1, PM_WHITE,  33, PM_ALIGN_C, -1 },   /* Options */
    { PM_TAB_DATA, "font_small", 135, 140, 1, PM_CYAN ,   4, PM_ALIGN_C, -1 },   /* Database */
    { PM_TAB_DATA, "font_small", 320, 140, 1, PM_CYAN ,  17, PM_ALIGN_C, -1 },   /* Objectives */
    { PM_TAB_DATA, "font_small", 320, 140, 1, PM_CYAN ,  33, PM_ALIGN_C, -1 },   /* Options */
    { PM_TAB_DATA, "font_options_big", 320, 180, 0, PM_WHITE, 126, PM_ALIGN_C, -1 },   /* INSERT DISC 2 */
    { PM_TAB_DATA, "font_estile",  -1, 210, 1, PM_WHITE,  -1, PM_ALIGN_L, 14 },   /* x im ROM nicht aufloesbar, x = anker+300+? */
    { PM_TAB_DATA, "font_estile", 100, 210, 1, PM_WHITE,  67, PM_ALIGN_L, -1 },   /* AUDIO */
    { PM_TAB_DATA, "font_estile", 300, 210, 1, PM_WHITE,  66, PM_ALIGN_L, -1 },   /* stereo */
    { PM_TAB_DATA, "font_estile",  -1, 240, 1, PM_WHITE,  68, PM_ALIGN_L, 17 },   /* off, x = anker+300+? */
    { PM_TAB_DATA, "font_estile", 100, 240, 1, PM_WHITE,  70, PM_ALIGN_L, -1 },   /* VIBRATION */
    { PM_TAB_DATA, "font_estile", 300, 240, 1, PM_WHITE,  69, PM_ALIGN_L, -1 },   /* on */
    { PM_TAB_DATA, "font_menu", 320, 240, 0, PM_WHITE, 128, PM_ALIGN_C, -1 },   /* and change the disc. After replacing Disc 1 */
    { PM_TAB_DATA, "font_menu", 320, 260, 0, PM_WHITE, 129, PM_ALIGN_C, -1 },   /* with Disc 2, close the disc door. */
    { PM_TAB_DATA, "font_estile",  -1, 270, 1, PM_WHITE,  68, PM_ALIGN_L, 22 },   /* off, x = anker+300+? */
    { PM_TAB_DATA, "font_estile", 100, 270, 1, PM_WHITE, 114, PM_ALIGN_L, -1 },   /* SUBTITLE */
    { PM_TAB_DATA, "font_estile", 300, 270, 1, PM_WHITE,  69, PM_ALIGN_L, -1 },   /* on */
    { PM_TAB_DATA, "font_estile",  -1, 300, 1, PM_WHITE,  32, PM_ALIGN_L, 24 },   /* static, x = anker+300+? */
    { PM_TAB_DATA, "font_estile", 300, 300, 1, PM_WHITE,  31, PM_ALIGN_L, -1 },   /* rotating */
    { PM_TAB_DATA, "font_small", 320, 338, 1, PM_WHITE, 144, PM_ALIGN_C, -1 },   /* Save could not complete correctly. */
    { PM_TAB_DATA, "font_small", 320, 338, 1, PM_WHITE, 102, PM_ALIGN_C, -1 },   /* Saving, do not turn the power off or remove the memory card. */
    { PM_TAB_DATA, "font_estile", 300, 350, 1, PM_WHITE,  21, PM_ALIGN_R, -1 },   /* Save */
    { PM_TAB_DATA, "font_estile", 340, 350, 1, PM_WHITE,   2, PM_ALIGN_L, -1 },   /* Cancel */
    { PM_TAB_DATA, "font_menu", 233, 415, 0, PM_WHITE,  -1, PM_ALIGN_C, -1 },
    /* ITEM -- 8 Zeilen */
    { PM_TAB_ITEM, "font_small",  93, 100, 1, PM_WHITE,  10, PM_ALIGN_C, -1 },   /* Inventory */
    { PM_TAB_ITEM, "font_small",  91, 140, 1, PM_CYAN ,  11, PM_ALIGN_C, -1 },   /* Item -- (1636) 0x8c085626: G_8c2e2f38 bei Anker+91, fehlte */
    { PM_TAB_ITEM, "font_small", 181, 140, 1, PM_CYAN ,  20, PM_ALIGN_C, -1 },   /* Weapon */
    { PM_TAB_ITEM, "font_small", 540, 140, 1, PM_CYAN ,  20, PM_ALIGN_C, -1 },   /* Weapon */
    { PM_TAB_ITEM, "font_small", 540, 219, 1, PM_CYAN ,   1, PM_ALIGN_C, -1 },   /* Ammo */
    { PM_TAB_ITEM, "font_small", 540, 298, 1, PM_CYAN ,  11, PM_ALIGN_C, -1 },   /* Item */
    { PM_TAB_ITEM, "font_menu", 481, 352, 1, PM_WHITE,  -1, PM_ALIGN_R, -1 },
    { PM_TAB_ITEM, "font_menu", 233, 415, 0, PM_WHITE,  -1, PM_ALIGN_C, -1 },
    /* STAT -- 8 Zeilen */
    { PM_TAB_STAT, "font_small",  92, 100, 1, PM_WHITE,  25, PM_ALIGN_C, -1 },   /* Status */
    { PM_TAB_STAT, "font_small", 356, 140, 1, PM_CYAN ,   9, PM_ALIGN_C, -1 },   /* Headhunter License */
    { PM_TAB_STAT, "font_small", 540, 140, 1, PM_CYAN ,  20, PM_ALIGN_C, -1 },   /* Weapon */
    { PM_TAB_STAT, "font_small", 540, 220, 1, PM_CYAN ,   1, PM_ALIGN_C, -1 },   /* Ammo */
    { PM_TAB_STAT, "font_small", 540, 299, 1, PM_CYAN ,  11, PM_ALIGN_C, -1 },   /* Item */
    { PM_TAB_STAT, "font_small", 356, 318, 1, PM_CYAN ,  12, PM_ALIGN_C, -1 },   /* Skill points */
    { PM_TAB_STAT, "font_estile", 356, 348, 1, PM_WHITE,  -1, PM_ALIGN_C, -1 },
    { PM_TAB_STAT, "font_menu", 233, 415, 0, PM_WHITE,  -1, PM_ALIGN_C, -1 },
    /* (1342) von Hand angehaengt (hinten, damit die flow_from-Indizes
     * stimmen): FUN_8c086326, die Zielseite. */
    { PM_TAB_DATA, "font_estilesmall", 420, 354, 1, PM_WHITE,  34, PM_ALIGN_L, -1 },   /* (1342) UP, FUN_8c086326 */
    { PM_TAB_DATA, "font_estilesmall", 514, 354, 1, PM_WHITE,  35, PM_ALIGN_L, -1 },   /* (1342) DOWN */
};
/* 45 Slots, erzeugt mit extract_menu_layout.py --slots */
#define PM_TEXT_SLOTS ((int)(sizeof k_text_slots / sizeof k_text_slots[0]))

/* Gehoert der Slot der Optionsseite? Erkannt an Schrift und Hoehe -- die
 * vier Zeilen aus `FUN_8c0866a4`s Zweig 3. */
static int pm_slot_is_option_row(int i)
{
    short y = k_text_slots[i].y;
    if (k_text_slots[i].tab != PM_TAB_DATA) return 0;
    if (strcmp(k_text_slots[i].font, "font_estile") != 0) return 0;
    return y == 0xd2 || y == 0xf0 || y == 0x10e || y == 300;
}

static char g_slot_text[PM_TEXT_SLOTS][96];

/* `DAT_8c14da20` -- die Unterauswahl des DATA-Reiters. */
static int g_data_sub = PM_DATA_DATABASE;

/* (679) The DATA tab's slots that FUN_8c0866a4 draws only on ONE sub-page
 * or under a condition.  The table lists every text the function can
 * draw; before this every one of them showed at once -- "INSERT DISC 2",
 * "Saving, do not turn the power off", Save/Cancel and the three page
 * headers stacked on top of each other. */
static int pm_objpage_old(void)   /* (1342) HH_PM_OBJPAGE_OLD=1: Zielseite ohne Blaettern/UP/DOWN */
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_OBJPAGE_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static int g_save_prompt;       /* DAT_8c14da9c */
static int g_save_msg;          /* 0 none, 102 saving, 144 failed */
static int pm_slot_shown(int i)
{
    const PmTextSlot *t = &k_text_slots[i];
    if (t->tab != PM_TAB_DATA) return 1;
    if (t->y == 140) {                          /* the page headers in cyan */
        if (t->row == 4)  return g_data_sub == PM_DATA_DATABASE;
        if (t->row == 17) return g_data_sub == PM_DATA_OBJECTIVE;
        if (t->row == 33) return g_data_sub == PM_DATA_OPTIONS;
    }
    if (t->y == 354 && (t->row == 34 || t->row == 35)) return g_data_sub == PM_DATA_OBJECTIVE && !pm_objpage_old();   /* (1342) */
    if (t->row == 126 || t->row == 128 || t->row == 129) return 0;   /* the disc swap (DAT_8c14d784), no PC shape */
    if (t->y == 338) return g_data_sub == PM_DATA_SAVE && g_save_msg == t->row;
    if (t->y == 350 && (t->row == 21 || t->row == 2)) return 0;      /* pm_save_draw colours the prompt itself */
    return 1;
}

/* `DAT_8c14da20` -- die Unterauswahl des DATA-Reiters. */
static int g_save_cur;          /* (679) DAT_8c14da48 */
static void pm_save_draw(float a);
static void pm_item_draw(float a);
static void pm_item_preview_draw(float a);
static void pm_hero_preview_draw(float a);   /* (1640) */
static AOBModel *g_prev_model;     /* (845) _DAT_8c246074's model */
static int g_item_state;          /* (836) DAT_8c14da60 */
static int g_item_use_on;         /* (847) DAT_8c14da50: the item to use on an object */
static int g_item_col;            /* DAT_8c14da5c */
/* (1689) Das Rollen der Ringspalte beim Blaettern: DAT_8c14da68[Spalte]
 * (Versatz) und DAT_8c14da70[Spalte] (Schritt).  Runter (FUN_8c083ab0(0))
 * setzt -60/+10 (0x8c08972e/0x8c089738), hoch +60/-10 (0x8c089896/
 * 0x8c0898a0); der Zeichner FUN_8c0854c0 (0x8c085794..) addiert je Bild
 * den Schritt, bei 0 endet es, und gibt den Versatz FUN_8c0837f8 als
 * y-Zugabe fuer jedes Ringsymbol (0x8c2460a4) und jede Sperrmarke
 * (0x8c2460d0).  60 = ein Feld (y 33/-27/-87/-147).  HH_PM_RING_SLIDE_OLD=1
 * = ohne. */
static int g_ring_slide[2], g_ring_step[2];
/* (2002) FUN_8c0833d0: the arrows and the L / R letters rest at grey 120 and
 * flash to 255 for 10 frames when their direction is used (0x8c14d768/76c,
 * 0x8c2444a0/a4, 0x8c246064..70).  Counted per DC frame in
 * pm_ring_slide_tick().  HH_PM_FLASH_OLD=1 = always white, and all four tabs
 * glowing. */
enum { PM_FL_L, PM_FL_R, PM_FL_SUBL, PM_FL_SUBR, PM_FL_UP0, PM_FL_UP1, PM_FL_DN0, PM_FL_DN1, PM_FL_IN, PM_FL_OUT, PM_FL_N };
static int g_pm_flash[PM_FL_N];
static int pm_equip_old(void)            /* (2003) HH_PM_EQUIP_OLD=1 = the column stays empty */
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_EQUIP_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static int pm_flash_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_FLASH_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static unsigned int pm_flash_argb(int k)
{
    unsigned int g = (unsigned int)(int)(120.0f + 135.0f * ((float)g_pm_flash[k] / 10.0f));
    return 0xff000000u | g << 16 | g << 8 | g;
}
static int pm_flash_of_widget(int i)
{
    switch (i) {
    case 27: return PM_FL_L;      case 28: return PM_FL_R;        /* TOP_left / TOP_right */
    case 87: return PM_FL_SUBL;   case 86: return PM_FL_SUBR;     /* submenu_arrow_* */
    case 57: return PM_FL_UP0;    case 56: return PM_FL_UP1;      /* DATA_arrow_up, x -228 = objects */
    case 59: return PM_FL_DN0;    case 58: return PM_FL_DN1;
    default: return -1;
    }
}
static int pm_ring_slide_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_RING_SLIDE_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static void pm_ring_slide_start(int col, int down)
{
    if (col < 0 || col > 1) return;
    g_pm_flash[(down ? PM_FL_DN0 : PM_FL_UP0) + col] = 10;
    if (pm_ring_slide_old()) return;
    g_ring_slide[col] = down ? -60 : 60;
    g_ring_step[col]  = down ? 10 : -10;
}
static void pm_ring_slide_tick(void)
{
    static float acc = 0.0f;             /* je DC-Bild (30 Hz), wie pm_item_draw */
    acc += kmyGetDeltaTime() * video_step_rate();   /* (1997) */
    int st = (int)acc; if (st > 6) st = 6;
    acc -= (float)(int)acc;
    for (int k = 0; k < PM_FL_N; k++) { g_pm_flash[k] -= st; if (g_pm_flash[k] < 0) g_pm_flash[k] = 0; }
    for (; st > 0; st--)
        for (int c = 0; c < 2; c++)
            if (g_ring_slide[c] != 0) {
                g_ring_slide[c] += g_ring_step[c];
                if (g_ring_slide[c] == 0) g_ring_step[c] = 0;
            }
}

int  pause_menu_data_submode(void) { return g_data_sub; }
void pause_menu_set_data_submode(int m)
{
    if (m >= 0 && m < PM_DATA_COUNT) g_data_sub = m;
}

int pause_menu_text_slots(void) { return PM_TEXT_SLOTS; }

int pause_menu_slot_info(int i, int *tab, int *x, int *y, unsigned int *argb,
                         const char **font, int *align)
{
    if (i < 0 || i >= PM_TEXT_SLOTS) return 0;
    if (align) *align = k_text_slots[i].align;
    if (tab)  *tab  = k_text_slots[i].tab;
    if (x)    *x    = k_text_slots[i].x;
    if (y)    *y    = k_text_slots[i].y;
    if (argb) *argb = k_text_slots[i].argb;
    if (font) *font = k_text_slots[i].font;
    return 1;
}

void pause_menu_set_slot_text(int i, const char *s)
{
    if (i < 0 || i >= PM_TEXT_SLOTS) return;
    snprintf(g_slot_text[i], sizeof(g_slot_text[i]), "%s", s ? s : "");
}

/* Zeichnet die Slots des aktiven Reiters. `HH_PAUSEMENU_TEXTGRID=1` setzt
 * statt des (noch leeren) Inhalts den SCHRIFTNAMEN ein -- eine Diagnose,
 * kein erfundener Inhalt: sie zeigt, dass die Schicht traegt und wo die
 * Zeilen liegen, ohne zu behaupten, was dort stuende. */
/* (586) Text an eine Stelle im MENUE-Raster setzen.
 *
 * `ui_text_draw_now()` rechnet `x * vw/640` und `y * vh/480` -- ANISOTROP,
 * ohne Rand. Der Widgetpass rechnet `mitte + dc * min(vw/640, vh/480)` --
 * mit Rand, seitenverhaeltnistreu. Die zwei Schichten treffen sich genau
 * in der Bildmitte und laufen sonst auseinander.
 *
 * Gemessen wurde das nicht als Vermutung, sondern als Zahl: die Textbaender
 * begannen bei zurueckgerechnet DC-x 368 statt der erhobenen 356, und
 * 356 * (1280/640) = 712, (712 - 160) / 1,5 = 368 -- auf den Pixel. Die
 * "zwoelf Pixel Zeichenvorlauf" aus (585) waren gar keine; sie waren meine
 * eigene Ruecktransformation mit dem falschen Faktor.
 *
 * (586) rechnete daraufhin die Stelle in DEREN Raster um und liess die
 * SCHRIFTGROESSE bei `vh/480` stehen -- benannt als Einschraenkung, weil
 * `ui_text_draw_now()` keine Groesse annimmt.
 *
 * (589) hat sie GESCHLOSSEN, und dabei kam heraus, dass sie groesser war
 * als gedacht. Nicht nur die Groesse hing am falschen Faktor: auch die
 * Ausrichtung aus (587). `ui_text_measure()` liefert ATLAS-Einheiten, die
 * belegte Breite ist `breite * groesse` -- bei 1280x720 zog die Rechnung
 * `w/2` im 640-Raster ab, also 2.0 statt 1.5, ein Drittel zu viel. Eine
 * Einschraenkung, die man an EINER Stelle benennt, wirkt selten nur dort.
 *
 * `ui_text_draw_scaled()` nimmt Ort UND Groesse im selben Raster
 * (Geraetepixel plus Faktor); `pause_menu_place_text()` rechnet beides aus
 * und ist als reine Funktion vom Selbsttest bei drei Fenstergroessen
 * nachgerechnet, darunter ein hohes. `ui_text_draw_now()` bleibt, wie es
 * ist: dessen Konvention teilen sich `counter_widget`, `indicator`,
 * `use_prompt` und `interaction_ui`, und fuer eine Untertitelzeile ist
 * Strecken vertretbar. */
/* Die Breite einer Zeile in ATLAS-Einheiten -- unter der Menuegroesse
 * `min(vw/640, vh/480)` ist das zugleich die Breite in DC-Einheiten. Geht
 * ueber denselben Weg wie das Zeichnen (`ui_text` -> `font2d`), damit
 * gemessen wird, was auch gezeichnet wird. */
float pause_menu_text_width(const char *font, const char *text)
{
    return ui_text_measure(font, text);
}

/* Die Platzierung als REINE RECHNUNG -- ohne Fenster, ohne GL, damit der
 * Selbsttest sie bei mehreren Fenstergroessen nachrechnen kann. Das war
 * bei (586) und (587) nicht so, und beide Male steckte der Fehler genau
 * hier: zwei Raster, die nur bei 4:3 zusammenfallen.
 *
 * Jetzt gibt es nur noch EIN Raster. Das Menue zeichnet mit derselben
 * verhaeltnistreuen Groesse `sc = min(vw/640, vh/480)` wie seine Widgets,
 * also entspricht eine Atlas-Einheit genau einer DC-Einheit -- die
 * gemessene Breite ist unmittelbar in DC-Einheiten verwendbar, und die
 * Ausrichtung stimmt bei jedem Seitenverhaeltnis.
 *
 * `w_units` ist `ui_text_measure()`; 0 fuer linksbuendig genuegt. */
void pause_menu_place_text(int vw, int vh, float dcx, float dcy, int align,
                           float w_units, float *px, float *py, float *scale)
{
    float sc, xoff, yoff;
    if (vw <= 0) vw = 640;
    if (vh <= 0) vh = 480;
    sc   = ((float)vw / PM_REF_W < (float)vh / PM_REF_H)
           ? (float)vw / PM_REF_W : (float)vh / PM_REF_H;
    xoff = ((float)vw - PM_REF_W * sc) * 0.5f;
    yoff = ((float)vh - PM_REF_H * sc) * 0.5f;
    if (align == PM_ALIGN_C)      dcx -= w_units * 0.5f;
    else if (align == PM_ALIGN_R) dcx -= w_units;
    if (px)    *px    = xoff + dcx * sc;
    if (py)    *py    = yoff + dcy * sc;
    if (scale) *scale = sc;
}

static void pm_text_at(const char *font, float dcx, float dcy,
                       unsigned int argb, const char *text, int align)
{
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, text);
    pause_menu_place_text(vw, vh, dcx, dcy, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, text);
}

/* Der Text eines Slots, so wie ihn `pm_draw_text()` zeichnen wuerde.
 * Eigene Funktion, weil der Fliesssatz das Etikett MESSEN muss -- und ein
 * zweiter, leicht anderer Aufloesungsweg waere genau die Sorte Fehler, die
 * niemand sieht. */
static const char *pm_slot_text(int i)
{
    const char *t = g_slot_text[i];
    if (!t[0] && k_text_slots[i].row >= 0) {
        const char *csv = locale_table_row("STRING_COLLECTION", k_text_slots[i].row);
        if (csv) return csv;
    }
    return t;
}

/* Der Slot mit genau dieser Lage, oder -1. Gesucht wird ueber (Reiter, x, y)
 * statt ueber einen Index, weil die Tabelle ERZEUGT wird: ein Index waere
 * bei der naechsten Neuerzeugung still verrutscht. */
static int pm_find_slot(int tab, int x, int y)
{
    int i;
    for (i = 0; i < PM_TEXT_SLOTS; i++)
        if (k_text_slots[i].tab == (unsigned char)tab &&
            k_text_slots[i].x == (short)x && k_text_slots[i].y == (short)y)
            return i;
    return -1;
}

/* Die Slots, deren Inhalt kein CSV-Text ist, sondern ein WERT.
 *
 * STAT, anker+356, y=348: das ROM baut ihn bei `8c087b0c` mit
 *
 *     sprintf(puffer, "%i / %i", (int)*(float*)0x8c149f38,
 *                                (int)*(float*)0x8c149f3c)
 *
 * -- Punktestand und Stufenziel, unter der Ueberschrift "Skill points"
 * (Zeile 12) bei y=318. Beide Groessen hat der Port schon:
 * `skillpoint_hud_value()` und `skillpoint_hud_target()`.
 *
 * Die 350, die im Abbild bei `0x8c149f3c` steht, ist NICHT das Maximum --
 * `FUN_8c048f90` setzt sie beim Ruecksetzen, und `FUN_8c049270` ueber-
 * schreibt sie mit `tabelle[stufe + 1]` aus der Acht-Eintraege-Tabelle bei
 * `0x8c149f40` ({250, 500, 800, 1300, 1300, 0, 0, 1}). Der Port macht
 * genau das, `+1` eingeschlossen -- nachgeprueft, nicht vorausgesetzt. */
static void pm_fill_value_slots(void)
{
    {   /* (840) every page's drawer (FUN_8c08bdec MAP, FUN_8c0866a4 DATA,
         * FUN_8c0854c0 ITEM, FUN_8c087998) prints the location caption
         * 0x8c24766c -- API[237]'s staged line -- fixed at (233, 415) */
        static const PmTab tabs[4] = { PM_TAB_MAP, PM_TAB_DATA, PM_TAB_ITEM, PM_TAB_STAT };
        const char *loc = ui_text_subtitle();
        for (int k = 0; k < 4; k++) {
            int j = pm_find_slot(tabs[k], 233, 415);
            if (j >= 0) pause_menu_set_slot_text(j, loc ? loc : "");
        }
    }
    {   /* (839) FUN_8c0854c0: when either ring has an entry, the chosen
         * item's name at (481, 352) -- &DAT_8c14db34 + id*0x80, the record's
         * +0x40, which FUN_8c07b210 fills from Locale\Inventory.csv row id */
        int j = pm_find_slot(PM_TAB_ITEM, 481, 352);
        if (j >= 0) {
            int id = inventory_ring_current_id(g_item_col);
            const char *t = (inventory_ring_cursor(0) >= 0 || inventory_ring_cursor(1) >= 0) && id > 0
                          ? locale_inventory_row(id) : NULL;
            pause_menu_set_slot_text(j, t ? t : "");
        }
    }
    int i = pm_find_slot(PM_TAB_STAT, 356, 348);
    if (i >= 0) {
        char buf[48];
        snprintf(buf, sizeof buf, "%i / %i",
                 (int)skillpoint_hud_value(), (int)skillpoint_hud_target());
        pause_menu_set_slot_text(i, buf);
    }
}

/* (1340) FUN_8c0833d0 (from FUN_8c08bdec, the MAP tab's text): the IN / OUT
 * labels take their colour from a counter each -- 0x8c14d778 (IN, x 455)
 * and 0x8c14d77c (OUT, x 524).  Every draw counts it down to 0 and returns
 * grey g = (int)(120 * t / 10 + 135), 0xff000000 | g g g: 0x878787 at rest,
 * white for t = 10.  The input (0x8c08873c..0x8c08878c) sets OUT to 10 when
 * the wanted zoom fell by more than 0.01 this frame, IN when it rose.
 * HH_PM_INOUT_OLD=1 = both white as before. */
#define g_map_in_t  g_pm_flash[PM_FL_IN]
#define g_map_out_t g_pm_flash[PM_FL_OUT]
static int g_obj_page;            /* (1342) DAT_8c14da30, never reset by the ROM */

/* (1342) the menu's key repeat, 0x8c08821c head + FUN_8c0881d0:
 *   each frame: accel 0x8c14d764 = acted last frame (0x8c14d760) ? min(accel+1, 3) : 0;
 *               acted = 0; last 0x8c151464 = cur 0x8c151468; cur = -1;
 *   an action:  cur = id; if (cur == last && --count 0x8c151460 > 0) skip;
 *               else act, count = 7 - accel, acted = 1.
 * A held key steps at once, then every 7 frames (accel only grows when
 * two consecutive frames act). */
static struct { int acted, accel, last, cur, count; } g_rep = { 0, 0, -1, -1, 0 };
static void pm_repeat_frame(void)
{
    if (g_rep.acted) { if (++g_rep.accel > 3) g_rep.accel = 3; } else g_rep.accel = 0;
    g_rep.acted = 0; g_rep.last = g_rep.cur; g_rep.cur = -1;
}
static int pm_repeat(int id)
{
    g_rep.cur = id;
    if (g_rep.last == g_rep.cur && --g_rep.count > 0) return 0;
    g_rep.count = 7 - g_rep.accel; g_rep.acted = 1;
    return 1;
}
static unsigned int pm_inout_argb(int *t)
{
    unsigned int g = (unsigned int)(int)(120.0f + 135.0f * ((float)*t / 10.0f));   /* (2002) rests at 120, not 135 */
    return 0xff000000u | g << 16 | g << 8 | g;
}

static int pm_db_old(void);
static void pm_draw_text(void)
{
    static int grid = -1, off = -1;
    int i;
    if (grid < 0) {
        const char *e = getenv("HH_PAUSEMENU_TEXTGRID");
        grid = (e && e[0] == '1');
        e = getenv("HH_PAUSEMENU_NOTEXT");
        /* Der Arm, der ABSCHALTEN muss. Ohne ihn ist ein Vergleich zweier
         * Bilder mit Text kein Beleg dafuer, dass Text gezeichnet wird --
         * dieselbe Lehre wie [[feedback_control_must_actually_toggle]]. */
        off = (e && e[0] == '1');
    }
    if (off) return;
    pm_fill_value_slots();

    /* Der DATA-Reiter hat VIER Unterseiten. (590) liess das offen ("kommt
     * aus dem Spielstand") und zeichnete die Zielliste ersatzweise unter
     * `HH_OBJECTIVES=1`. Der Schalter ist jetzt gefunden: `DAT_8c14da20`,
     * in `FUN_8c0866a4` als Vierfachverzweigung, und die drei Schreiber
     * sagen, was die Zahlen bedeuten:
     *
     *   0  Database    `FUN_8c119900(anker)` -- die Dokumentenliste;
     *                  gesetzt von `FUN_8c0835e8` ("neues Dokument")
     *   1  Objective   `FUN_8c086326(&DAT_8c14da30)` -- die Zielliste;
     *                  gesetzt von `FUN_8c08a434` beim Oeffnen, wenn ein
     *                  Ziel angemeldet ist
     *   2  Save        gesetzt von `FUN_8c083534`
     *   3  Options     die ausgegrauten Zeilen (`ff828282`)
     *
     * Damit sind beide gebauten Systeme an ihrer richtigen Stelle. Der
     * Umweg ueber die Umgebungsvariable bleibt nur noch als ERZWINGEN
     * zum Ansehen, nicht mehr als Ersatz fuer den fehlenden Zustand. */
    if (g_tab == PM_TAB_DATA) {
        float a = (g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);
        if (g_data_sub == PM_DATA_DATABASE) {
            /* `FUN_8c119900` verschiebt die Liste im Pausenmenue um
             * (anker + 4, 3) gegenueber dem VR-Menue. */
            if (pm_db_old()) document_screen_draw_list(a + 4.0f, 3.0f);
            else document_screen_draw_pause(a);                 /* (1811) */
        } else if (g_data_sub == PM_DATA_OBJECTIVE) {
            if (pm_objpage_old()) objectives_scroll_step(0);
            else objectives_scroll_page(&g_obj_page);          /* (1342) DAT_8c14da30 */
            objectives_draw(a, PM_WHITE);
        } else if (g_data_sub == PM_DATA_OPTIONS) {
            menu_options_draw(a);
        } else if (g_data_sub == PM_DATA_SAVE) {
            pm_save_draw(a);
        }
    }
    if (g_tab == PM_TAB_ITEM)
        pm_item_preview_draw(g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);   /* (845) */
    if (g_tab == PM_TAB_STAT)
        pm_hero_preview_draw(g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);   /* (1640) */
    if (g_tab == PM_TAB_ITEM)
        pm_item_draw(g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);   /* (836) */
    if (g_tab == PM_TAB_ITEM && !getenv("HH_PM_ITEMGRID_OLD")) {
        /* (1636) FUN_8c0854c0 0x8c0858ca..0x8c0859ac: steht mehr als 1 Stueck
         * im Platz, druckt das ROM die Anzahl (FUN_8c0e9a1c, font_small, -1 =
         * weiss) bei (Anker + Widget-x + 342, 248 - Widget-y); Zeilen mit
         * 258 - y >= 347 laesst es aus. Widget-x/-y sind die DC-Lagen der
         * Felder 70..77 (Spalte -227 / -138, Zeile 33 - 60k). */
        float an = g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor;
        for (int r = 0; r < 2; r++)
            for (int k = 0; k < 4; k++) {
                int sl = inventory_ring_window(r, k);
                const InvSlot *is = sl >= 0 ? inventory_slot(sl) : NULL;
                if (!is || is->id <= 0 || is->count <= 1) continue;
                float wx = r ? -138.0f : -227.0f, wy = 33.0f - 60.0f * (float)k;
                if ((int)(258.0f - wy) >= 347) continue;
                char buf[16];
                snprintf(buf, sizeof buf, "%d", is->count);
                pm_text_at("font_small", an + wx + 342.0f, 248.0f - wy, 0xffffffffu, buf, PM_ALIGN_L);
            }
    }

    for (i = 0; i < PM_TEXT_SLOTS; i++) {
        const char *t = g_slot_text[i];
        int x;
        if (k_text_slots[i].tab != (unsigned char)g_tab) continue;
        if (g_pm_old_pass && !k_text_slots[i].anchored) continue;   /* (1685) */
        /* Die vier Optionszeilen gehoeren `menu_options.c`. Die feste
         * Tabelle kann sie nicht zeichnen: ihre Farbe haengt am ZUSTAND
         * (gueltiger Wert hell, anderer gedimmt, Cursorzeile weiss), und
         * eine Tabelle mit einer Farbe je Slot wuerde alle drei Stuecke
         * gleich einfaerben -- und zwar so, dass es plausibel aussaehe. */
        if (pm_slot_is_option_row(i)) continue;
        if (!pm_slot_shown(i)) continue;
        /* Erste Quelle: die Zeile aus STRING_COLLECTION.CSV, die das ROM an
         * dieser Stelle zeichnet. Sie steht nicht im ROM als Text, sondern
         * als ZEILENNUMMER -- `mov.l 0x8c2e2f0c+n*4,rX ; mov.l @rX,rY ;
         * mov.l rY,@-r15`. `locale_table_row()` loest sie in der
         * eingestellten Sprache auf; das ist dieselbe Tabelle, die
         * `indicator.c` und `API[346]` schon benutzen.
         *
         * Ein von aussen gesetzter Text hat Vorrang -- die Zeilen, die
         * Werte zeigen (Munition, Punkte), stehen nicht in der CSV. */
        t = pm_slot_text(i);
        if (grid && !t[0]) t = k_text_slots[i].font;
        if (!t[0]) continue;
        /* Der ANKER, wie bei den Widgets: das ROM rechnet
         * `r5 = *DAT_8c14b73c + N` -- die Textspalten schieben mit dem
         * Reiter mit. Die Fusszeile ist die Ausnahme: konstantes x=233,
         * kein Anker, in allen vier Reitern dieselbe Zeile. */
        /* FLIESSSATZ vor allem anderen: `x = anker + 300 + breite + 5`.
         * Der feste Teil steht als 0x12c im Befehlsstrom, die 5 stecken im
         * gespeicherten Zwischenwert (Ghidra faltet beides zu 0x131).
         *
         * Seit (589) EXAKT bei jedem Seitenverhaeltnis: das Menue setzt die
         * Glyphen mit derselben verhaeltnistreuen Groesse wie seine
         * Widgets, also ist eine Atlas-Einheit genau eine DC-Einheit und
         * die gemessene Breite darf hier unmittelbar addiert werden.
         * Vorher galt das nur bei 4:3. */
        if (k_text_slots[i].flow_from >= 0) {
            int f = k_text_slots[i].flow_from;
            const char *lt = pm_slot_text(f);
            x = 300 + (int)pause_menu_text_width(k_text_slots[f].font, lt) + 5;
        } else {
            x = k_text_slots[i].x >= 0 ? k_text_slots[i].x : 320;
        }
        if (k_text_slots[i].anchored) {
            float a = (g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);
            x += (int)a;
        }
        if (pm_is_stat_title(i)) continue;
        unsigned int argb = k_text_slots[i].argb;
        if (k_text_slots[i].tab == PM_TAB_MAP && (k_text_slots[i].row == 159 || k_text_slots[i].row == 160)) {
            static int old = -1;
            if (old < 0) { const char *e = getenv("HH_PM_INOUT_OLD"); old = (e && e[0] == '1'); }
            if (!old) argb = pm_inout_argb(k_text_slots[i].row == 159 ? &g_map_in_t : &g_map_out_t);
        }
        /* (1342) FUN_8c086326: UP mit 0x8c14d77c, DOWN mit 0x8c14d778 --
         * dieselben Zaehler wie OUT / IN des MAP-Reiters. */
        if (k_text_slots[i].tab == PM_TAB_DATA && k_text_slots[i].y == 354
            && (k_text_slots[i].row == 34 || k_text_slots[i].row == 35))
            argb = pm_inout_argb(k_text_slots[i].row == 34 ? &g_map_out_t : &g_map_in_t);
        pm_text_at(k_text_slots[i].font, (float)x, (float)k_text_slots[i].y,
                   argb, t, k_text_slots[i].align);
    }
}

/* (2002) Depth of a widget = pos[2] - mesh y (500 + that is the depth in the
 * savestate's draw list: SELECT_top_glow 500.093, TOP_frame 499.99, Beehive
 * 508.02); far first, ties in the order of creation. */
static int   pm_order[PM_WIDGET_COUNT];
static float pm_widget_depth(int i)
{
    const AOBModel *m = g_widget_model[i] >= 0 ? g_model[g_widget_model[i]] : NULL;
    float y = 0.0f, lo = 1e9f, hi = -1e9f;
    if (m && m->vertex_count > 0) {
        for (int v = 0; v < m->vertex_count; v++) { float q = m->vertices[v].y; if (q < lo) lo = q; if (q > hi) hi = q; }
        if (hi - lo < 1.0f) y = m->vertices[0].y;         /* a mesh that lies in XY has its height there */
    }
    return k_widgets[i].pos[2] - y;
}
static void pm_sort_widgets(void)
{
    /* Only STAT is proven widget by widget (savestate).  ITEM and MAP switch
     * the depth compare for their own parts, so there the parts common to all
     * tabs (FUN_8c087e30, called first) are sorted and the tab's own follow
     * in the order of creation. */
    static int have = -1;                                  /* the models are loaded anew on every opening */
    const int all = g_tab == PM_TAB_STAT;
    if (have == g_pm_load_no * 2 + all) return;
    have = g_pm_load_no * 2 + all;
    float d[PM_WIDGET_COUNT];
    for (int i = 0; i < PM_WIDGET_COUNT; i++) {
        int k = i;
        const int common = i <= 5 || (i >= 22 && i <= 28) || (i >= 48 && i <= 51);
        d[i] = (all || common) ? pm_widget_depth(i) : -1000.0f;
        while (k > 0 && d[pm_order[k - 1]] < d[i] - 0.0005f) { pm_order[k] = pm_order[k - 1]; k--; }
        pm_order[k] = i;
    }
}
static int pm_surf_opaque(const AOBModel *m, int si)
{
    return !m->surf_additive[si] && !m->surf_has_alpha[si] && AOB_SURF_ALPHA(m, si) == 255 && (m->surf_argb[si] >> 24) == 0xff;
}

/* (2002) On STAT the heading "Status" is drawn first: FUN_8c087998 prints it,
 * FUN_8c087d28 (deferred by G_8c14da98) then lays the plate and the additive
 * glow over it.  The other tabs print their heading last. */
static int pm_is_stat_title(int i)
{
    return !pm_flash_old() && k_text_slots[i].tab == PM_TAB_STAT && k_text_slots[i].x == 92 && k_text_slots[i].y == 100;
}
/* (2087) "Can't use that here": FUN_8c09e400 sets DAT_8c151490 = 1 before it
 * sends event 17; a script that takes the item calls API[300] first, which
 * clears it and the menu.  Still set when the ITEM page draws next (0x8c085fca)
 * -> row 113 in Font_Menu, centred at (anchor + 355, 240), white, 35 ticks.
 * HH_ITEM_CANT_OLD=1 = alt: silent, and the menu closed for any script that
 * merely has the handler. */
static void  pause_menu_used(int id);
static int   g_use_wait;                     /* DAT_8c151490 while the event is out */
static float g_cant_t;                       /* ticks left */
static int item_cant_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_ITEM_CANT_OLD"); o = e && e[0] == '1'; }
    return o;
}
static void pm_draw_cant(void)
{
    if (g_cant_t <= 0.0f || g_tab != PM_TAB_ITEM) return;
    const char *t = locale_table_row("STRING_COLLECTION", 113);
    if (t) pm_text_at("Font_Menu", 355.0f + (g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor), 240.0f, 0xffffffffu, t, PM_ALIGN_C);
}

static void pm_draw_stat_title(void)
{
    for (int i = 0; i < PM_TEXT_SLOTS; i++) {
        const char *t = pm_is_stat_title(i) ? pm_slot_text(i) : NULL;
        if (!t || !t[0]) continue;
        float a = k_text_slots[i].anchored ? (g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor) : 0.0f;
        pm_text_at(k_text_slots[i].font, 92.0f + a, 100.0f, k_text_slots[i].argb, t, k_text_slots[i].align);
    }
}

static int g_drawn_widgets;    /* fuer den Selbsttest */
static int g_only_widget = -1;

int pause_menu_drawn_widgets(void) { return g_drawn_widgets; }

/* (1334) The MAP tab's floor plan (FUN_8c08bc4c / FUN_8c08b85c, see
 * map_hud_draw_plan()): the shown map (0x8c14d798, on open the active one,
 * FUN_8c08ad90), k = scale * zoom / 100 in 640x480 units (zoom 1.0 on open),
 * Jack at the screen's centre (1945), clipped to MAP_frame's own bounds.  The
 * marker is the port's stand-in for MapTargetJack (FUN_8c08d114 slot 0),
 * drawn only when the shown map is the active one (FUN_8c08b85c's second
 * argument).  Paging/zoom/pan input (FUN_8c08b014) is not read yet.
 * HH_PM_MAP=0 = the empty window of before. */
static float g_map_zoom = 1.0f, g_map_want = 1.0f, g_map_pan[2];   /* (1335), see pm_map_keys() */
static void pm_draw_map_plan(float cx, float cy, float sc)
{
    static int on = -1, frame = -2;
    if (on < 0) { const char *e = getenv("HH_PM_MAP"); on = !(e && e[0] == '0'); }
    if (!on) return;
    if (frame == -2) {
        frame = -1;
        for (int i = 0; i < PM_WIDGET_COUNT; i++)
            if (!strcmp(k_widgets[i].name, "MAP_frame")) { frame = i; break; }
    }
    if (frame < 0 || g_widget_model[frame] < 0) return;
    const AOBModel *fm = g_model[g_widget_model[frame]];
    if (!fm) return;
    /* (1684) Der Anker gilt auch fuer die Karte: FUN_8c0837ac addiert
     * DAT_8c14b73c zur x jedes Widgets, also auch zu MAP_frame, an dem
     * Fenster, Beschnitt und Mitte haengen.  Vorher stand die Karte schon
     * am Endplatz, waehrend ihr Rahmen noch hereinfuhr (Nutzer-Video).
     * HH_PM_MAP_ANCHOR_OLD=1 = alt. */
    static int anc_old = -1;
    if (anc_old < 0) { const char *e = getenv("HH_PM_MAP_ANCHOR_OLD"); anc_old = (e && e[0] == '1'); }
    float an = anc_old ? 0.0f : (g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);
    float ox = cx + (k_widgets[frame].pos[0] + an) * sc, oy = cy - k_widgets[frame].pos[1] * sc;
    float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
    for (int v = 0; v < fm->vertex_count; v++) {
        float px = ox + fm->vertices[v].x * sc, py = oy - fm->vertices[v].z * sc;
        if (px < lo[0]) lo[0] = px;  if (px > hi[0]) hi[0] = px;
        if (py < lo[1]) lo[1] = py;  if (py > hi[1]) hi[1] = py;
    }
    if (!(hi[0] > lo[0] && hi[1] > lo[1])) return;
    int idx = map_hud_active();
    float s = map_hud_scale(idx);
    int ps = asb_get_player_slot();
    ObjectManager *mgr = objman_get_global();
    GameObject *pl = (mgr && ps >= 0 && ps < mgr->count) ? mgr->slots[ps] : NULL;
    if (idx < 0 || s <= 0.0f || !pl) return;
    float k = s * g_map_zoom / 100.0f * sc;                       /* (1335) zoom */
    /* (1945) FUN_8c08b85c puts the plan at (-jx*k + pan, jz*k + pan) from the
     * SCREEN's centre, so Jack stands at (320, 240), not in the middle of
     * MAP_frame's window.  Measured in S22_GS at two places 2300 apart: the
     * same spot both times.  HH_PM_MAP_MID_OLD=1 = window centre. */
    static int mid_old = -1;
    if (mid_old < 0) { const char *e = getenv("HH_PM_MAP_MID_OLD"); mid_old = (e && e[0] == '1'); }
    float mx = (mid_old ? (lo[0] + hi[0]) * 0.5f : cx + an * sc) + g_map_pan[0] * sc;
    float my = (mid_old ? (lo[1] + hi[1]) * 0.5f : cy) + g_map_pan[1] * sc;   /* DC: screen y = pos.y - k*z, y down */
    GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
    glEnable(GL_SCISSOR_TEST);
    glScissor((GLint)lo[0], (GLint)(vp[3] - hi[1]), (GLsizei)(hi[0] - lo[0]), (GLsizei)(hi[1] - lo[1]));
    map_hud_draw_plan(idx, mx, my, k, pl->pos[0], pl->pos[2]);
    /* (1347) FUN_8c08b014 walks slots 0..15 and draws each at once: Jack
     * (slot 0) first, the primary target (1) on him, the script icons
     * (3..15) last.  HH_PM_MAP_ORDER_OLD=1 = icons, primary, Jack. */
    static int ord_old = -1;
    if (ord_old < 0) { const char *e = getenv("HH_PM_MAP_ORDER_OLD"); ord_old = (e && e[0] == '1'); }
    if (ord_old) {
        map_hud_draw_icons(idx, mx, my, k, g_map_zoom, sc, pl->pos[0], pl->pos[2]);
        map_hud_draw_primary(idx, mx, my, k, g_map_zoom, sc, pl->pos[0], pl->pos[2]);
    }
    if (!map_hud_draw_jack(idx, mx, my, g_map_zoom, sc, pl->rot[1]))   /* (1336)/(1900) the mesh, turned with him */
    {   /* fallback: a small arrow along his facing */
        float yaw = pl->rot[1], r = 6.0f * sc;
        float fx = sinf(yaw), fz = cosf(yaw);
        glDisable(GL_TEXTURE_2D);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
        glBegin(GL_TRIANGLES);
        glVertex2f(mx + fx * r, my - fz * r);
        glVertex2f(mx + (-fz * 0.6f - fx * 0.6f) * r, my - (fx * 0.6f - fz * 0.6f) * r);
        glVertex2f(mx + (fz * 0.6f - fx * 0.6f) * r, my - (-fx * 0.6f - fz * 0.6f) * r);
        glEnd();
    }
    if (!ord_old) {
        map_hud_draw_primary(idx, mx, my, k, g_map_zoom, sc, pl->pos[0], pl->pos[2]);   /* (1337) slot 1 */
        map_hud_draw_icons(idx, mx, my, k, g_map_zoom, sc, pl->pos[0], pl->pos[2]);     /* (1336) slots 3.. */
    }
    glDisable(GL_SCISSOR_TEST);
    static int said = 0;
    if (!said && getenv("HH_MAP_TRACE")) { said = 1;
        fprintf(stderr, "[pause] MAP-Reiter: Karte %d Massstab %.2f, Fenster %.0f..%.0f x %.0f..%.0f, Held (%.0f, %.0f)\n",
                idx, s, lo[0], hi[0], lo[1], hi[1], pl->pos[0], pl->pos[2]); }
}

static int pm_gauge_old(void);
/* (1635) Eine Menue-Ecke durch die Knotenkette bis zur Wurzel, Zeilenvektor
 * v x L (Translation in L[3]/L[7]/L[11]). Bildschirm: Welt-x nach rechts,
 * Welt-y nach oben. Fuer die meisten Menue-Meshes ist die Wurzel
 * [1 0 0 | 0 0 -1 | 0 1 0] und Welt-y = Mesh-z -- genau die alte Annahme.
 * DATA_arrow_down und STAT_license tragen aber [-1 0 0 | 0 0 -1 | 0 -1 0],
 * eine Drehung um 180 Grad: ohne die Kette zeigten die Abwaertspfeile nach
 * oben und die Lizenzkarten standen auf dem Kopf. */
static void pm_node_xform(const AOBModel *m, int node, const float in[3], float out[3])
{
    float p[3] = { in[0], in[1], in[2] };
    for (int depth = 0; node >= 0 && node < m->node_count && depth < 16; depth++) {
        const float *L = m->nodes[node].local_matrix;
        float q[3];
        for (int c = 0; c < 3; c++)
            q[c] = p[0] * L[0 * 4 + c] + p[1] * L[1 * 4 + c] + p[2] * L[2 * 4 + c] + L[c * 4 + 3];
        p[0] = q[0]; p[1] = q[1]; p[2] = q[2];
        node = m->nodes[node].parent;
    }
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
}

static int pm_node_rot_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_NODE_ROT_OLD"); v = (e && e[0] == '1'); }
    return v;
}

/* (1829) one flat model of OBJECT\VRMenu at a place of its own, as
 * FUN_8c0c3c04 draws it after the caller set obj+0x14/+0x24 (units from the
 * centre, y up).  Inside the menu's own ortho; the same surface rules as
 * the widgets below. */
void pause_menu_draw_vr_model(const char *name, float wx, float wy)
{
    int vw = 640, vh = 480, mi = model_for("VRMenu\\", name);
    if (mi < 0) return;
    const AOBModel *m = g_model[mi];
    kmyGetDisplayRegionSize(&vw, &vh);
    float sc = (vw / PM_REF_W < vh / PM_REF_H) ? vw / PM_REF_W : vh / PM_REF_H;
    float ox = vw * 0.5f + wx * sc, oy = vh * 0.5f - wy * sc;
    glEnable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    for (int si = 0; si < m->surface_count; si++) {
        if (!m->surf_visible[si]) continue;
        int bone = m->surf_bone[si];
        int bni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[bone] : -1;
        uint32_t vram = aob_surf_vram_now(m, si), argb = m->surf_argb[si];
        if (vram) { glEnable(GL_TEXTURE_2D); kmyBindTextureVRAM(vram); hud_sprite_bind_filter(m->surf_filter[si]); }
        else        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, m->surf_additive[si] ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        glColor4f((float)((argb >> 16) & 0xff) / 255.0f, (float)((argb >> 8) & 0xff) / 255.0f, (float)(argb & 0xff) / 255.0f,
                  (float)((argb >> 24) & 0xff) / 255.0f * (float)AOB_SURF_ALPHA(m, si) / 255.0f);
        int c = m->surf_idx_start[si], end = c + m->surf_idx_count[si];
        for (int k = 0; k < m->surf_strip_count[si]; k++) {
            int len = m->surf_strip_lens[si][k];
            if (len < 3 || c + len > end) break;
            glBegin(GL_TRIANGLE_STRIP);
            for (int q = 0; q < len; q++, c++) {
                int vi = m->indices[c], ui = c < m->index_count ? (int)m->uv_indices[c] : -1;
                if (vi < 0 || vi >= m->vertex_count) continue;
                if (ui >= 0 && ui < m->uv_count) glTexCoord2f(m->uvs[ui].u, m->uvs[ui].v);
                float w[3], v[3] = { m->vertices[vi].x, m->vertices[vi].y, m->vertices[vi].z };
                if (bni >= 0 && bni < m->node_count) pm_node_xform(m, bni, v, w); else memcpy(w, v, sizeof w);
                glVertex2f(ox + w[0] * sc, oy - w[1] * sc);
            }
            glEnd();
        }
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
}

static void pause_menu_draw(void)
{
    int vw = 0, vh = 0, i;
    float sc, cx, cy;

    g_drawn_widgets = 0;
    if (!g_open && !pm_force()) return;
    if (!g_open) pm_force_tab();
    if (kmyOverlaySuppressed()) return;
    kmyGetDisplayRegionSize(&vw, &vh);
    if (vw <= 0) vw = 640;
    if (vh <= 0) vh = 480;
    sc = (vw / PM_REF_W < vh / PM_REF_H) ? vw / PM_REF_W : vh / PM_REF_H;
    cx = vw * 0.5f;
    cy = vh * 0.5f;

    /* Das ROM ruft `FUN_8c0877f6` aus dem STAT-Zeichner, nicht global --
     * die Reihe bleibt danach stehen, auch waehrend andere Reiter oben
     * sind. Genau so hier. */
    if (g_tab == PM_TAB_STAT) pm_apply_licence_tier();

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    /* (579) `GL_TEXTURE_2D` wird jetzt JE OBERFLAECHE geschaltet, nicht
     * einmal pauschal ausgeschaltet. Bis hierher war das Menue eine Reihe
     * einfarbig weisser Rechtecke -- und zwar so gruendlich, dass die
     * Lizenztafel aus (575)-(578) im Bild nicht von einem leeren Rechteck
     * zu unterscheiden war. */
    glDisable(GL_DEPTH_TEST);
    /* (1636) Schwarzer Grund. Im Original (Flycast) ist hinter und neben dem
     * Menue keine Welt zu sehen: die Flaechen sind zum Teil additiv bzw.
     * durchscheinend (1635) und liegen auf Schwarz. Im Port schien die Welt
     * durch und stand ober- und unterhalb des 4:3-Bereichs. HH_PM_BLACK_OLD=1
     * = alt. */
    {
        static int black_old = -1;
        if (black_old < 0) { const char *e = getenv("HH_PM_BLACK_OLD"); black_old = (e && e[0] == '1'); }
        if (!black_old && g_only_widget < 0) {
            glDisable(GL_TEXTURE_2D);
            glDisable(GL_BLEND);
            glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
            glBegin(GL_QUADS);
            glVertex2f(0.0f, 0.0f); glVertex2f((float)vw, 0.0f);
            glVertex2f((float)vw, (float)vh); glVertex2f(0.0f, (float)vh);
            glEnd();
        }
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    /* HH_PAUSEMENU_ONLY=<index> -- nur dieses eine Widget zeichnen.
     * Die Kontrolle, die (575) und (578) gefehlt hat: dreimal wurde ein
     * Stufenwechsel gegen ein Vollbild gemessen, und dreimal lagen alle
     * Unterschiede im selben Rauschfleck. Ob an der Stelle der Tafel
     * ueberhaupt etwas gezeichnet wird, sagt kein Vergleich zweier
     * Vollbilder -- nur ein Bild, auf dem sonst nichts steht. */
    {
        static int only = -2;
        if (only == -2) {
            const char *e = getenv("HH_PAUSEMENU_ONLY");
            only = (e && *e) ? atoi(e) : -1;
        }
        g_only_widget = only;
    }

  /* (1685) Durchgang 0 = der normale (gemeinsame Teile + neue Seite),
   * Durchgang 1 = die alte Seite, solange der Wechsel laeuft. */
  {
    const int two = !pm_twopage_old() && g_anchor != 0.0f && g_anchor_hold == 0.0f
                    && g_prev_tab >= 0 && g_prev_tab != (int)g_tab;
    for (int pass = 0; pass < (two ? 2 : 1); pass++) {
    const PmTab keep_tab = g_tab; const float keep_anchor = g_anchor;
    if (pass == 1) {
        /* pm_draw_text() des ersten Durchgangs stellt Projektion und
         * Mischung auf seine eigenen um -- fuer die Widgets neu setzen. */
        glMatrixMode(GL_PROJECTION); glLoadIdentity();
        glOrtho(0, vw, vh, 0, -1, 1);
        glMatrixMode(GL_MODELVIEW);  glLoadIdentity();
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        g_tab = (PmTab)g_prev_tab;
        g_anchor = keep_anchor - (float)g_slide_dir * PM_SLIDE_WIDTH;
        g_pm_old_pass = 1;
    }
    /* (2002) The PowerVR draws the opaque surfaces first, then the translucent
     * ones from far to near, whatever the call order.  In the order of
     * creation BACK_panlayer (the one opaque layer) covered the additive
     * BACK_Beehive and BACK_neurolines_top, and SELECT_top_glow lay over
     * TOP_frame.  Two passes over pm_order. */
    const int sorted = !pm_flash_old();
    if (sorted) pm_sort_widgets();
    for (int ord = 0; ord < PM_WIDGET_COUNT * (sorted ? 2 : 1); ord++) {
        const int opaque_pass = sorted && ord < PM_WIDGET_COUNT;
        i = sorted ? pm_order[ord % PM_WIDGET_COUNT] : ord;
        const AOBModel *m;
        float ox, oy;
        int si;
        int wtm = 0;
        if (sorted && ord == PM_WIDGET_COUNT && g_tab == PM_TAB_DATA && g_data_sub == PM_DATA_DATABASE && !pm_db_old()) {
            document_screen_draw_plates(g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor);   /* (2096) */
            glEnable(GL_BLEND); glDisable(GL_DEPTH_TEST);
        }
        if (g_only_widget >= 0 && i != g_only_widget) continue;
        if (i == 6 && g_tab == PM_TAB_STAT && !opaque_pass) { pm_draw_stat_title(); glEnable(GL_BLEND); glDisable(GL_DEPTH_TEST); }
        if (g_widget_model[i] < 0) continue;
        {   /* (1637) SELECT_frame[0]/SELECT_glow[0] (40/44, 0x8c2445e4/
             * 0x8c2445f4) zeichnet auch FUN_8c087d28 (0x8c087d9c/0x8c087da6),
             * die nur laeuft, wenn der STAT-Zeichner G_8c14da98 = 1 gesetzt
             * hat. Die Maske (0x05) kennt nur MAP und ITEM: in STAT fehlte
             * der Kasten um "Status". HH_PM_STATSEL_OLD=1 = alt. */
            unsigned char tm = i < (int)sizeof(k_widget_tabs) ? k_widget_tabs[i] : 0;
            /* (2095) SELECT_frame[0] / SELECT_glow[0] belong to DATA too: FUN_8c0866a4
             * takes [sub-page] (its lines 271/272), 0 = Database.  The table's 0x05
             * left "Database" unlit.  HH_PM_DBGLOW_OLD=1 = alt. */
            if (i == 40 || i == 44) {
                static int old = -1;
                if (old < 0) { const char *e = getenv("HH_PM_DBGLOW_OLD"); old = e && e[0] == '1'; }
                if (!old) tm |= 1u << PM_TAB_DATA;
            }
            if ((i == 40 || i == 44) && !getenv("HH_PM_STATSEL_OLD")) tm |= 0x08;
            /* (2002) ... and TOP_submenu[0] and its plate (0x8c24461c / 0x8c24462c, 0x8c087d88 / 0x8c087d92) */
            if ((i == 6 || i == 10 || i == 65) && !pm_flash_old()) tm |= 0x08;   /* 65: 0x8c2445e0, 0x8c087e12 */
            if (tm && !(tm & (1 << (int)g_tab)))
                continue;                       /* 0x10 = no drawer at all (680) */
            wtm = tm;
            /* (1685) Die Reiterbeschriftungen TOP_text_* (14..21) haengen nur
             * fuer die hi-Variante am Reiter; im Original steht die Leiste
             * still -- wie die gemeinsamen Teile behandeln. */
            if (i >= 14 && i <= 21) wtm = 0;
            /* (2002) FUN_8c087e30 0x8c087eb8: ONE SELECT_top_glow, [0x8c244604 + 4 * tab] */
            if (i >= 48 && i <= 51 && i - 48 != (int)g_tab && !pm_flash_old()) continue;
            if (g_pm_old_pass && !wtm) continue;     /* (1685) gemeinsame Teile nur einmal */
        }
        /* (679) FUN_8c0866a4 draws by sub-page: the two DATA frames on
         * 0/1/3, savegame_frame/_bottom and ONE savegame_select (the
         * cursor row's) on the SAVE page. */
        if (g_tab == PM_TAB_DATA) {
            int save = g_data_sub == PM_DATA_SAVE;
            /* FUN_8c0866a4 lines 78/81/82/89/100..102/250: DATA_frame and
             * SELECT_long/_glow_long on the database page, the objective
             * frame on the objective AND the options page, savegame_* on
             * the save page. */
            if (i == 29 && g_data_sub != PM_DATA_DATABASE) continue;
            if (i == 30 && g_data_sub != PM_DATA_OBJECTIVE && g_data_sub != PM_DATA_OPTIONS) continue;
            if ((i == 52 || i == 53) && g_data_sub != PM_DATA_DATABASE) continue;
            /* (1342) map_zoom_x / map_zoom_a (_DAT_8c24466c/670): only
             * FUN_8c086326, the objective page, draws them. */
            /* (1811) ... and FUN_8c11c090, the open document of the
             * Database page (not on a heading, which closes at once). */
            if ((i == 89 || i == 90) && g_data_sub != PM_DATA_OBJECTIVE && !pm_objpage_old()) {
                int docopen = !pm_db_old() && g_data_sub == PM_DATA_DATABASE && document_screen_dirty();
                if (docopen) {
                    int id = document_row_id(document_cursor_row());
                    docopen = id >= 0 && !(document_flags(id) & DOCDB_SEPARATOR);
                }
                if (!docopen) continue;
            }
            if ((i == 37 || i == 38) && !save) continue;
            if (i == 39 || i >= 95) {
                int row = i == 39 ? 0 : i - 94;
                if (!save || row != g_save_cur) continue;
            }
        } else if (i == 37 || i == 38 || i == 39 || i >= 95) continue;
        /* SELECT_frame[k] / SELECT_glow[k] (0x8c2445e4 / 0x8c2445f4 + 4k):
         * the DATA drawer picks k = the sub-page (line 271/272); the other
         * tabs always take their first (FUN_8c0854c0/87d28/8bdec read [0]). */
        if ((i >= 40 && i <= 47) && ((i - 40) & 3) != (g_tab == PM_TAB_DATA ? g_data_sub : 0)) continue;
        {   /* (1635) FUN_8c087d28 0x8c087db0: STAT_license (0x8c246124) nur
             * bei _DAT_8c2e1a3c == 0 (Jack), STAT_license_angela (0x8c246128)
             * sonst. Vorher lagen beide uebereinander, Angelas obenauf.
             * HH_PM_LICENSE_OLD=1 = alt. */
            static int lic_old = -1;
            if (lic_old < 0) { const char *e = getenv("HH_PM_LICENSE_OLD"); lic_old = (e && e[0] == '1'); }
            if (!lic_old && i == 63 && asb_get_active_character() != 0) continue;
            if (!lic_old && i == 64 && asb_get_active_character() == 0) continue;
        }
        /* (1636) FUN_8c0854c0 0x8c08574a..0x8c0859d6: je Ring r (0 Objekte,
         * 1 Waffen) und Fensterplatz k zeichnet das ROM nur, wenn das Fenster
         * einen Platz hat -- das Symbol (EquippedWeapon 70..77, 0x8c2460a4,
         * TEXA-Bild = Gegenstands-id ueber obj+0x1a8[+8]) und das Kreuz
         * (78..85, 0x8c2460d0) NUR fuer gesperrte Gegenstaende (Satz+0x10,
         * 0x8c14db04, == 0). Der Port zeichnete alle 16 immer: ein Raster aus
         * Kreuzen und leeren "noitem"-Feldern. HH_PM_ITEMGRID_OLD=1 = alt. */
        int item_texa = -1;
        {   /* Ein Mesh je Name: der fuer 70..77 gesetzte TEXA-Index gilt sonst
             * auch fuer 65/88/93 (rechte Spalte) -- vor jedem Widget zurueck. */
            static AOBModel *dirty;
            static uint16_t saved[AOB_MAX_SURFACES];
            AOBModel *cur = g_model[g_widget_model[i]];
            const int own = (i >= 70 && i <= 77) || (!pm_equip_old() && (i == 65 || i == 88 || i == 93));
            if (dirty && (cur != dirty || !own)) {
                memcpy(dirty->texa_index, saved, sizeof(saved));
                dirty = NULL;
            }
            if (!dirty && own) {
                memcpy(saved, cur->texa_index, sizeof(saved));
                dirty = cur;
            }
        }
        /* (2003) The right column, on STAT (FUN_8c087998, 0x8c087c30..) and
         * ITEM (FUN_8c0854c0, 0x8c085b2c / 0x8c085eb0..): 65 the weapon in
         * hand, 88 the goggles (50) or else the shades (90), 93 the weapon's
         * ammunition, or 94 the infinity sign when that is item 79.  All
         * four had no picture. */
        if (!pm_equip_old() && (i == 65 || i == 88 || i == 93 || i == 94)) {
            int w = player_hp_shown_weapon(), id = w > 0 ? hero_weapon_item(w) : 0;
            if (id < 0) id = 0;
            if (i == 88)      id = hero_gear_goggles_set() ? 50 : hero_gear_shades() ? 90 : 0;
            else if (i != 65) id = id > 0 ? player_hp_ammo_item(id) : 0;
            if (id <= 0 || (i == 93 && id == 79) || (i == 94 && id != 79)) continue;
            if (i != 94) item_texa = id;
        }
        /* 66/67 (0x8c2460f0[r]) zeichnet FUN_8c0854c0 bei 0x8c0857e6 nur,
         * solange ein Ring rollt (G_8c24605c) -- der Port rollt nicht. */
        if ((i == 66 || i == 67) && !getenv("HH_PM_ITEMGRID_OLD")) continue;
        /* (1642) FUN_8c0854c0 (Dekompilat Z. 175-203): der Auswahlrahmen
         * ITEM_select_bottom kommt aus der Tabelle 0x8c24609c[Spalte
         * DAT_8c14da5c] -- nur EINER, und nur wenn einer der beiden Ringe
         * einen aktuellen Platz hat.  Die Pfeile (FUN_8c083bcc: 0x8c14da88/90
         * = Objekte x -228, 0x8c14da84/8c = Waffen x -138) nur, wenn der
         * Fensterplatz davor (k 0) bzw. danach (k 2) belegt ist.  Der Port
         * zeichnete beide Rahmen und alle vier Pfeile.  HH_PM_ITEMSEL_OLD=1
         * = alt. */
        if (g_tab == PM_TAB_ITEM && (i == 68 || i == 69 || (i >= 56 && i <= 59))) {
            static int sel_old = -1;
            if (sel_old < 0) { const char *e = getenv("HH_PM_ITEMSEL_OLD"); sel_old = (e && e[0] == '1'); }
            if (!sel_old) {
                if (i == 68 || i == 69) {
                    if (i - 68 != g_item_col) continue;
                    if (inventory_ring_cursor(0) < 0 && inventory_ring_cursor(1) < 0) continue;
                } else {
                    int r = (i == 57 || i == 59) ? 0 : 1;          /* 57/59 x -228 Objekte */
                    int k = (i == 56 || i == 57) ? 0 : 2;          /* 56/57 hoch, 58/59 runter */
                    if (inventory_ring_window(r, k) < 0) continue;
                }
            }
        }
        if (i >= 70 && i <= 85) {
            static int grid_old = -1;
            if (grid_old < 0) { const char *e = getenv("HH_PM_ITEMGRID_OLD"); grid_old = (e && e[0] == '1'); }
            if (!grid_old) {
                int r = ((i - 70) % 8) / 4, k = (i - 70) % 4;
                int sl = inventory_ring_window(r, k);
                const InvSlot *is = sl >= 0 ? inventory_slot(sl) : NULL;
                {
                    static unsigned char said[16];
                    static int dump = -1;
                    if (dump < 0) dump = getenv("HH_PM_WIDGET_DUMP") != NULL;
                    if (dump && !said[i - 70]) {
                        said[i - 70] = 1;
                        fprintf(stderr, "[pmgrid] %d Ring %d Platz %d -> Slot %d id %d %s\n", i, r, k, sl,
                                is ? is->id : -1, is && !inventory_is_available(is->id) ? "gesperrt" : "");
                    }
                }
                if (!is || is->id <= 0) continue;
                if (i >= 78 && inventory_is_available(is->id)) continue;
                if (i < 78) item_texa = is->id;
            }
        }
        m = g_model[g_widget_model[i]];
        if (item_texa >= 0)
            for (int s4 = 0; s4 < m->surface_count && s4 < AOB_MAX_SURFACES; s4++)
                ((AOBModel *)m)->texa_index[s4] = (uint16_t)item_texa;
        aob_uvan_apply((AOBModel *)m);   /* (866) BACK_* rollen */
        if (!m) continue;
        /* `FUN_8c0837ac`: x = widget.pos[0] + DAT_8c14b73c. Der Anker
         * fehlte hier -- `pause_menu_slide()` wurde gezaehlt und nie
         * gezeichnet, das Schieben war also unsichtbar. */
        {   /* (1638) FUN_8c0854c0 0x8c08550c..0x8c08555e: ruht der Anker auf
             * ITEM (G_8c14b73c == 0, G_8c14b730 == 2), schreibt das ROM zwei
             * Tiefenmasken FUN_8c084cc0(x 53, b 169, y 99, h 79) und (53, 169,
             * 357, 150) und zeichnet die Rastersymbole bei 0x8c085734 mit dem
             * ISP-Vergleich "groesser": in DC-y 99..178 und 357..507 bleiben
             * sie unsichtbar. Der Port liess Platz k=3 (y -147) unter dem
             * Pfeil aus dem Rahmen ragen. Hier als Scherenrechteck DC-y
             * 178..357 (die Spalten liegen ganz in x 53..222).
             * HH_PM_ITEMCLIP_OLD=1 = alt. */
            static int clip_old = -1;
            if (clip_old < 0) { const char *e = getenv("HH_PM_ITEMCLIP_OLD"); clip_old = (e && e[0] == '1'); }
            glDisable(GL_SCISSOR_TEST);
            if (!clip_old && g_tab == PM_TAB_ITEM && g_anchor == 0.0f && g_anchor_hold == 0.0f
                && (i == 66 || i == 67 || (i >= 70 && i <= 85))) {
                float x0, y0, x1, y1, s0;
                pause_menu_place_text(vw, vh, 53.0f, 178.0f, PM_ALIGN_L, 0.0f, &x0, &y0, &s0);
                pause_menu_place_text(vw, vh, 222.0f, 357.0f, PM_ALIGN_L, 0.0f, &x1, &y1, &s0);
                GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
                glEnable(GL_SCISSOR_TEST);
                glScissor((GLint)x0, (GLint)(vp[3] - y1), (GLsizei)(x1 - x0), (GLsizei)(y1 - y0));
            }
        }
        float wx = k_widgets[i].pos[0];
        /* (1637) FUN_8c0866a4 0x8c086802/0x8c08680e setzt vor dem Zeichnen
         * jedes Bild G_8c244640.x = -279 (submenu_arrow_left, 87) und
         * G_8c24463c.x = 95 (submenu_arrow_right, 86). Die Tabelle traegt
         * nur den Erzeugungswert 0: beide Pfeile lagen in der Mitte
         * uebereinander, zwischen "Save" und "Options". HH_PM_SUBARROW_OLD=1
         * = alt. */
        if ((i == 86 || i == 87) && !getenv("HH_PM_SUBARROW_OLD"))
            wx = i == 86 ? 95.0f : -279.0f;
        /* (1685) Gemeinsame Teile (Maske 0) zeichnet das ROM ohne
         * FUN_8c0837ac, also ohne Anker: Reiterleiste, Hintergrund und
         * Ortsfeld stehen im Original still. */
        ox = cx + (wx
                   + ((wtm || pm_twopage_old()) ? (g_anchor_hold != 0.0f ? g_anchor_hold : g_anchor) : 0.0f)) * sc;
        oy = cy - (k_widgets[i].pos[1]
                   + ((i >= 70 && i <= 85 && g_tab == PM_TAB_ITEM) ? (float)g_ring_slide[((i - 70) % 8) / 4] : 0.0f)) * sc;

        /* (1343) Die Senkrechte ist Mesh-z nur, weil die Wurzel der
         * meisten Menue-Meshes eine Achsvertauschung traegt (Zeile 1 der
         * Wurzelmatrix ~ (0, 0, +-1)). map_zoom_x/a liegen mit Einheits-
         * Wurzel schon in XY (erkannt an der Geometrie: z-Spanne ~ 0,
         * y-Spanne > 0; die Wurzelmatrix allein traf zu viele): FUN_8c0837ac setzt nur die
         * Translation (FUN_8c011498) und zeichnet das Objekt (FUN_8c0c3c04),
         * die Wurzelmatrix entscheidet also, welche Mesh-Achse oben ist.
         * Mit z waren diese Meshes eine Linie, also unsichtbar.
         * HH_PM_WIDGET_UP_OLD=1 = immer z. */
        static int up_old = -1;
        if (up_old < 0) { const char *e = getenv("HH_PM_WIDGET_UP_OLD"); up_old = (e && e[0] == '1'); }
        int flat_xy = 0;
        if (!up_old && m->vertex_count > 0) {
            float ylo = m->vertices[0].y, yhi = ylo, zlo = m->vertices[0].z, zhi = zlo;
            for (int v = 1; v < m->vertex_count; v++) {
                if (m->vertices[v].y < ylo) ylo = m->vertices[v].y;  if (m->vertices[v].y > yhi) yhi = m->vertices[v].y;
                if (m->vertices[v].z < zlo) zlo = m->vertices[v].z;  if (m->vertices[v].z > zhi) zhi = m->vertices[v].z;
            }
            flat_xy = (zhi - zlo) < 0.01f && (yhi - ylo) > 1.0f;   /* the mesh lies in XY */
        }
        {   /* SONDE HH_PM_WIDGET_DUMP=1: je Widget einmal Oberflaechen + Box */
            static int dump = -1; static unsigned char said[PM_WIDGET_COUNT];
            if (dump < 0) dump = getenv("HH_PM_WIDGET_DUMP") ? 1 : 0;
            if (dump && !said[i]) {
                float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
                said[i] = 1;
                for (int v = 0; v < m->vertex_count; v++) {
                    float px = ox + m->vertices[v].x * sc, py = oy - (flat_xy ? m->vertices[v].y : m->vertices[v].z) * sc;
                    if (px < lo[0]) lo[0] = px; if (px > hi[0]) hi[0] = px;
                    if (py < lo[1]) lo[1] = py; if (py > hi[1]) hi[1] = py;
                }
                fprintf(stderr, "[pmdump] %3d %-22s tab %d box x %5.0f..%5.0f y %5.0f..%5.0f flat_xy %d Oberfl %d\n",
                        i, k_widgets[i].name, (int)g_tab, lo[0], hi[0], lo[1], hi[1], flat_xy, m->surface_count);
                for (int nd = 0; nd < m->node_count && nd < 6; nd++) {
                    const float *L = m->nodes[nd].local_matrix;
                    fprintf(stderr, "[pmdump]       Knoten %d lokal [%.2f %.2f %.2f %.1f | %.2f %.2f %.2f %.1f | %.2f %.2f %.2f %.1f]\n", nd,
                            L[0], L[1], L[2], L[3], L[4], L[5], L[6], L[7], L[8], L[9], L[10], L[11]);
                }
                for (int s3 = 0; s3 < m->surface_count; s3++)
                    fprintf(stderr, "[pmdump]       s%d %s tex '%s' vram %08x argb %08x alpha %d add %d alpa %u texa %d\n", s3,
                            m->surf_visible[s3] ? "an " : "aus", m->surf_texture[s3], (unsigned)aob_surf_vram_now(m, s3),
                            (unsigned)m->surf_argb[s3], (int)m->surf_has_alpha[s3], (int)m->surf_additive[s3], AOB_SURF_ALPHA(m, s3), m->surf_texa[s3] >= 0 && m->surf_texa[s3] < m->texa_anim_count ? m->texa_anims[m->surf_texa[s3]].frame_count : -1);
            }
        }
        for (si = 0; si < m->surface_count; si++) {
            if (sorted && pm_surf_opaque(m, si) != opaque_pass) continue;   /* (2002) */
            uint32_t argb;
            float sx = 0.0f, sz = 0.0f;
            int c, end, k, bone, bni;
            if (!m->surf_visible[si]) continue;
            /* (578) Der Platz des Unterobjekts. Ein Widget wie
             * `STAT_LICENSE.AOB` besteht aus zehn Teilen -- Rahmen, vier
             * Rangzeichen, vier Sterne --, und WO sie liegen, steht nicht
             * in ihren Vertices (die stehen alle im Ursprung), sondern in
             * ihrem Knoten. Ohne diese zwei Zeilen lagen sie aufeinander;
             * das war der erste der drei Gruende aus (575).
             *
             * LOKAL, nicht `world_matrix`: die Wurzelmatrix dieser Meshes
             * ist eine Achsvertauschung (x -> -x, z -> -y). Der 2D-Pass
             * rechnet aber in den ROHEN Mesh-Achsen -- er nimmt Mesh-z als
             * Senkrechte. Gemessen an Knoten 2 von STAT_LICENSE: lokal
             * (-38,35 | 0 | -4,10), welt (38,35 | 4,10 | 0) -- die Welt-z
             * ist null, als Senkrechte also unbrauchbar. Die Hierarchie
             * dieser Modelle ist einstufig (ueber alle 57 Menue-Meshes
             * gezaehlt: Elternknoten nur -1 oder die Wurzel), damit ist
             * lokal zugleich relativ zur Wurzel. */
            bone = m->surf_bone[si];
            bni  = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[bone] : -1;
            if (bni >= 0 && bni < m->node_count) {
                sx = m->nodes[bni].local_matrix[3];
                sz = m->nodes[bni].local_matrix[flat_xy ? 7 : 11];
            }
            {   /* Textur oder Farbe. `aob_surf_vram_now()` statt
                 * `surf_vram[]` direkt: es liefert bei einer TEXA-Animation
                 * den Rahmen dieses Bildes. */
                uint32_t vram = aob_surf_vram_now(m, si);
                if (vram) { glEnable(GL_TEXTURE_2D); kmyBindTextureVRAM(vram); hud_sprite_bind_filter(m->surf_filter[si]); }
                else        glDisable(GL_TEXTURE_2D);
            }
            {   /* (1635) ADDI: additiv mischen wie der 3D-Pfad (kamui2,
                 * blend_additive -> SRC_ALPHA, ONE). Ohne das deckten die
                 * schwarzen BOTTOM_blue_*-Baender Reiterschrift und
                 * Hintergrund zu, und BG_Ring lag deckend obenauf.
                 * HH_PM_ADDI_OLD=1 = alt. */
                static int addi_old = -1;
                if (addi_old < 0) { const char *e = getenv("HH_PM_ADDI_OLD"); addi_old = (e && e[0] == '1'); }
                glBlendFunc(GL_SRC_ALPHA, (!addi_old && m->surf_additive[si]) ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            }
            argb = m->surf_argb[si];
            if (!pm_flash_old() && pm_flash_of_widget(i) >= 0) argb = pm_flash_argb(pm_flash_of_widget(i));   /* (2002) */
            if (m->cola_count > 0 && !getenv("HH_HUD_COLA_OLD")) {   /* (1903) the A/Y buttons pulse through their COLA bank */
                int on = m->surf_obj_node[si], nd = (on >= 0 && on < AOB_MAX_BONES) ? on + 1 : 0;
                asw_cola_model_tick(m);
                for (int q = 0; q < m->cola_count; q++)
                    if (m->colas[q].nd == nd && m->node_argb_count[nd] > 0) { argb = m->argb_table[m->node_argb_base[nd]]; break; }
            }
            {   /* (1635) ALPA (Deckkraft je Unterobjekt) wie im 3D-Pfad;
                 * die Platten unter Reitern und Ortsfeld sind im Original
                 * durchscheinend. HH_PM_ALPA_OLD=1 = alt. */
                static int alpa_old = -1;
                if (alpa_old < 0) { const char *e = getenv("HH_PM_ALPA_OLD"); alpa_old = (e && e[0] == '1'); }
                float a = (float)((argb >> 24) & 0xff) / 255.0f;
                if (!alpa_old) a *= (float)AOB_SURF_ALPHA(m, si) / 255.0f;
                glColor4f((float)((argb >> 16) & 0xff) / 255.0f,
                          (float)((argb >>  8) & 0xff) / 255.0f,
                          (float)( argb        & 0xff) / 255.0f, a);
            }
            const int corner_col = !pm_flash_old() && m->has_explicit_argb && m->cola_count == 0 && pm_flash_of_widget(i) < 0;
            c   = m->surf_idx_start[si];
            end = c + m->surf_idx_count[si];
            for (k = 0; k < m->surf_strip_count[si]; k++) {
                int len = m->surf_strip_lens[si][k], q;
                if (len < 3 || c + len > end) break;
                glBegin(GL_TRIANGLE_STRIP);
                for (q = 0; q < len; q++, c++) {
                    int vi = m->indices[c];
                    int ui = (c < m->index_count) ? (int)m->uv_indices[c] : -1;
                    if (vi < 0 || vi >= m->vertex_count) continue;
                    /* Die UV kommt aus der EIGENEN Ecke des SIND-Tripels,
                     * nicht aus dem Vertexindex -- siehe die SIND-Invariante
                     * in aob_loader.h. */
                    if (ui >= 0 && ui < m->uv_count)
                        glTexCoord2f(m->uvs[ui].u, m->uvs[ui].v);
                    /* (2002) the SIND corner's own ARGB: BOTTOM_blue_* run
                     * from black to 2b405d, SELECT_top_glow has two as well */
                    if (corner_col) {
                        uint32_t vc = aob_corner_argb(m, c, vi);
                        if (vc) glColor4f((float)((vc >> 16) & 0xff) / 255.0f, (float)((vc >> 8) & 0xff) / 255.0f, (float)(vc & 0xff) / 255.0f,
                                          (float)((vc >> 24) & 0xff) / 255.0f * (float)AOB_SURF_ALPHA(m, si) / 255.0f);
                    }
                    if (!pm_node_rot_old() && bni >= 0 && bni < m->node_count && !(m->vert_2d[vi] && flat_xy && !pm_equip_old())) {   /* (2003) a 2DOB ignores its node's rotation */
                        float w[3], v3[3] = { m->vertices[vi].x, m->vertices[vi].y, m->vertices[vi].z };
                        pm_node_xform(m, bni, v3, w);
                        glVertex2f(ox + w[0] * sc, oy - w[1] * sc);
                    } else
                    glVertex2f(ox + (m->vertices[vi].x + sx) * sc,
                               oy - ((flat_xy ? m->vertices[vi].y : m->vertices[vi].z) + sz) * sc);
                }
                glEnd();
            }
        }
        if (g_only_widget == i) {
            static int said;
            if (!said) {
                float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
                int s2;
                said = 1;
                for (s2 = 0; s2 < m->surface_count; s2++) {
                    int q, bo = m->surf_bone[s2];
                    int bn = (bo >= 0 && bo < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[bo] : -1;
                    float ax = 0.0f, az = 0.0f;
                    if (!m->surf_visible[s2]) continue;
                    if (bn >= 0 && bn < m->node_count) {
                        ax = m->nodes[bn].local_matrix[3];
                        az = m->nodes[bn].local_matrix[11];
                    }
                    for (q = m->surf_idx_start[s2];
                         q < m->surf_idx_start[s2] + m->surf_idx_count[s2] && q < m->index_count; q++) {
                        int v2 = m->indices[q];
                        float px, py;
                        if (v2 < 0 || v2 >= m->vertex_count) continue;
                        px = ox + (m->vertices[v2].x + ax) * sc;
                        py = oy - (m->vertices[v2].z + az) * sc;
                        if (px < lo[0]) lo[0] = px;  if (px > hi[0]) hi[0] = px;
                        if (py < lo[1]) lo[1] = py;  if (py > hi[1]) hi[1] = py;
                    }
                }
                fprintf(stderr, "[pause] Widget %d (%s): Bildschirmbox x %.0f..%.0f, "
                        "y %.0f..%.0f (Fenster %dx%d, Massstab %.2f)\n",
                        i, k_widgets[i].name, lo[0], hi[0], lo[1], hi[1], vw, vh, sc);
                /* JE OBERFLAECHE, und zwar weil der Bildvergleich hier
                 * prinzipiell nichts sagen kann: die Tafel ist ein einziges
                 * weisses, deckendes Rechteck (gemessen: 57905 von 58500
                 * Pixeln der Box sind 255/255/255), und neun weisse Teile
                 * darin sind unsichtbar, ob verschoben oder nicht. Was die
                 * Verschiebung tut, steht in den Koordinaten. */
                for (s2 = 0; s2 < m->surface_count; s2++) {
                    int q, bo = m->surf_bone[s2];
                    int bn = (bo >= 0 && bo < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[bo] : -1;
                    float ax = 0.0f, az = 0.0f;
                    float l2[2] = { 1e30f, 1e30f }, h2[2] = { -1e30f, -1e30f };
                    if (bn >= 0 && bn < m->node_count) {
                        ax = m->nodes[bn].local_matrix[3];
                        az = m->nodes[bn].local_matrix[11];
                    }
                    for (q = m->surf_idx_start[s2];
                         q < m->surf_idx_start[s2] + m->surf_idx_count[s2] && q < m->index_count; q++) {
                        int v2 = m->indices[q];
                        float px, py;
                        if (v2 < 0 || v2 >= m->vertex_count) continue;
                        px = ox + (m->vertices[v2].x + ax) * sc;
                        py = oy - (m->vertices[v2].z + az) * sc;
                        if (px < l2[0]) l2[0] = px;  if (px > h2[0]) h2[0] = px;
                        if (py < l2[1]) l2[1] = py;  if (py > h2[1]) h2[1] = py;
                    }
                    fprintf(stderr, "[pause]   Oberflaeche %d %s knoten %2d "
                            "versatz (%7.2f,%7.2f)  x %6.0f..%6.0f  y %6.0f..%6.0f\n",
                            s2, m->surf_visible[s2] ? "an " : "aus", bn, ax, az,
                            l2[0], h2[0], l2[1], h2[1]);
                }
            }
        }
        g_drawn_widgets++;
        if (g_pm_old_pass && getenv("HH_PM_PASS_TRACE"))
            fprintf(stderr, "[pm-pass] alt Reiter %d: %d %s x %.0f\n", (int)g_tab, i, k_widgets[i].name, ox);
    }

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);   /* (1635) nach ADDI zuruecksetzen */
    glDisable(GL_SCISSOR_TEST);                          /* (1638) */
    if (g_tab == PM_TAB_MAP) pm_draw_map_plan(cx, cy, sc);   /* (1334) */

    /* Der Text zuletzt: er liegt auf den Widgets, nicht darunter. Noch
     * in der eigenen Ortho -- `ui_text_draw_now()` rechnet selbst in
     * 640x480 und setzt seinen Zustand, aber der Haken muss aktiv sein. */
    pm_draw_text();
    g_tab = keep_tab; g_anchor = keep_anchor; g_pm_old_pass = 0;
    }
  }
    pm_draw_cant();                               /* (2087) */

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    /* (1352) FUN_8c07d808 from the page drawers, after the page: MAP and
     * ITEM only with the anchor at rest, DATA and STAT always. */
    if (!pm_gauge_old() && (g_tab == PM_TAB_DATA || g_tab == PM_TAB_STAT || g_anchor == 0.0f))
        player_hp_draw_menu();
    glMatrixMode(GL_PROJECTION); glPushMatrix();
    glMatrixMode(GL_MODELVIEW);  glPushMatrix();

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();

    /* Einmal je Lauf, und zwar UNBEDINGT: eine Zeile, die nur bei
     * gezeichneten Widgets kaeme, macht "gar nicht gerufen" von "mit
     * leerer Liste gerufen" ununterscheidbar -- derselbe Fehler wie in
     * (559). Hier faellt sofort auf, wenn der Reiter nicht anschlaegt. */
    {
        static long n;
        if (n % 200 == 0)
            fprintf(stderr, "[pause] Bild %ld, Reiter %d: %d von %d Widgets "
                    "gezeichnet\n", n, (int)g_tab, g_drawn_widgets,
                    PM_WIDGET_COUNT);
        n++;
    }
}

static void pause_menu_install_draw(void)
{
    if (g_draw_installed) return;
    kmyAddOverlayHook(pause_menu_draw);
    g_draw_installed = 1;
}

int pause_menu_init(int full_init)
{
    int i, n = 0;
    /* (1341) KORREKTUR: FUN_8c083bcc legt sein Argument nur nach
     * 0x8c244410 (0x8c083bd2..0x8c083be2) und baut den Satz IMMER neu auf.
     * 0x8c244410 ist der Kartenmodus: != 0 kippt FUN_8c08c52c die Karten-
     * vertices beim Anlegen einmal in die Bildebene und der MAP-Reiter
     * zeichnet ueber FUN_8c08bd1c; 0 kippt FUN_8c08b85c / FUN_8c0b2758 in
     * jedem Bild.  Kein Neuladen-Schalter.  HH_PM_INIT_OLD=1 = der alte
     * Sprung (mit 0 nichts neu laden). */
    static int init_old = -1;
    if (init_old < 0) { const char *e = getenv("HH_PM_INIT_OLD"); init_old = (e && e[0] == '1'); }
    if (init_old && g_loaded && !full_init) return pause_menu_loaded_count();
    pm_free_models();          /* NICHT pause_menu_reset(): siehe dort */
    for (i = 0; i < PM_WIDGET_COUNT; i++) {
        g_widget_model[i] = model_for(k_widgets[i].dir, k_widgets[i].name);
        if (g_widget_model[i] >= 0) n++;
    }
    g_loaded = 1; g_pm_load_no++;
    pause_menu_install_draw();
    {
        int tex = 0, surf = 0, k;
        for (k = 0; k < g_model_count; k++) {
            tex += g_model_tex[k];
            surf += g_model[k] ? g_model[k]->surface_count : 0;
        }
        fprintf(stderr, "[pause] Widgetsatz: %d von %d Eintraegen haben ein Mesh "
                "(%d eindeutige Modelle, %d von %d Oberflaechen haben eine Textur; "
                "%d ohne Namen, %d mit Namen aber ohne Datei, full_init=%d)\n",
                n, PM_WIDGET_COUNT, g_model_count, tex, surf,
                g_pm_tex_noname, g_pm_tex_nofile, full_init);
    }
    return n;
}

void pause_menu_set_tab(PmTab t)
{
    if (t < 0 || t >= PM_TAB_COUNT || t == g_tab) return;
    /* Der Anker traegt den Weg, nicht ein Zaehler daneben: `FUN_8c0837ac`
     * addiert `DAT_8c14b73c` zur x JEDES Widgets, eine Reiterbewegung IST
     * also ein Verschieben dieses einen Werts. Ein Reiterschritt ist eine
     * volle Bildschirmbreite (der Schieber wickelt bei +-0x280 um).
     *
     * Vorzeichen: nach rechts (t groesser) laeuft der Inhalt nach links,
     * der Anker startet also positiv und laeuft auf 0 zu -- das neue
     * Blatt kommt von rechts herein. */
    {
        int d = (int)t - (int)g_tab;
        /* (1684) Umlauf (STAT -> MAP, MAP -> STAT) ist EIN Schritt: das ROM
         * setzt die Richtung DAT_8c14b744 = +-1 und schiebt eine Breite
         * (0x8c08836a); vorher fuhr der Port hier drei Breiten weit.
         * HH_PM_WRAP_SLIDE_OLD=1 = alt. */
        const char *wo = getenv("HH_PM_WRAP_SLIDE_OLD");
        if (!(wo && wo[0] == '1')) {
            if (d == PM_TAB_COUNT - 1)  d = -1;
            if (d == -(PM_TAB_COUNT - 1)) d = 1;
        }
        g_anchor = (float)d * PM_SLIDE_WIDTH;
        g_prev_tab = (int)g_tab; g_slide_dir = d > 0 ? 1 : -1;
        g_pm_flash[d > 0 ? PM_FL_R : PM_FL_L] = 10;
    }
    g_tab = t;
}

/* Ein Ankerschritt, ohne die Zustandsmaschine drumherum. Getrennt, weil
 * `pause_menu_tick()` den Zustand aus `game_mode_get()` neu setzt und
 * damit jedes Aufhalten von aussen ueberschreibt -- der Selbsttest kam
 * zweimal nicht an diese acht Zeilen heran und mass den Anker, den er
 * selbst gesetzt hatte. Was geprueft werden soll, darf nicht hinter der
 * Bedingung liegen, die der Test nicht herstellen kann. */
static void pm_anchor_step(void)
{
    if (g_anchor > 0.0f) {
        g_anchor -= PM_SLIDE_STEP;
        if (g_anchor < 0.0f) g_anchor = 0.0f;
    } else if (g_anchor < 0.0f) {
        g_anchor += PM_SLIDE_STEP;
        if (g_anchor > 0.0f) g_anchor = 0.0f;
    }
}

/* ── Der Start-Knopf: `FUN_8c04ceac` ──────────────────────────────────
 *
 * (581). Der Auslöser ist seit todo.md (207) bekannt, verdrahtet war er
 * nie -- das Menue ging nur mit `HH_PAUSEMENU_FORCE=1` auf. Das ROM, je
 * Bild aus `FUN_8c04efe0`:
 *
 *     wenn FUN_8c07100c(0xbd, 1) == 0:                 // das Tor
 *         wenn FUN_8c08d890(pad,6) != 0                // Achse 6
 *            und (DAT_8c14b498 & 0x80)                 // "Menue erlaubt"
 *            und NICHT FUN_8c08d910(pad,0x20):         // Taste 0x20 NICHT
 *             wenn FUN_8c073980() == 2: FUN_8c073870(_DAT_8c20cd48)  // zu
 *             sonst: _DAT_8c20cd48 = Modus; FUN_8c073870(2)          // auf
 *     sonst:
 *         FUN_8c09308a()                               // der VRMenu-Schieber
 *
 * DAS TOR IST HERUM, WIE ES AUSSIEHT: Flagge 0xbd/1 GESETZT heisst
 * VRMenu, GELOESCHT heisst Pausenmenue -- `VRMENU.ASB` beendet sich mit
 * `set_flag(0xbd, 1, 0)`, loescht also beim Bestaetigen. Der Port startet
 * die Zahlenflaggen auf 0, liegt damit auf dem Pausenmenue-Zweig, und das
 * ist der richtige Normalfall.
 *
 * DIE TASTE: auf der DC ist es Start. Im Port ist Start (Gamepad) schon
 * mit dem Szenenwechsel belegt (`game_main.c`, zusammen mit L), also
 * ESCAPE auf der Tastatur und BACK am Gamepad. Eine Umbelegung von Start
 * gehoerte in `game_main.c` -- und die wird in diesem Zweig nicht
 * committet, eine Aenderung dort waere beim naechsten Commit weg.
 *
 * RETURN waere die naheliegende Wahl gewesen und ist FALSCH: sie ist
 * dreifach belegt (`puzzle_input.c` bestaetigen, `interaction_mode.c`
 * antworten, `ui_text.c` weiterblaettern). Ein Druck haette den Dialog
 * weitergeschaltet UND das Menue geoeffnet. Nachgesehen, bevor die Taste
 * stehenblieb -- eine Belegung, die nur in vier anderen Dateien steht,
 * faellt beim Bauen nicht auf.
 *
 * `DAT_8c14b498 & 0x80` ("Menue erlaubt") ist mit dem einzigen
 * Modalzustand nachgebildet, den dieser Port fuehrt: waehrend
 * `interaction_mode_active()` tut der Knopf nichts. Das deckt den Sinn
 * ("waehrend eines Dialogs kein Pausenmenue"), nicht das Register.
 *
 * NICHT nachgebildet: dass Taste 0x20 dabei NICHT gedrueckt sein darf --
 * eine zweite Taste, deren Rolle unbekannt ist. Benannte Luecke. */
static int g_saved_mode = -1;
static int g_toggle_prev;
/* (1395) FUN_8c02a974 (API[596]) -> FUN_8c083534: the end of disc 1 opens
 * the menu save-only -- 0x8c14d780 = 1 (g_disc_end), DATA page 2 = SAVE
 * (0x8c14da20), 0x8c244414 = 1 (B, Start and the tab keys do nothing),
 * with STRING_COLLECTION rows 142/143 ("End of Disc" / "Please save your
 * game") in Font_menu at (520, 47) / (520, 62), width 0x168.  A successful
 * save (0x8c086c24..0x8c086ca8) fades to black over 10 frames
 * (FUN_8c070114(0, 1, 10)) and counts 0x8c14d784; at 21 it hides the HP
 * gauge and from then on draws a black 640x480 rectangle every frame --
 * the game waits for disc 2 (FUN_8c09ebc4 polls).  The port, with cd1
 * only, holds the black fade. */
static int g_disc_end;       /* 0x8c14d780 */
static int g_disc_end_ctr;   /* 0x8c14d784 */
static void pm_open_menu(void);

int pause_menu_start_gate(void)
{
    /* `FUN_8c07100c(0xbd, 1) == 0` -- 0 heisst Pausenmenue. */
    return asb_cond_flag_query(0xbd, 1) ? 0 : 1;
}

/* FUN_8c08a948 + FUN_8c073870(_DAT_8c20cd48): the menu's close, shared by
 * Start and (1345) B. */
/* (1348) the menu's sound, FUN_8c08a434 (0x8c08a7xx) / FUN_8c08a948:
 * open: FUN_8c0d7918(4) holds the world's emitters (layer < 4), the
 * listener is pushed and set to the player (FUN_8c0d753e, FUN_8c0d7444(1,0)),
 * and FUN_8c0d5450(_DAT_8c244418, *0x8c240118, 0, .., 1) starts sound 0 of
 * group 0x25 -- Menu\OptionAtmos_Loop -- at 0.5 (0x8c08a808 = 0x3f000000);
 * close: FUN_8c0d7918(0), the listener popped (FUN_8c0d75f4), the
 * atmosphere stopped (FUN_8c0d4b9c).  HH_PM_SOUND_OLD=1 = none of it. */
static int g_pm_atmos = -1;
static int pm_sound_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_SOUND_OLD"); v = (e && e[0] == '1'); }
    return v;
}
/* (1352) FUN_8c08a434: _DAT_8c2444ac = FUN_8c07e670() (the HP gauge,
 * record 1 at 0x8c2437e0, is already showing), then FUN_8c07cb8e(2) -- shown
 * at once; FUN_8c08a948: unless it was showing, FUN_8c07cc80(2, 0) -- hidden
 * at once.  The menu always shows Jack's gauge.  HH_PM_GAUGE_OLD=1 = not. */
static int g_pm_gauge_was;
static int pm_gauge_old(void) { const char *e = getenv("HH_PM_GAUGE_OLD"); return e && e[0] == '1'; }
static void pm_gauge_open(void)
{
    if (pm_gauge_old()) return;
    g_pm_gauge_was = hud_gauge_target_shown(1);
    hud_gauge_show(1, 2);
    fprintf(stderr, "[pause] HP-Leiste gezeigt (vorher %s; Satz 1 aktiv %d, gezeichnet %d, Alpha %.2f)\n",
            g_pm_gauge_was ? "sichtbar" : "verborgen", hud_gauge_enabled(1), hud_gauge_drawn(1), hud_gauge_alpha(1));
}
static void pm_gauge_close(void)
{
    if (pm_gauge_old()) return;
    if (!g_pm_gauge_was) hud_gauge_hide(1, 2);
}

static void pm_sound_open(void)
{
    if (pm_sound_old()) return;
    pos_audio_menu_pause(1, -1);
    if (g_pm_atmos >= 0) pos_audio_emitter_free(g_pm_atmos);
    g_pm_atmos = pos_audio_emitter_start("Menu\\OptionAtmos_Loop", 0, 0, 0, 0, 0, 0.5f, 1, 0);
    fprintf(stderr, "[pause] Menue-Atmo %s\n", g_pm_atmos >= 0 ? "laeuft" : "nicht gefunden");
}
static void pm_sound_close(void)
{
    if (pm_sound_old()) return;
    if (g_pm_atmos >= 0) { pos_audio_emitter_free(g_pm_atmos); g_pm_atmos = -1; }
    pos_audio_menu_pause(0, -1);
}

/* (1358) DAT_8c14a218 im Menue: FUN_8c08a434 sichert ihn
 * (_DAT_8c244498), der Menuetakt FUN_8c087e30 zaehlt ihn im Modus 2 je Bild
 * weiter -- damit pulsieren die Kartenmarker (COLA, 1358) und laufen TEXA
 * (im Port lief er schon) --, und FUN_8c08a948 setzt ihn beim Schliessen
 * zurueck: die Welt hat
 * nichts von der Menuezeit gemerkt.  HH_PM_CLOCK_OLD=1 = alt (steht). */
static int      g_pm_clock_saved_ok;
static unsigned g_pm_clock_saved;
static int pm_clock_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_CLOCK_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static void pm_clock_open(void)
{
    g_pm_clock_saved = video_frames();
    if (pm_clock_old()) return;
    g_pm_clock_saved = video_frames(); g_pm_clock_saved_ok = 1;
}
static void pm_clock_close(void)
{
    if (pm_clock_old() || !g_pm_clock_saved_ok) return;
    if (getenv("HH_COLA_TRACE"))
        fprintf(stderr, "[pause] Bildzaehler %u -> %u zurueck (FUN_8c08a948)\n", video_frames(), g_pm_clock_saved);
    video_clock_set(g_pm_clock_saved); g_pm_clock_saved_ok = 0;
}

static void pm_close(const char *why)
{
    pm_clock_close();                        /* (1358) */
    pm_sound_close();                        /* (1348) */
    pm_gauge_close();                        /* (1352) */
    hero_gear_pause_close();                 /* (819) FUN_8c08a948: Brille zurueck */
    game_mode_set(g_saved_mode >= 0 ? g_saved_mode : 5);
    fprintf(stderr, "[pause] zu (%s) -- Modus zurueck auf %d\n", why, game_mode_get());
}

/* (1345) B (pad button 3, FUN_8c08d890 + the repeat id 3) closes the menu
 * from MAP (0x8c08857c..0x8c08860e), DATA (0x8c0889ce..0x8c088a0e, unless
 * 0x8c244414 -- the save-only menu FUN_8c083534 opens for the disc swap,
 * which this port does not have) and STAT (0x8c088946..0x8c0889c6).  ITEM
 * (0x8c0894a0) has its own longer branch, not built.  Keyboard: Backspace.
 * HH_PM_B_OLD=1 = B does nothing; probe HH_PM_B_AT=<frame>. */
static void pm_item_cancel_choice(void);
static void pm_b_keys(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_PM_B_OLD"); old = (e && e[0] == '1'); }
    if (old || !g_open || game_mode_get() != PAUSE_MENU_GAME_MODE) return;
    if (g_disc_end) return;                      /* (1395) 0x8c0889e0 */
    int b = g_input.keys[SDL_SCANCODE_BACKSPACE] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_B));
    { const char *e = getenv("HH_PM_B_AT"); if (e && atol(e) == (long)kmyGetFrameCount()) b = 1; }
    if (!b) return;
    /* ITEM: state 0 (browsing) closes the same way at the end of its branch
     * (0x8c089a8c..0x8c089abe); state 1 (the use/cancel choice) takes B
     * as cancel (0x8c089d14, the port's '[' path) -- other states keep it. */
    if (g_tab == PM_TAB_ITEM && g_item_state == 1) {
        if (!pm_repeat(3)) return;
        pm_item_cancel_choice();
        return;
    }
    if (g_tab == PM_TAB_ITEM && g_item_state != 0) return;
    if (!pm_repeat(3)) return;
    pm_close("B");
}

/* (1720) the press that skipped a cutscene must not open the menu as well */
void pause_menu_swallow_start(void) { g_toggle_prev = 1; }

static void pm_start_button(void)
{
    int down = (g_input.keys[SDL_SCANCODE_ESCAPE] != 0)
            || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_BACK)) != 0;
    int edge = down && !g_toggle_prev;
    g_toggle_prev = down;
    { const char *e = getenv("HH_PM_START_AT");      /* probe; HH_PAUSEMENU_TAB/_SUB apply on that open */
      if (e && atol(e) == (long)kmyGetFrameCount()) { edge = 1; pm_force_tab(); } }
    if (!edge) return;
    if (interaction_mode_active()) return;      /* "Menue erlaubt" */
    /* (706) the register itself, now that the mode table is read: bit
     * 0x80 of DAT_8c14b498.  Closing is the mode-2 compare below, which
     * must stay reachable -- mode 2's own flags (0x0280) carry the bit. */
    if (!(game_mode_tick_flags(game_mode_get()) & GM_MENU_ALLOWED)) {
        static int said = 0;
        if (said < 4) { said++;
            fprintf(stderr, "[pause] Start: Modus %d erlaubt kein Menue (Flaggen 0x%04x)\n",
                    game_mode_get(), game_mode_tick_flags(game_mode_get())); }
        return;
    }

    if (!pause_menu_start_gate()) {
        if (licence_test_pause()) return;                      /* (1806) */
        /* Das ROM oeffnet hier den VRMenu-Schieber. Den gibt es nicht --
         * und eine Zeile zu drucken ist ehrlicher, als still nichts zu
         * tun und den Knopf fuer kaputt zu halten. */
        fprintf(stderr, "[pause] Start: Flagge 0xbd/1 ist gesetzt -- die DC "
                "zeigte hier den VRMenu-Schieber (FUN_8c09308a), den dieser "
                "Port nicht hat\n");
        return;
    }
    if (game_mode_get() == PAUSE_MENU_GAME_MODE) {
        if (g_disc_end) return;                  /* (1395) 0x8c244414: the save-only menu stays */
        pm_close("Start");
    } else {
        pm_open_menu();
    }
}

/* FUN_8c073870(2) + FUN_8c08a434: open the menu (Start, and (1395) the
 * end of disc 1) */
static void pm_open_menu(void)
{
    {
        g_saved_mode = game_mode_get();
        game_mode_set(PAUSE_MENU_GAME_MODE);
        hero_gear_pause_open();                  /* (819) FUN_8c08a434: Brille ab, gesichert */
        rumble_stop();                           /* (1686) kein Nachruetteln im Menue */
        pm_sound_open();                         /* (1348) */
        pm_clock_open();                         /* (1358) */
        pm_gauge_open();                         /* (1352) */
        {   /* (1636) Sonde HH_PM_GIVE="id[:anzahl],..." -- legt beim ersten
             * Oeffnen Gegenstaende ins Inventar, damit die ITEM-Seite headless
             * etwas zu zeigen hat. "id-" sperrt die id zusaetzlich (Kreuz). */
            static int given = 0;
            const char *e = getenv("HH_PM_GIVE");
            if (!given && e && *e) {
                given = 1;
                while (*e) {
                    char *end; long id = strtol(e, &end, 0), n = 1;
                    if (end == e) break;
                    e = end;
                    if (*e == ':') { n = strtol(e + 1, &end, 0); e = end; }
                    int lock = 0;
                    if (*e == '-') { lock = 1; e++; }
                    inventory_add((int)id, (int)n);
                    if (lock) inventory_set_available((int)id, 0);
                    fprintf(stderr, "[pm-give] id %ld x%ld %s -> %d\n", id, n, lock ? "gesperrt" : "", inventory_count((int)id));
                    while (*e == ',' || *e == ' ') e++;
                }
            }
        }
        inventory_rings_rebuild();               /* (833) FUN_8c08a434 -> FUN_8c083850 */
        g_item_state = 0;                        /* (836) */
        g_prev_model = NULL;                     /* (845) FUN_8c08a434: _DAT_8c246074 = 0 */
        {   /* `FUN_8c08a434`: liegt ein Ziel an, wird es beim Oeffnen
             * eingeloest und das Menue springt auf DATA/Objective. Das
             * ist der Weg, auf dem ein Skript (API[302]) den Spieler auf
             * ein neues Ziel stoesst -- 30 Aufrufstellen im Korpus. */
            int pend = objectives_take_pending();
            if (pend >= 0) {
                g_tab = PM_TAB_DATA;
                pause_menu_set_data_submode(PM_DATA_OBJECTIVE);
                fprintf(stderr, "[pause] neues Ziel %d ('%s') -- DATA/Objective\n",
                        pend, objectives_name(pend) ? objectives_name(pend) : "-");
                {   /* Sonde gewinnt (1358); pm_force_tab() wirkt nur einmal */
                    const char *te = getenv("HH_PAUSEMENU_TAB");
                    if (te && *te >= '0' && *te <= '3') g_tab = (PmTab)(*te - '0');
                    /* (1690) die Unterseiten-Sonde ebenso -- sonst blieb
                     * HH_PAUSEMENU_SUB bei anliegendem Ziel auf 1 */
                    te = getenv("HH_PAUSEMENU_SUB");
                    if (te && *te >= '0' && *te <= '3') pause_menu_set_data_submode(*te - '0');
                }
            }
        }
        fprintf(stderr, "[pause] auf -- Modus %d gemerkt\n", g_saved_mode);
    }
}

/* Reiterwechsel. Das ROM nimmt dafuer die Steuerkreuz-Richtungen; im Port
 * sind `<-`/`->` im Level schon Bewegung und Kameraschwenk (`game_main.c`,
 * Zeilen 2168/2240), und eine Sperre dafuer gehoerte in genau die Datei,
 * die dieser Zweig nicht committet. Also **Komma und Punkt** -- beide frei,
 * nachgesehen wie in (581) -- und am Gamepad das **Steuerkreuz**, das im
 * Level frei ist (benutzt wird es nur in `browser_scene_update`).
 *
 * Ein laufender Schiebevorgang wird nicht unterbrochen: das ROM fuehrt in
 * `DAT_8c14b740` den Reiter, von dem eine Bewegung ausgeht, und -1 heisst
 * "steht still". Hier steht dafuer der Anker selbst -- ist er ungleich 0,
 * laeuft gerade eine. */
static int g_tabkey_prev;

/* (1335) MAP tab view state, FUN_8c08ad90 (open) and the input block of the
 * undiscovered function at 0x8c08821c (0x8c0886d8..0x8c0888a0), raw:
 *   want -= btn(2) * 0.02; want += btn(4) * 0.02  -- pause pad set
 *     (FUN_8c08dce8 mode 2, 0x8c08de9a): 2 = A, 4 = X; 0x8c14d79c
 *   pan.x -= (axis 8 - axis 7) * 4; pan.y += (axis 9 - axis 10) * 4
 *     -- 7..10 = the stick half axes 0x82..0x85; 0x8c245f5c / 0x8c245f60
 *   FUN_8c08bdec 0x8c08c268: want clamped to [1/3, 3]; when it differs
 *     from the current zoom 0x8c14d7a0 the pan is rescaled with it.
 * Per drawn frame like the ROM (the menu counts frames, see pm_tab_keys).
 * Keyboard stand-ins: '+' / '-' for X / A, the arrow keys for the stick.
 * The Kreuz-down (button 14) branch that moves the centre 0x8c245e68 in a
 * frame turned by 0x8c245f58 is not built. */
/* (1337) FUN_8c08ad90: slot 1 is (re)filled only while FUN_8c030adc says armed */
static void pm_map_primary(void)
{
    float t[3];
    if (seq_puzzle_armed() && seq_puzzle_target(t)) map_hud_set_primary(map_hud_active(), t);
}
static void pm_map_open(void)
{
    g_map_zoom = g_map_want = 1.0f; g_map_pan[0] = g_map_pan[1] = 0.0f;
    pm_map_primary();
}
static void pm_map_keys(void)
{
    if (g_tab != PM_TAB_MAP) return;
    float want0 = g_map_want;
    int out = g_input.keys[SDL_SCANCODE_MINUS] || g_input.keys[SDL_SCANCODE_KP_MINUS]
           || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_A));
    int in  = g_input.keys[SDL_SCANCODE_EQUALS] || g_input.keys[SDL_SCANCODE_KP_PLUS]
           || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_X));
    g_map_want += 0.02f * (float)(in - out);
    float sx = g_input.gp_left_x, sy = -g_input.gp_left_y;          /* up = +1 */
    /* (1339) the d-pad, 0x8c0887e2..0x8c088888: buttons 14/13 (down/up)
     * move 0x8c245f60 by -2/+2, 11/12 (left/right) move 0x8c245f5c by
     * +2/-2 per frame -- half the stick's 4, the same directions.  The
     * arrow keys stand in for the d-pad (they drove the stick path before;
     * HH_PM_MAP_DPAD_OLD=1 = that again). */
    static int dold = -1;
    if (dold < 0) { const char *e = getenv("HH_PM_MAP_DPAD_OLD"); dold = (e && e[0] == '1'); }
    int dl = g_input.keys[SDL_SCANCODE_LEFT]  || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_LEFT));
    int dr = g_input.keys[SDL_SCANCODE_RIGHT] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_RIGHT));
    int du = g_input.keys[SDL_SCANCODE_UP]    || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_UP));
    int dd = g_input.keys[SDL_SCANCODE_DOWN]  || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_DOWN));
    if (dold) {
        if (dl) sx = -1.0f;
        if (dr) sx =  1.0f;
        if (du) sy =  1.0f;
        if (dd) sy = -1.0f;
    } else {
        const char *e = getenv("HH_PM_MAP_DPAD");          /* probe "dx:dy", -1/0/1, up = +1 */
        int px = 0, py = 0;
        if (e && sscanf(e, "%d:%d", &px, &py) == 2) { dl |= px < 0; dr |= px > 0; du |= py > 0; dd |= py < 0; }
        g_map_pan[1] -= 2.0f * (float)dd;
        g_map_pan[1] += 2.0f * (float)du;
        g_map_pan[0] += 2.0f * (float)dl;
        g_map_pan[0] -= 2.0f * (float)dr;
    }
    {   /* HH_PM_MAP_INPUT="zoom:sx:sy" -- a held input from the outside */
        const char *e = getenv("HH_PM_MAP_INPUT"); float z = 0, a = 0, b = 0;
        if (e && sscanf(e, "%f:%f:%f", &z, &a, &b) == 3) { g_map_want += 0.02f * z; sx = a; sy = b; }
    }
    if (g_map_want < want0 - 0.01f) g_map_out_t = 10;         /* (1340) 0x8c08873c */
    else if (g_map_want - 0.01f > want0) g_map_in_t = 10;
    g_map_pan[0] -= sx * 4.0f;
    g_map_pan[1] += sy * 4.0f;
    if (g_map_want > 3.0f) g_map_want = 3.0f;
    else if (g_map_want < 1.0f / 3.0f) g_map_want = 1.0f / 3.0f;
    if (g_map_want != g_map_zoom) {
        float r = g_map_want / g_map_zoom;
        g_map_pan[0] *= r; g_map_pan[1] *= r;
        g_map_zoom = g_map_want;
    }
}

/* (1683) Haltewiederholung des Menues, FUN_8c0881d0 + 0x8c08822a..: eine
 * Taste wirkt beim Druck sofort, dann erst nach 7 Bildern wieder, jede
 * weitere Wiederholung ein Bild schneller (7 - n, n bis 3 = 4 Bilder);
 * Loslassen setzt n zurueck.  Je Taste ein eigener Zaehler. */
typedef struct { int held, wait, n; } PmRepeat;
static int pm_hold_repeat(PmRepeat *r, int down)
{
    if (!down) { r->held = 0; r->n = 0; return 0; }
    if (!r->held) { r->held = 1; r->wait = 7; r->n = 0; return 1; }
    if (--r->wait > 0) return 0;
    if (r->n < 3) r->n++;
    r->wait = 7 - r->n;
    return 1;
}
static int pm_dpad_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_DPAD_TABS"); v = (e && e[0] == '1'); }
    return v;
}

/* (1683) Reiterwechsel ueber die TRIGGER: Pausenbelegung FUN_8c08dce8 Fall 2
 * legt Taste 1 auf 0x78 (L, im Spiel Ducken) und Taste 0 auf 0x79 (R); der
 * Menuetakt 0x8c08826c (Taste 1) zaehlt den Reiter 0x8c14b730 herunter,
 * 0x8c0883ca (Taste 0) hinauf, beide mit Umlauf (0 <-> 3).  Das
 * Steuerkreuz gehoert dem Reiterinhalt (MAP schiebt, DATA blaettert die
 * Unterseiten, ITEM waehlt die Spalte).  `,` / `.` bleiben als Tastatur.
 * HH_PM_DPAD_TABS=1 = alt (Kreuz links/rechts wechselt den Reiter, ohne Umlauf). */
static void pm_tab_keys(void)
{
    if (pm_dpad_old()) {
        int left  = (g_input.keys[SDL_SCANCODE_COMMA] != 0)
                 || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_LEFT)) != 0;
        int right = (g_input.keys[SDL_SCANCODE_PERIOD] != 0)
                 || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) != 0;
        int down  = left || right;
        int edge  = down && !g_tabkey_prev;
        g_tabkey_prev = down;
        if (!edge || g_anchor != 0.0f || g_disc_end) return;   /* (1395) 0x8c088278 */
        if (left  && g_tab > 0)                pause_menu_set_tab((PmTab)(g_tab - 1));
        if (right && g_tab < PM_TAB_COUNT - 1) pause_menu_set_tab((PmTab)(g_tab + 1));
        return;
    }
    static PmRepeat rl, rr;
    int left  = g_input.keys[SDL_SCANCODE_COMMA]  || g_input.gp_trigger_l >= 0.5f;
    int right = g_input.keys[SDL_SCANCODE_PERIOD] || g_input.gp_trigger_r >= 0.5f;
    int fl = pm_hold_repeat(&rl, left), fr = pm_hold_repeat(&rr, right);
    if (g_anchor != 0.0f || g_disc_end) return;            /* (1395) 0x8c088278 */
    if (fl) pause_menu_set_tab((PmTab)((g_tab + PM_TAB_COUNT - 1) % PM_TAB_COUNT));
    else if (fr) pause_menu_set_tab((PmTab)((g_tab + 1) % PM_TAB_COUNT));
    /* (1770) 0x8c0883ae / 0x8c08853c: FUN_8c0d6a64(*0x8c240118, 1, 4, 0.0, 0.25)
     * -- group 37 sound 1, the page swish, not one of the four clicks */
    if (fl || fr) pos_audio_emitter_start("Menu\\LR_Scroll_2", 0, 0, 0, 0, 0, 0.25f, 0, 0);
    if ((fl || fr) && getenv("HH_PM_NAV_TRACE"))
        fprintf(stderr, "[pause-nav] Bild %u: Reiter -> %d\n", (unsigned)kmyGetFrameCount(), (int)g_tab);
}

/* (1683) Steuerkreuz links/rechts (Tasten 11/12 = 0x8e/0x8f) oder der Stick
 * ueber 0,95 (Achsen 7/8), mit Haltewiederholung -- fuer DATA und ITEM. */
static void pm_cross_lr(int *fl, int *fr)
{
    static PmRepeat rl, rr;
    int l = g_input.keys[SDL_SCANCODE_LEFT]  || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_LEFT))
         || g_input.gp_left_x < -0.95f;
    int r = g_input.keys[SDL_SCANCODE_RIGHT] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_RIGHT))
         || g_input.gp_left_x >  0.95f;
    *fl = pm_hold_repeat(&rl, l);
    *fr = pm_hold_repeat(&rr, r);
    if (pm_dpad_old()) *fl = *fr = 0;
}

/* Die Unterseiten des DATA-Reiters, und der Cursor der Optionsseite.
 *
 * (1683) KORREKTUR: Die Auswahl gibt es doch -- Steuerkreuz links/rechts
 * (0x8c088a4a..0x8c088bf0, siehe pm_cross_lr), im Port jetzt gebaut. Die
 * vier Tasten hier bleiben als Tastaturbequemlichkeit des Ports:
 *
 *     [  ]   Unterseite zurueck / vor
 *     \      Cursor der Optionsseite eine Zeile weiter (umlaufend)
 *     ;      die Zeile unter dem Cursor umschalten
 *
 * Alle vier gegen `src/` und `sdk/impl/` geprueft: keine ist anderweitig
 * belegt. */
static unsigned char g_subkey_prev[4];

/* (679) The SAVE sub-page, FUN_8c0866a4's `DAT_8c14da20 == 2` arm:
 * savegame_frame + savegame_bottom, the list FUN_8c09c714(108, 141,
 * anchor, cursor, 1) with the "Empty Slot" row (122) after the files, the
 * cursor widget savegame_select[DAT_8c14da48] (y = 71 - 20 n).  A on a
 * file -> "Overwrite?" (98) in Font_Menu at anchor+320/330 with "Save"
 * (21) right-aligned at anchor+300/350 and "Cancel" (2) at anchor+340/350
 * (chosen white, the other 0xaaffffff, DAT_8c14daa8); A on the empty row
 * or Save -> FUN_8c09c34c(n + 1) = the VMU write, then "Saving, do not
 * turn the power off ..." (102) at anchor+320/338 for 50 frames
 * (DAT_8c14d7a8); a failed write shows row 144 instead. */
static int g_save_choice;       /* DAT_8c14daa8: 0 Save, 1 Cancel */
static int g_save_msg_frames;   /* DAT_8c14d7a8 */

static int pm_save_rows(void)
{
    int n = save_game_count();
    return n < SAVE_SLOTS ? n + 1 : n;      /* + the empty row */
}

static void pm_save_commit(int row)
{
    int n = save_game_count();
    int slot = row < n ? save_game_slot_of(row) : -1;
    if (slot < 0)                            /* the first free file */
        for (int i = 0; i < SAVE_SLOTS && slot < 0; i++) if (!save_game_header(i, NULL)) slot = i;
    int ok = slot >= 0 && save_game_write(slot);
    if (ok && g_disc_end && !g_disc_end_ctr) {   /* (1395) 0x8c086c2e..0x8c086c46 */
        screen_fade_start(0u, 10, 1);
        g_disc_end_ctr = 1;
        fprintf(stderr, "[pause] Ende von Disc 1: gespeichert in Datei %d, Abblende\n", slot);
    }
    g_save_msg = ok ? 102 : 144;
    g_save_msg_frames = 0x32;
}

static void pm_save_keys(int down, int confirm, int cancel)
{
    if (g_save_msg_frames > 0 && --g_save_msg_frames == 0) g_save_msg = 0;
    if (g_save_prompt) {
        if (down) g_save_choice ^= 1;
        if (cancel) g_save_prompt = 0;
        if (confirm) {
            g_save_prompt = 0;
            if (g_save_choice == 0) pm_save_commit(g_save_cur);
        }
        return;
    }
    int rows = pm_save_rows();
    if (g_save_cur >= rows) g_save_cur = rows - 1;
    if (down) g_save_cur = (g_save_cur + 1) % rows;
    if (confirm) {
        if (g_save_cur < save_game_count()) { g_save_prompt = 1; g_save_choice = 0; }
        else pm_save_commit(g_save_cur);
    }
}

static void pm_save_draw(float a)
{
    const char *t;
    if (g_disc_end) {                            /* (1395) FUN_8c083534 */
        if ((t = locale_table_row("STRING_COLLECTION", 142))) pm_text_at("Font_menu", 520.0f, 47.0f, 0xffffffffu, t, PM_ALIGN_C);
        if ((t = locale_table_row("STRING_COLLECTION", 143))) pm_text_at("Font_menu", 520.0f, 62.0f, 0xffffffffu, t, PM_ALIGN_C);
    }
    save_game_draw_list(0x6c, 0x8d, (int)a, 0xffffffffu, 1, g_save_cur);
    if (g_save_prompt) {
        if ((t = locale_table_row("STRING_COLLECTION", 98))) pm_text_at("Font_Menu", a + 320.0f, 330.0f, 0xffffffffu, t, PM_ALIGN_C);
        if ((t = locale_table_row("STRING_COLLECTION", 21))) pm_text_at("Font_Estile", a + 300.0f, 350.0f, g_save_choice == 0 ? 0xffffffffu : 0xaaffffffu, t, PM_ALIGN_R);
        if ((t = locale_table_row("STRING_COLLECTION", 2)))  pm_text_at("Font_Estile", a + 340.0f, 350.0f, g_save_choice == 1 ? 0xffffffffu : 0xaaffffffu, t, PM_ALIGN_L);
    }
    if (g_save_msg && (t = locale_table_row("STRING_COLLECTION", g_save_msg)))
        pm_text_at("font_small", a + 320.0f, 338.0f, 0xffffffffu, t, PM_ALIGN_C);
}

/* (833) The ITEM page's keys -- FUN_8c08821c's tab-2 part, read from the
 * opcodes (Ghidra has no function there):
 *   column  DAT_8c14da5c, 0 or 1 = the ring / the item record's +0x08
 *           category (FUN_8c083850 builds both rings from it); button 11
 *           (left) goes to 0, button 12 (right) to 1 -- only when the other
 *           ring is not empty (0x8c089510 / 0x8c0895c4), with menu sound 0.
 *   use     button 2 (0x8c089ac4), only when the column's ring is not -1:
 *           a weapon (FUN_8c08fb5a) is equipped (FUN_8c08feb4); otherwise
 *           an item whose record +0x14 is set runs its callback from the
 *           table 0x8c150d7c (loop 0x8c089c12) and, at count < 1,
 *           DAT_8c14d770 = 1 asks for the rings again; anything else sets
 *           DAT_8c14da50 = 1.
 *   step    button 14 (stick 10): cursor = FUN_8c083ab0(0), the first slot
 *           AFTER it of the column's category (up to 256); button 13
 *           (stick 9): FUN_8c083ab0(1), the last one BEFORE it.  No wrap
 *           either way -- inventory_ring_step's window[2]/[0] is the same.
 *           On a change: sound 1, the slide 0x8c14da68 = -60 (835).
 * Keys as on the DATA page: [ ] column, \ next in the ring, ; use. */
int pause_menu_item_column(void) { return g_item_col; }

/* (836) The page has TWO states, DAT_8c14da60 (FUN_8c0854c0 draws by it):
 *   0  browse -- button 2 (0x8c089954): sound 2; when the record's +0x10
 *      is set, the 3D preview is built (FUN_8c08a1ce(1)), DAT_8c14da60 = 1,
 *      DAT_8c14da64 = 0, _DAT_8c246050 = weapon ? 0 : 1.  Otherwise nothing.
 *   1  the choice -- two rows drawn by FUN_8c084f94(rows, 2, DAT_8c14da64,
 *      x 233, w, y 238, h 19): row 0 = STRING_COLLECTION 6 "Equip" for a
 *      weapon; 6/7 "Equip"/"Unequip" for the goggles (50, by the saved flag
 *      _DAT_8c2444a8) and the shades (90, by ctx+0x424); 19 "Use" for the
 *      rest.  Row 1 = 2 "Cancel".  Up/down (13/9, 14/10) move the row with
 *      wrap, sound 1 (0x8c089df4); button 2 on row 0 runs the use path
 *      above and returns to 0 (0x8c089cb6), on row 1 sound 3 and back to 0
 *      (0x8c089cc0); button 3 too (0x8c089d00).
 * (837) +0x10 is the AVAILABLE flag (FUN_8c08fad0 / FUN_8c08fa9c write it:
 * inventory_set_available); +0x14 has no writer, ROM data, set for exactly
 * the five ids of the use table: 13 Health, 24 Filofax, 50, 56, 90. */
static int pm_item_usable(int id)               /* record +0x14 */
{
    return id == 13 || id == 24 || id == 50 || id == 56 || id == 90;
}
static int g_item_row;            /* DAT_8c14da64 */
int pause_menu_item_state(void) { return g_item_state; }

static const char *pm_item_row_text(int row)
{
    int id = inventory_ring_current_id(g_item_col);
    int n = 2;                                           /* Cancel */
    if (row == 0) {
        if (inventory_item_is_weapon(id)) n = 6;
        else if (id == 50) n = hero_gear_goggles_set() ? 7 : 6;
        else if (id == 90) n = hero_gear_shades() ? 7 : 6;
        else n = 19;
    }
    return locale_table_row("STRING_COLLECTION", n);
}

/* (845) The 3D preview of the chosen item -- FUN_8c08a1ce builds it,
 * FUN_8c08529c moves and draws it every call of the ITEM drawer:
 *   model     OBJECT\HighPoly\<record name>.AOB (HIGHPOLY.AHF), spawned
 *             through FUN_8c09934a into _DAT_8c246074
 *   place     x = anchor + 50, y = -20, z = DAT_8c14dab8 (0x8c08534a..62)
 *   turn      matrix from yaw 0x8c246054 / pitch 0x8c246058 (FUN_8c09ab4a),
 *             start 0.2 / 0.3, yaw += 0.03 per call (0x8c08543a)
 *   fly in    DAT_8c14dabc = 1 on opening, distance DAT_8c14dab4 = 2000,
 *             -100 per call down to 200 (0x8c08536c..e2)
 *   fly out   DAT_8c14dabc = 0 on leaving the choice (A 0x8c089af0, B
 *             0x8c089d14): +500 per call; at 5000 the object is destroyed
 *             (0x8c0853e8..0x8c085422)
 * The camera (846), read from the opcodes of FUN_8c08a434 (0x8c08a5ca..
 * 0x8c08a632): slot 1 gets FUN_8c033104(1; 0, 0, -500) -- +0x148, the eye's
 * goal -- and FUN_8c032f34(1; 0, 0, -500), rotation (0, 0, 0) through
 * FUN_8c0336c4, then FUN_8c032a72(1) activates it (eye = goal, focal from
 * +0x124).  Nothing sets +0x124 here, so it is the constructor's 500.0
 * (0x8c0328ac, literal 0x8c032914): eye (0, 0, -500), looking down +z,
 * focal 500 on the 640-wide screen.  (A level CAMS record for slot 1 could
 * have changed it; none is assumed.) */
static float g_prev_dist, g_prev_yaw, g_prev_pitch;
static int pm_prev_light_on(void)
{
    static int model = -1, old = -1;
    if (model < 0) { const char *e = getenv("HH_LIGHTMODEL"); model = !(e && e[0] == '0'); }
    if (old < 0) { const char *e = getenv("HH_PM_PREV_LIGHT_LVL_OLD"); old = (e && e[0] == '1'); }
    if (old) return hh_lighting_active();
    return model && g_lighting_enabled && !kmyNightVision();
}
/* (1650) HH_PM_PREV_LIGHT_OLD=1 = unbeleuchtet (Flaechenfarbe) wie vorher */
static int pm_prev_light_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_PREV_LIGHT_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static int   g_prev_in;
#define PM_PREV_FOCAL 500.0f      /* (846) the camera constructor's +0x124 */

/* HIGHPOLY.AHF is not the level's archive, and game_ahf_swap_to() would
 * reload the level archive afterwards -- so the preview reads its models
 * straight out of that one archive, opened once (the AHF roots of paths.c),
 * one cached model per name. */
static AOBModel *pm_highpoly_model(const char *name)
{
    static ahf_archive_t *arc; static int tried;
    static struct { char name[48]; AOBModel *m; } cache[16];
    static int n;
    for (int i = 0; i < n; i++) if (strcasecmp(cache[i].name, name) == 0) return cache[i].m;
    if (!tried) {
        tried = 1;
        arc = game_ahf_open_file("HIGHPOLY.AHF");   /* (1665) auch aus install/ */
    }
    if (!arc || n >= 16) return NULL;
    char path[256];
    snprintf(path, sizeof path, "HEADHUNTER\\OBJECT\\HIGHPOLY\\%s.AOB", name);
    ahf_entry_t *e = ahf_find(arc, path);
    AOBModel *m = NULL;
    if (e && e->data) {
        m = (AOBModel *)calloc(1, sizeof *m);
        if (m && (!aob_load_mem(e->data, (int)e->stored_size, path, m) || m->vertex_count == 0)) {
            aob_morph_free(m); free(m); m = NULL;
        }
        if (m) aob_bind_textures(m);
    }
    snprintf(cache[n].name, sizeof cache[n].name, "%s", name);
    cache[n++].m = m;
    return m;
}

/* (849) Satz +0x18, der Vorschau-Rueckruf -- im ganzen Gegenstandssatz
 * nur beim Medaillon (22) belegt: `0x8c09b8b8(?, widget)`. FUN_8c08a1ce
 * ruft ihn auf jeder FRISCH angelegten Vorschau-Instanz. Er setzt die
 * Sichtbarkeitsbytes `widget+0x1a4[0..15]` auf 0xff und dann je Bit i von
 * DAT_8c15143c (`FUN_8c09b878(w, "BUMPnn", i, 1 << i)`) das Byte des
 * Objekts, dessen Name (`FUN_8c09b814`, strcmp ueber die Objekttabelle,
 * Name bei +0x90) `BUMP<i+1>` ist, auf 0. MEDALLION.AOB hat genau diese 17
 * Objekte: INV_ITEM_EMBLEM und BUMP01..16. Das Medaillon zeigt also die
 * im Stanzgitter gestanzten Stellen als fehlende Noppen. */
static void pm_medallion_preview(AOBModel *m)
{
    char nm[8];
    for (int i = 0; i < 16; i++) {
        snprintf(nm, sizeof(nm), "BUMP%02d", i + 1);
        aob_set_surface_visible_by_name(m, nm, !punch_grid_bit(i));
    }
}

static void pm_item_preview_open(int id)
{
    g_prev_model = pm_highpoly_model(inventory_item_name(id));
    g_prev_dist = 2000.0f; g_prev_in = 1; g_prev_yaw = 0.2f; g_prev_pitch = 0.3f;
    if (g_prev_model && id == 22) pm_medallion_preview(g_prev_model);
}

static void pm_item_preview_draw(float a)
{
    if (!g_prev_model) return;
    {   /* the moves are per DC frame (30 Hz) */
        static float acc = 0.0f;
        acc += kmyGetDeltaTime() * video_step_rate();   /* (1997) */
        int st = (int)acc; if (st > 4) st = 4;
        acc -= (float)(int)acc;
        for (int k = 0; k < st; k++) {
            if (g_prev_in) g_prev_dist = g_prev_dist > 200.0f ? g_prev_dist - 100.0f : 200.0f;
            else if (g_prev_dist < 5000.0f) g_prev_dist += 500.0f;
            else { g_prev_model = NULL; return; }
            g_prev_yaw += 0.03f;
        }
    }
    AOBModel *m = g_prev_model;
    int vw = 640, vh = 480;
    float cxp, cyp, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, 320.0f, 240.0f, PM_ALIGN_L, 0.0f, &cxp, &cyp, &sc);
    float cy = cosf(g_prev_yaw), sy = sinf(g_prev_yaw), cp = cosf(g_prev_pitch), sp = sinf(g_prev_pitch);
    float tx = a + 50.0f, ty = -20.0f, tz = g_prev_dist;

    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, 0.0, 10000.0);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    kmyDepthClassic(1);   /* (1632) eigenes glOrtho 0..10000: alte Tiefenkonvention */
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
    glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int si = 0; si < m->surface_count; si++) {
        if (!m->surf_visible[si]) continue;
        int bone = m->surf_bone[si];
        int bni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[bone] : -1;
        const float *W = (bni >= 0 && bni < m->node_count) ? m->nodes[bni].world_matrix : NULL;
        uint32_t vram = aob_surf_vram_now(m, si);
        if (vram) { glEnable(GL_TEXTURE_2D); kmyBindTextureVRAM(vram); } else glDisable(GL_TEXTURE_2D);
        uint32_t argb = m->surf_argb[si];
        glColor4ub((argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff, (argb >> 24) & 0xff);
        int c = m->surf_idx_start[si], end = c + m->surf_idx_count[si];
        for (int k = 0; k < m->surf_strip_count[si]; k++) {
            int len = m->surf_strip_lens[si][k];
            if (len < 3 || c + len > end) break;
            glBegin(GL_TRIANGLE_STRIP);
            for (int q = 0; q < len; q++, c++) {
                int vi = m->indices[c];
                int ui = (c < m->index_count) ? (int)m->uv_indices[c] : -1;
                if (vi < 0 || vi >= m->vertex_count) continue;
                float x = m->vertices[vi].x, y = m->vertices[vi].y, z = m->vertices[vi].z;
                if (W) {
                    /* (1648) v x M wie aob_xform_point und alle Spielzeichner;
                     * vorher die Transponierte. HH_PM_PREV_XFORM_OLD=1 = alt. */
                    static int xo = -1;
                    if (xo < 0) { const char *e = getenv("HH_PM_PREV_XFORM_OLD"); xo = (e && e[0] == '1'); }
                    float x2, y2, z2;
                    if (xo) {
                        x2 = W[0]*x + W[1]*y + W[2]*z + W[3];
                        y2 = W[4]*x + W[5]*y + W[6]*z + W[7];
                        z2 = W[8]*x + W[9]*y + W[10]*z + W[11];
                    } else aob_xform_point(W, x, y, z, &x2, &y2, &z2);
                    x = x2; y = y2; z = z2;
                }
                /* (1649) FUN_8c09ab4a(obj+8, Neigung 0x8c246058, Gier
                 * 0x8c246054) baut m0=cB m2=-sB, m4=sA*sB m5=cA m6=sA*cB,
                 * m8=cA*sB m9=-sA m10=cA*cB; als v x M: erst Neigung um x,
                 * dann Gier um y.  HH_PM_PREV_ROT_OLD=1 = alt (erst Gier). */
                static int ro = -1;
                if (ro < 0) { const char *e = getenv("HH_PM_PREV_ROT_OLD"); ro = (e && e[0] == '1'); }
                float x1, y1, z3;
                if (ro) {
                    x1 = cy * x + sy * z; float z1 = -sy * x + cy * z;
                    y1 = cp * y - sp * z1; z3 = sp * y + cp * z1;
                } else {
                    y1 = cp * y - sp * z; float z1 = sp * y + cp * z;
                    x1 = cy * x + sy * z1; z3 = -sy * x + cy * z1;
                }
                float X = x1 + tx, Y = y1 + ty, Z = z3 + tz + 500.0f;
                if (Z < 1.0f) Z = 1.0f;
                /* (1654) die Objektsonne braucht keine Levellichter:
                 * nur Hauptschalter (H), HH_LIGHTMODEL und Nachtsicht wie
                 * hh_lighting_active(), ohne g_asw_lights.count > 0 */
                if (!pm_prev_light_old() && pm_prev_light_on()) {
                    /* (1650) FUN_8c08529c richtet dem Objekt eine eigene
                     * Lichtlage ein: obj+0x1ac -> genullte Zelle (keine
                     * Weltlichter), Objektsatz obj+0xf8: Typ +0x1c = 3
                     * (Sonne), Richtung +4 = (0,0,1), Farbe +0x20 = (1,1,1),
                     * Skalar obj+0x1c8 = 1.  FUN_8c0c7216 nimmt diesen Satz
                     * als Licht 0 (0x8c0c72ee..f8); Sonne: Richtung zum
                     * Licht = -(0,0,1), also zur Kamera. */
                    uint32_t vcol = aob_corner_argb(m, c, vi);
                    if (!vcol) vcol = argb;
                    const float *nr = aob_corner_normal(m, c, vi);
                    float n0 = nr[0], n1 = nr[1], n2 = nr[2];
                    if (W) {
                        float a0 = W[0]*n0 + W[4]*n1 + W[8]*n2;
                        float a1 = W[1]*n0 + W[5]*n1 + W[9]*n2;
                        float a2 = W[2]*n0 + W[6]*n1 + W[10]*n2;
                        n0 = a0; n1 = a1; n2 = a2;
                    }
                    float ny = cp * n1 - sp * n2, nz1 = sp * n1 + cp * n2;
                    float nz = -sy * n0 + cy * nz1;
                    if (ro) { float nz0 = -sy * n0 + cy * n2; ny = cp * n1 - sp * nz0; nz = sp * n1 + cp * nz0; }
                    (void)ny;
                    HhShadeConst shc; hh_shade_const_for_corner(m, c, vi, &shc);
                    float best = shc.diffuse * -nz + shc.intensity * 1.0f;
                    if (best < shc.floor) best = shc.floor;
                    if (best > 1.0f) best = 1.0f;
                    int r = (int)(((vcol >> 16) & 0xff) * best + 0.5f);
                    int g = (int)(((vcol >> 8) & 0xff) * best + 0.5f);
                    int b = (int)((vcol & 0xff) * best + 0.5f);
                    glColor4ub(r, g, b, (uint8_t)((((vcol >> 24) & 0xff) * AOB_SURF_ALPHA(m, si)) / 255u));
                }
                if (ui >= 0 && ui < m->uv_count) glTexCoord2f(m->uvs[ui].u, m->uvs[ui].v);
                glVertex3f(cxp + PM_PREV_FOCAL * X / Z * sc, cyp - PM_PREV_FOCAL * Y / Z * sc, -Z);
            }
            glEnd();
        }
    }
    glPopAttrib();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    kmyDepthClassic(0);
}


/* (1640) Heldenvorschau in STAT: FUN_8c087354 (aus FUN_8c087998 bei
 * 0x8c087b86).  Das ROM zeichnet die echten Spielobjekte noch einmal an
 * einer Menülage:
 *   zu Fuss (G_8c2e1a34 != 0): den Helden G_8c2e1a38 mit seinem laufenden
 *     Clip, Wurzel bei (Anker - 170, -10, -40) (0x8c087448..0x8c087450),
 *     drehend: G_8c14da94 += 1 Grad je Bild (0x8c087660 * 0x8c147b44);
 *   auf dem Motorrad (G_8c2e156c != 0): Held und Motorrad G_8c2e1570
 *     gemeinsam, feste Gier -0,6 (0x8c08776c/0x8c087824), um 80 naeher
 *     (0x8c087764), ohne Drehung (Zweig 0x8c087688).
 * (1647) Seit (1647) mit der Menuekamera des ROM ((846): Auge (0, 0, -500),
 * Blick +z, Brennweite 500) und der ROM-Gier -0,6.  Vorher (Schalter
 * HH_PM_HERO_CAM_OLD=1): Massstab und Tiefe am Flycast-Bild eingepasst (Fahrer + Motorrad im linken Kasten DC x
 * 75..192, y 156..357).  Der Port friert die Animation in der Pause ein:
 * die Figur steht in der Pose des letzten Bildes.  Gehaeutet wie
 * obj_render_opaque_skinned (aob_resolve_vertex_matrix + BWGT), dann aus
 * der Welt in den Rahmen des Bezugsobjekts zurueckgerechnet.
 * HH_PM_HERO_OLD=1 = keine Vorschau. */
#define PM_HERO_CAM_D 1500.0f
#define PM_HERO_FOCAL 1713.0f   /* 1,11 Pixel je Einheit auf der Menülage */
#define PM_HERO_X (-170.0f)       /* 0x8c087448 */
static float g_hero_yaw;
static float g_pm_hero_tune[4];   /* HH_PM_HERO_TUNE=dx,dy,dz,dyaw (Einpassung) */

static void pm_hero_frame(const GameObject *o, float R[9], float t[3])
{
    float sa = sinf(o->rot[0]), ca = cosf(o->rot[0]);
    float sb = sinf(o->rot[1]), cb = cosf(o->rot[1]);
    float sc = sinf(o->rot[2]), cc = cosf(o->rot[2]);
    R[0] = cb*cc;            R[1] = cb*sc;            R[2] = -sb;
    R[3] = sa*sb*cc - ca*sc; R[4] = sa*sb*sc + ca*cc; R[5] = sa*cb;
    R[6] = ca*sb*cc + sa*sc; R[7] = ca*sb*sc - sa*cc; R[8] = ca*cb;
    t[0] = o->pos[0]; t[1] = o->pos[1]; t[2] = o->pos[2];
}

/* world -> Bezugsrahmen: v_r = sum_c (w - t)_c * R[r][c] (R orthonormal) */
static void pm_hero_local(const float R[9], const float t[3], const float w[3], float out[3])
{
    float d0 = w[0] - t[0], d1 = w[1] - t[1], d2 = w[2] - t[2];
    for (int r = 0; r < 3; r++) out[r] = d0 * R[r*3] + d1 * R[r*3+1] + d2 * R[r*3+2];
}

static int pm_hero_vertex(const AOBModel *m, int vi, const float *sm, const float R[9],
                          const float t[3], float out[3])
{
    float w[3];
    const float *bm = aob_resolve_vertex_matrix(m, vi, sm);
    aob_xform_point(bm, m->vertices[vi].x, m->vertices[vi].y, m->vertices[vi].z, &w[0], &w[1], &w[2]);
    { float bw[3]; if (aob_bwgt_world(m, vi, sm, bw)) { w[0] = bw[0]; w[1] = bw[1]; w[2] = bw[2]; } }
    pm_hero_local(R, t, w, out);
    return 1;
}

/* (1645) HH_PM_HERO_LIGHT_OLD=1: Flaechenfarbe, unbeleuchtet (bis (1644)) */
static float g_pm_light_yaw;   /* (1646) die ROM-Gier in WELTkoordinaten, fuer die Normalen */
/* (1647) die Menuekamera des ROM (846): Auge (0, 0, -500), Blick +z,
 * Brennweite 500 -- dieselbe, mit der die Widgets bei z = 0 im Massstab 1
 * erscheinen.  HH_PM_HERO_CAM_OLD=1 = die eingepasste Kamera (D 1500, f 1713). */
static int pm_cam_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_HERO_CAM_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static int pm_light_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_HERO_LIGHT_OLD"); v = (e && e[0] == '1'); }
    return v;
}

/* one model: pass 0 = Huellkasten sammeln, pass 1 = zeichnen */
static void pm_hero_model(const AOBModel *m, int pass, const float R[9], const float t[3],
                          float lo[3], float hi[3], float yaw, const float off[3], const float pos[3],
                          float cxp, float cyp, float sc)
{
    static const float ident[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
    float cy = cosf(yaw), sy = sinf(yaw);
    uint32_t surf_col = 0xffffffffu;
    for (int si = 0; si < m->surface_count; si++) {
        if (!m->surf_visible[si]) continue;
        int bone = m->surf_bone[si];
        int bni = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[bone] : -1;
        const float *sm = (bni >= 0 && bni < m->node_count) ? m->nodes[bni].world_matrix : ident;
        if (pass == 1) {
            uint32_t vram = aob_surf_vram_now(m, si);
            if (vram) { glEnable(GL_TEXTURE_2D); kmyBindTextureVRAM(vram); } else glDisable(GL_TEXTURE_2D);
            uint32_t argb = vram ? 0xffffffffu : (m->surf_argb[si] ? m->surf_argb[si] : 0xffffffffu);
            surf_col = argb;
            unsigned al = AOB_SURF_ALPHA(m, si);
            glColor4ub((argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff, al);
            if (m->surf_additive[si]) glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
        int c = m->surf_idx_start[si], end = c + m->surf_idx_count[si];
        if (end > m->index_count) end = m->index_count;
        for (int k = 0; k < m->surf_strip_count[si]; k++) {
            int len = m->surf_strip_lens[si][k];
            if (len < 3 || c + len > end) break;
            if (pass == 1) glBegin(GL_TRIANGLE_STRIP);
            for (int q = 0; q < len; q++, c++) {
                int vi = m->indices[c];
                if (vi < 0 || vi >= m->vertex_count) continue;
                float p[3];
                pm_hero_vertex(m, vi, sm, R, t, p);
                if (pass == 0) {
                    for (int a = 0; a < 3; a++) { if (p[a] < lo[a]) lo[a] = p[a]; if (p[a] > hi[a]) hi[a] = p[a]; }
                    continue;
                }
                int ui = m->has_explicit_uvs ? (int)m->uv_indices[c] : -1;
                if (ui >= 0 && ui < m->uv_count) glTexCoord2f(m->uvs[ui].u, m->uvs[ui].v);
                /* Gier um y, dann in die Menülage; Tiefe: die Kamera schaut
                 * von +z, der Held blickt lokal -z (bike_rider_seat_offset) */
                float x = p[0] - off[0], y = p[1] - off[1], z = p[2] - off[2];
                float x1 = cy * x + sy * z, z1 = -sy * x + cy * z;
                float X = x1 + pos[0], Y = y + pos[1], Zm = z1 + pos[2];
                if (!pm_light_old()) {
                    /* (1645) wie FUN_8c0c3c04: Eckfarbe (SIND-ARGB) und das
                     * Levellicht an der Menuelage -- obj+8 steht dort in
                     * WELTkoordinaten, gedreht um die Vorschau-Gier */
                    uint32_t vcol = aob_corner_argb(m, c, vi);
                    if (!vcol) vcol = surf_col;
                    if (hh_lighting_active()) {
                        const float *bm = aob_resolve_vertex_matrix(m, vi, sm);
                        const float *nr = aob_corner_normal(m, c, vi);
                        float wn[3] = {
                            bm[0]*nr[0] + bm[4]*nr[1] + bm[8]*nr[2],
                            bm[1]*nr[0] + bm[5]*nr[1] + bm[9]*nr[2],
                            bm[2]*nr[0] + bm[6]*nr[1] + bm[10]*nr[2],
                        };
                        float ln[3];
                        for (int r = 0; r < 3; r++) ln[r] = wn[0] * R[r*3] + wn[1] * R[r*3+1] + wn[2] * R[r*3+2];
                        /* (1646) Normalen mit der ROM-Drehung rotY(G_8c14da94) bzw.
                         * rotY(-0,6) -- die Bildgier ist am Flycast-Bild eingepasst
                         * und enthaelt die Blickrichtung der Menuekamera.
                         * HH_PM_LIGHT_YAW_OLD=1 = Bildgier. */
                        static int lyo = -1;
                        if (lyo < 0) { const char *e = getenv("HH_PM_LIGHT_YAW_OLD"); lyo = (e && e[0] == '1'); }
                        float ly = lyo ? yaw : g_pm_light_yaw, lc = cosf(ly), ls = sinf(ly);
                        float mn[3] = { lc * ln[0] + ls * ln[2], ln[1], -ls * ln[0] + lc * ln[2] };
                        float wp[3] = { X, Y, Zm };
                        HhShadeConst shc; hh_shade_const_for_corner(m, c, vi, &shc);
                        vcol = hh_light_vertex(vcol, wp, mn, &shc);
                    }
                    glColor4ub((vcol >> 16) & 0xff, (vcol >> 8) & 0xff, vcol & 0xff,
                               (uint8_t)((((vcol >> 24) & 0xff) * AOB_SURF_ALPHA(m, si)) / 255u));
                }
                float Z = pm_cam_old() ? PM_HERO_CAM_D - Zm : Zm + 500.0f;
                float F = pm_cam_old() ? PM_HERO_FOCAL : PM_PREV_FOCAL;
                if (Z < 1.0f) Z = 1.0f;
                glVertex3f(cxp + F * X / Z * sc, cyp - F * Y / Z * sc, -Z);
            }
            if (pass == 1) glEnd();
        }
    }
}

static float s_sv_local[AOB_MAX_BONES][12], s_sv_world[AOB_MAX_BONES][12];
static float s_sv_bones[AOB_MAX_BONE_SLOTS][12];
static void pm_hero_restore(AOBModel *m)
{
    for (int i = 0; i < m->node_count && i < AOB_MAX_BONES; i++) {
        memcpy(m->nodes[i].local_matrix, s_sv_local[i], sizeof s_sv_local[i]);
        memcpy(m->nodes[i].world_matrix, s_sv_world[i], sizeof s_sv_world[i]);
    }
    memcpy(m->bone_table, s_sv_bones, sizeof s_sv_bones);
}

static void pm_hero_preview_draw(float a)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_PM_HERO_OLD"); old = (e && e[0] == '1'); }
    if (old) return;
    {   static int tuned;
        if (!tuned) { const char *e = getenv("HH_PM_HERO_TUNE"); tuned = 1;
            if (e) sscanf(e, "%f,%f,%f,%f", &g_pm_hero_tune[0], &g_pm_hero_tune[1], &g_pm_hero_tune[2], &g_pm_hero_tune[3]); } }
    ObjectManager *mgr = objman_get_global();
    int ps = asb_get_player_slot();
    GameObject *hero = (mgr && ps >= 0 && ps < mgr->count) ? mgr->slots[ps] : NULL;
    if (!hero || !hero->aob_model || hero->aob_model->node_count == 0) return;
    GameObject *bk = NULL;
    if (g_saved_mode == 6 || pm_force()) {   /* vor dem Oeffnen gefahren (Modus 6); erzwungen: kein Modus gemerkt */
        bk = (GameObject *)bike_vehicle_of_rider(hero);
        if (bk && (!bk->aob_model || bk->aob_model->node_count == 0)) bk = NULL;
    }
    {   /* G_8c14da94 += 1 Grad je DC-Bild (30 Hz) */
        static float acc = 0.0f;
        acc += kmyGetDeltaTime() * 30.0f;
        int st = (int)acc; if (st > 4) st = 4;
        acc -= (float)(int)acc;
        g_hero_yaw += 0.017453292f * (float)st;
        if (g_hero_yaw > 6.2831853f) g_hero_yaw -= 6.2831853f;
    }
    static int anim_old = -1;
    if (anim_old < 0) { const char *e = getenv("HH_PM_HERO_ANIM_OLD"); anim_old = (e && e[0] == '1'); }
    int posed = 0;
    const GameObject *ref = bk ? bk : hero;
    float R[9], t[3], off[3] = { 0, 0, 0 }, pos[3], yaw;
    pm_hero_frame(ref, R, t);
    if (bk) {   /* Zweig 0x8c087688: Motorradursprung 80 unter der Heldenlage, feste Gier */
        /* ROM -0,6 (0x8c08776c) in seinem Kameraraum.  Hier blickt das
         * Modell der Kamera entgegen, und der Drehsinn ist gespiegelt.
         * pi + 0,4 trifft das Flycast-Bild (Vorderrad vorn rechts, Auspuff
         * hinten links, Breite 245 gegen 235 Pixel); pi + 0,6 war zu seitlich. */
        yaw = g_pm_hero_tune[3] + (pm_cam_old() ? 3.14159265f + 0.4f : -0.6f);   /* (1647) ROM -0,6 */
        g_pm_light_yaw = -0.6f;   /* (1646) 0x8c087824 */
        pos[0] = a + PM_HERO_X; pos[1] = -10.0f - 80.0f; pos[2] = -40.0f;
    } else {    /* die Wurzel (Knotenplatz 0) liegt auf der Menülage */
        /* (1644) 0x8c0873d6..0x8c0873e8: FUN_8c101f9c, G_8c2e1bc4 = 1, FUN_8c1022c8 --
         * vor dem Posieren neu ausgeruestet, die Muendungsflamme ist aus.
         * HH_PM_HERO_EQUIP_OLD=1 = Flaechen wie im Spielbild. */
        static int equip_old = -1;
        if (equip_old < 0) { const char *e = getenv("HH_PM_HERO_EQUIP_OLD"); equip_old = (e && e[0] == '1'); }
        if (!equip_old) hero_weapon_reequip_now(hero);
        const AOBModel *hm = hero->aob_model;
        /* (1641) der Clip laeuft weiter (FUN_8c07f258 mit eigener Uhr
         * G_8c2e1c3c): Pose im Modellraum, Weltpose danach zurueck */
        if (!anim_old && hero->anim && (hm->node_count <= AOB_MAX_BONES)) {
            static float clk, phase;
            clk += kmyGetDeltaTime();
            /* (1655) Die ROM-Uhr G_8c2e1c3c ist eine PHASE in [0, 1): je
             * Aufruf + aus+0x41c = 50/((Hz/2)*120) -- FUN_8c07ec14 legt fr4
             * (sp+0x298c, 0x8c07ec30) bei 0x8c07edf0..fa in +0x41c beider
             * Ebenen (sp+0x2130/+0x2554 + 0x41c), der Mischer reicht ihn
             * durch.  Hz/2 Aufrufe je Sekunde: 50/120 Durchlaeufe je s,
             * also 2,4 s je Durchlauf, gleich welche Cliplaenge.
             * HH_PM_HERO_CLOCK_OLD=1 = Echtzeit mit Clip-fps (1641). */
            static int cold = -1;
            if (cold < 0) { const char *e = getenv("HH_PM_HERO_CLOCK_OLD"); cold = (e && e[0] == '1'); }
            phase += kmyGetDeltaTime() * (50.0f / 120.0f);
            while (phase >= 1.0f) phase -= 1.0f;
            float tpose = clk;
            if (!cold && hero->anim_clip >= 0 && hero->anim_clip < hero->anim->clip_count) {
                const AoaClip *cl = &hero->anim->clips[hero->anim_clip];
                if (cl->fps > 0 && cl->frame_count > 1)
                    tpose = phase * (float)(cl->frame_count - 1) / (float)cl->fps;
            }
            for (int i = 0; i < hm->node_count; i++) {
                memcpy(s_sv_local[i], hm->nodes[i].local_matrix, sizeof s_sv_local[i]);
                memcpy(s_sv_world[i], hm->nodes[i].world_matrix, sizeof s_sv_world[i]);
            }
            memcpy(s_sv_bones, hm->bone_table, sizeof s_sv_bones);
            {   /* (1656) FUN_8c087354 0x8c0873ea..0x8c087408 und 0x8c0874ca..ce:
                 * Clip = **(typ+0x18 -> [obj+0x1e7] -> +8), also IMMER Fach 0
                 * des Clipsatzes (STAND), nicht der laufende Clip.
                 * HH_PM_HERO_CLIP0_OLD=1 = laufender Clip (1641).
                 * HH_PM_HERO_TEST_CLIP=<n>: Messsonde, laufender Clip = n. */
                static int c0old = -1, tclip = -2;
                if (c0old < 0) { const char *e = getenv("HH_PM_HERO_CLIP0_OLD"); c0old = (e && e[0] == '1'); }
                if (tclip == -2) { const char *e = getenv("HH_PM_HERO_TEST_CLIP"); tclip = e ? atoi(e) : -1; }
                if (tclip >= 0 && tclip < hero->anim->clip_count) hero->anim_clip = tclip;
                int sv_clip = hero->anim_clip;
                if (!c0old && hero->anim->clip_count > 0) {
                    hero->anim_clip = 0;
                    const AoaClip *cl = &hero->anim->clips[0];
                    if (!cold && cl->fps > 0 && cl->frame_count > 1)
                        tpose = phase * (float)(cl->frame_count - 1) / (float)cl->fps;
                }
                posed = obj_pose_model_space(hero, tpose);
                hero->anim_clip = sv_clip;
            }
            if (posed) {
                static const float I9[9] = { 1,0,0, 0,1,0, 0,0,1 };
                memcpy(R, I9, sizeof R); t[0] = t[1] = t[2] = 0.0f;
            } else pm_hero_restore(hero->aob_model);
        }
        int rn = hm->slot_to_node[0];
        if (rn < 0 || rn >= hm->node_count) rn = 0;
        const float *w = hm->nodes[rn].world_matrix;
        float wr[3] = { w[3], w[7], w[11] };
        pm_hero_local(R, t, wr, off);
        yaw = g_hero_yaw;
        g_pm_light_yaw = g_hero_yaw;   /* (1646) G_8c14da94 */
        pos[0] = a + PM_HERO_X; pos[1] = -10.0f; pos[2] = -40.0f;
    }
    for (int i = 0; i < 3; i++) pos[i] += g_pm_hero_tune[i];

    int vw = 640, vh = 480;
    float cxp, cyp, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, 320.0f, 240.0f, PM_ALIGN_L, 0.0f, &cxp, &cyp, &sc);
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, 0.0, 10000.0);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    kmyDepthClassic(1);
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(GL_TRUE);
    glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.0f);
    glEnable(GL_BLEND);
    float lo[3], hi[3];
    /* (1645) Lichtauswahl wie fuer ein Objekt an der Menuelage (obj+8 = pos) */
    float lb[4] = { pos[0], pos[1], pos[2], 400.0f };
    {   /* (1651) Die Zelle obj+0x1ac setzt nur die Weltaktualisierung
         * (FUN_8c04d830 -> FUN_8c0f1cc8 -> FUN_8c1157e4) an der ECHTEN Lage;
         * FUN_8c087354 versetzt nur obj+8.  Kandidaten also um die echte
         * Heldenlage (Ersatz fuer die Zelle), ausgewertet an der Menuelage.
         * HH_PM_LIGHT_CELL_OLD=1 = Kugel um die Menuelage. */
        static int co = -1;
        if (co < 0) { const char *e = getenv("HH_PM_LIGHT_CELL_OLD"); co = (e && e[0] == '1'); }
        if (!co) { lb[0] = hero->pos[0]; lb[1] = hero->pos[1]; lb[2] = hero->pos[2]; }
    }
    if (!pm_light_old()) { hh_light_begin_object(lb); hh_light_set_origin(pos);
        {   /* (1994) the cell of the real place, at the hip */
            float at[3] = { hero->pos[0], hero->pos[1] + hero_hip_height(), hero->pos[2] };
            hh_light_set_cell(at);
        }
        hh_light_begin_model(hero->aob_model);
        /* (1996) opening the menu binds the hero -- not the bike -- to the
         * menu's own light 0x8c2444b4 (0x8c0849fc..0x8c084a56, 0x8c08a7c4),
         * the same warm white in every level.  HH_PM_MENU_SUN_OLD=1 = the
         * level's sun. */
        static int lvl = -1;
        if (lvl < 0) { const char *e = getenv("HH_PM_MENU_SUN_OLD"); lvl = e && e[0] == '1'; }
        static const float dir[3] = { -0.439f, -0.862f, 0.253f }, col[3] = { 1.0f, 0.988f, 0.922f };
        if (!lvl) hh_light_bind_own_sun(dir, col);
    }
    pm_hero_model(hero->aob_model, 1, R, t, lo, hi, yaw, off, pos, cxp, cyp, sc);
    if (bk) {
        if (!pm_light_old()) hh_light_begin_model(bk->aob_model);
        pm_hero_model(bk->aob_model, 1, R, t, lo, hi, yaw, off, pos, cxp, cyp, sc);
    }
    if (!pm_light_old()) hh_light_end_object();
    glPopAttrib();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    kmyDepthClassic(0);
    if (getenv("HH_PM_HERO_DUMP")) {
        static long said;
        if (said++ % 60 == 0) {
            lo[0] = lo[1] = lo[2] = 1e9f; hi[0] = hi[1] = hi[2] = -1e9f;
            pm_hero_model(hero->aob_model, 0, R, t, lo, hi, yaw, off, pos, cxp, cyp, sc);
            int cf = 0, cfps = 0;
            if (hero->anim && hero->anim_clip >= 0 && hero->anim_clip < hero->anim->clip_count) {
                cf = hero->anim->clips[hero->anim_clip].frame_count; cfps = (int)hero->anim->clips[hero->anim_clip].fps;
                fprintf(stderr, "[pmhero] Clips %d: [0] '%s' laufend '%s'\n", hero->anim->clip_count,
                        hero->anim->clips[0].name, hero->anim->clips[hero->anim_clip].name); }
            fprintf(stderr, "[pmhero] Held lokal x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f off (%.0f %.0f %.0f) bike %d Pose %d Clip %d (%d Bilder, %d fps)\n",
                    lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], off[0], off[1], off[2], bk != NULL, posed, hero->anim_clip, cf, cfps);
            if (bk) {
                lo[0] = lo[1] = lo[2] = 1e9f; hi[0] = hi[1] = hi[2] = -1e9f;
                pm_hero_model(bk->aob_model, 0, R, t, lo, hi, yaw, off, pos, cxp, cyp, sc);
                fprintf(stderr, "[pmhero] Motorrad lokal x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f\n",
                        lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
            }
        }
    }
    if (posed) pm_hero_restore(hero->aob_model);
}
/* (844) FUN_8c084cc0(x, w, y, h, alpha, rgb): a filled DC-space rectangle */
static void pm_rect(float x, float w, float y, float h, unsigned alpha, unsigned rgb)
{
    int vw = 640, vh = 480;
    float px, py, sc;
    if (w <= 0.0f || h <= 0.0f) return;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, x, y, PM_ALIGN_L, 0.0f, &px, &py, &sc);
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_TEXTURE_2D); glDisable(GL_LIGHTING);
    glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4ub((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, alpha & 0xff);
    float x1 = px + w * sc, y1 = py + h * sc;
    glBegin(GL_QUADS);
    glVertex2f(px, py); glVertex2f(x1, py); glVertex2f(x1, y1); glVertex2f(px, y1);
    glEnd();
    glPopAttrib();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
}

/* (844) FUN_8c084f94(rows, n, sel, x, w, y, h) -- read from the C:
 *   reveal = ((h + 1) * DAT_8c14dab0) / 2, the counter +1 per call (the ITEM
 *            drawer zeroes it while DAT_8c14da60 != 1): rows unfold top down;
 *   a row still unfolding gets a fill of the revealed height only, alpha
 *            200 * reveal / h (the __divls), its frame, no text, and stops
 *            the loop; a whole row: fill (alpha 200), frame of four 1-unit
 *            lines (alpha 0xfe) -- the top one left out under a chosen row,
 *            so its white bottom line survives -- and the text in
 *            font_small, centred, fading in while reveal < 2h;
 *   colours: chosen row fill 0x3965a9, lines/text 0xffffff; the others
 *            0x20426b and 0x73c5bb; rows stack at y += h + 1.
 * Width: the wider Font_menu measure of the two strings (FUN_8c0e9ab4). */
static int g_item_reveal;          /* DAT_8c14dab0 */
static void pm_item_draw(float a)
{
    if (g_item_state != 1) { g_item_reveal = 0; return; }
    const char *t[2] = { pm_item_row_text(0), pm_item_row_text(1) };
    const int n = 2, h = 0x13;
    float x = a + 233.0f, y = 238.0f, w = 0.0f;
    for (int r = 0; r < n; r++) {
        float m = t[r] ? ui_text_measure("Font_menu", t[r]) : 0.0f;
        if (m > w) w = m;
    }
    int reveal = ((h + 1) * g_item_reveal) / 2;
    for (int r = 0; r < n; r++, reveal -= h, y += h + 1) {
        int chosen = (r == g_item_row);
        unsigned fill = chosen ? 0x3965a9u : 0x20426bu;
        unsigned line = chosen ? 0xffffffu : 0x73c5bbu;
        if (reveal < h) {
            if (reveal > 0) {
                pm_rect(x, w, y, (float)reveal, 200u * (unsigned)reveal / (unsigned)h, fill);
                pm_rect(x - 1, w + 2, y - 1, 1, 0xfe, line);
                pm_rect(x - 1, 1, y - 1, reveal + 2, 0xfe, line);
                pm_rect(x + w, 1, y - 1, reveal + 2, 0xfe, line);
                pm_rect(x - 1, w + 2, y + reveal, 1, 0xfe, line);
            }
            break;
        }
        pm_rect(x, w, y, h, 200, fill);
        if (r - 1 != g_item_row) pm_rect(x - 1, w + 2, y - 1, 1, 0xfe, line);
        pm_rect(x - 1, 1, y - 1, h + 2, 0xfe, line);
        pm_rect(x + w, 1, y - 1, h + 2, 0xfe, line);
        pm_rect(x - 1, w + 2, y + h, 1, 0xfe, line);
        if (t[r]) {
            /* the __divls operands are not read: a linear ramp over the
             * second row height is the port's reading */
            unsigned al = reveal < 2 * h ? 255u * (unsigned)(reveal - h) / (unsigned)h : 255u;
            float th = ui_text_line_height("font_small");
            pm_text_at("font_small", x + w * 0.5f, y + h * 0.5f - th * 0.5f,
                       (al << 24) | line, t[r], PM_ALIGN_C);
        }
    }
    {   /* +1 per DC frame (30 Hz), not per drawn frame */
        static float acc = 0.0f;
        acc += kmyGetDeltaTime() * video_step_rate();   /* (1997) */
        int st = (int)acc; if (st > 4) st = 4;
        acc -= (float)(int)acc;
        g_item_reveal += st;
    }
}

static void pm_item_use(int id, int tr);

/* (1688) Die vier Menueklaenge, FUN_8c0d6a64(*0x8c24011c, n, 4, 0.0, 1.0):
 * 0 Menu\InputHorizontal, 1 InputVertical, 2 InputOK, 3 InputCancel.
 * Belegt im Eingabeteil 0x8c0881d0..0x8c08a0f6 (28 Aufrufe):
 *   Reiterwechsel 0x8c0883be/0x8c08854c          -> Gruppe 37 (1770), keiner der vier
 *   DATA-Unterseite 0x8c088adc/bbe, 0x8c0892d2/936c -> 0
 *   Speichercursor da48 0x8c088df8/eae           -> 1
 *   Optionen d7b0 0x8c089036/0f2 -> 1, A 0x8c08912e -> 2
 *   ITEM Spalte da5c 0x8c089558/60c -> 0, Schritt 0x8c08974a/8b2 -> 1,
 *     A 0x8c089988 -> 2, Auswahlzeile 0x8c089dc6/ea2 -> 1,
 *     Zeile 0 ausfuehren 0x8c089b62 -> 2, Cancel 0x8c089cce -> 3,
 *     B 0x8c089d28 -> 3.
 * HH_PM_CLICK_OLD=1 = stumm wie vorher. */
static void pm_click(int n)
{
    static int old = -1;
    static const char *k[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical",
                                "Menu\\InputOK", "Menu\\InputCancel" };
    if (old < 0) { const char *e = getenv("HH_PM_CLICK_OLD"); old = (e && e[0] == '1'); }
    if (old || n < 0 || n > 3) return;
    pos_audio_emitter_start(k[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
    if (getenv("HH_PM_CLICK_TRACE"))
        fprintf(stderr, "[pause-klang] Bild %u: %d %s\n", (unsigned)kmyGetFrameCount(), n, k[n]);
}

static void pm_item_cancel_choice(void)          /* (1345) 0x8c089d14 */
{
    g_item_state = 0; g_prev_in = 0;
    pm_click(3);                                 /* 0x8c089d28 */
    fprintf(stderr, "[pause] ITEM: Auswahl abgebrochen (B)\n");
}

static void pm_item_keys(int left, int right, int next, int use)
{
    if (g_item_state == 1) {                     /* the choice */
        static int tr1 = -1;
        if (tr1 < 0) tr1 = getenv("HH_PM_ITEM_TRACE") ? 1 : 0;
        if (left) {                              /* [ = button 3: cancel */
            g_item_state = 0; g_prev_in = 0;     /* (845) 0x8c089d14 */
            pm_click(3);
            if (tr1) fprintf(stderr, "[pause-item] choice cancelled\n");
        } else if (next) {
            g_item_row = !g_item_row;
            if (tr1) fprintf(stderr, "[pause-item] choice row %d (%s)\n", g_item_row, pm_item_row_text(g_item_row));
        } else if (use) {
            int id = inventory_ring_current_id(g_item_col);
            pm_click(g_item_row == 0 ? 2 : 3);   /* 0x8c089b62 / 0x8c089cce */
            if (g_item_row == 0 && id > 0) pm_item_use(id, tr1);
            else if (tr1) fprintf(stderr, "[pause-item] choice: Cancel\n");
            g_item_state = 0; g_prev_in = 0;     /* (845) 0x8c089af0 */
        }
        return;
    }
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_PM_ITEM_TRACE") ? 1 : 0;
    if (inventory_ring_cursor(g_item_col) < 0 && inventory_ring_cursor(!g_item_col) >= 0)
        g_item_col = !g_item_col;
    if (left && g_item_col == 1 && inventory_ring_cursor(0) >= 0) g_item_col = 0;
    if (right && g_item_col == 0 && inventory_ring_cursor(1) >= 0) g_item_col = 1;
    if (next && inventory_ring_cursor(g_item_col) >= 0) inventory_ring_step(g_item_col, +1);
    int id = inventory_ring_current_id(g_item_col);
    if ((left || right || next) && tr)
        fprintf(stderr, "[pause-item] column %d -> %d (%s)\n", g_item_col, id, inventory_item_name(id));
    if (!use || id <= 0) return;
    pm_click(2);                                 /* 0x8c089988, vor der Verfuegbarkeit */
    if (!inventory_is_available(id)) {          /* (837) record +0x10 = FUN_8c08fad0's flag */
        if (tr) fprintf(stderr, "[pause-item] %d (%s): not available\n", id, inventory_item_name(id));
        return;
    }
    g_item_state = 1; g_item_row = 0;
    pm_item_preview_open(id);                     /* (845) FUN_8c08a1ce(1) */
    if (tr) fprintf(stderr, "[pause-item] choice opened for %d (%s): '%s' / '%s'\n", id,
                    inventory_item_name(id), pm_item_row_text(0), pm_item_row_text(1));
}

static void pm_item_use(int id, int tr)
{
    if (inventory_item_is_weapon(id)) {
        int ok = hero_weapon_select_item(id);
        if (tr) fprintf(stderr, "[pause-item] equip %d (%s): %s\n", id, inventory_item_name(id), ok ? "done" : "refused");
        return;
    }
    if (!pm_item_usable(id)) {                    /* record +0x14 clear */
        g_item_use_on = id;                       /* (847) DAT_8c14da50 = 1 */
        if (tr) fprintf(stderr, "[pause-item] use %d (%s): DAT_8c14da50 = 1 -- on an object\n", id, inventory_item_name(id));
        return;
    }
    /* (2087) FUN_8c090262 (the goggles) raises DAT_8c151490 around its event 17 too */
    if (id == 50 && !item_cant_old()) g_use_wait = id;
    int had = quick_select_use_item(id);
    if (g_use_wait) { g_use_wait = 0; g_cant_t = 35.0f; fprintf(stderr, "[pause] Gegenstand %d hier nicht benutzbar (Zeile 113)\n", id); }
    if (tr) fprintf(stderr, "[pause-item] use %d (%s): %s, %d left\n", id, inventory_item_name(id),
                    had ? "callback" : "callback not in the port", inventory_count(id));
    if (inventory_count(id) < 1) inventory_rings_rebuild();          /* DAT_8c14d770 */
}

/* (1342) 0x8c088c1c..0x8c088d18, the objective page: X (pad 4, through
 * FUN_8c08d890 -- held) pages back (DAT_8c14da30 - 1, UP lights,
 * 0x8c14d77c = 10), A (pad 2) pages on (+1, DOWN lights, 0x8c14d778 = 10);
 * each with FUN_8c0d6a64(*0x8c24011c, 1, ..) -- Menu\InputVertical -- and
 * the repeat above (ids 13 / 14).  Keyboard: PageUp / PageDown.  Probe
 * HH_PM_OBJ_KEYS="<frame>:u,<frame>:d" holds the key on that frame. */
static void pm_objpage_keys(void)
{
    pm_repeat_frame();
    {   /* probe HH_PM_OBJ_ALL=1: every objective active, to see paging */
        static int done = 0;
        if (!done && getenv("HH_PM_OBJ_ALL")) {
            done = 1;
            for (int k = 0; k < 31; k++) objectives_set_active(k, 1);
            fprintf(stderr, "[pause] Zielliste-Sonde: alle Ziele aktiv, %d Zeilen\n", objectives_total_lines());
        }
    }
    if (pm_objpage_old() || g_tab != PM_TAB_DATA || g_data_sub != PM_DATA_OBJECTIVE || g_anchor != 0.0f) {
        static int said = 0;
        if (!said && getenv("HH_PM_OBJ_KEYS")) { said = 1;
            fprintf(stderr, "[pause] Zielliste-Sonde wartet: Reiter %d Unterseite %d Anker %.0f\n", (int)g_tab, g_data_sub, g_anchor); }
        return;
    }
    int up = g_input.keys[SDL_SCANCODE_PAGEUP]   || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_X));
    int dn = g_input.keys[SDL_SCANCODE_PAGEDOWN] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_A));
    {
        const char *c = getenv("HH_PM_OBJ_KEYS");
        while (c && *c) {
            long f = strtol(c, (char **)&c, 10);
            if (*c != ':') break;
            if (f == (long)kmyGetFrameCount()) { if (c[1] == 'u') up = 1; if (c[1] == 'd') dn = 1;
                fprintf(stderr, "[pause] Zielliste-Sonde '%c' bei Bild %ld (Seite %d)\n", c[1], f, g_obj_page); }
            c += 2; if (*c == ',') c++;
        }
    }
    if (up) {
        if (!pm_repeat(13)) return;
        g_obj_page--; g_map_out_t = 10;
        pm_click(1);
        fprintf(stderr, "[pause] Zielliste: Seite %d (UP)\n", g_obj_page);
    } else if (dn) {
        if (!pm_repeat(14)) return;
        g_obj_page++; g_map_in_t = 10;
        pm_click(1);
        fprintf(stderr, "[pause] Zielliste: Seite %d (DOWN)\n", g_obj_page);
    }
}

/* (1811) HH_PM_DB_OLD=1 = the Database page as a picture only, as before */
static int pm_db_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PM_DB_OLD"); v = e && e[0] == '1'; }
    return v;
}

static void pm_data_keys(void)
{
    static const int k[4] = {
        SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET,
        SDL_SCANCODE_BACKSLASH,   SDL_SCANCODE_SEMICOLON
    };
    unsigned char now[4];
    int i;
    for (i = 0; i < 4; i++) now[i] = g_input.keys[k[i]] ? 1 : 0;
    {   /* HH_PM_KEYS="<display frame>:<key>,..." -- [ ] \ ; from the outside */
        static const char *script = NULL; static int parsed = 0;
        if (!parsed) { parsed = 1; script = getenv("HH_PM_KEYS"); }
        const char *c = script;
        while (c && *c) {
            long f = strtol(c, (char **)&c, 10);
            if (*c != ':') break;
            if (f == (long)kmyGetFrameCount()) {
                const char *pos = strchr("[]\\;", c[1]);
                if (pos) now[pos - "[]\\;"] = 1;
                fprintf(stderr, "[pause] test key '%c' at frame %ld (sub %d, save cursor %d)\n", c[1], f, g_data_sub, g_save_cur);
            }
            c += 2; if (*c == ',') c++;
        }
    }
    int cl = 0, cr = 0;
    pm_cross_lr(&cl, &cr);
    if (g_tab == PM_TAB_DATA && g_anchor == 0.0f && (cl || cr)) {
        /* (1683) 0x8c088a4a..0x8c088bf0: in der Speichern-Abfrage (da9c)
         * waehlen links/rechts Save (0) / Cancel (1), sonst blaettert das
         * Kreuz die Unterseite DAT_8c14da20 mit Umlauf (3 -> 0, 0 -> 3)
         * und setzt den Cursor DAT_8c14da48 auf 0. */
        if (g_data_sub == PM_DATA_SAVE && g_save_prompt) {
            g_save_choice = cr ? 1 : 0;
        } else if (!g_disc_end) {
            int n = cr ? (g_data_sub + 1) % PM_DATA_COUNT : (g_data_sub + PM_DATA_COUNT - 1) % PM_DATA_COUNT;
            pause_menu_set_data_submode(n);
            g_pm_flash[cr ? PM_FL_SUBR : PM_FL_SUBL] = 10;
            g_save_cur = 0;
        }
        if (getenv("HH_PM_NAV_TRACE"))
            fprintf(stderr, "[pause-nav] Bild %u: Unterseite %d, Wahl %d\n", (unsigned)kmyGetFrameCount(), g_data_sub, g_save_choice);
    }
    /* (1684) Kreuz hoch/runter (Tasten 13/14 = 0x8c/0x8d) bzw. Stick ueber
     * 0,95 (Achsen 9/10), mit Haltewiederholung, und A (Taste 2 = 0x65):
     *   Speichern 0x8c088d5c..0x8c088f58: hoch = Cursor da48 - 1 (ab 0),
     *     runter = + 1 bis zur leeren Zeile (FUN_8c09c47c), nur ohne
     *     Abfrage; A: in der Abfrage (da9c) Speichern/Abbrechen nach daa8,
     *     sonst belegte Datei -> "Ueberschreiben?", leere Zeile -> sofort.
     *   Optionen 0x8c088fba..0x8c089212: hoch/runter mit Umlauf ueber
     *     d7b0, A schaltet die Zeile um.
     * HH_PM_PAD_LISTS=0 = alt (nur \ und ;). */
    static int padl = -1;
    if (padl < 0) { const char *e = getenv("HH_PM_PAD_LISTS"); padl = !(e && e[0] == '0'); }
    {
        static PmRepeat ru, rd; static int a_prev = 1;
        int u = g_input.keys[SDL_SCANCODE_UP]   || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_UP))
             || g_input.gp_left_y < -0.95f;
        int d = g_input.keys[SDL_SCANCODE_DOWN] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_DPAD_DOWN))
             || g_input.gp_left_y >  0.95f;
        int a = g_input.keys[SDL_SCANCODE_RETURN] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_A));
        int fu = pm_hold_repeat(&ru, u), fd = pm_hold_repeat(&rd, d), fa = a && !a_prev;
        a_prev = a;
        if (padl && g_tab == PM_TAB_DATA && g_anchor == 0.0f && (fu || fd || fa)) {
            if (g_data_sub == PM_DATA_SAVE) {
                if (g_save_msg_frames > 0) { /* Meldung laeuft */ }
                else if (g_save_prompt) {
                    if (fa) {
                        g_save_prompt = 0;
                        if (g_save_choice == 0) pm_save_commit(g_save_cur);
                    }
                } else {
                    int rows = pm_save_rows();
                    if (fu && g_save_cur > 0) g_save_cur--;
                    if (fd && g_save_cur < rows - 1) g_save_cur++;
                    if (fa) {
                        if (g_save_cur < save_game_count()) { g_save_prompt = 1; g_save_choice = 0; }
                        else pm_save_commit(g_save_cur);
                    }
                }
            } else if (g_data_sub == PM_DATA_OPTIONS) {
                int c = menu_options_cursor();
                (void)c;
                if (fu) menu_options_step(-1);   /* (1802) */
                if (fd) menu_options_step(1);
                if (fa) menu_options_toggle();
            }
            if (getenv("HH_PM_NAV_TRACE"))
                fprintf(stderr, "[pause-nav] Bild %u: Unterseite %d, Speichercursor %d, Abfrage %d, Wahl %d, Optionscursor %d\n",
                        (unsigned)kmyGetFrameCount(), g_data_sub, g_save_cur, g_save_prompt, g_save_choice, menu_options_cursor());
        }
        /* (1811) Database-Seite: FUN_8c11a362, document_screen.c */
        if (padl && !pm_db_old() && g_tab == PM_TAB_DATA && g_anchor == 0.0f && g_data_sub == PM_DATA_DATABASE) {
            static int x_prev = 1, b_prev = 1;
            int xk = g_input.keys[SDL_SCANCODE_PAGEUP] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_X));
            int bk = g_input.keys[SDL_SCANCODE_BACKSPACE] || (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_B));
            /* B: 0x8c0889ce..0x8c088a0e closes the whole menu and jumps past
             * the sub-page dispatch, so FUN_8c11a362's own key-3 branch is not
             * reached and the document stays open for the next time.  Only
             * the probe 'b' still drives that branch. */
            int fx = xk && !x_prev, fb = 0, du = fu, dd = fd, da = fa;
            (void)bk;
            x_prev = xk; b_prev = bk;
            {   /* HH_PM_DB_KEYS="<display frame>:<u|d|a|b|x>,..." */
                const char *c = getenv("HH_PM_DB_KEYS");
                while (c && *c) {
                    long f = strtol(c, (char **)&c, 10);
                    if (*c != ':') break;
                    if (f == (long)kmyGetFrameCount()) {
                        switch (c[1]) { case 'u': du = 1; break; case 'd': dd = 1; break; case 'a': da = 1; break;
                                        case 'b': fb = 1; break; case 'x': fx = 1; break; }
                    }
                    c += 2; if (*c == ',') c++;
                }
            }
            if (du || dd || da || fb || fx) {
                int snd = document_screen_pause_tick(du, dd, da, fb, fx);
                if (snd) pm_click(snd);
                int row = document_cursor_row(), id = document_row_id(row);
                fprintf(stderr, "[pause-db] Bild %u: Zeile %d/%d = Eintrag %d '%s'%s, %s, Seite %d/%d, Klang %d\n",
                        (unsigned)kmyGetFrameCount(), row, document_row_count(), id,
                        document_caption(id) ? document_caption(id) : "-",
                        (document_flags(id) & DOCDB_SEPARATOR) ? " (Ueberschrift)" : "",
                        document_screen_dirty() ? "offen" : "zu",
                        document_screen_page_index() + 1, document_screen_page_count(), snd);
            }
        }
        /* (1687) ITEM-Seite, FUN_8c08821c Reiter 2 (833)/(835)/(836):
         *   Zustand 0: Knopf 13 (hoch) = FUN_8c083ab0(1), der vorige Platz
         *     der Spaltenkategorie, Knopf 14 (runter) = FUN_8c083ab0(0), der
         *     naechste; kein Umlauf.  A (Knopf 2) oeffnet die Auswahl.
         *   Zustand 1: hoch/runter wechseln die Zeile mit Umlauf
         *     (0x8c089df4), A fuehrt sie aus (0x8c089cb6/0x8c089cc0).
         * Original-Video menu_2.webm: das Steuerkreuz blaettert die Liste. */
        if (padl && g_tab == PM_TAB_ITEM && g_anchor == 0.0f && (fu || fd || fa)) {
            if (g_item_state == 1) {
                if (fu || fd) g_item_row = !g_item_row;
                if (fa) pm_item_keys(0, 0, 0, 1);
            } else if (g_item_state == 0) {
                if ((fu || fd) && inventory_ring_cursor(g_item_col) >= 0)
                    inventory_ring_step(g_item_col, fd ? +1 : -1);
                if (fa) pm_item_keys(0, 0, 0, 1);
            }
            if (getenv("HH_PM_NAV_TRACE")) {
                int id = inventory_ring_current_id(g_item_col);
                fprintf(stderr, "[pause-nav] Bild %u: ITEM Spalte %d, Gegenstand %d (%s), Zustand %d, Zeile %d\n",
                        (unsigned)kmyGetFrameCount(), g_item_col, id, inventory_item_name(id), g_item_state, g_item_row);
            }
        }
    }
    if (g_tab == PM_TAB_DATA && g_anchor == 0.0f) {
        if (now[0] && !g_subkey_prev[0] && g_data_sub > 0 && !(g_data_sub == PM_DATA_SAVE && g_save_prompt) && !g_disc_end)
            { pause_menu_set_data_submode(g_data_sub - 1); g_pm_flash[PM_FL_SUBL] = 10; }
        if (now[1] && !g_subkey_prev[1] && g_data_sub < PM_DATA_COUNT - 1 && !g_disc_end)
            { pause_menu_set_data_submode(g_data_sub + 1); g_pm_flash[PM_FL_SUBR] = 10; }
        if (g_data_sub == PM_DATA_OPTIONS) {
            if (now[2] && !g_subkey_prev[2])
                menu_options_step(1);   /* (1802) */
            if (now[3] && !g_subkey_prev[3]) menu_options_toggle();
        }
        if (g_data_sub == PM_DATA_SAVE) {       /* (679): \ cursor, ; confirm, [ cancels a prompt */
            int cancel = now[0] && !g_subkey_prev[0] && g_save_prompt;
            pm_save_keys(now[2] && !g_subkey_prev[2], now[3] && !g_subkey_prev[3], cancel);
        }
    }
    if (g_tab == PM_TAB_ITEM && g_anchor == 0.0f)
        pm_item_keys((now[0] && !g_subkey_prev[0]) || (cl && g_item_state != 1),
                     (now[1] && !g_subkey_prev[1]) || cr,
                     now[2] && !g_subkey_prev[2], now[3] && !g_subkey_prev[3]);
    for (i = 0; i < 4; i++) g_subkey_prev[i] = now[i];
}

void pause_menu_disc_end(void)
{
    if (game_mode_get() != PAUSE_MENU_GAME_MODE) pm_open_menu();
    g_tab = PM_TAB_DATA;
    pause_menu_set_data_submode(PM_DATA_SAVE);
    g_disc_end = 1; g_disc_end_ctr = 0;
    fprintf(stderr, "[pause] Ende von Disc 1 (FUN_8c083534): nur Speichern, B/Start gesperrt\n");
}
int pause_menu_disc_end_active(void) { return g_disc_end; }

/* (1763) 0x8c14d7ac = 1: after the save (0x8c086c50..0x8c086c86) the fade,
 * 20 frames, then "MainMenu" by itself. */
static int g_ngp_end;
void pause_menu_new_game_plus(void)
{
    pause_menu_disc_end();
    g_ngp_end = 1;
}

void pause_menu_tick(float dt)
{
    if (g_disc_end_ctr > 0 && g_ngp_end) {       /* (1763) */
        if (++g_disc_end_ctr > 20) {
            fprintf(stderr, "[pause] New Game Plus gespeichert: zum Hauptmenue\n");
            g_ngp_end = g_disc_end = g_disc_end_ctr = 0;
            asb_disc_end_clear();
            pm_close("New Game Plus");
            asb_request_level_change("MainMenu");
        }
    } else if (g_disc_end_ctr > 0) {             /* (1395) 0x8c086c8a..: counted per frame */
        g_disc_end_ctr++;
        if (g_disc_end_ctr == 21) {
            fprintf(stderr, "[pause] Ende von Disc 1: Schwarzbild, wartet auf Disc 2 "
                            "(Start/Eingabe = Disc gewechselt)\n");
        }
        /* from here the DC draws a black 640x480 rectangle every frame; the
         * port's fade-out above already holds full black over everything */
        /* (1672) Der Discwechsel.  Die DC wartet hier, bis Disc 2 eingelegt
         * ist; danach startet sie von vorn: HEADHUNTER.ASB, API[561] liest
         * die Disc (0x8c15174c = 2), Titel, Hauptmenue, "Laden" -> der eben
         * geschriebene Spielstand (SXX_AQ_MAIN).  Der Port hat beide Discs:
         * eine Taste steht fuer das Wechseln, dann derselbe Weg wie der
         * Soft-Reset (Titel bei PRESS START).  HH_DISC_SWAP_AT=<Bild> =
         * Probe.  HH_DISC_END_SAVE_OLD=1 = alt (bleibt schwarz). */
        static int prev = 1;
        int key = g_input.keys[SDL_SCANCODE_ESCAPE] || g_input.keys[SDL_SCANCODE_RETURN] ||
                  g_input.keys[SDL_SCANCODE_SEMICOLON] ||
                  (g_input.gp_buttons & ((1u << SDL_CONTROLLER_BUTTON_START) |
                                         (1u << SDL_CONTROLLER_BUTTON_BACK) |
                                         (1u << SDL_CONTROLLER_BUTTON_A))) != 0;
        int edge = key && !prev;
        prev = key;
        const char *at = getenv("HH_DISC_SWAP_AT");
        if (at && atol(at) == (long)kmyGetFrameCount()) edge = 1;
        const char *old = getenv("HH_DISC_END_SAVE_OLD");
        if (g_disc_end_ctr > 21 && edge && !(old && old[0] == '1')) {
            fprintf(stderr, "[pause] Disc 2 eingelegt: Neustart zum Titel (wie Soft-Reset)\n");
            g_disc_end = 0; g_disc_end_ctr = 0;
            asb_disc_end_clear();
            pm_close("Discwechsel");
            title_screen_set_start_state(5);
            asb_request_level_change("MainMenu");
        }
    }
    int mode;
    pm_start_button();
    mode = game_mode_get();
    int now  = (mode == PAUSE_MENU_GAME_MODE);
    if (pm_force() && !g_loaded) pause_menu_init(1);
    if (now != g_open) {
        g_open = now;
        if (now) {
            /* Beim Oeffnen steht das Menue, es schiebt nicht. */
            g_anchor = 0.0f;
            pm_map_open();                      /* (1335) FUN_8c08ad90 */
            if (!g_loaded) pause_menu_init(1);
        }
    }
    if (!g_open && !pm_force()) return;     /* (679) forced: the keys work too */
    /* (1358) FUN_8c087e30 zaehlt DAT_8c14a218 im Modus 2 je Bild weiter --
     * das tut im Port schon der Logikblock in game_main.c, der im Menue
     * weiterlaeuft (gemessen: +100 in 200 Renderbildern auch ohne Zusatz). */
    if (!g_open) pm_map_primary();          /* (1337) forced: no open edge, so slot 1 follows live */
    /* Die Schrittweite ist jetzt GEMESSEN, nicht geschaetzt (der Kommentar
     * hier sagte, die Zahl stehe noch aus): die Reiterverwaltung rechnet
     * je Bild `DAT_8c14b748 += 80 * DAT_8c14b744` -- 80 Einheiten mal
     * Richtung, und `DAT_8c14b73c` uebernimmt den Wert. Bei einer Breite
     * von 640 sind das genau acht Bilder je Reiterschritt.
     *
     * Deshalb je BILD ein Schritt, nicht `dt * konstante`: das ROM
     * zaehlt Bilder... */
    /* (1688) Klaenge nach Aenderung: Zustand vor der Eingabe merken. */
    const int c_tab = (int)g_tab, c_sub = g_data_sub, c_save = g_save_cur,
              c_opt = menu_options_cursor(), c_col = g_item_col,
              c_ring = inventory_ring_cursor(g_item_col), c_row = g_item_row,
              c_ist = g_item_state, c_choice = g_save_choice;
    int c_val[MO_ROWS];
    for (int r = 0; r < MO_ROWS; r++) c_val[r] = menu_options_value(r);
    pm_tab_keys();
    pm_data_keys();
    pm_objpage_keys();                          /* (1342) */
    pm_b_keys();                                /* (1345) */
    if (g_open) {
        int vchg = 0;
        for (int r = 0; r < MO_ROWS; r++) vchg |= menu_options_value(r) != c_val[r];
        if ((int)g_tab != c_tab)                       pm_click(1);
        else if (g_tab == PM_TAB_DATA && g_data_sub != c_sub) pm_click(0);
        else if (g_tab == PM_TAB_DATA && g_data_sub == PM_DATA_SAVE
                 && g_save_cur != c_save)              pm_click(1);   /* Abfragewahl: kein Beleg, stumm */
        else if (g_tab == PM_TAB_DATA && g_data_sub == PM_DATA_OPTIONS && vchg) pm_click(2);
        else if (g_tab == PM_TAB_DATA && g_data_sub == PM_DATA_OPTIONS
                 && menu_options_cursor() != c_opt)    pm_click(1);
        else if (g_tab == PM_TAB_ITEM && g_item_col != c_col) pm_click(0);
        else if (g_tab == PM_TAB_ITEM && c_ist == 0 && g_item_state == 0
                 && inventory_ring_cursor(g_item_col) != c_ring) {
            pm_click(1);
            pm_ring_slide_start(g_item_col, inventory_ring_cursor(g_item_col) > c_ring);
        }
        else if (g_tab == PM_TAB_ITEM && c_ist == 1 && g_item_state == 1
                 && g_item_row != c_row)               pm_click(1);
        pm_ring_slide_tick();
    }
    pm_map_keys();                              /* (1335) */
    if (g_item_use_on) {
        /* (847) 0x8c08a134, after the menu's own pass: FUN_8c09e400(id)
         * fires event 17 at the nearest script that takes it; the menu
         * closes when the handler cleared DAT_8c14b738 (API[300], the
         * first thing S27_HQ_2_AS's handler does).  The DC's handler runs
         * nested and then blocks in API[477]; this port's scripts do not
         * nest, so the order is turned round with the same end state:
         * with a receiver the menu closes FIRST, then the event goes out --
         * otherwise closing would overwrite the mode API[477] just set.
         * With no receiver the menu stays open, as on the DC. */
        int id = g_item_use_on, arg = -1;
        g_item_use_on = 0;
        ObjectManager *om = objman_get_global();
        int ps = asb_get_player_slot();
        const GameObject *hero = (om && ps >= 0 && ps < MAX_OBJECTS) ? om->slots[ps] : NULL;
        int sc = obj_use_item_find(hero, id, &arg);
        if (item_cant_old()) {
            if (sc >= 0) { pause_menu_used(id); obj_use_item_fire(sc, arg, id); }
        } else {
            g_use_wait = id;
            if (sc >= 0) obj_use_item_fire(sc, arg, id);      /* API[300] -> pause_menu_item_taken() */
            if (g_use_wait) { g_use_wait = 0; g_cant_t = 35.0f; fprintf(stderr, "[pause] Gegenstand %d hier nicht benutzbar (Zeile 113)\n", id); }
        }
    }
    /* (834) ...and those are DC frames, 30 a second (the title screen's
     * own note: rate/2): per drawn frame the slide took 4 frames at 60 Hz,
     * 0.13 s instead of 0.27 s.  HH_TIMER_PER_FRAME=1 = the old way. */
    static float acc = 0.0f;
    static int per_frame = -1;
    if (per_frame < 0) { const char *e = getenv("HH_TIMER_PER_FRAME"); per_frame = (e && e[0] && e[0] != '0') ? 1 : 0; }
    int steps;
    if (per_frame) steps = 1;
    else {
        acc += dt * video_step_rate();       /* (1984) */
        steps = (int)acc;
        if (steps > 4) { steps = 4; acc = 0.0f; } else acc -= (float)steps;
    }
    for (int st = 0; st < steps; st++) pm_anchor_step();
    if (g_cant_t > 0.0f) g_cant_t -= (float)steps;
}

/* ------------------------------------------------------------------ */

static int g_pm_fail;
static void pm_chk(int ok, const char *what)
{ if (!ok) { g_pm_fail++; fprintf(stderr, "[pause-test] ABWEICHUNG: %s\n", what); } }

static void pause_menu_used(int id)
{
    if (game_mode_get() != PAUSE_MENU_GAME_MODE) return;
    pm_clock_close();                 /* (1358) */
    hero_gear_pause_close();          /* FUN_8c08a948 */
    game_mode_set(g_saved_mode >= 0 ? g_saved_mode : 5);
    fprintf(stderr, "[pause] zu (Gegenstand %d benutzt) -- Modus %d\n", id, game_mode_get());
}
/* (2087) API[552] clears DAT_8c151490 only (0x8c029c3a); the menu stays */
void pause_menu_item_ok(void) { g_use_wait = 0; }
/* (2087) API[300] out of the item's own event: the script took it */
void pause_menu_item_taken(void)
{
    if (!g_use_wait) return;
    int id = g_use_wait;
    g_use_wait = 0;
    pause_menu_used(id);
}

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
    /* 95 AUFRUFSTELLEN, aber 102 Widgets: Aufruf 39 liegt in einer
     * Schleife ueber acht Speicherplaetze. Die Zahl 95 stand hier, solange
     * "eine Aufrufstelle = ein Widget" galt. */
    pm_chk(pause_menu_widget_count() == 102,
           "102 Eintraege: 95 Aufrufstellen, eine davon achtfach");
    {   /* Und die acht muessen wirklich acht verschiedene Hoehen haben --
         * sonst haette die Schleife acht Widgets uebereinander gelegt. */
        int i, n = 0; float y[8]; int bad = 0;
        for (i = 0; i < pause_menu_widget_count(); i++) {
            float p[3];
            const char *nm = pause_menu_widget_name(i);
            if (!nm || strcmp(nm, "savegame_select") != 0) continue;
            if (pause_menu_widget_pos(i, p) && n < 8) y[n++] = p[1];
        }
        for (i = 1; i < n; i++)
            if (y[i - 1] - y[i] < 19.9f || y[i - 1] - y[i] > 20.1f) bad++;
        fprintf(stderr, "[pause-test] savegame_select: %d Zeilen, y von %.1f "
                "bis %.1f, %d Abstaende neben 20.0\n",
                n, n ? y[0] : 0.0f, n ? y[n - 1] : 0.0f, bad);
        pm_chk(n == 8, "acht Speicherplaetze, wie cmp/ge #8 verlangt");
        pm_chk(bad == 0, "und alle exakt 20 Einheiten auseinander");
    }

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

    /* --- die Reitermaske --- */
    {   /* Jedes Widget, das ein Reiterzeichner anfasst, gehoert zu
         * mindestens einem Reiter -- und die vier Reiter duerfen sich
         * nicht als eine einzige Menge herausstellen: dann waere die
         * Rueckrechnung auf den Widgetindex kollabiert. */
        int t, i, any = 0, all_same = 1, n[PM_TAB_COUNT];
        for (t = 0; t < PM_TAB_COUNT; t++) {
            n[t] = 0;
            for (i = 0; i < (int)sizeof(k_widget_tabs); i++)
                if (k_widget_tabs[i] & (1 << t)) n[t]++;
        }
        for (i = 0; i < (int)sizeof(k_widget_tabs); i++) {
            if (k_widget_tabs[i]) any++;
            if (k_widget_tabs[i] && k_widget_tabs[i] != 0x0f) all_same = 0;
        }
        fprintf(stderr, "[pause-test] Reitermaske: MAP %d, DATA %d, ITEM %d, "
                "STAT %d; %d von %d Widgets zugeordnet (Tabelle: %d)\n",
                n[0], n[1], n[2], n[3], any, (int)sizeof(k_widget_tabs),
                PM_WIDGET_COUNT);
        pm_chk(any > 0, "die Maske ist nicht leer");
        pm_chk(!all_same, "die vier Reiter sind verschiedene Mengen");
        {   /* Seit (573) hat jeder Reiter einen belegten Zeichner: die
             * Reiterverwaltung bei 0x8c087ff4 verzweigt auf den aktiven
             * Reiter und fuehrt bei `== 3` auf `FUN_8c087998`. Bis dahin
             * stand hier "hoechstens einer ohne" -- die Fassung, die die
             * offene Frage sichtbar hielt, statt sie wegzurechnen. */
            int leer = 0, k;
            for (t = 0; t < PM_TAB_COUNT; t++) if (!n[t]) leer++;
            for (k = 0; k < PM_TAB_COUNT; k++)
                if (!n[k])
                    fprintf(stderr, "[pause-test] Reiter %d hat KEIN eigenes "
                            "Widget -- kein belegter Zeichner\n", k);
            pm_chk(leer == 0, "jeder Reiter hat einen belegten Zeichner");
        }
    }

    {   /* Die Paarprobe: fuer jeden Reiter <t> gibt es `TOP_text_<t>` und
         * `TOP_text_<t>_hi`. Die hervorgehobene Fassung darf NUR im
         * eigenen Reiter erscheinen, die normale nur in den anderen --
         * die beiden Masken muessen also disjunkt sein, und die _hi darf
         * genau ein Bit haben. Das prueft die ROM-Reiterreihenfolge
         * mechanisch nach: waere sie falsch, saessen die Bits verdreht.
         *
         * Die Vereinigung ist 0x0f: jede Beschriftung steht in genau den
         * drei FREMDEN Reitern normal und im eigenen hervorgehoben.
         *
         * Bis (573) war sie 0x07, und die Erklaerung dafuer ("die Zeichner
         * vergleichen nur auf 0 und 2, ein `cmp/eq #3` kommt in keinem
         * vor") stimmte und ging am Grund vorbei: der Vergleich steht in
         * der REITERVERWALTUNG bei 0x8c087ff4, und dort fuehrt `== 3` auf
         * `FUN_8c087998` -- den STAT-Zeichner, der bis dahin fehlte. Das
         * fehlende Bit war kein Bau des ROM, sondern ein fehlender
         * Zeichner. */
        static const char *const k_tabname[PM_TAB_COUNT] = {
            "map", "data", "item", "stat"
        };
        int t, i, bad_overlap = 0, bad_bits = 0, bad_full = 0;
        for (t = 0; t < PM_TAB_COUNT; t++) {
            char plain[32], hi[32];
            int mp = -1, mh = -1, b;
            snprintf(plain, sizeof(plain), "TOP_text_%s", k_tabname[t]);
            snprintf(hi, sizeof(hi), "TOP_text_%s_hi", k_tabname[t]);
            for (i = 0; i < (int)sizeof(k_widget_tabs); i++) {
                const char *nm = pause_menu_widget_name(i);
                if (!nm) continue;
                if (strcmp(nm, plain) == 0) mp = k_widget_tabs[i];
                if (strcmp(nm, hi) == 0)    mh = k_widget_tabs[i];
            }
            if (mp < 0 || mh < 0) continue;
            b = 0;
            for (i = 0; i < PM_TAB_COUNT; i++) if (mh & (1 << i)) b++;
            fprintf(stderr, "[pause-test] %-4s normal 0x%02x, hervor 0x%02x "
                    "-> vereinigt 0x%02x, ueberlappend 0x%02x, %d Bit\n",
                    k_tabname[t], mp, mh, mp | mh, mp & mh, b);
            if (mp & mh) bad_overlap++;
            if (b != 1 || mh != (1 << t)) bad_bits++;
            if ((mp | mh) != 0x0f) bad_full++;
        }
        pm_chk(bad_overlap == 0,
               "normale und hervorgehobene Beschriftung schliessen sich aus");
        pm_chk(bad_bits == 0,
               "jede _hi-Fassung sitzt auf genau ihrem eigenen Reiterbit");
        pm_chk(bad_full == 0,
               "und beide zusammen decken alle vier Reiter ab");
    }

    /* --- der Reiterzustand --- */
    {
        pause_menu_reset();
        pm_chk(pause_menu_tab() == PM_TAB_MAP, "es beginnt auf dem ersten Reiter (MAP)");
        pm_chk(pause_menu_slide() == 0.0f, "und steht");
        pause_menu_set_tab(PM_TAB_ITEM);
        fprintf(stderr, "[pause-test] MAP -> ITEM: Reiter %d, Weg %.1f Breiten\n",
                (int)pause_menu_tab(), pause_menu_slide());
        pm_chk(pause_menu_tab() == PM_TAB_ITEM, "der Reiter wechselt");
        pm_chk(pause_menu_slide() == 2.0f,
               "zwei Reiter weiter heisst zwei Bildschirmbreiten Weg");
        pause_menu_set_tab(PM_TAB_ITEM);
        pm_chk(pause_menu_slide() == 2.0f, "derselbe Reiter startet nichts neu");
        pause_menu_set_tab((PmTab)99);
        pm_chk(pause_menu_tab() == PM_TAB_ITEM, "ein ungueltiger Reiter tut nichts");
    }

    {   /* Die Schrittweite ist gemessen: 80 Einheiten je Bild bei 640
         * Breite sind acht Bilder je Reiterschritt. Ein Nachbarwechsel
         * muss also nach genau acht `pause_menu_tick()` stehen -- und nach
         * sieben noch NICHT, sonst prueft der Test nur, dass irgendwann
         * Schluss ist. */
        int k, save_open;
        float a0, a7, a8;
        pause_menu_reset();
        /* Geprueft wird `pm_anchor_step()` direkt, nicht `pause_menu_tick()`:
         * der Tick setzt `g_open` aus `game_mode_get()` neu und wirft jedes
         * Aufhalten von aussen weg. Zwei Anlaeufe massen deshalb den Anker,
         * den der Test selbst gesetzt hatte -- und die gedruckten Werte
         * (dreimal 640,0) sagten es beim ersten Blick. */
        (void)save_open;
        pause_menu_set_tab(PM_TAB_DATA);          /* ein Reiter weiter */
        a0 = pause_menu_anchor();
        for (k = 0; k < 7; k++) pm_anchor_step();
        a7 = pause_menu_anchor();
        pm_anchor_step();
        a8 = pause_menu_anchor();
        fprintf(stderr, "[pause-test] Anker: Start %.1f, nach 7 Bildern %.1f, "
                "nach 8 %.1f (Schritt %.1f, Breite %.1f)\n",
                a0, a7, a8, PM_SLIDE_STEP, PM_SLIDE_WIDTH);
        pm_chk(a0 == PM_SLIDE_WIDTH, "ein Reiter weiter = eine Bildschirmbreite");
        pm_chk(a7 == PM_SLIDE_STEP, "nach sieben Bildern fehlt genau ein Schritt");
        pm_chk(a8 == 0.0f, "nach acht Bildern steht es");
        pause_menu_reset();
    }

    {   /* Die Lizenztafel (575). Geprueft wird die REGEL, nicht das Bild --
         * das Bild sagt hier naemlich nichts: gemessen ist, dass sich bei
         * einem Stufenwechsel KEIN Pixel an der Tafel aendert (siehe
         * todo.md 575). Der Test haelt darum die ROM-Tabelle fest, damit
         * ein spaeterer Umbau des Zeichenpfads sie nicht still verschiebt.
         *
         * Die Erwartung steht als Bitmaske, direkt aus `FUN_8c0877f6`s
         * `mov.b r0,@(disp,rN)`-Versaetzen abgeschrieben. */
        static const struct { int tier; unsigned short want; } k_rom[] = {
            { -1, 0x001 },                       /* nur der Rahmen */
            {  0, 0x0c3 },                       /* 0,1,      6,7   */
            {  1, 0x1c5 },                       /* 0,2,      6,7,8 */
            {  2, 0x1c9 },                       /* 0,3,      6,7,8 */
            {  3, 0x3d1 },                       /* 0,4,      6,7,8,9 */
            {  4, 0x3e1 },                       /* 0,5,      6,7,8,9 */
        };
        unsigned char m[PM_LICENCE_SURFACES];
        int j, k, got, n, seen = 0;
        for (j = 0; j < (int)(sizeof k_rom / sizeof k_rom[0]); j++) {
            n = pause_menu_licence_mask(k_rom[j].tier, m);
            got = 0;
            for (k = 0; k < PM_LICENCE_SURFACES; k++) if (m[k]) got |= 1 << k;
            fprintf(stderr, "[pause-test] Lizenzstufe %2d: 0x%03x (%d Oberflaechen), "
                    "erwartet 0x%03x\n", k_rom[j].tier, got, n, k_rom[j].want);
            pm_chk(got == k_rom[j].want, "Lizenzmaske stimmt mit dem ROM ueberein");
            pm_chk((got & 1) != 0, "der Rahmen ist in jeder Stufe sichtbar");
            seen |= got;
        }
        /* Zwei Loecher, die das ROM wirklich hat -- sie stehen hier als
         * ERWARTUNG, damit niemand sie versehentlich "repariert": in
         * keiner Stufe -1..3 kommt `stat_license_star1` (Bit 5) vor. Nur
         * der ROM-Fall 4, den `licence.c` nie erzeugt, setzt ihn. */
        {
            unsigned short reach = 0;
            for (j = 0; j < 5; j++) {         /* nur -1..3 */
                pause_menu_licence_mask(k_rom[j].tier, m);
                for (k = 0; k < PM_LICENCE_SURFACES; k++) if (m[k]) reach |= 1 << k;
            }
            fprintf(stderr, "[pause-test] in den Stufen -1..3 erreichbar: 0x%03x\n", reach);
            pm_chk((reach & (1 << 5)) == 0,
                   "stat_license_star1 bleibt im Spiel unerreichbar (ROM, kein Portfehler)");
            pm_chk((reach & (1 << 9)) != 0, "arne bana wird in Stufe 3 eingeblendet");
        }
        pm_chk(seen == 0x3ff, "ueber alle Stufen kommt jede der zehn Oberflaechen vor");
        /* Und die Kontrolle: `all` muss ALLE zehn setzen, sonst misst der
         * Vergleichsarm in den Bildlaeufen nichts. */
        n = pause_menu_licence_mask(PM_TIER_ALL, m);
        pm_chk(n == PM_LICENCE_SURFACES, "HH_PAUSEMENU_TIER=all zeigt alle zehn");
    }

    {   /* (581) Der Start-Knopf, wirklich gedrueckt: `g_input` ist global,
         * also kann der Test die Taste halten und loslassen statt die
         * Logik nachzubauen. Eine Nachbildung haette genau den Fehler
         * nicht gefunden, den es hier zu verhindern gilt -- eine Flanke,
         * die bei gehaltener Taste jedes Bild ausloest.
         *
         * Der Modus wird am Ende zurueckgesetzt; der Test laeuft mitten
         * in einem Levelaufbau. */
        int save_mode = game_mode_get();
        int save_key  = g_input.keys[SDL_SCANCODE_ESCAPE];
        int m1, m2, m3;

        pm_chk(pause_menu_start_gate() == 1,
               "Flagge 0xbd/1 ist frei -- der Start-Knopf gehoert dem Pausenmenue");

        game_mode_set(5);                       /* zu Fuss */
        g_toggle_prev = 0;
        g_input.keys[SDL_SCANCODE_ESCAPE] = 1;  /* druecken */
        pause_menu_tick(0.0f);
        m1 = game_mode_get();
        pause_menu_tick(0.0f);                  /* HALTEN, darf nichts tun */
        m2 = game_mode_get();
        g_input.keys[SDL_SCANCODE_ESCAPE] = 0;  /* loslassen */
        pause_menu_tick(0.0f);
        g_input.keys[SDL_SCANCODE_ESCAPE] = 1;  /* nochmal druecken */
        pause_menu_tick(0.0f);
        m3 = game_mode_get();
        fprintf(stderr, "[pause-test] Start: 5 -> %d, gehalten -> %d, "
                "zweiter Druck -> %d\n", m1, m2, m3);
        pm_chk(m1 == PAUSE_MENU_GAME_MODE, "ein Druck oeffnet das Menue (Modus 2)");
        pm_chk(m2 == PAUSE_MENU_GAME_MODE, "gehalten aendert nichts -- es ist eine FLANKE");
        pm_chk(m3 == 5, "der zweite Druck stellt den gemerkten Modus wieder her");

        g_input.keys[SDL_SCANCODE_ESCAPE] = (unsigned char)save_key;
        g_toggle_prev = 0;
        game_mode_set(save_mode);
    }

    {   /* (582) Reiterwechsel per Taste, ebenfalls wirklich gedrueckt.
         * Der Reiter darf sich waehrend eines laufenden Schiebevorgangs
         * NICHT weiterdrehen -- sonst ueberholt eine gehaltene Taste die
         * Animation und das Menue springt. */
        int save_mode = game_mode_get();
        int save_k1 = g_input.keys[SDL_SCANCODE_COMMA];
        int save_k2 = g_input.keys[SDL_SCANCODE_PERIOD];
        int t1, t2, t3;
        pause_menu_reset();
        game_mode_set(PAUSE_MENU_GAME_MODE);
        g_toggle_prev = 1;                   /* keine Start-Flanke ausloesen */
        g_tabkey_prev = 0;
        g_input.keys[SDL_SCANCODE_PERIOD] = 1;
        pause_menu_tick(0.0f);               /* MAP -> DATA */
        t1 = (int)pause_menu_tab();
        pause_menu_tick(0.0f);               /* gehalten UND Anker laeuft */
        t2 = (int)pause_menu_tab();
        {   /* Anker auslaufen lassen, dann loslassen und neu druecken */
            int k;
            for (k = 0; k < 16; k++) pm_anchor_step();
            g_input.keys[SDL_SCANCODE_PERIOD] = 0;
            pause_menu_tick(0.0f);
            g_input.keys[SDL_SCANCODE_PERIOD] = 1;
            pause_menu_tick(0.0f);
            t3 = (int)pause_menu_tab();
        }
        fprintf(stderr, "[pause-test] Reitertaste: MAP -> %d, gehalten -> %d, "
                "nach Auslauf und zweitem Druck -> %d\n", t1, t2, t3);
        pm_chk(t1 == PM_TAB_DATA, "ein Druck geht einen Reiter weiter");
        pm_chk(t2 == PM_TAB_DATA, "waehrend der Anker laeuft, geht es nicht weiter");
        pm_chk(t3 == PM_TAB_ITEM, "nach dem Auslauf geht der naechste Druck weiter");
        g_input.keys[SDL_SCANCODE_COMMA]  = (unsigned char)save_k1;
        g_input.keys[SDL_SCANCODE_PERIOD] = (unsigned char)save_k2;
        g_tabkey_prev = g_toggle_prev = 0;
        game_mode_set(save_mode);
        pause_menu_reset();
    }

    {   /* (596) Der WERT-Slot im STAT-Reiter. Geprueft wird nicht, dass da
         * etwas steht, sondern dass es sich mit dem Punktestand AENDERT --
         * ein fester Platzhalter saehe im Bild genauso aus. */
        int i = pm_find_slot(PM_TAB_STAT, 356, 348);
        pm_chk(i >= 0, "der Wertslot bei 356/348 existiert in der Tabelle");
        if (i >= 0) {
            char a[64], b[64];
            /* Ohne `spawn` steht der Zaehler auf 0/0 und eine Strafe
             * aendert nichts -- der Kontrollarm liefe leer und der Test
             * waere gruen, ohne etwas zu zeigen. Also erst den Zustand
             * herstellen, den das ROM beim Betreten des Levels herstellt. */
            skillpoint_hud_spawn();
            pm_fill_value_slots();
            snprintf(a, sizeof a, "%s", g_slot_text[i]);
            /* `penalty` schreibt den Wert unmittelbar (`value =
             * max(0, value - x*PEN)`), `award` nur eine Rampe, die erst
             * im Bild wirkt -- fuer eine Probe ohne Bild also der
             * richtige Weg. */
            /* Der Kontrollarm geht ueber die GANZE Kette, nicht ueber
             * eine Hilfsvariable: Lizenzstufe (nummerierte Flagge 12) ->
             * `tier_index() = stufe + 1` -> `zieltabelle[...]` -> die
             * Zeile im Reiter. Stufe 0 gibt 500, Stufe 1 gibt 800.
             *
             * `penalty` waere der bequemere Weg gewesen und haette nichts
             * bewiesen: von 0 aus aendert es nichts, und die Rampe von
             * `award` wirkt erst im naechsten Bild. */
            {
                int save_tier = asb_numbered_flag_query(12);
                asb_numbered_flag_write(12, save_tier + 1);
                skillpoint_hud_spawn();
                pm_fill_value_slots();
                snprintf(b, sizeof b, "%s", g_slot_text[i]);
                asb_numbered_flag_write(12, save_tier);
                skillpoint_hud_spawn();
                pm_fill_value_slots();
            }
            fprintf(stderr, "[pause-test] Skillpunkte: '%s' -> '%s'\n", a, b);
            pm_chk(a[0] != 0, "der Slot traegt einen Wert");
            pm_chk(strchr(a, '/') != NULL, "im Format '%i / %i' wie FUN_8c049270");
            if (skillpoint_hud_target() <= 0.0f)
                fprintf(stderr, "[pause-test] Punktezaehler nicht bestueckt "
                        "-- der Wertarm faellt aus\n");
            else
                pm_chk(strcmp(a, b) != 0,
                       "KONTROLLE: eine andere Lizenzstufe gibt ein anderes Ziel");
        }
    }

    {   /* (595) Die Unterseiten. Geprueft wird die WIRKUNG der Tasten,
         * nicht nur, dass eine Zahl existiert: eine Seite, die sich nicht
         * umschalten laesst, sieht im Bild aus wie eine, auf der nichts
         * passiert. */
        int save_sub = pause_menu_data_submode();
        int save_tab = g_tab;
        int save_a = g_input.keys[SDL_SCANCODE_LEFTBRACKET];
        int save_b = g_input.keys[SDL_SCANCODE_RIGHTBRACKET];
        int seen[PM_DATA_COUNT], q, all = 1;
        memset(seen, 0, sizeof seen);
        g_tab = PM_TAB_DATA;
        pause_menu_set_data_submode(0);
        memset(g_subkey_prev, 0, sizeof g_subkey_prev);
        for (q = 0; q < PM_DATA_COUNT + 2; q++) {
            seen[pause_menu_data_submode()] = 1;
            g_input.keys[SDL_SCANCODE_RIGHTBRACKET] = 1;
            pm_data_keys();
            g_input.keys[SDL_SCANCODE_RIGHTBRACKET] = 0;
            pm_data_keys();
        }
        for (q = 0; q < PM_DATA_COUNT; q++) if (!seen[q]) all = 0;
        fprintf(stderr, "[pause-test] Unterseiten erreicht: %d %d %d %d; "
                "am Ende %d\n", seen[0], seen[1], seen[2], seen[3],
                pause_menu_data_submode());
        pm_chk(all, "alle vier Unterseiten sind mit ] erreichbar");
        pm_chk(pause_menu_data_submode() == PM_DATA_COUNT - 1,
               "und die Auswahl laeuft am Ende nicht hinaus");
        /* Der Rueckweg MUSS auch gehen -- sonst waere die Vorwaertsprobe
         * mit einem Zaehler zufrieden, der nur wachsen kann. */
        for (q = 0; q < PM_DATA_COUNT + 2; q++) {
            g_input.keys[SDL_SCANCODE_LEFTBRACKET] = 1;
            pm_data_keys();
            g_input.keys[SDL_SCANCODE_LEFTBRACKET] = 0;
            pm_data_keys();
        }
        pm_chk(pause_menu_data_submode() == 0,
               "und mit [ zurueck bis zur ersten");
        g_input.keys[SDL_SCANCODE_LEFTBRACKET]  = (unsigned char)save_a;
        g_input.keys[SDL_SCANCODE_RIGHTBRACKET] = (unsigned char)save_b;
        memset(g_subkey_prev, 0, sizeof g_subkey_prev);
        pause_menu_set_data_submode(save_sub);
        g_tab = (PmTab)save_tab;
    }

    {   /* (583) Die Textschicht. Geprueft wird die aus dem ROM erhobene
         * TABELLE -- nicht der Inhalt, den es im ROM nicht gibt. */
        int i, tab, x, y, per[PM_TAB_COUNT];
        unsigned int argb;
        const char *font;
        int head = 0, foot = 0, cyan = 0, white = 0, other = 0;
        int foot_x = -1; const char *foot_font = NULL;
        memset(per, 0, sizeof(per));
        for (i = 0; i < pause_menu_text_slots(); i++) {
            pm_chk(pause_menu_slot_info(i, &tab, &x, &y, &argb, &font, NULL),
                   "jeder Slot liefert seine Angaben");
            per[tab]++;
            if (y == 100) head |= 1 << tab;
            if (y == 415) {
                foot |= 1 << tab;
                if (foot_x < 0) { foot_x = x; foot_font = font; }
                else pm_chk(x == foot_x && !strcmp(font, foot_font),
                            "die Fusszeile ist in jedem Reiter dieselbe");
            }
            if (argb == PM_CYAN) cyan++;
            else if (argb == PM_WHITE) white++;
            else other++;
        }
        fprintf(stderr, "[pause-test] Textslots: %d (MAP %d, DATA %d, ITEM %d, "
                "STAT %d); weiss %d, tuerkis %d, andere %d; Fusszeile x=%d '%s'\n",
                pause_menu_text_slots(), per[0], per[1], per[2], per[3],
                white, cyan, other, foot_x, foot_font ? foot_font : "-");
        pm_chk(head == 0x0f, "y=100 (Kopfzeile) steht in allen vier Reitern");
        pm_chk(foot == 0x0f, "y=415 (Fusszeile) steht in allen vier Reitern");
        pm_chk(other == 0, "es gibt genau ZWEI Farben, weiss und tuerkis");
        pm_chk(cyan > 0 && white > 0, "beide Farben kommen vor");
        pm_chk(foot_x == 233, "die Fusszeile steht bei x=233 -- der einzige "
                              "konstante x-Wert, der in allen vier auftaucht");
        {   /* (584) Der Anker: die Textspalten schieben mit dem Reiter mit
             * (`r5 = *DAT_8c14b73c + N`). Nur die vier Fusszeilen und drei
             * feste DATA-Zeilen haben ihn NICHT -- und genau das ist der
             * Unterschied, den ein Test festhalten muss: waeren alle
             * verankert, verschoebe sich beim Reiterwechsel auch die
             * Tastenhilfe, die in jedem Reiter an derselben Stelle steht. */
            int anch = 0, fixed = 0;
            for (i = 0; i < pause_menu_text_slots(); i++)
                if (k_text_slots[i].anchored) anch++; else fixed++;
            fprintf(stderr, "[pause-test] Textslots am Anker: %d, fest: %d\n",
                    anch, fixed);
            pm_chk(anch > 0 && fixed > 0, "beide Sorten kommen vor");
            for (i = 0; i < pause_menu_text_slots(); i++)
                if (k_text_slots[i].y == 415)
                    pm_chk(!k_text_slots[i].anchored,
                           "die Fusszeile haengt NICHT am Anker");
        }
        for (i = 0; i < PM_TAB_COUNT; i++)
            pm_chk(per[i] >= 3, "jeder Reiter hat mindestens Kopf, Fuss und eine Zeile");
        /* Und: leer bleibt leer. Ein Slot ohne Quelle darf nichts erfinden.
         *
         * VERSCHAERFT statt aufgeweicht (596): seit es einen echten
         * WERT-Slot gibt (STAT 356/348, der Punktestand), waere ein
         * blankes "alle leer" falsch geworden. Die Pruefung nennt jetzt
         * die Ausnahme BEIM NAMEN und verlangt von allen anderen weiter
         * Leere -- eine Ausnahmeliste, die waechst, ohne dass jemand
         * hinsieht, waere genau der Weg zurueck zu erfundenem Text. */
        {
            int val_slot = pm_find_slot(PM_TAB_STAT, 356, 348);
            int extra = 0;
            for (i = 0; i < pause_menu_text_slots(); i++) {
                if (i == val_slot) continue;
                if (g_slot_text[i][0] != '\0') extra++;
            }
            pm_chk(extra == 0, "kein Slot ausser dem Wertslot traegt Text");
        }
    }

    {   /* (585) Die CSV-Zuordnung. Der Text steht nicht im ROM -- dort
         * steht eine ZEILENNUMMER in `String_Collection.csv`
         * (`mov.l 0x8c2e2f0c+n*4,rX ; mov.l @rX,rY ; mov.l rY,@-r15`).
         * Geprueft wird namentlich, nicht nur "irgendein Text": eine
         * Zuordnung, die um eine Zeile verrutscht, faellt sonst nicht auf,
         * weil jede Zeile eine gueltige Zeichenkette liefert. */
        static const struct { int tab, y, row; const char *want; } k_probe[] = {
            { PM_TAB_STAT, 100,  25, "Status"             },
            { PM_TAB_STAT, 140,   9, "Headhunter License" },
            { PM_TAB_STAT, 318,  12, "Skill points"       },
            { PM_TAB_ITEM, 100,  10, "Inventory"          },
            { PM_TAB_ITEM, 219,   1, "Ammo"               },
            { PM_TAB_DATA, 270, 114, "SUBTITLE"           },
        };
        int j, k, found = 0, hit = 0;
        /* Die Tabelle notfalls SELBST laden: der Selbsttest laeuft aus
         * `level_scene_init()`, die Lokalisierung kommt erst spaeter aus
         * `asb_api.c`. Ohne diese zwei Zeilen meldet der Arm brav "nicht
         * geladen" und prueft nichts -- eine Ausrede, die zweimal in Folge
         * durchgeht (vgl. den Ankertest aus (571)). */
        if (locale_table_row_count("STRING_COLLECTION") == 0)
            locale_load_from_ahf("STRING_COLLECTION");
        for (j = 0; j < (int)(sizeof k_probe / sizeof k_probe[0]); j++) {
            const char *got = locale_table_row("STRING_COLLECTION", k_probe[j].row);
            int in_table = 0;
            for (k = 0; k < PM_TEXT_SLOTS; k++)
                if (k_text_slots[k].tab == k_probe[j].tab
                    && k_text_slots[k].y == k_probe[j].y
                    && k_text_slots[k].row == k_probe[j].row) { in_table = 1; break; }
            fprintf(stderr, "[pause-test] Reiter %d y=%3d Zeile %3d -> %s%s\n",
                    k_probe[j].tab, k_probe[j].y, k_probe[j].row,
                    got ? got : "(nicht geladen)",
                    in_table ? "" : "   [NICHT in der Tabelle]");
            pm_chk(in_table, "die erwartete Zeilennummer steht in der Slot-Tabelle");
            if (got) {
                found++;
                if (!strcmp(got, k_probe[j].want)) hit++;
            }
        }
        if (found == 0) {
            /* Ohne geladene CSV misst der Arm nichts -- das muss gesagt
             * werden, nicht als bestandener Test durchgehen. */
            fprintf(stderr, "[pause-test] STRING_COLLECTION nicht geladen -- "
                    "der Textarm faellt aus\n");
        } else {
            pm_chk(hit == found, "jede geladene Zeile traegt den erwarteten Text");
        }
        {   /* (589) EIN Raster, bei jedem Seitenverhaeltnis. (586) und (587)
             * liessen zwei Einschraenkungen stehen, beide aus derselben
             * Wurzel: `ui_text_draw_now()` rechnet anisotrop und setzt die
             * Glyphen mit `vh/480`, das Menue zeichnet verhaeltnistreu mit
             * `min(vw/640, vh/480)`. Solange das Fenster breiter als 4:3
             * ist, faellt die Schriftgroesse nicht auf -- die AUSRICHTUNG
             * aber schon: die gemessene Breite kommt in Atlas-Einheiten,
             * die belegte Breite ist `breite * groesse`. Bei 1280x720 zog
             * die alte Rechnung 2.0 statt 1.5 ab, also ein Drittel zu viel.
             *
             * Gerechnet wird jetzt in Geraetepixeln mit `ui_text_draw_scaled()`.
             * Geprueft an drei Fenstern, darunter ein HOHES -- dort war die
             * Schrift vorher zu gross, und nur dort faellt es auf. */
            static const struct { int w, h; } k_win[] = {
                { 640, 480 }, { 1280, 720 }, { 480, 640 }
            };
            const float W = 100.0f;          /* eine gedachte Zeilenbreite */
            int q, badsc = 0, badmid = 0, differs = 0;
            for (q = 0; q < 3; q++) {
                float px, py, sc, mid, want, sx;
                float exp_sc = ((float)k_win[q].w / 640.0f < (float)k_win[q].h / 480.0f)
                               ? (float)k_win[q].w / 640.0f : (float)k_win[q].h / 480.0f;
                pause_menu_place_text(k_win[q].w, k_win[q].h, 356.0f, 140.0f,
                                      PM_ALIGN_C, W, &px, &py, &sc);
                if (sc < exp_sc - 0.001f || sc > exp_sc + 0.001f) badsc++;
                /* Die MITTE des gesetzten Laufs muss auf die Spalte fallen. */
                mid = px + W * sc * 0.5f;
                pause_menu_place_text(k_win[q].w, k_win[q].h, 356.0f, 140.0f,
                                      PM_ALIGN_L, 0.0f, &want, NULL, NULL);
                if (mid < want - 0.01f || mid > want + 0.01f) badmid++;
                /* Und der KONTROLLARM: die alte Rechnung verschob um
                 * `W/2 * vw/640` statt `W/2 * sc`. Wo die beiden gleich
                 * sind, belegt der Test nichts. */
                sx = (float)k_win[q].w / 640.0f;
                if (sx < sc - 0.001f || sx > sc + 0.001f) differs++;
                fprintf(stderr, "[pause-test] %4dx%-4d: groesse %.3f (vh/480 "
                        "waere %.3f), Mitte %.1f, Spalte %.1f\n",
                        k_win[q].w, k_win[q].h, sc,
                        (float)k_win[q].h / 480.0f, mid, want);
            }
            pm_chk(badsc == 0, "die Glyphengroesse ist min(vw/640, vh/480) -- "
                               "auch im hohen Fenster");
            pm_chk(badmid == 0, "die Mitte eines zentrierten Laufs faellt auf "
                                "seine Spalte, bei jedem Seitenverhaeltnis");
            pm_chk(differs > 0, "KONTROLLE: mindestens ein Fenster, in dem die "
                                "alte anisotrope Rechnung abweicht");
        }

        {   /* (588) Die vier Kopfzeilen. Der Reitertitel steht in JEDEM
             * Reiter an derselben Stelle -- MAP 92, DATA 92, ITEM 93,
             * STAT 92. Genau das behauptete die Tabelle vor (588) NICHT:
             * dort standen 524 und 540 fuer MAP und STAT, geborgt von den
             * Nachbarspalten, weil `anchor_x()` die Registerkette ueber
             * eine Aufrufgrenze hinweg zusammensetzen durfte. Ein falscher
             * Wert aus der Nachbarschaft sieht plausibel aus; eine
             * Gleichheit ueber alle vier Reiter tut es nicht mehr, sobald
             * einer davon abweicht. */
            int lo = 9999, hi = -9999, n = 0;
            for (k = 0; k < PM_TEXT_SLOTS; k++) {
                if (k_text_slots[k].y != 100 || !k_text_slots[k].anchored) continue;
                if (k_text_slots[k].x < 0) continue;
                if (k_text_slots[k].x > 150) continue;   /* die Unterreiter */
                n++;
                if (k_text_slots[k].x < lo) lo = k_text_slots[k].x;
                if (k_text_slots[k].x > hi) hi = k_text_slots[k].x;
            }
            fprintf(stderr, "[pause-test] Reitertitel y=100: %d Zeilen, "
                    "x von %d bis %d\n", n, lo, hi);
            pm_chk(n == 4, "jeder der vier Reiter hat seinen Titel");
            pm_chk(hi - lo <= 1, "und alle vier stehen an derselben Stelle");
        }

        {   /* (588) FLIESSSATZ: `x = anker + 300 + breite(etikett) + 5`.
             * Vier Stellen, alle im DATA-Reiter, alle Optionswerte hinter
             * ihrem Etikett (`VIBRATION   on off`). */
            int nf = 0, bad = 0;
            for (k = 0; k < PM_TEXT_SLOTS; k++) {
                int f = k_text_slots[k].flow_from;
                if (f < 0) continue;
                nf++;
                if (f == k || f < 0 || f >= PM_TEXT_SLOTS) { bad++; continue; }
                if (k_text_slots[f].flow_from >= 0) bad++;      /* keine Kette */
                if (k_text_slots[f].tab != k_text_slots[k].tab) bad++;
                if (k_text_slots[f].y   != k_text_slots[k].y)   bad++;
                if (k_text_slots[f].x   != 300)                 bad++;
            }
            fprintf(stderr, "[pause-test] Fliesssatz: %d Stellen, %d fehlerhaft\n",
                    nf, bad);
            pm_chk(nf == 4, "vier Optionswerte haengen an ihrem Etikett");
            pm_chk(bad == 0, "jeder Verweis zeigt auf ein Etikett bei x=300 "
                             "in derselben Zeile desselben Reiters");
            {   /* Und der Versatz muss WIRKEN: waere die Breite 0, saessen
                 * Etikett und Wert 5 Pixel auseinander. */
                int moved = 0;
                for (k = 0; k < PM_TEXT_SLOTS; k++) {
                    int f = k_text_slots[k].flow_from;
                    const char *lt;
                    if (f < 0) continue;
                    lt = locale_table_row("STRING_COLLECTION", k_text_slots[f].row);
                    if (lt && pause_menu_text_width(k_text_slots[f].font, lt) > 1.0f)
                        moved++;
                }
                fprintf(stderr, "[pause-test] Fliesssatz mit gemessener "
                        "Etikettbreite: %d von %d\n", moved, nf);
            }
        }

        {   /* (587) Die AUSRICHTUNG. (586) fragte, ob das ROM eine gemessene
             * Zeile zentriert oder umbricht, und liess die Frage mit einer
             * Zahl offen: eine 60-Zeichen-Zeile bei x=320, die bis DC-x 775
             * lief -- 135 Pixel ueber den rechten Rand hinaus.
             *
             * Die Antwort steht in der Wahl des Zeichners (siehe die Doku
             * ueber `k_text_slots`): 320 ist nicht der ANFANG der Zeile,
             * sondern ihre MITTE. Damit ist auch (586)s eigener Befund
             * berichtigt -- "die Textbaender beginnen bei 356,0 und 540,0,
             * auf die Nachkommastelle" mass die Uebereinstimmung zweier
             * Seiten, denen BEIDEN dieselbe Spalte fehlte.
             *
             * Zwei Arme, und der Kontrollarm MUSS ausloesen: mit der
             * Ausrichtung darf keine Zeile ueber den Rand laufen, ohne sie
             * mindestens eine. Ein Test, dessen Kontrolle nicht feuert,
             * belegt nur, dass beide Rechnungen gleich sind. Gerechnet wird
             * im Bezugsraster 640x480, wo DC- und Textraster zusammenfallen
             * (bei anderen Fenstergroessen tun sie das nicht, siehe (586)). */
            int over_aligned = 0, over_left = 0, worst = 0;
            const char *worst_t = "";
            int nL = 0, nC = 0, nR = 0;
            for (k = 0; k < PM_TEXT_SLOTS; k++) {
                switch (k_text_slots[k].align) {
                case PM_ALIGN_L: nL++; break;
                case PM_ALIGN_C: nC++; break;
                default:         nR++; break;
                }
            }
            fprintf(stderr, "[pause-test] Ausrichtung: links %d, zentriert %d, "
                    "rechts %d\n", nL, nC, nR);
            pm_chk(nL > 0 && nC > 0 && nR > 0,
                   "alle drei Ausrichtungen kommen vor -- die Zeichnerwahl "
                   "traegt wirklich Information");
            for (k = 0; k < PM_TEXT_SLOTS; k++) {
                const char *tt;
                float wpx;
                int x0, left, right;
                if (k_text_slots[k].row < 0) continue;
                tt = locale_table_row("STRING_COLLECTION", k_text_slots[k].row);
                if (!tt) continue;
                wpx = pause_menu_text_width(k_text_slots[k].font, tt);
                x0  = (k_text_slots[k].x >= 0 ? k_text_slots[k].x : 320);
                left = x0 - (k_text_slots[k].align == PM_ALIGN_C ? (int)(wpx * 0.5f)
                           : k_text_slots[k].align == PM_ALIGN_R ? (int)wpx : 0);
                right = left + (int)wpx;
                if (right > 640 || left < 0) over_aligned++;
                if (x0 + (int)wpx > 640) {
                    over_left++;
                    if (x0 + (int)wpx > worst) { worst = x0 + (int)wpx; worst_t = tt; }
                }
            }
            fprintf(stderr, "[pause-test] ueber den Rand: mit Ausrichtung %d, "
                    "linksbuendig %d (schlimmste bis x=%d: '%s')\n",
                    over_aligned, over_left, worst, worst_t);
            pm_chk(over_left > 0, "KONTROLLE: linksbuendig laeuft mindestens "
                                  "eine Zeile ueber den Rand");
            pm_chk(over_aligned == 0, "mit der ROM-Ausrichtung bleibt jede "
                                      "Zeile im Bild");
        }

        /* Und die Bilanz: wie viele Slots haben ueberhaupt eine Quelle? */
        {
            int with = 0;
            for (k = 0; k < PM_TEXT_SLOTS; k++) if (k_text_slots[k].row >= 0) with++;
            fprintf(stderr, "[pause-test] Slots mit CSV-Zeile: %d von %d\n",
                    with, PM_TEXT_SLOTS);
            pm_chk(with * 2 > PM_TEXT_SLOTS, "mehr als die Haelfte der Slots hat eine Quelle");
        }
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
            /* (579) Texturen. Ohne sie war das ganze Menue eine Reihe
             * einfarbig weisser Rechtecke -- und die drei Runden (575)-(578)
             * konnten im Bild nichts messen, gleich wie richtig der Rest war.
             * Der Test haelt die Zahl fest, damit ein stiller Rueckfall auf
             * "keine Textur gefunden" nicht als "sieht halt so aus" durchgeht. */
            {
                int k, tex = 0, surf = 0;
                for (k = 0; k < g_model_count; k++) {
                    tex  += g_model_tex[k];
                    surf += g_model[k] ? g_model[k]->surface_count : 0;
                }
                /* (580) Die Luecke ist GEKLAERT, nicht offen: von den 32
                 * Oberflaechen ohne Textur tragen 31 eine eigene Farbe
                 * (Petrol ff0f494e, Tuerkis ff198296, Schwarz, Hellblau) --
                 * es sind die Farbflaechen des Menues, kein Ladefehler.
                 * Und `nofile` ist NULL: jeder Name, der da ist, findet
                 * seine Datei. Der Test haelt genau diese Trennung fest. */
                int nn = 0, nnc = 0, r, q2;
                for (r = 0; r < g_model_count; r++) {
                    AOBModel *mm = g_model[r];
                    if (!mm) continue;
                    for (q2 = 0; q2 < mm->surface_count; q2++) {
                        if (mm->surf_texture[q2][0] != '\0') continue;
                        nn++;
                        if (mm->surf_argb[q2] != 0xffffffffu) nnc++;
                    }
                }
                fprintf(stderr, "[pause-test] Texturen: %d von %d Oberflaechen; "
                        "%d ohne Namen (davon %d mit eigener Farbe), %d ohne Datei\n",
                        tex, surf, nn, nnc, g_pm_tex_nofile);
                pm_chk(tex >= 40, "mindestens 40 Oberflaechen finden ihre Textur");
                pm_chk(g_pm_tex_nofile == 0,
                       "kein Texturname bleibt ohne Datei -- sonst ist es ein Archivproblem");
                pm_chk(nn > 0 && nnc * 10 >= nn * 9,
                       "die Flaechen ohne Textur sind Farbflaechen, keine Luecke");
            }

            /* (578) Die Unterobjekte der Lizenztafel stehen an ihren
             * Plaetzen. Geprueft wird die GEOMETRIE, nicht das Bild: die
             * Tafel ist ein weisses deckendes Rechteck, in dem neun weisse
             * Teile liegen -- ein Bildvergleich kann hier nichts sehen,
             * gleich wie richtig die Plaetze sind. Die vier Sterne muessen
             * eine Reihe bilden: gleiche Hoehe, gleichmaessiger Abstand. */
            {
                int mi = g_widget_model[PM_WIDGET_STAT_LICENSE];
                AOBModel *m = (mi >= 0) ? g_model[mi] : NULL;
                if (m && m->surface_count == PM_LICENCE_SURFACES) {
                    float sxv[4], szv[4];
                    int j, ok = 1;
                    for (j = 0; j < 4; j++) {
                        int bo = m->surf_bone[5 + j];
                        int bn = (bo >= 0 && bo < AOB_MAX_BONE_SLOTS)
                                 ? m->slot_to_node[bo] : -1;
                        if (bn < 0 || bn >= m->node_count) { ok = 0; break; }
                        sxv[j] = m->nodes[bn].local_matrix[3];
                        szv[j] = m->nodes[bn].local_matrix[11];
                    }
                    pm_chk(ok, "jede Sternflaeche findet ihren Knoten");
                    if (ok) {
                        float d1 = sxv[0] - sxv[1], d2 = sxv[1] - sxv[2], d3 = sxv[2] - sxv[3];
                        fprintf(stderr, "[pause-test] Sterne x %.1f %.1f %.1f %.1f "
                                "(Abstaende %.1f %.1f %.1f), z %.1f %.1f %.1f %.1f\n",
                                sxv[0], sxv[1], sxv[2], sxv[3], d1, d2, d3,
                                szv[0], szv[1], szv[2], szv[3]);
                        pm_chk(d1 > 10.0f && d2 > 10.0f && d3 > 10.0f,
                               "die vier Sterne stehen nebeneinander, nicht aufeinander");
                        pm_chk(fabsf(d1 - d2) < 1.0f && fabsf(d2 - d3) < 1.0f,
                               "die Sternabstaende sind gleichmaessig");
                        for (j = 1; j < 4; j++)
                            pm_chk(fabsf(szv[j] - szv[0]) < 1.0f,
                                   "alle vier Sterne stehen auf derselben Hoehe");
                        /* Und der Gegenpol: die Rangzeichen liegen
                         * AUFEINANDER -- sie schliessen sich aus. */
                        {
                            int bo = m->surf_bone[1], bo2 = m->surf_bone[4];
                            int bn = m->slot_to_node[bo], bn2 = m->slot_to_node[bo2];
                            if (bn >= 0 && bn2 >= 0) {
                                float dx = m->nodes[bn].local_matrix[3]
                                         - m->nodes[bn2].local_matrix[3];
                                fprintf(stderr, "[pause-test] Rangzeichen c gegen aa: "
                                        "dx %.2f\n", dx);
                                pm_chk(fabsf(dx) < 5.0f,
                                       "die Rangzeichen liegen am selben Ort");
                            }
                        }
                    }
                }
            }
        }
    }
    pause_menu_reset();

    fprintf(stderr, "[pause-test] %s (%d Abweichungen)\n",
            g_pm_fail ? "FEHLER" : "in Ordnung", g_pm_fail);
}
