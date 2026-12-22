#include "menu_options.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asb_level.h"
#include "hud_radar.h"
#include "positional_audio.h"
#include "rumble.h"
#include "kamui2.h"
#include "locale.h"
#include "pause_menu.h"
#include "ui_text.h"

#define MO_DIM     0xff454545u
#define MO_NORMAL  0xff828282u
#define MO_CURSOR  0xffffffffu

/* Die Zeilen, genau wie im ROM-Zweig. `row_a`/`row_b` sind Zeilennummern
 * in String_Collection.csv, hergeleitet aus den Zeigern:
 * `(0x8c2e3014 - 0x8c2e2f0c) / 4 = 66` und so fort. */
static const struct { short y, label, a, b; } k_rows[MO_ROWS] = {
    { 0xd2,  67,  66,  65 },   /* AUDIO      stereo / mono     */
    { 0xf0,  70,  69,  68 },   /* VIBRATION  on     / off      */
    { 0x10e, 114, 69,  68 },   /* SUBTITLE   on     / off      */
    { 300,   30,  31,  32 },   /* RADAR      rotating / static */
};

/* Die Untertitelzeile haengt an einer echten Flagge: `FUN_8c07100c(0xbd, 9)`.
 * AUDIO (`FUN_8c0d7514`) wirkt seit (1163) ueber pos_audio_set_mono, RADAR
 * (`FUN_8c0b2526`) seit (1161) ueber hud_radar_set_static. VIBRATION
 * (`FUN_8c115560`) seit (1164) ueber rumble_set_enabled (SDL-Rumpeln). */
#define MO_SUBTITLE_BANK 0xbd
#define MO_SUBTITLE_BIT  9

static unsigned char g_val[MO_ROWS] = { 1, 1, 1, 1 };
static int g_cursor;

/* (682) The values persist in headhunter.cfg (the DC's H_HUNTER_SYS).
 * Read on first use, written on every change. */
static int *cfg_slot(int row)
{
    switch (row) {
    case MO_AUDIO:     return &g_config.opt_audio;
    case MO_VIBRATION: return &g_config.opt_vibration;
    case MO_SUBTITLE:  return &g_config.opt_subtitle;
    case MO_RADAR:     return &g_config.opt_radar;
    default:           return NULL;
    }
}

static void menu_options_load(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    for (int r = 0; r < MO_ROWS; r++) {
        int *c = cfg_slot(r);
        if (!c) continue;
        g_val[r] = *c ? 1 : 0;
        if (r == MO_SUBTITLE) {
            asb_cond_flag_write(MO_SUBTITLE_BANK, MO_SUBTITLE_BIT, g_val[r]);
            ui_text_set_subtitles_enabled(g_val[r]);
        } else if (r == MO_RADAR) hud_radar_set_static(!g_val[r]);   /* (1161) */
        else if (r == MO_AUDIO) pos_audio_set_mono(!g_val[r]);        /* (1163) */
        else if (r == MO_VIBRATION) rumble_set_enabled(g_val[r]);     /* (1164) */
    }
}

int menu_options_value(int row)
{
    if (row < 0 || row >= MO_ROWS) return 0;
    menu_options_load();
    if (row == MO_SUBTITLE)
        return asb_cond_flag_query(MO_SUBTITLE_BANK, MO_SUBTITLE_BIT) ? 1 : 0;
    return g_val[row];
}

void menu_options_set_value(int row, int on)
{
    if (row < 0 || row >= MO_ROWS) return;
    menu_options_load();
    g_val[row] = on ? 1 : 0;
    { int *c = cfg_slot(row); if (c) *c = g_val[row]; }
    /* Die Wirkung, nicht nur die Anzeige. Ohne sie waere die Seite ein
     * Bild von Optionen. */
    if (row == MO_SUBTITLE) {
        asb_cond_flag_write(MO_SUBTITLE_BANK, MO_SUBTITLE_BIT, on ? 1 : 0);
        ui_text_set_subtitles_enabled(on ? 1 : 0);
    } else if (row == MO_VIBRATION) {
        rumble_set_enabled(on);              /* (1164) FUN_8c115574 */
    } else if (row == MO_AUDIO) {
        /* (1163) FUN_8c0d74da -> FUN_8c02e0c8: 1 = stereo
         * (_acSystemSetStereoOrMono(0)), 0 = mono. */
        pos_audio_set_mono(on ? 0 : 1);
    } else if (row == MO_RADAR) {
        /* (1161) ROM 0x8c0891f2..0x8c08920a: the row toggles G_8c25bfb4
         * through 0x8c0b2510 -- 0 = "rotating" (camera-up), 1 = "static"
         * (north-up). It used to call hud_radar_set_mode(), and mode 0
         * HIDES the radar: "static" switched the radar off. */
        hud_radar_set_static(on ? 0 : 1);
    }
}

int menu_options_cursor(void) { return g_cursor; }

void menu_options_move(int dir)
{
    g_cursor += dir;
    if (g_cursor < 0) g_cursor = 0;
    if (g_cursor >= MO_ROWS) g_cursor = MO_ROWS - 1;
}

/* (1802) 0x8c088fec..0x8c089026 / 0x8c0890a8..0x8c0890e2: one row up or
 * down with wrap (-1 -> 3, 4 -> 0); landing on row 1 (VIBRATION) without a
 * Jump Pack (FUN_8c115584() == 0) steps once more.  HH_OPT_VIB_SKIP_OLD=1 =
 * the row is always reachable. */
void menu_options_step(int dir)
{
    g_cursor += dir < 0 ? -1 : 1;
    if (!getenv("HH_OPT_VIB_SKIP_OLD") && !rumble_present() && g_cursor == 1) g_cursor += dir < 0 ? -1 : 1;
    if (g_cursor < 0) g_cursor = MO_ROWS - 1;
    if (g_cursor >= MO_ROWS) g_cursor = 0;
}

void menu_options_toggle(void)
{
    menu_options_set_value(g_cursor, !menu_options_value(g_cursor));
}

unsigned int menu_options_colour(int row, int part)
{
    int on;
    if (row < 0 || row >= MO_ROWS) return MO_NORMAL;
    on = menu_options_value(row);
    /* (1802) 0x8c086f20..0x8c086f30: without a Jump Pack the VIBRATION
     * row's three colours (label, on, off) are all ff454545. */
    if (row == 1 && !getenv("HH_OPT_VIB_SKIP_OLD") && !rumble_present()) return MO_DIM;
    if (part == 0) return (row == g_cursor) ? MO_CURSOR : MO_NORMAL;
    /* Der GUELTIGE Wert bleibt hell, der andere wird gedimmt -- im ROM
     * steht es andersherum formuliert (es setzt ff454545 auf den, der
     * NICHT gilt), aber es ist dieselbe Regel. */
    if (part == 1) return on  ? MO_NORMAL : MO_DIM;
    return on ? MO_DIM : MO_NORMAL;
}

int menu_options_row_y(int row)
{
    return (row >= 0 && row < MO_ROWS) ? k_rows[row].y : -1;
}

static const char *mo_text(int csv_row)
{
    const char *t = locale_table_row("STRING_COLLECTION", csv_row);
    return t ? t : "";
}

int menu_options_draw(float anchor)
{
    int r, drawn = 0;
    for (r = 0; r < MO_ROWS; r++) {
        const char *lab = mo_text(k_rows[r].label);
        const char *va  = mo_text(k_rows[r].a);
        const char *vb  = mo_text(k_rows[r].b);
        float y = (float)k_rows[r].y;
        float wa;
        int vw = 640, vh = 480;
        float px, py, sc;

        if (!lab[0] && !va[0]) continue;
        kmyGetDisplayRegionSize(&vw, &vh);

        pause_menu_place_text(vw, vh, anchor + 100.0f, y, 0, 0.0f, &px, &py, &sc);
        ui_text_draw_scaled("font_estile", px, py, sc,
                            menu_options_colour(r, 0), lab);
        pause_menu_place_text(vw, vh, anchor + 300.0f, y, 0, 0.0f, &px, &py, &sc);
        ui_text_draw_scaled("font_estile", px, py, sc,
                            menu_options_colour(r, 1), va);
        /* FLIESSSATZ: `x = anker + breite(wertA) + 0x131`. Die 0x12c
         * stehen im Befehlsstrom, die restlichen 5 im gespeicherten
         * Zwischenwert -- (588). */
        wa = pause_menu_text_width("font_estile", va);
        pause_menu_place_text(vw, vh, anchor + wa + 5.0f + 300.0f, y, 0, 0.0f,
                              &px, &py, &sc);
        ui_text_draw_scaled("font_estile", px, py, sc,
                            menu_options_colour(r, 2), vb);
        drawn += 3;
    }
    return drawn;
}

/* ------------------------------------------------------------------ */

#define mchk(cond, what) do { \
        if (!(cond)) { fprintf(stderr, "[opt-test] FEHLER: %s\n", (what)); fails++; } \
    } while (0)

void menu_options_selftest(void)
{
    int fails = 0, r;

    if (!getenv("HH_OPTIONS_TEST")) return;

    if (locale_table_row_count("STRING_COLLECTION") <= 0)
        locale_load_from_ahf("STRING_COLLECTION");

    {   /* Die vier Zeilen NAMENTLICH. Eine um eins verschobene
         * CSV-Zuordnung liefert sonst weiter gueltige Woerter -- dieselbe
         * Falle wie bei den Reitertexten (585) und den Beschriftungen
         * (593). Besonders die vierte: "RADAR" war zu raten verlockend
         * ("Karte"), und geraten haette man es nie bemerkt. */
        static const char *k_want[MO_ROWS][3] = {
            { "AUDIO",     "stereo",   "mono"   },
            { "VIBRATION", "on",       "off"    },
            { "SUBTITLE",  "on",       "off"    },
            { "RADAR",     "rotating", "static" },
        };
        /* (1804) The same four rows in the German STRING_COLLECTION (the
         * test configs run German); a shifted row still fails both. */
        static const char *k_want_de[MO_ROWS][3] = {
            { "AUDIO",      "stereo",    "mono"     },
            { "VIBRATION",  "an",        "aus"      },
            { "UNTERTITEL", "an",        "aus"      },
            { "RADAR",      "rotierend", "statisch" },
        };
        int hit = 0, have = 0;
        for (r = 0; r < MO_ROWS; r++) {
            const char *t[3];
            int k;
            t[0] = mo_text(k_rows[r].label);
            t[1] = mo_text(k_rows[r].a);
            t[2] = mo_text(k_rows[r].b);
            for (k = 0; k < 3; k++) {
                if (!t[k][0]) continue;
                have++;
                if (!strcmp(t[k], k_want[r][k]) || !strcmp(t[k], k_want_de[r][k])) hit++;
                else fprintf(stderr, "[opt-test] Zeile %d Teil %d: '%s' statt "
                             "'%s'\n", r, k, t[k], k_want[r][k]);
            }
        }
        fprintf(stderr, "[opt-test] Texte: %d von %d namentlich richtig\n",
                hit, have);
        if (have == 0)
            fprintf(stderr, "[opt-test] STRING_COLLECTION nicht geladen -- "
                    "der Textarm faellt aus\n");
        else mchk(hit == have, "alle zwoelf Texte stimmen namentlich");
    }

    {   /* y-Werte gegen den ROM-Zweig. */
        static const int k_y[MO_ROWS] = { 0xd2, 0xf0, 0x10e, 300 };
        int ok = 1;
        for (r = 0; r < MO_ROWS; r++)
            if (menu_options_row_y(r) != k_y[r]) ok = 0;
        fprintf(stderr, "[opt-test] Zeilen y: %d %d %d %d\n",
                menu_options_row_y(0), menu_options_row_y(1),
                menu_options_row_y(2), menu_options_row_y(3));
        mchk(ok, "210, 240, 270, 300 -- die vier Hoehen aus FUN_8c0866a4");
    }

    {   /* Die Farbregel: der gueltige Wert hell, der andere gedimmt, und
         * genau eine Zeile traegt das weisse Etikett. */
        int save_cur = g_cursor, bad = 0, white = 0;
        g_cursor = 2;
        for (r = 0; r < MO_ROWS; r++) {
            unsigned int a = menu_options_colour(r, 1);
            unsigned int b = menu_options_colour(r, 2);
            if (menu_options_colour(r, 0) == MO_CURSOR) white++;
            if (r == 1 && !getenv("HH_OPT_VIB_SKIP_OLD") && !rumble_present()) {   /* (1802) all dim */
                if (a != MO_DIM || b != MO_DIM || menu_options_colour(r, 0) != MO_DIM) bad++;
                continue;
            }
            if (a == b) bad++;                       /* nie beide gleich */
            if (menu_options_value(r) && a != MO_NORMAL) bad++;
            if (!menu_options_value(r) && b != MO_NORMAL) bad++;
        }
        fprintf(stderr, "[opt-test] Farben: %d weisse Etiketten, %d Fehler\n",
                white, bad);
        mchk(white == 1, "genau eine Zeile traegt den Cursor");
        mchk(bad == 0, "immer genau ein Wert hell, einer gedimmt");
        g_cursor = save_cur;
    }

    {   /* Und der Arm, der WIRKEN muss: die Untertitelzeile schaltet die
         * Untertitel wirklich ab. Ohne diesen Arm belegt der Test nur,
         * dass eine Zahl im Modul umspringt. */
        int before = ui_text_subtitles_enabled();
        int save = menu_options_value(MO_SUBTITLE);
        menu_options_set_value(MO_SUBTITLE, 0);
        mchk(ui_text_subtitles_enabled() == 0 &&
             menu_options_value(MO_SUBTITLE) == 0,
             "SUBTITLE=off schaltet die Untertitel wirklich ab");
        menu_options_set_value(MO_SUBTITLE, 1);
        mchk(ui_text_subtitles_enabled() == 1 &&
             menu_options_value(MO_SUBTITLE) == 1,
             "und wieder ein -- die Flagge 0xbd/9 traegt den Zustand");
        fprintf(stderr, "[opt-test] Untertitel vorher %d, nach aus/ein %d\n",
                before, ui_text_subtitles_enabled());
        menu_options_set_value(MO_SUBTITLE, save);
        ui_text_set_subtitles_enabled(before);
    }

    {   /* Cursor: bewegt sich, bleibt aber in 0..3 stehen. */
        int save_cur = g_cursor;
        g_cursor = 0;
        menu_options_move(-1);
        mchk(g_cursor == 0, "der Cursor laeuft oben nicht hinaus");
        menu_options_move(1); menu_options_move(1);
        menu_options_move(1); menu_options_move(1);
        mchk(g_cursor == MO_ROWS - 1, "und unten auch nicht");
        {   /* (1802) the pad's step: wrap, row 1 only with a Jump Pack */
            int seq[8], n = 0, pres = rumble_present();
            g_cursor = 0;
            for (int k = 0; k < 4; k++) { menu_options_step(1); seq[n++] = g_cursor; }
            for (int k = 0; k < 4; k++) { menu_options_step(-1); seq[n++] = g_cursor; }
            fprintf(stderr, "[options-test] Ruettelmodul %d: runter %d %d %d %d, hoch %d %d %d %d\n", pres,
                    seq[0], seq[1], seq[2], seq[3], seq[4], seq[5], seq[6], seq[7]);
            if (!getenv("HH_OPT_VIB_SKIP_OLD"))
                mchk(pres ? (seq[0] == 1 && seq[3] == 0 && seq[4] == 3 && seq[6] == 1) : (seq[0] == 2 && seq[2] == 0 && seq[3] == 2 && seq[4] == 0 && seq[5] == 3 && seq[7] == 0),
                     "Schritt mit Umlauf, VIBRATION nur mit Ruettelmodul");
        }
        g_cursor = save_cur;
    }

    fprintf(stderr, "[opt-test] %s (%d Abweichungen)\n",
            fails ? "FEHLGESCHLAGEN" : "in Ordnung", fails);
}
