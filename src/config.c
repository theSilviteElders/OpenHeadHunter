#include "config.h"
#include "paths.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

HHConfig g_config = {
    .window_width   = 1280,
    .window_height  =  720,
    .fov_degrees    =  60.0f,
    .vsync          =    1,
    .max_fps        =   30,   /* 0 = uncapped; 30 matches the Dreamcast */
    .ahf_index      =    0,
    .starting_scene =    1,   /* default: level scene */
    .language       =    0,   /* default: English */

    /* Path keys default to "" = "use the built-in default" (see config.h).
     * They are left zeroed here rather than filled with the default strings
     * so that config_save() can write the empty value back out and a config
     * file stays portable between machines with different layouts. */

    .discs          =    3,   /* both discs, matching the previous behaviour */
    .verbose_paths  =    0,
    .check_assets   =    1,
};

/* ---------------------------------------------------------------------------
 * Provenance tracking
 *
 * Every key records where its effective value came from, purely so
 * config_print() can say so. Without it "why is it looking there?" needs a
 * debugger; with it, --print-config answers the question directly.
 * ------------------------------------------------------------------------ */

typedef enum { SRC_DEFAULT = 0, SRC_FILE = 1, SRC_CLI = 2 } CfgSource;

static const char *SRC_NAME[] = { "default", "config", "cli" };

/* One entry per key, in the order config_print() lists them. */
typedef enum {
    K_window_width, K_window_height, K_fov_degrees, K_vsync, K_max_fps,
    K_ahf_index, K_starting_scene, K_language,
    K_ahf_roots, K_asset_roots, K_font_subdir,
    K_locale_subdir, K_locale_shared_archive,
    K_screenshot_dir, K_export_dir, K_log_dir,
    K_discs, K_verbose_paths, K_check_assets,
    K_COUNT
} CfgKey;

static CfgSource g_src[K_COUNT];

/* ---------------------------------------------------------------------------
 * Key table
 *
 * A table rather than the old if/else chain, because the same description now
 * has to drive four things: parsing the file, writing it back, printing
 * --print-config, and printing --help. Keeping those in one place is the only
 * way they stay in agreement.
 * ------------------------------------------------------------------------ */

typedef enum { T_INT, T_FLOAT, T_STR } CfgType;

typedef struct {
    const char *name;
    CfgType     type;
    void       *slot;
    const char *help;
    /* CLI flag, without the leading "--"; NULL if the key is file-only. */
    const char *flag;
} CfgEntry;

static const CfgEntry TABLE[K_COUNT] = {
[K_window_width]  = { "window_width",  T_INT,   &g_config.window_width,
                      "window width in pixels", "width" },
[K_window_height] = { "window_height", T_INT,   &g_config.window_height,
                      "window height in pixels", "height" },
[K_fov_degrees]   = { "fov_degrees",   T_FLOAT, &g_config.fov_degrees,
                      "vertical field of view (30-120)", "fov" },
[K_vsync]         = { "vsync",         T_INT,   &g_config.vsync,
                      "0 = off, 1 = on", "vsync" },
[K_max_fps]       = { "max_fps",       T_INT,   &g_config.max_fps,
                      "frame cap, 0 = uncapped (30 = Dreamcast)", "max-fps" },
[K_ahf_index]     = { "ahf_index",     T_INT,   &g_config.ahf_index,
                      "archive to open at startup", "ahf-index" },
[K_starting_scene]= { "starting_scene",T_INT,   &g_config.starting_scene,
                      "0 = browser, 1 = level", "scene" },
[K_language]      = { "language",      T_INT,   &g_config.language,
                      "0=EN 1=DE 2=FR 3=ES 4=IT", "language" },

[K_ahf_roots]     = { "ahf_roots",     T_STR,   g_config.ahf_roots,
                      "';'-separated .AHF directories (empty = built-in list)",
                      "ahf-root" },
[K_asset_roots]   = { "asset_roots",   T_STR,   g_config.asset_roots,
                      "';'-separated extracted-asset roots (empty = assets;../assets)",
                      "assets-root" },
[K_font_subdir]   = { "font_subdir",   T_STR,   g_config.font_subdir,
                      "font atlases below an asset root", "font-subdir" },
[K_locale_subdir] = { "locale_subdir", T_STR,   g_config.locale_subdir,
                      "locale CSVs inside an extracted archive", NULL },
[K_locale_shared_archive] =
                    { "locale_shared_archive", T_STR, g_config.locale_shared_archive,
                      "archive holding the shared locale tables", NULL },

[K_screenshot_dir]= { "screenshot_dir",T_STR,   g_config.screenshot_dir,
                      "where P / SIGUSR1 screenshots go (empty = /tmp)",
                      "screenshot-dir" },
[K_export_dir]    = { "export_dir",    T_STR,   g_config.export_dir,
                      "where asset exports go (empty = /tmp)", "export-dir" },
[K_log_dir]       = { "log_dir",       T_STR,   g_config.log_dir,
                      "where debug logs go (empty = /tmp)", "log-dir" },

[K_discs]         = { "discs",         T_INT,   &g_config.discs,
                      "disc bitmask: 1=cd1, 2=cd2, 3=both", "discs" },
[K_verbose_paths] = { "verbose_paths", T_INT,   &g_config.verbose_paths,
                      "print the resolved path report at startup", "verbose-paths" },
[K_check_assets]  = { "check_assets",  T_INT,   &g_config.check_assets,
                      "warn about archives with no extracted directory", "check-assets" },
};

static void entry_set(const CfgEntry *e, const char *val)
{
    switch (e->type) {
    case T_INT:   *(int *)e->slot   = atoi(val);          break;
    case T_FLOAT: *(float *)e->slot = (float)atof(val);   break;
    case T_STR:
        snprintf((char *)e->slot, HH_CFG_STR, "%s", val);
        break;
    }
}

int config_split_list(const char *text, char out[][512], int max_items)
{
    if (!text || !*text) return 0;
    int n = 0;
    const char *p = text;
    while (*p && n < max_items) {
        const char *sep = strchr(p, ';');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        /* Trim surrounding blanks so "a; b" behaves like "a;b". */
        while (len > 0 && (*p == ' ' || *p == '\t')) { p++; len--; }
        while (len > 0 && (p[len-1] == ' ' || p[len-1] == '\t')) len--;
        if (len > 0) {
            if (len > 511) len = 511;
            memcpy(out[n], p, len);
            out[n][len] = '\0';
            n++;
        }
        if (!sep) break;
        p = sep + 1;
    }
    return n;
}

static void clamp_config(void)
{
    if (g_config.window_width  < 320)  g_config.window_width  = 320;
    if (g_config.window_height < 240)  g_config.window_height = 240;
    if (g_config.fov_degrees   < 30.0f) g_config.fov_degrees  = 30.0f;
    if (g_config.fov_degrees   > 120.0f) g_config.fov_degrees = 120.0f;
    if (g_config.vsync < 0 || g_config.vsync > 1) g_config.vsync = 1;
    if (g_config.max_fps < 0)   g_config.max_fps = 0;
    if (g_config.max_fps > 480) g_config.max_fps = 480;
    if (g_config.ahf_index      < 0)   g_config.ahf_index      = 0;
    if (g_config.starting_scene < 0 || g_config.starting_scene > 1)
        g_config.starting_scene = 1;
    if (g_config.language < 0 || g_config.language > 4) g_config.language = 0;

    /* A zero disc mask would silently disable every archive root and look
     * exactly like missing game data, so treat it as "both". */
    if (g_config.discs < 1 || g_config.discs > 3) g_config.discs = 3;
    if (g_config.verbose_paths < 0) g_config.verbose_paths = 0;
    if (g_config.check_assets  < 0) g_config.check_assets  = 0;
}

void config_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;

    char line[HH_CFG_STR + 128];
    while (fgets(line, sizeof(line), f)) {
        /* Comments and blank lines. '#' was never valid before either, but it
         * was silently treated as a key rather than skipped. */
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == '#' || *s == ';' || *s == '\n' || *s == '\0') continue;

        char *eq = strchr(s, '=');
        if (!eq || eq == s) continue;
        *eq = '\0';
        char *key = s;
        char *val = eq + 1;
        char *nl = strpbrk(val, "\r\n");
        if (nl) *nl = '\0';

        /* Trim trailing blanks off the key so "width = 1" parses. */
        size_t klen = strlen(key);
        while (klen > 0 && (key[klen-1] == ' ' || key[klen-1] == '\t'))
            key[--klen] = '\0';
        while (*val == ' ' || *val == '\t') val++;

        for (int i = 0; i < K_COUNT; i++) {
            if (TABLE[i].name && strcmp(key, TABLE[i].name) == 0) {
                entry_set(&TABLE[i], val);
                g_src[i] = SRC_FILE;
                break;
            }
        }
    }
    fclose(f);
    clamp_config();
}

void config_save(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) return;

    fprintf(f, "# headhunter.cfg -- written by config_save() on exit.\n"
               "# Empty path values mean \"use the built-in default\";\n"
               "# run ./headhunter --print-config to see what that resolves to.\n");

    for (int i = 0; i < K_COUNT; i++) {
        const CfgEntry *e = &TABLE[i];
        if (!e->name) continue;
        /* Group separator before the path block and the behaviour block. */
        if (i == K_ahf_roots)      fprintf(f, "\n# --- paths ---\n");
        if (i == K_screenshot_dir) fprintf(f, "\n# --- output ---\n");
        if (i == K_discs)          fprintf(f, "\n# --- behaviour ---\n");

        switch (e->type) {
        case T_INT:   fprintf(f, "%s=%d\n",   e->name, *(int *)e->slot);        break;
        case T_FLOAT: fprintf(f, "%s=%.2f\n", e->name, *(float *)e->slot);      break;
        case T_STR:   fprintf(f, "%s=%s\n",   e->name, (const char *)e->slot);  break;
        }
    }
    fclose(f);
}

void config_print(void)
{
    printf("headhunter configuration\n");
    printf("  %-22s %-10s %s\n", "key", "source", "value");
    printf("  %-22s %-10s %s\n", "----------------------", "----------",
           "-----------------------------------");
    for (int i = 0; i < K_COUNT; i++) {
        const CfgEntry *e = &TABLE[i];
        if (!e->name) continue;
        char val[HH_CFG_STR + 32];
        switch (e->type) {
        case T_INT:   snprintf(val, sizeof(val), "%d",   *(int *)e->slot);   break;
        case T_FLOAT: snprintf(val, sizeof(val), "%.2f", *(float *)e->slot); break;
        case T_STR: {
            const char *s = (const char *)e->slot;
            snprintf(val, sizeof(val), "%s", s[0] ? s : "(default)");
            break;
        }
        }
        printf("  %-22s %-10s %s\n", e->name, SRC_NAME[g_src[i]], val);
    }
    printf("\n");
    paths_report();
}

/* ---------------------------------------------------------------------------
 * Command line
 * ------------------------------------------------------------------------ */

/* Overrides are staged here because argv is parsed before the config file is
 * read -- applying them immediately would just let config_load() overwrite
 * them again. */
#define CLI_MAX 32
static struct { int key; char val[HH_CFG_STR]; } g_cli[CLI_MAX];
static int g_cli_n = 0;

/* --ahf-root / --assets-root may be repeated; each repetition appends to the
 * staged list rather than replacing it, which is what a reader expects from a
 * search-path flag. */
static void cli_stage(int key, const char *val, int append)
{
    for (int i = 0; i < g_cli_n; i++) {
        if (g_cli[i].key == key) {
            if (append) {
                size_t cur = strlen(g_cli[i].val);
                snprintf(g_cli[i].val + cur, sizeof(g_cli[i].val) - cur,
                         ";%s", val);
            } else {
                snprintf(g_cli[i].val, sizeof(g_cli[i].val), "%s", val);
            }
            return;
        }
    }
    if (g_cli_n >= CLI_MAX) return;
    g_cli[g_cli_n].key = key;
    snprintf(g_cli[g_cli_n].val, sizeof(g_cli[g_cli_n].val), "%s", val);
    g_cli_n++;
}

void config_apply_args(void)
{
    for (int i = 0; i < g_cli_n; i++) {
        int k = g_cli[i].key;
        if (k < 0 || k >= K_COUNT) continue;
        entry_set(&TABLE[k], g_cli[i].val);
        g_src[k] = SRC_CLI;
    }
    clamp_config();
}

void config_print_usage(const char *argv0)
{
    printf("Usage: %s [options]\n\n", argv0 ? argv0 : "headhunter");
    printf("Options:\n");
    printf("  --config PATH          config file to load (default headhunter.cfg)\n");
    printf("  --print-config         show every key, where its value came from, and exit\n");
    printf("  --check                cross-check archives against the extracted tree, and exit\n");
    printf("  --help, -h             this message\n\n");
    printf("Overrides (each also a headhunter.cfg key):\n");
    for (int i = 0; i < K_COUNT; i++) {
        const CfgEntry *e = &TABLE[i];
        if (!e->name || !e->flag) continue;
        char lhs[64];
        snprintf(lhs, sizeof(lhs), "--%s %s", e->flag,
                 e->type == T_STR ? "PATH" : "N");
        printf("  %-22s %s\n", lhs, e->help);
    }
    printf("\n  --ahf-root and --assets-root may be repeated; each use appends\n"
           "  another directory to the search list.\n");
    printf("\nData layout -- both sources are required, for different files:\n"
           "  .AHF archives   .AOB models, .PVR textures\n"
           "  extracted tree  .ACT collision, .APT action points, fonts, locale\n"
           "Run --check to verify both.\n");
}

static const char *g_cfg_path = "headhunter.cfg";

const char *config_path(void) { return g_cfg_path; }

int config_parse_args(int argc, char **argv, const char **cfg_path_out)
{
    const char *cfg_path = g_cfg_path;
    int want_print = 0, want_check = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            config_print_usage(argv[0]);
            return 1;
        }
        if (strcmp(a, "--print-config") == 0) { want_print = 1; continue; }
        if (strcmp(a, "--check") == 0)        { want_check = 1; continue; }
        if (strcmp(a, "--config") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: --config needs a path\n", argv[0]);
                return -1;
            }
            cfg_path = argv[++i];
            continue;
        }

        if (strncmp(a, "--", 2) != 0) {
            fprintf(stderr, "%s: unexpected argument '%s' (try --help)\n",
                    argv[0], a);
            return -1;
        }

        /* Accept both "--key value" and "--key=value". */
        const char *name = a + 2;
        const char *inline_val = strchr(name, '=');
        char namebuf[64];
        if (inline_val) {
            size_t n = (size_t)(inline_val - name);
            if (n >= sizeof(namebuf)) n = sizeof(namebuf) - 1;
            memcpy(namebuf, name, n);
            namebuf[n] = '\0';
            name = namebuf;
            inline_val++;
        }

        int matched = -1;
        for (int k = 0; k < K_COUNT; k++)
            if (TABLE[k].flag && strcmp(name, TABLE[k].flag) == 0) { matched = k; break; }

        if (matched < 0) {
            fprintf(stderr, "%s: unknown option '--%s' (try --help)\n",
                    argv[0], name);
            return -1;
        }

        const char *val = inline_val;
        if (!val) {
            if (i + 1 >= argc) {
                fprintf(stderr, "%s: --%s needs a value\n", argv[0], name);
                return -1;
            }
            val = argv[++i];
        }

        int append = (matched == K_ahf_roots || matched == K_asset_roots);
        cli_stage(matched, val, append);
    }

    g_cfg_path = cfg_path;
    if (cfg_path_out) *cfg_path_out = cfg_path;

    if (want_print || want_check) {
        config_load(cfg_path);
        config_apply_args();
        paths_init();
        if (want_print) config_print();
        if (want_check) {
            int missing = paths_check();
            return missing == 0 ? 1 : 1;   /* reported; not a usage error */
        }
        return 1;
    }
    return 0;
}
