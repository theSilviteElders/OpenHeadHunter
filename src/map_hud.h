/* map_hud.h -- the in-game radar/map instance pool.
 *
 * Ground truth: FUN_8c08c52c (API[292], create), FUN_8c08cb60 (API[293], icon
 * state) and FUN_8c08cd08 (API[297], place a labelled region). The DC keeps
 * three parallel arrays plus a count:
 *
 *   0x8C245F74  map object per instance   (DAT_8c14d78c counts them)
 *   0x8C245038  the condition-flag bank driving that instance's reveal
 *   0x8C245718  the floor height (1332: FUN_8c08d180 compares it with the
 *               player's y -- not a type/colour tag)
 *
 * and five singleton marker objects it creates once, on first use:
 *
 *   _DAT_8c245fd0  IngameMenu\MapTargetTriggerDevice
 *   _DAT_8c245fd4  IngameMenu\MapTargetPrimary
 *   _DAT_8c245fd8  IngameMenu\MapTargetReference
 *   _DAT_8c245fc8  IngameMenu\MapTargetJack
 *   _DAT_8c245fcc  IngameMenu\MapOriginJack
 *
 * Every one of those is a real .AOB spawned through the same generic spawner
 * (FUN_8c09934a) that places world props -- the map is a mesh, not a sprite
 * atlas, and the reveal is per-surface. That is what makes this portable at
 * all: this port already loads .AOBs and already has per-surface visibility
 * (AOBModel::surf_visible).
 *
 * WHAT THIS MODULE DOES AND DOES NOT DO. It builds the pool, loads the
 * meshes, and drives the per-surface reveal from the condition-flag bank --
 * the whole data layer, verifiable without a screen. It does NOT draw
 * anything: the DC renders these through its menu/HUD pass, which this port
 * has no equivalent of. Map objects are therefore spawned with
 * OBJ_FLAG_VISIBLE cleared, so they exist and can be inspected without
 * appearing as loose geometry in the middle of the level.
 */
#ifndef HH_MAP_HUD_H
#define HH_MAP_HUD_H
#include "aob_loader.h"   /* (1159) AOBModel */

/* The DC's pool has no compile-time bound; it grows DAT_8c14d78c without a
 * check and only FUN_8c08cd08 range-checks, with the assertion string
 * "Map is out of range, cannot place ...". 185 corpus call sites across 66
 * scripts, and the busiest level registers well under a dozen. */
#define MAP_HUD_MAX 32

/* API[292] -- find-or-create the instance for `name` (a map ASSET name such as
 * FACTORYAREA_MAP / F1_MAP), revealing surface `i` when condition-flag
 * (`bank`, i) is set. `tag` is the floor height map_hud_floor_tick() compares (1332); formerly
 * misread as a type/colour tag. Returns the pool index,
 * or -1 if the pool is full. A name shorter than 4 characters registers an
 * empty slot, which is what the DC does too. */
int  map_hud_create(const char *name, int bank, int tag);
/* (1450) the map mode 0x8c244410 from API[289]; != 0 reveals sub-object 0 at creation */
void map_hud_set_mode(int mode);

/* API[297] -- attach a human-readable region label plus the five placement
 * floats to one instance, or to every instance when `index` is -1. */
void map_hud_place_region(int index, const char *label, const float v[5]);

/* API[293] -- mark one icon of one instance active. */
void map_hud_set_icon_state(int index, int icon);

/* API[294] -- the exact mirror: clear that icon's flag again. */
void map_hud_clear_icon_state(int index, int icon);

/* API[298] -- set the whole-map bit (flag index == surface_count), which the
 * DC's draw-time alpha writer FUN_8c08ca08 treats as "every surface visible".
 * Neither this nor API[294] has a call site in the shipped corpus; both are
 * here because they cost one line each once the pool exists (todo.md 622). */
void map_hud_reveal_all(int index);

/* Re-evaluate every instance's per-surface reveal against its flag bank.
 * The DC does this at creation and whenever an icon flag is written; here it
 * runs from the per-frame script pass so a flag set by any route lands. */
void map_hud_refresh(void);

/* ------------------------------------------------------------------ */
/* Map target icons -- API[305]                                         */
/*                                                                      */
/* FUN_8c08d020 keeps a SECOND, fixed table next to the instance pool:  */
/* 16 slots of 0x20 bytes at 0x8C245C68, the exact buffer FUN_8c08c52c  */
/* memsets to 0 (0x200 == 16 * 0x20) every time a map is created.       */
/*                                                                      */
/*   +0x00 i32  occupied                                                */
/*   +0x04 i32  arg3                                                    */
/*   +0x08 f32  map-space X                                             */
/*   +0x10 f32  map-space Y                                             */
/*   +0x14 ptr  the marker object this icon draws with                  */
/*   +0x18 i32  kind (which marker)                                     */
/*   +0x1c i32  arg5                                                    */
/*                                                                      */
/* Two details transcribed rather than tidied: the search starts at slot */
/* 3, and `kind == 2` deliberately selects marker 1 (Primary) instead of */
/* marker 2 (Reference), which looks like an original bug but is what    */
/* the ROM does.                                                         */
/*                                                                       */
/* ANSWERED (todo.md 487) -- what the reserved low slots are for. The    */
/* claim routine is FUN_8c08d114 (`slot_base[0] = 1`, i.e. mark it       */
/* occupied), and its callers settle it: FUN_8c08ad90 claims slot 0 with */
/* marker `_DAT_8c245fc8` = `IngameMenu\MapTargetJack` at the player's   */
/* own position, and slot 1 with `_DAT_8c245fd4` =                       */
/* `IngameMenu\MapTargetPrimary` at the position FUN_8c030af6(0)        */
/* returns. FUN_8c08ad90 runs from FUN_8c08a434, the pause-menu OPEN     */
/* path -- so slots 0 and 1 are the two icons the MENU places by itself, */
/* which is exactly why API[305]'s script-facing search skips them.      */
/* API[300] is the matching teardown: it frees precisely those two.      */
/* Slot 2 has no writer anywhere in the ROM.                             */
/*                                                                       */
/* This port claims NEITHER slot: it draws the player's mark straight    */
/* from his world coordinates in the overlay below, rather than through  */
/* the icon pool, and it has no pause menu to run the open path from. So */
/* the pool here only ever holds API[305]'s script-placed icons, and     */
/* API[300]'s release of slots 0 and 1 has nothing to release -- which   */
/* is why that handler stays inert instead of gaining two no-op calls.   */
/* ------------------------------------------------------------------ */
#define MAP_ICON_MAX 16
#define MAP_ICON_FIRST 3

/* API[305] -- place (or move) a target icon at map-space (x, y). `kind`
 * selects the marker mesh; a slot already holding this exact (x, y) is
 * reused, otherwise the first free slot from MAP_ICON_FIRST up is taken. */
void map_hud_place_icon(float x, float y, int kind, int arg3, int arg5);

int  map_hud_icon_count(void);   /* occupied slots, for the self-test */

/* Register the overlay hook. Call once, after the renderer is up.
 * HH_MAP_SHOW=1 also turns the map on immediately, which is how it is
 * inspected headless -- there is no key for it, because the place it belongs
 * is the pause menu's MAP tab and that has no hook to hang off yet. */
void map_hud_init(void);
void map_hud_set_visible(int on);
int  map_hud_visible(void);
void map_hud_set_active(int index);
int  map_hud_active(void);   /* -1 = keiner; siehe map_hud_reset (559) */
/* (1159) the active map's model (world-space floor plan), for the radar */
const AOBModel *map_hud_active_model(void);
/* (1162) 2 revealed, 1 known through the whole-plan bit, 0 hidden */
int map_hud_active_region_state(int si);

void map_hud_reset(void);
int  map_hud_count(void);
int  map_hud_object(int index);            /* objman slot, or -1 */
const char *map_hud_name(int index);
const char *map_hud_label(int index);
int  map_hud_revealed_surfaces(int index); /* for the self-test */

/* (638) FUN_8c04ec14's third block, once per frame with the player's
 * position: classify it against the ACTIVE map's own trigger grid
 * (`(&DAT_8c148cc0)[DAT_8c14d790]` -- API[295]'s grid index IS the map
 * index), broadcast event 0x23 with the cell when it changes, and reveal
 * the map surface named "Map%02d"/"Map%d" for that cell (FUN_8c08cc18 +
 * FUN_8c08cb60).  That is the radar map's fog of war: GASSTATION_MAP.AOB
 * carries surfaces map01..map06 and nothing but this ever reveals them
 * on the DC.  Returns the current cell, 0 = none. */
int  map_hud_region_tick(const float pos[3]);
/* (1332) FUN_8c08d180: choose the active map by the player height against
 * each map's API[292] floor height; sets the radar floor label. */
void map_hud_floor_tick(const float pos[3]);
/* (1334) MAP tab: draw map `index`'s revealed plan, Jack (jx, jz) at the
 * screen point (ox, oy), k screen units per world unit, y down. */
void  map_hud_draw_plan(int index, float ox, float oy, float k, float jx, float jz);
float map_hud_scale(int index);
/* (1336) FUN_8c08b014: the script icons (API[305]) of map `index`. */
int   map_hud_draw_jack(int index, float px, float py, float zoom, float sc, float yaw);   /* (1336) slot 0 */
void  map_hud_set_primary(int map, const float pos[3]);   /* (1337) FUN_8c08ad90 slot 1, sticky */
void  map_hud_release_icon(int slot);   /* (1356) FUN_8c08d164 */
int   map_hud_draw_primary(int index, float ox, float oy, float k, float zoom, float sc, float jx, float jz);
void  map_hud_draw_icons(int index, float ox, float oy, float k, float zoom, float sc, float jx, float jz);   /* 0x8c245678[index], 0 when unplaced */
/* FUN_8c08cc18 + FUN_8c08cb60 without the classification: reveal the
 * surface for `cell` on map `index`.  -1 when the map has no such surface. */
int  map_hud_visit_region(int index, int cell);

/* HH_MAP_TEST=1 -- report what got loaded and how much of it is revealed. */
void map_hud_selftest(void);
/* HH_MAPRESET_TEST=1 -- eigenstaendig, braucht kein laufendes Skript */
void map_hud_reset_selftest(void);

#endif /* HH_MAP_HUD_H */
