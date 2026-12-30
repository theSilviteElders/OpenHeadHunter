/* hero_weapon.c -- see hero_weapon.h. */
#include <string.h>
#include "rumble.h"
#include "dc_rng.h"   /* (1211) */
#include "hero_weapon.h"
#include "hero_gear.h"
#include "game_mode.h"
#include "inventory.h"
#include "object.h"
#include "aob_loader.h"
#include "weapon_table.h"
#include "asb_level.h"
#include "positional_audio.h"
#include "quick_select.h"
#include "kamui2.h"   /* kmyGetFrameCount: Bild in der Schussspur */
#include "player_hp.h"
#include "footsteps.h"
#include "hero_crouch.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

/* (1069) the shell ring, see shell_tick() */
#define SHELL_RING 100
static struct { float due; int snd; } s_shell[SHELL_RING];
static int   s_shell_head, s_shell_count, s_shell_pending;
static float s_shell_clock;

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

static int  s_mag[HW_WEAPONS];
static float s_charge = 0.0f;       /* (804) ctx+0x120, 30-Hz frames */
static int   s_charge_snd = -1;     /* the emitter ctx+0x3c4 */
static int   s_fire_held;
static int   s_lights;
static int  s_mag_init;
static int  s_reloading;          /* ctx+0x130 */
static int  s_reload_armed = 1;   /* ctx+0x138 */

int hero_weapon_magazine_size(int w)
{
    const WeaponClips *c = weapon_clips(w);
    return c ? (int)(short)(c->flags & 0xffffu) : 0;
}

/* (1778) 0x8c2e1e3c, 0x318 bytes = eleven rows of 0x48: FUN_8c0dc9a8 keeps
 * them, FUN_8c0dcc50 and FUN_8c0dcb04 bring them back -- the rounds in every
 * magazine */
static int s_ck_mag[HW_WEAPONS], s_ck_mag_ok;
void hero_weapon_checkpoint(int restore)
{
    if (!restore) { memcpy(s_ck_mag, s_mag, sizeof s_mag); s_ck_mag_ok = s_mag_init; }
    else if (s_ck_mag_ok) memcpy(s_mag, s_ck_mag, sizeof s_mag);
}

/* a level starts loaded: the hero's setup refills (see hero_weapon_reset) */
static void mag_init(void)
{
    if (!s_mag_init) hero_weapon_refill_all();
}

int hero_weapon_magazine(void) { mag_init(); return s_mag[hero_weapon_current()]; }
int hero_weapon_reloading(void) { return s_reloading; }

/* (799) the descriptor row behind weapon w -- FUN_8c103034's switch at
 * 0x8c10307c: the pistols 1, 2 and 10 share row 0, then 3->1 .. 6->4 */
static int desc_of(int w)
{
    switch (w) {
    case 3: return 1;
    case 4: return 2;
    case 5: return 3;
    case 6: return 4;
    default: return 0;
    }
}

int hero_weapon_desc_row(int w) { return desc_of(w); }

int hero_weapon_muzzle(const GameObject *hero, float m[12])
{
    static const char *const k_muzzle[HW_WEAPONS] = {
        "", "Wp_BlackGuardian_P", "Wp_BlackGuardian_P", "Wp_NeuroStunner_P", "Wp_Mp5_P", "Wp_Spas_P",
        "Wp_MissileLauncher_P", "", "", "", "Wp_Gun_P" };
    int w = hero_weapon_current();
    if (!hero || !hero->aob_model || w < 0 || w >= HW_WEAPONS) return 0;
    return aob_emitter_world(hero->aob_model, k_muzzle[w], m);
}

/* the ammo item behind weapon w's descriptor -- desc+0x40 */
static int ammo_id_of(int w)
{
    const WeaponDesc *d = weapon_desc(desc_of(w));
    return d ? d->sound : -1;
}

static int ammo_id(void) { return ammo_id_of(hero_weapon_current()); }

/* DAT_8c14addc (a debug gate, never set in the port) or item 0x5b held */
static int free_ammo(void)
{
    /* HH_FREE_AMMO=1 sets the ROM's own debug gate DAT_8c14addc (probe for
     * cadence measurements: no reserve needed) */
    static int g = -1;
    if (g < 0) { const char *e = getenv("HH_FREE_AMMO"); g = (e && e[0] == '1'); }
    return g || inventory_count(0x5b) > 0;
}

int hero_weapon_free_ammo(void) { return free_ammo(); }

void hero_weapon_new_game(void)
{
    for (int w = 0; w < HW_WEAPONS; w++) s_mag[w] = 0;   /* FUN_8c11256a */
    s_mag_init = 1;
}

void hero_weapon_refill_all(void)
{
    s_mag_init = 1;
    for (int i = 0; i < 7; i++) {
        int w = i < 6 ? i + 1 : 10;                      /* 1..6 and 10 */
        int size = hero_weapon_magazine_size(w);
        if (size < 0) { s_mag[w] = -size; continue; }    /* 0x8c1030f2 */
        s_mag[w] = size;
        int reserve = inventory_count(ammo_id_of(w));
        if (s_mag[w] > reserve && !free_ammo()) s_mag[w] = reserve;
    }
    if (trace()) fprintf(stderr, "[weapon] refill: 1:%d 2:%d 3:%d 4:%d 5:%d 6:%d 10:%d\n",
                         s_mag[1], s_mag[2], s_mag[3], s_mag[4], s_mag[5], s_mag[6], s_mag[10]);
}

int hero_weapon_reload(void)
{
    mag_init();
    int w = hero_weapon_current();
    int size = hero_weapon_magazine_size(w);
    if (w == 0 || size == 0) return 0;
    int *mag = &s_mag[w];
    int reserve = inventory_count(ammo_id());
    int fa = free_ammo();
    int full = size < 0 ? -size : size;
    if (!(*mag != reserve || fa) || *mag == full) return 0;
    *mag = full;
    if (size > 0 && reserve < *mag && !fa) *mag = reserve;
    if (*mag == 0) return 0;
    s_reloading = 1;
    if (trace()) fprintf(stderr, "[weapon] reload %d: magazine -> %d (reserve %d)\n", w, *mag, reserve);
    return 1;
}

void hero_weapon_reload_done(void) { s_reloading = 0; }

void hero_weapon_note_reload_key(int held, int shot_pending)
{
    {   /* HH_RELOAD_TEST="<call>,..." -- the key held for that call */
        static int n = 0; static const char *e = NULL; static int parsed = 0;
        if (!parsed) { parsed = 1; e = getenv("HH_RELOAD_TEST"); }
        n++;
        for (const char *c = e; c && *c; ) {
            long v = strtol(c, (char **)&c, 10);
            if (v == n) { held = 1; if (trace()) fprintf(stderr, "[weapon] test reload key at call %d\n", n); }
            if (*c == ',') c++; else break;
        }
    }
    if (!held) { s_reload_armed = 1; return; }          /* 0x8c1038c8 */
    if (s_reload_armed && !s_reloading && !shot_pending) {
        s_reload_armed = 0;
        hero_weapon_reload();
    }
}

static void setup_weapon(void);
void hero_weapon_reset(void)
{
    s_shell_head = s_shell_count = s_shell_pending = 0; /* (1069) */
    quick_select_install();                             /* (806) the D-pad wheel */
    hero_gear_level_reset();                            /* (818) FUN_8c094e6c: goggles off */
    s_equip = 1;
    s_reloading = 0;
    s_reload_armed = 1;
    setup_weapon();
    s_flame = s_flame_len = 0.0f;
}

/* (1737) FUN_8c0caa44, API[241]: with mode 5 or flag (0xbd,3) the possession
 * itself runs the setup 0x8c100c7c -- AFTER API[242] named the character.
 * The port ran it only when the level's placeholder was built, with the
 * character of the level before: Angela came with the Black Guardian, which
 * her model does not have, and aimed with empty hands.
 * HH_POSSESS_WEAPON=0 = alt. */
void hero_weapon_possessed(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_POSSESS_WEAPON"); on = !(e && e[0] == '0'); }
    if (!on || (game_mode_get() != 5 && !asb_cond_flag_query(0xbd, 3))) return;
    s_equip = 1;
    setup_weapon();
}

static void setup_weapon(void)
{
    /* (800) FUN_8c100c7e, 0x8c101eec..0x8c101f70, before the refill: Jack
     * (ctx+0x28 == 0) carrying nothing or Angela's Wp_Gun takes his pistol
     * back -- item 3 (the upgrade) if held, else 2; Angela (ctx+0x28 == 1)
     * takes item 12, Wp_Gun.  Each pick goes through FUN_8c08feb4, so an
     * item not held changes nothing.  Skipped under HH_WEAPON (a test
     * override must stay what it says). */
    if (!getenv("HH_WEAPON")) {
        int w = hero_weapon_current();
        int angela = asb_get_active_character();
        if (!angela && (w == 0 || w == 10))
            hero_weapon_select_item(inventory_count(3) > 0 ? 3 : 2);
        if (angela == 1)
            hero_weapon_select_item(12);
        if (trace()) fprintf(stderr, "[weapon] setup: %s, weapon %d -> %d\n",
                             angela ? "Angela" : "Jack", w, hero_weapon_current());
    }
    hero_weapon_refill_all();                           /* FUN_8c100c7e, 0x8c101f74 */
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

void hero_weapon_show_field(GameObject *hero, int w, int off, int on)
{
    if (!hero || !hero->aob_model || w < 0 || w >= HW_WEAPONS) return;
    for (int f = 0; f < HW_FIELDS; f++)
        if (k_off[f] == off) set_surf(hero->aob_model, w, f, on);
}

void hero_weapon_hide_all(GameObject *hero)
{
    if (hero && hero->aob_model) hide_all(hero->aob_model);
    s_equip = 1;
}

/* (2044) FUN_8c04ad62, player track of an in-engine scene: entering hides every
 * weapon surface without asking for a re-equip (0x8c04aec4..0x8c04aed0), leaving
 * sets ctx+0x1b0 = 1 (0x8c04aed6). */
void hero_weapon_scene(GameObject *hero, int entering)
{
    if (!entering) { s_equip = 1; return; }
    if (hero && hero->aob_model) hide_all(hero->aob_model);
    s_equip = 0;
}

/* (1069) THE SHELL ON THE FLOOR.  The fire executor FUN_8c1000c8, for
 * weapons 1..5 and 10 (0x8c1005a0..0x8c1005dc), queues a sound in a
 * 100-slot ring (0x8c2e2158: due time, +4: index; head G_8c152118, tail
 * G_8c152114, count G_8c152110): the index from the ground material under
 * the hero G_8c2e2154 (0x8c1005e4: 6 -> 4 ShellWood, 7 -> 6 ShellMetal,
 * else 5 ShellConcrete -- group 0, Weapons\Shell*), due = the clock
 * G_8c14a218 + FUN_8c0b6cc4(18, 22), 8 sooner when he crouches (ctx+0x1fc,
 * 0x8c100674..0x8c100684).  The hero tick (0x8c10a8a0..0x8c10a91e) plays
 * at most one a frame, at 0.2, once its time has come.  HH_SHELL_SOUND=0
 * = alt. */

static int shell_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_SHELL_SOUND"); on = !(e && e[0] == '0'); }
    return on;
}

static void shell_tick(GameObject *hero, float g)
{
    static const char *const k_name[3] = { "Weapons\\ShellWood", "Weapons\\ShellConcrete", "Weapons\\ShellMetal" };
    s_shell_clock += g;
    for (; s_shell_pending > 0; s_shell_pending--) {
        if (s_shell_count >= SHELL_RING) { s_shell_pending = 0; break; }
        unsigned mat = hero_ground_material(hero, hero->phys_ground_material & 0xfu) & 0xfu;
        int snd = mat == 6 ? 0 : mat == 7 ? 2 : 1;
        float due = s_shell_clock + (float)dc_rand_range(18, 22);
        if (hero_crouch_active()) due -= 8.0f;
        int at = (s_shell_head + s_shell_count) % SHELL_RING;
        s_shell[at].due = due; s_shell[at].snd = snd;
        s_shell_count++;
    }
    if (s_shell_count > 0 && s_shell_clock >= s_shell[s_shell_head].due) {
        int snd = s_shell[s_shell_head].snd;
        s_shell_head = (s_shell_head + 1) % SHELL_RING;
        s_shell_count--;
        int h = pos_audio_emitter_start(k_name[snd], hero->pos[0], hero->pos[1], hero->pos[2],
                                        300.0f, 2000.0f, 0.2f, 0, 1);   /* (1978) ctx+0x3b0/+0x3b4, 0x8c112536 */
        if (getenv("HH_SHELL_TRACE"))
            fprintf(stderr, "[shell] %s bei Takt %.0f -> %s\n", k_name[snd], s_shell_clock,
                    h >= 0 ? "spielt" : "kein Klang im Archiv");
    }
}

void hero_weapon_shot(void)
{
    int w = hero_weapon_current();
    if (w == 0 || (w >= 7 && w <= 9)) return;
    if (shell_on() && ((w >= 1 && w <= 5) || w == 10)) s_shell_pending++;   /* (1069) */
    s_flame = s_flame_len = 2.0f;                       /* 0x8c10089a */
    if (w == 3 && s_charge_snd >= 0) {                  /* 0x8c1009c2: FUN_8c0d4b9c(ctx+0x3c4) */
        pos_audio_emitter_stop(s_charge_snd);
        s_charge_snd = -1;
    }
    mag_init();
    if (s_mag[w] > 0) s_mag[w]--;                       /* 0x8c1006de */
    int size = hero_weapon_magazine_size(w);
    if (size > 0 && !free_ammo()) inventory_remove(ammo_id(), 1);
}

/* (1771) The list ctx+0x1b4/+0x1b8, filled when a weapon is drawn
 * (0x8c1023d0..0x8c102572): weapons 1..5 and 10 have two, the launcher only
 * the muzzle, 7/8/9 none; one name missing on the model empties the list.
 * The NeuroStunner's row really names the Black Guardian's shell.
 * FUN_8c0cace2 leaves a running emitter alone.  HH_HERO_SHOT_FX=0 = alt. */
void hero_weapon_shot_fx(int slot, const GameObject *hero)
{
    static const char *const k[HW_WEAPONS][2] = {
        { NULL }, { "Wp_BlackGuardian_P", "Wp_BlackGuardian_Shell_P" }, { "Wp_BlackGuardian_P", "Wp_BlackGuardian_Shell_P" },
        { "Wp_NeuroStunner_P", "Wp_BlackGuardian_Shell_P" }, { "Wp_Mp5_P", "Wp_Mp5_Shell_P" },
        { "Wp_Spas_P", "Wp_Spas_Shell_P" }, { "Wp_MissileLauncher_P" }, { NULL }, { NULL }, { NULL },
        { "Wp_Gun_P", "Wp_Gun_Shell_P" } };
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_SHOT_FX"); on = !(e && e[0] == '0'); }
    int w = hero_weapon_current();
    if (!on || !hero || !hero->aob_model || w < 0 || w >= HW_WEAPONS) return;
    float m[12];
    for (int i = 0; i < 2 && k[w][i]; i++)
        if (!aob_emitter_world(hero->aob_model, k[w][i], m)) return;
    for (int i = 0; i < 2 && k[w][i]; i++) {
        int ok = asb_emitter_named(slot, k[w][i], 1);
        if (trace()) fprintf(stderr, "[weapon] Emitter %s %s\n", k[w][i], ok ? "laeuft" : "nicht gestartet");
    }
}

/* (803) FUN_8c1000c8's shot sounds, per weapon (0x8c10082a switch):
 * FUN_8c0d5204(emitter[ctx+0x398], cache[group], 0, ...) on the hero's
 * rotating emitters (3000..10000, see hero_aim_pose.c), gain 1.0 (flag
 * bit 0 clear).  The pistols and the Spas pass flag 2 with a random
 * -30..30 (FUN_8c0b6cc4, 0x8c100816) for instance +0x3a -- (820) the
 * PITCH field: flag 2 makes FUN_8c0d5204 take this value instead of the
 * .SEQ step's own pitch (step byte 6, +1..+3 in the 92 files).  The unit
 * is the cent (1934): the engine writes 1200 * log2 and the Doppler shift +-1200
 * into the same sum.  Pistols (1/2), silenced (10), Spas.  The Mp5 adds Mp5_Shot_Mec
 * through FUN_8c0d6462 (slot 1, gain 1.0, 200..1500).  The NeuroStunner
 * first stops its charge loop (FUN_8c0d4b9c(ctx+0x3c4)). */
int hero_weapon_shot_sound(const float pos[3])
{
    static const char *const k[HW_WEAPONS] = {
        NULL, "Weapons\\Phat4_Shot", "Weapons\\Phat4_Shot", "Weapons\\NeuroStunner_Shot",
        "Weapons\\Mp5_Shot", "Weapons\\ShotGunShot", "Weapons\\MissileLauncherFire",
        NULL, NULL, NULL, "Weapons\\GunSilenced_Shot" };
    int w = hero_weapon_current();
    /* (1164) FUN_8c1000c8's rumble, same switch (0x8c10082a): pistols,
     * silenced and NeuroStunner 5/1, Mp5 3/1, Spas and launcher 7/2. */
    {
        static const signed char rp[HW_WEAPONS] = { 0, 5, 5, 5, 3, 7, 7, 0, 0, 0, 5 };
        static const signed char rd[HW_WEAPONS] = { 0, 1, 1, 1, 1, 2, 2, 0, 0, 0, 1 };
        if (w >= 0 && w < HW_WEAPONS && rp[w]) rumble_request(rp[w], rd[w]);
    }
    if (!k[w]) return -1;
    int h = pos_audio_emitter_start(k[w], pos[0], pos[1], pos[2], 3000.0f, 10000.0f, 1.0f, 0, 1);
    int pit = 0;
    if (h >= 0 && (w == 1 || w == 2 || w == 5 || w == 10)) {
        pit = dc_rand_range(-30, 30);                    /* FUN_8c0b6cc4(-30, 30); (1211) was -30..29 */
        pos_audio_emitter_set_pitch(h, powf(2.0f, (float)pit / 1200.0f));
    }
    if (w == 4)
        pos_audio_emitter_start("Weapons\\Mp5_Shot_Mec", pos[0], pos[1], pos[2], 200.0f, 1500.0f, 1.0f, 0, 1);
    if (trace()) fprintf(stderr, "[weapon] shot sound %d: %s%s -> source %d, pitch %+d (Bild %u)\n", w, k[w],
                         w == 4 ? " + Mp5_Shot_Mec" : "", h, pit, (unsigned)kmyGetFrameCount());
    return h;
}

/* (804) the NeuroStunner's charge -- see hero_weapon.h */

int hero_weapon_fire_held(void) { return s_fire_held; }   /* (1004) */

void hero_weapon_note_fire_held(int held)
{
    static int mode = -1; static float t = 0.0f;
    if (mode < 0) { const char *e = getenv("HH_CHARGE_TEST"); mode = e ? atoi(e) : 0; }
    if (mode > 0) {                         /* hold for `mode` frames, release 15 */
        t += 1.0f;
        held = fmodf(t, (float)(mode + 15) * 2.0f) < (float)mode * 2.0f;   /* calls at 60 Hz */
    }
    s_fire_held = held;
}

static void charge_lights(GameObject *hero, int on)
{
    if (s_lights == on) return;
    s_lights = on;
    hero_weapon_show_field(hero, 3, 0x1c, on);
    hero_weapon_show_field(hero, 3, 0x20, on);
    hero_weapon_show_field(hero, 3, 0x24, on);
}

void hero_weapon_charge_stop(GameObject *hero)
{
    if (s_charge_snd >= 0) pos_audio_emitter_stop(s_charge_snd);   /* FUN_8c0d4b9c(ctx+0x3c4) */
    s_charge_snd = -1;
    if (hero) charge_lights(hero, 0);
    s_charge = 0.0f;
}

int hero_weapon_charge_tick(GameObject *hero, int aim_ok, float g)
{
    if (hero_weapon_current() != 3) { if (s_charge > 0.0f || s_lights) hero_weapon_charge_stop(hero); return 0; }
    if (!hero) return 0;
    const float *p = hero->pos;
    float before = s_charge;
    if (s_charge < 30.0f) {                                         /* 0x8c105ca4 */
        if (!s_fire_held) { hero_weapon_charge_stop(hero); return 0; }   /* 0x8c1060c0 */
        if (s_charge == 0.0f) {                                     /* 0x8c105f8e */
            if (s_charge_snd >= 0) pos_audio_emitter_stop(s_charge_snd);
            s_charge_snd = pos_audio_emitter_start("Weapons\\NeuroStunner_Charge", p[0], p[1], p[2],
                                                   3000.0f, 10000.0f, 1.0f, 0, 1);
            if (trace()) fprintf(stderr, "[weapon] charge: NeuroStunner_Charge -> source %d\n", s_charge_snd);
        }
        s_charge += g;
        if (s_charge > 30.0f) s_charge = 30.0f;
        charge_lights(hero, 1);                 /* 255 * charge / 30 -- binary in the port */
        return 0;
    }
    /* charged: kept while aiming (0x8c105cac..0x8c105cec) */
    if (!aim_ok || s_reloading) { hero_weapon_charge_stop(hero); return 0; }   /* 0x8c105d22 */
    if (before <= 30.0f) {
        int h = pos_audio_emitter_start("Weapons\\NeuroStunner_ChargeEnd", p[0], p[1], p[2],
                                        3000.0f, 10000.0f, 0.3f, 0, 1);
        if (trace()) fprintf(stderr, "[weapon] charge: full, NeuroStunner_ChargeEnd -> source %d\n", h);
    }
    if (before < 36.0f && before + g >= 36.0f) {                    /* 0x8c105e6a */
        if (s_charge_snd >= 0) pos_audio_emitter_stop(s_charge_snd);
        s_charge_snd = pos_audio_emitter_start("Weapons\\NeuroStunner_Charged_Loop", p[0], p[1], p[2],
                                               3000.0f, 10000.0f, 0.3f, 1, 1);
        if (trace()) fprintf(stderr, "[weapon] charge: NeuroStunner_Charged_Loop -> source %d\n", s_charge_snd);
    }
    if (s_charge <= 36.0f) s_charge += g;
    if (!s_fire_held) {                                             /* 0x8c105f1c: key 2 let go */
        s_charge = 0.0f;                                            /* the lights stay until the shot */
        if (trace()) fprintf(stderr, "[weapon] charge: released -> shot\n");
        return 1;                                                   /* ctx+0x128 = 1 */
    }
    return 0;
}

/* FUN_8c1022c8 with ctx+0x1b0 set: hide all, then show the current
 * weapon's own surfaces (the flame stays off). */
static void equip_now(AOBModel *m)
{
    int w = hero_weapon_current();
    s_equip = 0;
    hide_all(m);
    if ((w >= 1 && w <= 5) || w == 10) { set_surf(m, w, 0, 1); set_surf(m, w, 4, 1); }
    if (w == 3) s_lights = 1;   /* (806) +0x1c = WP_NeuroCharge_01 is on: the charge's
                                 * idle branch (0x8c1060c0) puts it out next frame */
    else if (w >= 6 && w <= 9)           set_surf(m, w, 0, 1);
    if (trace()) fprintf(stderr, "[weapon] equip %d: %s%s%s\n", w,
                         k_surf[w][0][0] ? k_surf[w][0] : "(nothing)",
                         k_surf[w][4][0] ? " + " : "", k_surf[w][4]);
}

/* (1644) FUN_8c087354, the pause menu's hero preview, on foot: FUN_8c101f9c,
 * G_8c2e1bc4 = 1, FUN_8c1022c8 -- re-equipped at once, before the pose. */
void hero_weapon_reequip_now(GameObject *hero)
{
    if (hero && hero->aob_model) equip_now(hero->aob_model);
}

void hero_weapon_tick(GameObject *hero, float g)
{
    if (!hero || !hero->aob_model) return;
    AOBModel *m = hero->aob_model;
    {   /* (1188) HH_HERO_BONE_DUMP=<frame>: object matrix and, per bone slot,
         * the node's world matrix -- the port side of the Flycast read in
         * jack_bones.py (obj+0x180) */
        static long at = -2; static long fr = 0;
        if (at == -2) { const char *e = getenv("HH_HERO_BONE_DUMP"); at = e ? atol(e) : -1; }
        if (at >= 0 && ++fr == at) {
            fprintf(stderr, "[bone] Held Lage (%.1f, %.1f, %.1f) Gier %.3f\n", hero->pos[0], hero->pos[1], hero->pos[2], hero->rot[1]);
            if (hero->anim && hero->anim_clip >= 0 && hero->anim_clip < hero->anim->clip_count)
                fprintf(stderr, "[bone] Clip %d '%s' Zeit %.3f Mischung %.2f (von %d)\n", hero->anim_clip,
                        hero->anim->clips[hero->anim_clip].name, hero->anim_time, hero->blend_alpha, hero->blend_prev_clip),
                fprintf(stderr, "[bone] Clip-Bilder %d fps %d HGT_[0] %.1f\n", hero->anim->clips[hero->anim_clip].frame_count, hero->anim->clips[hero->anim_clip].fps, hero->anim->clips[hero->anim_clip].height_track ? hero->anim->clips[hero->anim_clip].height_track[0] : -1.0f);
            for (int sl = 0; sl < AOB_MAX_BONE_SLOTS; sl++) {
                int ni = m->slot_to_node[sl];
                if (ni < 0 || ni >= m->node_count) continue;
                const float *w = m->nodes[ni].world_matrix;
                fprintf(stderr, "[bone] Platz %2d %-20s", sl, m->nodes[ni].name);
                for (int k = 0; k < 12; k++) fprintf(stderr, " %8.3f", w[k]);
                fprintf(stderr, "\n");
            }
        }
    }
    {   /* (1173) HH_HERO_SURF_DUMP=<frame>: Jack's surfaces, node name, texture, visible */
        static long at = -2; static long fr = 0;
        if (at == -2) { const char *e = getenv("HH_HERO_SURF_DUMP"); at = e ? atol(e) : -1; }
        if (at >= 0 && ++fr == at) {
            fprintf(stderr, "[hero] Waffe %d, Flaechen:\n", s_weapon);
            for (int si = 0; si < m->surface_count; si++) {
                int ni = m->surf_obj_node[si];
                int nz = 0, nn = 0;
                for (int c = m->surf_idx_start[si]; c < m->surf_idx_start[si] + m->surf_idx_count[si]; c++) {
                    int vi = m->indices[c]; if (vi < 0 || vi >= m->vertex_count) continue;
                    nn++; if (m->vert_normals[vi][0] == 0.0f && m->vert_normals[vi][1] == 0.0f && m->vert_normals[vi][2] == 0.0f) nz++;
                }
                fprintf(stderr, "[hero]   %2d %-28s %-24s %s  Ecken ohne Normale %d/%d\n", si, (ni >= 0 && ni < m->node_count) ? m->nodes[ni].name : "-",
                        m->surf_texture[si], m->surf_visible[si] ? "sichtbar" : "aus", nz, nn);
            }
        }
    }
    player_hp_armour_tick(g);                           /* (807) the hero tick, 0x8c1036e2 */
    hero_gear_tick(hero);                               /* (818) the glasses, 0x8c1031ba */
    {   /* (1182) HH_HERO_SURF_HIDE=<i>,<j>,...: keep those surfaces off (a probe; after the glasses, which rewrite All_Head) */
        static int nh = -1, hide[16];
        if (nh < 0) { nh = 0; const char *e = getenv("HH_HERO_SURF_HIDE");
            while (e && *e && nh < 16) { hide[nh++] = atoi(e); e = strchr(e, ','); if (e) e++; } }
        for (int k = 0; k < nh; k++) if (hide[k] >= 0 && hide[k] < m->surface_count) m->surf_visible[hide[k]] = 0;
    }
    /* (805) FUN_8c1022c8's head, every frame (0x8c1022ce..0x8c10238e):
     *   Jack (ctx+0x28 == 0) holding item 3, the upgraded BlackGuardian:
     *     FUN_8c08f460(2, -1) drops the plain one, and weapon 1 becomes
     *     FUN_8c08feb4(3) -- the upgrade replaces the pistol;
     *   weapons 7/8/9 (the thrown/placed ones) whose item (clip row +0x18 =
     *     0x8c152140 + w*0x1c) has run out fall back: Jack to item 2 if held,
     *     else 3; Angela to 12.  While items are left FUN_8c1020b4(ctx, w)
     *     re-marks the same weapon every frame (a no-op re-equip, skipped).
     * Not under HH_WEAPON (a test override stays). */
    if (!getenv("HH_WEAPON")) {
        int angela = asb_get_active_character();
        int w0 = hero_weapon_current();
        if (!angela && inventory_count(3) > 0) {
            if (inventory_count(2) > 0) {
                inventory_remove(2, -1);
                if (trace()) fprintf(stderr, "[weapon] upgrade held: item 2 dropped\n");
            }
            if (w0 == 1) hero_weapon_select_item(3);
        }
        if (w0 >= 7 && w0 <= 9 && inventory_count(k_item[w0]) <= 0) {
            if (!angela) hero_weapon_select_item(inventory_count(2) > 0 ? 2 : 3);
            else         hero_weapon_select_item(12);
            if (trace()) fprintf(stderr, "[weapon] weapon %d used up -> %d\n", w0, hero_weapon_current());
        }
    }
    int w = hero_weapon_current();
    if (s_equip) equip_now(m);                          /* FUN_8c1022c8 */
    /* 0x8c10aa9e: the flame at 255 * left / total */
    int on = s_flame_len > 0.0f && s_flame > 0.0f;
    set_surf(m, w, 3, on);
    if (s_flame > 0.0f) { s_flame -= g; if (s_flame <= 0.0f) { s_flame = 0.0f; s_flame_len = 0.0f; } }
    if (shell_on()) shell_tick(hero, g);                /* (1069) the shell on the floor */
}
