/* asset_index.c -- on-disk fallback for cross-archive asset references.
 * See asset_index.h for why this exists and how the ranking works. */

#include <stdio.h>
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include "asset_index.h"
#include "paths.h"

typedef struct {
    char *rel;          /* path below the asset root, '/' separated  */
    char *base;         /* points into `rel`, at the basename        */
    int   root;         /* which asset root it came from             */
} AssetEntry;

static AssetEntry *g_idx;
static int         g_idx_n, g_idx_cap;
static int         g_built = 0;

/* Small memo of resolved lookups. A level asks for the same handful of
 * missing textures every frame; without this the ranking scan would run once
 * per frame per texture. */
#define MEMO_MAX 128
static struct { char key[256]; char path[512]; int ok; } g_memo[MEMO_MAX];
static int g_memo_n = 0;

/* (2062) The running level's own archive.  A geometry archive (BEACHAREA,
 * FACTORYAREA) is swapped in only while its .ASW loads and lacks a few
 * textures that the mission archive (S52_BA: CARS/CHEVROLET) carries; with
 * several archives holding the same name the first in the alphabet won -- the
 * all-blue one of RACE.  HH_TEX_LEVEL_OLD=1 = that. */
static char g_level[64];

void asset_index_set_level(const char *archive)
{
    char n[64];
    if (archive && strncasecmp(archive, "AHFDATA_", 8) == 0) archive += 8;
    snprintf(n, sizeof n, "%s", archive ? archive : "");
    char *dot = strrchr(n, '.');
    if (dot) *dot = '\0';
    if (strcasecmp(n, g_level) == 0) return;
    snprintf(g_level, sizeof g_level, "%s", n);
    g_memo_n = 0;                          /* the answers depend on it */
}

static int in_level(const char *rel)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TEX_LEVEL_OLD"); old = e && e[0] == '1'; }
    size_t n = strlen(g_level);
    return !old && n && strncasecmp(rel, g_level, n) == 0 && rel[n] == '/';
}

static void idx_push(const char *rel, int root)
{
    if (g_idx_n == g_idx_cap) {
        int cap = g_idx_cap ? g_idx_cap * 2 : 1024;
        AssetEntry *p = realloc(g_idx, (size_t)cap * sizeof(*p));
        if (!p) return;
        g_idx = p; g_idx_cap = cap;
        /* `base` points into `rel`, which realloc did not move -- the strings
         * are separately allocated, only the array moved. */
    }
    char *dup = strdup(rel);
    if (!dup) return;
    char *slash = strrchr(dup, '/');
    g_idx[g_idx_n].rel  = dup;
    g_idx[g_idx_n].base = slash ? slash + 1 : dup;
    g_idx[g_idx_n].root = root;
    g_idx_n++;
}

static void walk(const char *abs, const char *rel, int root, int depth)
{
    if (depth > 8) return;                 /* the tree is 4 deep; a guard only */
    HhDir *d = hh_opendir(abs);
    if (!d) return;
    struct dirent *e;
    while ((e = hh_readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char nabs[1024], nrel[512];
        snprintf(nabs, sizeof(nabs), "%s/%s", abs, e->d_name);
        snprintf(nrel, sizeof(nrel), "%s%s%s", rel, rel[0] ? "/" : "", e->d_name);

        int is_dir;
#ifdef DT_DIR
        if (e->d_type == DT_DIR)          is_dir = 1;
        else if (e->d_type == DT_UNKNOWN) { struct stat st; is_dir = (hh_stat(nabs, &st) == 0 && S_ISDIR(st.st_mode)); }
        else                              is_dir = 0;
#else
        { struct stat st; is_dir = (hh_stat(nabs, &st) == 0 && S_ISDIR(st.st_mode)); }
#endif
        if (is_dir) walk(nabs, nrel, root, depth + 1);
        else        idx_push(nrel, root);
    }
    hh_closedir(d);
}

static void build(void)
{
    if (g_built) return;
    g_built = 1;
    for (int i = 0; i < paths_asset_root_count(); i++) {
        const char *r = paths_asset_root(i);
        if (r && *r) walk(r, "", i, 0);
    }
    fprintf(stderr, "[assets] on-disk index: %d files across %d root(s)\n",
            g_idx_n, paths_asset_root_count());
}

int asset_index_count(void) { return g_idx_n; }

/* Number of trailing '/'-separated components `a` and `b` have in common,
 * compared case-insensitively. Both are '/' separated. */
static int trailing_match(const char *a, const char *b)
{
    int n = 0;
    const char *pa = a + strlen(a), *pb = b + strlen(b);
    for (;;) {
        const char *sa = pa, *sb = pb;
        while (sa > a && sa[-1] != '/') sa--;
        while (sb > b && sb[-1] != '/') sb--;
        size_t la = (size_t)(pa - sa), lb = (size_t)(pb - sb);
        if (la != lb || la == 0 || strncasecmp(sa, sb, la) != 0) return n;
        n++;
        if (sa == a || sb == b) return n;
        pa = sa - 1; pb = sb - 1;
    }
}

int asset_index_find(const char *ahf_path, char *out, size_t out_size)
{
    if (!ahf_path || !*ahf_path || !out || out_size == 0) return 0;

    for (int i = 0; i < g_memo_n; i++)
        if (strcasecmp(g_memo[i].key, ahf_path) == 0) {
            if (!g_memo[i].ok) return 0;
            snprintf(out, out_size, "%s", g_memo[i].path);
            return 1;
        }

    build();

    /* Normalise to '/' for comparison. */
    char want[512];
    snprintf(want, sizeof(want), "%s", ahf_path);
    for (char *p = want; *p; p++) if (*p == '\\') *p = '/';
    const char *wbase = strrchr(want, '/');
    wbase = wbase ? wbase + 1 : want;

    /* The archive the path names, i.e. its first component. Often right
     * (HEADHUNTER\...), sometimes not (TEXTURE\Grenade.PVR lives in HERO), so
     * it is a ranking term rather than a filter. */
    char arch[64] = "";
    { const char *sl = strchr(want, '/');
      size_t n = sl ? (size_t)(sl - want) : strlen(want);
      if (n >= sizeof(arch)) n = sizeof(arch) - 1;
      memcpy(arch, want, n); arch[n] = '\0'; }

    int best = -1, best_score = -1;
    for (int i = 0; i < g_idx_n; i++) {
        if (strcasecmp(g_idx[i].base, wbase) != 0) continue;
        int score = trailing_match(g_idx[i].rel, want) * 4;
        if (arch[0]) {
            const char *sl = strchr(g_idx[i].rel, '/');
            size_t n = sl ? (size_t)(sl - g_idx[i].rel) : strlen(g_idx[i].rel);
            if (n == strlen(arch) && strncasecmp(g_idx[i].rel, arch, n) == 0)
                score += 2;
        }
        if (in_level(g_idx[i].rel)) score += 3;      /* (2062) ahead of the HEADHUNTER term, behind a path match */
        if (score > best_score) { best_score = score; best = i; }
    }

    int ok = 0;
    char full[1024] = "";
    if (best >= 0) {
        const char *root = paths_asset_root(g_idx[best].root);
        if (root) { snprintf(full, sizeof(full), "%s/%s", root, g_idx[best].rel); ok = 1; }
    }

    {   /* HH_ASSET_TRACE=1: which file each cross-archive name resolved to */
        static int tr = -1;
        if (tr < 0) tr = getenv("HH_ASSET_TRACE") ? 1 : 0;
        if (tr) fprintf(stderr, "[assets] '%s' -> %s\n", ahf_path, ok ? g_idx[best].rel : "-");
    }
    if (g_memo_n < MEMO_MAX) {
        snprintf(g_memo[g_memo_n].key,  sizeof(g_memo[0].key),  "%s", ahf_path);
        snprintf(g_memo[g_memo_n].path, sizeof(g_memo[0].path), "%s", full);
        g_memo[g_memo_n].ok = ok;
        g_memo_n++;
    }
    if (!ok) return 0;
    snprintf(out, out_size, "%s", full);
    return 1;
}
