#ifndef HH_PATHS_H
#define HH_PATHS_H

#include <stddef.h>

/* ---------------------------------------------------------------------------
 * Central path resolution
 *
 * Before this file existed the port resolved paths in five independent,
 * hardcoded places:
 *
 *   ahf_fileio.c:178  10 archive search roots (the only one already shared)
 *   asb_api.c:513/722/808   { "assets", "../assets" }, duplicated three times
 *   locale.c:140            { "assets", "../assets" }, a fourth copy
 *   ui_text.c:64            a fixed "assets/HEADHUNTER/TEXTURE/FONTS"
 *   kamui2.c:1249           a fixed "/tmp/hh_shot_%03d.ppm"
 *
 * All of them now come from here, and every root is overridable from
 * headhunter.cfg or the command line. Defaults reproduce the previous
 * hardcoded behaviour exactly, so an existing config keeps working untouched.
 *
 * THE TWO DATA SOURCES. This port needs both at once, and which one serves a
 * given file type was never written down anywhere. Verified per loader:
 *
 *   .AOB models      ARCHIVE ONLY. aob_load() (aob_loader.c:807) resolves
 *                    through game_ahf_find_entry(), which searches the open
 *                    archive and its supplement and nothing else -- there is
 *                    no filesystem fallback. Every caller passes an
 *                    archive-internal path ("OBJECT\FOO.AOB").
 *   .PVR textures    ARCHIVE ("HEADHUNTER\TEXTURE\%s.PVR" in aob_loader.c and
 *                    asw_loader.c). Font atlases additionally fall back to
 *                    disk, because they live in HEADHUNTER.AHF, which is not
 *                    the archive open during a level.
 *   .ACT collision   DISK ONLY (act_loader.c:176 fopen). Never read from an
 *   .APT actionpts   archive at all (apt_loader.c:88 fopen).
 *   locale .CSV      Archive first, then disk, for the same reason as fonts.
 *
 * So neither source is redundant: drop the archives and there is no geometry
 * or texture; drop the extracted tree and there is no collision, no action
 * points, and no fonts or locale text once a level is open. paths_check()
 * reports on both.
 *
 * (An earlier version of this comment had the .AOB case exactly backwards.
 * The check that settled it: game_ahf_find_entry() has no fopen in it, and
 * every aob_load() call site passes a backslash-separated archive path.)
 * ------------------------------------------------------------------------ */

/* Build the root lists from g_config. Must run after config_load() and before
 * anything resolves a path. Idempotent. */
void paths_init(void);

/* Archive search roots (directories, each with a trailing separator).
 * ahf_fileio.c's ahf_search_path_count()/ahf_search_path() forward here. */
int         paths_ahf_root_count(void);
const char *paths_ahf_root(int i);

/* Disc-Ordner fuer lose Disc-Dateien (STREAMS/, MOVIES/), mit '/'. Ohne
 * Installation: Elternordner jeder Archivwurzel; mit: <install>/data/. */
int         paths_disc_dir_count(void);
const char *paths_disc_dir(int i);

/* Extracted-asset roots (directories, no trailing separator). */
int         paths_asset_root_count(void);
const char *paths_asset_root(int i);

/* Font atlas directories, already joined with the configured subdirectory.
 * Returns paths_asset_root_count() entries. */
int         paths_font_dir_count(void);
const char *paths_font_dir(int i);

/* Locale subdirectory name inside an archive's extracted directory
 * ("LOCALE" by default) and the archive holding the shared tables
 * ("HEADHUNTER" by default). */
const char *paths_locale_subdir(void);
const char *paths_locale_shared_archive(void);

/* Output destinations. Each returns a directory that has been created if it
 * did not exist; on failure it falls back to "." so a write still lands
 * somewhere rather than silently vanishing. */
const char *paths_screenshot_dir(void);
const char *paths_export_dir(void);
const char *paths_log_dir(void);

/* Join an output directory with a filename. `kind` is one of "screenshot",
 * "export", "log"; anything else is treated as "export". */
void paths_output_file(const char *kind, const char *name,
                       char *out, size_t out_size);

/* ---- Disc filter -------------------------------------------------------- */

/* g_config.discs is a bitmask: 1 = cd1, 2 = cd2, 3 = both. Archive roots for
 * an excluded disc are dropped by paths_init(), so nothing downstream needs to
 * know about the filter. This predicate additionally answers "is this specific
 * archive one that only exists on an excluded disc", for the catalog scan. */
int paths_disc_enabled(int disc);          /* disc is 1 or 2 */

/* What an EMPTY value for a given path config key actually resolves to, as a
 * printable string (lists rendered ';'-separated, exactly as the key would
 * accept them back). Returns NULL for a key with no path default.
 *
 * This exists so config_save() can annotate the written file without a second
 * copy of the default strings: the values live here, next to the code that
 * uses them, and config.c only ever asks. */
const char *paths_default_text(const char *cfg_key);

/* ---- Diagnostics -------------------------------------------------------- */

/* One-line-per-root report of what was configured and which roots actually
 * exist on disk. Printed at startup when g_config.verbose_paths is set, and
 * unconditionally by --print-config. */
void paths_report(void);

/* Cross-check the two data sources against each other: every .AHF found under
 * the archive roots should have a matching extracted directory under an asset
 * root. Prints a summary plus, for anything missing, the exact unpack_ahf.py
 * command that would create it. Returns the number of archives with no
 * extracted directory (0 = complete).
 *
 * This only ever reads and reports -- the port never writes into the data set
 * itself. */
int paths_check(void);

#endif
