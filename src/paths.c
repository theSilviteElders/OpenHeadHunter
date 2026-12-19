#include "paths.h"
#include "config.h"
#include "vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

/* ---------------------------------------------------------------------------
 * Built-in defaults
 *
 * These reproduce, exactly, what the five hardcoded sites used to do. They are
 * the values used whenever the matching config key is empty, which is the
 * state a config file written by an older build leaves them in.
 * ------------------------------------------------------------------------ */

/* Order matters: earlier entries win, so a shared archive is taken from cd1
 * and cd2 only supplies what cd1 does not have. (Moved here verbatim from
 * ahf_fileio.c, including that guarantee.) */
static const char *const DEFAULT_AHF_ROOTS[] = {
    "./dump_v2/cd1/AHFDATA/",
    "../dump_v2/cd1/AHFDATA/",
    "./dump_v2/cd2/AHFDATA/",
    "../dump_v2/cd2/AHFDATA/",
    "./dump/cd1/data/AHFDATA/",
    "../dump/cd1/data/AHFDATA/",
    "./dump/cd2/data/AHFDATA/",
    "../dump/cd2/data/AHFDATA/",
    "./AHFDATA/",
    "./",
};
#define DEFAULT_AHF_ROOT_N \
    ((int)(sizeof(DEFAULT_AHF_ROOTS) / sizeof(DEFAULT_AHF_ROOTS[0])))

static const char *const DEFAULT_ASSET_ROOTS[] = { "assets", "../assets" };
#define DEFAULT_ASSET_ROOT_N \
    ((int)(sizeof(DEFAULT_ASSET_ROOTS) / sizeof(DEFAULT_ASSET_ROOTS[0])))

#define DEFAULT_FONT_SUBDIR      "HEADHUNTER/TEXTURE/FONTS"
#define DEFAULT_LOCALE_SUBDIR    "LOCALE"
#define DEFAULT_LOCALE_ARCHIVE   "HEADHUNTER"
#define DEFAULT_OUTPUT_DIR       "/tmp"

#define MAX_ROOTS 32

static char g_ahf_roots[MAX_ROOTS][512];
static int  g_ahf_root_n = 0;

static char g_asset_roots[MAX_ROOTS][512];
static int  g_asset_root_n = 0;

static char g_font_dirs[MAX_ROOTS][512];
static int  g_font_dir_n = 0;

static char g_locale_subdir[512];
static char g_locale_archive[512];

static char g_screenshot_dir[512];
static char g_export_dir[512];
static char g_log_dir[512];

static int  g_inited = 0;

/* ---------------------------------------------------------------------------
 * Helpers
 * ------------------------------------------------------------------------ */

static int dir_exists(const char *p)
{
    struct stat st;
    return p && *p && hh_stat(p, &st) == 0 && S_ISDIR(st.st_mode);   /* (1665) kennt @install */
}

/* Which disc a root belongs to, from the "cd1"/"cd2" component the extraction
 * layout uses. 0 means "neutral" -- "./AHFDATA/" and "./" carry no disc
 * information and are always kept, since filtering them would break a layout
 * where the user simply dropped the archives next to the binary. */
static int root_disc(const char *p)
{
    if (!p) return 0;
    for (const char *s = p; *s; s++) {
        if ((s[0] == 'c' || s[0] == 'C') && (s[1] == 'd' || s[1] == 'D')) {
            if (s[2] == '1') return 1;
            if (s[2] == '2') return 2;
        }
    }
    return 0;
}

int paths_disc_enabled(int disc)
{
    if (disc != 1 && disc != 2) return 1;      /* neutral */
    return (g_config.discs & disc) != 0;
}

/* Strip a trailing '/' so joins produce "a/b" and not "a//b". */
static void strip_trailing_slash(char *s)
{
    size_t n = strlen(s);
    while (n > 1 && s[n-1] == '/') s[--n] = '\0';
}

/* Ensure a trailing '/', because the archive open path concatenates
 * root + filename with no separator of its own. */
static void ensure_trailing_slash(char *s, size_t cap)
{
    size_t n = strlen(s);
    if (n == 0) { snprintf(s, cap, "./"); return; }
    if (s[n-1] != '/' && n + 1 < cap) { s[n] = '/'; s[n+1] = '\0'; }
}

/* mkdir -p, best effort. Returns 1 if the directory exists afterwards. */
static int make_dir_p(const char *path)
{
    if (!path || !*path) return 0;
    if (dir_exists(path)) return 1;

    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    strip_trailing_slash(tmp);

    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (!dir_exists(tmp)) mkdir(tmp, 0755);
        *p = '/';
    }
    if (!dir_exists(tmp)) mkdir(tmp, 0755);
    return dir_exists(tmp);
}

/* Resolve one output directory: configured value, else the default, and
 * create it. Falls back to "." if it cannot be created, so a screenshot
 * still lands somewhere visible instead of failing silently. */
static void resolve_output_dir(const char *configured, char *out, size_t cap)
{
    const char *want = (configured && configured[0]) ? configured
                                                     : DEFAULT_OUTPUT_DIR;
    snprintf(out, cap, "%s", want);
    strip_trailing_slash(out);
    if (!make_dir_p(out)) {
        fprintf(stderr, "[paths] cannot create output dir '%s', using '.'\n", out);
        snprintf(out, cap, ".");
    }
}

/* ---------------------------------------------------------------------------
 * paths_init
 * ------------------------------------------------------------------------ */

void paths_init(void)
{
    char items[MAX_ROOTS][512];

    /* Installationsverzeichnis (1665): nur wenn die cfg keine Wurzeln
     * vorgibt; dann ersetzt es die eingebauten Vorgaben unten. */
    int cfg_ahf = config_split_list(g_config.ahf_roots, items, MAX_ROOTS);
    int cfg_ast = config_split_list(g_config.asset_roots, items, MAX_ROOTS);
    if (cfg_ahf == 0 && cfg_ast == 0) {
        vfs_configure(g_config.install_dir, g_config.mods);   /* (1667) */
        vfs_init();
    }

    /* ---- archive roots ---- */
    g_ahf_root_n = 0;
    int n = config_split_list(g_config.ahf_roots, items, MAX_ROOTS);
    if (n == 0 && vfs_active()) {
        snprintf(items[0], sizeof(items[0]), "%s/archives/cd1/", vfs_install_dir());
        snprintf(items[1], sizeof(items[1]), "%s/archives/cd2/", vfs_install_dir());
        n = 2;
    } else if (n == 0) {
        for (int i = 0; i < DEFAULT_AHF_ROOT_N && i < MAX_ROOTS; i++)
            snprintf(items[i], sizeof(items[i]), "%s", DEFAULT_AHF_ROOTS[i]);
        n = DEFAULT_AHF_ROOT_N;
    }
    for (int i = 0; i < n; i++) {
        /* The disc filter drops roots for a disabled disc here, so that
         * nothing downstream -- the catalog scan, the archive opener, the
         * asset search -- has to know the filter exists. */
        if (!paths_disc_enabled(root_disc(items[i]))) continue;
        snprintf(g_ahf_roots[g_ahf_root_n], sizeof(g_ahf_roots[0]), "%s", items[i]);
        ensure_trailing_slash(g_ahf_roots[g_ahf_root_n], sizeof(g_ahf_roots[0]));
        g_ahf_root_n++;
    }

    /* ---- asset roots ---- */
    g_asset_root_n = 0;
    n = config_split_list(g_config.asset_roots, items, MAX_ROOTS);
    if (n == 0 && vfs_active()) {
        snprintf(items[0], sizeof(items[0]), "%s", vfs_view_root());
        n = 1;
    } else if (n == 0) {
        for (int i = 0; i < DEFAULT_ASSET_ROOT_N && i < MAX_ROOTS; i++)
            snprintf(items[i], sizeof(items[i]), "%s", DEFAULT_ASSET_ROOTS[i]);
        n = DEFAULT_ASSET_ROOT_N;
    }
    for (int i = 0; i < n; i++) {
        snprintf(g_asset_roots[g_asset_root_n], sizeof(g_asset_roots[0]), "%s", items[i]);
        strip_trailing_slash(g_asset_roots[g_asset_root_n]);
        g_asset_root_n++;
    }

    /* ---- font dirs (asset root x font subdir) ---- */
    const char *fsub = g_config.font_subdir[0] ? g_config.font_subdir
                                               : DEFAULT_FONT_SUBDIR;
    g_font_dir_n = 0;
    for (int i = 0; i < g_asset_root_n; i++)
        snprintf(g_font_dirs[g_font_dir_n++], sizeof(g_font_dirs[0]),
                 "%s/%s", g_asset_roots[i], fsub);

    /* ---- locale ---- */
    snprintf(g_locale_subdir, sizeof(g_locale_subdir), "%s",
             g_config.locale_subdir[0] ? g_config.locale_subdir
                                       : DEFAULT_LOCALE_SUBDIR);
    snprintf(g_locale_archive, sizeof(g_locale_archive), "%s",
             g_config.locale_shared_archive[0] ? g_config.locale_shared_archive
                                               : DEFAULT_LOCALE_ARCHIVE);

    /* ---- output ---- */
    resolve_output_dir(g_config.screenshot_dir, g_screenshot_dir, sizeof(g_screenshot_dir));
    resolve_output_dir(g_config.export_dir,     g_export_dir,     sizeof(g_export_dir));
    resolve_output_dir(g_config.log_dir,        g_log_dir,        sizeof(g_log_dir));

    g_inited = 1;
}

/* Every accessor self-initialises. paths_init() is called explicitly from
 * game_init(), but aob_preview and the other tools link the same objects
 * without going through it. */
static void ensure_init(void) { if (!g_inited) paths_init(); }

/* ---------------------------------------------------------------------------
 * Accessors
 * ------------------------------------------------------------------------ */

int paths_ahf_root_count(void) { ensure_init(); return g_ahf_root_n; }

const char *paths_ahf_root(int i)
{
    ensure_init();
    if (i < 0 || i >= g_ahf_root_n) return NULL;
    return g_ahf_roots[i];
}

/* Disc-Ordner (dort liegen STREAMS/, MOVIES/ ...): ohne Installation der
 * Elternordner jeder Archivwurzel (".../AHFDATA/" -> ".../"), mit
 * Installation nur <install>/data/.  Immer mit abschliessendem '/'. */
int paths_disc_dir_count(void)
{
    ensure_init();
    return vfs_active() ? 1 : g_ahf_root_n;
}

const char *paths_disc_dir(int i)
{
    static char buf[MAX_ROOTS][512];
    ensure_init();
    if (vfs_active()) {
        if (i != 0) return NULL;
        snprintf(buf[0], sizeof(buf[0]), "%s/data/", vfs_install_dir());
        return buf[0];
    }
    if (i < 0 || i >= g_ahf_root_n) return NULL;
    char *b = buf[i];
    snprintf(b, sizeof(buf[0]), "%s", g_ahf_roots[i]);
    size_t n = strlen(b);
    while (n > 0 && (b[n-1] == '/' || b[n-1] == '\\')) n--;
    while (n > 0 && b[n-1] != '/' && b[n-1] != '\\') n--;
    b[n] = '\0';
    if (!n) snprintf(b, sizeof(buf[0]), "./");
    return b;
}

int paths_asset_root_count(void) { ensure_init(); return g_asset_root_n; }

const char *paths_asset_root(int i)
{
    ensure_init();
    if (i < 0 || i >= g_asset_root_n) return NULL;
    return g_asset_roots[i];
}

int paths_font_dir_count(void) { ensure_init(); return g_font_dir_n; }

const char *paths_font_dir(int i)
{
    ensure_init();
    if (i < 0 || i >= g_font_dir_n) return NULL;
    return g_font_dirs[i];
}

const char *paths_locale_subdir(void)         { ensure_init(); return g_locale_subdir; }
const char *paths_locale_shared_archive(void) { ensure_init(); return g_locale_archive; }

const char *paths_screenshot_dir(void) { ensure_init(); return g_screenshot_dir; }
const char *paths_export_dir(void)     { ensure_init(); return g_export_dir; }
const char *paths_log_dir(void)        { ensure_init(); return g_log_dir; }

void paths_output_file(const char *kind, const char *name,
                       char *out, size_t out_size)
{
    ensure_init();
    const char *dir = g_export_dir;
    if (kind && strcmp(kind, "screenshot") == 0) dir = g_screenshot_dir;
    else if (kind && strcmp(kind, "log") == 0)   dir = g_log_dir;

    /* An absolute name overrides the directory -- scripted captures that
     * already pass a full path must keep working. */
    if (name && name[0] == '/') snprintf(out, out_size, "%s", name);
    else snprintf(out, out_size, "%s/%s", dir, name ? name : "out");
}

/* ---------------------------------------------------------------------------
 * What an empty config value stands for
 * ------------------------------------------------------------------------ */

const char *paths_default_text(const char *cfg_key)
{
    static char buf[HH_CFG_STR];

    if (!cfg_key) return NULL;

    if (strcmp(cfg_key, "ahf_roots") == 0) {
        buf[0] = '\0';
        for (int i = 0; i < DEFAULT_AHF_ROOT_N; i++) {
            size_t n = strlen(buf);
            snprintf(buf + n, sizeof(buf) - n, "%s%s",
                     i ? ";" : "", DEFAULT_AHF_ROOTS[i]);
        }
        return buf;
    }
    if (strcmp(cfg_key, "asset_roots") == 0) {
        buf[0] = '\0';
        for (int i = 0; i < DEFAULT_ASSET_ROOT_N; i++) {
            size_t n = strlen(buf);
            snprintf(buf + n, sizeof(buf) - n, "%s%s",
                     i ? ";" : "", DEFAULT_ASSET_ROOTS[i]);
        }
        return buf;
    }
    if (strcmp(cfg_key, "font_subdir") == 0)  return DEFAULT_FONT_SUBDIR;
    if (strcmp(cfg_key, "locale_subdir") == 0) return DEFAULT_LOCALE_SUBDIR;
    if (strcmp(cfg_key, "locale_shared_archive") == 0) return DEFAULT_LOCALE_ARCHIVE;
    if (strcmp(cfg_key, "screenshot_dir") == 0 ||
        strcmp(cfg_key, "export_dir") == 0 ||
        strcmp(cfg_key, "log_dir") == 0) return DEFAULT_OUTPUT_DIR;

    return NULL;
}

/* ---------------------------------------------------------------------------
 * Diagnostics
 * ------------------------------------------------------------------------ */

void paths_report(void)
{
    ensure_init();

    printf("resolved paths\n");
    if (vfs_active()) {
        printf("  installation         : %s (aktiv; Archive aus archives/, Dateien aus data/, %d Mods aktiv)\n",
               vfs_install_dir(), vfs_mod_count());
        const char *mn; int act, nf;
        for (int i = 0; vfs_mod_info(i, &mn, &act, &nf); i++) {
            if (!act)    printf("    mod %-2d %-24s aus\n", i + 1, mn);
            else if (nf) printf("    mod %-2d %-24s aktiv, %d wirksame Dateien\n", i + 1, mn, nf);
            else         printf("    mod %-2d %-24s aktiv, aber jede Datei schon von einem frueheren Mod belegt\n", i + 1, mn);
        }
    }
    else
        printf("  installation         : keine (./headhunter --install \"Disc 1.gdi\" \"Disc 2.gdi\", auch .cue/.chd/Ordner)\n");
    printf("  discs enabled        : %s%s%s\n",
           paths_disc_enabled(1) ? "cd1" : "",
           (paths_disc_enabled(1) && paths_disc_enabled(2)) ? " + " : "",
           paths_disc_enabled(2) ? "cd2" : "");

    printf("  archive roots (.AHF -- .AOB models and .PVR textures)\n");
    for (int i = 0; i < g_ahf_root_n; i++)
        printf("    [%d] %-34s %s\n", i, g_ahf_roots[i],
               dir_exists(g_ahf_roots[i]) ? "OK" : "missing");
    if (g_ahf_root_n == 0)
        printf("    (none -- check ahf_roots / discs)\n");

    printf("  asset roots (extracted -- .ACT/.APT, fonts, locale)\n");
    for (int i = 0; i < g_asset_root_n; i++)
        printf("    [%d] %-34s %s\n", i, g_asset_roots[i],
               dir_exists(g_asset_roots[i]) ? "OK" : "missing");
    if (g_asset_root_n == 0)
        printf("    (none -- check asset_roots)\n");

    printf("  font dirs\n");
    for (int i = 0; i < g_font_dir_n; i++)
        printf("    [%d] %-34s %s\n", i, g_font_dirs[i],
               dir_exists(g_font_dirs[i]) ? "OK" : "missing");

    printf("  locale               : <asset root>/<archive>/%s/, shared in %s\n",
           g_locale_subdir, g_locale_archive);
    printf("  screenshots          : %s\n", g_screenshot_dir);
    printf("  exports              : %s\n", g_export_dir);
    printf("  logs                 : %s\n", g_log_dir);
    printf("\n");
}

/* Does an extracted directory for this archive base name exist under any
 * asset root? The extracted tree is upper-case, archive filenames on disk are
 * mixed case, so both spellings are tried -- same convention as
 * asb_api.c's asb_asset_path(). */
static int extracted_dir_exists(const char *base)
{
    char upper[256];
    size_t i = 0;
    for (; base[i] && i < sizeof(upper) - 1; i++)
        upper[i] = (char)toupper((unsigned char)base[i]);
    upper[i] = '\0';

    for (int r = 0; r < g_asset_root_n; r++) {
        char p[768];
        snprintf(p, sizeof(p), "%s/%s", g_asset_roots[r], base);
        if (dir_exists(p)) return 1;
        snprintf(p, sizeof(p), "%s/%s", g_asset_roots[r], upper);
        if (dir_exists(p)) return 1;
    }
    return 0;
}

int paths_check(void)
{
    ensure_init();

    /* Track which archive base names we have already seen, so an archive
     * present on both discs is only counted once. */
    #define CHK_MAX 512
    static char seen[CHK_MAX][128];
    int seen_n = 0;

    int archives = 0, extracted = 0, missing = 0;
    char missing_cmd[CHK_MAX][512];
    int  missing_n = 0;

    printf("data check\n");

    int roots_found = 0;
    for (int r = 0; r < g_ahf_root_n; r++) {
        DIR *d = opendir(g_ahf_roots[r]);
        if (!d) continue;
        roots_found++;

        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            const char *nm = ent->d_name;
            size_t len = strlen(nm);
            if (len < 5 || strcasecmp(nm + len - 4, ".AHF") != 0) continue;

            /* Base name: strip an "AHFDATA_" prefix and the ".AHF" suffix,
             * matching what unpack_ahf.py names its output directory. */
            const char *b = nm;
            if (strncasecmp(b, "AHFDATA_", 8) == 0) b += 8;
            char base[128];
            size_t bl = strlen(b) - 4;
            if (bl >= sizeof(base)) bl = sizeof(base) - 1;
            memcpy(base, b, bl);
            base[bl] = '\0';

            int dup = 0;
            for (int i = 0; i < seen_n; i++)
                if (strcasecmp(seen[i], base) == 0) { dup = 1; break; }
            if (dup) continue;
            if (seen_n < CHK_MAX) snprintf(seen[seen_n++], 128, "%s", base);

            archives++;
            if (extracted_dir_exists(base)) {
                extracted++;
            } else {
                missing++;
                if (missing_n < CHK_MAX) {
                    char upper[128];
                    size_t k = 0;
                    for (; base[k] && k < sizeof(upper) - 1; k++)
                        upper[k] = (char)toupper((unsigned char)base[k]);
                    upper[k] = '\0';
                    snprintf(missing_cmd[missing_n++], 512,
                             "python3 tools/unpack_ahf.py \"%s%s\" \"%s/%s\"",
                             g_ahf_roots[r], nm,
                             g_asset_root_n ? g_asset_roots[0] : "assets",
                             upper);
                }
            }
        }
        closedir(d);
    }

    if (roots_found == 0) {
        printf("  NO archive root exists. Neither .AOB models nor .PVR\n"
               "  textures can load -- both come from the archives.\n");
        printf("  Checked:\n");
        for (int r = 0; r < g_ahf_root_n; r++)
            printf("    %s\n", g_ahf_roots[r]);
        printf("  Set ahf_roots in headhunter.cfg or pass --ahf-root DIR.\n\n");
        return -1;
    }

    int asset_roots_found = 0;
    for (int r = 0; r < g_asset_root_n; r++)
        if (dir_exists(g_asset_roots[r])) asset_roots_found++;

    printf("  archives found       : %d\n", archives);
    printf("  with extracted dir   : %d\n", extracted);
    printf("  without              : %d\n", missing);

    if (asset_roots_found == 0) {
        printf("\n  NO asset root exists. .ACT collision and .APT action points\n"
               "  are read from disk only (act_loader.c / apt_loader.c call\n"
               "  fopen and never consult an archive), and fonts and locale\n"
               "  text lose their fallback once a level archive is open. The\n"
               "  game will still start and draw geometry -- it just has no\n"
               "  collision and no text.\n");
    }

    if (missing_n > 0) {
        printf("\n  To extract what is missing:\n");
        int show = missing_n > 12 ? 12 : missing_n;
        for (int i = 0; i < show; i++)
            printf("    %s\n", missing_cmd[i]);
        if (missing_n > show)
            printf("    ... and %d more\n", missing_n - show);
    }
    printf("\n");
    return missing;
}
