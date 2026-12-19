#include "kamui2.h"
#include "game.h"
#include "config.h"
#include "install.h"
#include "vfs.h"

/* argc/argv used to be discarded outright. They now feed the config suite:
 * config_parse_args() stages any --key overrides and records which config file
 * to read, which game_init() then loads before applying them (see
 * config_apply_args()). Terminal actions -- --help, --print-config, --check --
 * run inside the parser and are reported through its return value.
 *
 * Overrides are staged rather than applied here because the config file has
 * not been read yet at this point; applying them now would just let
 * config_load() overwrite them again. */
int main(int argc, char **argv)
{
    {   /* Installationsverzeichnis (docs/features.md): eigener Lauf ohne Fenster */
        int ir = install_main(argc, argv);
        if (ir >= 0) return ir;
    }
    vfs_want();     /* (1665) Spieldaten aus install/, wenn vorhanden */
    int r = config_parse_args(argc, argv, NULL);
    if (r != 0)
        return r < 0 ? 2 : 0;      /* -1 = usage error, 1 = already did its job */

    game_init();

    // FUN_8c11eca4 runs the main render loop internally until quit
    game_main_loop();

    game_shutdown();
    return 0;
}
