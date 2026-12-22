#include "asb_level.h"
#include "objectives.h"
#include "vfs.h"

#include "kamui2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ahf_manager.h"
#include "config.h"
#include "locale.h"
#include "paths.h"
#include "pause_menu.h"
#include "ui_text.h"
#include "indicator.h"
#include "positional_audio.h"
#include "video_mode.h"

/* Die 31 Namen, aus dem ROM erhoben (Tabelle 0x8c14d7b4, Feld +0x08).
 *
 * BERICHTIGT (591): hier stand, Ghidra maskiere einen Backslash als
 * Unterstrich, `Objective_LEILA_C.txt` sei also `Objective\LEILA_C.txt`.
 * Das war eine Regel, die es gibt ([[reference_ghidra_symbol_name_mangling]]),
 * auf einen Fall angewandt, in dem sie nicht greift: die Zeichenkette ist
 * hier nicht aus einem Ghidra-SYMBOLNAMEN gelesen, sondern aus den
 * ROM-BYTES. Der Unterstrich steht wirklich dort, und im Archiv heisst die
 * Datei `LOCALE\<SPRACHE>\OBJECTIVE_LEILA_C.TXT` -- auch mit Unterstrich.
 * Der Code war trotzdem richtig, weil er das Praefix abschneidet und den
 * Namen neu zusammensetzt; falsch war nur die Begruendung. Eine zutreffende
 * Regel am falschen Ort ist schwerer zu bemerken als eine erfundene.
 *
 * Die Reihenfolge ist die Erzaehlreihenfolge und zugleich die
 * Anzeigereihenfolge; sie kommt aus dem ROM, nicht aus einer Vermutung
 * ueber den Spielverlauf. */
static const char *k_objective_file[OBJ_SLOTS] = {
    "LEILA_C",
    "GS_1-1",
    "GS_1-2",
    "HQ1-1",
    "HQ1-2",
    "HQ1-3",
    "LEILA_B_1",
    "LEILA_B_2",
    "MALL_1",
    "MALL_2-1",
    "MALL_2-2",
    "MALL_2-3",
    "MALL_3",
    "BANK",
    "LEILA_A",
    "HQ2-1",
    "HQ2-2",
    "BOMB_HUNT",
    "DOCKS_1",
    "DOCKS_2",
    "SHIP_1",
    "SHIP_2",
    "SHIP_3",
    "LEILA_AA_1",
    "LEILA_AA_2",
    "LAB_1",
    "LAB_2",
    "LAB_3",
    "LAB_4",
    "LAB_5",
    "LAB_6",
};

/* Dieselbe Sprachtabelle wie `asb_api.c`s `k_asb_lang_dir` -- das ROM
 * indiziert `&PTR_s_Locale_English` bei 0x8c152474 mit DAT_8c152470. */
static const char *k_lang_dir[5] = {
    "ENGLISH", "GERMAN", "FRENCH", "SPANISH", "ITALIAN"
};

/* Das Archiv, in dem die Dateien liegen. Nicht das Levelarchiv: alle
 * 155 (31 x 5 Sprachen) stecken in HIGHPOLY.AHF. */
#define OBJ_ARCHIVE "HIGHPOLY"

typedef struct {
    unsigned char active;      /* +0x00 Bit 0 */
    int           lines;       /* +0x04, 0 = noch nicht bestimmt */
    char         *text;        /* +0x0c, NULL = noch nicht geladen */
    unsigned char tried;       /* eigen: schon erfolglos gesucht */
} ObjSlot;

static ObjSlot g_obj[OBJ_SLOTS];
static int     g_scroll;       /* DAT_8c14dac0 */
static int     g_pending = -1; /* DAT_8c14da4c */

void objectives_reset(void)
{
    int i;
    for (i = 0; i < OBJ_SLOTS; i++) {
        free(g_obj[i].text);
        g_obj[i].text = NULL;
        g_obj[i].lines = 0;
        g_obj[i].active = 0;
        g_obj[i].tried = 0;
    }
    g_scroll = 0;
    g_pending = -1;
}

/* (1810) the bank half of FUN_8c083658/FUN_8c083772: every write to the
 * table also goes to flag bank 0xc0, which is what saves, checkpoints and
 * level changes carry.  HH_OBJ_FLAGS_OLD=1 = the table alone. */
static int obj_flags_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_OBJ_FLAGS_OLD"); v = e && e[0] == '1'; }
    return v;
}

/* FUN_8c083720, first thing in FUN_8c083bcc (API[289], every level's menu
 * build): table[i] = flag [0xc0, i] for all 31. */
int objectives_restore_from_flags(void)
{
    int n = 0;
    if (obj_flags_old()) return -1;
    for (int i = 0; i < OBJ_SLOTS; i++) {
        g_obj[i].active = asb_cond_flag_query(0xc0, i) ? 1 : 0;
        n += g_obj[i].active;
    }
    return n;
}

void objectives_api_unlock(int index, int reset_all)
{
    int i;
    if (reset_all)
        for (i = 0; i < OBJ_SLOTS; i++) {
            g_obj[i].active = 0;
            if (!obj_flags_old()) asb_cond_flag_write(0xc0, i, 0);
        }
    if (index < 0 || index >= OBJ_SLOTS) return;
    if (!obj_flags_old()) asb_cond_flag_write(0xc0, index, 1);
    g_obj[index].active = 1;
    g_pending = index;

    /* The tail of FUN_8c083658 that this port lacked until (624): every
     * unlock ALSO announces itself --
     *
     *     FUN_8c082588(0x6d, 0x140, 0x1a4, (fps >> 1) * 5, 0x33);
     *     FUN_8c0d6a64(0, 1.0f, cache[0x27], 0, 4);
     *
     * i.e. indicator 0x6d at (320, 420) for 2.5 s with STRING_COLLECTION
     * row 0x33 = "New objective", and the one-sample sound group 0x27 =
     * `Misc\PickupItem` (docs/formats.md, the named sound-group table) at
     * full volume, non-positional. `fps` is DAT_8c149f5c's 50/60, so the
     * lifetime is video_tick_rate() * 5 in game ticks. */
    indicator_show_timed(0x6d, 0x140, 0x1a4, video_tick_rate() * 5,
                         locale_table_row("STRING_COLLECTION", 0x33));
    int jingle = pos_audio_emitter_start("Misc\\PickupItem", 0.0f, 0.0f, 0.0f,
                                         0.0f, 0.0f, 1.0f, 0, 0);
    fprintf(stderr, "[objectives] unlock %d%s: 'New objective' for %d ticks, "
                    "Misc\\PickupItem -> handle %d\n",
            index, reset_all ? " (after reset)" : "", video_tick_rate() * 5, jingle);
}

void objectives_api_clear(int index)
{
    if (index < 0 || index >= OBJ_SLOTS) return;
    if (!obj_flags_old()) asb_cond_flag_write(0xc0, index, 0);   /* (1810) FUN_8c083772 */
    g_obj[index].active = 0;
    if (g_pending == index) g_pending = -1;
}

int objectives_pending(void) { return g_pending; }

int objectives_take_pending(void)
{
    int p = g_pending;
    if (p < 0) return -1;
    g_obj[p].active = 1;
    g_pending = -1;
    return p;
}

void objectives_set_active(int slot, int on)
{
    if (slot < 0 || slot >= OBJ_SLOTS) return;
    g_obj[slot].active = on ? 1 : 0;
}

int objectives_active(int slot)
{
    return (slot >= 0 && slot < OBJ_SLOTS) ? g_obj[slot].active : 0;
}

const char *objectives_name(int slot)
{
    return (slot >= 0 && slot < OBJ_SLOTS) ? k_objective_file[slot] : NULL;
}

static char *dup_bytes(const char *p, int n)
{
    char *out = (char *)malloc((size_t)n + 1);
    if (!out) return NULL;
    memcpy(out, p, (size_t)n);
    out[n] = '\0';
    return out;
}

/* Zwei Quellen, in derselben Reihenfolge wie `locale.c` und
 * `asb_api.c`s Untertitellader: erst das offene Archiv, dann der
 * ausgepackte Baum. Und beide Male die eingestellte Sprache zuerst,
 * Englisch als Rueckfall -- die 31 Dateien gibt es in allen fuenf,
 * aber ein fehlender Eintrag darf nicht die Liste leeren. */
static char *load_objective(int slot)
{
    int lang = g_config.language;
    int attempt, d, i;
    if (lang < 0 || lang > 4) lang = 0;

    for (attempt = 0; attempt < 2; attempt++) {
        const char *dir = k_lang_dir[attempt == 0 ? lang : 0];
        char want[192];
        int wlen, n;
        snprintf(want, sizeof(want), "\\%s\\OBJECTIVE_%s.TXT",
                 dir, k_objective_file[slot]);
        wlen = (int)strlen(want);

        n = game_ahf_entry_count();
        for (i = 0; i < n; i++) {
            const char *p = game_ahf_entry_path(i);
            int plen;
            if (!p) continue;
            plen = (int)strlen(p);
            if (plen < wlen || strcasecmp(p + plen - wlen, want) != 0) continue;
            if (!game_ahf_find_entry(p)) continue;
            {
                const char *data = (const char *)game_ahf_entry_data();
                int          len = game_ahf_entry_size();
                if (data && len > 0) return dup_bytes(data, len);
            }
        }

        for (d = 0; d < paths_asset_root_count(); d++) {
            const char *root = paths_asset_root(d);
            char path[512];
            FILE *f;
            snprintf(path, sizeof(path), "%s/%s/LOCALE/%s/OBJECTIVE_%s.TXT",
                     root, OBJ_ARCHIVE, dir, k_objective_file[slot]);
            f = hh_fopen(path, "rb");
            if (!f) continue;
            {
                long sz;
                char *buf;
                fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
                if (sz <= 0 || sz > (1 << 20)) { fclose(f); continue; }
                buf = (char *)malloc((size_t)sz + 1);
                if (!buf) { fclose(f); continue; }
                if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
                    free(buf); fclose(f); continue;
                }
                fclose(f);
                buf[sz] = '\0';
                return buf;
            }
        }
        if (lang == 0) break;      /* zweiter Versuch waere derselbe */
    }
    return NULL;
}

const char *objectives_text(int slot)
{
    if (slot < 0 || slot >= OBJ_SLOTS) return NULL;
    if (!g_obj[slot].text && !g_obj[slot].tried) {
        g_obj[slot].tried = 1;
        g_obj[slot].text = load_objective(slot);
    }
    return g_obj[slot].text;
}

int objectives_line_count(int slot)
{
    const char *t;
    if (slot < 0 || slot >= OBJ_SLOTS) return 0;
    if (g_obj[slot].lines > 0) return g_obj[slot].lines;
    t = objectives_text(slot);
    if (!t) return 0;
    {   /* `\n` zaehlen und eins dazu -- Zeile fuer Zeile wie im ROM.
         * Eine abschliessende Leerzeile zaehlt mit, weil das ROM sie
         * mitzaehlt; ihm ist der Text eine Folge von Trennzeichen. */
        int n = 1;
        const char *p;
        for (p = t; *p; p++) if (*p == '\n') n++;
        g_obj[slot].lines = n;
    }
    return g_obj[slot].lines;
}

int objectives_total_lines(void)
{
    int i, n = 0;
    for (i = 0; i < OBJ_SLOTS; i++)
        if (g_obj[i].active) n += objectives_line_count(i);
    return n;
}

/* Die Rampe aus `FUN_8c086326`. Das ROM haelt in `DAT_8c14dac0` die
 * angezeigte Zeile und bewegt sie je Bild um EINS auf `ziel*10` zu; der
 * Blaetterindex selbst wird beschnitten, wenn er ueber das Ende hinaus
 * zeigt. Beides steht hier, weil die Klemmung den Zaehler AENDERT und ein
 * Nachbau ohne sie am Listenende weiterlaufen wuerde. */
int objectives_scroll_step(int ziel)
{
    int total = objectives_total_lines();
    int want, line = g_scroll;
    if (total < ziel * 10) ziel -= 1;
    if (ziel < 0) ziel = 0;
    want = ziel * 10;
    if (want < line) line -= 1;
    else if (line < want) line += 1;
    g_scroll = line;
    return line;
}

/* (1342) dieselbe Rampe mit der Seitennummer IN PLACE: FUN_8c086326
 * schreibt die Klemmung nach *param_1 (= DAT_8c14da30) zurueck. */
int objectives_scroll_page(int *page)
{
    int total = objectives_total_lines();
    if (total < *page * 10) *page -= 1;
    else if (*page < 0) *page = 0;
    return objectives_scroll_step(*page);
}

int objectives_scroll_line(void) { return g_scroll; }

/* Zeichnen. Der Text wird NICHT umbrochen -- `FUN_8c0861b0` trennt an
 * `\n` und verwirft `\r`, sonst nichts. Die Umbrueche stehen in der
 * Datei. */
int objectives_draw(float anchor, unsigned int argb)
{
    const float x0 = 0x50;     /* `DAT_8c14b73c + 0x50` */
    const float y0 = 0xa1;     /* Startzeile in FUN_8c0861b0 */
    float lh = ui_text_line_height("font_menu") + 2.0f;
    int skip = g_scroll, drawn = 0, i;

    if (lh <= 2.0f) return 0;

    for (i = 0; i < OBJ_SLOTS && drawn < OBJ_WINDOW; i++) {
        const char *t, *p;
        int n;
        if (!g_obj[i].active) continue;
        n = objectives_line_count(i);
        if (n <= 0) continue;
        if (skip >= n) { skip -= n; continue; }
        t = objectives_text(i);
        if (!t) continue;
        p = t;
        {   /* die ersten `skip` Zeilen dieses Eintrags ueberspringen */
            int s = skip;
            while (s > 0 && *p) { if (*p == '\n') s--; p++; }
            skip = 0;
        }
        /* (1344) genau n Zeilen je Eintrag, wie FUN_8c0861b0 sie bekommt
         * (FUN_8c086326: Anzahl `\n` + 1) -- auch die leere hinter dem
         * letzten `\n`. Die alte Schleife endete am Stringende, zeichnete
         * also eine Zeile weniger als gezaehlt: keine Leerzeile zwischen den
         * Zielen, und jede weitere Seite begann eine Zeile zu frueh.
         * HH_OBJ_TRAIL_OLD=1 = die alte Schleife. */
        static int trail_old = -1;
        if (trail_old < 0) { const char *e = getenv("HH_OBJ_TRAIL_OLD"); trail_old = (e && e[0] == '1'); }
        int left = n;
        {   /* the lines still to go in this entry after the skip */
            int sk = 0; const char *q = t;
            while (q < p) { if (*q == '\n') sk++; q++; }
            left = n - sk;
        }
        while ((trail_old ? *p != 0 : left > 0) && drawn < OBJ_WINDOW) {
            left--;
            char line[256];
            int k = 0;
            while (*p && *p != '\n') {
                if (*p != '\r' && k < (int)sizeof(line) - 1) line[k++] = *p;
                p++;
            }
            line[k] = '\0';
            if (*p == '\n') p++;
            if (k > 0) {
                int vw = 640, vh = 480;
                float px, py, sc;
                kmyGetDisplayRegionSize(&vw, &vh);
                pause_menu_place_text(vw, vh, anchor + x0,
                                      y0 + (float)drawn * lh, 0, 0.0f,
                                      &px, &py, &sc);
                ui_text_draw_scaled("font_menu", px, py, sc, argb, line);
                if (drawn == 0 && getenv("HH_OBJ_TRACE") && (kmyGetFrameCount() % 50) == 49)
                    fprintf(stderr, "[obj] Bild %u: Zeile 0 (Ziel %d, Rampe %d): '%s'\n",
                            (unsigned)kmyGetFrameCount(), i, g_scroll, line);
            }
            drawn++;
        }
    }
    return drawn;
}

/* ------------------------------------------------------------------ */

#define ochk(cond, what) do { \
        if (!(cond)) { fprintf(stderr, "[obj-test] FEHLER: %s\n", (what)); fails++; } \
    } while (0)

void objectives_selftest(void)
{
    int fails = 0, i, found = 0, lines = 0;
    const char *first = NULL;

    if (!getenv("HH_OBJECTIVES_TEST")) return;

    objectives_reset();
    ochk(objectives_name(0) && !strcmp(objectives_name(0), "LEILA_C"),
         "Eintrag 0 ist LEILA_C -- die Reihenfolge kommt aus dem ROM");
    ochk(objectives_name(30) && !strcmp(objectives_name(30), "LAB_6"),
         "Eintrag 30 ist LAB_6");
    ochk(objectives_name(31) == NULL && objectives_name(-1) == NULL,
         "ausserhalb der 31 gibt es nichts");

    for (i = 0; i < OBJ_SLOTS; i++) {
        const char *t = objectives_text(i);
        if (!t) continue;
        found++;
        lines += objectives_line_count(i);
        if (!first) first = t;
    }
    fprintf(stderr, "[obj-test] %d von %d Zieltexten geladen, %d Zeilen gesamt\n",
            found, OBJ_SLOTS, lines);
    if (found == 0) {
        /* Ohne HIGHPOLY.AHF misst der Arm nichts. Das muss dastehen und
         * darf nicht als bestandener Test durchgehen. */
        fprintf(stderr, "[obj-test] keine Datei gefunden -- HIGHPOLY fehlt, "
                "der Ladearm faellt aus\n");
    } else {
        ochk(found == OBJ_SLOTS, "alle 31 Dateien sind da -- 31 im ROM, 31 im Archiv");
        ochk(lines > found, "jeder Text hat im Schnitt mehr als eine Zeile");
        /* Und die Zeilen sind VORGEBROCHEN: keine darf so lang sein, dass
         * sie umbrochen werden muesste. Wenn doch, waere die Annahme
         * "FUN_8c0861b0 misst nichts" falsch -- und genau das soll der
         * Test aussagen, nicht nur "es steht Text drin". */
        {
            int over = 0, wide = 0, longest = 0;
            for (i = 0; i < OBJ_SLOTS; i++) {
                const char *p = objectives_text(i), *q;
                char buf[512];
                int k;
                if (!p) continue;
                while (*p) {
                    k = 0;
                    for (q = p; *q && *q != '\n'; q++)
                        if (*q != '\r' && k < (int)sizeof(buf) - 1) buf[k++] = *q;
                    buf[k] = '\0';
                    p = *q ? q + 1 : q;
                    if (k > 0) {
                        int w = (int)pause_menu_text_width("font_menu", buf);
                        if (w > longest) longest = w;
                        if (w > 640 - 0x50) over++;   /* die Spalte selbst */
                        if (w > 0x1d6) wide++;        /* die Grenze des ANDEREN Schirms */
                    }
                }
            }
            fprintf(stderr, "[obj-test] laengste Zeile %d px; ueber die Spalte "
                    "(%d px): %d; ueber die 470 px von FUN_8c0947ce: %d\n",
                    longest, 640 - 0x50, over, wide);
            ochk(longest > 0, "die Breitenmessung liefert ueberhaupt etwas");
            /* GEMESSEN wird gegen die SPALTE dieses Bildschirms, nicht gegen
             * die 470 Pixel aus `FUN_8c0947ce` -- die gehoeren einem anderen
             * Schirm mit eigenem Umbruch. Die zweite Zahl steht daneben,
             * damit der Unterschied sichtbar bleibt statt als "passt/passt
             * nicht" zu verschwinden.
             *
             * BENANNT: gemessen wird mit dem Atlas DIESES Ports, nicht mit
             * den Glyphenbreiten der DC. Ein Unterschied von wenigen Prozent
             * kippt das Urteil; der Test sagt also "passt in dieser
             * Umsetzung", nicht "passte auf der DC". */
            ochk(over == 0, "jede vorgebrochene Zeile passt in die Spalte "
                            "ab anker+0x50");
        }
    }

    {   /* (594) Der Skriptweg. API[302] setzt ein Ziel aktiv UND meldet es
         * an; das Pausenmenue loest die Anmeldung beim Oeffnen ein. Beide
         * Halbschritte werden geprueft, denn nur zusammen ergeben sie das
         * beobachtbare Verhalten "Menue springt auf das neue Ziel".
         *
         * `reset_all` ist der Arm, der wirklich etwas WEGNEHMEN muss --
         * ohne ihn liesse sich nicht unterscheiden, ob er wirkt. */
        int p1, p2;
        objectives_reset();
        objectives_api_unlock(5, 0);
        objectives_api_unlock(9, 0);
        ochk(objectives_active(5) && objectives_active(9),
             "API[302] setzt den Eintrag aktiv");
        ochk(objectives_pending() == 9, "und meldet den zuletzt gesetzten an");
        p1 = objectives_take_pending();
        p2 = objectives_take_pending();
        ochk(p1 == 9 && p2 == -1, "die Anmeldung wird genau EINMAL eingeloest");
        objectives_api_clear(5);
        ochk(!objectives_active(5) && objectives_active(9),
             "API[303] nimmt genau einen Eintrag zurueck");
        objectives_api_unlock(3, 1);
        ochk(objectives_active(3) && !objectives_active(9),
             "reset_all raeumt vorher alles ab -- KONTROLLE, dass er wirkt");
        fprintf(stderr, "[obj-test] Skriptweg: unlock/clear/reset_all und "
                "eine Anmeldung, einmal einloesbar\n");
        objectives_reset();
    }

    {   /* Die Rampe: sie muss sich um EINS je Aufruf bewegen und am Ende
         * stehenbleiben. Ein Zaehler, der springt, sieht im Bild genauso
         * aus wie einer, der laeuft -- deshalb wird er gezaehlt. */
        int a, b, steps = 0;
        for (i = 0; i < OBJ_SLOTS; i++) objectives_set_active(i, 1);
        g_scroll = 0;
        a = objectives_scroll_step(2);
        b = objectives_scroll_step(2);
        ochk(a == 1 && b == 2, "die Anzeige laeuft um eine Zeile je Bild");
        while (steps < 100 && objectives_scroll_step(2) != 20) steps++;
        ochk(steps < 100, "und kommt bei ziel*10 an");
        fprintf(stderr, "[obj-test] Rampe: %d -> %d, nach %d weiteren bei %d\n",
                a, b, steps, objectives_scroll_line());
    }

    objectives_reset();
    fprintf(stderr, "[obj-test] %s (%d Abweichungen)\n",
            fails ? "FEHLGESCHLAGEN" : "in Ordnung", fails);
}
