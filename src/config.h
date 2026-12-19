#ifndef HH_CONFIG_H
#define HH_CONFIG_H

/* Longest value a single string key can hold. Root *lists* are stored as one
 * semicolon-separated string, so this has to fit the whole default archive
 * list (10 roots, ~250 chars) with room to spare. */
#define HH_CFG_STR 1024

typedef struct {
    int   window_width;
    int   window_height;
    float fov_degrees;
    int   vsync;
    /* Frame-rate cap in frames per second; 0 disables the limiter.
     * Defaults to 30, which is what the Dreamcast original runs at -- the
     * port was previously free-running at ~500 fps, which is not just wasted
     * work: every gameplay update is dt-scaled, so a wildly different frame
     * cadence changes how animation blending and the ground-snap/collision
     * step behave compared with the machine this code was derived from. */
    int   max_fps;
    int   ahf_index;
    int   starting_scene;  /* 0 = browser, 1 = level */
    int   language;        /* 0=English, 1=German, 2=French, 3=Spanish, 4=Italian */
    /* (682) the four DATA/Options rows, the DC's H_HUNTER_SYS half:
     * 1 = stereo / on / on / rotating, 0 = mono / off / off / static */
    int   opt_audio, opt_vibration, opt_subtitle, opt_radar;
    /* (1542) 60 = NTSC/PAL-60 (30 Logiktakte/s), 50 = PAL-50 (25/s) -- DAT_8c149f5c */
    int   video_hz;
    /* (1543) DAT_8c147b40, the PAL console: 1 = boot at 50 Hz and ask 50/60
     * before the title (5060HZ.ASB, like the PAL Dreamcast), 0 = NTSC */
    int   pal_console;

    /* ---- Paths ----------------------------------------------------------
     * Every one of these was a hardcoded literal before; see paths.h for the
     * five places they came from. An EMPTY string means "use the built-in
     * default", which is what an existing headhunter.cfg written by an older
     * build produces -- so upgrading changes nothing until a key is set.
     *
     * The two *_roots keys are semicolon-separated lists, tried in order. */

    /* Directories holding the .AHF archives. Default is the 10-entry list
     * that used to live in ahf_fileio.c. */
    char  ahf_roots[HH_CFG_STR];

    /* Directories holding the extracted per-archive trees. Default
     * "assets;../assets". Source of .ACT collision and .APT action points
     * (which are never read from an archive), plus the font and locale
     * fallback. Models and textures do NOT come from here -- see paths.h. */
    char  asset_roots[HH_CFG_STR];

    /* Installationsverzeichnis (1665/1667): leer = "install", sonst
     * "../install"; $HH_INSTALL_DIR geht vor. */
    char  install_dir[HH_CFG_STR];

    /* Mod-Liste (1667): ';'-getrennt, Vorrang in Listenreihenfolge (der erste
     * gewinnt). "-name" schaltet einen Mod ab, "-*" alle nicht genannten.
     * Nicht genannte Mods folgen alphabetisch.  Leer = alle alphabetisch. */
    char  mods[HH_CFG_STR];

    /* Font atlases, relative to an asset root. Default
     * "HEADHUNTER/TEXTURE/FONTS". */
    char  font_subdir[HH_CFG_STR];

    /* Locale CSV subdirectory inside an extracted archive, and the archive
     * carrying the three shared tables. Defaults "LOCALE" / "HEADHUNTER". */
    char  locale_subdir[HH_CFG_STR];
    char  locale_shared_archive[HH_CFG_STR];

    /* ---- Output destinations -------------------------------------------- */
    char  screenshot_dir[HH_CFG_STR];   /* default "/tmp"  */
    char  export_dir[HH_CFG_STR];       /* default "/tmp"  */
    char  log_dir[HH_CFG_STR];          /* default "/tmp"  */

    /* ---- Behaviour ------------------------------------------------------ */

    /* Disc bitmask: 1 = cd1, 2 = cd2, 3 = both. Archive roots belonging to a
     * disabled disc are dropped, so a cd1-only run cannot accidentally pull
     * in back-half content. Default 3 (previous behaviour). */
    int   discs;

    /* Print the resolved path report at startup. */
    int   verbose_paths;

    /* Run paths_check() at startup and warn about archives with no extracted
     * directory. Default 1 -- it is cheap and the failure it catches
     * (missing assets/, so every model silently fails to load) is otherwise
     * very hard to recognise. */
    int   check_assets;

    /* Open the first attached SDL game controller at startup. Default 1.
     *
     * Set it to 0 for any unattended/headless run. SDL_VIDEODRIVER=offscreen
     * turns off *video* only -- the joystick and game-controller subsystems
     * keep enumerating real hardware and keep delivering button events, so a
     * controller lying on the desk drives the level scene's key bindings
     * (SPACE cycles the archive, A reloads the level) while a measurement is
     * running. That is what made repeated headless runs of the same build
     * disagree with each other; see todo.md (172). */
    int   gamepad;
} HHConfig;

extern HHConfig g_config;

void config_load(const char *path);
void config_save(const char *path);

/* ---- Command line --------------------------------------------------------
 * main.c ignored argc/argv entirely before. config_parse_args() records
 * overrides without applying them (the config file has not been read yet at
 * that point) and returns:
 *
 *    0  carry on and run the game
 *    1  a terminal action already ran (--help / --print-config / --check)
 *   -1  a bad argument was given, message already printed
 *
 * The path to load the config from is returned through `cfg_path_out`, which
 * defaults to "headhunter.cfg". config_apply_args() is called by game_init()
 * right after config_load() to stamp the overrides on top. */
int  config_parse_args(int argc, char **argv, const char **cfg_path_out);
void config_apply_args(void);
void config_print_usage(const char *argv0);

/* The config file in effect -- "headhunter.cfg" unless --config said
 * otherwise. game_init()/game_shutdown() load and save through this so that
 * --config round-trips instead of writing back to the default file. Kept here
 * rather than in game.h so the CLI does not have to touch that header. */
const char *config_path(void);

/* Dumps every key with its effective value, marking which ones came from a
 * default, the file, or the command line. */
void config_print(void);

/* Split a semicolon-separated list into `out`; returns the count.
 * Empty entries are skipped. Shared with paths.c. */
int  config_split_list(const char *text, char out[][512], int max_items);

#endif
