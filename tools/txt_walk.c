/* txt_walk -- Korpusprobe ueber die Rich-Text-Dokumente (.TXT, Familie 2).
 *
 * WARUM: `txt_doc_parse()` steht seit (490er) in `src/txt_loader.c` und hat
 * KEINEN Aufrufer. Ein Parser, den nie jemand ueber den Korpus laufen liess,
 * hat eine unbekannte Fehlerrate -- nicht null, nur ungemessen.
 *
 * Und `docs/formats.md` macht ueber genau diese Dateien mehrere ZAEHLBARE
 * Aussagen, die bisher nur dastehen:
 *
 *   - "1109 dreizahlige Klammern mit GENAU ZWEI Werten": {255,255,255} 627x
 *     und {160,200,240} 482x
 *   - "{P} 26x, {R} 22x"
 *   - "437 Dateien der Familie 2" bzw. "467 Nicht-Untertitel-Dateien"
 *   - "jede echte Klammer ist auf drei Stellen aufgefuellt" -- also muss
 *     `bad_colour_tags` ueber den ganzen Korpus 0 sein
 *   - "ueber 8 KB wird auf der DC stillschweigend abgeschnitten"
 *
 * Dieses Werkzeug rechnet sie nach. Eine Doku, die zaehlbare Behauptungen
 * aufstellt, gegen die nie gezaehlt wurde, ist eine Vermutung in der
 * Schriftart einer Messung.
 *
 *   ./txt_walk [assets-wurzel]        (Vorgabe: ./assets)
 */

#include "txt_loader.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_COLOURS 64

static int   g_files, g_segs, g_pages, g_bad, g_over8k;
static int   g_pbreak, g_rbreak_or_nl;
static int   g_odd_terminator;
static long  g_bytes;
static unsigned g_col[MAX_COLOURS];
static int      g_coln[MAX_COLOURS];
static int      g_ncol;

/* Wieviele `{P}` / `{R}` stehen roh in der Datei -- unabhaengig vom Parser
 * gezaehlt. Zwei Wege zur selben Zahl; weichen sie ab, ist einer falsch. */
static void count_raw(const char *b, size_t n, int *p, int *r, int *brackets,
                      const char *name)
{
    size_t i;
    for (i = 0; i + 1 < n; i++) {
        if (b[i] != '{') continue;
        if (b[i+1] == 'P') (*p)++;
        else if (b[i+1] == 'R') (*r)++;
        else if (b[i+1] >= '0' && b[i+1] <= '9') {
            (*brackets)++;
            /* Das ROM prueft das SCHLUSSZEICHEN NIE. `FUN_8c0e8854` setzt
             * den Zeiger auf die erste Ziffer und ruckt dreimal um vier
             * Bytes vor -- zusammen 13 Byte ab der `{`, also genau hinter
             * das, was ein `}` waere. Wer da steht, wird nicht angesehen.
             *
             * Das ist keine Spitzfindigkeit: im Korpus steht genau EIN
             * Fall mit falschem Schlusszeichen, und ob er sichtbar ist,
             * haengt allein an dieser Eigenschaft. Ein Parser, der bis zum
             * `}` SUCHT, wuerde dort die halbe Ueberschrift verschlucken. */
            if (i + 12 < n && b[i+12] != '}') {
                g_odd_terminator++;
                printf("  Schlusszeichen '%c' statt '}': %s\n", b[i+12], name);
            }
        }
    }
}

static int g_raw_p, g_raw_r, g_raw_brackets;

static void note_colour(unsigned c)
{
    int i;
    for (i = 0; i < g_ncol; i++)
        if (g_col[i] == c) { g_coln[i]++; return; }
    if (g_ncol < MAX_COLOURS) { g_col[g_ncol] = c; g_coln[g_ncol] = 1; g_ncol++; }
}

/* Familie 2 sind die Dokumente -- NICHT die Untertitel (`SUBTITLE\`) und
 * nicht die Leila-Hinweise (`LEILA_HELP\`). Die Zuordnung folgt dem
 * Praefix, so wie das ROM sie ueber getrennte Lader trennt. */
static int is_family2(const char *name)
{
    return strncasecmp(name, "FILE_", 5) == 0
        || strncasecmp(name, "DBF_", 4) == 0
        || strncasecmp(name, "OBJECTIVE_", 10) == 0
        || strncasecmp(name, "LICENCE", 7) == 0
        || strncasecmp(name, "CREDITS", 7) == 0;
}

static void do_file(const char *path, const char *name)
{
    TxtDocument d;
    FILE *f;
    long sz;
    char *buf;
    int i;

    f = fopen(path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return; }
    buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return; }
    fclose(f);
    buf[sz] = '\0';

    g_files++;
    g_bytes += sz;
    if (sz > TXT_MAX_FILE_BYTES) {
        g_over8k++;
        printf("  ueber 8 KB (%ld Bytes, die DC schneidet ab): %s\n", sz, name);
    }
    count_raw(buf, (size_t)sz, &g_raw_p, &g_raw_r, &g_raw_brackets, name);

    memset(&d, 0, sizeof d);
    if (txt_doc_parse(&d, buf, (size_t)sz)) {
        g_segs  += d.count;
        g_pages += d.page_count;
        g_bad   += d.bad_colour_tags;
        if (d.bad_colour_tags)
            printf("  %d kaputte Farbklammer(n): %s\n", d.bad_colour_tags, name);
        for (i = 0; i < d.count; i++) {
            note_colour(d.segs[i].argb);
            if (d.segs[i].line_break) g_rbreak_or_nl++;
        }
        if (d.page_count > 1) g_pbreak += d.page_count - 1;
        txt_doc_free(&d);
    } else {
        printf("  PARSE FEHLGESCHLAGEN: %s\n", name);
    }
    free(buf);
}

static void walk(const char *dir)
{
    DIR *dp = opendir(dir);
    struct dirent *e;
    if (!dp) return;
    while ((e = readdir(dp))) {
        char p[1024];
        struct stat st;
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { walk(p); continue; }
        {
            size_t l = strlen(e->d_name);
            if (l < 5 || strcasecmp(e->d_name + l - 4, ".TXT") != 0) continue;
            if (!is_family2(e->d_name)) continue;
            do_file(p, e->d_name);
        }
    }
    closedir(dp);
}

int main(int argc, char **argv)
{
    const char *root = (argc > 1) ? argv[1] : "assets";
    int i;

    printf("txt_walk: Rich-Text-Dokumente unter %s\n", root);
    walk(root);

    printf("\nDateien:        %d  (%ld Bytes, ueber 8 KB: %d)\n",
           g_files, g_bytes, g_over8k);
    printf("Abschnitte:     %d\n", g_segs);
    printf("Seiten:         %d  (Seitenumbrueche %d)\n", g_pages, g_pbreak);
    printf("Zeilenumbrueche (\\n und {R} zusammen): %d\n", g_rbreak_or_nl);
    printf("kaputte Farbklammern: %d\n", g_bad);
    printf("roh gezaehlt:   {P} %d, {R} %d, Farbklammern %d "
           "(davon mit falschem Schlusszeichen: %d)\n",
           g_raw_p, g_raw_r, g_raw_brackets, g_odd_terminator);
    printf("\nFarben (%d verschiedene):\n", g_ncol);
    for (i = 0; i < g_ncol; i++)
        printf("  0x%08x  %6d Abschnitte\n", g_col[i], g_coln[i]);

    /* Die Gegenprobe: der Parser zaehlt {P} als Seitenumbrueche, die rohe
     * Suche zaehlt sie als Zeichenfolge. Zwei Wege, eine Zahl. */
    printf("\nGegenprobe {P}: Parser %d, roh %d -- %s\n",
           g_pbreak, g_raw_p, g_pbreak == g_raw_p ? "gleich" : "ABWEICHUNG");
    return 0;
}
