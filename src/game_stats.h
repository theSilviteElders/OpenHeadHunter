#ifndef HH_GAME_STATS_H
#define HH_GAME_STATS_H
#include <stdio.h>

/* (1763) The statistics the end screen shows (end_credits.h).
 *
 * ROM: a running block 0x8c2388dc.. {ticks, enemies, rats, speed sum, speed
 * samples} and the totals in the checkpoint block (0x8c2cf04c + 0x134c..:
 * seconds, enemies, rats, speed sum, samples), which is what a save carries.
 *   ticks    main loop FUN_8c04efe0, every frame (30 a second)
 *   enemies  FUN_8c0648a4 / FUN_8c0df116       rats  FUN_8c0b7be4
 *   speed    FUN_8c0f2ff4: km/h of the bike once a second, counted even at 0
 *   FUN_8c073f28  checkpoint: running -> totals, the rest of a second stays
 *   FUN_8c073ee4  "Continue": enemies and rats since the checkpoint are void
 *   FUN_8c073ef4  new game / loaded game: the whole running block is void
 * Deviation: the ROM never zeroes the totals for a New Game from the title;
 * the port does, else a second game in one session would show the first's. */
typedef struct { unsigned seconds, enemies, rats, speed_sum, speed_n; } GameStats;

void game_stats_tick(float dt);
void game_stats_enemy(void);
void game_stats_rat(void);
void game_stats_bike(float dt, float kmh);
void game_stats_checkpoint(void);                  /* FUN_8c073f28 */
void game_stats_continue(void);                    /* FUN_8c073ee4 */
void game_stats_drop_running(void);                /* FUN_8c073ef4 */
void game_stats_new_game(void);
const GameStats *game_stats_totals(void);
int  game_stats_write(FILE *f);
int  game_stats_read(FILE *f);                     /* older saves end before it: zeros */
#endif
