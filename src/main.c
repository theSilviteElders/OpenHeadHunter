#include "kamui2.h"
#include "game.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    game_init();

    while (!g_input.quit_requested) {
        if (!game_main_loop())
            break;
    }

    game_shutdown();
    return 0;
}
