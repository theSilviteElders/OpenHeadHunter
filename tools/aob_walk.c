/* aob_walk -- laeuft mit dem SPIEL-Parser (`src/aob_loader.c`) ueber viele
 * `.AOB` und meldet, wie vollstaendig der Tag-Lauf durchkommt.
 *
 * Anlass: todo.md (403). Fuer `.ASW` gibt es seit (402) einen korpusweiten
 * Beleg, dass der Tag-Lauf nichts ueberspringt. Fuer `.AOB` -- das Format,
 * an dem die meisten Assets haengen (10 443 Dateien) -- gab es nichts
 * Vergleichbares. Der Lader kann hier nicht blind in 4-Byte-Schritten
 * weiterlaufen (sein `default:` sucht vorwaerts), aber jeder solche Sprung
 * ist trotzdem eine ungelesene Strecke, und niemand hat sie je gezaehlt.
 *
 *   ./aob_walk <verzeichnis> [--all] [--top N]
 *
 *     --all    jede Datei einzeln ausgeben, nicht nur die Bilanz
 *     --failed die Dateien nennen, die der Parser ablehnt
 *     --act    statt `.AOB` alle `.ACT` durchgehen (Kollisionsbaeume, 564
 *              Dateien): dort ist die Frage nicht "wie viel wurde
 *              uebersprungen", sondern "bleibt am Ende etwas uebrig" --
 *              `.ACT` ist eine feste Folge, kein Tagstrom.
 *     --top N  die N Dateien mit den meisten uebersprungenen Bytes (Vorgabe 15)
 *
 * Braucht weder Fenster noch GL: `aob_load_disk()` parst nur, das Binden der
 * Texturen ist ein eigener Aufruf.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include "../src/aob_loader.h"
#include "../src/act_loader.h"

typedef struct { char path[512]; int resyncs, bytes, first; char tag[8];
                 int clean, size, end_off; char last[8]; } Row;

static Row *g_rows; static int g_n, g_cap;
static int  g_files, g_failed, g_show_failed, g_act_mode;

static void add_row(const Row *r)
{
    if (g_n == g_cap) {
        g_cap = g_cap ? g_cap * 2 : 512;
        g_rows = (Row *)realloc(g_rows, (size_t)g_cap * sizeof(Row));
    }
    g_rows[g_n++] = *r;
}

/* --slots -- die Slot->Knoten-Abbildung je Datei, als KREUZPROBE.
 *
 * Anlass: `sdk/external/aob_viewer/aob_parser.c` setzt an beiden Stellen
 * `bone_slot = ni` und `slot_to_node[ni] = ni` -- also die Identitaet, per
 * Konstruktion. Genau das war der Fehler, den todo.md (577) im SPIEL-Lader
 * behoben hat: die Slotnummer ist ein eigener, im `TREE` beginnender
 * Zaehler, nicht der Index im Knotenfeld. Ein `OBJ_` vor dem `TREE`
 * verschiebt die Knotenindizes und damit alles, was ueber sie animiert.
 *
 * Die Frage ist also NICHT, ob der Viewer-Parser die Regel verletzt -- das
 * steht im Code. Die Frage ist, WIE OFT das im Korpus etwas aendert. Diese
 * Betriebsart druckt eine Zeile je Datei, die man gegen die des anderen
 * Lesers halten kann:
 *
 *     <pfad>  knoten=<n>  slots=<m>  abbildung=identisch|verschoben
 */
static int g_slots_mode;
static int g_slots_shifted, g_slots_ident, g_slots_noskel;

static void slots_line(const char *path)
{
    static AOBModel model;
    int i, hi = -1, shifted = 0, slots = 0;
    if (!aob_load_disk(path, &model)) { printf("%s  NICHT GEPARST\n", path); return; }
    for (i = 0; i < AOB_MAX_BONE_SLOTS; i++) {
        if (model.slot_to_node[i] < 0) continue;
        slots++;
        if (i > hi) hi = i;
        if (model.slot_to_node[i] != i) shifted = 1;
    }
    if (slots == 0) g_slots_noskel++;
    else if (shifted) g_slots_shifted++;
    else g_slots_ident++;
    printf("%s  knoten=%d  slots=%d  abbildung=%s\n", path, model.node_count, slots,
           slots == 0 ? "kein-skelett" : (shifted ? "verschoben" : "identisch"));
}

/* KEIN `--pose`-Modus, und warum nicht.
 *
 * Geplant war eine Betriebsart, die Modell UND Clip laedt und zaehlt, bei
 * wie vielen Modellen (600) andere Knoten posiert. Sie hat 0 gemeldet -- und
 * zwar aus einem Grund, der mit der Frage nichts zu tun hat: `aoa_parse()`
 * geht ueber `game_ahf_find_entry()`, liest also NUR aus einem geoeffneten
 * Archiv, nie aus dem Dateisystem (dieselbe Grenze, die CLAUDE.md fuer
 * `aob_load()` nennt). Ohne Archiv findet es keinen einzigen Clip.
 *
 * Eine Betriebsart, die 0 meldet, weil sie nicht messen KANN, ist schlimmer
 * als keine: sie sieht aus wie ein Befund. Die Frage wird stattdessen von
 * zwei Seiten beantwortet -- `--slots` hier zaehlt, bei wie vielen Modellen
 * Slot und Knoten auseinanderfallen (10386 von 10443), und
 * `asset_debug --posetest` misst am freistehenden Leser, WELCHE Knoten eine
 * Animation wirklich anfasst.
 */

/* (762) --psys: Zaehlt die PPAR-Woerter, die die DC-LAUFZEIT wirklich liest.
 *
 * `aob_loader.h` fuehrt die 47 Parameterwoerter bewusst OHNE Namen ("was die
 * Felder bedeuten, wurde nie festgestellt"). Inzwischen ist der Verbraucher
 * gelesen: `FUN_8c0cabf0` baut aus dem Bauplan den 0xa4-Satz der
 * Unterkomponente (760/761 -- es sind Partikelemitter), und dabei fasst er
 * genau diese Woerter an:
 *
 *     +0x04  Modus   0 -> Einheitsmatrix nach satz+0x20; 1 -> Flagge bit 0
 *     +0x3c  \
 *     +0x40   >  je `== 1` -> Flagge bit 1
 *     +0x44  /
 *     +0x88  ANZAHL  -- `alloc(anzahl * 0x5c)`, die Partikel selbst
 *     +0x54  k       -- `1 - k*k` (FUN_8c0cace2)
 *     +0x50  u16     -- Index in die bildlokale Geometrie des Besitzers
 *     +0x14/+0x24/+0x34  ein Ortstripel (FUN_8c0cced4)
 *
 * Diese Zaehlung prueft die Lesart gegen den Korpus, statt sie zu glauben:
 * eine "Anzahl" muss ueberall eine kleine positive Zahl sein, ein "boolesches"
 * Wort nur 0 oder 1, ein Ortstripel muss wie Floats aussehen. Was die
 * Zaehlung NICHT stuetzt, kommt nicht in den Header. */
static int   g_psys_mode = 0;
static long  g_psys_emitters = 0;
static long  g_psys_files = 0;

#define PSYS_W(off) ((off) / 4)
static const int g_psys_off[] = { 0x04, 0x3c, 0x40, 0x44, 0x50, 0x54, 0x88 };
#define PSYS_N ((int)(sizeof g_psys_off / sizeof g_psys_off[0]))
/* Je Versatz: kleinste/groesste Ganzzahl, wie oft gesetzt, wie oft 0/1,
 * und wie oft der Wert als Float "vernuenftig" aussieht. */
static long  g_psys_set[PSYS_N], g_psys_zero[PSYS_N], g_psys_one[PSYS_N];
static long  g_psys_min[PSYS_N], g_psys_max[PSYS_N];
static long  g_psys_other[PSYS_N];
static long  g_psys_vec_set[3], g_psys_vec_float[3];
static long  g_psys_word_set[AOB_PPAR_WORDS];
static long g_w_zero[AOB_PPAR_WORDS], g_w_one[AOB_PPAR_WORDS];
static long g_w_smallint[AOB_PPAR_WORDS], g_w_float[AOB_PPAR_WORDS];
static long g_w_other[AOB_PPAR_WORDS];
static long g_w_min[AOB_PPAR_WORDS], g_w_max[AOB_PPAR_WORDS];


static void psys_pairs_count(const AobEmitter *e);
static void psys_sprite_count(const AobEmitter *e);
static void psys_sprites(void);
static void psys_place_count(const AobEmitter *e);
static void psys_places(void);
static void psys_node_kind(const AOBModel *m, const AobEmitter *e);
static void psys_big_7c(const AobEmitter *e);
static void psys_big_report(void);
static void psys_pairs(void);

static int looks_like_float(uint32_t u)
{
    if (u == 0) return 1;
    int exp = (int)((u >> 23) & 0xff);
    return exp > 100 && exp < 160;          /* rund 1e-8 .. 1e12 */
}

static void psys_census(const AOBModel *m)
{
    if (m->emitter_count > 0) g_psys_files++;
    for (int i = 0; i < m->emitter_count; i++) {
        const AobEmitter *e = &m->emitters[i];
        g_psys_emitters++;
        for (int k = 0; k < AOB_PPAR_WORDS; k++) {
            if (!e->params_set[k]) continue;
            uint32_t u = e->params[k];
            long v = (long)(int32_t)u;
            if (!g_psys_word_set[k] || v < g_w_min[k]) g_w_min[k] = v;
            if (!g_psys_word_set[k] || v > g_w_max[k]) g_w_max[k] = v;
            g_psys_word_set[k]++;
            if      (v == 0) g_w_zero[k]++;
            else if (v == 1) g_w_one[k]++;
            else if (v > 1 && v <= 1000) g_w_smallint[k]++;
            else if (looks_like_float(u)) g_w_float[k]++;
            else g_w_other[k]++;
        }
        for (int k = 0; k < PSYS_N; k++) {
            int w = PSYS_W(g_psys_off[k]);
            if (!e->params_set[w]) continue;
            long v = (long)(int32_t)e->params[w];
            if (!g_psys_set[k] || v < g_psys_min[k]) g_psys_min[k] = v;
            if (!g_psys_set[k] || v > g_psys_max[k]) g_psys_max[k] = v;
            g_psys_set[k]++;
            if (v == 0) g_psys_zero[k]++;
            else if (v == 1) g_psys_one[k]++;
            else g_psys_other[k]++;
        }
        psys_pairs_count(e);
        psys_sprite_count(e);
        psys_place_count(e);
        psys_node_kind(m, e);
        psys_big_7c(e);
        static const int vec[3] = { 0x14, 0x24, 0x34 };
        for (int k = 0; k < 3; k++) {
            int w = PSYS_W(vec[k]);
            if (!e->params_set[w]) continue;
            g_psys_vec_set[k]++;
            if (looks_like_float(e->params[w])) g_psys_vec_float[k]++;
        }
    }
}

/* (762) Je WORT eine Gestalt, ueber alle 1993 Emitter: nur 0/1, kleine
 * Ganzzahl, plausibler Float, oder gemischt. Das ist die Frage, die
 * `aob_loader.h` offen gelassen hat -- nicht "was heisst das Feld", sondern
 * "welcher TYP steht da ueberhaupt". Ein Feld, das in 1993 Faellen nur 0 und
 * 1 traegt, ist keine Koordinate. */

static void psys_word_shapes(void)
{
    printf("\nGestalt je gesetztem Wort (ueber %ld Emitter):\n", g_psys_emitters);
    printf("%-8s %7s %7s %9s %8s %8s %11s %11s   %s\n", "Versatz", "==0", "==1",
           "kl.Ganz", "Float", "sonst", "min(int)", "max(int)", "Lesart");
    for (int k = 0; k < AOB_PPAR_WORDS; k++) {
        if (!g_psys_word_set[k]) continue;
        long n = g_psys_word_set[k];
        const char *kind;
        if (g_w_zero[k] + g_w_one[k] == n)                    kind = "BOOLESCH";
        else if (g_w_zero[k] + g_w_one[k] + g_w_smallint[k] == n) kind = "kleine Ganzzahl";
        else if (g_w_float[k] + g_w_zero[k] == n)             kind = "Float";
        else                                                   kind = "gemischt";
        printf("+0x%03x  %7ld %7ld %9ld %8ld %8ld %11ld %11ld   %s\n",
               k * 4, g_w_zero[k], g_w_one[k], g_w_smallint[k], g_w_float[k],
               g_w_other[k], g_w_min[k], g_w_max[k], kind);
    }
}

/* (762) Gleiche Gesamtzahlen sind noch keine Kopplung -- "eine Zahl fuer zwei
 * Hypothesen entscheidet nichts" (project_cani_camera_implemented). Also je
 * Emitter nachzaehlen, statt Spalten zu vergleichen. */
static long g_pair_4c_both, g_pair_4c_only, g_pair_val_only, g_pair_4c_n;
static long g_grp_f8_all, g_grp_f8_none, g_grp_f8_part;

static void psys_pairs_count(const AobEmitter *e)
{
    int w4c = PSYS_W(0x4c), wb4 = PSYS_W(0xb4), wc0 = PSYS_W(0xc0);
    if (e->params_set[w4c] && e->params_set[wb4] && e->params_set[wc0]) {
        int flag = e->params[w4c] != 0;
        int val  = e->params[wb4] != 0 && e->params[wc0] != 0;
        g_pair_4c_n++;
        if (flag && val) g_pair_4c_both++;
        else if (flag)   g_pair_4c_only++;
        else if (val)    g_pair_val_only++;
    }
    int set = 0, n = 0;
    for (int off = 0xf8; off <= 0x104; off += 4) {
        int w = PSYS_W(off);
        if (!e->params_set[w]) continue;
        n++;
        if (e->params[w] != 0) set++;
    }
    if (n == 4) {
        if (set == 4)      g_grp_f8_all++;
        else if (set == 0) g_grp_f8_none++;
        else               g_grp_f8_part++;
    }
}

/* (763) Was steht in POBJ -- und gibt es das Asset? Der Kopf von
 * aob_loader.h nennt es "the particle's own object/texture"; ob das ein
 * Dateiname ist, hat niemand nachgesehen. */
#define PSYS_MAX_SPRITES 256
static char g_sprite[PSYS_MAX_SPRITES][32];
static long g_sprite_n[PSYS_MAX_SPRITES];
static int  g_sprite_count = 0;
static long g_sprite_empty = 0;

static void psys_sprite_count(const AobEmitter *e)
{
    if (!e->sprite[0]) { g_sprite_empty++; return; }
    for (int i = 0; i < g_sprite_count; i++)
        if (!strcasecmp(g_sprite[i], e->sprite)) { g_sprite_n[i]++; return; }
    if (g_sprite_count >= PSYS_MAX_SPRITES) return;
    snprintf(g_sprite[g_sprite_count], sizeof g_sprite[0], "%s", e->sprite);
    g_sprite_n[g_sprite_count++] = 1;
}

/* (764) Wo sitzt ein Emitter? (763) hat gemessen, dass manche kein 3DTM
 * tragen und deshalb auf den Objektursprung zeichnen. Die DC kann sie nicht
 * alle uebereinanderlegen -- also muss die Stelle woanders stehen. Die zwei
 * Kandidaten im PSYS-Block sind `3DTM` und `NODE`; gezaehlt wird, wer was
 * hat, statt zu raten. */
static long g_pl_both, g_pl_tm, g_pl_node, g_pl_none;
static long g_node_min = 1 << 30, g_node_max = -(1 << 30);

/* (764) Knotenindex oder KNOCHENPLATZ? Fuer `LINK` haelt CLAUDE.md fest,
 * dass die tiefen Bits ein SLOT sind und ueber `slot_to_node[]` aufgeloest
 * werden muessen -- wer das verwechselt, trifft den falschen Knoten. Fuer
 * `PSYS/NODE` steht es nirgends. Also beides nachzaehlen: wie oft liegt der
 * Wert im Knotenfeld, wie oft hat er einen gueltigen Platzeintrag. */
static long g_nd_in_nodes, g_nd_in_slots, g_nd_neither, g_nd_total;

static void psys_node_kind(const AOBModel *m, const AobEmitter *e)
{
    g_nd_total++;
    int as_node = (e->node >= 0 && e->node < m->node_count);
    int as_slot = (e->node >= 0 && e->node < AOB_MAX_BONE_SLOTS &&
                   m->slot_to_node[e->node] >= 0 &&
                   m->slot_to_node[e->node] < m->node_count);
    if (as_node) g_nd_in_nodes++;
    if (as_slot) g_nd_in_slots++;
    if (!as_node && !as_slot) g_nd_neither++;
}

static void psys_place_count(const AobEmitter *e)
{
    int tm = e->have_matrix != 0;
    int nd = e->node != 0;
    if (tm && nd) g_pl_both++;
    else if (tm)  g_pl_tm++;
    else if (nd)  g_pl_node++;
    else          g_pl_none++;
    if (e->node < g_node_min) g_node_min = e->node;
    if (e->node > g_node_max) g_node_max = e->node;
}

/* (765) `+0x7c` ist nach FUN_8c0cb41c die AUSSTOSSDAUER in Bildern
 * (`rec+0x54` zaehlt je Bild hoch und wird dagegen verglichen). (762) hat
 * 51 Ausreisser bis 9999999 gemessen und "liest sich wie ein Sonderwert"
 * notiert. Ob es EIN Wert ist oder viele, entscheidet die Zaehlung. */
#define PSYS_BIG 32
static long g_big_val[PSYS_BIG]; static long g_big_n[PSYS_BIG]; static int g_big_c;

static void psys_big_7c(const AobEmitter *e)
{
    int w = PSYS_W(0x7c);
    if (!e->params_set[w]) return;
    long v = (long)(int32_t)e->params[w];
    if (v <= 1000) return;
    for (int i = 0; i < g_big_c; i++)
        if (g_big_val[i] == v) { g_big_n[i]++; return; }
    if (g_big_c < PSYS_BIG) { g_big_val[g_big_c] = v; g_big_n[g_big_c++] = 1; }
}

static void psys_big_report(void)
{
    printf("\n+0x7c (Ausstossdauer in Bildern), Werte ueber 1000:\n");
    for (int i = 0; i < g_big_c; i++)
        printf("  %12ld  %4ld mal   (= %.0f s bei 30 Hz)\n",
               g_big_val[i], g_big_n[i], g_big_val[i] / 30.0);
    if (!g_big_c) printf("  (keine)\n");
}

static void psys_places(void)
{
    printf("\nWo sitzt der Emitter? (3DTM / NODE)\n");
    printf("  beides %ld, nur 3DTM %ld, nur NODE %ld, WEDER NOCH %ld\n",
           g_pl_both, g_pl_tm, g_pl_node, g_pl_none);
    printf("  NODE-Werte: %ld .. %ld\n", g_node_min, g_node_max);
    printf("  von %ld Emittern: %ld als Knotenindex gueltig, %ld als "
           "KNOCHENPLATZ gueltig, %ld als keines von beidem\n",
           g_nd_total, g_nd_in_nodes, g_nd_in_slots, g_nd_neither);
}

static void psys_sprites(void)
{
    printf("\nPOBJ: %d verschiedene Namen, %ld Emitter ohne\n",
           g_sprite_count, g_sprite_empty);
    for (int i = 0; i < g_sprite_count; i++)
        printf("  %-28s %5ld\n", g_sprite[i], g_sprite_n[i]);
}

static void psys_pairs(void)
{
    printf("\nGekoppelt? (je Emitter nachgezaehlt, nicht Spalten verglichen)\n");
    printf("  +0x4c gegen +0xb4/+0xc0 ueber %ld Emitter: "
           "beide %ld, nur Flagge %ld, nur Werte %ld\n",
           g_pair_4c_n, g_pair_4c_both, g_pair_4c_only, g_pair_val_only);
    printf("  Gruppe +0xf8/+0xfc/+0x100/+0x104: alle vier %ld, keine %ld, "
           "teilweise %ld\n", g_grp_f8_all, g_grp_f8_none, g_grp_f8_part);
}

static void psys_report(void)
{
    printf("\n-- PPAR-Zaehlung: %ld Emitter in %ld Dateien --\n",
           g_psys_emitters, g_psys_files);
    printf("%-8s %8s %8s %8s %8s %12s %12s\n",
           "Versatz", "gesetzt", "==0", "==1", "sonst", "min", "max");
    for (int k = 0; k < PSYS_N; k++)
        printf("+0x%02x    %8ld %8ld %8ld %8ld %12ld %12ld\n",
               g_psys_off[k], g_psys_set[k], g_psys_zero[k], g_psys_one[k],
               g_psys_other[k], g_psys_set[k] ? g_psys_min[k] : 0,
               g_psys_set[k] ? g_psys_max[k] : 0);
    static const int vec[3] = { 0x14, 0x24, 0x34 };
    printf("\nOrtstripel (FUN_8c0cced4):\n");
    for (int k = 0; k < 3; k++)
        printf("  +0x%02x  gesetzt %6ld, davon %6ld plausible Floats\n",
               vec[k], g_psys_vec_set[k], g_psys_vec_float[k]);
    printf("\nWoerter, die NIE gesetzt werden:");
    int none = 1;
    for (int k = 0; k < AOB_PPAR_WORDS; k++)
        if (!g_psys_word_set[k]) { printf(" +0x%02x", k * 4); none = 0; }
    printf("%s\n", none ? " (keine)" : "");
    psys_word_shapes();
    psys_pairs();
    psys_sprites();
    psys_places();
    psys_big_report();
}

static void walk_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { walk_dir(p); continue; }
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, g_act_mode ? ".ACT" : ".AOB")) continue;

        if (g_act_mode) {
            ActTree tr;
            g_files++;
            if (!act_load_file(&tr, p)) {
                g_failed++;
                if (g_show_failed) printf("ABGELEHNT  %8ld B  %s\n", (long)st.st_size, p);
                continue;
            }
            int eo = 0, sz = 0;
            act_walk_stats(&eo, &sz);
            Row r; memset(&r, 0, sizeof(r));
            snprintf(r.path, sizeof(r.path), "%s", p);
            r.size = sz; r.end_off = eo;
            r.bytes = sz - eo;            /* ungelesener Rest */
            add_row(&r);
            act_free(&tr);
            continue;
        }

        if (g_slots_mode) { g_files++; slots_line(p); continue; }

        if (g_psys_mode) {
            static AOBModel pm;
            g_files++;
            aob_load_disk(p, &pm);
            psys_census(&pm);
            continue;
        }

        static AOBModel model;          /* gross -- einmal, nicht je Datei */
        g_files++;
        /* (404) `aob_load_disk()` gibt `vertex_count > 0` zurueck, nicht
         * "geparst". Eine Datei ohne Geometrie -- ein Licht, ein FX-Ziel --
         * meldet damit denselben Wert wie ein Lesefehler. Fuer die Frage
         * dieses Werkzeugs ist das der falsche Schnitt: der Tag-Lauf ist
         * gelaufen, und seine Kennzahlen zaehlen. Also nicht abbrechen,
         * sondern getrennt zaehlen. */
        aob_load_disk(p, &model);
        int has_geo = model.vertex_count > 0;
        if (!has_geo) {
            g_failed++;
            if (g_show_failed)
                /* (432) Nicht nur "ohne Geometrie" melden, sondern was
                 * stattdessen drinsteht -- Knoten und Lichter. Genau das
                 * liefert `aob_load()` seit (405) an den Aufrufer, und ohne
                 * diese zwei Zahlen bleibt der Nutzen der Aenderung eine
                 * Behauptung. */
                printf("OHNE GEOMETRIE  %8ld B  Knoten %2d  Lichter %2d  %s\n",
                       (long)st.st_size, model.node_count, model.light_count, p);
        }
        Row r; memset(&r, 0, sizeof(r));
        snprintf(r.path, sizeof(r.path), "%s", p);
        const char *tg = NULL;
        aob_walk_stats(&r.resyncs, &r.bytes, &r.first, &tg, &r.clean);
        if (tg) snprintf(r.tag, sizeof(r.tag), "%s", tg);
        const char *lt = NULL;
        int wsize = 0;
        aob_walk_tail(&r.end_off, &wsize, &lt);
        if (lt) snprintf(r.last, sizeof(r.last), "%s", lt);
        r.size = (int)st.st_size;
        add_row(&r);
    }
    closedir(d);
}

static int by_bytes(const void *a, const void *b)
{
    const Row *x = (const Row *)a, *y = (const Row *)b;
    return (y->bytes > x->bytes) - (y->bytes < x->bytes);
}

/* --surfaces <datei.AOB> -- die Oberflaechen EINER Datei, in der Reihenfolge,
 * die der SPIEL-Parser (`src/aob_loader.c`) aufbaut, mit dem Huellquader je
 * Oberflaeche.
 *
 * Anlass: todo.md (575). `FUN_8c0877f6` schreibt in `obj+0x1a4[i]` -- eine
 * Sichtbarkeitsreihe JE OBERFLAECHE. Welche Oberflaeche `i` meint, entscheidet
 * die Reihenfolge des Parsers; der Vorabexport des `aob_viewer` hat einen
 * EIGENEN Parser (`sdk/external/aob_viewer/aob_parser.c`), und dessen
 * Reihenfolge zu unterstellen waere geraten. Hier steht sie gemessen. */
static void dump_surfaces(const char *path)
{
    static AOBModel model;
    if (!aob_load_disk(path, &model) || model.vertex_count == 0) {
        printf("%s: nicht geparst\n", path);
        return;
    }
    printf("%s\n  %d Oberflaechen, %d Vertices\n",
           path, model.surface_count, model.vertex_count);
    printf("  %2s %-20s %-8s %-6s %-6s %-22s %s\n", "#", "textur", "argb", "verts", "idx",
           "knoten (welt-T)", "huellquader x / y / z");
    for (int s = 0; s < model.surface_count; s++) {
        /* Ueber die INDIZES, nicht ueber surf_vert_start/surf_vert_count:
         * bei dieser Datei sind alle surf_vert_count == 0 (der Lader fuellt
         * sie nur fuer einen Teil der Marken), und ein Huellquader aus einer
         * leeren Reihe meldet ueberall 0,0 -- eine Null, die aussieht wie ein
         * Befund. Der Zeichenpfad selbst laeuft ueber die Indizes. */
        int b = model.surf_idx_start[s], n = model.surf_idx_count[s], used = 0;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int q = b; q < b + n && q < model.index_count; q++) {
            int v = model.indices[q];
            if (v < 0 || v >= model.vertex_count) continue;
            const float c[3] = { model.vertices[v].x, model.vertices[v].y, model.vertices[v].z };
            for (int k = 0; k < 3; k++) {
                if (c[k] < lo[k]) lo[k] = c[k];
                if (c[k] > hi[k]) hi[k] = c[k];
            }
            used++;
        }
        if (!used) { lo[0] = lo[1] = lo[2] = hi[0] = hi[1] = hi[2] = 0.0f; }
        int ni = model.surf_obj_node[s];
        char nb[32];
        if (ni >= 0 && ni < model.node_count)
            snprintf(nb, sizeof(nb), "%2d (%.0f,%.0f,%.0f)", ni,
                     model.nodes[ni].world_matrix[3], model.nodes[ni].world_matrix[7],
                     model.nodes[ni].world_matrix[11]);
        else snprintf(nb, sizeof(nb), "%2d -", ni);
        {   /* Zweite Spur: der SKELETTslot (LINK/CHLD), ueber slot_to_node.
             * Der Kopf von aob_loader.h warnt, dass der bei Namensobjekten
             * nichts taugt -- bei DIESER Datei tragen aber genau die
             * CHLD-Knoten die Verschiebung, also wird hier gemessen statt
             * geglaubt. */
            int bs = model.surf_bone[s];
            int bn = (bs >= 0 && bs < AOB_MAX_BONES) ? model.slot_to_node[bs] : -1;
            if (bn >= 0 && bn < model.node_count)
                printf("     slot %2d -> knoten %2d  lokal-T (%7.2f,%7.2f,%7.2f)  welt-T (%7.2f,%7.2f,%7.2f)\n",
                       bs, bn, model.nodes[bn].local_matrix[3], model.nodes[bn].local_matrix[7],
                       model.nodes[bn].local_matrix[11], model.nodes[bn].world_matrix[3],
                       model.nodes[bn].world_matrix[7], model.nodes[bn].world_matrix[11]);
            else printf("     slot %2d -> kein knoten\n", bs);
        }
        printf("  %2d %-20s %08x %-6d %-6d %-22s %7.1f..%6.1f  %6.1f..%5.1f  %7.1f..%6.1f\n",
               s, model.surf_texture[s][0] ? model.surf_texture[s] : "-",
               model.surf_argb[s], used, model.surf_idx_count[s], nb,
               lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);
    }
}

/* --nodes <datei.AOB> -- die Knotenliste des SPIEL-Parsers.
 *
 * Anlass: todo.md (576). Ueber 72 Dateien gemessen meldet der Spiel-Parser
 * fuer JEDES skelettlose Modell genau EINEN Knoten mehr als der
 * Vorabexport des `aob_viewer` (67 von 72; die fuenf Ausnahmen sind genau
 * die Figuren mit echtem Skelett). Diese Ausgabe zeigt, welcher es ist. */
static void dump_nodes(const char *path)
{
    static AOBModel model;
    if (!aob_load_disk(path, &model) || model.vertex_count == 0) {
        printf("%s: nicht geparst\n", path); return;
    }
    printf("%s\n  %d Knoten, %d Oberflaechen\n", path, model.node_count, model.surface_count);
    printf("  %3s %6s %5s %-16s %-22s %s\n", "#", "eltern", "slot", "name",
           "lokal-T", "kinder");
    for (int i = 0; i < model.node_count; i++) {
        const AOBNode *n = &model.nodes[i];
        char t[32], kids[64] = "";
        snprintf(t, sizeof(t), "(%7.2f,%6.2f,%7.2f)",
                 n->local_matrix[3], n->local_matrix[7], n->local_matrix[11]);
        for (int c = 0; c < n->child_count && c < 8; c++) {
            char one[8]; snprintf(one, sizeof(one), "%d ", n->children[c]);
            strncat(kids, one, sizeof(kids) - strlen(kids) - 1);
        }
        printf("  %3d %6d %5d %-16s %-22s %s\n", i, n->parent, n->bone_slot,
               n->name[0] ? n->name : "-", t, kids);
    }
    printf("  slot_to_node:");
    for (int i = 0; i < 16 && i < AOB_MAX_BONE_SLOTS; i++)
        printf(" %d", model.slot_to_node[i]);
    printf("\n  surf_bone / surf_obj_node:");
    for (int i = 0; i < model.surface_count; i++)
        printf(" %d/%d", model.surf_bone[i], model.surf_obj_node[i]);
    printf("\n");
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "--nodes")) { dump_nodes(argv[2]); return 0; }
    if (argc >= 3 && !strcmp(argv[1], "--surfaces")) { dump_surfaces(argv[2]); return 0; }
    if (argc < 2) { fprintf(stderr, "aob_walk <verzeichnis> [--all] [--top N]\n"); return 1; }
    int all = 0, top = 15;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) all = 1;
        else if (!strcmp(argv[i], "--failed")) g_show_failed = 1;
        else if (!strcmp(argv[i], "--act")) g_act_mode = 1;
        else if (!strcmp(argv[i], "--slots")) g_slots_mode = 1;
        else if (!strcmp(argv[i], "--psys")) g_psys_mode = 1;   /* (762) */
        else if (!strcmp(argv[i], "--top") && i + 1 < argc) top = atoi(argv[++i]);
        else { fprintf(stderr, "unbekannte Option: %s\n", argv[i]); return 1; }
    }
    walk_dir(argv[1]);

    if (g_slots_mode) {
        printf("\n%d Dateien: %d ohne Skelett, %d identisch, %d VERSCHOBEN\n",
               g_files, g_slots_noskel, g_slots_ident, g_slots_shifted);
        return 0;
    }

    if (g_psys_mode) {
        printf("%d Dateien durchgesehen.\n", g_files);
        psys_report();
        return 0;
    }

    long long tot_bytes = 0, tot_size = 0;
    int clean = 0, with_resync = 0, unclean_end = 0;
    for (int i = 0; i < g_n; i++) {
        tot_bytes += g_rows[i].bytes;
        tot_size  += g_rows[i].size;
        if (g_rows[i].resyncs == 0) clean++; else with_resync++;
        if (g_rows[i].size - g_rows[i].end_off > 8) unclean_end++;
        if (all)
            printf("%-70s %6d B uebersprungen in %3d Spruengen, erste unbekannte "
                   "Marke '%s' bei 0x%x, letzte Marke '%s'\n",
                   g_rows[i].path, g_rows[i].bytes, g_rows[i].resyncs,
                   g_rows[i].tag[0] ? g_rows[i].tag : "-", g_rows[i].first,
                   g_rows[i].last);
    }
    qsort(g_rows, (size_t)g_n, sizeof(Row), by_bytes);
    if (!all) {
        printf(g_act_mode ? "Die %d Dateien mit dem groessten ungelesenen Rest:\n"
                          : "Die %d Dateien mit den meisten uebersprungenen Bytes:\n", top);
        for (int i = 0; i < g_n && i < top && g_rows[i].bytes > 0; i++)
            printf("  %8d B (%5.1f%% der Datei) in %3d Spruengen, erste '%s' bei 0x%-6x  %s\n",
                   g_rows[i].bytes, 100.0 * g_rows[i].bytes / (g_rows[i].size ? g_rows[i].size : 1),
                   g_rows[i].resyncs, g_rows[i].tag[0] ? g_rows[i].tag : "-",
                   g_rows[i].first, g_rows[i].path);
    }
    /* (435) Im ACT-Modus messen dieselben Zaehler etwas anderes -- ein
     * Bericht, der die AOB-Woerter behaelt, sagt die Unwahrheit. */
    if (g_act_mode) {
        printf("\n.ACT-Dateien gefunden %d\n", g_files);
        printf("  geparst             %d\n", g_n);
        printf("  abgelehnt           %d\n", g_failed);
        printf("  ohne Rest           %d\n", clean);
        printf("  mit Rest            %d\n", with_resync);
        printf("ungelesener Rest      %lld von %lld Byte (%.3f %%)\n",
               tot_bytes, tot_size,
               tot_size ? 100.0 * (double)tot_bytes / (double)tot_size : 0.0);
        return 0;
    }
    printf("\nDateien gefunden      %d\n", g_files);
    printf("  geparst             %d\n", g_n);
    printf("  davon ohne Geometrie %d  (vertex_count == 0 -- Lichter, FX-Ziele;\n"
           "                           aob_load_disk() meldet dafuer 0 wie fuer\n"
           "                           einen Lesefehler)\n", g_failed);
    printf("  ohne jeden Sprung   %d\n", clean);
    printf("  mit Spruengen       %d\n", with_resync);
    printf("  Rest > 8 Byte       %d   (Bytes hinter der letzten gelesenen Marke)\n",
           unclean_end);
    printf("uebersprungen gesamt  %lld von %lld Byte (%.3f %%)\n",
           tot_bytes, tot_size, tot_size ? 100.0 * (double)tot_bytes / (double)tot_size : 0.0);
    return 0;
}
