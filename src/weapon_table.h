/* weapon_table.h -- (720) the hero's weapon tables in the ROM.
 *
 * Ground truth, read out of 1ST_READ.BIN:
 *
 *   0x8c152124  11 records of 28 bytes, indexed by the hero's weapon
 *   ctx+0x1ac: +0 an id (-1..9, one per record), +4 flags, then FIVE
 *   CLIP INDICES into the model's own clip list -- +8 reload, +12 fire
 *   high, +16 fire mid, +20 fire low, +24 wiggle.  For Jack (JACK.AAD)
 *   they resolve to GUN_/MP5_/SPAS_/ML_ RELOAD, FIRE_HIGH, FIRE_MID,
 *   FIRE_LOW and GUN_WIGGLE / HW_WIGGLE / GRENADE_WIGGLE.
 *
 *   0x8c15225c  5 records of 0x48 bytes, indexed by ctx+0x1f8: +0 flags,
 *   +4 the projectile type, +8 damage (10/10/10/15/100), +0x14 a count
 *   (210/500/400/100/20 -- the ammo capacities), +0x18 the range 13000
 *   for all five, +0x1c/+0x20 a blast pair (only the launcher: 100/300),
 *   +0x24 (5000/500/5000/5000/2500), +0x3c a frame count (5/5/5/5/30)
 *   and +0x40 a sound event (79..83).  +0x0c, +0x10, +0x2c, +0x30, +0x38
 *   are read by the fire executor FUN_8c1000c8 but not yet named here.
 *
 *   FUN_8c1000c8 is that executor: it plays the FIRE_MID clip
 *   (record+16) and parks its frame count in ctx+0x124, counts the fire
 *   frame ctx+0x118 up and decrements the weapon's ammo in the RAM copy
 *   of the descriptor table.
 *
 *   FUN_8c10fc30, the pose assembler, lays the weapon clip OVER the
 *   locomotion pose: FIRE_MID at frame ctx+0x118 always, and blended
 *   into it either FIRE_HIGH (when ctx+0x220 < 0) or FIRE_LOW (when it
 *   is > 0) with the weight |ctx+0x220|, plus WIGGLE, plus RELOAD at its
 *   own frame counter ctx+0x134 with a fade of 3 frames in and 7 out.
 *   THE AIM HEIGHT IS ctx+0x220 = -1.637 * ctx+0x23c (0x8c10f664), i.e.
 *   the aim pitch divided by 35 degrees and negated: aiming up gives a
 *   negative value and therefore FIRE_HIGH.
 *
 *   That also retracts (717)'s guess that FUN_8c10fc30 holds the 18
 *   STRAIGHT/FORWARD x TURN x LEAN poses -- what it assembles is the
 *   WEAPON layer.
 *
 * Port: the two tables as data, the aim-height rule, and the clip names
 * for Jack.  The port switches clips instead of layering them, so it
 * takes the high/low clip from half weight on (see weapon_fire_clip). */
#ifndef WEAPON_TABLE_H
#define WEAPON_TABLE_H

typedef struct {
    int          id;            /* +0 */
    unsigned     flags;         /* +4 */
    short        reload, fire_high, fire_mid, fire_low, wiggle;   /* +8 .. +24 */
} WeaponClips;

typedef struct {
    unsigned flags;             /* +0x00 */
    int      projectile;        /* +0x04 */
    float    damage;            /* +0x08 */
    float    dev_scale;         /* +0x0c -- (724) Streuungsfaktor */
    float    shot_spoil;        /* +0x10 -- (725) Ruheabzug je Schuss */
    float    ammo_max;          /* +0x14 -- 210/500/400/100/20, je Waffe */
    float    range;             /* +0x18 */
    float    blast_inner, blast_outer;  /* +0x1c, +0x20 */
    /* +0x24 -- (729) TOTE DATEN. 5000/500/5000/5000/2500, genau die
     * Laermradien des DC; nur liest sie niemand. Genau vier Stellen
     * materialisieren 0x8c15225c: FUN_8c1000c8 (0x8c1000fc), 0x8c102f3c
     * und 0x8c1030de (beide nur +0x40, die Klangnummer, an FUN_8c08f608)
     * und FUN_8c10e0c0 (0x8c10e37e, nur +0x14). Der Laermradius kommt in
     * FUN_8c1000c8 fest aus dem WAFFENTYP ctx+0x1ac (500 bei Typ 10,
     * sonst 2500, Typ 3/7/8/9 gar nicht) -- siehe (228)/(234).
     * +0x28 traegt in allen fuenf Zeilen denselben Zeiger auf die
     * Zeichenkette "LightMap" (0x8c140cbc): die projizierte Leuchte des
     * Schusses, vgl. (533)s glow_pool. */
    float    noise_radius_dead; /* +0x24 */
    int      period_frames;     /* +0x3c */
    int      sound;             /* +0x40 -- (797) NOT a sound: the AMMO item id
                                 * 0x4f..0x53 the pooled categories; FUN_8c102ef8
                                 * and FUN_8c1000c8 count it with FUN_8c08f608 /
                                 * spend it with FUN_8c08f460 */
} WeaponDesc;

/* (732) Die SCHWEREN Waffen: `FUN_8c102100` (der Clip-Tauscher, gerufen
 * aus `FUN_8c1022c8`, wenn ctx+0x1b0 gesetzt ist) fragt ctx+0x1ac gegen
 * genau **4, 5 und 6** ab und waehlt damit zwischen zwei RAM-Zeigerpaaren:
 * es ueberschreibt 16 Clipplaetze des Objekts (0, 2, 4, 6, 8, 10, 12,
 * 0x12..0x22, Tabellen ab 0x8c2e2478) und die vier Wandposen 2/4/6/8 der
 * Posenliste (Tabellen ab 0x8c2e25c4) mit der normalen oder der `_HW`-
 * Fassung.  Das erklaert, warum (727) die `*HW`-Zwillinge auf den
 * Posenplaetzen 3/5/7/9 nirgends GELESEN fand: sie werden nicht indiziert,
 * sondern EINGESETZT -- und `JACK.AAD` listet die Clips deshalb paarweise
 * (STAND / STAND_HW / STAND_WALL / STAND_WALL_HW / WALK / WALK_HW ...).
 * Gegenprobe in der Tabelle selbst: genau die Zeilen 4, 5 und 6 (Mp5,
 * Spas, MissileLauncher) tragen als Wackelclip **72 = HW_WIGGLE**, alle
 * anderen 73 = GRENADE_WIGGLE. */
int  weapon_is_heavy(int weapon);

/* Hat dieser Clip ueberhaupt eine `_HW`-Fassung?  Sechzehn haben eine --
 * genau so viele Plaetze schreibt FUN_8c102100 um, und genau so viele
 * `*_HW.AOA` liegen im Assetbaum.  Die Feuerclips gehoeren NICHT dazu. */
int  weapon_clip_has_hw(const char *base);

/* Der Clipname in der Fassung, die zur Waffe passt: haengt `_HW` an, wenn
 * die Waffe schwer ist UND der Clip eine solche Fassung hat.  Schreibt
 * nach `out` und gibt `out` zurueck. */
const char *weapon_clip_variant(const char *base, int weapon, char *out, int out_size);

/* HH_WEAPON_TEST=1: die elf Zeilen mit Wackelclip und Schwerkennung. */
void weapon_table_selftest(void);

int  weapon_clip_count(void);                    /* 11 */
int  weapon_desc_count(void);                    /* 5 */
const WeaponClips *weapon_clips(int weapon);     /* NULL outside the table */
const WeaponDesc  *weapon_desc(int weapon);

/* ctx+0x220 from an aim pitch in radians (positive = up), clamped -1..1 */
float weapon_aim_height(float pitch);

/* The fire clip for Jack: "GUN_FIRE_MID" and its high/low siblings.
 * aim = weapon_aim_height(); NULL when the weapon has no clips. */
const char *weapon_fire_clip(int weapon, float aim);
/* (1119) the row's wiggle clip (+24): GUN_WIGGLE / HW_WIGGLE / GRENADE_WIGGLE;
 * NULL when the weapon has none */
const char *weapon_wiggle_clip(int weapon);

/* (724) FUN_8c0fffbe: the aim-assist radius the DC allows at a given
 * distance between the shooter and the target -- a piecewise ramp with
 * the breakpoints 500, 1000 and 2000 (the distance itself comes from
 * FUN_8c011526, the interpolation from FUN_8c0fed88, a clamped inverse
 * lerp):
 *
 *     0 .. 500     0 -> 40
 *     500 .. 1000  60 -> 80      (a step from 40 to 60 at 500)
 *     1000 .. 2000 80 -> 130
 *     from 2000    130
 *
 * The fire executor FUN_8c1000c8 calls it with the hero's aim point and
 * the lock-on target's, and compares the result against the weapon
 * descriptor's +0x0c -- what exactly that comparison decides is not read
 * yet, so this port only uses the radius to PREFER a target, never to
 * reject one. */
float weapon_aim_assist_radius(float distance);

/* (725) The DC's whole aim model, read out of FUN_8c1000c8 at 0x8c100364:
 *
 *     deviation = ramp(distance) * (1 - 0.7 * ctx+0x114) * |desc+0x0c|
 *
 * ctx+0x114 is the hero's STEADINESS, 0..1.  FUN_8c0ff514 ramps it every
 * frame towards 0.9 - 0.15 * movement (FUN_8c0fedd6 is a plain lerp
 * between 0.9 standing and 0.75 at full tempo; CROUCHING -- ctx+0x1fc,
 * named in (727) -- forces 1), at
 * 1/(fps/2) per frame -- one second at 30 Hz -- and every shot takes
 * desc+0x10 * G off it again (FUN_8c0ff4dc, clamped at 0).  So the same
 * weapon shoots tighter when Jack stands still and opens up during a
 * burst.  desc+0x0c scales it per weapon: 1 for the pistol, 0.5 for the
 * MP5 (tighter), 10 for the shotgun -- its sign is used somewhere else
 * and is not modelled here.  desc+0x10 is 0.15 for the three light
 * weapons and 1.0 for the heavy ones. */
float weapon_dev_scale(int weapon);       /* |desc+0x0c| */
float weapon_shot_spoil(int weapon);      /*  desc+0x10 */
float weapon_steady_target(float move);   /* 0.9 - 0.15 * move */
float weapon_shot_deviation(float distance, float steady, int weapon);

#endif
