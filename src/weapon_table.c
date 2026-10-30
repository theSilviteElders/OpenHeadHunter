/* weapon_table.c -- (720) the ROM's two weapon tables, verbatim.
 * See weapon_table.h for the addresses and what the fields mean. */
#include "hero_crouch.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "weapon_table.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 0x8c152124, 11 x 28 bytes */
static const WeaponClips k_clips[] = {
    {   0, 0x00000000,  0,  0,  0,  0, 73 },
    {  -1, 0x0200fff6, 55, 56, 57, 58, 59 },
    {   2, 0x0200fff0, 55, 56, 57, 58, 59 },
    {   3, 0x00010001, 55, 56, 57, 58, 59 },
    {   4, 0x0001001e, 60, 61, 62, 63, 72 },
    {   9, 0x00000008, 64, 65, 66, 67, 72 },
    {   8, 0x00000001, 68, 69, 70, 71, 72 },
    {   5, 0x00000000,  0,  0,  0,  0, 73 },
    {   7, 0x0000ffff,  0,  0,  0,  0, 73 },
    {   1, 0x00000000,  0,  0,  0,  0, 73 },
    {   6, 0x0100fff0, 55, 56, 57, 58, 59 },
};

/* 0x8c15225c, 5 x 0x48 bytes */
static const WeaponDesc k_desc[] = {
    { 0x00000101, 0, 10.0f, 1.0f, 0.15f, 210.0f, 13000.0f, 0.0f, 0.0f, 5000.0f, 5, 79 },
    { 0x02000101, 0, 10.0f, 0.5f, 0.15f, 500.0f, 13000.0f, 0.0f, 0.0f, 500.0f, 5, 80 },
    { 0x00000101, 0, 10.0f, 1.0f, 0.15f, 400.0f, 13000.0f, 0.0f, 0.0f, 5000.0f, 5, 82 },
    { 0x00010001, 0, 15.0f, -10.0f, 1.0f, 100.0f, 13000.0f, 0.0f, 0.0f, 5000.0f, 5, 81 },
    { 0x03010001, 2, 100.0f, -1.0f, 1.0f, 20.0f, 13000.0f, 100.0f, 300.0f, 2500.0f, 30, 83 },
};

/* Jack's clip names by index (JACK.AAD's own order -- the indices in the
 * table are into the MODEL's clip list, so these names hold for the hero
 * only). */
static const char *k_name[] = {
    [0]  = "STAND",
    [55] = "GUN_RELOAD",  [56] = "GUN_FIRE_HIGH",  [57] = "GUN_FIRE_MID",  [58] = "GUN_FIRE_LOW",  [59] = "GUN_WIGGLE",
    [60] = "MP5_RELOAD",  [61] = "MP5_FIRE_HIGH",  [62] = "MP5_FIRE_MID",  [63] = "MP5_FIRE_LOW",
    [64] = "SPAS_RELOAD", [65] = "SPAS_FIRE_HIGH", [66] = "SPAS_FIRE_MID", [67] = "SPAS_FIRE_LOW",
    [68] = "ML_RELOAD",   [69] = "ML_FIRE_HIGH",   [70] = "ML_FIRE_MID",   [71] = "ML_FIRE_LOW",
    [72] = "HW_WIGGLE",   [73] = "GRENADE_WIGGLE",
};


/* (732) siehe weapon_table.h. */
int weapon_is_heavy(int w) { return w == 4 || w == 5 || w == 6; }

/* Die sechzehn Clips, die ueberhaupt eine `_HW`-Fassung haben -- genau so
 * viele Plaetze schreibt `FUN_8c102100` um, und genau so viele `*_HW.AOA`
 * liegen in `assets/HERO/OBJECT/JACK/`.  Es sind ausschliesslich Steh-,
 * Geh- und Deckungsclips; die FEUERclips haben keine (MP5_FIRE_MID_HW gibt
 * es nicht -- die MP5 ist bereits die schwere Waffe).  Der erste Anlauf
 * haengte `_HW` an alles und erfand damit Dateinamen; der Selbsttest hat
 * es gezeigt. */
static const char *const k_hw_pairs[] = {
    "CROUCH", "CROUCH_STAND", "CROUCH_STAND_ROTATE", "CROUCH_STAND_WALL",
    "CROUCH_WALK", "CROUCH_WALL", "RUN", "STAND", "STAND_WALL",
    "STRAFE_LEFT_WALL", "STRAFE_RIGHT_WALL", "WALK",
    "WALK_STAIRS_DOWN", "WALK_STAIRS_DOWN_AIR",
    "WALK_STAIRS_UP", "WALK_STAIRS_UP_AIR",
};

int weapon_clip_has_hw(const char *base)
{
    if (!base) return 0;
    for (unsigned i = 0; i < sizeof k_hw_pairs / sizeof k_hw_pairs[0]; i++)
        if (strcasecmp(base, k_hw_pairs[i]) == 0) return 1;
    return 0;
}

const char *weapon_clip_variant(const char *base, int w, char *out, int out_size)
{
    if (!base || !out || out_size <= 0) return base;
    if (weapon_is_heavy(w) && weapon_clip_has_hw(base))
        snprintf(out, (size_t)out_size, "%s_HW", base);
    else
        snprintf(out, (size_t)out_size, "%s", base);
    return out;
}

void weapon_table_selftest(void)
{
    fprintf(stderr, "[weapon] die elf Zeilen von 0x8c152124:\n");
    for (int w = 0; w < weapon_clip_count(); w++) {
        const WeaponClips *c = weapon_clips(w);
        const char *wig = (c->wiggle > 0 && c->wiggle < (int)(sizeof k_name / sizeof k_name[0]))
                        ? k_name[c->wiggle] : "(kein)";
        char b1[64], b2[64];
        const char *fire = weapon_fire_clip(w, 0.0f);
        fprintf(stderr, "  Typ %2d: id %3d  Wackelclip %2d = %-16s schwer %d  Feuerclip %-14s "
                        "Stehclip %s\n",
                w, c->id, c->wiggle, wig, weapon_is_heavy(w),
                fire ? weapon_clip_variant(fire, w, b1, sizeof b1) : "(keiner)",
                weapon_clip_variant("STAND", w, b2, sizeof b2));
    }
}

int weapon_clip_count(void) { return (int)(sizeof k_clips / sizeof k_clips[0]); }
int weapon_desc_count(void) { return (int)(sizeof k_desc  / sizeof k_desc[0]); }

const WeaponClips *weapon_clips(int w)
{
    return (w >= 0 && w < weapon_clip_count()) ? &k_clips[w] : NULL;
}

const WeaponDesc *weapon_desc(int w)
{
    return (w >= 0 && w < weapon_desc_count()) ? &k_desc[w] : NULL;
}

/* 0x8c10f664: ctx+0x220 = -ctx+0x23c * 1.637, i.e. the aim pitch over 35
 * degrees, negated -- aiming up is negative and picks FIRE_HIGH. */
float weapon_aim_height(float pitch)
{
    float v = -pitch * 1.6370223f;
    if (v >  1.0f) v =  1.0f;
    if (v < -1.0f) v = -1.0f;
    return v;
}

const char *weapon_fire_clip(int w, float aim)
{
    const WeaponClips *c = weapon_clips(w);
    if (!c) return NULL;
    int idx = c->fire_mid;
    /* the DC blends mid with high/low by |aim|; this port switches, so it
     * takes the sibling from half weight on */
    if (aim <= -0.5f)     idx = c->fire_high;
    else if (aim >= 0.5f) idx = c->fire_low;
    if (idx <= 0 || idx >= (int)(sizeof k_name / sizeof k_name[0])) return NULL;
    return k_name[idx];
}

const char *weapon_wiggle_clip(int w)
{
    const WeaponClips *c = weapon_clips(w);
    if (!c || c->wiggle <= 0 || c->wiggle >= (int)(sizeof k_name / sizeof k_name[0])) return NULL;
    return k_name[c->wiggle];
}

/* FUN_8c0fffbe with FUN_8c0fed88's clamped inverse lerp inlined. */
float weapon_aim_assist_radius(float d)
{
    float lo, hi, a, b;
    if (d >= 2000.0f)      return 130.0f;
    else if (d >= 1000.0f) { lo = 1000.0f; hi = 2000.0f; a =  80.0f; b = 130.0f; }
    else if (d >=  500.0f) { lo =  500.0f; hi = 1000.0f; a =  60.0f; b =  80.0f; }
    else                   { lo =    0.0f; hi =  500.0f; a =   0.0f; b =  40.0f; }
    float t = (d > lo) ? ((d < hi) ? (d - lo) / (hi - lo) : 1.0f) : 0.0f;
    return a + t * (b - a);
}

float weapon_dev_scale(int w)
{
    const WeaponDesc *d = weapon_desc(w);
    return d ? fabsf(d->dev_scale) : 1.0f;
}

float weapon_shot_spoil(int w)
{
    const WeaponDesc *d = weapon_desc(w);
    return d ? d->shot_spoil : 0.15f;
}

/* FUN_8c0ff514: the target ctx+0x114 ramps towards */
float weapon_steady_target(float move)
{
    if (hero_crouch_active()) return 1.0f;   /* (1006) FUN_8c0ff514: ctx+0x1fc -> 1.0 */
    if (move < 0.0f) move = 0.0f;
    if (move > 1.0f) move = 1.0f;
    return 0.9f + move * (0.75f - 0.9f);
}

/* 0x8c100364: the deviation radius in world units at that distance */
float weapon_shot_deviation(float d, float steady, int w)
{
    float r = weapon_aim_assist_radius(d) * (1.0f - 0.7f * steady) * weapon_dev_scale(w);
    return r > 0.0f ? r : 0.0f;
}
