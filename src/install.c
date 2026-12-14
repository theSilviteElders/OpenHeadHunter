/* Installationsverzeichnis, Schritt 1: aus entpackten Disc-Ordnern.
 * Siehe install.h und docs/features.md. */
#define _DEFAULT_SOURCE
#include "install.h"
#include "disc_image.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>

#define INST_PATH 1024

/* ---- kleine Helfer ------------------------------------------------------ */

static uint64_t fnv64(const unsigned char *p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; }
    return h;
}

static unsigned char *read_all(const char *path, size_t *out_n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0) { fclose(f); return NULL; }
    rewind(f);
    unsigned char *b = malloc(n > 0 ? (size_t)n : 1);
    if (!b) { fclose(f); return NULL; }
    if (n > 0 && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f);
    *out_n = (size_t)n;
    return b;
}

static int mkdirs(const char *dir)
{
    char tmp[INST_PATH];
    snprintf(tmp, sizeof tmp, "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int mkdirs_for_file(const char *file)
{
    char d[INST_PATH];
    snprintf(d, sizeof d, "%s", file);
    char *s = strrchr(d, '/');
    if (!s) return 0;
    *s = 0;
    return mkdirs(d);
}

/* Schreiben und zuruecklesen: die installierte Datei muss byte-gleich sein. */
static int write_checked(const char *path, const unsigned char *b, size_t n)
{
    if (mkdirs_for_file(path) != 0) { fprintf(stderr, "[install] Ordner fuer '%s' nicht anlegbar\n", path); return -1; }
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[install] '%s' nicht schreibbar: %s\n", path, strerror(errno)); return -1; }
    if (n && fwrite(b, 1, n, f) != n) { fclose(f); fprintf(stderr, "[install] Schreibfehler '%s'\n", path); return -1; }
    if (fclose(f) != 0) { fprintf(stderr, "[install] Schreibfehler '%s'\n", path); return -1; }
    size_t m = 0;
    unsigned char *r = read_all(path, &m);
    int ok = r && m == n && (n == 0 || memcmp(r, b, n) == 0);
    free(r);
    if (!ok) { fprintf(stderr, "[install] Rueckleseprobe '%s' FEHLGESCHLAGEN\n", path); return -1; }
    return 0;
}

/* Archiv- oder Disc-Pfad -> Installationspfad: ASCII-Buchstaben GROSS, '/',
 * ohne fuehrende Trenner; Bytes >= 0x80 sind Latin-1 (einziger Fall auf
 * beiden Discs: TEXTURE\LAB\FOAJ\xe9_FAKE_2D.PVR) und werden als UTF-8
 * geschrieben, ohne Grossschreibung.  ".." und leere Pfade werden abgelehnt.
 * utf8 = 0: Eingabe ist ein Archivname (Latin-1); 1: schon ein Dateiname
 * vom Dateisystem (UTF-8, Bytes >= 0x80 bleiben). */
static int norm_path_x(const char *in, char *out, size_t cap, int utf8)
{
    size_t j = 0;
    while (*in == '\\' || *in == '/') in++;
    for (; *in && j + 2 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '\\') c = '/';
        if (c >= 0x80 && !utf8) {
            out[j++] = (char)(0xc0 | (c >> 6));
            out[j++] = (char)(0x80 | (c & 0x3f));
            continue;
        }
        out[j++] = (char)(c < 0x80 ? toupper(c) : c);
    }
    out[j] = 0;
    if (!j || *in) return -1;
    if (strstr(out, "../") || strcmp(out, "..") == 0 || strstr(out, "/..")) return -1;
    return 0;
}
static int norm_path(const char *in, char *out, size_t cap) { return norm_path_x(in, out, cap, 0); }

/* ---- Tabelle der installierten data/-Dateien ---------------------------- */

typedef struct { char *key; uint64_t h; size_t n; char *quelle; } Slot;
#define TAB_BITS 16
static Slot  g_tab[1u << TAB_BITS];
static int   g_n_files, g_n_dups, g_n_conflicts, g_n_errors, g_n_shadowed;
static size_t g_bytes;

static uint32_t key_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static void tab_reset(void)
{
    for (size_t i = 0; i < (1u << TAB_BITS); i++) { free(g_tab[i].key); free(g_tab[i].quelle); }
    memset(g_tab, 0, sizeof g_tab);
    g_n_files = g_n_dups = g_n_conflicts = g_n_errors = g_n_shadowed = 0;
    g_bytes = 0;
}

/* Eine Datei nach data/<rel>.  Gleicher Pfad, gleicher Inhalt = Doppelung,
 * nichts zu tun; gleicher Pfad, anderer Inhalt = Konflikt (Fehler). */
static void put_data(const char *ziel, const char *rel, const unsigned char *b, size_t n, const char *quelle)
{
    uint64_t h = fnv64(b, n);
    uint32_t i = key_hash(rel) & ((1u << TAB_BITS) - 1);
    while (g_tab[i].key) {
        if (strcmp(g_tab[i].key, rel) == 0) {
            if (g_tab[i].h == h && g_tab[i].n == n) { g_n_dups++; return; }
            /* Lose Disc-Datei gegen Archiveintrag: das ROM liest die Disc-
             * Fassung (FUN_8c07b3b8 setzt _DAT_8c147b6c = 0, FUN_8c0a1ff8
             * geht dann ueber gdFs).  Die Archivfassung wandert nach
             * shadowed/<archiv>/, die Disc-Fassung nach data/. */
            if (strstr(quelle, " lose") && !strstr(g_tab[i].quelle, " lose")) {
                char path[INST_PATH], old[INST_PATH];
                snprintf(path, sizeof path, "%s/data/%s", ziel, rel);
                snprintf(old, sizeof old, "%s/shadowed/%s/%s", ziel, g_tab[i].quelle, rel);
                size_t on = 0;
                unsigned char *ob = read_all(path, &on);
                if (!ob || write_checked(old, ob, on) != 0 || write_checked(path, b, n) != 0) {
                    free(ob); g_n_errors++; return;
                }
                free(ob);
                fprintf(stderr, "[install] %s: Disc-Fassung (%zu Byte) gilt, Archivfassung aus %s (%zu Byte) -> shadowed/\n",
                        rel, n, g_tab[i].quelle, g_tab[i].n);
                g_bytes += n - g_tab[i].n;
                g_tab[i].h = h; g_tab[i].n = n;
                free(g_tab[i].quelle); g_tab[i].quelle = strdup(quelle);
                g_n_shadowed++;
                return;
            }
            if (!strstr(quelle, " lose") && strstr(g_tab[i].quelle, " lose")) {
                char old[INST_PATH];   /* gleicher Fall, Archiv kommt nach der Disc-Datei */
                snprintf(old, sizeof old, "%s/shadowed/%s/%s", ziel, quelle, rel);
                if (write_checked(old, b, n) != 0) { g_n_errors++; return; }
                fprintf(stderr, "[install] %s: Disc-Fassung gilt, Archivfassung aus %s (%zu Byte) -> shadowed/\n", rel, quelle, n);
                g_n_shadowed++;
                return;
            }
            g_n_conflicts++;
            fprintf(stderr, "[install] KONFLIKT %s: %zu Byte aus %s, %zu Byte aus %s\n",
                    rel, g_tab[i].n, g_tab[i].quelle, n, quelle);
            return;
        }
        i = (i + 1) & ((1u << TAB_BITS) - 1);
    }
    if (g_n_files + 1 >= (int)(1u << TAB_BITS) * 3 / 4) { fprintf(stderr, "[install] Tabelle voll\n"); g_n_errors++; return; }
    char path[INST_PATH];
    snprintf(path, sizeof path, "%s/data/%s", ziel, rel);
    if (write_checked(path, b, n) != 0) { g_n_errors++; return; }
    g_tab[i].key = strdup(rel); g_tab[i].h = h; g_tab[i].n = n; g_tab[i].quelle = strdup(quelle);
    g_n_files++;
    g_bytes += n;
}

/* ---- AHF-Archive -------------------------------------------------------- */

/* Kopf: "AHFF", u32 Version, u32 Anzahl, u32 Groesse der Namenstabelle; ab
 * 16 je Eintrag u32 Versatz, u32 Groesse, u32 0, Pfad mit Null, auf 4
 * ausgerichtet (wie tools/unpack_ahf.py). */
static int install_ahf_buf(const char *ziel, int disc, const unsigned char *d, size_t n,
                           const char *ahf_name, int *n_entries)
{
    if (n < 16 || memcmp(d, "AHFF", 4) != 0) {
        fprintf(stderr, "[install] '%s': kein AHFF-Kopf\n", ahf_name); return -1;
    }
    uint32_t ver, cnt;
    memcpy(&ver, d + 4, 4); memcpy(&cnt, d + 8, 4);

    char base[256];
    snprintf(base, sizeof base, "%s", ahf_name);
    char *dot = strrchr(base, '.');
    if (dot) *dot = 0;
    for (char *p = base; *p; p++) *p = (char)toupper((unsigned char)*p);
    char lst[INST_PATH];
    snprintf(lst, sizeof lst, "%s/archives/cd%d/%s.lst", ziel, disc, base);
    if (mkdirs_for_file(lst) != 0) return -1;
    FILE *lf = fopen(lst, "w");
    if (!lf) return -1;
    fprintf(lf, "# AHF %s disc %d version %u entries %u\n# index size path (size -1 = Daten ausserhalb des Archivs)\n",
            ahf_name, disc, (unsigned)ver, (unsigned)cnt);

    size_t off = 16;
    char quelle[INST_PATH];
    snprintf(quelle, sizeof quelle, "cd%d/%s", disc, ahf_name);
    for (uint32_t i = 0; i < cnt; i++) {
        if (off + 13 > n) { fprintf(stderr, "[install] %s: Namenstabelle endet bei Eintrag %u\n", ahf_name, (unsigned)i); g_n_errors++; break; }
        uint32_t o, s;
        memcpy(&o, d + off, 4); memcpy(&s, d + off + 4, 4);
        const char *p = (const char *)d + off + 12;
        const char *e = memchr(p, 0, n - (off + 12));
        if (!e) { fprintf(stderr, "[install] %s: Pfad ohne Ende\n", ahf_name); g_n_errors++; break; }
        size_t len = (size_t)(e + 1 - (const char *)(d + off));
        off += (len + 3) & ~(size_t)3;

        char rel[INST_PATH];
        int valid = (size_t)o + s <= n;     /* 7 Eintraege haben Groesse 0: echte leere Dateien */
        if (norm_path(p, rel, sizeof rel) != 0) {
            fprintf(stderr, "[install] %s: Pfad '%s' abgelehnt\n", ahf_name, p); g_n_errors++; continue;
        }
        {   /* Originalschreibweise, Latin-1 -> UTF-8 */
            char u[INST_PATH]; size_t k = 0;
            for (const unsigned char *q = (const unsigned char *)p; *q && k + 3 < sizeof u; q++) {
                if (*q < 0x80) u[k++] = (char)*q;
                else { u[k++] = (char)(0xc0 | (*q >> 6)); u[k++] = (char)(0x80 | (*q & 0x3f)); }
            }
            u[k] = 0;
            fprintf(lf, "%u %ld %s\n", (unsigned)i, valid ? (long)s : -1L, u);
        }
        if (valid) put_data(ziel, rel, d + o, s, quelle);
    }
    fclose(lf);
    *n_entries = (int)cnt;
    return 0;
}

static int install_ahf(const char *ziel, int disc, const char *ahf_path, const char *ahf_name, int *n_entries)
{
    size_t n = 0;
    unsigned char *d = read_all(ahf_path, &n);
    if (!d) { fprintf(stderr, "[install] '%s' nicht lesbar\n", ahf_path); return -1; }
    int r = install_ahf_buf(ziel, disc, d, n, ahf_name, n_entries);
    free(d);
    return r;
}

/* ---- Disc-Ordner -------------------------------------------------------- */

static int g_n_loose, g_n_root, g_n_ahf, g_n_entries;

/* Eine lose Disc-Datei: Wurzel -> discN/, sonst data/.  sub = Disc-Pfad mit
 * '/'; utf8 = 1, wenn der Name vom Dateisystem kommt (sonst ISO, ASCII). */
static void put_loose(const char *ziel, int disc, const char *sub, const unsigned char *b, size_t n, int utf8)
{
    char np[INST_PATH];
    if (norm_path_x(sub, np, sizeof np, utf8) != 0) { g_n_errors++; return; }
    if (!strchr(np, '/')) {      /* Disc-Wurzel: je Disc verschieden (1ST_READ.BIN, IP.BIN) */
        char out[INST_PATH];
        snprintf(out, sizeof out, "%s/disc%d/%s", ziel, disc, np);
        if (write_checked(out, b, n) != 0) g_n_errors++; else g_n_root++;
    } else {
        char q[INST_PATH];
        snprintf(q, sizeof q, "cd%d lose", disc);
        int before = g_n_files;
        put_data(ziel, np, b, n, q);
        if (g_n_files > before) g_n_loose++;
    }
}

static void walk_loose(const char *ziel, int disc, const char *root, const char *rel)
{
    char dir[INST_PATH];
    snprintf(dir, sizeof dir, "%s%s%s", root, rel[0] ? "/" : "", rel);
    DIR *dh = opendir(dir);
    if (!dh) return;
    struct dirent *de;
    while ((de = readdir(dh))) {
        if (de->d_name[0] == '.') continue;
        char sub[INST_PATH], full[INST_PATH];
        snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", de->d_name);
        snprintf(full, sizeof full, "%s/%s", root, sub);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!rel[0] && strcasecmp(de->d_name, "AHFDATA") == 0) continue;   /* die Archive gehen ueber install_ahf */
            walk_loose(ziel, disc, root, sub);
            continue;
        }
        if (!S_ISREG(st.st_mode)) continue;
        size_t n = 0;
        unsigned char *b = read_all(full, &n);
        if (!b) { fprintf(stderr, "[install] '%s' nicht lesbar\n", full); g_n_errors++; continue; }
        put_loose(ziel, disc, sub, b, n, 1);
        free(b);
    }
    closedir(dh);
}

/* "GD-ROM1/2" in IP.BIN +0x20.. */
static int disc_number_buf(const unsigned char *b, size_t n, int fallback)
{
    for (size_t i = 0; i + 9 < n && i < 0x100; i++)
        if (memcmp(b + i, "GD-ROM", 6) == 0 && isdigit(b[i + 6])) return b[i + 6] - '0';
    return fallback;
}

static int disc_number(const char *root, int fallback)
{
    char p[INST_PATH];
    snprintf(p, sizeof p, "%s/IP.BIN", root);
    size_t n = 0;
    unsigned char *b = read_all(p, &n);
    if (!b) return fallback;
    int d = disc_number_buf(b, n, fallback);
    free(b);
    return d;
}

/* ---- Disc-Abbild (GDI, CUE/BIN, CHD) ------------------------------------ */

static int is_ahf_in_ahfdata(const char *path, const char **name)
{
    const char *s = strchr(path, '/');
    size_t l = strlen(path);
    if (!s || strchr(s + 1, '/') || (size_t)(s - path) != 7 || strncasecmp(path, "AHFDATA", 7) != 0) return 0;
    if (l < 5 || strcasecmp(path + l - 4, ".AHF") != 0) return 0;
    *name = s + 1;
    return 1;
}

static int install_image(const char *ziel, const char *image, int fallback_disc)
{
    DiscImage *di = disc_open(image);
    if (!di) return -1;
    unsigned char ip[32768];
    if (disc_read_ip_bin(di, ip) != 0) { fprintf(stderr, "[install] IP.BIN nicht lesbar\n"); disc_close(di); return -1; }
    int disc = disc_number_buf(ip, sizeof ip, fallback_disc);
    fprintf(stderr, "[install] Disc %d aus Abbild '%s' (%s)\n", disc, image, disc_describe(di));
    put_loose(ziel, disc, "IP.BIN", ip, sizeof ip, 0);       /* Sektoren 0..15, nicht im Dateisystem */

    /* wie bei Ordnern: erst die Archive (Namen sortiert), dann alles andere */
    for (int pass = 0; pass < 2; pass++) {
        int nf = disc_file_count(di);
        int *order = malloc(sizeof(int) * (nf ? nf : 1));
        int k = 0;
        for (int i = 0; i < nf; i++) {
            const char *nm;
            if (is_ahf_in_ahfdata(disc_file(di, i)->path, &nm) == (pass == 0)) order[k++] = i;
        }
        for (int a = 1; a < k; a++)          /* Einfuegesortierung nach Pfad */
            for (int b = a; b > 0 && strcmp(disc_file(di, order[b - 1])->path, disc_file(di, order[b])->path) > 0; b--) {
                int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t;
            }
        for (int j = 0; j < k; j++) {
            const DiscFile *f = disc_file(di, order[j]);
            unsigned char *b = malloc(f->size ? f->size : 1);
            if (!b || disc_read(di, f->lba, f->size, b) != 0) {
                fprintf(stderr, "[install] %s: Lesefehler im Abbild\n", f->path); free(b); g_n_errors++; continue;
            }
            const char *nm;
            if (pass == 0 && is_ahf_in_ahfdata(f->path, &nm)) {
                int ne = 0;
                if (install_ahf_buf(ziel, disc, b, f->size, nm, &ne) == 0) { g_n_ahf++; g_n_entries += ne; }
                else g_n_errors++;
            } else {
                put_loose(ziel, disc, f->path, b, f->size, 0);
            }
            free(b);
        }
        free(order);
    }
    disc_close(di);
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int install_disc(const char *ziel, const char *root, int disc)
{
    char ahfdir[INST_PATH] = "";
    DIR *dh = opendir(root);
    if (!dh) { fprintf(stderr, "[install] Quelle '%s' nicht lesbar\n", root); return -1; }
    struct dirent *de;
    while ((de = readdir(dh)))
        if (strcasecmp(de->d_name, "AHFDATA") == 0) snprintf(ahfdir, sizeof ahfdir, "%s/%s", root, de->d_name);
    closedir(dh);
    if (!ahfdir[0]) { fprintf(stderr, "[install] '%s' hat keinen Ordner AHFDATA\n", root); return -1; }

    /* Archive in fester (sortierter) Reihenfolge, damit zwei Laeufe gleich sind */
    char *names[512]; int nn = 0;
    dh = opendir(ahfdir);
    while (dh && (de = readdir(dh)) && nn < 512) {
        size_t l = strlen(de->d_name);
        if (l > 4 && strcasecmp(de->d_name + l - 4, ".AHF") == 0) names[nn++] = strdup(de->d_name);
    }
    if (dh) closedir(dh);
    qsort(names, nn, sizeof names[0], cmp_str);
    for (int i = 0; i < nn; i++) {
        char p[INST_PATH]; int ne = 0;
        snprintf(p, sizeof p, "%s/%s", ahfdir, names[i]);
        if (install_ahf(ziel, disc, p, names[i], &ne) == 0) { g_n_ahf++; g_n_entries += ne; }
        else g_n_errors++;
        free(names[i]);
    }
    walk_loose(ziel, disc, root, "");
    return 0;
}

/* install.txt: Zaehler und je data/-Datei Pruefsumme, Groesse, Pfad, Quelle */
static int cmp_slot(const void *a, const void *b)
{
    const Slot *x = *(const Slot *const *)a, *y = *(const Slot *const *)b;
    return strcmp(x->key, y->key);
}

static void write_manifest(const char *ziel, int n_src, char **src)
{
    /* Nur ein fehlerfreier Lauf schreibt install.txt (daran erkennt vfs.c
     * die Installation); sonst bleibt eine vorhandene stehen. */
    char p[INST_PATH];
    snprintf(p, sizeof p, "%s/%s", ziel, (g_n_errors || g_n_conflicts) ? "install_fehler.txt" : "install.txt");
    FILE *f = fopen(p, "w");
    if (!f) { g_n_errors++; return; }
    fprintf(f, "# Headhunter-Installation (aus Disc-Abbildern oder entpackten Disc-Ordnern)\n");
    for (int i = 0; i < n_src; i++) fprintf(f, "quelle %s\n", src[i]);
    fprintf(f, "archive %d\neintraege %d\ndateien %d\nbytes %zu\ndoppelungen %d\nlose %d\nwurzel %d\nverdeckt %d\nkonflikte %d\nfehler %d\n",
            g_n_ahf, g_n_entries, g_n_files, g_bytes, g_n_dups, g_n_loose, g_n_root, g_n_shadowed, g_n_conflicts, g_n_errors);
    fprintf(f, "# fnv64 groesse pfad quelle\n");
    Slot **v = malloc(sizeof *v * (g_n_files ? g_n_files : 1));
    int k = 0;
    for (size_t i = 0; i < (1u << TAB_BITS); i++) if (g_tab[i].key) v[k++] = &g_tab[i];
    qsort(v, k, sizeof *v, cmp_slot);
    for (int i = 0; i < k; i++)
        fprintf(f, "%016llx %zu %s %s\n", (unsigned long long)v[i]->h, v[i]->n, v[i]->key, v[i]->quelle);
    free(v);
    fclose(f);
}

int install_run(int n_src, char **src, const char *ziel)
{
    if (!ziel || !ziel[0]) ziel = "install";
    tab_reset();
    g_n_loose = g_n_root = g_n_ahf = g_n_entries = 0;
    if (mkdirs(ziel) != 0) { fprintf(stderr, "[install] Ziel '%s' nicht anlegbar\n", ziel); return 2; }
    /* CHD-Spuren (1,3 GB je Disc) neben dem Ziel entpacken statt in /tmp,
     * das oft im Arbeitsspeicher liegt; ein gesetztes TMPDIR gilt weiter. */
    if (!getenv("TMPDIR")) setenv("TMPDIR", ziel, 1);
    for (int i = 0; i < n_src; i++) {
        struct stat st;
        if (stat(src[i], &st) == 0 && S_ISDIR(st.st_mode)) {
            int disc = disc_number(src[i], i + 1);
            fprintf(stderr, "[install] Disc %d aus Ordner '%s'\n", disc, src[i]);
            if (install_disc(ziel, src[i], disc) != 0) g_n_errors++;
        } else if (install_image(ziel, src[i], i + 1) != 0) {
            g_n_errors++;
        }
    }
    write_manifest(ziel, n_src, src);
    fprintf(stderr, "[install] %d Archive, %d Eintraege -> %d Dateien in data/ (%.1f MB), %d Doppelungen, "
                    "%d lose Dateien, %d Wurzeldateien, %d verdeckte Archivfassungen, %d Konflikte, %d Fehler\n",
            g_n_ahf, g_n_entries, g_n_files, g_bytes / 1e6, g_n_dups, g_n_loose, g_n_root, g_n_shadowed, g_n_conflicts, g_n_errors);
    return (g_n_conflicts || g_n_errors) ? 1 : 0;
}

int install_main(int argc, char **argv)
{
    int is = 0;
    for (int i = 1; i < argc; i++) if (strcmp(argv[i], "--install") == 0) is = 1;
    if (!is) return -1;
    char *src[8]; int ns = 0;
    const char *ziel = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--install") == 0) continue;
        if (strcmp(argv[i], "--install-dir") == 0 && i + 1 < argc) { ziel = argv[++i]; continue; }
        if (argv[i][0] == '-') { fprintf(stderr, "[install] unbekannte Option '%s'\n", argv[i]); return 2; }
        if (ns < 8) src[ns++] = argv[i];
    }
    if (!ns) {
        fprintf(stderr, "Aufruf: headhunter --install <quelle> [<quelle>] [--install-dir <ziel>]\n"
                        "  quelle = Disc-Abbild (.gdi, .cue, .chd ueber chdman) oder entpackter Disc-Ordner\n"
                        "  z. B. headhunter --install \"Disc 1.gdi\" \"Disc 2.gdi\"\n"
                        "       headhunter --install ../dump_v2/cd1 ../dump_v2/cd2\n");
        return 2;
    }
    return install_run(ns, src, ziel);
}
