/* hero_weapon.c -- see hero_weapon.h. */
#include "hero_weapon.h"
#include "inventory.h"
#include "object.h"
#include "aob_loader.h"

#include <stdio.h>
#include <stdlib.h>

#define HW_WEAPONS   11
#define HW_FIELDS    7

/* the seven surface fields FUN_8c101f9c clears, in record order */
static const int k_off[HW_FIELDS] = { 0x04, 0x0c, 0x10, 0x18, 0x1c, 0x20, 0x24 };

/* FUN_8c100c7e's surface lookups, field by field ("" = the empty name at
 * 0x8c140698, a lookup that finds nothing) */
static const char *const k_surf[HW_WEAPONS][HW_FIELDS] = {
    /* 0 */ { "", "", "", "", "", "", "" },
    /* 1 */ { "Wp_BlackGuardian", "", "", "Wp_BlackGuardian_Flame", "", "", "" },
    /* 2 */ { "Wp_BlackGuardian", "", "", "Wp_BlackGuardian_Flame", "Wp_BlackGuardian_Upgrade", "", "" },
    /* 3 */ { "Wp_NeuroStunner", "", "", "Wp_NeuroStunner_Flame",
              "WP_NeuroCharge_01", "WP_NeuroCharge_02", "WP_NeuroCharge_03" },
    /* 4 */ { "Wp_Mp5", "", "", "Wp_Mp5_Flame", "", "", "" },
    /* 5 */ { "Wp_Spas", "", "Wp_Spas_Second", "Wp_Spas_Flame", "", "", "" },
    /* 6 */ { "Wp_MissileLauncher", "", "", "Wp_MissileLauncher_Flame", "", "", "" },
    /* 7 */ { "Wp_Grenade", "", "", "", "", "", "" },
    /* 8 */ { "", "", "", "", "", "", "" },
    /* 9 */ { "Wp_Mine", "", "", "", "", "", "" },
    /* 10 */{ "Wp_Gun", "", "", "Wp_Gun_Flame", "", "", "" },
};

/* 0x8c152140 + w*0x1c: the inventory item behind each weapon row */
static const int k_item[HW_WEAPONS] = { -1, 2, 3, 4, 9, 8, 5, 7, 1, 6, 12 };

int hero_weapon_item(int w)
{
    return (w >= 0 && w < HW_WEAPONS) ? k_item[w] : -1;
}

static int   s_weapon = -1;      /* ctx+0x1ac; -1 = not decided yet */
static int   s_equip  = 1;       /* ctx+0x1b0 */
static float s_flame, s_flame_len;   /* ctx+0x140 / ctx+0x144, frames */

static int trace(void)
{
    static int t = -1;
    if (t < 0) t = getenv("HH_WEAPON_TRACE") ? 1 : 0;
    return t;
}

const char *hero_weapon_surface(int w, int off)
{
    if (w < 0 || w >= HW_WEAPONS) return "";
    for (int f = 0; f < HW_FIELDS; f++) if (k_off[f] == off) return k_surf[w][f];
    return "";
}

int hero_weapon_current(void)
{
    if (s_weapon < 0) {
        const char *e = getenv("HH_WEAPON");
        s_weapon = 1;                               /* as after NEWGAME.ASB's API[319](2) */
        if (e) { int w = atoi(e); if (w >= 0 && w < HW_WEAPONS) s_weapon = w; }
    }
    return s_weapon;
}

void hero_weapon_select(int w)
{
    if (w < 0 || w >= HW_WEAPONS) return;
    s_weapon = w;
    s_equip = 1;
    if (trace()) fprintf(stderr, "[weapon] select %d (%s)\n", w, k_surf[w][0][0] ? k_surf[w][0] : "nothing");
}

int hero_weapon_select_item(int id)
{
    if (id == -1) { hero_weapon_select(0); return 1; }
    if (!inventory_item_is_weapon(id)) return 0;        /* FUN_8c08fb5a */
    if (inventory_count(id) <= 0) return 0;             /* no slot in the bank */
    for (int w = 1; w <= 10; w++)
        if (k_item[w] == id) { hero_weapon_select(w); return 1; }
    return 1;                                           /* held, but no weapon row */
}

void hero_weapon_reset(void)
{
    s_equip = 1;
    s_flame = s_flame_len = 0.0f;
}

static void set_surf(AOBModel *m, int w, int f, int on)
{
    const char *n = k_surf[w][f];
    if (n[0]) aob_set_surface_visible_by_name(m, n, on);
}

/* FUN_8c101f9c */
static void hide_all(AOBModel *m)
{
    for (int w = 0; w < HW_WEAPONS; w++)
        for (int f = 0; f < HW_FIELDS; f++) set_surf(m, w, f, 0);
}

void hero_weapon_hide_all(GameObject *hero)
{
    if (hero && hero->aob_model) hide_all(hero->aob_model);
    s_equip = 1;
}

void hero_weapon_shot(void)
{
    int w = hero_weapon_current();
    if (w == 0 || (w >= 7 && w <= 9)) return;
    s_flame = s_flame_len = 2.0f;                       /* 0x8c10089a */
}

void hero_weapon_tick(GameObject *hero, float g)
{
    if (!hero || !hero->aob_model) return;
    AOBModel *m = hero->aob_model;
    int w = hero_weapon_current();
    if (s_equip) {                                      /* FUN_8c1022c8 */
        s_equip = 0;
        hide_all(m);
        if ((w >= 1 && w <= 5) || w == 10) { set_surf(m, w, 0, 1); set_surf(m, w, 4, 1); }
        else if (w >= 6 && w <= 9)           set_surf(m, w, 0, 1);
        if (trace()) fprintf(stderr, "[weapon] equip %d: %s%s%s\n", w,
                             k_surf[w][0][0] ? k_surf[w][0] : "(nothing)",
                             k_surf[w][4][0] ? " + " : "", k_surf[w][4]);
    }
    /* 0x8c10aa9e: the flame at 255 * left / total */
    int on = s_flame_len > 0.0f && s_flame > 0.0f;
    set_surf(m, w, 3, on);
    if (s_flame > 0.0f) { s_flame -= g; if (s_flame <= 0.0f) { s_flame = 0.0f; s_flame_len = 0.0f; } }
}
