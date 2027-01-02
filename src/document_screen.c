#include "document_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "document_db.h"
#include "kamui2.h"
#include "locale.h"
#include "config.h"
#include "paths.h"
#include "pause_menu.h"
#include "txt_layout.h"
#include "txt_loader.h"
#include "ui_text.h"
#include "game_state.h"
#include <SDL2/SDL.h>

#define DS_LIST_BOX   0xa2     /* der Kasten, in dem zentriert wird */
#define DS_LIST_DX    0x38
#define DS_LIST_DY    0xb0
#define DS_ROW_H      0x14
/* SECHS Zeilen, nicht sieben, und die Auswahl sitzt NICHT in der Mitte.
 * `FUN_8c11bba8` hat zwei Schleifen zu je drei Durchgaengen:
 *
 *   abwaerts (ab der Auswahl):  y = (i + 3) * 0x14 + basis + 0xb0   i=0..5
 *   aufwaerts (davor):          y = (2 - i) * 0x14 + basis + 0xb0   i=0,1,2
 *
 * Das ergibt 176, 196, 216 ueber und 236 .. 336 ab der Auswahl -- also
 * DREI darueber, die Auswahl, FUENF darunter ((1830): `mov #6, r2` bei
 * 0x8c11bdda; vorher war die 3 der zweiten Schleife fuer beide genommen). Beide Schleifen fallen unter
 * eine Formel, wenn man in Abstaenden zur Auswahl rechnet:
 *
 *   y = (versatz + 3) * 0x14 + 0xb0,   versatz in [-3, +5]
 *
 * Der erste Nachbau nahm sieben symmetrische Zeilen an. Die Symmetrie war
 * meine Erwartung, nicht die des ROMs. */
#define DS_ROW_UP     3
#define DS_ROW_DOWN   5
#define DS_TEXT_Y     0x98
#define DS_TEXT_R     0x23a    /* RECHTER RAND */
#define DS_TEXT_B     0x160
#define DS_CURSOR_ARGB 0xffff6e00u

static int g_sel = -1;
static int g_page;
static TxtDocument g_doc;
static int g_doc_ok;
static int g_doc_for = -1;

/* Die Zeilenhoehe eines Listenplatzes, als reine Rechnung -- damit der
 * Selbsttest die sechs Werte gegen das ROM nachrechnen kann, ohne zu
 * zeichnen. `versatz` ist der Abstand zur Auswahl, -3..+5. */
int document_screen_row_y(int versatz)
{
    if (versatz < -DS_ROW_UP || versatz > DS_ROW_DOWN) return -1;
    return (versatz + DS_ROW_UP) * DS_ROW_H + DS_LIST_DY;
}

/* (1812) FUN_8c11bba8's colours and font (FUN_8c119900 passes font_small,
 * 0xffa0c8e0 for headings and 0xffd2d2d2 for documents).  A NEW document
 * (flag 8) is orange -- 0xffff8000 from the cursor down, 0xffff6e00 above
 * it -- and the cursor row is white unless it is new.  HH_DOCLIST_OLD=1 =
 * font_menu, cursor orange, the rest white. */
static int ds_list_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_DOCLIST_OLD"); v = e && e[0] == '1'; }
    return v;
}

static unsigned ds_list_argb(int id, int versatz)
{
    int f = document_flags(id);
    if (ds_list_old()) return versatz == 0 ? DS_CURSOR_ARGB : 0xffffffffu;
    unsigned c = (f & DOCDB_SEPARATOR) ? 0xffa0c8e0u : 0xffd2d2d2u;
    if (f & DOCDB_NEW) c = versatz >= 0 ? 0xffff8000u : 0xffff6e00u;
    else if (versatz == 0) c = 0xffffffffu;
    return c;
}

static float ds_measure(const char *s, void *ud)
{
    (void)ud;
    return ui_text_measure("font_menu", s);
}

/* SICHTBAR in der Liste ist mehr als WAEHLBAR. `FUN_8c11bba8` zeichnet
 * eine Zeile, wenn sie ein Trenner ODER freigeschaltet-sichtbar ist
 * (`if (bVar6 || (flags & 4) != 0)`) -- die Abschnittsueberschriften
 * stehen also mit in der Liste, nur der Cursor haelt nicht auf ihnen.
 *
 * Der erste Nachbau warf die Trenner ganz heraus. Sichtbar wurde es an
 * einer Zahl: das erste Bild zeichnete drei Listenzeilen statt der
 * moeglichen sechs, weil ueber dem ersten Dokument nur die Ueberschrift
 * "Documents" steht -- und die gab es fuer meine Liste nicht. */
static int ds_listed(int id)
{
    int f = document_flags(id);
    if (f < 0) return 0;
    if (f & DOCDB_SEPARATOR) return 1;
    return (f & DOCDB_VISIBLE) != 0 && document_name(id) != NULL;
}

static int ds_selectable(int id)
{
    /* Ein Trenner ist keine Auswahl, und was nicht sichtbar ist, steht
     * gar nicht in der Liste. `document_is_visible()` bildet dabei die
     * ROM-Regel ab: eine Ueberschrift erscheint erst, wenn darunter etwas
     * freigeschaltet ist. */
    int f = document_flags(id);
    if (f < 0 || (f & DOCDB_SEPARATOR)) return 0;
    return (f & DOCDB_VISIBLE) != 0 && document_name(id) != NULL;
}

void document_screen_reset(void)
{
    int i;
    g_sel = -1;
    g_page = 0;
    if (g_doc_ok) { txt_doc_free(&g_doc); g_doc_ok = 0; }
    g_doc_for = -1;
    for (i = 0; i < DOCDB_MAX_ARG; i++)
        if (ds_selectable(i)) { g_sel = i; break; }
}

int document_screen_selected(void) { return g_sel; }

int document_screen_move(int dir)
{
    int i;
    if (g_sel < 0) document_screen_reset();
    if (g_sel < 0 || dir == 0) return g_sel;
    for (i = g_sel + (dir > 0 ? 1 : -1); i >= 0 && i < DOCDB_MAX_ARG;
         i += (dir > 0 ? 1 : -1))
        if (ds_selectable(i)) { g_sel = i; g_page = 0; break; }
    return g_sel;
}

/* Der Text des gewaehlten Satzes, bei Bedarf geladen. Zwei Quellen wie
 * ueberall: Archiv, dann ausgepackter Baum; Sprache, dann Englisch. */
static const TxtDocument *ds_doc(void)
{
    char stem[128];
    const char *nm;
    size_t l;
    int lang, attempt;

    if (g_doc_for == g_sel) return g_doc_ok ? &g_doc : NULL;
    if (g_doc_ok) { txt_doc_free(&g_doc); g_doc_ok = 0; }
    g_doc_for = g_sel;
    nm = document_name(g_sel);
    if (!nm) return NULL;

    snprintf(stem, sizeof stem, "%s", nm);
    l = strlen(stem);
    if (l > 4 && strcasecmp(stem + l - 4, ".txt") == 0) stem[l - 4] = '\0';
    /* Der Name im ROM ist gemischt geschrieben, der Archiveintrag gross.
     * Auf der DC egal, auf diesem Dateisystem nicht -- (592). */
    for (l = 0; stem[l]; l++)
        if (stem[l] >= 'a' && stem[l] <= 'z') stem[l] -= 32;

    lang = g_config.language;
    if (lang < 0 || lang > 4) lang = 0;
    for (attempt = 0; attempt < 2 && !g_doc_ok; attempt++) {
        static const char *dir[5] = { "ENGLISH","GERMAN","FRENCH","SPANISH","ITALIAN" };
        const char *ld = dir[attempt == 0 ? lang : 0];
        int root;
        /* Nur der ausgepackte Baum. Die Dokumente liegen in HIGHPOLY.AHF,
         * also NICHT in dem Archiv, das waehrend eines Levels offen ist --
         * eine Archivsuche faende sie im Spiel nie. Dieselbe Grenze, die
         * `locale.c` mit seinem Plattenrueckfall umgeht. */
        for (root = 0; root < paths_asset_root_count() && !g_doc_ok; root++) {
            char path[512];
            snprintf(path, sizeof path, "%s/HIGHPOLY/LOCALE/%s/%s.TXT",
                     paths_asset_root(root), ld, stem);
            memset(&g_doc, 0, sizeof g_doc);
            g_doc_ok = txt_doc_parse_file(&g_doc, path);
        }
    }
    return g_doc_ok ? &g_doc : NULL;
}

static int ds_lines_per_page(void)
{
    float lh = ui_text_line_height("font_menu");
    int n;
    if (lh <= 0.0f) return 0;
    n = (int)((DS_TEXT_B - DS_TEXT_Y) / lh);
    return n < 1 ? 1 : n;
}

static float ds_box_w(void)
{
    /* 340 statt 250, wenn ein Bild danebensteht -- nur die zwei Dossiers. */
    int a = document_asset_index(g_sel);
    return (float)(DS_TEXT_R - (a >= 0 ? 340 : 250));
}

int document_screen_page_count(void)
{
    const TxtDocument *d = ds_doc();
    int per = ds_lines_per_page(), p, total = 0;
    if (!d || per <= 0) return 0;
    for (p = 0; p < d->page_count; p++) {
        TxtDocLayout inf;
        int need;
        if (!txt_doc_layout(d, p, ds_box_w(), 0, ds_measure, NULL, NULL, 0, &inf))
            continue;
        need = (inf.lines + per - 1) / per;
        total += need < 1 ? 1 : need;
    }
    return total;
}

int document_screen_page_index(void) { return g_page; }

void document_screen_page(int dir)
{
    int n = document_screen_page_count();
    if (n <= 0) { g_page = 0; return; }
    g_page += dir;
    if (g_page < 0) g_page = 0;
    if (g_page >= n) g_page = n - 1;
}

/* Nur die Liste, mit Ursprung. `FUN_8c119900` setzt genau diese beiden
 * Werte, und zwar VERSCHIEDEN je nachdem, von wo aus gezeichnet wird:
 *
 *     Spielmodus 2 (Pausenmenue):  DAT_8c15265c = anker + 4, DAT_8c152660 = 3
 *     sonst        (VR-Menue):     beide 0, plus zwei Ueberschriften
 *
 * Es ist also EIN Listenzeichner fuer zwei Bildschirme, nur verschoben --
 * kein zweiter Nachbau noetig. */
/* (1829) What FUN_8c119900 / FUN_8c11bba8 put behind the list in the pause
 * menu (game mode 2): the scroll arrows, up only with the cursor past row 3,
 * down only with more than 6 rows left, and behind every HEADING the plate
 * LEILA_DATA_CAPTION_BG (behind a document LEILA_DATA_FILE_BG only while
 * DAT_8c15265c == 0, i.e. in the VR menu).  Places in units from the centre;
 * the ROM shifts them by 4 with the anchor at rest (0x8c1199e0,
 * 0x8c11bbe8).  HH_DOCTILE_OLD=1 = alt (none). */
static int g_tiles; static float g_tile_anchor;
static void ds_draw_arrows(float anchor)
{
    float x = anchor == 0.0f ? -4.0f : anchor;
    int cur = document_cursor_row();
    if (cur > 3) pause_menu_draw_vr_model("LEILA_DATA_ARROW_UP", x, -3.0f);
    if (cur < document_row_count() - 6) pause_menu_draw_vr_model("LEILA_DATA_ARROW_DOWN", x, -3.0f);
}

int document_screen_draw_list(float base_x, float base_y)
{
    int drawn = 0, row;
    float lh = ui_text_line_height("font_menu");

    if (g_sel < 0) document_screen_reset();
    if (g_sel < 0 || lh <= 0.0f) return 0;

    for (row = -DS_ROW_UP; row <= DS_ROW_DOWN; row++) {
        int id = g_sel, step = row < 0 ? -1 : 1, k;
        const char *cap;
        float w, x, y, px, py, sc;
        unsigned argb;
        int vw = 640, vh = 480;
        for (k = 0; k < (row < 0 ? -row : row); k++) {
            int j;
            for (j = id + step; ; j += step) {
                if (j < 0 || j >= DOCDB_MAX_ARG) { id = -1; break; }
                if (ds_listed(j)) { id = j; break; }
            }
            if (id < 0) break;
        }
        if (id < 0) continue;
        cap = document_caption(id);
        if (g_tiles != 0 && (document_flags(id) & DOCDB_SEPARATOR))
            pause_menu_draw_vr_model("LEILA_DATA_CAPTION_BG", g_tile_anchor == 0.0f ? -183.0f : g_tile_anchor - 179.0f,
                                     53.0f - (float)(row + DS_ROW_UP) * 20.1f);
        if (g_tiles == 2) continue;                       /* (2096) the plates only */
        if (!cap) continue;
        const char *font = ds_list_old() ? "font_menu" : "font_small";
        w = ui_text_measure(font, cap);
        /* Von Hand zentriert in 0xa2 -- das ROM benutzt hier den
         * LINKSBUENDIGEN Zeichner und rechnet die Mitte selbst aus. */
        x = (float)(int)((DS_LIST_BOX - (int)w) / 2) + base_x + DS_LIST_DX;
        y = (float)((row + DS_ROW_UP) * DS_ROW_H + DS_LIST_DY) + base_y;
        argb = ds_list_argb(id, row);
        kmyGetDisplayRegionSize(&vw, &vh);
        pause_menu_place_text(vw, vh, x, y, 0, 0.0f, &px, &py, &sc);
        ui_text_draw_scaled(font, px, py, sc, argb, cap);
        drawn++;
    }
    return drawn;
}

int document_screen_draw_text(void);

int document_screen_draw(void)
{
    const TxtDocument *d;
    int per = ds_lines_per_page();
    int drawn, i, p, skip;
    float lh = ui_text_line_height("font_menu");
    float x0;

    drawn = document_screen_draw_list(0.0f, 0.0f);
    if (g_sel < 0 || lh <= 0.0f) return drawn;
    (void)per; (void)i; (void)p; (void)skip; (void)x0; (void)d;
    return drawn + document_screen_draw_text();
}

/* Nur der Text der Auswahl, Seite g_page (FUN_8c11c090: FUN_8c0e8854 im
 * Kasten (0xfa oder 0x154, 0x98) .. (0x23a, 0x160), font_menu). */
int document_screen_draw_text(void)
{
    const TxtDocument *d;
    int per = ds_lines_per_page();
    int drawn = 0, i, p, skip;
    float lh = ui_text_line_height("font_menu");
    float x0;
    if (g_sel < 0 || lh <= 0.0f) return 0;

    /* --- die Seite --- */
    d = ds_doc();
    if (!d || per <= 0) return drawn;
    x0 = (float)(DS_TEXT_R) - ds_box_w();
    skip = g_page;
    for (p = 0; p < d->page_count; p++) {
        TxtDocPiece pieces[512];
        TxtDocLayout inf;
        int need, first;
        if (!txt_doc_layout(d, p, ds_box_w(), 0, ds_measure, NULL,
                            pieces, 512, &inf))
            continue;
        need = (inf.lines + per - 1) / per;
        if (need < 1) need = 1;
        if (skip >= need) { skip -= need; continue; }
        first = skip * per;
        for (i = 0; i < inf.pieces && i < 512; i++) {
            char buf[256];
            float px, py, sc;
            int vw = 640, vh = 480, n;
            if (pieces[i].line < first || pieces[i].line >= first + per) continue;
            n = pieces[i].len < (int)sizeof(buf) - 1 ? pieces[i].len
                                                     : (int)sizeof(buf) - 1;
            memcpy(buf, pieces[i].text, (size_t)n);
            buf[n] = '\0';
            kmyGetDisplayRegionSize(&vw, &vh);
            pause_menu_place_text(vw, vh, x0 + pieces[i].x,
                                  (float)DS_TEXT_Y +
                                  (float)(pieces[i].line - first) * lh,
                                  0, 0.0f, &px, &py, &sc);
            ui_text_draw_scaled("font_menu", px, py, sc, pieces[i].argb, buf);
            drawn++;
        }
        break;
    }
    return drawn;
}

/* ------------------------------------------------------------------ */
/* (1811) Die Database-Seite des Pausenmenues: FUN_8c11a362 / FUN_8c119900 */
/* ------------------------------------------------------------------ */
/*
 * FUN_8c11a362, je Bild auf Unterseite 0 (0x8c088c12):
 *   hoch / runter   Cursor DAT_8c152634 -1 / +1 in [0, FUN_8c11bb46() - 1],
 *                   ueber ALLE Zeilen mit `flags & 5`, auch Ueberschriften;
 *                   schliesst das Dokument (DAT_8c152658 = 0), Klang 1
 *   A (Taste 2)     Klang 2, wenn es zu war; DAT_8c152658 = 1; war mehr Text
 *                   da (DAT_8c152640), die naechste Seite mit Klang 1;
 *                   FUN_8c11c4e8(Cursor) klappt eine Ueberschrift um
 *   X (Taste 4)     eine Seite zurueck (Klang 1)
 *   B (Taste 3)     schliesst (Klang 3, wenn es offen war)
 * FUN_8c119900 zeichnet die Liste; zu: den Namen der Auswahl in font_menu
 * bei (Anker + 0x199, 0xf4); offen: FUN_8c11c090 den Text -- auf einer
 * Ueberschrift setzt das DAT_8c152658 gleich wieder auf 0.
 * Rueckgabe: der Klang (1..3) oder 0.
 */
static int g_flash_up, g_flash_dn;      /* DAT_8c152650 / DAT_8c15264c */

/* FUN_8c11c022: count down to 0, grey 135 -> white 255 over 10 frames */
static unsigned ds_flash_argb(int *t)
{
    if (*t < 1) *t = 0; else (*t)--;
    unsigned g = (unsigned)(int)(120.0f * ((float)*t / 10.0f) + 135.0f);
    return 0xff000000u | g << 16 | g << 8 | g;
}

static void ds_follow_row(void)
{
    int id = document_row_id(document_cursor_row());
    if (id >= 0 && id != g_sel) { g_sel = id; g_page = 0; }
}

int document_screen_pause_tick(int up, int down, int ok, int back, int prev)
{
    int snd = 0, row = document_cursor_row(), n = document_row_count();
    if (row >= n) { row = n > 0 ? n - 1 : 0; document_set_cursor_row(row); }
    if (up) {
        if (row > 0) { document_set_cursor_row(row - 1); document_set_open(0); snd = 1; }
    } else if (down) {
        if (row < n - 1) { document_set_cursor_row(row + 1); document_set_open(0); snd = 1; }
    } else if (ok) {
        int was = document_screen_dirty();
        if (!was) snd = 2;
        document_set_open(1);
        ds_follow_row();
        if (was && g_page + 1 < document_screen_page_count()) { g_page++; snd = 1; g_flash_dn = 10; }
        document_toggle_section(document_cursor_row());
    } else if (prev) {
        if (document_screen_dirty() && g_page > 0) { g_page--; snd = 1; g_flash_up = 10; }
    } else if (back) {
        if (document_screen_dirty()) snd = 3;
        document_set_open(0);
    }
    if (up || down) g_page = 0;
    ds_follow_row();
    return snd;
}

int document_screen_draw_text(void);

/* (2096) The heading plates lie at depth 1.0, behind every part of the menu
 * (-0.01 .. -0.1), and DATA_frame_bg is additive: it lies OVER the plates and
 * brightens them, 0/56/95 -> 0/70/150 (video 11893 s).  HH_DOCTILE_OVER_OLD=1 =
 * alt: the plates drawn last. */
static int ds_tile_over_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_DOCTILE_OVER_OLD"); o = e && e[0] == '1'; }
    return o;
}
void document_screen_draw_plates(float anchor)
{
    static int told = -1;
    if (told < 0) { const char *e = getenv("HH_DOCTILE_OLD"); told = e && e[0] == '1'; }
    if (told || ds_tile_over_old()) return;
    ds_follow_row();
    g_tiles = 2; g_tile_anchor = anchor;
    document_screen_draw_list(anchor + 4.0f, 3.0f);
    g_tiles = 0;
}

int document_screen_draw_pause(float anchor)
{
    ds_follow_row();
    static int told = -1;
    if (told < 0) { const char *e = getenv("HH_DOCTILE_OLD"); told = e && e[0] == '1'; }
    g_tiles = !told; g_tile_anchor = anchor;
    if (g_tiles) ds_draw_arrows(anchor);
    if (!ds_tile_over_old()) g_tiles = 0;
    int drawn = document_screen_draw_list(anchor + 4.0f, 3.0f);
    g_tiles = 0;
    int id = g_sel;
    if (id < 0) return drawn;
    if (document_flags(id) & DOCDB_SEPARATOR) document_set_open(0);
    if (!document_screen_dirty()) {
        const char *cap = document_caption(id);
        if (cap) {
            float px, py, sc; int vw = 640, vh = 480;
            kmyGetDisplayRegionSize(&vw, &vh);
            pause_menu_place_text(vw, vh, anchor + 0x199, 0xf4, 0, 0.0f, &px, &py, &sc);
            ui_text_draw_scaled("font_menu", px, py, sc, 0xffffffffu, cap);
            drawn++;
        }
        return drawn;
    }
    document_clear_new(id);                              /* FUN_8c11c090: & 0xfff7 */
    drawn += document_screen_draw_text();
    {   /* the tail of FUN_8c11c090: STRING_COLLECTION 123/124 in
         * Font_EstileSmall at (0x1a4, 0x162) / (0x202, 0x162), each flashing
         * white for 10 frames after its key paged.  The two widgets drawn
         * just before (FUN_8c0837ac on 0x8c24466c/670) are not here. */
        static const int x[2] = { 0x1a4, 0x202 }, row[2] = { 123, 124 };
        int *t[2] = { &g_flash_up, &g_flash_dn };
        for (int k = 0; k < 2; k++) {
            const char *s = locale_table_row("STRING_COLLECTION", row[k]);
            unsigned argb = ds_flash_argb(t[k]);
            if (!s) continue;
            float px, py, sc; int vw = 640, vh = 480;
            kmyGetDisplayRegionSize(&vw, &vh);
            pause_menu_place_text(vw, vh, (float)x[k], 0x162, 0, 0.0f, &px, &py, &sc);
            ui_text_draw_scaled("Font_EstileSmall", px, py, sc, argb, s);
            drawn++;
        }
    }
    return drawn;
}

/* ------------------------------------------------------------------ */
/* Anzeigen und bedienen                                               */
/* ------------------------------------------------------------------ */
/*
 * Der Bildschirm gehoert ins VR-Menue und wird von dort ueber einen
 * Zustand erreicht, den dieser Port nicht hat. Statt einen zu ERFINDEN --
 * ein geratener Einstieg faerbt die Planung, siehe (448) -- haengt er an
 * `HH_DOCSCREEN=1` und an vier Tasten, die sonst niemand liest:
 *
 *     Bild auf / Bild ab   Auswahl bewegen
 *     Pos1 / Ende          Seite blaettern
 *
 * Gegengeprueft an den vier Dateien, die `g_input` lesen: keine benutzt
 * diese vier -- dieselbe Vorsichtsmassnahme wie bei der Wahl von ESCAPE
 * fuer das Pausenmenue, wo RETURN mit drei Modulen kollidiert haette.
 */
static unsigned char g_prev[4];

static void ds_overlay(void)
{
    static const int k_keys[4] = {
        SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN,
        SDL_SCANCODE_HOME,   SDL_SCANCODE_END
    };
    int i;
    unsigned char now[4];
    for (i = 0; i < 4; i++) now[i] = g_input.keys[k_keys[i]] ? 1 : 0;
    /* Flankenerkennung -- sonst rast die Auswahl mit der Bildrate. */
    if (now[0] && !g_prev[0]) document_screen_move(-1);
    if (now[1] && !g_prev[1]) document_screen_move(1);
    if (now[2] && !g_prev[2]) document_screen_page(-1);
    if (now[3] && !g_prev[3]) document_screen_page(1);
    for (i = 0; i < 4; i++) g_prev[i] = now[i];
    {   /* Einmal melden, WIE VIEL wirklich gezeichnet wurde. Ohne diese
         * Zeile beweist ein Lauf ohne Absturz nur, dass nichts abstuerzte
         * -- nicht, dass etwas auf dem Schirm steht. */
        static int said = 0;
        int n = document_screen_draw();
        if (!said) {
            said = 1;
            fprintf(stderr, "[docscreen] erstes Bild: %d Zeilen gezeichnet "
                    "(Auswahl %d '%s', Seite %d von %d)\n", n,
                    document_screen_selected(),
                    document_caption(document_screen_selected()) ?
                        document_caption(document_screen_selected()) : "-",
                    document_screen_page_index() + 1,
                    document_screen_page_count());
        }
    }
}

void document_screen_install(void)
{
    static int hooked = 0;
    const char *e = getenv("HH_DOCSCREEN");
    if (hooked || !e || e[0] != '1') return;
    hooked = 1;
    /* Ohne freigeschaltete Dokumente ist die Liste leer und man saehe
     * nichts -- was wie ein Zeichenfehler aussaehe, aber der richtige
     * Zustand waere. Zum Ansehen wird deshalb alles freigeschaltet, und
     * das steht hier, damit niemand den leeren Fall spaeter fuer einen
     * Fehler haelt. */
    for (int i = 0; i < DOCDB_MAX_ARG; i++) document_set(i, 1);
    /* Die Liste lebt von DATABASE_CAPTIONS.CSV. Ohne sie zeichnet der
     * Listenteil NICHTS und nur der Fliesstext steht da -- beim ersten
     * Lauf genau so passiert (41 Zeilen, alle aus dem Dokument, kein
     * einziger Listeneintrag). Das ist kein Zeichenfehler, sondern eine
     * fehlende Quelle; die Meldung unten zeigt beides. */
    if (locale_table_row_count("DATABASE_CAPTIONS") <= 0)
        locale_load_from_ahf("DATABASE_CAPTIONS");
    document_screen_reset();
    kmyAddOverlayHook(ds_overlay);
    fprintf(stderr, "[docscreen] HH_DOCSCREEN=1: Bild auf/ab waehlt, "
            "Pos1/Ende blaettert; alle %d Eintraege freigeschaltet "
            "(53 Dokumente + 6 Trenner)\n", DOCDB_MAX_ARG);
}

/* ------------------------------------------------------------------ */

#define dchk(cond, what) do { \
        if (!(cond)) { fprintf(stderr, "[docscr-test] FEHLER: %s\n", (what)); fails++; } \
    } while (0)

void document_screen_selftest(void)
{
    int fails = 0, i;

    if (!getenv("HH_DOCSCREEN_TEST")) return;

    {   /* Die neun Zeilenhoehen, gegen die zwei ROM-Schleifen gerechnet:
         * abwaerts `(i+3)*0x14+0xb0` fuer i=0..5 (1830) und aufwaerts
         * `(2-i)*0x14+0xb0` fuer i=0,1,2. Beide muessen aus der einen
         * Formel fallen -- sonst ist die Vereinheitlichung falsch. */
        int ok = 1;
        for (i = 0; i < 6; i++)
            if (document_screen_row_y(i)      != (i + 3) * 0x14 + 0xb0) ok = 0;
        for (i = 0; i < 3; i++) {
            if (document_screen_row_y(-1 - i) != (2 - i) * 0x14 + 0xb0) ok = 0;
        }
        fprintf(stderr, "[docscr-test] Zeilen y:");
        for (i = -3; i <= 5; i++) fprintf(stderr, " %d", document_screen_row_y(i));
        fprintf(stderr, "\n");
        dchk(ok, "beide ROM-Schleifen fallen unter dieselbe Formel");
        dchk(document_screen_row_y(-4) < 0 && document_screen_row_y(6) < 0,
             "ausserhalb von -3..+5 gibt es keinen Platz");
        /* Und die Auswahl steht NICHT in der Mitte: drei darueber, fuenf
         * darunter. Waere sie mittig, waere der Nachbau symmetrisch --
         * genau die Annahme, die der erste Anlauf traf. */
        dchk(document_screen_row_y(0) - document_screen_row_y(-3) == 3 * 0x14 &&
             document_screen_row_y(5) - document_screen_row_y(0) == 5 * 0x14,
             "drei Plaetze ueber der Auswahl, fuenf darunter");
    }

    {   /* Bewegung: Trenner und Unsichtbares werden uebersprungen. Der
         * Kontrollarm ist wichtig -- ohne freigeschaltete Dokumente gibt
         * es NICHTS zu ueberspringen, und der Test bestuende leer. */
        int n = 0, sel, prev, seps = 0;
        /* API-Nummern, nicht Satznummern: `doc_rec(id) = id + 1`. Der
         * erste Anlauf lief von 1 bis 59 und fand nur fuenf Trenner --
         * der sechste ist die API-Nummer 0. */
        for (i = 0; i < DOCDB_MAX_ARG; i++) {
            document_set(i, 1);
            if (document_flags(i) > 0 && (document_flags(i) & DOCDB_SEPARATOR)) seps++;
        }
        document_screen_reset();
        sel = document_screen_selected();
        prev = -1;
        while (sel != prev && n < 200) {
            prev = sel;
            if (document_flags(sel) & DOCDB_SEPARATOR) fails++;
            n++;
            sel = document_screen_move(1);
        }
        fprintf(stderr, "[docscr-test] %d waehlbare Eintraege durchlaufen, "
                "%d Trenner in der Tabelle\n", n, seps);
        dchk(seps == 6, "sechs Trenner, wie im ROM-Abbild");
        dchk(n == 53, "53 waehlbare Dokumente -- die Trenner sind uebersprungen");
    }

    {   /* Der Bildindex: genau zwei Saetze haben einen. */
        int with = 0, gw = -1, rz = -1;
        for (i = 0; i < DOCDB_MAX_ARG; i++) {
            int a = document_asset_index(i);
            const char *nm;
            if (a < 0) continue;
            with++;
            nm = document_name(i);
            if (nm && !strcasecmp(nm, "DBF_Greywolf.txt")) gw = a;
            if (nm && !strcasecmp(nm, "DBF_Ramirez.txt"))  rz = a;
        }
        fprintf(stderr, "[docscr-test] Saetze mit Bild: %d (Greywolf %d, "
                "Ramirez %d)\n", with, gw, rz);
        dchk(with == 2 && gw == 7 && rz == 8,
             "nur die zwei Bosse tragen einen Bildindex, 7 und 8");
    }

    document_screen_reset();
    fprintf(stderr, "[docscr-test] %s (%d Abweichungen)\n",
            fails ? "FEHLGESCHLAGEN" : "in Ordnung", fails);
}
