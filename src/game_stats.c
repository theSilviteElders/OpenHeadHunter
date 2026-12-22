#include "game_stats.h"
#include <string.h>
#include <stdlib.h>

static GameStats s_run, s_total;
static float s_sec, s_bike_t;

void game_stats_tick(float dt)  { s_sec += dt; while (s_sec >= 1.0f) { s_sec -= 1.0f; s_run.seconds++; } }
/* HH_STATS_TRACE=1: every count with the running block */
static int trace(void) { static int t = -1; if (t < 0) { const char *e = getenv("HH_STATS_TRACE"); t = e && e[0] == '1'; } return t; }
static void show(const char *what)
{
    if (trace()) fprintf(stderr, "[stats] %s: %us, enemies %u, rats %u, speed %u/%u (totals %us/%u/%u/%u/%u)\n", what,
                         s_run.seconds, s_run.enemies, s_run.rats, s_run.speed_sum, s_run.speed_n,
                         s_total.seconds, s_total.enemies, s_total.rats, s_total.speed_sum, s_total.speed_n);
}

void game_stats_enemy(void)     { s_run.enemies++; show("enemy"); }
void game_stats_rat(void)       { s_run.rats++; show("rat"); }

void game_stats_bike(float dt, float kmh)
{
    s_bike_t += dt;
    if (s_bike_t < 1.0f) return;
    s_bike_t -= 1.0f;
    if (kmh > 0.0f) s_run.speed_sum += (unsigned)kmh;
    s_run.speed_n++;
    if (s_run.speed_n % 10 == 0) show("bike");
}

void game_stats_checkpoint(void)
{
    s_total.seconds   += s_run.seconds;
    s_total.enemies   += s_run.enemies;
    s_total.rats      += s_run.rats;
    s_total.speed_sum += s_run.speed_sum;
    s_total.speed_n   += s_run.speed_n;
    memset(&s_run, 0, sizeof s_run);
    show("checkpoint");
}

void game_stats_continue(void)     { s_run.enemies = s_run.rats = 0; }
void game_stats_drop_running(void) { memset(&s_run, 0, sizeof s_run); s_sec = s_bike_t = 0.0f; }
void game_stats_new_game(void)     { game_stats_drop_running(); memset(&s_total, 0, sizeof s_total); }
const GameStats *game_stats_totals(void) { return &s_total; }

int game_stats_write(FILE *f) { return fwrite(&s_total, sizeof s_total, 1, f) == 1; }
int game_stats_read(FILE *f)
{
    game_stats_new_game();
    GameStats t;
    if (fread(&t, sizeof t, 1, f) != 1) return 0;
    s_total = t;
    return 1;
}
