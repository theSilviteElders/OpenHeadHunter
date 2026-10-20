#ifndef HH_MINE_POOL_H
#define HH_MINE_POOL_H

/* The five-slot laid-mine pool -- what API[531] actually operates on.
 *
 * HOW THIS WAS FOUND
 * ------------------
 * API[531] was the only entry in asb_api.c's 619 with NO comment at all:
 * `{ asb_pop_int(s); }` and the bare label "flag_set", which came from
 * the table position and nothing else.  It is not a flag setter.
 *
 * FUN_8c0298d8 forwards the popped handle to FUN_8c09d640, which scans a
 * five-entry table (stride 0x18, base 0x8c24d47c) for the slot whose
 * +0x10 object equals it.  The initialiser names the whole subsystem --
 * FUN_8c09ce9e resolves two resources in the category "WeaponFX\":
 *
 *     FUN_8c0a1914("WeaponFX\", "Mine")
 *     FUN_8c0a1914("WeaponFX\", "Grenade_Explosion")
 *
 * (the first argument reads as DAT_8c13c348 in the decompile; the rodata
 * at that address is the string "Mine") and spawns one of each per slot
 * via FUN_8c0992fc, the confirmed lightweight spawn, hiding both.  It
 * also binds every mine to the named light "Sunlight" through
 * FUN_8c0c69dc -- the exact function API[24] calls, which is how the
 * per-object SUN intensity and this pool turn out to be neighbours.
 *
 * Record, stride 0x18 at 0x8c24d47c:
 *   +0x00  int  slot in use
 *   +0x04  int  state; set to 3 on detonation
 *   +0x08  int  counter, incremented once per detonation call
 *   +0x0c  int  the slot's own index
 *   +0x10  ptr  the MINE object      (what API[531] matches on)
 *   +0x14  ptr  the EXPLOSION object (WeaponFX\Grenade_Explosion)
 *
 * The rest of the cluster, for whoever picks this up next:
 *   FUN_8c09ce9e  init, from FUN_8c095274 (API[230]'s level setup)
 *   FUN_8c09d238  lay a mine: first free slot, move the mine object to
 *                 the given position, mark in use, fire ASB event 0x1e
 *                 (args 0x19, 0) at the mine's own linked script
 *   FUN_8c09d640  API[531]: detonate the slot holding this handle
 *   FUN_8c09d6b0  the detonation itself -- ASB event 0x1f at the mine's
 *                 linked script, state 3, hide the mine, show the
 *                 explosion, move it onto the mine's transform
 *   FUN_8c09d1ea  is any slot free
 *   FUN_8c09cfe8  deactivate all (level reset)
 *   FUN_8c09d2e8  the per-frame update, 284 lines, called from
 *                 FUN_8c04d830 -- NOT transcribed here; the proximity
 *                 trigger that decides when a laid mine goes off lives
 *                 in it, and this port does not have that half.
 *
 * WHAT THIS PORT DOES
 * -------------------
 * Faithful: the five slots, the record's fields, the match-by-handle,
 * the detonation's hide/show/move and its event 0x1f, and the two real
 * assets (HEADHUNTER\OBJECT\WEAPONFX\MINE.AOB and
 * ...\GRENADE_EXPLOSION.AOB, both present in every level archive that
 * has mines).  The DC pre-spawns the props during level setup; this port
 * spawns them lazily on first use instead, because that setup path is
 * API[230], which stays unimplemented (it needs the menu framework).
 *
 * Not ported: FUN_8c09d2e8's proximity trigger.  A laid mine therefore
 * detonates when a script tells it to, never on its own.
 */

#define MINE_POOL_SLOTS 5   /* the DC's own bound, in all six functions */

/* Spawn the pool's ten objects if they are not up yet.  Returns the
 * number of usable slots, or 0 when the assets are not in the mounted
 * archive (a level with no mines -- not an error). */
int  mine_pool_init(void);

/* FUN_8c09d238.  Returns the slot, or -1 when all five are in use. */
int  mine_pool_lay(const float pos[3]);

/* FUN_8c09d640 + FUN_8c09d6b0.  Returns the slot detonated, or -1. */
int  mine_pool_detonate_by_handle(int object_handle);

/* (951) a slot's state 0..3 and the mine's position; -1 = not in use. */
int  mine_pool_slot_state(int slot, float pos[3]);

/* FUN_8c09d1ea. */
int  mine_pool_has_free_slot(void);

/* FUN_8c09cfe8 -- mark every slot unused and hide its mine. */
void mine_pool_deactivate_all(void);

/* Full teardown; the objects belong to the object manager, which clears
 * them with the level. */
void mine_pool_reset(void);

/* The object handle of a slot's mine, or -1 -- what a caller passes back
 * to mine_pool_detonate_by_handle(). */
int  mine_pool_mine_handle(int slot);

/* The per-frame hook (the DC's FUN_8c09d2e8 runs here).  Carries only
 * the HH_MINE_TEST self-test for now -- the proximity trigger is the
 * part not ported. */
void mine_pool_tick(float dt);

#endif /* HH_MINE_POOL_H */
