#include "kamui2.h"
#include "game.h"

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    game_init();

    // FUN_8c11eca4 runs the main render loop internally until quit
    game_main_loop();

    game_shutdown();
    return 0;
}
