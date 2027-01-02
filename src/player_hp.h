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
 * not a field on GameObject, because that is where the DC keeps it.  The
 * widget is built too: (1149)/(1150) draw `hud_ah` after FUN_8c07d808 --
 * frame, A and H bars, name, weapon icon, magazine, reserve -- compared with
 * the original screenshots.  (The paragraph that stood here called the bar a
 * stand-in; (1316) retired it.)
 *
 * The maximum is 100 by default -- and that IS the DC's number (782): the
 * new-game reset FUN_8c026a5c (API[307], from MAINMENU\NEWGAME.ASB) loads
 * 100.0 from 0x8c026a9c into both ctx+0x9c (health) and ctx+0x98 (maximum),
 * and zeroes the armour pool ctx+0xa0 that FUN_8c112676 drains first (see
 * API[267]).  The paragraph that stood here called it a placeholder.
 */

void  player_hp_init(void);
void  player_hp_draw_menu(void);   /* (1352) FUN_8c07d808 from the pause pages */

/* Apply damage (positive) and return the health left. Clamped at 0. */
float player_hp_damage(float amount);

/* Heal (positive), clamped at the maximum. */
float player_hp_heal(float amount);
void  player_hp_fill(void);                  /* (2079) the plain store, no HP widget */
void  player_hp_set(float hp);                    /* (1777) FUN_8c0dcb04: the value of the snapshot */
void  player_hp_kill(void);   /* (1272) health = 0, past the armour */

float player_hp_get(void);
float player_hp_max(void);
void  player_hp_set_max(float max_hp);

/* (807) THE ARMOUR POOL ctx+0xa0.  FUN_8c1125b0 (the HP delta behind
 * API[267] and FUN_8c10e8b6's damage) sends a NEGATIVE amount through
 * FUN_8c112676 first: pool += a, and only what goes below 0 reaches the
 * health.  The hero tick drains it by 0.8 / (fps/2) a frame (0x8c1036e2:
 * -0.8 / 25|30) -- 0.8 per second.  Filled by h_adrenaline (item 56,
 * FUN_8c090228: if ctx+0xa4 > pool, pool += ctx+0xa4 -- NOT clamped, and
 * one adrenaline is taken) and by API[521] (no corpus caller).  API[307]
 * zeroes it; ctx+0xa4 = 50.0.  hud_ah reads it (0x8c07d1dc ..), not drawn
 * here. */
float player_hp_armour(void);
float player_hp_armour_max(void);
void  player_hp_armour_reset(void);
void  player_hp_armour_set(float a);              /* (1798) test aid only */
/* once a 30-Hz frame step g (1.0 = one frame) */
void  player_hp_armour_tick(float g);
/* FUN_8c090228's test and effect; 1 = used (the caller removes the item) */
int   player_hp_use_adrenaline(void);

/* The label the HP gauge carries -- API[443], which passes "Jack Wade" at all
 * 44 of its corpus call sites. */
void        player_hp_set_label(const char *label);
const char *player_hp_label(void);

int  player_hp_shown_weapon(void);            /* (2004) hero_weapon_current(), 0 on the motorcycle */
int  player_hp_ammo_item(int item);           /* FUN_8c08fb8e: weapon item -> ammo item, 79 = endless, 0 = none */

#endif /* HH_PLAYER_HP_H */
