#ifndef HH_HUD_GAUGE_H
#define HH_HUD_GAUGE_H

/* hud_gauge.c -- the DC's three named, positioned HUD gauges (todo.md 623).
 *
 * Ground truth: a 0x54-byte record table at 0x8c24378c, three records --
 *
 *     record[0] @ 0x8c24378c   "slot 0"   boss / objective gauge
 *     record[1] @ 0x8c2437e0   "slot 1"   the player's HP gauge (`hud_ah`)
 *     record[2] @ 0x8c243834   "slot 3"   a second general gauge
 *
 * (the script-facing slot numbers are 0, 1 and 3; there is no slot 2 --
 * "2" in every selector means "records 0 AND 1", the boss-fight layout).
 *
 * Record layout, from its writers: +0x00 enabled, +0x04 x, +0x08 y (floats,
 * 640x480 space), +0x0c alpha 0..1, +0x10 fade delay in frames, +0x14 bar
 * length (330), +0x18 bar height (10), +0x1c label (strcpy), +0x3c current
 * state, +0x40 target state (2 = shown, 3 = hidden, 4 = in transition),
 * +0x44 value, +0x48 maximum, +0x4c the integer the HP gauge shows, which
 * ramps toward the real value one unit per frame.
 *
 * The functions:
 *   FUN_8c07cca0(mode, x, y, label)  API[439]  activate: 0 -> rec0, 3 -> rec2,
 *                                              1 -> rec1 (+ the hud_ah/ammo
 *                                              widgets), 2 -> rec1 + rec0
 *   FUN_8c07e598(value, max, slot)   API[442]  feed a value; slot 1 also ramps
 *   FUN_8c07cac4(sel, snap)          API[440]  target = shown (snap 2: at once)
 *   FUN_8c07cba8(sel, snap, -)       API[441]  target = hidden (snap 2: at once)
 *   FUN_8c07d200(rec)                per frame fade, 0.1 per frame after the delay
 *   FUN_8c07d338(-, rec)             draw rec0/rec2: bar + label
 *   FUN_8c07d808()                   draw rec1 = hud_ah, the player HP widget
 *   FUN_8c07d000()                   deactivate rec0 -- from the level reset
 *                                    FUN_8c094e6c and the boss director
 *
 * What this port draws is a stand-in: a flat bar of the DC's 330x10 with the
 * label in Font_EstileSmall above it (FUN_8c07d338 puts the text at
 * `y - line_height/2 - 9`, left-aligned at x -- FUN_8c0ea1f6 is the line
 * height, FUN_8c0e8460 the left-aligned drawer). The textured sprite work
 * around the bar is not reproduced. Record 1 keeps its state here, but the
 * drawing stays with player_hp.c, which reads anchor, alpha and visibility
 * from this table. */

void hud_gauge_init(void);

void hud_gauge_activate(int mode, int x, int y, const char *label);   /* API[439] */
void hud_gauge_set_value(float value, float max, int slot);           /* API[442] */
void hud_gauge_show(int sel, int snap);                               /* API[440] */
void hud_gauge_hide(int sel, int snap);                               /* API[441] */
void hud_gauge_hp_changed(void);                                      /* (1781) FUN_8c1125b0: 5 s */
void hud_gauge_hero_tick(int ticks, float aim, float armour, int alert);
void hud_gauge_boss_tick(void);
void hud_gauge_deactivate_boss(void);                                 /* FUN_8c07d000 */
void hud_gauge_tick(void);
void hud_gauge_level_reset(void);                                      /* (1148) FUN_8c094e6c */
int  hud_gauge_rom_rules(void);                                         /* (1148) HH_HUD_AH_ROM */                                            /* FUN_8c07d200 x3 */

/* Read side, by script slot (0, 1, 3). */
int         hud_gauge_enabled(int slot);
int         hud_gauge_target_shown(int slot);   /* (1352) FUN_8c07e670 */
int         hud_gauge_drawn(int slot);      /* enabled and not stably hidden */
float       hud_gauge_alpha(int slot);
float       hud_gauge_x(int slot);
float       hud_gauge_y(int slot);
const char *hud_gauge_label(int slot);
void hud_gauge_set_player_label(const char *label);                  /* API[443] */
float       hud_gauge_value(int slot);
float       hud_gauge_max(int slot);

/* HH_GAUGE_TEST=1: run the fade state machine on record 2 and print the
 * numbers it goes through; =2 also leaves a demo gauge on screen. */
void hud_gauge_selftest(void);

#endif /* HH_HUD_GAUGE_H */
