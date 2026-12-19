/* GD-ROM-/CD-Abbild lesen.  Siehe disc_image.h. */
#define _DEFAULT_SOURCE
#include "disc_image.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define GD_HD_LBA 45000u

typedef struct {
    char     file[1024];
    long long off;          /* Byteversatz des ersten Sektors in der Datei */
    uint32_t lba;           /* absolute LBA des ersten Sektors der Datei  */
    uint32_t nsect;
    int      sect;          /* 2352 oder 2048 */
    int      data;          /* 1 = Datenspur */
    uint32_t track_lba;     /* Spurbeginn (INDEX 01) */
} Span;

struct DiscImage {
    Span     span[100];
    int      n_span;
    DiscFile *files;
    int      n_files, cap_files;
    uint32_t hd_start;
    FILE    *fh; int fh_span;
    char     tmpdir[512];   /* CHD: entpackte Spuren, beim Schliessen geloescht */
    char     desc[256];
};

/* ---- Hilfen ------------------------------------------------------------- */

static void dir_of(const char *path, char *out, size_t cap)
{
    snprintf(out, cap, "%s", path);
    char *s = strrchr(out, '/');
    if (s) s[1] = 0; else out[0] = 0;
}

static long long file_size(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 ? (long long)st.st_size : -1;
}

static int ends_with(const char *s, const char *e)
{
    size_t a = strlen(s), b = strlen(e);
    return a >= b && strcasecmp(s + a - b, e) == 0;
}

/* naechstes Wort, "..." erlaubt; Rueckgabe Zeiger hinter dem Wort */
static const char *word(const char *p, char *out, size_t cap)
{
    while (*p == ' ' || *p == '\t') p++;
    size_t j = 0;
    if (*p == '"') {
        p++;
        while (*p && *p != '"') { if (j + 1 < cap) out[j++] = *p; p++; }
        if (*p == '"') p++;
    } else {
        while (*p && !isspace((unsigned char)*p)) { if (j + 1 < cap) out[j++] = *p; p++; }
    }
    out[j] = 0;
    return p;
}

static int add_span(DiscImage *d, const char *file, long long off, uint32_t lba, int sect, int data, uint32_t track_lba)
{
    if (d->n_span >= 100) return -1;
    long long fs = file_size(file);
    if (fs < 0) { fprintf(stderr, "[disc] Spurdatei fehlt: %s\n", file); return -1; }
    Span *s = &d->span[d->n_span++];
    snprintf(s->file, sizeof s->file, "%s", file);
    s->off = off; s->lba = lba; s->sect = sect; s->data = data; s->track_lba = track_lba;
    s->nsect = (uint32_t)((fs - off) / sect);
    return 0;
}

/* ---- GDI ---------------------------------------------------------------- */

static int parse_gdi(DiscImage *d, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char dir[1024], line[2048];
    dir_of(path, dir, sizeof dir);
    int n = -1, ok = 0;
    while (fgets(line, sizeof line, f)) {
        char w[1024];
        const char *p = word(line, w, sizeof w);
        if (!w[0]) continue;
        if (n < 0) { n = atoi(w); continue; }
        char lba[32], type[32], sect[32], file[1024], off[32];
        snprintf(lba, sizeof lba, "%s", "");
        p = word(p, lba, sizeof lba);
        p = word(p, type, sizeof type);
        p = word(p, sect, sizeof sect);
        p = word(p, file, sizeof file);
        word(p, off, sizeof off);
        char full[2048];
        snprintf(full, sizeof full, "%s%s", file[0] == '/' ? "" : dir, file);
        int ss = atoi(sect);
        if (ss != 2352 && ss != 2048) { fprintf(stderr, "[disc] GDI: Sektorgroesse %d nicht unterstuetzt\n", ss); fclose(f); return -1; }
        uint32_t l = (uint32_t)strtoul(lba, NULL, 10);
        if (add_span(d, full, atoll(off), l, ss, atoi(type) == 4, l) != 0) { fclose(f); return -1; }
        ok++;
    }
    fclose(f);
    snprintf(d->desc, sizeof d->desc, "GDI, %d Spuren", ok);
    return ok > 0 ? 0 : -1;
}

/* ---- CUE ---------------------------------------------------------------- */

static int parse_cue(DiscImage *d, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char dir[1024], line[2048], cur[2048] = "";
    dir_of(path, dir, sizeof dir);
    uint32_t pos = 0;           /* LBA des naechsten FILE */
    int pending_hd = 0, have_file = 0, tracks = 0;
    int sect = 2352, data = 0;
    uint32_t file_lba = 0;
    while (fgets(line, sizeof line, f)) {
        char w[1024];
        const char *p = word(line, w, sizeof w);
        if (!strcasecmp(w, "REM")) {
            char a[64], b[64];
            p = word(p, a, sizeof a); word(p, b, sizeof b);
            if (!strcasecmp(a, "HIGH-DENSITY")) pending_hd = 1;
        } else if (!strcasecmp(w, "FILE")) {
            word(p, w, sizeof w);
            snprintf(cur, sizeof cur, "%s%s", w[0] == '/' ? "" : dir, w);
            if (pending_hd) { pos = GD_HD_LBA; pending_hd = 0; }
            file_lba = pos;
            long long fs = file_size(cur);
            if (fs < 0) { fprintf(stderr, "[disc] CUE: Spurdatei fehlt: %s\n", cur); fclose(f); return -1; }
            have_file = 1;
        } else if (!strcasecmp(w, "TRACK") && have_file) {
            char nr[16], mode[32];
            p = word(p, nr, sizeof nr); word(p, mode, sizeof mode);
            data = strncasecmp(mode, "AUDIO", 5) != 0;
            sect = strstr(mode, "2048") ? 2048 : 2352;
            tracks++;
        } else if (!strcasecmp(w, "INDEX") && have_file) {
            char nr[16], t[32];
            p = word(p, nr, sizeof nr); word(p, t, sizeof t);
            if (atoi(nr) != 1) continue;
            int mm = 0, ss = 0, ff = 0;
            sscanf(t, "%d:%d:%d", &mm, &ss, &ff);
            uint32_t idx = (uint32_t)((mm * 60 + ss) * 75 + ff);
            /* eine Spur je Datei (Redump); die Datei beginnt bei file_lba */
            if (add_span(d, cur, 0, file_lba, sect, data, file_lba + idx) != 0) { fclose(f); return -1; }
            pos = file_lba + d->span[d->n_span - 1].nsect;
        }
    }
    fclose(f);
    snprintf(d->desc, sizeof d->desc, "CUE, %d Spuren", tracks);
    return d->n_span > 0 ? 0 : -1;
}

/* ---- CHD ueber chdman --------------------------------------------------- */

static void shell_quote(const char *in, char *out, size_t cap)
{
    size_t j = 0;
    if (j + 1 < cap) out[j++] = '\'';
    for (; *in && j + 5 < cap; in++) {
        if (*in == '\'') { memcpy(out + j, "'\\''", 4); j += 4; }
        else out[j++] = *in;
    }
    if (j + 1 < cap) out[j++] = '\'';
    out[j] = 0;
}

static int open_chd(DiscImage *d, const char *path)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(d->tmpdir, sizeof d->tmpdir, "%s/hh_chd_XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(d->tmpdir)) { d->tmpdir[0] = 0; fprintf(stderr, "[disc] kein temporaerer Ordner\n"); return -1; }
    char qin[2048], qout[2048], gdi[1024], cmd[4400];
    snprintf(gdi, sizeof gdi, "%s/disc.gdi", d->tmpdir);
    shell_quote(path, qin, sizeof qin);
    shell_quote(gdi, qout, sizeof qout);
    snprintf(cmd, sizeof cmd, "chdman extractcd -i %s -o %s >/dev/null 2>&1", qin, qout);
    fprintf(stderr, "[disc] CHD: chdman extractcd -> %s\n", d->tmpdir);
    if (system(cmd) != 0 || file_size(gdi) < 0) {
        fprintf(stderr, "[disc] chdman extractcd fehlgeschlagen (installiert? MAME-Werkzeuge) fuer %s\n", path);
        return -1;
    }
    int r = parse_gdi(d, gdi);
    if (r == 0) snprintf(d->desc + strlen(d->desc), sizeof d->desc - strlen(d->desc), " (aus CHD)");
    return r;
}

/* ---- Sektoren ----------------------------------------------------------- */

static const Span *span_for(const DiscImage *d, uint32_t lba, int *idx)
{
    for (int i = 0; i < d->n_span; i++) {
        const Span *s = &d->span[i];
        if (s->data && lba >= s->lba && lba < s->lba + s->nsect) { *idx = i; return s; }
    }
    return NULL;
}

static int read_sector(DiscImage *d, uint32_t lba, unsigned char out[2048])
{
    int i;
    const Span *s = span_for(d, lba, &i);
    if (!s) return -1;
    if (!d->fh || d->fh_span != i) {
        if (d->fh) fclose(d->fh);
        d->fh = fopen(s->file, "rb");
        d->fh_span = i;
        if (!d->fh) return -1;
    }
    long long at = s->off + (long long)(lba - s->lba) * s->sect;
    if (s->sect == 2048) {
        if (fseeko(d->fh, at, SEEK_SET) != 0 || fread(out, 1, 2048, d->fh) != 2048) return -1;
        return 0;
    }
    unsigned char raw[2352];
    if (fseeko(d->fh, at, SEEK_SET) != 0 || fread(raw, 1, 2352, d->fh) != 2352) return -1;
    int skip = raw[15] == 2 ? 24 : 16;         /* Mode 2 Form 1 : Mode 1 */
    memcpy(out, raw + skip, 2048);
    return 0;
}

int disc_read(DiscImage *d, uint32_t lba, uint32_t size, unsigned char *out)
{
    unsigned char buf[2048];
    while (size) {
        if (read_sector(d, lba, buf) != 0) return -1;
        uint32_t n = size < 2048 ? size : 2048;
        memcpy(out, buf, n);
        out += n; size -= n; lba++;
    }
    return 0;
}

int disc_read_ip_bin(DiscImage *d, unsigned char out[32768])
{
    return disc_read(d, d->hd_start, 32768, out);
}

/* ---- ISO 9660 ----------------------------------------------------------- */

static void add_file(DiscImage *d, const char *path, uint32_t lba, uint32_t size)
{
    if (d->n_files == d->cap_files) {
        d->cap_files = d->cap_files ? d->cap_files * 2 : 512;
        d->files = realloc(d->files, (size_t)d->cap_files * sizeof *d->files);
    }
    DiscFile *f = &d->files[d->n_files++];
    snprintf(f->path, sizeof f->path, "%s", path);
    f->lba = lba; f->size = size;
}

static int walk_dir(DiscImage *d, uint32_t lba, uint32_t size, const char *prefix, int depth)
{
    if (depth > 16 || size > (16u << 20)) return -1;
    uint32_t n = (size + 2047) & ~2047u;
    unsigned char *buf = malloc(n ? n : 1);
    if (!buf || disc_read(d, lba, n, buf) != 0) { free(buf); return -1; }
    uint32_t p = 0;
    int r = 0;
    while (p < size) {
        unsigned len = buf[p];
        if (len == 0) { p = (p / 2048 + 1) * 2048; continue; }   /* Rest des Sektors leer */
        if (p + len > n || len < 34) break;
        const unsigned char *rec = buf + p;
        uint32_t elba, esize;
        memcpy(&elba, rec + 2, 4); memcpy(&esize, rec + 10, 4);
        unsigned nl = rec[32];
        int is_dir = rec[25] & 2;
        if (!(nl == 1 && (rec[33] == 0 || rec[33] == 1))) {
            char name[256];
            size_t k = 0;
            for (unsigned i = 0; i < nl && k + 1 < sizeof name; i++) {
                char c = (char)rec[33 + i];
                if (c == ';') break;
                name[k++] = c;
            }
            if (k && name[k - 1] == '.') k--;
            name[k] = 0;
            char path[512];
            snprintf(path, sizeof path, "%s%s%s", prefix, prefix[0] ? "/" : "", name);
            if (is_dir) { if (walk_dir(d, elba, esize, path, depth + 1) != 0) r = -1; }
            else add_file(d, path, elba, esize);
        }
        p += len;
    }
    free(buf);
    return r;
}

/* ---- oeffentlich -------------------------------------------------------- */

DiscImage *disc_open(const char *path)
{
    DiscImage *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->fh_span = -1;
    int r;
    if (ends_with(path, ".gdi"))      r = parse_gdi(d, path);
    else if (ends_with(path, ".cue")) r = parse_cue(d, path);
    else if (ends_with(path, ".chd")) r = open_chd(d, path);
    else { fprintf(stderr, "[disc] unbekanntes Abbild (erwartet .gdi, .cue, .chd): %s\n", path); r = -1; }
    if (r != 0) { disc_close(d); return NULL; }

    /* Datenbereich: erste Datenspur im High-Density-Bereich, sonst die erste */
    int hd = -1;
    for (int i = 0; i < d->n_span; i++)
        if (d->span[i].data && d->span[i].track_lba >= GD_HD_LBA) { hd = i; break; }
    if (hd < 0) for (int i = 0; i < d->n_span; i++) if (d->span[i].data) { hd = i; break; }
    if (hd < 0) { fprintf(stderr, "[disc] keine Datenspur: %s\n", path); disc_close(d); return NULL; }
    d->hd_start = d->span[hd].track_lba;

    unsigned char pvd[2048];
    if (disc_read(d, d->hd_start + 16, 2048, pvd) != 0 || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) {
        fprintf(stderr, "[disc] kein ISO-9660-Primaerdeskriptor bei LBA %u: %s\n", d->hd_start + 16, path);
        disc_close(d); return NULL;
    }
    uint32_t rlba, rsize;
    memcpy(&rlba, pvd + 156 + 2, 4); memcpy(&rsize, pvd + 156 + 10, 4);
    if (walk_dir(d, rlba, rsize, "", 0) != 0) {
        fprintf(stderr, "[disc] Verzeichnisbaum unvollstaendig lesbar: %s\n", path);
        disc_close(d); return NULL;
    }
    size_t l = strlen(d->desc);
    snprintf(d->desc + l, sizeof d->desc - l, ", Daten ab LBA %u, %d Dateien", d->hd_start, d->n_files);
    return d;
}

void disc_close(DiscImage *d)
{
    if (!d) return;
    if (d->fh) fclose(d->fh);
    free(d->files);
    if (d->tmpdir[0]) {                 /* CHD: entpackte Spuren wegraeumen */
        DIR *dh = opendir(d->tmpdir);
        struct dirent *e;
        while (dh && (e = readdir(dh))) {
            if (e->d_name[0] == '.') continue;
            char p[1024];
            snprintf(p, sizeof p, "%s/%s", d->tmpdir, e->d_name);
            unlink(p);
        }
        if (dh) closedir(dh);
        rmdir(d->tmpdir);
    }
    free(d);
}

int             disc_file_count(const DiscImage *d) { return d ? d->n_files : 0; }
const DiscFile *disc_file(const DiscImage *d, int i) { return (d && i >= 0 && i < d->n_files) ? &d->files[i] : NULL; }
const char     *disc_describe(const DiscImage *d) { return d ? d->desc : ""; }
