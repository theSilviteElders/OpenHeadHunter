/* game_mode.h -- the global game-mode register (DC: DAT_8c14b61c).
 *
 * One wide mode space, not a small enum: the ROM's own comparisons against
 * FUN_8c073980() run from 0 to 30. Scripts reach it through API[224]
 * (set) / API[223] (get); the port had neither wired, so a script that set
 * mode 5 and read it straight back got 0.
 *
 * Values scripts actually pass, from the corpus (todo.md entry 19):
 *
 *    5  on foot        6  motorbike      0  cutscene
 *    1  MAINMENU       3  VRMENU        24  5060HZ
 *
 * But those six are only the script-visible half. Sweeping every caller of
 * the DC's two writers (FUN_8c073870 / FUN_8c073904) turns up 35 call sites
 * with a resolvable constant, covering modes 2, 4, 5, 8..13, 15..19, 21..23,
 * 26..30 -- most of which no script ever sets, because they are entered from
 * engine C code only. See todo.md (99) for what those are.
 *
 * DEFERRAL, ground-truthed but deliberately NOT modelled here: the DC's
 * FUN_8c073870 begins `if (current == 13) { *0x8c30e9dc = new; return; }`
 * -- while mode 13 is active, mode changes are parked instead of applied.
 * The parked value is committed later at 0x8c116dc2, which loads 0x8c30e9dc
 * and calls the *other* writer, FUN_8c073904 (which also raises a flag at
 * 0x8c151478). Implementing half of that -- parking without a commit
 * trigger -- would be worse than not modelling it, so game_mode_set() is a
 * plain store. Both addresses are recorded here so the next pass does not
 * have to re-find them.
 */

#ifndef GAME_MODE_H
#define GAME_MODE_H

/* API[224] / FUN_8c073870. */
void game_mode_set(int mode);

/* API[223] / FUN_8c073980. Defaults to 0 (cutscene), the DC's zero-init. */
int  game_mode_get(void);

/* (706) DAT_8c14b498 for a mode -- the tick-stage bits FUN_8c04efe0 tests
 * (game_mode_flags.c has the table and the bit names). */
unsigned game_mode_tick_flags(int mode);

/* (853) Die DC wechselt den Modus fuer eine verschachtelte Spielschleife
 * immer gleich: `prev = get(); set(m); FUN_8c04efe0(0); set(prev)` --
 * API[426] (0x11), die Meldungsbox (10), die Modale (9/11). Dort ist das
 * ein C-Stapel und damit streng LIFO. Im Port laufen solche Wartezustaende
 * nebeneinander und enden in beliebiger Reihenfolge; dieser Stapel haelt
 * die Kette trotzdem richtig: push merkt den Vormodus, pop eines Eintrags
 * mitten im Stapel reicht dessen Vormodus an den Eintrag darueber weiter,
 * und nur das Entfernen des obersten setzt den Modus zurueck -- und auch
 * das nur, wenn ihn inzwischen niemand anders umgestellt hat.
 * Rueckgabe: ein Griff > 0, oder 0, wenn der Stapel voll ist. */
int  game_mode_push(int mode);
int  game_mode_push_hook(unsigned flags);   /* (1908) mode 0x16, FUN_8c073eba */
void game_mode_pop(int handle);

/* (809) 0 in the modes whose object tick skips the hero tick FUN_8c103168
 * (0, 18, 23 = cutscene, 29) -- game_mode_flags.c. */
int game_mode_runs_hero(int mode);
/* (841) FUN_8c04ddb4: the world HUD (radar, wheel, gauges, bike) is drawn
 * only while the mode carries tick flag 0x40 and no letterbox is up;
 * indicators also in mode 10.  Not in the pause menu (mode 2). */
int game_mode_world_hud(void);
int game_mode_indicators(void);
/* (2065) does this mode run the level simulation FUN_8c04d830 (flag 2) /
 * the render list FUN_8c04dc12 (flag 1)?  Neither in the pause menu.
 * HH_PAUSE_SIM_OLD=1 = both always yes. */
int game_mode_sim_runs(void);
int game_mode_render_runs(void);
/* (842) how often FUN_8c081af6 runs per DC frame: 0, 1 or 2 */
int game_mode_indicator_passes(void);
#define GM_TICK_RENDER  0x001u   /* 0x8c04f09a: the world's render list FUN_8c04dc12 */
#define GM_TICK_LEVEL   0x002u
#define GM_TICK_ZONES   0x010u
#define GM_TICK_AI_ZONE 0x020u
#define GM_HUD_SKIPPED  0x040u
#define GM_MENU_ALLOWED 0x080u

#endif /* GAME_MODE_H */
