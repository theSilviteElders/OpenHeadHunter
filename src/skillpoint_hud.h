/* skillpoint_hud.h -- the skill-point odometer, `API[108]`'s real subject.
 *
 * GROUND TRUTH (this pass): `API[108]` -> `FUN_8c023214` -> `FUN_8c049270`,
 * plus the per-frame half `FUN_8c049420` (called from `FUN_8c04ddb4`, the
 * confirmed 2D pass) and the two leaf helpers `FUN_8c049130` (odometer) and
 * `FUN_8c048fc8` (one digit's UV). Everything below was read out of the SH-4
 * itself; Ghidra's rendering of these four is unusable, every one of them is
 * FPU-heavy (see [[project_sh4_rom_ground_truth]]).
 *
 * WHAT IT IS. Two `.AOB` widgets out of `Hud\`:
 *
 *   counter_skillpoint       8 quads, 64 verts, texture `skill_point`
 *   counter_skillpoint_back  the panel behind them, `counterback` + a
 *                            `skill_point` caption surface
 *
 * The eight quads are DIGIT WHEELS, four for the current score and four for
 * the score being aimed at, laid out 17 model units apart at x -269..-121
 * with a gap between the two groups. Each quad is 17 wide and 20 tall while
 * its texture cell is 17x17 -- the extra 3 units top and bottom are what
 * makes it an odometer: the neighbouring digit shows through as the wheel
 * rolls. `skill_point.PVR` is 128x128 and runs in COLUMNS: digits 0-5 go
 * down the first 17-px column, 6-9 down the second (whose last two cells
 * are a spare `0` and the `/` that separates the two groups -- that glyph
 * comes from the BACK panel, there is no ninth wheel). `FUN_8c048fc8`
 * encodes exactly that: `if (v < 6) dv = v*17/128, du = 0; else
 * dv = (v-6)*17/128, du = 17/128`. Written the other way round it draws a
 * column of slashes, which is how the first version of this module was
 * caught -- see wheel_uv_delta() in the .c.
 *
 * WHAT IT COUNTS. The target comes from a five-entry table at `0x8c149f40`
 * indexed by the PROGRESSION TIER plus one (`FUN_8c093048` = numbered flag
 * 12, values -1..3 -- see [[project_difficulty_tier_correction]]):
 *
 *      250   500   800   1300   1300
 *
 * and `FUN_8c049420` only draws when the game mode is 6, MOTORBIKE (see
 * game_mode.h), condition flag (0xbd, 1) is clear, and the tier is not
 * already the last one. So this is the BIKE LICENCE score panel, not a
 * general HUD counter -- which is the correction this module carries: the
 * old `api_108` comment called it a "HUD skill-point-counter spawn" and
 * stopped there, and nothing said when or why it appears.
 *
 * THE SLIDE. `_DAT_8c20c3c8` is not a position, it is a TIMESTAMP: every
 * comparison in `FUN_8c049420` is against `DAT_8c147b28`, the engine's
 * global seconds clock, and the offset it produces is
 *
 *      now - anchor  in [0, 0.5)   x = 440*(now-anchor) - 220   sliding in
 *                    in [0.5, 3.5) x = 0                        shown
 *                    in [3.5, 4.0) x = -440*(now-anchor-3.5)    sliding out
 *                    >= 4.0        x = -220                     hidden
 *
 * i.e. the panel pops in for three seconds whenever the displayed integer
 * changes, then leaves. `FUN_8c049270` sets the anchor to `now - 5000`, so
 * it starts hidden. Reading it as a position instead of a timestamp is what
 * makes the ladder in `FUN_8c049420` look nonsensical; as a timestamp every
 * branch is an ordinary re-trigger rule.
 *
 * `API[109]` (`FUN_8c023228` -> `FUN_8c049a9e`) is the same system's getter:
 * it pushes `_DAT_8c20c3d0`, which `FUN_8c049420` clears while the current
 * value is still below the target and raises to 1 when it is not -- the
 * "goal reached" flag. Its old label, `get_env_value`, was wrong.
 */
#ifndef HH_SKILLPOINT_HUD_H
#define HH_SKILLPOINT_HUD_H

/* API[108] / FUN_8c049270 -- load both widgets and arm the counter for the
 * current progression tier. Safe to call repeatedly; the DC's own call sites
 * are one per script, once per level. */
void skillpoint_hud_spawn(void);

/* API[109] / FUN_8c049a9e -- 1 once the displayed score has reached the
 * tier's target, 0 while it is still below it. */
int  skillpoint_hud_goal_reached(void);

/* THE SCORE. Corrected in todo.md (488): the first version of this module
 * had a `skillpoint_hud_add(points)` that simply moved the value, which is
 * not how the DC does it at all. `FUN_8c049978` (from FUN_8c0f2ff4) and
 * `FUN_8c049a14` (from FUN_8c041a5c) do not add and subtract a score --
 * they drive a RAMP, and the per-frame half integrates it:
 *
 *   award(x):    if (x * 15 > peak) peak = x * 15;
 *                ramp += x * GAIN[tier+1];      GAIN {.5 .4 .3 .25 .2}
 *                if (ramp > ramp_max) ramp = ramp_max;      (ramp_max .35)
 *   penalty(x):  ramp = 0; peak = 0;
 *                if (value != target) value = max(0, value - x*PEN[tier+1]);
 *                                               PEN  {0 1 2 5 5.5}
 *   each frame:  value += 4.5 * peak * ramp;
 *                if (value >= target) { value = target; goal fires once }
 *
 * So the counter climbs on its own for as long as something keeps feeding
 * it, and a mistake both stops the climb and costs points -- a continuous
 * driving score, which is what a licence run is. Both tables are read from
 * the ROM (0x8c133d9c / 0x8c133db0) and both are indexed by progression
 * tier + 1, with index 7 an early return in both functions. */
void  skillpoint_hud_award(float x);    /* FUN_8c049978 */
void  skillpoint_hud_penalty(float x);  /* FUN_8c049a14 */
float skillpoint_hud_value(void);
float skillpoint_hud_target(void);
void  skillpoint_hud_restore(float value); /* (1794) _DAT_8c149f38 = _DAT_8c2d1c2c: checkpoint, saved game */
void  skillpoint_hud_new_game(void);       /* FUN_8c048f90 */

/* Registers the overlay hook. Idempotent. */
void skillpoint_hud_init(void);
void skillpoint_hud_shutdown(void);

/* Drops the loaded widgets so the next spawn re-reads them out of whatever
 * archive is open -- the models are per-level. */
void skillpoint_hud_reset(void);

#endif /* HH_SKILLPOINT_HUD_H */
