#ifndef HH_ASB_LEVEL_H
#define HH_ASB_LEVEL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "aob_loader.h"

/* The script-staged level change: API[229] (destination) + API[234] (entry
 * transform).  See `src/asb_api.c` for the ground truth on both.
 *
 * This lives in its own header rather than in `asb_vm.h` next to the other
 * ASB entry points purely to keep an in-progress file untouched; if that
 * constraint ever lifts, it belongs there.
 *
 * The DC never switches levels inside the script call -- it stages the
 * destination and raises a flag, and something outside the script pass acts
 * on it later.  This port stages identically, and this is the handover point:
 * the scene code calls asb_take_pending_level() once per frame, after
 * asb_manager_execute_all() has returned, and rebuilds the level if it
 * reports one.  Calling it from inside an API handler would tear the level
 * down while the script list is still being walked.
 *
 * Returns 0 when nothing is pending, 1 when a destination was staged without
 * an entry transform, and 2 when both were staged (only then are `pos`, `yaw`
 * and `camera_slot` written).  The pending request is cleared by the call, so
 * one request is applied exactly once.  `pos`, `yaw` and `camera_slot` may be
 * NULL.
 *
 * NOTE: no caller exists yet.  The level teardown/rebuild lives in
 * `game_main.c`, which this pass deliberately did not modify -- so the script
 * side is complete and the applying side is an open, clearly-bounded task,
 * not a half-finished one. */
int asb_take_pending_level(char *name_out, size_t name_cap,
                           float pos[3], float *yaw, int *camera_slot);
/* (646) Apply a staged entry transform once the destination is built. */
void asb_set_entry_transform(const float pos[3], float yaw_rad);
void asb_entry_transform_clear(void);   /* (1790) before every level build */
/* (678) Stage one for the next level change (API[234]'s record), and the
 * flag spaces + the player's place to/from a save file (save_game.c). */
void asb_stage_entry_transform(const float pos[3], float yaw_deg, int cam);
/* (1793) what a saved game takes from the last checkpoint; 0 = save the live state */
typedef struct { char scene[64]; int weapon, cam; unsigned int grid; float hp, points; } AsbCheckpointSave;
int  asb_save_from_checkpoint(AsbCheckpointSave *o);
int  asb_state_serialize(FILE *f);
/* (1797) The live flags (not the checkpoint), for save_game_load()'s undo. */
int  asb_state_serialize_live(FILE *f);
int  asb_state_deserialize(FILE *f, float pos_out[3], float *yaw_out);
/* (1672) Ende von Disc 1 (API[596]): Level + Startpunkt, die der Spielstand
 * statt des laufenden Levels traegt (Disc 2).  0 = keiner gesetzt. */
int  asb_disc_end_continue(char *scene, size_t cap, float pos[3], float *yaw_deg);
void asb_disc_end_clear(void);
void asb_new_game_plus(int award);                 /* (1763) */
int  asb_get_active_character(void);

/* Resolve a script by name against the level's script pool, loading it from
 * the mounted archive on a miss. Returns the manager index, or -1.
 *
 * This is the shared half of what API[160] does; the spawn path needs it too,
 * because a spawned object's TYPE names the scripts it wants (the .AOB's ASLF
 * tag) and something has to turn those names into instances. See
 * `AOBModel.script_names` and todo.md (264). */
int asb_load_script_by_name(const char *name);

/* Like the above, but always creates a NEW instance rather than reusing one
 * already in the pool. A prop needs its own instance: its script keeps the
 * object handle and its own state in script variables, so several props
 * sharing one instance corrupt each other. See asb_api.c for the measurement
 * that made this necessary. */
int asb_load_script_instance(const char *name);

/* ------------------------------------------------------------------ */
/* Runtime static lights -- API[504] registers, API[505] removes        */
/* ------------------------------------------------------------------ */
/* Lights a prop contributes while it is burning: the DC keeps them in a
 * 32-slot table its per-frame vertex-lighting gather walks alongside the
 * level's own. `lighting.c` reads them through these two calls.
 *
 * The cap is the engine's own -- FUN_8c0c7216 errors with "More then 32
 * statics lights" -- not a number chosen here. */
/* AobLight is a typedef without a struct tag, so this header takes the type
 * from aob_loader.h rather than forward-declaring it. That is safe in this
 * direction -- aob_loader.h does not include this file. */
int asb_static_light_count(void);

/* The i-th registered light, with its world position written to `out_world`
 * (may be NULL). Returns NULL for an out-of-range index. */
const AobLight *asb_static_light_at(int i, float out_world[3]);
AobLight *asb_static_light_rec(int i);                         /* (1750) */
int  asb_static_light_owner(int i);                            /* (1751) */
int  asb_static_light_remove(int owner);                       /* FUN_8c055e24, returns how many */
int  asb_static_light_add_object(int handle);                  /* FUN_8c0559ae: the lights of that object's model */
int  asb_static_light_point(int owner, const float pos[3], const float rgb[3], float intensity);   /* JackFireLight at a place */

void asb_static_lights_reset(void);
/* (877) FUN_8c09934a -> FUN_8c0559ae: ein frisch angelegtes Objekt traegt
 * die Lichtsaetze seines Modells selbst ein. HH_SPAWN_LIGHTS=0 = Kontrollarm. */
struct GameObject;
void asb_static_lights_register_object(struct GameObject *obj);

/* ------------------------------------------------------------------ */
/* Enemy noise alerts -- API[197]                                       */
/* ------------------------------------------------------------------ */
/* `mode == 0` alerts every enemy inside `radius`; anything else alerts
 * only the nearest.  `ignore_los` nonzero skips the line-of-sight gate.
 * See src/asb_api.c for the ground truth and the three places this
 * departs from the DC.
 *
 * Here rather than in asb_vm.h for the reason the top of this file
 * already gives: that file is left untouched. */
void asb_alert_enemies_at(const float at[3], float radius, int mode, int ignore_los);

/* (642) Enemy health.  asb_enemy_hit() is FUN_8c05b28c + FUN_8c05b1f4 for
 * the enemy whose spawned object is `obj_slot` (0 when that object is no
 * enemy or already dead): event 0x21, hp -= damage, death at <= 0 with
 * event 0x10, the fall clip, the kill counter, and the room-cleared check
 * (event 0x22).  `variant` is the 0/1 the projectile resolver passes. */
int  asb_enemy_hit(int obj_slot, float damage, int variant, const float from[3]);  /* from: shooter/impact origin, may be NULL */
int  asb_enemy_hit_ex(int obj_slot, float damage, int variant, const float from[3], int heavy);   /* (1755) heavy = descriptor byte +2 */
/* (946) FUN_8c05b558: a stun shot (descriptor byte 3 == 2) -- no damage;
 * +0x4bc4 = the shot's direction, message 0x10000000 (Stun), and 0x10000
 * too while the global alarm is above 1.  1 = the object is an enemy. */
int  asb_enemy_stun_hit(int obj_slot, const float vel[3]);
void asb_enemy_tick(void);
/* (763) Die laufenden Partikelemitter zeichnen -- aus der 3D-Runde. */
/* (893) einen benannten Partikelemitter des Objekts schalten (API[408]/[409],
 * FXFK-Schluessel). 1 = gefunden und geschaltet. */
int  asb_emitter_named(int handle, const char *name, int on);
/* (893) Weltobjekt ueber den Namen (FXFK mit +0xc != 0). -1 = keins. */
int  asb_world_object_by_name(const char *name);
/* (1300) API[408] body: start a named particle emitter on an object.
 * 1 started, 0 already running, -1 not found / full. */
int  asb_emitter_start_named(int handle, const char *name);
/* (903) Laservisiere (laser_sight.c), im Post-Render-Haken mit der Weltkamera. */
void asb_laser_render(void);
void asb_emitters_render(void);              /* (644) reaction clips run out */
int  asb_enemy_index_for_object(int obj_slot);
/* (1674) fuer aquadome_fight.c */
int   asb_enemy_index_of_handle(int handle);
float asb_enemy_hp_get(int idx);
void  asb_enemy_hp_set(int idx, float hp);
float asb_enemy_hp_max(int idx);
void  asb_enemy_post(int idx, uint32_t bits);
int   asb_enemy_object_handle(int idx);
void  asb_dispatch_all(uint32_t ev, uint32_t a0, uint32_t a1);
void  asb_trigger_activate(int id);
int   asb_enemy_play_clip_like(int idx, const char *like);
int  asb_enemy_tick_this_frame(void);   /* (1554) object tick (30/s) in this frame */
int  asb_enemy_alert_category(int idx);     /* (906) enemy+0x4c8c, 0..3 */
void asb_enemy_hero_roll_forward(void);     /* (1399) FUN_8c05dd5c */
int  asb_enemy_is_dead(int idx);
void asb_enemy_blink_done(int obj_slot);   /* (2012) */
/* (789) API[330]'s registry, read side (hero_target.c).  Any out pointer
 * may be NULL; returns 0 for an index out of range. */
int  asb_target_record_count(void);
int  asb_enemy_on_ground(int idx);   /* (1353) FUN_8c05d57c: falling, lying or dead */
void asb_enemy_place(int obj_slot, const float pos[3]);   /* (1721) FUN_8c058cfc */
void asb_enemy_bodies_hold(int on);     /* (1928) around objman_update_all(): their clips stand without mode bit 0x20 */
int  asb_enemy_out_of_level(int idx);   /* (1719) record +0 == 0: held out by the room system */
int  asb_target_record_info(int i, int *owner, int *cls, int *enabled,
                            int *audience, float *range, float *weight);
/* (789) FUN_8c0e6084's create, for engine-side registrations */
int  asb_target_record_add(int owner, int cls, int enabled, int audience,
                           float range, float weight);
int  asb_enemy_spawn_count(void);
struct GameObject *asb_enemy_spawn_object(int idx);
int  asb_enemy_kill_count(void);
void asb_enemy_hit_selftest(void);      /* HH_ENEMY_HIT_TEST=N */

/* Where an alerted enemy was told to look, if it was alerted at all.
 * The DC keeps this on the enemy record (+0x4bb4); this port keeps a
 * side table, since GameObject has no such field. */
int  asb_enemy_alert_pos(int handle, float out[3]);
void asb_enemy_alerts_reset(void);

/* API[24]/bind_object_to_named_light -- resolves `name` against the
 * level's LGTS lights and, on a match, gives the object its own SUN
 * intensity (see lighting.h).  Case-insensitive, as the DC's own
 * comparison is: the corpus spells it both "Sunlight" and "SunLight". */
void asb_bind_object_to_named_light(int handle, const char *name, float value);
void asb_bind_object_ptr_to_named_light(struct GameObject *obj, const char *name, float value);
void asb_default_light_set(const char *name, float value);

/* API[231] -- the level's shared item-interaction script.  The DC stores
 * the registering script's own context in DAT_8c151dec; every placed item
 * in the level shares it.  Registration is implemented; the touch trigger
 * that would dispatch to it has never been located, so nothing calls the
 * getter yet.  See src/asb_api.c. */
struct asb_script;
void               asb_set_item_interaction_script(struct asb_script *sc);
struct asb_script *asb_item_interaction_script(void);
/* (689) DAT_8c151dec for the cue track: API[163]'s script, else [231]'s. */
struct asb_script *asb_cue_target_script(void);
void               asb_item_interaction_reset(void);

/* Fire an ASB event at every script linked to an object -- the loop
 * API[44] is built from, shared with the mine pool and anything else
 * that reaches an object's own scripts (the DC's obj+0x18c). */
void asb_broadcast_event_to_object(int handle, uint32_t event,
                                   uint32_t arg0, uint32_t arg1);

/* Fire an event at every script the current level manager holds. The DC
 * dispatches to DAT_8c151de8, the ONE current script; this port has no such
 * "current script" notion outside the VM's own execution, so the level-wide
 * form is the closest reachable equivalent -- noted because it is a real
 * difference, not a translation. */
void asb_dispatch_level_event(uint32_t event, uint32_t arg0, uint32_t arg1);

/* (827) how many 30-Hz logic ticks this rendered frame is worth (0..4) --
 * every counter in DC frames counts down by this, not by 1 per frame */
int  asb_logic_steps(void);

/* (853) API[426]: Modus 0x11 fuer die Dauer der Wartezeit (asb_api.c).
 * enter aus dem API-Rumpf, tick einmal je Bild nach dem Executor, reset beim
 * Abraeumen der Skripte. */
struct asb_script;
void asb_sleep_mode_enter(struct asb_script *s);
void asb_sleep_mode_tick(void);
void asb_sleep_mode_reset(void);

/* (859) API[429]: der Platzhaltertext -- der Name, wenn die Wartezeit laeuft
 * UND ihr viertes Argument 0 war (FUN_8c073bf6 zeichnet), sonst NULL. */
const char *asb_placeholder_caption(void);

/* (670) FUN_8c0dc7e4(-2, ...): the event goes to the level's own script
 * (DAT_8c151de8) alone -- the title screen's event 8 to MAINMENU.ASB. */
void asb_event_to_level_script(uint32_t event, uint32_t arg0, uint32_t arg1);
struct GameObject;
void asb_world_sensors_tick(struct GameObject *hero);   /* (1739) */

/* (670) FUN_8c095444(name): stage a level change by name, as API[229]
 * does; "MainMenu" resolves to MAINMENU.AHF.  Applied by the scene code
 * through asb_take_pending_level(). */
void asb_request_level_change(const char *name);

/* (670) FUN_8c0e3d6c + FUN_8c0e3dc8: load the scene subtitle track `name`
 * (without the "Scene" prefix) and make it the active one.  1 on success. */
int  asb_subtitle_track_play(const char *name);

/* obj+3, the visibility byte API[21]/[22] write, on the player object. */
void asb_set_player_visible(int visible);

/* Condition-flag banks, as used by API[322]/[323]/[340]..[343].  Storage is
 * g_asb_cond_flags in asb_api.c; these two are the only way out of that file.
 * `bank` is the DC's raw bank selector (0, 0x10, 0x20, 0x50, ...), `bit` the
 * already-resolved bit index (FUN_8c094d98/FUN_8c094db6 are the identity on
 * this port -- see asb_level_flag_bit()).  Added for the AGD door/item spawn
 * pass, which reads bank 0x50 and writes banks 0/0x10/0x20. */
/* Named-trigger enable array -- API[423]/[424]/[425].  100 numbered slots plus
 * the frame each was last activated on.  Distinct from API[480]'s labelled
 * AABB zones in asb_vm.h; see the block comment in asb_api.c. */
int      asb_trigger_is_active(int id);
void     asb_trigger_enable(int id, int on);   /* (1357) */
uint32_t asb_trigger_activated_frame(int id);
void     asb_triggers_reset(void);

/* FUN_8c090010 -- hand the level's own script to every placed item, which is
 * how an item becomes reachable by script events. Idempotent; call per frame. */
void asb_items_link_level_script(void);

/* Numbered flags (FUN_8c07107e/FUN_8c071094). Flag 12 is the progression
 * tier; see asb_api.c's list of which ids are live. */
int  asb_numbered_flag_query(int id);
void asb_numbered_flag_write(int id, int value);

/* Die Vorgabe-Eintrittsposition aus der Szenenregistratur des Motors
 * anwenden, wenn kein Skript eine gestellt hat (todo.md 494).
 *
 * `asb_apply_level_spawn()` haengt an `API[226]`/`load_collision_resource`
 * und laeuft daher nur in Levels, deren Skript eine `.ACT` laedt. Die
 * sechzehn LICENCE_*-Rennen haben ihre Kollision aus der `.ASW` und rufen
 * das nie -- und ausgerechnet sie haben ueberhaupt nur in der Registratur
 * eine Eintrittsposition (siehe scene_registry.h). Diese Funktion ist der
 * zweite Aufrufort dafuer; sie tut nichts, wenn schon ein Anker steht.
 *
 * `archive_name` ist der Name des offenen Archivs (mit oder ohne
 * `AHFDATA_`-Praefix und `.AHF`-Endung) -- in diesen Levels gibt es kein
 * Skript, aus dem sich der Levelname ableiten liesse. */
void asb_apply_registry_spawn(const char *archive_name);

/* API[96]/[97] -- der Ressourcen-Geltungsbereich (todo.md 492).
 * `push` merkt sich den Stand der Registraturen, `pop` setzt sie darauf
 * zurueck. Der DC verschachtelt sie ueber eine verkettete Liste; hier
 * reicht ein kleiner Stapel, weil kein Skript im Korpus tiefer als eins
 * geht. */
void asb_res_scope_push(void);
void asb_res_scope_pop(void);

/* Die Bodenhoehe unter (x, z), aus der geladenen `.ACT`-Kollision -- das
 * Portgegenstueck zu `FUN_8c078758`, der Bodenabfrage der Engine (acht
 * Aufrufer quer durch Kamera, Gegner und Rennen). Rueckgabe 0, wenn kein
 * begehbares Polygon geladen ist; `*out_y` bleibt dann unberuehrt.
 * todo.md (505). */
int  asb_ground_height(float x, float z, float *out_y);
int  asb_ground_height_dc(float x, float y, float z, float *out_y);
int  asb_spider_ground_old(float x, float y, float z, float *out_y);   /* (1783) the highest floor */

int  asb_cond_flag_query(int bank, int bit);
void asb_cond_flag_write(int bank, int bit, int value);

/* A script can be suspended by something outside the VM.  `FUN_8c0a8600`
 * (API[351]/[352], the modal message box) is the ground truth: it switches the
 * global game mode to 10 and spins a full blocking frame loop until the box is
 * dismissed, so the calling script does not advance a single instruction while
 * the text is up.
 *
 * This port cannot reproduce that literally -- it has no mode-10 loop, and
 * running one from inside an API handler would re-enter the frame from the
 * middle of a script.  Instead the VM asks this predicate once per script per
 * frame and skips execution while it answers non-zero, which suspends the
 * CALLING SCRIPT only.  The rest of the game keeps running, which the DC's
 * version does not; that difference is deliberate and documented in
 * `src/asb_api.c` at api_351.
 *
 * Declared here rather than in `asb_vm.h` for the same reason as everything
 * else in this header -- see the note at the top. */
struct asb_script;
void asb_set_script_block_fn(int (*fn)(struct asb_script *));

/* How many script slices the predicate has swallowed since start -- the only
 * direct measure of the suspension. See asb_vm.c. */
unsigned long asb_block_skip_count(void);

/* One frame of API[259]'s focus-sequence teardown: when the focused element's
 * prompt is gone, put the camera slot and the player's control back. Runs
 * unconditionally, NOT from inside the block predicate -- see the note at
 * asb_focus_tick() in asb_api.c for the bug that taught that. */
void asb_focus_tick(void);

/* API[351]/[352]'s whole behaviour in one call: show the localized modal box
 * with `font`, and suspend `s` until it is dismissed.  Exported so the VM's
 * own measurement can drive the same path the scripts do, rather than a
 * parallel one that could agree with nothing. */
/* (1913) hang the 2D layers in and load the level's text tables, before the
 * level's first event -- see asb_api.c. */
void asb_ui_level_begin(void);

void asb_show_message_box_blocking(struct asb_script *s,
                                   const char *font, const char *body_key);

/* Was `API[542]` bei einem Toetungsbefehl aus dem Skript tut, aber
 * ausgeloest vom Zustandsblock 5 der Spinne selbst (todo.md 509): das
 * erste verlinkte Skript ueber Ereignis 0x1e unterrichten, und wenn es der
 * verfolgte Platz war, zusaetzlich Spielmodus 5 und Wert 10. Steht hier
 * statt in `spider_pool.c`, weil beides nicht zum Vorrat gehoert --
 * derselbe Schnitt wie bei Boden, Sichtlinie und Archivzugriff.
 * `game_main.c` haengt es per `spider_pool_set_killed_fn()` ein. */
void asb_spider_killed(int slot, int was_tracked, int reason);
void asb_spider_event(int slot, int what, int on);          /* (1783) */
void asb_spider_ride_test(int frame, const float hero[3]);
int  asb_spider_hit(const float from[3], const float to[3]);

#endif /* HH_ASB_LEVEL_H */
