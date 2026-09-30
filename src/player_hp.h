#ifndef HH_PLAYER_HP_H
#define HH_PLAYER_HP_H

/* The player's health, and a minimal on-screen gauge.
 *
 * Ground truth (todo.md's health/damage investigation, memory
 * project_health_item_investigation): the DC keeps the player's current and
 * maximum health in a fixed player-context struct, not in the generic object
 * record -- `_DAT_8c2e1aac` / `_DAT_8c2e1ab0`, the same pair reachable as
 * `obj+0x98` / `obj+0x9c`. The gauge that draws them is `hud_ah`
 * (`FUN_8c07d808`), gauge slot 1 of a 3-slot widget system; slot 0 is a boss
 * bar and slot 3 is unidentified. `FUN_8c10e8b6` is the damage primitive that
 * API[206]'s blast path calls.
 *
 * This module reproduces the STATE faithfully -- a fixed player-context pair,
 * not a field on GameObject, because that is where the DC keeps it. What it
 * does NOT reproduce is the widget: `hud_ah` is a textured multi-slot gauge
 * built by the DC's 2D widget system, which this port does not have. The bar
 * drawn here is a deliberate stand-in so the value is visible and testable,
 * and it is not claimed to look like the original.
 *
 * The maximum is 100 by default -- and that IS the DC's number (782): the
 * new-game reset FUN_8c026a5c (API[307], from MAINMENU\NEWGAME.ASB) loads
 * 100.0 from 0x8c026a9c into both ctx+0x9c (health) and ctx+0x98 (maximum),
 * and zeroes the armour pool ctx+0xa0 that FUN_8c112676 drains first (see
 * API[267]).  The paragraph that stood here called it a placeholder.
 */

void  player_hp_init(void);

/* Apply damage (positive) and return the health left. Clamped at 0. */
float player_hp_damage(float amount);

/* Heal (positive), clamped at the maximum. */
float player_hp_heal(float amount);

float player_hp_get(void);
float player_hp_max(void);
void  player_hp_set_max(float max_hp);

/* The label the HP gauge carries -- API[443], which passes "Jack Wade" at all
 * 44 of its corpus call sites. */
void        player_hp_set_label(const char *label);
const char *player_hp_label(void);

#endif /* HH_PLAYER_HP_H */
