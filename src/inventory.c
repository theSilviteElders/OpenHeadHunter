/* inventory.c -- see inventory.h for the ROM provenance of every number here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "inventory.h"
#include "asb_level.h"

/* The 101-entry item table at 0x8c14daf4, generated from 1ST_READ.BIN:
 * name (+0x04), static capacity (+0x0c), category (+0x08). Entry 101 onwards
 * is other data -- the table really does stop at id 100, which is also the
 * bound FUN_8c118f62/FUN_8c119020 loop to. */
static const struct { const char *name; short cap; signed char cat; }
g_items[INV_ITEM_COUNT] = {
    { "Not_Defined",   1, -1 },   /* 0 */
    { "h_decoy",   1,  1 },   /* 1 */
    { "h_blackguardian",   1,  1 },   /* 2 */
    { "h_blackguardian_upgrade",   1,  1 },   /* 3 */
    { "h_neurostunner",   1,  1 },   /* 4 */
    { "h_missile_launcher",   1,  1 },   /* 5 */
    { "h_mine",   7,  1 },   /* 6 */
    { "h_grenade",  10,  1 },   /* 7 */
    { "h_spas",   1,  1 },   /* 8 */
    { "h_mp5",   1,  1 },   /* 9 */
    { "Not_Defined",   1,  0 },   /* 10 */
    { "Not_Defined",   1, -1 },   /* 11 */
    { "h_gun_silencer",   1,  1 },   /* 12 */
    { "Health",   3,  0 },   /* 13 */
    { "Amoco_Keycard",   1,  0 },   /* 14 */
    { "Not_Defined",   1,  0 },   /* 15 */
    { "Not_Defined",   1,  0 },   /* 16 */
    { "Not_Defined",   1,  0 },   /* 17 */
    { "Not_Defined",   1,  0 },   /* 18 */
    { "InjectionNeedle",   1,  0 },   /* 19 */
    { "Not_Defined",   1,  0 },   /* 20 */
    { "Not_Defined",   1,  0 },   /* 21 */
    { "Medallion",   1,  0 },   /* 22 */
    { "Emblem_broken",   1,  0 },   /* 23 */
    { "Filofax",   1,  0 },   /* 24 */
    { "Padlock_key",   1,  0 },   /* 25 */
    { "LockerKey",   1,  0 },   /* 26 */
    { "Not_Defined",   1,  0 },   /* 27 */
    { "h_battery",   1,  0 },   /* 28 */
    { "h_crowbar",   1,  0 },   /* 29 */
    { "Carwashtoken",   1,  0 },   /* 30 */
    { "Electric_cord",   1,  0 },   /* 31 */
    { "fire_extinguisher",   1,  0 },   /* 32 */
    { "locker_key",   1,  0 },   /* 33 */
    { "Not_Defined",   1,  0 },   /* 34 */
    { "Not_Defined",   1,  0 },   /* 35 */
    { "Not_Defined",   1,  0 },   /* 36 */
    { "Not_Defined",   1,  0 },   /* 37 */
    { "Not_Defined",   1,  0 },   /* 38 */
    { "Not_Defined",   1,  0 },   /* 39 */
    { "Not_Defined",   1,  0 },   /* 40 */
    { "Not_Defined",   1,  0 },   /* 41 */
    { "Not_Defined",   1,  0 },   /* 42 */
    { "walkie",   1,  0 },   /* 43 */
    { "Not_Defined",   1,  0 },   /* 44 */
    { "Not_Defined",   1,  0 },   /* 45 */
    { "Not_Defined",   1,  0 },   /* 46 */
    { "Not_Defined",   1,  0 },   /* 47 */
    { "Codebreaker",   1,  0 },   /* 48 */
    { "lockpick",   1,  0 },   /* 49 */
    { "h_goggles",   1,  0 },   /* 50 */
    { "h_securitycontrolcard",   1,  0 },   /* 51 */
    { "h_dictaphone",   1,  0 },   /* 52 */
    { "Not_Defined",   1,  0 },   /* 53 */
    { "Not_Defined",   1,  0 },   /* 54 */
    { "h_small_box",   1,  0 },   /* 55 */
    { "h_adrenaline",   4,  0 },   /* 56 */
    { "Not_Defined",   1,  0 },   /* 57 */
    { "h_alpha",   1,  0 },   /* 58 */
    { "h_beta",   1,  0 },   /* 59 */
    { "h_gamma",   1,  0 },   /* 60 */
    { "h_masterdisk",   1,  0 },   /* 61 */
    { "Not_Defined",   1,  0 },   /* 62 */
    { "Not_Defined",   1,  0 },   /* 63 */
    { "h_explosive",   1,  0 },   /* 64 */
    { "Not_Defined",   1,  0 },   /* 65 */
    { "h_captain_id_card",   1,  0 },   /* 66 */
    { "h_ship_keycard",   1,  0 },   /* 67 */
    { "h_reception_key",   1,  0 },   /* 68 */
    { "h_serpentkey_gold",   1,  0 },   /* 69 */
    { "h_serpentkey_silver",   1,  0 },   /* 70 */
    { "h_serpentkey_bronze",   1,  0 },   /* 71 */
    { "h_silent",   1,  0 },   /* 72 */
    { "h_teasing",   1,  0 },   /* 73 */
    { "h_eve_key",   1,  0 },   /* 74 */
    { "h_adam_key",   1,  0 },   /* 75 */
    { "Not_Defined",   1,  0 },   /* 76 */
    { "h_antidote",   1,  0 },   /* 77 */
    { "h_saline",   1,  0 },   /* 78 */
    { "Not_Defined", 100, -1 },   /* 79 */
    { "Not_Defined",   7, -1 },   /* 80 */
    { "Not_Defined",  30, -1 },   /* 81 */
    { "Not_Defined", 300, -1 },   /* 82 */
    { "Not_Defined",   5, -1 },   /* 83 */
    { "h_stern_mansion_keycard",   1,  0 },   /* 84 */
    { "h_dna",   1,  0 },   /* 85 */
    { "h_docks_keycard",   1,  0 },   /* 86 */
    { "Not_Defined",   1,  0 },   /* 87 */
    { "Not_Defined",   1,  0 },   /* 88 */
    { "Not_Defined",   1,  0 },   /* 89 */
    { "h_shades",   1,  0 },   /* 90 */
    { "Not_Defined",   1, -1 },   /* 91 */
    { "Not_Defined",   1, -1 },   /* 92 */
    { "Not_Defined",   1, -1 },   /* 93 */
    { "Not_Defined",   1, -1 },   /* 94 */
    { "Not_Defined",   1, -1 },   /* 95 */
    { "Not_Defined",   1, -1 },   /* 96 */
    { "Not_Defined",   1, -1 },   /* 97 */
    { "Not_Defined",   1, -1 },   /* 98 */
    { "Not_Defined",   1, -1 },   /* 99 */
    { "Not_Defined",   1, -1 },   /* 100 */
};

/* 0x8c15229c, field +0x00 of each 72-byte entry, in table order -- that order
 * IS the slot index into the pooled-count array at 0x8c247344. */
static const int g_ammo_ids[INV_AMMO_CATEGORIES] = { 0x4f, 0x50, 0x52, 0x51, 0x53 };

static int      g_ammo_pool[INV_AMMO_CATEGORIES];   /* 0x8c247344 */
/* (1795) One bank per character: Jack 0x8c246344, Angela 0x8c246b44, 0x800
 * bytes each.  0x8c246340 points at the one in use; FUN_8c111f5e (API[242]/
 * [243]) turns it.  The ammo pool is shared.  HH_INV_ONE_BANK=1 = the port's
 * old single bank. */
static InvSlot  s_bank[2][INV_MAX_SLOTS];
static int      s_bank_count[2];
static int      s_who;
#define g_slots      (s_bank[s_who])                /* *(0x8c246340) */
#define g_slot_count (s_bank_count[s_who])

static int inv_trace(void);
static void rings_reset(void);   /* defined with the ring block below */

/* The DC's per-item "usable" flag, item_record + 0x10 (0x8c14db04 +
 * id*0x80). Defaults straight out of the image: 1 everywhere except ids
 * 5, 8 and 9. See inventory.h for the two ROM consumers and which one this
 * port mirrors. */
#define AVAIL_DEFAULTS { \
        1, 1, 1, 1, 1, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, \
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, \
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, \
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, \
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, \
        1, \
    }
static const unsigned char g_avail_default[INV_ITEM_COUNT] = AVAIL_DEFAULTS;
/* (806) Starts as the image does: the flag is static item-table data on the
 * DC, so it holds its defaults before anything resets the inventory.  A
 * zero-initialised copy made every item "unusable" in a directly started
 * level (no inventory_reset() there) -- FUN_8c0ae260's wheel stayed empty. */
static unsigned char g_avail[INV_ITEM_COUNT] = AVAIL_DEFAULTS;

int inventory_is_available(int id)
{
    if (id < 0 || id >= INV_ITEM_COUNT) return 0;
    return g_avail[id];
}

/* FUN_8c08fad0, reached from API[325]. */
void inventory_set_available(int id, int on)
{
    if (id < 0 || id >= INV_ITEM_COUNT) return;
    g_avail[id] = (unsigned char)(on ? 1 : 0);
}

/* FUN_8c08fa9c, reached from API[326]: all 101 back to 1 -- note this is
 * "all available", not "the defaults", so ids 5/8/9 come back too. That is
 * what the ROM loop does. */
void inventory_set_all_available(void)
{
    for (int i = 0; i < INV_ITEM_COUNT; i++) g_avail[i] = 1;
}

/* FUN_8c118f62 / FUN_8c119020 -- see inventory.h. The loop bound 0x65 is
 * the same 101 the item table stops at. */
static int g_snap[INV_ITEM_COUNT];
static int g_snap_valid = 0;

void inventory_snapshot_save(void)
{
    for (int i = 0; i < INV_ITEM_COUNT; i++) {
        g_snap[i] = inventory_count(i);          /* FUN_8c08f608(i) */
        inventory_remove(i, -1);                 /* FUN_8c08f460(i, -1) */
    }
    g_snap_valid = 1;
    fprintf(stderr, "[inventory] snapshot saved and inventory emptied (VRMenu 3)\n");
}

void inventory_snapshot_restore(void)
{
    int back = 0;
    for (int i = 0; i < INV_ITEM_COUNT; i++) {
        inventory_remove(i, -1);                 /* FUN_8c08f460(i, -1) */
        if (g_snap_valid && g_snap[i] > 0) {     /* FUN_8c08f2dc(i, saved) */
            inventory_add(i, g_snap[i]);
            back++;
        }
    }
    fprintf(stderr, "[inventory] snapshot restored: %d item kinds back (VRMenu 4)%s\n",
            back, g_snap_valid ? "" : " -- nothing was saved before");
}

int inventory_snapshot_valid(void) { return g_snap_valid; }

/* (668) see inventory.h */
static int           g_ck_ammo[INV_AMMO_CATEGORIES];
static InvSlot       g_ck_slots[2][INV_MAX_SLOTS];   /* 0x8c2cf390 / 0x8c2cfb90 */
static int           g_ck_slot_count[2];
static unsigned char g_ck_avail[INV_ITEM_COUNT];
static int           g_ck_valid;

int inventory_serialize(FILE *f, int from_checkpoint)
{
    const int ck = from_checkpoint && g_ck_valid;
    uint32_t na = INV_AMMO_CATEGORIES, ns = (uint32_t)(ck ? g_ck_slot_count[0] : s_bank_count[0]), nv = INV_ITEM_COUNT;
    if (fwrite(&na, 4, 1, f) != 1 || fwrite(ck ? g_ck_ammo : g_ammo_pool, 4, na, f) != na) return 0;
    if (fwrite(&ns, 4, 1, f) != 1 || fwrite(ck ? g_ck_slots[0] : s_bank[0], sizeof(InvSlot), ns, f) != ns) return 0;
    if (fwrite(&nv, 4, 1, f) != 1 || fwrite(ck ? g_ck_avail : g_avail, 1, nv, f) != nv) return 0;
    return 1;
}

int inventory_deserialize(FILE *f)
{
    uint32_t na, ns, nv;
    if (fread(&na, 4, 1, f) != 1 || na > INV_AMMO_CATEGORIES) return 0;
    memset(g_ammo_pool, 0, sizeof(g_ammo_pool));
    if (fread(g_ammo_pool, 4, na, f) != na) return 0;
    if (fread(&ns, 4, 1, f) != 1 || ns > INV_MAX_SLOTS) return 0;
    memset(s_bank, 0, sizeof(s_bank));
    if (fread(s_bank[0], sizeof(InvSlot), ns, f) != ns) return 0;
    s_bank_count[0] = (int)ns;
    /* a file from before (1795) has one bank for both; inventory_deserialize_second() replaces this */
    memcpy(s_bank[1], s_bank[0], sizeof(s_bank[1]));
    s_bank_count[1] = s_bank_count[0];
    if (fread(&nv, 4, 1, f) != 1 || nv > INV_ITEM_COUNT) return 0;
    memcpy(g_avail, g_avail_default, sizeof(g_avail));
    if (fread(g_avail, 1, nv, f) != nv) return 0;
    inventory_rings_rebuild();
    return 1;
}

/* (1795) Angela's bank, at the end of the file so that older ones still load */
int inventory_serialize_second(FILE *f, int from_checkpoint)
{
    const int ck = from_checkpoint && g_ck_valid;
    uint32_t ns = (uint32_t)(ck ? g_ck_slot_count[1] : s_bank_count[1]);
    return fwrite(&ns, 4, 1, f) == 1 && fwrite(ck ? g_ck_slots[1] : s_bank[1], sizeof(InvSlot), ns, f) == ns;
}

void inventory_deserialize_second(FILE *f)
{
    uint32_t ns; InvSlot b[INV_MAX_SLOTS];
    memset(b, 0, sizeof(b));
    if (fread(&ns, 4, 1, f) != 1 || ns > INV_MAX_SLOTS || fread(b, sizeof(InvSlot), ns, f) != ns) return;
    memcpy(s_bank[1], b, sizeof(b));
    s_bank_count[1] = (int)ns;
    inventory_rings_rebuild();
}

/* FUN_8c111f5e */
void inventory_set_character(int angela)
{
    int w = angela != 0;
    if (w && getenv("HH_INV_ONE_BANK")) w = 0;
    if (w == s_who) return;
    s_who = w;
    if (inv_trace()) fprintf(stderr, "[inv] bank of %s, %d items\n", w ? "Angela" : "Jack", g_slot_count);
    inventory_rings_rebuild();
}

void inventory_checkpoint_save(void)
{
    memcpy(g_ck_ammo, g_ammo_pool, sizeof(g_ck_ammo));
    memcpy(g_ck_slots, s_bank, sizeof(g_ck_slots));
    memcpy(g_ck_slot_count, s_bank_count, sizeof(g_ck_slot_count));
    memcpy(g_ck_avail, g_avail, sizeof(g_ck_avail));
    g_ck_valid = 1;
}

int inventory_checkpoint_restore(void)
{
    if (!g_ck_valid) return 0;
    memcpy(g_ammo_pool, g_ck_ammo, sizeof(g_ck_ammo));
    memcpy(s_bank, g_ck_slots, sizeof(g_ck_slots));
    memcpy(s_bank_count, g_ck_slot_count, sizeof(g_ck_slot_count));
    memcpy(g_avail, g_ck_avail, sizeof(g_ck_avail));
    inventory_rings_rebuild();
    return 1;
}

/* (1475) HH_INV_TRACE=1: every reset and grant, with the frame */
static int inv_trace(void)
{
    static int t = -1;
    if (t < 0) { const char *e = getenv("HH_INV_TRACE"); t = (e && e[0] == '1'); }
    return t;
}

void inventory_reset(void)
{
    if (inv_trace()) fprintf(stderr, "[inv] reset\n");
    memset(g_ammo_pool, 0, sizeof(g_ammo_pool));
    s_who = 0;                          /* FUN_8c08f13c: back to Jack's bank, and only that one is cleared */
    memset(g_slots, 0, sizeof(g_slots));
    g_slot_count = 0;
    memcpy(g_avail, g_avail_default, sizeof(g_avail));
    rings_reset();
}

/* FUN_8c08fbe6: linear scan of the 5 category ids. Returns the slot index
 * here rather than the DC's bare 0/1, since every caller immediately needs
 * the index anyway -- the DC recomputes it with a second identical loop. */
static int ammo_slot(int id)
{
    for (int i = 0; i < INV_AMMO_CATEGORIES; i++)
        if (g_ammo_ids[i] == id) return i;
    return -1;
}

int inventory_is_ammo_category(int id) { return ammo_slot(id) >= 0; }

/* FUN_8c093048: the progression tier is numbered flag 12, sign-extended.
 * NEWGAME.ASB sets it to -1, so "below tier 1" is the normal early state. */
static int progress_tier(void) { return asb_numbered_flag_query(12); }

/* FUN_8c08f758's two override ladders. Both list the SAME eight ids in the
 * same order; only the values differ, and both fall through to the static
 * table for everything else. Tier >= 3 skips both ladders entirely. */
static int inv_capacity_override(int id, int tier)
{
    if (tier < 1) {          /* 0x8c08f76c */
        switch (id) {
        case 13: return 1;   case 56: return 2;
        case  7: return 5;   case  6: return 3;
        case 80: return 3;   case 82: return 100;
        case 81: return 10;  case 83: return 1;
        }
    } else if (tier < 3) {   /* 0x8c08f7f0 */
        switch (id) {
        case 13: return 2;   case 56: return 3;
        case  7: return 7;   case  6: return 5;
        case 80: return 5;   case 82: return 200;
        case 81: return 20;  case 83: return 3;
        }
    }
    return -1;               /* fall through to the static table */
}

int inventory_capacity(int id)
{
    if (id < 0 || id >= INV_ITEM_COUNT) return 0;
    int over = inv_capacity_override(id, progress_tier());
    if (over >= 0) return over;
    return g_items[id].cap;
}

const char *inventory_item_name(int id)
{
    if (id < 0 || id >= INV_ITEM_COUNT) return "Not_Defined";
    return g_items[id].name;
}

int inventory_item_category(int id)
{
    if (id < 0 || id >= INV_ITEM_COUNT) return -1;
    return g_items[id].cat;
}

/* The general bank's slot for `id`, or -1. */
static int find_slot(int id)
{
    for (int i = 0; i < g_slot_count; i++)
        if (g_slots[i].id == id) return i;
    return -1;
}

int inventory_count(int id)
{
    int a = ammo_slot(id);
    if (a >= 0) return g_ammo_pool[a];
    int s = find_slot(id);
    return s >= 0 ? g_slots[s].count : 0;
}

/* FUN_8c08f886: capacity minus held, clamped at 0. */
int inventory_headroom(int id)
{
    if (id < 0 || id >= INV_ITEM_COUNT) return 0;
    int max = inventory_capacity(id);
    int have = inventory_count(id);
    return have >= max ? 0 : max - have;
}

/* FUN_8c08f2dc. The four ammo ids 0x50..0x53 ignore the caller's quantity
 * entirely and take a fixed reload amount instead -- the values at the top of
 * the function (0x8c08f2fa..0x8c08f32e). Id 89 is refused outright. */
int inventory_add(int id, int qty)
{
    if (getenv("HH_INV_TRACE")) fprintf(stderr, "[inventory] add(%d, %d), had %d\n", id, qty, inventory_count(id));
    if (inv_trace()) fprintf(stderr, "[inv] add id %d qty %d (have %d)\n", id, qty, inventory_count(id));
    if (qty == 0 || id == 89) return 0;
    if (id < 0 || id >= INV_ITEM_COUNT) return 0;

    switch (id) {
    case 80: qty =  5; break;
    case 81: qty = 12; break;
    case 82: qty = 30; break;
    case 83: qty =  5; break;
    default: break;
    }

    int room = inventory_headroom(id);
    if (room <= 0) return 0;
    if (qty > room) qty = room;

    int a = ammo_slot(id);
    if (a >= 0) { g_ammo_pool[a] += qty; return 1; }

    int s = find_slot(id);
    if (s >= 0) { g_slots[s].count += qty; return 1; }
    if (g_slot_count >= INV_MAX_SLOTS) return 0;
    g_slots[g_slot_count].id    = id;
    g_slots[g_slot_count].count = qty;
    g_slot_count++;
    return 1;
}

/* FUN_8c08f460. qty == -1 means "all of it, regardless of count". */
int inventory_remove(int id, int qty)
{
    if (getenv("HH_INV_TRACE")) fprintf(stderr, "[inventory] remove(%d, %d), had %d\n", id, qty, inventory_count(id));
    int a = ammo_slot(id);
    if (a >= 0) {
        if (qty == -1) g_ammo_pool[a] = 0;
        else {
            g_ammo_pool[a] -= qty;
            if (g_ammo_pool[a] < 0) g_ammo_pool[a] = 0;
        }
        return 1;
    }

    int s = find_slot(id);
    if (s < 0) return 0;
    if (qty == -1) g_slots[s].count = 0;
    else {
        g_slots[s].count -= qty;
        if (g_slots[s].count < 0) g_slots[s].count = 0;
    }
    /* The DC compacts the bank when a slot empties, which is what keeps the
     * pause menu's ITEM tab in pickup order with no holes. */
    if (g_slots[s].count == 0) {
        for (int i = s; i < g_slot_count - 1; i++) g_slots[i] = g_slots[i + 1];
        g_slot_count--;
        g_slots[g_slot_count].id = g_slots[g_slot_count].count = 0;
    }
    return 1;
}

/* API[615]/FUN_8c103034's re-clamp pass: pull anything now over its cap back
 * down. Until this pass there were no caps to exceed, so the handler could
 * only ever be a no-op; it can bite now. Capacities move when the progression
 * tier does, which is exactly the situation the DC runs this for. */
int inventory_reclamp_all(void)
{
    int changed = 0;
    for (int i = 0; i < INV_AMMO_CATEGORIES; i++) {
        int cap = inventory_capacity(g_ammo_ids[i]);
        if (g_ammo_pool[i] > cap) { g_ammo_pool[i] = cap; changed++; }
    }
    for (int i = 0; i < g_slot_count; i++) {
        int cap = inventory_capacity(g_slots[i].id);
        if (g_slots[i].count > cap) { g_slots[i].count = cap; changed++; }
    }
    return changed;
}

int inventory_slot_count(void) { return g_slot_count; }

const InvSlot *inventory_slot(int i)
{
    if (i < 0 || i >= g_slot_count) return NULL;
    return &g_slots[i];
}

int inventory_ammo_id(int i)
{
    return (i >= 0 && i < INV_AMMO_CATEGORIES) ? g_ammo_ids[i] : -1;
}

/* ------------------------------------------------------------------ */
/* The two selection rings -- FUN_8c083850                             */
/* ------------------------------------------------------------------ */

static int g_ring_cursor[INV_RINGS] = { -1, -1 };            /* DAT_8c2443f8 */
static int g_ring_window[INV_RINGS][INV_RING_WINDOW];        /* DAT_8c246028 */

static void rings_reset(void)
{
    for (int r = 0; r < INV_RINGS; r++) {
        g_ring_cursor[r] = -1;
        for (int k = 0; k < INV_RING_WINDOW; k++) g_ring_window[r][k] = -1;
    }
}

/* FUN_8c08fb5a */
int inventory_item_is_weapon(int id)
{
    return inventory_item_category(id) == 1;
}

/* The bank slot's item id, or 0 for an empty slot. The DC reads all 256
 * entries unconditionally; this port's bank is dense with g_slot_count used
 * entries and the rest zeroed, so an out-of-range read is 0 either way --
 * and item 0's category is -1, which is exactly the value every loop below
 * skips on. That equivalence is why the bounds can be tightened here
 * without changing a single outcome. */
static int slot_id(int i)
{
    if (i < 0 || i >= INV_MAX_SLOTS) return 0;
    return g_slots[i].id;
}

/* (1639) The rings take an entry by CATEGORY alone: FUN_8c083850 tests only
 * record+0x08 (0x8c14dafc, 0x8c0838ca/0x8c0838ee/0x8c08395e) and never the
 * usable flag +0x10. The availability gate that used to sit here is
 * FUN_8c0ae260's -- the quick-select wheel, mode 5, which quick_select.c
 * already models on its own. The pause menu's ITEM page relies on locked
 * entries being in the ring: FUN_8c0854c0 draws them with the Cross overlay
 * (0x8c0858c6), and using one is refused (pm_item_use, (837)).
 * HH_INV_RING_AVAIL_OLD=1 = the old gate. */
static int slot_cat(int i)
{
    static int avail_old = -1;
    if (avail_old < 0) { const char *e = getenv("HH_INV_RING_AVAIL_OLD"); avail_old = (e && e[0] == '1'); }
    int id = slot_id(i);
    if (avail_old && !inventory_is_available(id)) return -1;
    return inventory_item_category(id);
}

void inventory_rings_rebuild(void)
{
    for (int cat = 0; cat < INV_RINGS; cat++) {
        int cur = g_ring_cursor[cat];
        if (cur > 100) cur = -1;

        /* Walk the cursor DOWN until it lands on a slot of this category.
         * The DC reads bank[cur] before testing cur >= 0, so with cur == -1
         * it reads the eight bytes in front of the array; this port stops
         * instead. Nothing observable changes -- the loop's own exit sets
         * the cursor to -1 in that case anyway -- but the deviation is
         * deliberate and belongs on the record. */
        for (;;) {
            if (cur >= 0) {
                int c = slot_cat(cur);
                if (c != -1 && c == cat) break;
            }
            if (cur < 1) { cur = -1; break; }
            cur--;
        }

        for (int k = 0; k < INV_RING_WINDOW; k++) g_ring_window[cat][k] = -1;

        if (cur == -1) {
            /* "Find the first entry of this category." The DC scans only
             * the first 100 slots here, not all 256 -- kept, because the
             * bank is dense and 100 is well past anything a real playthrough
             * fills, and silently widening it would be a change no ROM
             * reading supports. */
            int j;
            for (j = 0; j < 100; j++)
                if (slot_cat(j) == cat) { cur = j; break; }
            if (j == 100) { g_ring_cursor[cat] = -1; continue; }
        }

        /* [0] = the LAST match below the cursor -- no break, so it ends up
         * on the nearest one, which is the "previous" entry. */
        for (int j = 0; j < cur; j++)
            if (slot_cat(j) == cat) g_ring_window[cat][0] = j;

        g_ring_window[cat][1] = cur;

        /* [2] and [3] = the next two forward matches, over the full 256. */
        int k = 2, j = cur;
        while (k < INV_RING_WINDOW) {
            if (++j > 255) break;
            if (slot_id(j) == -1) continue;
            if (slot_cat(j) != cat) continue;
            g_ring_window[cat][k++] = j;
        }

        g_ring_cursor[cat] = cur;
    }
}

int inventory_ring_cursor(int ring)
{
    return (ring >= 0 && ring < INV_RINGS) ? g_ring_cursor[ring] : -1;
}

void inventory_ring_set_cursor(int ring, int slot)
{
    if (ring < 0 || ring >= INV_RINGS) return;
    g_ring_cursor[ring] = slot;
    inventory_rings_rebuild();
}

int inventory_ring_window(int ring, int k)
{
    if (ring < 0 || ring >= INV_RINGS) return -1;
    if (k < 0 || k >= INV_RING_WINDOW) return -1;
    return g_ring_window[ring][k];
}

int inventory_ring_current_id(int ring)
{
    int c = inventory_ring_cursor(ring);
    return c < 0 ? 0 : slot_id(c);
}

/* Not a ROM function: the DC steps the wheel from its own input handler,
 * which this port does not have yet. The window the rebuild produced is
 * exactly what a step needs, so stepping is expressed through it rather
 * than through a second scan that could disagree with it. */
int inventory_ring_step(int ring, int dir)
{
    if (ring < 0 || ring >= INV_RINGS) return -1;
    int next = g_ring_window[ring][dir >= 0 ? 2 : 0];
    if (next >= 0) {
        g_ring_cursor[ring] = next;
        inventory_rings_rebuild();
    }
    return g_ring_cursor[ring];
}

void inventory_dump(const char *why)
{
    fprintf(stderr, "[inv] %s -- Stufe=%d, %d Steckplatz/Plaetze\n",
            why ? why : "", progress_tier(), g_slot_count);
    for (int i = 0; i < g_slot_count; i++)
        fprintf(stderr, "[inv]   [%d] id=%d %-26s %d/%d\n", i, g_slots[i].id,
                inventory_item_name(g_slots[i].id), g_slots[i].count,
                inventory_capacity(g_slots[i].id));
    for (int i = 0; i < INV_AMMO_CATEGORIES; i++)
        if (g_ammo_pool[i])
            fprintf(stderr, "[inv]   Munition[%d] id=%#x %d/%d\n", i, g_ammo_ids[i],
                    g_ammo_pool[i], inventory_capacity(g_ammo_ids[i]));
}
