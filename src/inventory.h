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
const InvSlot *inventory_slot(int i);

/* Print every non-empty holding, values not verdicts. */
void inventory_dump(const char *why);

#endif
