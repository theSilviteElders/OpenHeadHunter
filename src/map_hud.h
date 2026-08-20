/* map_hud.h -- the in-game radar/map instance pool.
 *
 * Ground truth: FUN_8c08c52c (API[292], create), FUN_8c08cb60 (API[293], icon
 * state) and FUN_8c08cd08 (API[297], place a labelled region). The DC keeps
 * three parallel arrays plus a count:
 *
 *   0x8C245F74  map object per instance   (DAT_8c14d78c counts them)
 *   0x8C245038  the condition-flag bank driving that instance's reveal
 *   0x8C245718  the type/colour tag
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

/* The DC's pool has no compile-time bound; it grows DAT_8c14d78c without a
 * check and only FUN_8c08cd08 range-checks, with the assertion string
 * "Map is out of range, cannot place ...". 185 corpus call sites across 66
 * scripts, and the busiest level registers well under a dozen. */
#define MAP_HUD_MAX 32

/* API[292] -- find-or-create the instance for `name` (a map ASSET name such as
 * FACTORYAREA_MAP / F1_MAP), revealing surface `i` when condition-flag
 * (`bank`, i) is set. `tag` is the DC's stored type/colour tag, kept because
 * the DC keeps it, not because its meaning is known. Returns the pool index,
 * or -1 if the pool is full. A name shorter than 4 characters registers an
 * empty slot, which is what the DC does too. */
int  map_hud_create(const char *name, int bank, int tag);

/* API[297] -- attach a human-readable region label plus the five placement
 * floats to one instance, or to every instance when `index` is -1. */
void map_hud_place_region(int index, const char *label, const float v[5]);

/* API[293] -- mark one icon of one instance active. */
void map_hud_set_icon_state(int index, int icon);

/* Re-evaluate every instance's per-surface reveal against its flag bank.
 * The DC does this at creation and whenever an icon flag is written; here it
 * runs from the per-frame script pass so a flag set by any route lands. */
void map_hud_refresh(void);

void map_hud_reset(void);
int  map_hud_count(void);
int  map_hud_object(int index);            /* objman slot, or -1 */
const char *map_hud_name(int index);
const char *map_hud_label(int index);
int  map_hud_revealed_surfaces(int index); /* for the self-test */

/* HH_MAP_TEST=1 -- report what got loaded and how much of it is revealed. */
void map_hud_selftest(void);

#endif /* HH_MAP_HUD_H */
