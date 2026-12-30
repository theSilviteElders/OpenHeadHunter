/* hero_weapon.h -- (795) which weapon Jack carries, and which of his
 * weapon surfaces show.
 *
 * Ground truth, read off the raw disassembly:
 *
 * THE SURFACE TABLE, 11 records of 0x48 bytes at 0x8c2e1e3c (ctx+0x428),
 * indexed by the weapon ctx+0x1ac, filled once by FUN_8c100c7e through
 * FUN_8c0ca38c(model, name) (a SURFACE index, -1 if absent) and
 * FUN_8c0ca314 (a POINT, the `_P` emitters):
 *     +0x04 the weapon    +0x18 its muzzle flame    +0x1c/+0x20/+0x24 extras
 *     +0x0c/+0x10 a second part (only Wp_Spas_Second)
 *     +0x28/+0x2c the muzzle / shell points
 * Names, per weapon: 1 Wp_BlackGuardian (Jack's pistol), 2 the same +
 * Wp_BlackGuardian_Upgrade, 3 Wp_NeuroStunner + WP_NeuroCharge_01..03,
 * 4 Wp_Mp5, 5 Wp_Spas + Wp_Spas_Second, 6 Wp_MissileLauncher,
 * 7 Wp_Grenade, 9 Wp_Mine, 10 Wp_Gun; 0 and 8 carry nothing.
 *
 * FUN_8c101f9c hides all seven surface fields of all 11 records (obj+0x1a4
 * byte = 0, FUN_8c0ffe74).  FUN_8c1022c8, once a frame, sees ctx+0x1b0
 * (set by FUN_8c1020b4 = "select weapon w") and re-equips: hide all, then
 * weapons 1..5 and 10 show +0x04 and +0x1c at 0xff, 6..9 only +0x04.
 * The flame: the fire executor FUN_8c1000c8 sets ctx+0x140 = ctx+0x144 =
 * 2 frames for the pistols (0x8c10089a) and the flame byte to 0xff; the
 * hero tick (0x8c10aa9e) writes 255 * ctx+0x140 / ctx+0x144 into it.
 * `Action_Holster` is named nowhere in the ROM: always on.
 *
 * THE SELECTION, API[319] = FUN_8c026cf4 -> FUN_8c08feb4(item id): -1 ->
 * weapon 0 (unarmed); otherwise the id must be a weapon (FUN_8c08fb5a) and
 * held (a slot in the 256-slot bank 0x8c246340), and the weapon is the row
 * 1..10 whose item id (0x8c152140 + w*0x1c) matches.  NEWGAME.ASB calls it
 * with 2 -> weapon 1, Wp_BlackGuardian; the cd1 corpus also passes 3, 4
 * and -1 (the weaponless levels).
 *
 * Port: the weapon defaults to 1 (a level started directly behaves as after
 * NEWGAME), HH_WEAPON=<w> overrides.  The surfaces are toggled by name on
 * the shared model (the port's visibility is per model and binary: the
 * flame shows while its counter runs). */
#ifndef HERO_WEAPON_H
#define HERO_WEAPON_H

struct GameObject;

int  hero_weapon_current(void);                 /* ctx+0x1ac */
void hero_weapon_select(int w);                 /* FUN_8c1020b4 */
int  hero_weapon_select_item(int item_id);      /* FUN_8c08feb4, 1 = done */
void hero_weapon_shot(void);                    /* flame on, FUN_8c1000c8 */
/* (803) the weapon's own shot sound(s) at pos; source handle or -1 */
int  hero_weapon_shot_sound(const float pos[3]);
/* Once a frame with the player: re-equip on demand (FUN_8c1022c8), flame. */
void hero_weapon_tick(struct GameObject *hero, float g);
/* FUN_8c101f9c on a model, and mark the hero for re-equipping. */
void hero_weapon_hide_all(struct GameObject *hero);
void hero_weapon_scene(struct GameObject *hero, int entering);   /* (2044) FUN_8c04ad62 */
/* (1644) FUN_8c101f9c + FUN_8c1022c8 at once (pause-menu hero preview) */
void hero_weapon_reequip_now(struct GameObject *hero);
void hero_weapon_possessed(void);   /* (1737) API[241] */
void hero_weapon_reset(void);
/* 0x8c152140 + w*0x1c: the inventory item behind weapon row w (-1 for 0) */
int  hero_weapon_item(int w);
void hero_weapon_checkpoint(int restore);       /* (1778) the magazines */
/* (946) the descriptor row (0x8c15225c) behind weapon w, FUN_8c103034 */
int  hero_weapon_desc_row(int w);
/* (1711) ctx+0x1c8: the matrix of the weapon's muzzle emitter Wp_*_P
 * (surface ctx+0x1b8[0]); 0 = the model has none */
int  hero_weapon_muzzle(const struct GameObject *hero, float m[12]);
/* (797) THE MAGAZINE, record +0x00 of the surface table (0x8c2e1e3c +
 * w*0x48).  Its size is the low short of the clip row's flags word
 * (0x8c152128 + w*0x1c): -10 Jack's pistol, -16 the upgrade and Wp_Gun,
 * 1 NeuroStunner and launcher, 30 Mp5, 8 Spas; NEGATIVE = the reserve is
 * never spent (FUN_8c1000c8 only calls FUN_8c08f460 for a positive size).
 * A shot takes one round; an empty magazine clicks (FUN_8c0d6462 at
 * 0x8c10f7d6) and drops the pending shot -- no automatic reload, except a
 * size-1 weapon right after its fire clip (0x8c10f8c0).
 * RELOAD, FUN_8c102ef8: only when the magazine differs from the reserve
 * (or ammo is free) and is not already full; it refills to |size| (a
 * positive size at most the reserve), sets ctx+0x130, frame ctx+0x134 = 0
 * and the steadiness ctx+0x114 = 0.  It is asked for by the D-pad LEFT
 * alone (virtual key 13 without 11/12, 0x8c103886), edge-triggered through
 * ctx+0x138, and refused while reloading or with a shot pending
 * (0x8c105952). */
/* (799) FUN_8c103034 = API[615], also the tail of the hero's setup
 * FUN_8c100c7e (0x8c101f74): every magazine of weapons 1..6 and 10 to its
 * size -- |size| for the free-reserve pistols, otherwise at most the
 * reserve of the descriptor's ammo item (unless DAT_8c14addc or item 0x5b).
 * Weapons 7..9 are left alone.  Since every level's hero setup runs it,
 * a saved magazine (FUN_8c0dc9a8 copies the table) never survives the load:
 * the port does not save it. */
void hero_weapon_refill_all(void);
/* (807) API[307]'s FUN_8c11256a: every magazine 0 (the next level's hero
 * setup refills them) */
void hero_weapon_new_game(void);
int  hero_weapon_magazine(void);
int  hero_weapon_magazine_size(int w);          /* signed, as in the ROM */
int  hero_weapon_reloading(void);               /* ctx+0x130 */
/* the pad/keyboard reload key this frame (edge inside) */
void hero_weapon_note_reload_key(int held, int shot_pending);
/* FUN_8c102ef8; 1 = a reload started */
int  hero_weapon_reload(void);
/* the reload layer finished (FUN_8c10fc30 clears ctx+0x130) */
void hero_weapon_reload_done(void);

/* DAT_8c14addc or item 0x5b held: nothing is used up (grenades and mines too) */
int  hero_weapon_free_ammo(void);

/* FUN_8c0ffe74 on one field of weapon w's record (0xff = on, 0 = off) */
void hero_weapon_show_field(struct GameObject *hero, int w, int off, int on);

/* (804) THE NEUROSTUNNER'S CHARGE, the hero tick 0x8c105c78..0x8c10610e,
 * weapon 3 only, counter ctx+0x120 (30-Hz frames):
 *   below 30: the fire key (virtual key 2) held -> at 0 FUN_8c0d5204 on the
 *     emitter ctx+0x3c4 (FUN_8c112378: 3000..10000) with group 2 slot 1 =
 *     NeuroStunner_Charge (gain 1.0), the counter +1, and WP_NeuroCharge_01..
 *     03 (record 3 +0x1c/+0x20/+0x24) at 255 * counter / 30; let go ->
 *     FUN_8c0d4b9c(ctx+0x3c4), counter 0, lights off: no shot;  any press
 *     while charging clears ctx+0x128 (0x8c105f80);
 *   from 30: kept while the aim trigger (0x8c23ecb0 > 0.1), not reloading
 *     and the aim factor ctx+0xfc > 0.6 (and ctx+0x188 == 0 or ctx+0x194 ==
 *     24, not ported); else discharged as above.  At 30 NeuroStunner_ChargeEnd
 *     (slot 2, 0.3) on the rotating emitters, at 36 NeuroStunner_Charged_Loop
 *     (slot 3, 0.3) on ctx+0x3c4; key 2 let go (FUN_8c08d910(pad, 2) == 0)
 *     -> ctx+0x128 = 1, the shot, and the counter 0.
 * The shot (FUN_8c1000c8 0x8c1009c2) stops ctx+0x3c4.  HH_CHARGE_TEST=<n>
 * holds the key n frames, then lets go for 15. */
void hero_weapon_note_fire_held(int held);
/* (1004) the fire key's LEVEL (FUN_8c08d910(pad, 2)) as last noted */
int  hero_weapon_fire_held(void);
/* once a frame with weapon 3; 1 = the charged shot is let go now */
int  hero_weapon_charge_tick(struct GameObject *hero, int aim_ok, float g);
void hero_weapon_charge_stop(struct GameObject *hero);

/* surface name of field off (0x04, 0x0c, 0x10, 0x18, 0x1c, 0x20, 0x24) */
const char *hero_weapon_surface(int w, int off);

/* (1771) FUN_8c1000c8 0x8c100558..0x8c100594: every shot starts the drawn
 * weapon's emitters -- muzzle (row +0x24) and shell (+0x28). */
void hero_weapon_shot_fx(int slot, const struct GameObject *hero);

#endif
