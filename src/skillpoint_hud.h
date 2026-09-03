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
 * rolls. `skill_point.PVR` is 128x128, six 17-px cells per row, digits 0-5
 * on row 0 and 6-9 on row 1, which is exactly the split `FUN_8c048fc8`
 * encodes as `if (v < 6) du = v*17/128, dv = 0; else du = (v-6)*17/128,
 * dv = 17/128`.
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

/* The score itself. `FUN_8c049978` (called from FUN_8c0f2ff4) and
 * `FUN_8c049a14` (from FUN_8c041a5c) are the DC's award/penalty pair; only
 * the value they move is modelled here, not their own easing. */
void  skillpoint_hud_add(float points);
float skillpoint_hud_value(void);
float skillpoint_hud_target(void);

/* Registers the overlay hook. Idempotent. */
void skillpoint_hud_init(void);
void skillpoint_hud_shutdown(void);

/* Drops the loaded widgets so the next spawn re-reads them out of whatever
 * archive is open -- the models are per-level. */
void skillpoint_hud_reset(void);

#endif /* HH_SKILLPOINT_HUD_H */
