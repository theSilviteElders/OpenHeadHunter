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

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "aob_walk <verzeichnis> [--all] [--top N]\n"); return 1; }
    int all = 0, top = 15;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) all = 1;
        else if (!strcmp(argv[i], "--failed")) g_show_failed = 1;
        else if (!strcmp(argv[i], "--act")) g_act_mode = 1;
        else if (!strcmp(argv[i], "--top") && i + 1 < argc) top = atoi(argv[++i]);
        else { fprintf(stderr, "unbekannte Option: %s\n", argv[i]); return 1; }
    }
    walk_dir(argv[1]);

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
