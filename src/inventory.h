/* inventory.h -- the DC's item/ammo bookkeeping, ported from the ROM.
 *
 * Ground truth, all hand-decoded from 1ST_READ.BIN this pass:
 *
 *   FUN_8c08f2dc(id, qty)   add_item      -> inventory_add()
 *   FUN_8c08f460(id, qty)   remove_item   -> inventory_remove()
 *   FUN_8c08f886(id)        headroom      -> inventory_headroom()
 *   FUN_8c08f758(id)        capacity      -> inventory_capacity()
 *   FUN_8c08fbe6(id)        is-ammo-cat   -> inventory_is_ammo_category()
 *
 * Two storage shapes, and the id decides which one applies:
 *
 *   - Five POOLED ammo categories, ids 0x4f/0x50/0x52/0x51/0x53 in that
 *     order, named by a 5 x 72-byte ROM table at 0x8c15229c and counted in a
 *     5 x int RAM array at 0x8c247344. Pooled means shared between every
 *     weapon feeding on that category.
 *   - Everything else: a 256-slot {id, count} bank behind the pointer at
 *     0x8c246340, in pickup order, compacted when a slot empties.
 *
 * The per-item CAPACITY comes from a 128-byte-stride ROM table at 0x8c14daf4
 * (`+0x00` id, `+0x04` name pointer, `+0x08` category, `+0x0c` capacity).
 * That is the SAME table `Locale\Inventory.csv` is parsed into -- the CSV
 * fills `+0x20`, which is the 0x8c14db14 src/locale.c already knows. So the
 * item id, the CSV row, the INDICATORITEM.AOB frame and the capacity entry
 * are one index, now confirmed on a fourth asset.
 *
 * FUN_8c08f758 overrides that static capacity for 8 ids on the two lower
 * progression tiers -- see inv_capacity_override() in inventory.c. */
#include <stdio.h>
#ifndef HH_INVENTORY_H
#define HH_INVENTORY_H

#define INV_ITEM_COUNT      101   /* ids 0..100; id 101 is already other data */
#define INV_AMMO_CATEGORIES 5
#define INV_MAX_SLOTS       256

typedef struct { int id; int count; } InvSlot;

void inventory_reset(void);

/* FUN_8c08fbe6 -- is this id one of the five pooled ammo categories? */
int  inventory_is_ammo_category(int id);

/* FUN_8c08f758 -- how many of `id` may be carried at the current tier. */
int  inventory_capacity(int id);

/* FUN_8c08f886 -- capacity minus what is held, clamped at 0. */
int  inventory_headroom(int id);

/* FUN_8c08f2dc -- add, clamped to the headroom. Returns 1 when anything was
 * added, 0 when the id is unknown/full or `qty` was 0. */
int  inventory_add(int id, int qty);

/* FUN_8c08f460 -- remove `qty`, or everything when `qty` is -1. */
int  inventory_remove(int id, int qty);

/* How many of `id` are held right now. */
int  inventory_count(int id);

/* The ROM's own internal name for an item id ("h_grenade", "Health", ...),
 * or "Not_Defined". Never NULL. Distinct from the localized display name,
 * which comes from locale_inventory_row(). */
const char *inventory_item_name(int id);

/* +0x08: 1 = weapon/gadget, 0 = key item, -1 = not a real item. */
int  inventory_item_category(int id);

/* API[615] -- re-clamp every holding against its current capacity.
 * Returns how many were actually pulled down. */
int  inventory_reclamp_all(void);

/* Walk the live slot bank in pickup order. */
int  inventory_slot_count(void);

/* The pooled ammunition category id at pool slot `i` (0..4). The ROM's own
 * order 0x4f,0x50,0x52,0x51,0x53 IS the slot index -- not the numeric one. */
int  inventory_ammo_id(int i);

/* ---- the two selection rings (FUN_8c083850) ----------------------------
 *
 * The item record's `+0x08` category field, which (307) left undeciphered,
 * is what splits the inventory into the game's two selection wheels. Its
 * values in the ROM table are exactly three:
 *
 *   cat 1  weapons        10 entries, all named (h_decoy .. h_gun_silencer)
 *   cat 0  items/keys     74 entries, 43 named (Health, keycards, tools)
 *   cat -1 not an entry   17 entries, none named -- never shown in a ring
 *
 * FUN_8c083850 rebuilds, for each of the two rings, a cursor into the
 * 256-slot bank plus a FOUR-entry window: [0] the previous matching slot,
 * [1] the current one, [2] and [3] the next two. That window is what the
 * wheel renders. `FUN_8c08fb5a(id)` is the ROM's own `category == 1` test.
 */
#define INV_RINGS        2
#define INV_RING_WINDOW  4

int  inventory_item_is_weapon(int id);      /* FUN_8c08fb5a */

/* FUN_8c083850. Call after any add/remove; cheap and idempotent. */
/* item_record + 0x10 -- the DC's per-item "usable" flag, ground-truthed in
 * todo.md (474). Its ROM defaults are 1 for every id except 5, 8 and 9
 * (h_missile_launcher, h_spas, h_mp5 -- the three weapons that start
 * locked). `API[325]` clears it per id, `API[326]` sets all 101 back to 1,
 * and both are per level: 7 cd1 scripts switch off ids 1..13 and 56, i.e.
 * every weapon and gadget plus Health, in the levels where Jack has no
 * weapons (ANGELA_F1, LEILA_OFFICE, the four S48_HQ_* and MALL_SHOP).
 *
 * Two ROM consumers, and they differ: FUN_8c0ae260 leaves a cleared id out
 * of the id list it builds from the bank, while FUN_8c0854c0 draws it with
 * an alternate texture instead of hiding it. (1639) Both are modelled now:
 * quick_select.c filters like FUN_8c0ae260, the rings (FUN_8c083850) keep
 * locked entries and the pause menu draws the Cross over them. */
void inventory_set_available(int id, int on);
int  inventory_is_available(int id);
void inventory_set_all_available(void);        /* FUN_8c08fa9c */

/* VRMenu pages 3 and 4 (API[529], FUN_8c118d54 -> FUN_8c118f62 /
 * FUN_8c119020): stash every item count (0x8c30f3d4[101]) and empty the
 * inventory; later empty it again and put the stashed counts back. The
 * DC also stashes the 11 weapon records (0x48-byte stride at 0x8c2e1e3c)
 * and the current weapon (_DAT_8c2e1bc0) and re-equips it on restore --
 * this port has neither table, so only the counts travel. (627) */
void inventory_snapshot_save(void);
void inventory_snapshot_restore(void);
int  inventory_snapshot_valid(void);

/* (668) The CHECKPOINT copy -- FUN_8c0dc9a8 memcpy()s the ammo pool
 * (0x8c247344, 0x14) and both 0x800-byte item halves (0x8c246344 /
 * 0x8c246b44) into the save block, FUN_8c0dcb04/FUN_8c0dcc50 copy them
 * back.  Distinct from the VRMenu stash above, which empties the inventory. */
/* (678) the ammo pool, the slots and the availability bytes to/from a save
 * file, length-prefixed; 1 on success. */
int  inventory_serialize(FILE *f, int from_checkpoint);   /* (1793) */
int  inventory_serialize_second(FILE *f, int from_checkpoint);   /* (1795) Angela's bank */
void inventory_deserialize_second(FILE *f);
void inventory_set_character(int angela);                /* FUN_8c111f5e: whose bank is in use */
int  inventory_deserialize(FILE *f);

void inventory_checkpoint_save(void);
int  inventory_checkpoint_restore(void);   /* 0 = nothing saved */

void inventory_rings_rebuild(void);

int  inventory_ring_cursor(int ring);       /* slot index, or -1 when empty */
void inventory_ring_set_cursor(int ring, int slot);

/* Window entry `k` (0..3) as a SLOT index, or -1 if that position is empty. */
int  inventory_ring_window(int ring, int k);

/* The item id the ring currently points at, or 0 when the ring is empty. */
int  inventory_ring_current_id(int ring);

/* Move the cursor to the next / previous entry of the same category, using
 * the window the rebuild produced. Returns the new cursor. */
int  inventory_ring_step(int ring, int dir);
const InvSlot *inventory_slot(int i);

/* Print every non-empty holding, values not verdicts. */
void inventory_dump(const char *why);

#endif
