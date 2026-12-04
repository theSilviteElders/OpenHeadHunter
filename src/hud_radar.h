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

/* API[418] -- the two-letter floor code ("F1", "B3") drawn right-aligned in
 * the radar box's top-right corner; longer strings are kept but not drawn,
 * exactly as FUN_8c0b2758's `strlen < 3` gate does. (631) */
void hud_radar_set_floor_label(const char *label);

/* API[420]: five packed colours, passed as raw ints by the scripts. */
void hud_radar_set_colors(unsigned int c0, unsigned int c1, unsigned int c2,
                          unsigned int c3, unsigned int c4);

/* API[419] / API[416]: two small integer state fields. Their exact
 * meanings are not ground-truthed; `mode` is treated as an enable/style
 * selector (0 hides the radar) since that is the only reading consistent
 * with every corpus call site. */
void hud_radar_set_mode(int mode);
/* (1161) 0x8c0b2510 / 0x8c0b2526: G_8c25bfb4, the options page's RADAR row.
 * 0 = rotating (turns with the camera), 1 = static (north up). */
void hud_radar_set_static(int on);
int  hud_radar_static(void);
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
int  hud_radar_enemy_alert(int ref);       /* (645) 0 when unknown */

/* API[59] / FUN_8c02ab98 -- der UNTERGRENZE des globalen Alarmlevels
 * (todo.md 525). `FUN_8c0591ac` beginnt seinen Rundgang ueber die
 * Gegnerliste nicht bei 0, sondern bei `_DAT_8c235598`:
 *
 *     hoechst = _DAT_8c235598;
 *     fuer jeden lebenden Gegner: hoechst = max(hoechst, gegner[0x1323]);
 *     if (hoechst != _DAT_8c235594) { ... _DAT_8c235594 = hoechst; ... }
 *
 * Ein Skript kann den Alarm also auf eine MINDESTstufe heben, die kein
 * Gegner mehr unterschreiten kann. Das alte Etikett `set_global_script_id`
 * war aus der Tabellenposition geraten; `api_059` hatte gar keinen
 * Kommentar.
 *
 * Derselbe Rundgang meldet nebenbei **Ereignis 0x1c**, wenn KEIN Gegner
 * mehr lebt -- einmalig, durch `_DAT_8c2355a8` gesperrt. */
void hud_radar_set_alert_floor(int level);
/* (702) FUN_8c0591ac runs once a frame: the max over the roster against the
 * stored level, event 0x16 on a change.  Called from the per-frame pass. */
void hud_radar_alert_frame(void);
int  hud_radar_alert_floor(void);

/* HH_ALERT_TEST=1 -- prueft den Boden gegen den Gegner-Hoechstwert. */
void hud_radar_alert_selftest(void);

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
/* ------------------------------------------------------------------ */
/* Contact-blip pool -- API[413]/[414]/[415]/[417]/[422]                */
/*                                                                      */
/* The DC does not plot "every object near the player". It plots one    */
/* record per entry in a 0x28-byte pool at 0x8C25BA98, counted by       */
/* _DAT_8c25bf48, that scripts fill explicitly. Three constructors,     */
/* all writing the same record:                                         */
/*                                                                      */
/*   FUN_8c0b123e(obj)          API[417] -- follow a live object        */
/*   FUN_8c0b110c(id, value)    API[413] -- follow an entity by id      */
/*   FUN_8c0b12e8(x, z, k, f)   API[422] -- a fixed world point         */
/*                                                                      */
/* plus FUN_8c0b1388(id) to remove one (API[414], swap-with-last) and   */
/* FUN_8c0b1424() to drop them all (API[415]).                          */
/*                                                                      */
/* Record layout, recovered from the three constructors together (the   */
/* decompile addresses the same record from two different bases, which  */
/* is why +0x00 and +0x10 both look like "the first field"):            */
/*                                                                      */
/*   +0x00 f32  world X        (point blips only)                       */
/*   +0x08 f32  world Z        (point blips only)                       */
/*   +0x0c i32  kind/label     (point blips only)                       */
/*   +0x10 i32  id             (obj->+0x1c for object blips)            */
/*   +0x14 i32  value                                                   */
/*   +0x18 ptr  the followed object, 0 for a point blip                 */
/*   +0x1c i32  active, always 1 at construction                        */
/*   +0x20 i32  flag                                                    */
/*   +0x24 i32  0                                                       */
/*                                                                      */
/* Note FUN_8c0b1388 copies only +0x10 and +0x14 when it swaps the last */
/* record down. That is what the ROM does; it is transcribed, not       */
/* "fixed", and the consequence is noted in hud_radar.c.                */
/* ------------------------------------------------------------------ */

/* FUN_8c0b123e -- follow an objman slot. `id` is the script-visible id the
 * DC reads out of the object (obj+0x1c); pass -1 if there is none. */
void hud_radar_blip_add_object(int handle, int id);

/* FUN_8c0b110c -- follow an entity by id, resolving it to a live object. */
void hud_radar_blip_add_id(int id, int value);

/* FUN_8c0b12e8 -- a blip at a fixed world XZ. Returns the pool index. */
int  hud_radar_blip_add_point(float x, float z, int kind, int flag);

/* FUN_8c0b1388 -- remove every blip carrying `id`. */
void hud_radar_blip_remove(int id);
/* (697) The +0x1c active flag of blip `index` (FUN_8c0b1208's record):
 * the race hides a checkpoint's blip when it is passed. */
void hud_radar_blip_set_active(int index, int on);

/* FUN_8c0b1424 -- drop the whole pool. */
void hud_radar_blips_reset(void);

int  hud_radar_blip_count(void);

int  hud_radar_active(void);

#endif /* HUD_RADAR_H */
