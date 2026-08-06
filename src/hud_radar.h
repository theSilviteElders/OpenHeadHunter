/* hud_radar.h — the always-on in-game radar/minimap HUD.
 *
 * Backs ASB API[412]/[416]/[419]/[420]/[421], the cluster every level
 * script sets up (66-78 corpus scripts each). Ground truth:
 *
 *   API[412] init_hud_radar    -> FUN_8c027e74 -> FUN_8c0b2310
 *   API[416] set_radar_state   -> FUN_8c027efc -> FUN_8c0b1378
 *   API[419] set_radar_mode    -> FUN_8c027f74 -> FUN_8c0b1858
 *   API[420] set_radar_colors  -> FUN_8c027f9c -> FUN_8c0b22e0
 *   API[421] set_radar_params  -> FUN_8c027ff0 -> FUN_8c0b1888
 *
 * FUN_8c0b2310 is the informative one: it builds six named 2D sprite
 * widgets through FUN_8c09934a (the confirmed 2D widget builder) from the
 * string literals `radar_jack`, `hud_radar_jam`, `radar_scan`,
 * `hud_radar_text`, `radar_target` and `radar_location` -- all six of
 * which ship as real per-level assets under `TEXTURE\HUD\`. So the radar
 * is a composite of real sprites, not procedural drawing, and this module
 * uses those same sprites.
 *
 * WHAT IS AND IS NOT FAITHFUL. The sprite set, the screen rect, the world
 * scale and the colour set all come from the scripts' own arguments and
 * the game's own assets. The per-sprite composition rules (which sprite
 * sits where, how the scan sweep is driven, what `hud_radar_jam` and
 * `radar_location` react to) live in FUN_8c0b1888's neighbours and were
 * not decompiled -- placement here is the obvious reading (scan disc
 * filling the rect, jack blip centred and rotated to the player's
 * heading, targets plotted by world offset) and is explicitly an
 * approximation. See todo.md.
 */

#ifndef HUD_RADAR_H
#define HUD_RADAR_H

/* API[412]: load the six HUD sprites out of the current archive and
 * install the per-frame draw hook. Safe to call repeatedly. */
void hud_radar_init(void);

void hud_radar_shutdown(void);

/* API[421]: screen rect in DC 640x480 coordinates plus the world->radar
 * scale factor. ANGELA_F1.ASB passes (462, 35, 128, 128, 0.05) -- a
 * 128x128 panel in the top-right corner covering ~2560 world units. */
void hud_radar_set_params(float x, float y, float w, float h, float scale);

/* API[420]: five packed colours, passed as raw ints by the scripts. */
void hud_radar_set_colors(unsigned int c0, unsigned int c1, unsigned int c2,
                          unsigned int c3, unsigned int c4);

/* API[419] / API[416]: two small integer state fields. Their exact
 * meanings are not ground-truthed; `mode` is treated as an enable/style
 * selector (0 hides the radar) since that is the only reading consistent
 * with every corpus call site. */
void hud_radar_set_mode(int mode);
void hud_radar_set_state(int state);

/* Global alert level 0..3 (_DAT_8c235594): 0 = none, 1 = WARNING yellow,
 * 2 = DANGER yellow, 3 = DANGER red. Selects the radar's state overlay and,
 * on the DC, also drives the adaptive combat music. */
void hud_radar_set_alert(int level);
int  hud_radar_get_alert(void);

/* Per-enemy alert level (0..3) keyed by object reference; the global level is
 * the max across all registered enemies, mirroring FUN_8c0591ac's roster
 * scan. API[186]/set_enemy_ai_state feeds this from its state table. */
void hud_radar_set_enemy_alert(int ref, int level);
void hud_radar_clear_enemy_alerts(void);

/* Radar jamming (_DAT_8c25bf54 / _DAT_8c25bfb8). The radar fades to static
 * whenever the global alert level is 3, at 0.01 per frame, and recovers the
 * same way -- a combat effect, driven entirely by hud_radar_set_alert().
 * There is nothing to switch it on. What CAN be switched is suppression:
 * FUN_8c01c040, the Aquadome Gladiator boss director, is the ROM's only
 * caller of the suppress setter. hud_radar_get_jam() returns the raw fade
 * level, 1.0 = clear, 0.0 = fully jammed. */
void  hud_radar_set_jam_suppressed(int suppressed);
float hud_radar_get_jam(void);

/* Non-zero once init succeeded and at least one sprite loaded. */
int  hud_radar_active(void);

#endif /* HUD_RADAR_H */
