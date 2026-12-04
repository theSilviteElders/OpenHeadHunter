/* ama_loader.c -- siehe ama_loader.h fuer Herkunft und Messung. */

#include "ama_loader.h"
#include "ahf_manager.h"
#include "paths.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AMA_MAX_TRACKS 256
#define AMA_MAX_NODES  512
#define AMA_MAX_RUNS   65536

typedef struct { const unsigned char *d; int size, off, bad; } AmaRd;

static unsigned rd16(AmaRd *r)
{
    if (r->off + 2 > r->size) { r->bad = 1; return 0; }
    unsigned v = (unsigned)r->d[r->off] | ((unsigned)r->d[r->off + 1] << 8);
    r->off += 2; return v;
}
static unsigned rd32(AmaRd *r)
{
    if (r->off + 4 > r->size) { r->bad = 1; return 0; }
    unsigned v = (unsigned)r->d[r->off] | ((unsigned)r->d[r->off + 1] << 8)
               | ((unsigned)r->d[r->off + 2] << 16) | ((unsigned)r->d[r->off + 3] << 24);
    r->off += 4; return v;
}
static float rdf(AmaRd *r) { unsigned u = rd32(r); float f; memcpy(&f, &u, 4); return f; }

static int tag_is(const AmaRd *r, int at, const char *t)
{ return at + 4 <= r->size && memcmp(r->d + at, t, 4) == 0; }

/* `FUN_8c0bcdd0(dst, 1, 1, f)` -- ein Kanal. */
static int read_channel(AmaRd *r, AmaTrack *t)
{
    int i;
    unsigned n = rd32(r);
    if (r->bad || n > AMA_MAX_RUNS) return 0;
    t->run_count = (int)n;
    if (n == 0) return 1;
    t->runs = (AmaRun *)calloc(n, sizeof(AmaRun));
    if (!t->runs) return 0;
    for (i = 0; i < (int)n; i++) {
        AmaRun *run = &t->runs[i];
        unsigned first = rd16(r), last = rd16(r);
        int cnt, k;
        if (r->bad) return 0;
        run->spline = (first & 0x8000u) != 0;
        run->first  = (int)(first & 0x7fffu);
        run->last   = (int)last;
        cnt = run->spline ? 4 : (run->last - run->first + 1);
        if (cnt < 0 || cnt > 65536) return 0;
        run->value_count = cnt;
        if (cnt > 0) {
            run->values = (float *)calloc((size_t)cnt, sizeof(float));
            if (!run->values) return 0;
            for (k = 0; k < cnt; k++) run->values[k] = rdf(r);
            if (r->bad) return 0;
        }
    }
    return 1;
}

static AmaNodeTracks *cur_node(AmaClip *c)
{ return c->node_count ? &c->nodes[c->node_count - 1] : NULL; }

int ama_frame_count(const AmaClip *c)
{ return (c && c->node_count) ? c->nodes[0].frame_count : 0; }

/* Derselbe Dekoder wie `parse_angl_channel` in `aoa_loader.c`. */
int ama_track_values(const AmaNodeTracks *n, int track, float *out, int frame_count)
{
    int k, i;
    const AmaTrack *t;
    if (!n || !out || frame_count <= 0) return 0;
    if (track < 0 || track >= n->track_count || !n->tracks) return 0;
    t = &n->tracks[track];
    for (i = 0; i < frame_count; i++) out[i] = 0.0f;
    for (k = 0; k < t->run_count; k++) {
        const AmaRun *run = &t->runs[k];
        if (!run->spline) {
            for (i = 0; i < run->value_count; i++) {
                int fi = run->first + i;
                if (fi >= 0 && fi < frame_count) out[fi] = run->values[i];
            }
        } else {
            /* vier Koeffizienten, gueltig von `first` bis `last` */
            if (run->value_count < 4) continue;
            for (i = run->first; i <= run->last && i < frame_count; i++) {
                float dt = (float)(i - run->first);
                if (i < 0) continue;
                out[i] = run->values[0] + run->values[1] * dt
                       + run->values[2] * dt * dt + run->values[3] * dt * dt * dt;
            }
        }
    }
    return 1;
}

int ama_parse(const unsigned char *data, int size, int want_60hz, AmaClip *out)
{
    AmaRd r;
    int skipped = 0;
    if (!data || !out || size < 4) return 0;
    memset(out, 0, sizeof(*out));
    r.d = data; r.size = size; r.off = 0; r.bad = 0;
    out->variant_60hz = want_60hz ? 1 : 0;

    for (;;) {
        int at = r.off;
        if (at + 4 > size) { ama_free(out); return 0; }
        r.off += 4;

        if (tag_is(&r, at, "AMA_")) {
            unsigned len = rd32(&r);
            if (r.bad) { ama_free(out); return 0; }
            /* Der DC ueberspringt den ersten Block, wenn die 60-Hz-Flagge 0
             * ist -- dann gilt die zweite, langsamere Fassung. */
            if (!want_60hz) {
                if (r.off + (int)len > size) { ama_free(out); return 0; }
                r.off += (int)len;
                skipped = (int)len;
                out->skipped_bytes = skipped;
            }
        } else if (tag_is(&r, at, "MIXS")) {
            /* Neuer Satz. Der ROM alloziert hier die Knotenreihe neu; dieser
             * Port verwirft entsprechend alles bisher Gelesene. */
            ama_free(out);
            out->variant_60hz = want_60hz ? 1 : 0;
            out->skipped_bytes = skipped;
        } else if (tag_is(&r, at, "LOOP")) {
            out->loop = 1;
        } else if (tag_is(&r, at, "COMP")) {
            out->comp = 1;
        } else if (tag_is(&r, at, "NUMN")) {
            (void)rd16(&r);                 /* der DC verwirft diesen Wert */
        } else if (tag_is(&r, at, "NODE")) {
            /* `NODE` waehlt beim ROM einen Platz in der Knotenreihe. Hier
             * wird ein Eintrag angehaengt -- gleichwertig, solange derselbe
             * Index nicht zweimal kommt (kommt in keiner der 49 Dateien vor). */
            AmaNodeTracks *nn;
            int idx = (int)rd16(&r);
            if (r.bad || out->node_count >= AMA_MAX_NODES) { ama_free(out); return 0; }
            nn = (AmaNodeTracks *)realloc(out->nodes,
                     (size_t)(out->node_count + 1) * sizeof(AmaNodeTracks));
            if (!nn) { ama_free(out); return 0; }
            out->nodes = nn;
            memset(&out->nodes[out->node_count], 0, sizeof(AmaNodeTracks));
            out->nodes[out->node_count].node = idx;
            out->node_count++;
        } else if (tag_is(&r, at, "NUMT")) {
            AmaNodeTracks *n = cur_node(out);
            int v = (int)rd16(&r);
            if (!n || r.bad || v < 0 || v > AMA_MAX_TRACKS) { ama_free(out); return 0; }
            n->track_count = v;
        } else if (tag_is(&r, at, "NUMF")) {
            AmaNodeTracks *n = cur_node(out);
            int i;
            if (!n) { ama_free(out); return 0; }
            n->frame_count = (int)rd16(&r);
            if (r.bad) { ama_free(out); return 0; }
            if (out->comp) {
                n->tracks = (AmaTrack *)calloc((size_t)(n->track_count ? n->track_count : 1),
                                               sizeof(AmaTrack));
                if (!n->tracks) { ama_free(out); return 0; }
                for (i = 0; i < n->track_count; i++)
                    if (!read_channel(&r, &n->tracks[i])) { ama_free(out); return 0; }
            } else {
                long cells = (long)n->frame_count * n->track_count;
                if (cells < 0 || r.off + cells * 2 > size) { ama_free(out); return 0; }
                n->grid = (unsigned short *)calloc((size_t)(cells ? cells : 1), 2);
                if (!n->grid) { ama_free(out); return 0; }
                /* BILDWEISE verschachtelt: aeussere Schleife ueber Bilder. */
                {
                    int f, t;
                    for (f = 0; f < n->frame_count; f++)
                        for (t = 0; t < n->track_count; t++)
                            n->grid[(long)t * n->frame_count + f] =
                                (unsigned short)rd16(&r);
                }
                if (r.bad) { ama_free(out); return 0; }
            }
        } else if (tag_is(&r, at, "MIXE") || tag_is(&r, at, "EOF_")) {
            out->bytes_used = r.off;
            return 1;
        } else {
            /* Der DC meldet hier "ERROR: Unknown ID" und laeuft weiter --
             * dieser Port bricht ab, weil ein unbekanntes Wort bedeutet, dass
             * der Lesezeiger verrutscht ist. Benannte Abweichung. */
            ama_free(out);
            return 0;
        }
        if (r.bad) { ama_free(out); return 0; }
    }
}

int ama_load(const char *path, int want_60hz, AmaClip *out)
{
    if (!path || !out) return 0;
    if (!game_ahf_find_entry(path)) return 0;
    {
        int size = game_ahf_entry_size();
        const unsigned char *d = (const unsigned char *)game_ahf_entry_data();
        if (!d || size <= 0) return 0;
        return ama_parse(d, size, want_60hz, out);
    }
}

void ama_free(AmaClip *c)
{
    int n, i, j;
    if (!c) return;
    for (n = 0; n < c->node_count; n++) {
        AmaNodeTracks *nt = &c->nodes[n];
        if (nt->tracks) {
            for (i = 0; i < nt->track_count; i++) {
                for (j = 0; j < nt->tracks[i].run_count; j++)
                    free(nt->tracks[i].runs[j].values);
                free(nt->tracks[i].runs);
            }
            free(nt->tracks);
        }
        free(nt->grid);
    }
    free(c->nodes);
    memset(c, 0, sizeof(*c));
}

/* ------------------------------------------------------------------ */

/* Nur fuer den Selbsttest: eine Datei vom Pfad, nicht aus dem Archiv. */
static int ama_load_file(const char *path, int want60, AmaClip *out)
{
    FILE *f = fopen(path, "rb");
    long n;
    unsigned char *buf;
    int ok;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (1 << 22)) { fclose(f); return 0; }
    buf = (unsigned char *)malloc((size_t)n);
    if (!buf) { fclose(f); return 0; }
    ok = (fread(buf, 1, (size_t)n, f) == (size_t)n);
    fclose(f);
    ok = ok && ama_parse(buf, (int)n, want60, out);
    free(buf);
    return ok;
}

static int g_ama_fail;
static void chk(int ok, const char *what)
{ if (!ok) { g_ama_fail++; fprintf(stderr, "[ama-test] ABWEICHUNG: %s\n", what); } }

static int walk_assets(int want60, int *files, int *clean, int *comp,
                       int *frames_sum, int *skipped, int *multinode)
{
    /* Der Selbsttest laeuft ueber den entpackten Baum, damit er ALLE
     * Dateien sieht -- nicht nur die des laufenden Archivs. */
    static const char *dirs[] = { "OBJECT" };
    (void)dirs;
    int r, found = 0;
    char cmd[1024];
    FILE *fp;
    *files = *clean = *comp = *frames_sum = *skipped = 0;
    if (multinode) *multinode = 0;
    for (r = 0; r < paths_asset_root_count(); r++) {
        snprintf(cmd, sizeof(cmd), "find '%s' -iname '*.AMA' 2>/dev/null",
                 paths_asset_root(r));
        fp = popen(cmd, "r");
        if (!fp) continue;
        char line[1024];
        while (fgets(line, sizeof(line), fp)) {
            size_t L = strlen(line);
            while (L && (line[L-1] == '\n' || line[L-1] == '\r')) line[--L] = 0;
            FILE *f = fopen(line, "rb");
            if (!f) continue;
            fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
            if (n <= 0 || n > (1 << 22)) { fclose(f); continue; }
            unsigned char *buf = (unsigned char *)malloc((size_t)n);
            if (!buf) { fclose(f); continue; }
            if (fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); continue; }
            fclose(f);
            AmaClip c;
            (*files)++;
            if (ama_parse(buf, (int)n, want60, &c)) {
                (*clean)++;
                if (c.comp) (*comp)++;
                *frames_sum += ama_frame_count(&c);
                if (c.skipped_bytes) (*skipped)++;
                if (multinode && c.node_count > 1) (*multinode)++;
                ama_free(&c);
            } else {
                fprintf(stderr, "[ama-test] PARSE FEHLGESCHLAGEN: %s\n", line);
            }
            free(buf);
            found++;
        }
        pclose(fp);
        if (found) break;      /* die erste Wurzel mit Treffern genuegt */
    }
    return found;
}

/* Paarweise Messung: dieselbe Datei in beiden Fassungen, damit das
 * Verhaeltnis je DATEI faellt und nicht als Summe ueber ungleiche Mengen.
 * Die Kopfnotiz behauptet „rund 1.2 und nie gleich" -- das misst genau das. */
static void pair_scan(int *doubles, int *equal, double *lo, double *hi)
{
    int r, found = 0;
    char cmd[1024];
    FILE *fp;
    *doubles = *equal = 0; *lo = 1e9; *hi = -1e9;
    for (r = 0; r < paths_asset_root_count(); r++) {
        snprintf(cmd, sizeof(cmd), "find '%s' -iname '*.AMA' 2>/dev/null",
                 paths_asset_root(r));
        fp = popen(cmd, "r");
        if (!fp) continue;
        char line[1024];
        while (fgets(line, sizeof(line), fp)) {
            size_t L = strlen(line);
            while (L && (line[L-1] == '\n' || line[L-1] == '\r')) line[--L] = 0;
            FILE *f = fopen(line, "rb");
            if (!f) continue;
            fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
            if (n <= 0 || n > (1 << 22)) { fclose(f); continue; }
            unsigned char *buf = (unsigned char *)malloc((size_t)n);
            if (!buf) { fclose(f); continue; }
            if (fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); continue; }
            fclose(f);
            found++;
            AmaClip a, b;
            if (ama_parse(buf, (int)n, 1, &a)) {
                if (ama_parse(buf, (int)n, 0, &b)) {
                    if (b.skipped_bytes) {         /* zwei Bloecke */
                        (*doubles)++;
                        if (ama_frame_count(&a) == ama_frame_count(&b)) (*equal)++;
                        if (ama_frame_count(&b) > 0) {
                            double q = (double)ama_frame_count(&a) / ama_frame_count(&b);
                            if (q < *lo) *lo = q;
                            if (q > *hi) *hi = q;
                        }
                    }
                    ama_free(&b);
                }
                ama_free(&a);
            }
            free(buf);
        }
        pclose(fp);
        if (found) break;
    }
}

void ama_selftest(void)
{
    int f60 = 0, c60 = 0, k60 = 0, s60 = 0, sk60 = 0, mn60 = 0;
    int f50 = 0, c50 = 0, k50 = 0, s50 = 0, sk50 = 0, mn50 = 0;

    if (!getenv("HH_AMA_TEST")) return;
    g_ama_fail = 0;

    walk_assets(1, &f60, &c60, &k60, &s60, &sk60, &mn60);
    walk_assets(0, &f50, &c50, &k50, &s50, &sk50, &mn50);

    fprintf(stderr, "[ama-test] 60 Hz: %d Dateien, %d sauber gelesen, %d mit COMP, "
                    "Bilder gesamt %d, %d mit uebersprungenem Block\n",
            f60, c60, k60, s60, sk60);
    fprintf(stderr, "[ama-test] 50 Hz: %d Dateien, %d sauber gelesen, %d mit COMP, "
                    "Bilder gesamt %d, %d mit uebersprungenem Block\n",
            f50, c50, k50, s50, sk50);

    chk(f60 > 0 && c60 == f60, "jede .AMA laeuft in der 60-Hz-Fassung durch");
    chk(f50 == f60 && c50 == f50, "jede .AMA laeuft auch in der 50-Hz-Fassung durch");
    chk(k60 == c60 && k50 == c50, "alle tragen COMP");

    /* Der eigentliche Befund: die 50-Hz-Fassung hat WENIGER Bilder, und der
     * Unterschied kommt nur von den Dateien mit zwei Bloecken. */
    fprintf(stderr, "[ama-test] Bilder 60 Hz %d gegen 50 Hz %d -- Verhaeltnis %.4f "
                    "(60/50 = %.4f); %d Dateien haben zwei Bloecke\n",
            s60, s50, s50 ? (double)s60 / s50 : 0.0, 60.0 / 50.0, sk50);
    chk(s60 > s50, "die 50-Hz-Fassung hat weniger Bilder");
    chk(sk60 == 0, "die 60-Hz-Fassung ueberspringt nichts");
    chk(sk50 > 0 && sk50 < f50, "nur ein Teil der Dateien traegt zwei Bloecke");

    {
        int doubles = 0, equal = 0;
        double lo = 0, hi = 0;
        pair_scan(&doubles, &equal, &lo, &hi);
        fprintf(stderr, "[ama-test] je Datei: %d mit zwei Bloecken, Verhaeltnis "
                        "%.4f .. %.4f, %d davon mit GLEICHER Bildzahl\n",
                doubles, lo, hi, equal);
        chk(doubles == sk50, "die Doppeldateien sind genau die mit uebersprungenem Block");
        chk(equal == 0, "in keiner Doppeldatei sind die beiden Bildzahlen gleich");
        chk(lo > 1.15 && hi < 1.25, "das Verhaeltnis liegt in jeder Doppeldatei bei 60/50");
    }

    /* Der ROM legt die Spuren PRO KNOTEN ab (`MIXS` alloziert eine Reihe der
     * Groesse `objtype+6`, `NODE` waehlt darin). Genau eine Datei nutzt das --
     * ohne diesen Arm wuerde ein flacher Leser sie stillschweigend halbieren. */
    fprintf(stderr, "[ama-test] Dateien mit mehr als einem Knoten: %d (60 Hz) / %d (50 Hz)\n",
            mn60, mn50);
    chk(mn60 == 1 && mn50 == 1, "genau eine .AMA traegt zwei Knoten");
    {
        AmaClip c;
        char path[512];
        int r = 0, i;
        for (i = 0; i < paths_asset_root_count() && !r; i++) {
            snprintf(path, sizeof(path),
                     "%s/S28_30_HQ_4/OBJECT/HQ/BEATEN_GREYWOLF_BODY.AMA",
                     paths_asset_root(i));
            r = ama_load_file(path, 1, &c);
        }
        if (r) {
            fprintf(stderr, "[ama-test] BEATEN_GREYWOLF_BODY: %d Knoten -- "
                    "Nr. %d (%dx%d) und Nr. %d (%dx%d)\n", c.node_count,
                    c.nodes[0].node, c.nodes[0].track_count, c.nodes[0].frame_count,
                    c.node_count > 1 ? c.nodes[1].node : -1,
                    c.node_count > 1 ? c.nodes[1].track_count : 0,
                    c.node_count > 1 ? c.nodes[1].frame_count : 0);
            chk(c.node_count == 2, "die Datei traegt zwei Knoten");
            chk(c.node_count == 2 && c.nodes[0].node == 0 && c.nodes[1].node == 1,
                "die Knotennummern sind 0 und 1");
            chk(c.node_count == 2 && c.nodes[0].frame_count == c.nodes[1].frame_count,
                "beide Knoten haben dieselbe Bildzahl");
            ama_free(&c);
        } else {
            chk(0, "BEATEN_GREYWOLF_BODY.AMA liess sich nicht laden");
        }
    }

    /* Kontrollfall: ein abgeschnittenes Byte darf nicht durchgehen. */
    {
        static const unsigned char bogus[] = { 'M','I','X','S','N','U','M','T', 4,0 };
        AmaClip c;
        int r = ama_parse(bogus, (int)sizeof(bogus), 1, &c);
        fprintf(stderr, "[ama-test] Kontrolle: Bruchstueck ohne MIXE -> parse=%d\n", r);
        chk(r == 0, "abgeschnittene Datei geht nicht durch");
        if (r) ama_free(&c);
    }
    {
        static const unsigned char bogus2[] = { 'X','X','X','X' };
        AmaClip c;
        int r = ama_parse(bogus2, 4, 1, &c);
        fprintf(stderr, "[ama-test] Kontrolle: unbekannte Kennung -> parse=%d\n", r);
        chk(r == 0, "unbekannte Kennung wird abgewiesen");
        if (r) ama_free(&c);
    }

    fprintf(stderr, "[ama-test] %s (%d Abweichungen)\n",
            g_ama_fail ? "FEHLER" : "in Ordnung", g_ama_fail);
}
