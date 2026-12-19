/* Installationsverzeichnis, Schritt 2: virtuelles Dateisystem ueber install/.
 * Siehe vfs.h. */
#define _DEFAULT_SOURCE
#include "vfs.h"

#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define VP 1024

static int  g_active = 0;
static char g_inst[512];
static char g_view[600];
static size_t g_view_len;

/* ---- kleine Hashtabelle Zeichenkette -> Wert ---------------------------- */

typedef struct { char *k; void *v; } HEnt;
typedef struct { HEnt *e; size_t cap, n; } Hash;

static uint32_t hstr(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static void h_grow(Hash *h);
static void *h_get(const Hash *h, const char *k)
{
    if (!h->cap) return NULL;
    size_t i = hstr(k) & (h->cap - 1);
    while (h->e[i].k) {
        if (strcmp(h->e[i].k, k) == 0) return h->e[i].v;
        i = (i + 1) & (h->cap - 1);
    }
    return NULL;
}
/* fuegt nur ein, wenn neu; Rueckgabe 1 = eingefuegt */
static int h_put(Hash *h, const char *k, void *v)
{
    if ((h->n + 1) * 2 > h->cap) h_grow(h);
    size_t i = hstr(k) & (h->cap - 1);
    while (h->e[i].k) {
        if (strcmp(h->e[i].k, k) == 0) return 0;
        i = (i + 1) & (h->cap - 1);
    }
    h->e[i].k = strdup(k); h->e[i].v = v; h->n++;
    return 1;
}
static void h_grow(Hash *h)
{
    size_t nc = h->cap ? h->cap * 2 : 4096;
    HEnt *old = h->e; size_t oc = h->cap;
    h->e = calloc(nc, sizeof(HEnt)); h->cap = nc; h->n = 0;
    for (size_t i = 0; i < oc; i++)
        if (old[i].k) {
            size_t j = hstr(old[i].k) & (nc - 1);
            while (h->e[j].k) j = (j + 1) & (nc - 1);
            h->e[j] = old[i]; h->n++;
        }
    free(old);
}

/* ---- Index ------------------------------------------------------------- */

typedef struct { char *vrel; char *key; long size; } VEnt;   /* vrel = "ARCH/rest" */
typedef struct { char *name; int n, cap; int *ent; } Arch;

static VEnt *g_ve;  static int g_ve_n, g_ve_cap;
static Arch *g_ar;  static int g_ar_n, g_ar_cap;
static Hash  g_vfile;   /* vrel -> VEnt* (+1)       */
static Hash  g_vdir;    /* "ARCH" und "ARCH/dir"    */
static Hash  g_arch;    /* ARCH -> Arch* index (+1) */
static Hash  g_mods;    /* SCHLUESSEL -> echter Pfad */
static int   g_mod_n;

/* Archivpfad (UTF-8 aus der .lst) -> data/-Schluessel, wie install.c */
static void data_key(const char *p, char *out, size_t cap)
{
    size_t j = 0;
    while (*p == '\\' || *p == '/') p++;
    for (; *p && j + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '\\') c = '/';
        out[j++] = (char)(c < 0x80 ? toupper(c) : c);
    }
    out[j] = 0;
}

static void upper_ascii(char *s) { for (; *s; s++) if ((unsigned char)*s < 0x80) *s = (char)toupper((unsigned char)*s); }

static int read_lines(const char *path, void (*cb)(char *line, void *u), void *u)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char line[VP + 64];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
        if (line[0] && line[0] != '#') cb(line, u);
    }
    fclose(f);
    return 0;
}

static void add_view_line(char *line, void *u)
{
    Arch *a = &g_ar[(intptr_t)u];
    char *s1 = strchr(line, ' '); if (!s1) return;
    char *s2 = strchr(s1 + 1, ' '); if (!s2) return;
    long size = strtol(s1 + 1, NULL, 10);
    const char *p = s2 + 1;
    /* wie tools/unpack_ahf.py: nur Eintraege mit Daten, fuehrendes
     * HEADHUNTER\ weg, sonst Originalschreibweise */
    if (size <= 0) return;
    const char *rest = strncmp(p, "HEADHUNTER\\", 11) == 0 ? p + 11 : p;
    char vrel[VP];
    int k = snprintf(vrel, sizeof vrel, "%s/%s", a->name, rest);
    if (k <= 0 || k >= (int)sizeof vrel) return;
    for (char *q = vrel; *q; q++) if (*q == '\\') *q = '/';
    if (h_get(&g_vfile, vrel)) return;
    if (g_ve_n == g_ve_cap) { g_ve_cap = g_ve_cap ? g_ve_cap * 2 : 65536; g_ve = realloc(g_ve, g_ve_cap * sizeof *g_ve); }
    char key[VP];
    data_key(p, key, sizeof key);
    g_ve[g_ve_n].vrel = strdup(vrel); g_ve[g_ve_n].key = strdup(key); g_ve[g_ve_n].size = size;
    h_put(&g_vfile, vrel, (void *)(intptr_t)(g_ve_n + 1));
    if (a->n == a->cap) { a->cap = a->cap ? a->cap * 2 : 256; a->ent = realloc(a->ent, a->cap * sizeof(int)); }
    a->ent[a->n++] = g_ve_n;
    g_ve_n++;
    for (char *q = strrchr(vrel, '/'); q; q = strrchr(vrel, '/')) { *q = 0; h_put(&g_vdir, vrel, (void *)1); }
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static int list_dir_sorted(const char *dir, char ***out)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0, cap = 0; char **v = NULL;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (n == cap) { cap = cap ? cap * 2 : 64; v = realloc(v, cap * sizeof *v); }
        v[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(v, n, sizeof *v, cmp_str);
    *out = v;
    return n;
}

static void load_archives(int disc)
{
    char dir[VP];
    snprintf(dir, sizeof dir, "%s/archives/cd%d", g_inst, disc);
    char **names = NULL;
    int n = list_dir_sorted(dir, &names);
    for (int i = 0; i < n; i++) {
        size_t l = strlen(names[i]);
        if (l > 4 && strcasecmp(names[i] + l - 4, ".lst") == 0) {
            char an[256];
            snprintf(an, sizeof an, "%.*s", (int)(l - 4), names[i]);
            upper_ascii(an);
            if (!h_get(&g_arch, an)) {     /* auf beiden Discs: gleich, cd1 gilt */
                if (g_ar_n == g_ar_cap) { g_ar_cap = g_ar_cap ? g_ar_cap * 2 : 256; g_ar = realloc(g_ar, g_ar_cap * sizeof *g_ar); }
                memset(&g_ar[g_ar_n], 0, sizeof g_ar[0]);
                g_ar[g_ar_n].name = strdup(an);
                h_put(&g_arch, an, (void *)(intptr_t)(g_ar_n + 1));
                h_put(&g_vdir, an, (void *)1);
                char p[VP];
                snprintf(p, sizeof p, "%s/%s", dir, names[i]);
                read_lines(p, add_view_line, (void *)(intptr_t)g_ar_n);
                g_ar_n++;
            }
        }
        free(names[i]);
    }
    free(names);
}

/* Liefert die Zahl der Dateien des Mods (auch die, die ein Mod mit hoeherem
 * Vorrang schon belegt hat); *won = davon neu eingetragene. */
static int walk_mod(const char *root, const char *rel, int *won)
{
    char dir[VP];
    snprintf(dir, sizeof dir, "%s%s%s", root, rel[0] ? "/" : "", rel);
    char **names = NULL;
    int n = list_dir_sorted(dir, &names), files = 0;
    for (int i = 0; i < n; i++) {
        char sub[VP], full[VP];
        snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "", names[i]);
        snprintf(full, sizeof full, "%s/%s", root, sub);
        struct stat st;
        if (stat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode)) files += walk_mod(root, sub, won);
            else if (S_ISREG(st.st_mode)) {
                char key[VP];
                snprintf(key, sizeof key, "%s", sub);
                upper_ascii(key);
                files++;
                if (h_put(&g_mods, key, strdup(full))) {
                    if (++*won <= 20) fprintf(stderr, "[vfs] Mod: %s -> %s\n", key, full);
                }
            }
        }
        free(names[i]);
    }
    free(names);
    return files;
}

static int g_wanted = 0;
void vfs_want(void) { g_wanted = 1; }

static char g_cfg_dir[512], g_cfg_mods[2048];
void vfs_configure(const char *install_dir, const char *mods)
{
    snprintf(g_cfg_dir, sizeof g_cfg_dir, "%s", install_dir ? install_dir : "");
    snprintf(g_cfg_mods, sizeof g_cfg_mods, "%s", mods ? mods : "");
}

typedef struct { char name[256]; int active, files, won; } ModInfo;
static ModInfo g_modinfo[256];
static int     g_modinfo_n;

static int mod_index(const char *name)
{
    for (int i = 0; i < g_modinfo_n; i++) if (strcasecmp(g_modinfo[i].name, name) == 0) return i;
    return -1;
}

/* Reihenfolge nach headhunter.cfg `mods`: genannte zuerst, "-name" aus,
 * "-*" alle nicht genannten aus, Rest alphabetisch. */
static void load_mods(void)
{
    char mroot[VP];
    snprintf(mroot, sizeof mroot, "%s/mods", g_inst);
    char **avail = NULL;
    int na = list_dir_sorted(mroot, &avail);
    int isdir[256] = {0};
    for (int i = 0; i < na && i < 256; i++) {
        char r[VP]; struct stat st;
        snprintf(r, sizeof r, "%s/%s", mroot, avail[i]);
        isdir[i] = stat(r, &st) == 0 && S_ISDIR(st.st_mode);
    }
    int all_off = 0;
    char list[2048];
    snprintf(list, sizeof list, "%s", g_cfg_mods);
    /* 1. genannte, in Listenreihenfolge */
    for (char *t = strtok(list, ";"); t; t = strtok(NULL, ";")) {
        while (*t == ' ') t++;
        size_t l = strlen(t);
        while (l && t[l-1] == ' ') t[--l] = 0;
        if (!*t) continue;
        int off = (*t == '-');
        const char *nm = off ? t + 1 : t;
        if (off && strcmp(nm, "*") == 0) { all_off = 1; continue; }
        int k = -1;
        for (int i = 0; i < na && i < 256; i++) if (isdir[i] && strcasecmp(avail[i], nm) == 0) k = i;
        if (k < 0) { fprintf(stderr, "[vfs] Mod '%s' aus headhunter.cfg nicht in %s -- uebergangen\n", nm, mroot); continue; }
        if (mod_index(avail[k]) >= 0 || g_modinfo_n >= 256) continue;
        ModInfo *m = &g_modinfo[g_modinfo_n++];
        snprintf(m->name, sizeof m->name, "%s", avail[k]);
        m->active = !off;
    }
    /* 2. nicht genannte, alphabetisch */
    for (int i = 0; i < na && i < 256; i++) {
        if (isdir[i] && mod_index(avail[i]) < 0 && g_modinfo_n < 256) {
            ModInfo *m = &g_modinfo[g_modinfo_n++];
            snprintf(m->name, sizeof m->name, "%s", avail[i]);
            m->active = !all_off;
        }
    }
    for (int i = 0; i < na; i++) free(avail[i]);
    free(avail);
    /* 3. eintragen; der erste Mod mit einem Pfad gewinnt */
    for (int i = 0; i < g_modinfo_n; i++) {
        ModInfo *m = &g_modinfo[i];
        if (!m->active) continue;
        char r[VP];
        snprintf(r, sizeof r, "%s/%s", mroot, m->name);
        m->files = walk_mod(r, "", &m->won);
        g_mod_n++;
        fprintf(stderr, "[vfs] Mod %d '%s': %d Dateien, davon %d wirksam\n", g_mod_n, m->name, m->files, m->won);
    }
}

void vfs_init(void)
{
    static int done = 0;
    if (!g_wanted || done) return;
    done = 1;
    const char *off = getenv("HH_INSTALL");
    if (off && strcmp(off, "0") == 0) return;
    const char *cand[4] = { getenv("HH_INSTALL_DIR"), g_cfg_dir, "install", "../install" };
    for (int i = 0; i < 4 && !g_active; i++) {
        if (!cand[i] || !cand[i][0]) continue;
        char p[VP];
        snprintf(p, sizeof p, "%s/install.txt", cand[i]);
        FILE *f = fopen(p, "rb");
        if (!f) {
            if (i < 2) fprintf(stderr, "[vfs] keine Installation in '%s' (install.txt fehlt)\n", cand[i]);
            continue;
        }
        fclose(f);
        snprintf(g_inst, sizeof g_inst, "%s", cand[i]);
        size_t l = strlen(g_inst);
        while (l > 1 && g_inst[l-1] == '/') g_inst[--l] = 0;
        g_active = 1;
    }
    if (!g_active) return;
    /* EIN Pfadbestandteil: mehrere Stellen zerlegen Asset-Pfade als
     * "<wurzel>/<ARCHIV>/<rest>" am ersten '/' (asb_api.c asb_named_res_ahf,
     * Archivwechsel); "install/.view" lieferte dort das Archiv ".view". */
    snprintf(g_view, sizeof g_view, "@install");
    g_view_len = strlen(g_view);
    load_archives(1);
    load_archives(2);
    load_mods();
    fprintf(stderr, "[vfs] Installation '%s': %d Archive, %d Ansichtsdateien, %d Mods aktiv (%zu Moddateien)\n",
            g_inst, g_ar_n, g_ve_n, g_mod_n, g_mods.n);
}

int vfs_mod_info(int i, const char **name, int *active, int *files)
{
    if (i < 0 || i >= g_modinfo_n) return 0;
    if (name) *name = g_modinfo[i].name;
    if (active) *active = g_modinfo[i].active;
    if (files) *files = g_modinfo[i].won;
    return 1;
}

int         vfs_active(void)      { return g_active; }
const char *vfs_install_dir(void) { return g_active ? g_inst : NULL; }
const char *vfs_view_root(void)   { return g_active ? g_view : NULL; }
int         vfs_mod_count(void)   { return g_mod_n; }

/* data/-Schluessel -> echter Pfad (Mod vor data/) */
static void resolve_key(const char *key, char *out, size_t cap)
{
    const char *m = h_get(&g_mods, key);
    if (m) snprintf(out, cap, "%s", m);
    else   snprintf(out, cap, "%s/data/%s", g_inst, key);
}

/* Pfad unter der Ansicht? -> Rest ("" fuer die Wurzel), bereinigt */
static int view_rest(const char *path, char *out, size_t cap)
{
    if (!g_active || strncmp(path, g_view, g_view_len) != 0) return 0;
    const char *r = path + g_view_len;
    if (*r && *r != '/') return 0;
    size_t j = 0;
    while (*r) {
        while (*r == '/') r++;
        if (r[0] == '.' && (r[1] == '/' || r[1] == 0)) { r++; continue; }
        if (!*r) break;
        if (j && j + 1 < cap) out[j++] = '/';
        while (*r && *r != '/' && j + 1 < cap) out[j++] = *r++;
    }
    out[j] = 0;
    return 1;
}

/* Pfad unter <install>/data/ -> Schluessel fuer die Mod-Suche */
static int data_rest(const char *path, char *key, size_t cap)
{
    if (!g_active || !g_mods.n) return 0;
    size_t l = strlen(g_inst);
    if (strncmp(path, g_inst, l) != 0 || strncmp(path + l, "/data/", 6) != 0) return 0;
    snprintf(key, cap, "%s", path + l + 6);
    upper_ascii(key);
    return 1;
}

int vfs_real_path(const char *path, char *out, size_t cap)
{
    char rest[VP];
    if (view_rest(path, rest, sizeof rest)) {
        intptr_t i = (intptr_t)h_get(&g_vfile, rest);
        if (!i) return 0;
        resolve_key(g_ve[i - 1].key, out, cap);
        return 1;
    }
    char key[VP];
    if (data_rest(path, key, sizeof key)) {
        const char *m = h_get(&g_mods, key);
        if (m) { snprintf(out, cap, "%s", m); return 1; }
    }
    snprintf(out, cap, "%s", path);
    return 1;
}

FILE *hh_fopen(const char *path, const char *mode)
{
    if (!path) return NULL;
    if (!g_active) return fopen(path, mode);
    char rest[VP];
    if (view_rest(path, rest, sizeof rest)) {
        if (mode[0] != 'r' || strchr(mode, '+')) { errno = EROFS; return NULL; }
        intptr_t i = (intptr_t)h_get(&g_vfile, rest);
        if (!i) { errno = ENOENT; return NULL; }
        char real[VP];
        resolve_key(g_ve[i - 1].key, real, sizeof real);
        return fopen(real, mode);
    }
    char key[VP];
    if (mode[0] == 'r' && data_rest(path, key, sizeof key)) {
        const char *m = h_get(&g_mods, key);
        if (m) return fopen(m, mode);
    }
    return fopen(path, mode);
}

int hh_stat(const char *path, struct stat *st)
{
    if (!g_active) return stat(path, st);
    char rest[VP];
    if (view_rest(path, rest, sizeof rest)) {
        if (!rest[0] || h_get(&g_vdir, rest)) {
            memset(st, 0, sizeof *st);
            st->st_mode = S_IFDIR | 0555;
            return 0;
        }
        intptr_t i = (intptr_t)h_get(&g_vfile, rest);
        if (!i) { errno = ENOENT; return -1; }
        char real[VP];
        resolve_key(g_ve[i - 1].key, real, sizeof real);
        return stat(real, st);
    }
    char key[VP];
    if (data_rest(path, key, sizeof key)) {
        const char *m = h_get(&g_mods, key);
        if (m) return stat(m, st);
    }
    return stat(path, st);
}

/* ---- Verzeichnisse ------------------------------------------------------ */

struct HhDir {
    DIR *real;
    char **names; unsigned char *type; int n, pos;
    struct dirent ent;
};

static void dir_add(HhDir *d, const char *name, size_t len, int is_dir)
{
    for (int i = 0; i < d->n; i++)
        if (strlen(d->names[i]) == len && memcmp(d->names[i], name, len) == 0) {
            if (is_dir) d->type[i] = DT_DIR;
            return;
        }
    if ((d->n & 63) == 0) {
        d->names = realloc(d->names, (d->n + 64) * sizeof *d->names);
        d->type = realloc(d->type, (d->n + 64));
    }
    d->names[d->n] = strndup(name, len);
    d->type[d->n] = is_dir ? DT_DIR : DT_REG;
    d->n++;
}

HhDir *hh_opendir(const char *path)
{
    char rest[VP];
    if (!g_active || !view_rest(path, rest, sizeof rest)) {
        DIR *r = opendir(path);
        if (!r) return NULL;
        HhDir *d = calloc(1, sizeof *d);
        d->real = r;
        return d;
    }
    if (rest[0] && !h_get(&g_vdir, rest)) { errno = h_get(&g_vfile, rest) ? ENOTDIR : ENOENT; return NULL; }
    HhDir *d = calloc(1, sizeof *d);
    if (!rest[0]) {
        for (int i = 0; i < g_ar_n; i++) dir_add(d, g_ar[i].name, strlen(g_ar[i].name), 1);
        return d;
    }
    char an[256];
    const char *slash = strchr(rest, '/');
    snprintf(an, sizeof an, "%.*s", (int)(slash ? (size_t)(slash - rest) : strlen(rest)), rest);
    const char *sub = slash ? slash + 1 : "";
    size_t sl = strlen(sub);
    intptr_t ai = (intptr_t)h_get(&g_arch, an);
    if (!ai) return d;
    Arch *a = &g_ar[ai - 1];
    size_t al = strlen(a->name);
    for (int i = 0; i < a->n; i++) {
        const char *r = g_ve[a->ent[i]].vrel + al + 1;
        if (sl) {
            if (strncmp(r, sub, sl) != 0 || r[sl] != '/') continue;
            r += sl + 1;
        }
        const char *s = strchr(r, '/');
        dir_add(d, r, s ? (size_t)(s - r) : strlen(r), s != NULL);
    }
    return d;
}

struct dirent *hh_readdir(HhDir *d)
{
    if (!d) return NULL;
    if (d->real) return readdir(d->real);
    if (d->pos >= d->n) return NULL;
    memset(&d->ent, 0, sizeof d->ent);
    snprintf(d->ent.d_name, sizeof d->ent.d_name, "%s", d->names[d->pos]);
    d->ent.d_type = d->type[d->pos];
    d->pos++;
    return &d->ent;
}

int hh_closedir(HhDir *d)
{
    if (!d) return -1;
    int r = 0;
    if (d->real) r = closedir(d->real);
    for (int i = 0; i < d->n; i++) free(d->names[i]);
    free(d->names); free(d->type); free(d);
    return r;
}

/* ---- Archive aus .lst ----------------------------------------------------- */

ahf_archive_t *vfs_archive_open(const char *lst_path)
{
    FILE *f = fopen(lst_path, "rb");
    if (!f) return NULL;
    int cap = 256, n = 0;
    ahf_entry_t *e = calloc(cap, sizeof *e);
    long *offs = malloc(cap * sizeof *offs);
    uint8_t *buf = NULL; size_t blen = 0, bcap = 0;
    char line[VP + 64];
    int bad = 0;
    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        while (l && (line[l-1] == '\n' || line[l-1] == '\r')) line[--l] = 0;
        if (!line[0] || line[0] == '#') continue;
        char *s1 = strchr(line, ' '), *s2 = s1 ? strchr(s1 + 1, ' ') : NULL;
        if (!s2) { bad++; continue; }
        long size = strtol(s1 + 1, NULL, 10);
        const char *p = s2 + 1;
        if (n == cap) { cap *= 2; e = realloc(e, cap * sizeof *e); offs = realloc(offs, cap * sizeof *offs); }
        memset(&e[n], 0, sizeof e[n]);
        /* Eintragsname wie im Archiv: UTF-8 -> Latin-1 */
        char *name = malloc(strlen(p) + 1); size_t k = 0;
        for (const unsigned char *q = (const unsigned char *)p; *q; q++) {
            if ((q[0] == 0xc2 || q[0] == 0xc3) && (q[1] & 0xc0) == 0x80) { name[k++] = (char)(((q[0] & 3) << 6) | (q[1] & 0x3f)); q++; }
            else name[k++] = (char)*q;
        }
        name[k] = 0;
        e[n].path = name;
        offs[n] = -1;
        if (size >= 0) {
            char key[VP], real[VP];
            data_key(p, key, sizeof key);
            resolve_key(key, real, sizeof real);
            FILE *df = fopen(real, "rb");
            long sz = -1;
            if (df && fseek(df, 0, SEEK_END) == 0) sz = ftell(df);
            if (df && sz >= 0) {
                rewind(df);
                if (blen + (size_t)sz + 4 > bcap) { bcap = (blen + (size_t)sz + 4) * 2; buf = realloc(buf, bcap); }
                if (sz == 0 || fread(buf + blen, 1, (size_t)sz, df) == (size_t)sz) {
                    offs[n] = (long)blen;
                    e[n].stored_size = (uint32_t)sz;
                    blen += ((size_t)sz + 3) & ~(size_t)3;
                } else bad++;
            } else bad++;
            if (df) fclose(df);
        }
        n++;
    }
    fclose(f);
    if (!buf) buf = malloc(4);
    for (int i = 0; i < n; i++)
        if (offs[i] >= 0) { e[i].offset = (uint32_t)offs[i]; e[i].data = buf + offs[i]; e[i].loaded = 1; }
    free(offs);
    if (bad) fprintf(stderr, "[vfs] %s: %d Eintraege ohne Daten\n", lst_path, bad);
    ahf_archive_t *a = malloc(sizeof *a);
    a->filepath = strdup(lst_path);
    a->entry_count = n;
    a->entries = e;
    a->raw_data = buf;
    return a;
}

/* ---- find-Ersatz ----------------------------------------------------------- */

static void find_rec(const char *dir, const char *ext, size_t el, FILE *out, int depth)
{
    if (depth > 16) return;
    HhDir *d = hh_opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = hh_readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[VP];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        int is_dir = e->d_type == DT_DIR ||
                     (e->d_type == DT_UNKNOWN && hh_stat(p, &st) == 0 && S_ISDIR(st.st_mode));
        if (is_dir) { find_rec(p, ext, el, out, depth + 1); continue; }
        size_t l = strlen(e->d_name);
        if (l >= el && strcasecmp(e->d_name + l - el, ext) == 0) fprintf(out, "%s\n", p);
    }
    hh_closedir(d);
}

FILE *vfs_find_stream(const char *root, const char *ext)
{
    FILE *t = tmpfile();
    if (!t) return NULL;
    find_rec(root, ext, strlen(ext), t, 0);
    rewind(t);
    return t;
}
