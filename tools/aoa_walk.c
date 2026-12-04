/* aoa_walk -- laeuft mit dem ground-getruetheten `.AOA`-Leser
 * (`sdk/external/aob_viewer/aob_anim.c`) ueber viele Dateien und meldet, wie
 * vollstaendig der Tagstrom durchkommt.
 *
 * Dieselbe Frage wie `aob_walk` fuer `.AOB` (404) und `--act` fuer `.ACT`
 * (435): jeder Vorwaertssprung des `default:`-Zweigs ist eine Strecke, die
 * der Lauf nicht verstanden hat.
 *
 * Warum nicht `src/aoa_loader.c`? Weil das der Arbeitsstand des Nutzers ist.
 * `aob_anim.c` ist die unabhaengige, zuerst ground-getruethete Fassung
 * desselben Formats (siehe CLAUDE.md) -- die Messung gilt dem Format, und
 * beide Leser sollten dasselbe Ergebnis liefern.
 *
 *   ./aoa_walk <verzeichnis> [--all] [--top N]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include "../sdk/external/aob_viewer/aob_anim.h"

typedef struct { char path[512]; int resyncs, bytes, first, end, size; char tag[8]; } Row;
static Row *g_rows; static int g_n, g_cap;
static int g_files, g_failed, g_all, g_top = 15, g_rates, g_norms;

static void add_row(const Row *r)
{
    if (g_n == g_cap) {
        g_cap = g_cap ? g_cap * 2 : 512;
        g_rows = (Row *)realloc(g_rows, (size_t)g_cap * sizeof(Row));
    }
    g_rows[g_n++] = *r;
}

static void walk(const char *dir)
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
        if (S_ISDIR(st.st_mode)) { walk(p); continue; }
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".AOA")) continue;

        g_files++;
        aob_aoa_anim_t anim;
        memset(&anim, 0, sizeof(anim));
        if (aob_aoa_parse(p, &anim) != 0) { g_failed++; continue; }
        Row r; memset(&r, 0, sizeof(r));
        snprintf(r.path, sizeof(r.path), "%s", p);
        const char *tg = NULL;
        aob_aoa_walk_stats(&r.resyncs, &r.bytes, &r.first, &tg, &r.end, &r.size);
        if (tg) snprintf(r.tag, sizeof(r.tag), "%s", tg);
        add_row(&r);
        aob_aoa_anim_free(&anim);
    }
    closedir(d);
}

static int by_bytes(const void *a, const void *b)
{
    const Row *x = (const Row *)a, *y = (const Row *)b;
    return (y->bytes > x->bytes) - (y->bytes < x->bytes);
}


/* (437) Selbsttest der Blockwahl: dieselbe Datei zweimal parsen, einmal
 * Block 1 und einmal Block 2, und die Bildzahlen gegeneinander halten.
 * Erwartung: die 50-Hz-Fassung hat 5/6 der Bilder (50:60 == 25:30 -- das
 * Verhaeltnis entscheidet nicht zwischen den beiden Ratenpaaren). Gedruckt
 * werden WERTE, nicht nur ein Urteil -- ein Selbsttest, der nur "ok" sagt,
 * belegt nichts. */
static int r_files, r_pairs, r_exact, r_off1, r_far, r_same;
static void rates_walk(const char *dir)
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
        if (S_ISDIR(st.st_mode)) { rates_walk(p); continue; }
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".AOA")) continue;
        r_files++;
        aob_aoa_anim_t a, b;
        aob_aoa_set_pal(0);
        if (aob_aoa_parse(p, &a) != 0) continue;
        aob_aoa_set_pal(1);
        if (aob_aoa_parse(p, &b) != 0) { aob_aoa_anim_free(&a); continue; }
        int f1 = a.clips[0].frame_count, f2 = b.clips[0].frame_count;
        int fps1 = a.clips[0].fps,      fps2 = b.clips[0].fps;
        r_pairs++;
        if (f1 == f2) r_same++;
        else {
            double soll = f1 * 25.0 / 30.0;
            double d1 = f2 - soll; if (d1 < 0) d1 = -d1;
            if (d1 < 0.001) r_exact++;
            else if (d1 <= 1.0) r_off1++;
            else {
                r_far++;
                if (r_far <= 8)
                    printf("  weit daneben: %-40s %d @%d Hz -> %d @%d Hz (erwartet %.2f)\n",
                           e->d_name, f1, fps1, f2, fps2, soll);
            }
        }
        if (r_pairs <= 6)
            printf("  %-44s Block1 %5d Bilder @ %d fps | Block2 %5d Bilder @ %d fps | %.4f\n",
                   e->d_name, f1, fps1, f2, fps2, f1 ? (double)f2 / f1 : 0.0);
        aob_aoa_anim_free(&a);
        aob_aoa_anim_free(&b);
    }
    closedir(d);
}

static int rates(const char *dir)
{
    printf("Erste Paare (dieselbe Datei, beide Bloecke):\n");
    rates_walk(dir);
    printf("\n.AOA-Dateien              %d\n", r_files);
    printf("  beide Bloecke lesbar    %d\n", r_pairs);
    printf("  Bildzahl gleich         %d  (Laenge-0-Kopf: eine Fassung fuer beide)\n", r_same);
    printf("  = round(Bilder * 25/30) %d\n", r_exact);
    printf("  hoechstens 1 daneben    %d\n", r_off1);
    printf("  weiter daneben          %d\n", r_far);
    return 0;
}


/* (439) Ein Lauf, der nirgends mehr springt, ist noch kein richtig gelesener
 * Lauf -- er koennte auch nur zufaellig auf der naechsten Marke landen. Diese
 * Probe prueft den INHALT: jede Drehung ist ein Einheitsquaternion, also muss
 * `qx^2+qy^2+qz^2+qw^2` ueberall 1 sein.
 *
 * (438) hat dafuer EINE Zahl gedruckt -- 1369 Ausreisser -- und die war nicht
 * deutbar, weil sie zwei voellig verschiedene Dinge addierte:
 *
 *   a) KONSTANTE nicht-normierte Knochen: alle Bilder eines Knochens tragen
 *      dasselbe Quaternion, und dessen Norm ist nicht 1. Das ist kein
 *      Rundungsfehler, sondern falsch erzeugte Asset-Daten.
 *   b) DRIFT: der Polynommodus naehert jede Komponente einzeln mit einer
 *      Kubik, exakte Einheitsnorm ist dabei gar nicht erreichbar. Der echte
 *      Auswerter `FUN_8c0201e2` normiert NICHT nach (kein fsqrt/fsrra in der
 *      ganzen Kette 0x8c020158..0x8c020296 und 0x8c07e924..0x8c07f500), also
 *      lebt die Dreamcast mit genau derselben Drift.
 *
 * Getrennt gezaehlt sind beide Zahlen deutbar. Gedruckt werden Werte. */
static int n_files, n_kf, n_const, n_drift, n_const_bones, n_const_files;
static double n_worst_drift = 0.0, n_worst_const = 0.0;
static char n_worst_drift_file[512], n_last_const_file[512];
static void norms_walk(const char *dir)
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
        if (S_ISDIR(st.st_mode)) { norms_walk(p); continue; }
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".AOA")) continue;
        aob_aoa_anim_t a;
        if (aob_aoa_parse(p, &a) != 0) continue;
        n_files++;
        const aob_aoa_clip_t *c = &a.clips[0];
        int file_has_const = 0;
        for (int b = 0; b < c->bone_count; b++) {
            const aob_aoa_keyframe_t *k0 = &c->keyframes[b * c->frame_count];
            /* traegt der Knochen ueber ALLE Bilder dasselbe Quaternion? */
            int constant = 1;
            for (int f = 1; f < c->frame_count && constant; f++) {
                const aob_aoa_keyframe_t *k = &c->keyframes[b * c->frame_count + f];
                if (k->qx != k0->qx || k->qy != k0->qy || k->qz != k0->qz || k->qw != k0->qw)
                    constant = 0;
            }
            double n0 = (double)k0->qx * k0->qx + (double)k0->qy * k0->qy
                      + (double)k0->qz * k0->qz + (double)k0->qw * k0->qw;
            double e0 = n0 - 1.0; if (e0 < 0) e0 = -e0;
            if (constant && e0 > 0.01) {
                n_const_bones++;
                n_const += c->frame_count;
                if (e0 > n_worst_const) n_worst_const = e0;
                if (!file_has_const) { file_has_const = 1; n_const_files++; }
                snprintf(n_last_const_file, sizeof(n_last_const_file), "%s", p);
                n_kf += c->frame_count;
                continue;   /* nicht noch einmal als Drift zaehlen */
            }
            for (int f = 0; f < c->frame_count; f++) {
                const aob_aoa_keyframe_t *k = &c->keyframes[b * c->frame_count + f];
                double nn = (double)k->qx * k->qx + (double)k->qy * k->qy
                          + (double)k->qz * k->qz + (double)k->qw * k->qw;
                double err = nn - 1.0; if (err < 0) err = -err;
                n_kf++;
                if (err > 0.01) {
                    n_drift++;
                    if (err > n_worst_drift) {
                        n_worst_drift = err;
                        snprintf(n_worst_drift_file, sizeof(n_worst_drift_file), "%s", p);
                    }
                }
            }
        }
        aob_aoa_anim_free(&a);
    }
    closedir(d);
}

static int norms(const char *dir)
{
    norms_walk(dir);
    printf("Quaternionprobe ueber den gelesenen Block:\n");
    printf("  Dateien                      %d\n", n_files);
    printf("  gepruefte Keyframes          %d\n", n_kf);
    printf("\n  a) konstante, nicht normierte Knochen  (Assetfehler)\n");
    printf("     Knochen                   %d  in %d Datei(en)\n", n_const_bones, n_const_files);
    printf("     davon betroffene Keyframes %d\n", n_const);
    printf("     groesster Fehler          %.4f   zuletzt: %s\n", n_worst_const,
           n_last_const_file[0] ? n_last_const_file : "-");
    printf("\n  b) Drift des Polynommodus  (unvermeidbar, die DC normiert auch nicht nach)\n");
    printf("     Keyframes |norm^2-1|>0.01 %d  (%.4f %%)\n", n_drift,
           n_kf ? 100.0 * n_drift / n_kf : 0.0);
    printf("     groesster Fehler          %.4f   in %s\n", n_worst_drift,
           n_worst_drift_file[0] ? n_worst_drift_file : "-");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "aoa_walk <verzeichnis> [--all] [--top N]\n"); return 1; }
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) g_all = 1;
        else if (!strcmp(argv[i], "--top") && i + 1 < argc) g_top = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--rates")) g_rates = 1;
        else if (!strcmp(argv[i], "--norms")) g_norms = 1;
        else { fprintf(stderr, "unbekannte Option: %s\n", argv[i]); return 1; }
    }
    if (g_rates) return rates(argv[1]);
    if (g_norms) return norms(argv[1]);
    walk(argv[1]);

    long long tot_b = 0, tot_s = 0;
    int clean = 0, tail = 0;
    for (int i = 0; i < g_n; i++) {
        tot_b += g_rows[i].bytes;
        tot_s += g_rows[i].size;
        if (!g_rows[i].resyncs) clean++;
        /* (437) korrigiert (436): der "Rest hinter EOA_" war KEINE Normalitaet
         * wie `USRN`/`USRC` bei `.AOB`, sondern die zweite Bildratenfassung.
         * (436) hat ihn als "normal, kein Befund" abgehakt, ohne ihn zu
         * oeffnen -- das war eine Vermutung mit Etikett. Jetzt zaehlt die
         * Zeile nur noch Ungelesenes INNERHALB des gewaehlten Blocks. */
        if (g_rows[i].size - g_rows[i].end > 8) tail++;
        if (g_all)
            printf("%-64s %7d B in %3d Spruengen, erste '%s' bei 0x%x, Ende 0x%x von 0x%x\n",
                   g_rows[i].path, g_rows[i].bytes, g_rows[i].resyncs,
                   g_rows[i].tag[0] ? g_rows[i].tag : "-", g_rows[i].first,
                   g_rows[i].end, g_rows[i].size);
    }
    qsort(g_rows, (size_t)g_n, sizeof(Row), by_bytes);
    if (!g_all) {
        printf("Die %d Dateien mit den meisten uebersprungenen Bytes:\n", g_top);
        for (int i = 0; i < g_n && i < g_top && g_rows[i].bytes > 0; i++)
            printf("  %7d B (%5.1f%%) in %3d Spruengen, erste '%s' bei 0x%-6x %s\n",
                   g_rows[i].bytes,
                   100.0 * g_rows[i].bytes / (g_rows[i].size ? g_rows[i].size : 1),
                   g_rows[i].resyncs, g_rows[i].tag[0] ? g_rows[i].tag : "-",
                   g_rows[i].first, g_rows[i].path);
    }
    printf("\n.AOA-Dateien gefunden %d\n", g_files);
    printf("  geparst             %d\n", g_n);
    printf("  abgelehnt           %d\n", g_failed);
    printf("  ohne jeden Sprung   %d\n", clean);
    printf("  mit Spruengen       %d\n", g_n - clean);
    printf("  mit ungelesenem Rest im Block %d\n", tail);
    printf("  gelesener Block       %s\n", getenv("HH_AOA_PAL") && *getenv("HH_AOA_PAL") != '0'
                                            ? "2 (50 Hz)" : "1 (60 Hz)");
    printf("uebersprungen gesamt  %lld von %lld Byte (%.3f %%)\n",
           tot_b, tot_s, tot_s ? 100.0 * (double)tot_b / (double)tot_s : 0.0);
    return 0;
}
