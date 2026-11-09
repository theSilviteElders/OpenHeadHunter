/* fake_soldier.c -- siehe fake_soldier.h fuer die Grundwahrheit. */

#include "fake_soldier.h"
#include "dc_rng.h"   /* (1211) */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

typedef struct {
    int   used;
    int   f94;         /* +0x94 -- Zielzaehler */
    float pos[3];      /* +0x00 */
    float angle[3];    /* +0x0c -- laufend */
    float angle0[3];   /* +0x18 -- Ausgangslage */
    float extra[3];    /* +0x24 */
    float zero[3];     /* +0x30 -- FUN_8c0a78a2(0,0,0, satz+0x30) */
    int   f48;         /* +0x48 */
    float f4c;         /* +0x4c */
    int   f50;         /* +0x50 */
    int   f54;         /* +0x54 */
    float pos_copy[3]; /* +0x64 -- FUN_8c011130(satz+100, satz) */
    /* Von API[586]/FUN_8c07053c geschrieben: */
    int   f40;         /* +0x40 */
    int   f44;         /* +0x44 -- was der Feuerzweig nach +0x50 legt */
    float f58;         /* +0x58 */
    int   f5c_idx;     /* +0x5c -- Index statt Zeiger, siehe Header */
    int   f60;         /* +0x60 */
} FakeSoldier;

/* Der Visiertisch bei 0x8c2475f8: zehn Zeigerpaare {&pos, &aktiv}.
 * Hier als Besitzerindex -- die zwei Zeiger zeigen ohnehin beide in
 * denselben Satz. */
static int g_laser[FAKE_SOLDIER_LASER_MAX];
static int g_laser_count;   /* DAT_8c150e0c */

static int ok(int slot);
static void fire(int i, const float dir[3]);

static FakeSoldier g_slot[FAKE_SOLDIER_MAX];
static int g_count;       /* DAT_8c14b41c */
static int g_capacity;    /* DAT_8c14b420 */
static FakeSoldierHitFn g_hit_fn;

static FakeSoldierFireFn  g_fire_fn;
static FakeSoldierAlertFn g_alert_fn;
static FakeSoldierSoundFn g_sound_fn;
static float g_hero_pos[3];
static int   g_hero_known;

void fake_soldier_set_hit_fn(FakeSoldierHitFn fn)   { g_hit_fn = fn; }
void fake_soldier_set_fire_fn(FakeSoldierFireFn fn)   { g_fire_fn = fn; }
void fake_soldier_set_alert_fn(FakeSoldierAlertFn fn) { g_alert_fn = fn; }
void fake_soldier_set_sound_fn(FakeSoldierSoundFn fn) { g_sound_fn = fn; }

void fake_soldier_set_hero_pos(const float pos[3])
{
    if (!pos) { g_hero_known = 0; return; }
    g_hero_pos[0] = pos[0]; g_hero_pos[1] = pos[1]; g_hero_pos[2] = pos[2];
    g_hero_known = 1;
}

/* FUN_8c098b88(&out, a, b): dx = b.x-a.x, dy = a.y-b.y, dz = b.z-a.z;
 * out[0] = asin(dy / |d|), out[1] = atan2(dx, dz), out[2] = 0.
 * Ground-truthed in todo.md (507) fuer den Spinnenstreifzug -- dieselbe
 * Funktion, hier zum zweiten Mal. +Z ist 0. */
static void look_at_euler(const float a[3], const float b[3], float out[3])
{
    float dx = b[0] - a[0];
    float dy = a[1] - b[1];
    float dz = b[2] - a[2];
    out[1] = (dz == 0.0f) ? ((dx > 0.0f) ? 1.5707964f : -1.5707964f)
                          : atan2f(dx, dz);
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    out[0] = (len == 0.0f) ? 0.0f : asinf(dy / len);
    out[2] = 0.0f;
}

void fake_soldier_reset_all(void)          /* FUN_8c0703e0 */
{
    memset(g_slot, 0, sizeof(g_slot));
    g_count = 0;
    g_capacity = 0;
    g_laser_count = 0;
}

void fake_soldier_init(int count)          /* FUN_8c07039c / API[584] */
{
    if (count < 0) count = 0;
    if (count > FAKE_SOLDIER_MAX) {
        fprintf(stderr, "[fake] init(%d) ueber FAKE_SOLDIER_MAX (%d) -- gedeckelt\n",
                count, FAKE_SOLDIER_MAX);
        count = FAKE_SOLDIER_MAX;
    }
    memset(g_slot, 0, sizeof(g_slot));
    g_count    = 0;                        /* DAT_8c14b41c = 0 */
    g_capacity = count;                    /* DAT_8c14b420 = count */
    fprintf(stderr, "[fake] Vorrat angelegt: %d Platz/Plaetze\n", g_capacity);
}

int fake_soldier_spawn(const float from[3], const float to[3], const float extra[3])
{
    /* `if (DAT_8c14b41c == DAT_8c14b420) FUN_8c04ca44("Too many fake
     * soldiers created!")` -- der DC bricht ab. Dieser Port meldet und
     * gibt -1; abbrechen waere hier die groessere Abweichung. */
    if (g_count >= g_capacity) {
        fprintf(stderr, "[fake] Vorrat voll (%d von %d) -- kein Platz\n",
                g_count, g_capacity);
        return -1;
    }
    int i = g_count++;
    FakeSoldier *s = &g_slot[i];
    memset(s, 0, sizeof(*s));
    s->used = 1;

    if (from)  memcpy(s->pos,   from,  sizeof(s->pos));
    if (extra) memcpy(s->extra, extra, sizeof(s->extra));

    float eul[3] = { 0.0f, 0.0f, 0.0f };
    if (from && to) look_at_euler(from, to, eul);
    memcpy(s->angle,  eul, sizeof(eul));   /* +0x0c */
    memcpy(s->angle0, eul, sizeof(eul));   /* +0x18 -- derselbe Wert, zwei Felder */
    memcpy(s->pos_copy, s->pos, sizeof(s->pos));   /* +0x64 */

    fprintf(stderr, "[fake] Platz %d: Schuetze (%.0f, %.0f, %.0f) -> Ziel "
                    "(%.0f, %.0f, %.0f), Gierwinkel %.4f rad\n",
            i, s->pos[0], s->pos[1], s->pos[2],
            to ? to[0] : 0.0f, to ? to[1] : 0.0f, to ? to[2] : 0.0f, s->angle[1]);
    return i;
}

void fake_soldier_set_field_4c(int slot, float value)
{
    if (slot < 0 || slot >= FAKE_SOLDIER_MAX || !g_slot[slot].used) return;
    g_slot[slot].f4c = value;
}

void fake_soldier_clear_field_48(void)     /* FUN_8c0703f0 */
{
    for (int i = 0; i < g_count; i++) g_slot[i].f48 = 0;
}

/* API[586] / FUN_8c07053c */
int fake_soldier_attach_laser(int slot, int a, int idx, int b, float f, int c)
{
    if (!ok(slot)) return -1;
    FakeSoldier *s = &g_slot[slot];
    s->f60 = a;          /* r5 */
    s->f5c_idx = idx;    /* r6 -- Index in das Feld bei 0x8c14b288 */
    s->f40 = b;          /* r7 */
    s->f58 = f;          /* fr4 */
    s->f44 = c;          /* Stackargument */

    if (g_laser_count >= FAKE_SOLDIER_LASER_MAX) {
        /* Der DC bricht hier ab ("Too many laser sights"); dieser Port
         * meldet und laesst die Schussparameter trotzdem stehen -- sie
         * sind schon geschrieben, wie im ROM. */
        fprintf(stderr, "[fake] Visiertisch voll (%d) -- kein Platz\n",
                FAKE_SOLDIER_LASER_MAX);
        return -1;
    }
    int l = g_laser_count++;
    g_laser[l] = slot;
    fprintf(stderr, "[fake] Visier %d an Platz %d: +0x60=%d +0x5c=[%d] "
                    "+0x40=%d +0x58=%.1f +0x44=%d\n",
            l, slot, a, idx, b, f, c);
    return l;
}

int fake_soldier_laser_count(void) { return g_laser_count; }
int fake_soldier_laser_owner(int laser)
{ return (laser >= 0 && laser < g_laser_count) ? g_laser[laser] : -1; }
int fake_soldier_laser_visible(int laser)
{
    int o = fake_soldier_laser_owner(laser);
    return ok(o) ? (g_slot[o].f4c != 0.0f) : 0;
}

int fake_soldier_count(void)    { return g_count; }
int fake_soldier_capacity(void) { return g_capacity; }

static int ok(int slot) { return slot >= 0 && slot < FAKE_SOLDIER_MAX && g_slot[slot].used; }

const float *fake_soldier_pos(int slot)    { return ok(slot) ? g_slot[slot].pos    : NULL; }
const float *fake_soldier_angle(int slot)  { return ok(slot) ? g_slot[slot].angle  : NULL; }
const float *fake_soldier_angle0(int slot) { return ok(slot) ? g_slot[slot].angle0 : NULL; }
float fake_soldier_field_4c(int slot)      { return ok(slot) ? g_slot[slot].f4c    : 0.0f; }
int   fake_soldier_field_48(int slot)      { return ok(slot) ? g_slot[slot].f48    : 0; }

/* FUN_8c01143a: die drei Winkel -> 3x4-Matrix. Dieselben Terme, die
 * `object.c` seit dem Rotations-Fix aus dem ROM fuehrt (0x8c011434);
 * gebraucht wird hier nur die dritte Zeile, weil der gedrehte Vektor
 * (0, 0, R) ist und `FUN_8c09aee0` als ZEILENVEKTOR multipliziert. */
int fake_soldier_aim_dir(int slot, float out[3])
{
    if (!ok(slot) || !out) return 0;
    const float *r = g_slot[slot].angle;
    float sa = sinf(r[0]), ca = cosf(r[0]);
    float sb = sinf(r[1]), cb = cosf(r[1]);
    float sc = sinf(r[2]), cc = cosf(r[2]);
    out[0] = FAKE_SOLDIER_RANGE * (ca * sb * cc + sa * sc);
    out[1] = FAKE_SOLDIER_RANGE * (ca * sb * sc - sa * cc);
    out[2] = FAKE_SOLDIER_RANGE * (ca * cb);
    return 1;
}

/* FUN_8c06f62c -- eine Winkelkomponente auf den Grundbereich bringen. */
static float wrap_pi(float a)
{
    while (a < -3.1415927f) a += 6.2831855f;
    while (a >  3.1415927f) a -= 6.2831855f;
    return a;
}

/* Der Feuerzweig, 0x8c070970:
 *
 *     if (+0x50 != 0) weiter;               schon gefeuert
 *     +0x54 += 1;                           Schusszaehler
 *     +0x50 = +0x44;                        Tor zu
 *     FUN_8c0d80c8(satz, &richtung, 0, +0x5c, 0);   ein Projektil
 *     FUN_8c0d6462(...) zweimal;            zwei Klaenge
 *
 * Die zwei Klaenge fehlen hier: `FUN_8c0d6462` laeuft ueber einen
 * 0x5c-Satz-Tisch bei 0x8c2c1910, den dieser Port nicht fuehrt. Der
 * Schuss selbst geht durch den vorhandenen Projektilpool. */
static void fire(int i, const float dir[3])
{
    FakeSoldier *s = &g_slot[i];
    if (s->f50 != 0) return;            /* Tor zu */
    s->f54 += 1;
    s->f50 = s->f44;
    if (g_fire_fn) g_fire_fn(s->pos_copy, dir, s->f5c_idx);
    /* Die zwei FUN_8c0d6462-Aufrufe: gleiche Stelle, gleiche Naehe,
     * verschiedene Reichweite. */
    if (g_sound_fn) {
        g_sound_fn(s->pos_copy, 0, FAKE_SOLDIER_SND_REF, FAKE_SOLDIER_SND_MAX_A);
        g_sound_fn(s->pos_copy, 1, FAKE_SOLDIER_SND_REF, FAKE_SOLDIER_SND_MAX_B);
    }
    fprintf(stderr, "[fake] Platz %d feuert (Schuss %d, Deskriptor %d)\n",
            i, s->f54, s->f5c_idx);
}

/* FUN_8c0705a0, erste Haelfte. Siehe fake_soldier.h. */
void fake_soldier_tick(void)
{
    /* KEIN `fake_soldier_clear_field_48()` hier. Die erste Fassung rief
     * es je Bild, weil `FUN_8c0703f0` wie ein Bildaufraeumer aussieht --
     * geprueft ist das Gegenteil: sein einziger Aufrufer ist
     * `FUN_8c0dcc50`, eine Abbausequenz, die ein Dutzend Teilsysteme
     * hintereinander zuruecksetzt. `+0x48` ist damit ein GEDAECHTNIS:
     * einmal gesichtet, bleibt gesichtet, bis das Level abgebaut wird. */
    for (int i = 0; i < g_count; i++) {
        FakeSoldier *s = &g_slot[i];
        if (!s->used) continue;
        if (s->f4c == 0.0f) continue;       /* entschaerft -- der DC ueberspringt */

        float dir[3];
        if (!fake_soldier_aim_dir(i, dir)) continue;

        /* `if (+0x48 != 0) goto FEUERN` -- wer den Helden schon gesehen
         * hat, zielt nicht mehr, sondern schiesst. */
        if (s->f48) { fire(i, dir); continue; }
        float end[3] = { s->pos_copy[0] + dir[0],
                         s->pos_copy[1] + dir[1],
                         s->pos_copy[2] + dir[2] };

        if (g_hit_fn && g_hit_fn(s->pos_copy, end)) {
            s->f48 = 1;                     /* +0x48 = 1 */
            s->f54 = 0;                     /* +0x54 = 0 */
            /* 0x8c0706d0: `+0x50 = +0x44`, dann FUN_8c05da66() -- der
             * Gegneralarm. Der Alarm selbst braucht die Gegnerliste und
             * gehoert deshalb nicht hierher; das Tor wird gesetzt. */
            s->f50 = s->f44;
            /* FUN_8c05da66(): Heldenposition + 80 an JEDEN Gegner. */
            if (g_alert_fn && g_hero_known) {
                float at[3] = { g_hero_pos[0],
                                g_hero_pos[1] + FAKE_SOLDIER_ALERT_EYE,
                                g_hero_pos[2] };
                g_alert_fn(at);
            }
            fprintf(stderr, "[fake] Platz %d hat den Helden gesichtet -- Alarm\n", i);
            continue;                       /* -> Schleifenende */
        } else {
            /* `+0x94` zaehlt herunter; ausgeloest wird, wenn der ALTE Wert
             * 0 war -- also alle 16 Bilder, nicht alle 15. */
            int old = s->f94;
            s->f94 = old - 1;
            if (old == 0) {
                s->f94 = FAKE_SOLDIER_AIM_TICKS;
                for (int k = 0; k < 3; k++) {
                    int r = dc_rand_range(-5, 5);       /* FUN_8c0b6cc4(-5, 5); (1211) was -5..4 */
                    s->zero[k] += (float)r * FAKE_SOLDIER_WANDER;
                    if (s->zero[k] >  FAKE_SOLDIER_WANDER_MAX)
                        s->zero[k] =  FAKE_SOLDIER_WANDER_MAX;
                    else if (-FAKE_SOLDIER_WANDER_MAX > s->zero[k])
                        s->zero[k] = -FAKE_SOLDIER_WANDER_MAX;
                }
            }
        }

        /* winkel += versatz, dann die Abweichung von der Ausgangslage
         * gegen den Kegel klemmen -- fuer ALLE DREI Achsen, jede gegen
         * ihr eigenes `extra[k]` (+0x24/+0x28/+0x2c).
         *
         * (514) hatte nur Achse 0 nachgebaut und die anderen beiden als
         * "im ungelesenen Teil" stehenlassen. Sie stehen bei
         * 0x8c0708b6..0x8c070964 und sind Zeile fuer Zeile dieselbe
         * Prueffolge, nur mit den Offsets der jeweiligen Achse -- der
         * Block, den ich fuer den Schuss gehalten hatte. */
        for (int k = 0; k < 3; k++) s->angle[k] += s->zero[k];

        for (int k = 0; k < 3; k++) {
            float lim = s->extra[k];
            float dev = wrap_pi(s->angle[k] - s->angle0[k]);
            if (-lim > dev) {
                s->angle[k] = s->angle0[k] - lim;
                s->zero[k]  =  FAKE_SOLDIER_BOUNCE;
            } else if (dev > lim) {
                s->angle[k] = s->angle0[k] + lim;
                s->zero[k]  = -FAKE_SOLDIER_BOUNCE;
            }
        }
    }
}

int fake_soldier_locked(int slot)    { return ok(slot) ? g_slot[slot].f48 : 0; }
int fake_soldier_shots(int slot)     { return ok(slot) ? g_slot[slot].f54 : 0; }
int fake_soldier_aim_timer(int slot) { return ok(slot) ? g_slot[slot].f94 : 0; }
const float *fake_soldier_aim_offset(int slot)
{ return ok(slot) ? g_slot[slot].zero : NULL; }

void fake_soldier_dump(const char *why)
{
    fprintf(stderr, "[fake] %s: %d von %d Plaetzen\n", why ? why : "", g_count, g_capacity);
    for (int i = 0; i < g_count; i++)
        fprintf(stderr, "[fake]   %d: (%.0f, %.0f, %.0f) Winkel %.3f/%.3f "
                        "+0x48=%d +0x4c=%.2f\n",
                i, g_slot[i].pos[0], g_slot[i].pos[1], g_slot[i].pos[2],
                g_slot[i].angle[0], g_slot[i].angle[1],
                g_slot[i].f48, g_slot[i].f4c);
}

/* ------------------------------------------------------------------ */
/* Merkzettel fuer die Sonden im Test. */
static int   t_snd_n, t_snd_idx[2];
static float t_snd_max[2];
static void sound_probe(const float at[3], int idx, float ref, float mx)
{
    (void)at; (void)ref;
    if (t_snd_n < 2) { t_snd_idx[t_snd_n] = idx; t_snd_max[t_snd_n] = mx; }
    t_snd_n++;
}

static int   t_alert_n;
static float t_alert_y;
static void alert_probe(const float at[3]) { t_alert_n++; t_alert_y = at[1]; }
static int  hit_always(const float f[3], const float t[3]) { (void)f; (void)t; return 1; }

void fake_soldier_selftest(void)
{
    if (!getenv("HH_FAKE_SOLDIER_TEST")) return;

    FakeSoldier saved[FAKE_SOLDIER_MAX];
    memcpy(saved, g_slot, sizeof(saved));
    int c0 = g_count, k0 = g_capacity;

    /* 1. Die Kapazitaet ist die aus API[584], nicht FAKE_SOLDIER_MAX. Drei
     *    Messungen: der dritte Platz geht, der vierte nicht, und nach
     *    einem zweiten init(3) geht der erste wieder. Ohne den letzten Arm
     *    waere "voll" nicht von "kaputt" zu unterscheiden. */
    float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { 100.0f, 0.0f, 0.0f };
    fake_soldier_init(3);
    int last = -2, over = -2;
    for (int i = 0; i < 3; i++) last = fake_soldier_spawn(a, b, a);
    over = fake_soldier_spawn(a, b, a);
    fake_soldier_init(3);
    int again = fake_soldier_spawn(a, b, a);
    fprintf(stderr, "[fake-test] Kapazitaet: 3. Platz -> %d, 4. -> %d, "
                    "nach erneutem init -> %d  %s\n", last, over, again,
            (last == 2 && over == -1 && again == 0)
                ? "drei, dann voll, dann wieder von vorn" : "ABWEICHUNG");

    /* 2. Der Winkel ist atan2(dx, dz) mit +Z als 0 -- dieselbe Konvention
     *    wie beim Spinnenstreifzug (507). Zwei Richtungen, weil ein
     *    einzelner Wert auch zu atan2(dz, dx) passen wuerde: ein Ziel auf
     *    +X muss +pi/2 geben, eines auf +Z muss 0 geben. */
    fake_soldier_init(2);
    float px[3] = { 100.0f, 0.0f,   0.0f };
    float pz[3] = {   0.0f, 0.0f, 100.0f };
    int sx = fake_soldier_spawn(a, px, a);
    int sz = fake_soldier_spawn(a, pz, a);
    const float *ax = fake_soldier_angle(sx), *az = fake_soldier_angle(sz);
    fprintf(stderr, "[fake-test] Winkel: Ziel +X -> %.4f, Ziel +Z -> %.4f  %s\n",
            ax ? ax[1] : -9.0f, az ? az[1] : -9.0f,
            (ax && az && fabsf(ax[1] - 1.5707964f) < 0.001f && fabsf(az[1]) < 0.001f)
                ? "+Z ist 0, +X ist pi/2 -- atan2(dx, dz)" : "ABWEICHUNG");

    /* 3. API[587] schreibt NUR +0x4c. Kontrollarm: +0x48 muss dabei
     *    unberuehrt bleiben -- die vier Felder werden vom Erzeuger
     *    gemeinsam genullt und saehen sonst gleich aus. */
    fake_soldier_init(1);
    int s3 = fake_soldier_spawn(a, b, a);
    fake_soldier_set_field_4c(s3, 1.0f);
    fprintf(stderr, "[fake-test] Feld 0x4c: %.2f, Feld 0x48: %d  %s\n",
            fake_soldier_field_4c(s3), fake_soldier_field_48(s3),
            (fabsf(fake_soldier_field_4c(s3) - 1.0f) < 0.001f &&
             fake_soldier_field_48(s3) == 0)
                ? "nur 0x4c, 0x48 unberuehrt" : "ABWEICHUNG");

    /* ---------------------------------------------------------------- */
    /* Das Zielen (todo.md 514).                                          */
    /* ---------------------------------------------------------------- */
    FakeSoldierHitFn hit_saved = g_hit_fn;
    FakeSoldierFireFn fire_saved = g_fire_fn;
    FakeSoldierAlertFn alert_saved = g_alert_fn;
    g_hit_fn = NULL;                    /* nichts getroffen -> der Suchzweig */
    /* Kein echter Schuss aus einem Test: die Arme messen `+0x54`, nicht
     * den Projektilpool -- und sie wuerden ihn fluten. Der Grund dafuer
     * ist selbst ein Befund, siehe Arm 11. */
    g_fire_fn = NULL;
    FakeSoldierSoundFn sound_saved = g_sound_fn;
    g_sound_fn = NULL;

    /* 4. Die Zielrichtung, gegen die ECHTE Aufstellung geprueft. Der
     *    Schuetze aus dem Mall-Shop steht auf y=1986 und zielt auf y=830
     *    bei gleichem XZ -- die Richtung muss (0, -5000, 0) sein. Der
     *    Kontrollarm zielt nach +Z und muss (0, 0, +5000) geben; ohne ihn
     *    waere "senkrecht nach unten" auch mit einer Formel vereinbar, die
     *    IMMER nach unten zeigt. */
    fake_soldier_init(2);
    float sh[3] = { 624.0f, 1986.0f, 22952.0f };
    float tg[3] = { 624.0f,  830.0f, 22952.0f };
    int d0 = fake_soldier_spawn(sh, tg, a);
    float fwd[3] = { 0.0f, 0.0f, 100.0f };
    int d1 = fake_soldier_spawn(a, fwd, a);
    float v0[3], v1[3];
    fake_soldier_aim_dir(d0, v0);
    fake_soldier_aim_dir(d1, v1);
    fprintf(stderr, "[fake-test] Zielrichtung: nach unten (%.0f, %.0f, %.0f) | "
                    "nach +Z (%.0f, %.0f, %.0f)  %s\n",
            v0[0], v0[1], v0[2], v1[0], v1[1], v1[2],
            (fabsf(v0[0]) < 1.0f && fabsf(v0[1] + FAKE_SOLDIER_RANGE) < 1.0f &&
             fabsf(v0[2]) < 1.0f &&
             fabsf(v1[0]) < 1.0f && fabsf(v1[1]) < 1.0f &&
             fabsf(v1[2] - FAKE_SOLDIER_RANGE) < 1.0f)
                ? "(0,-5000,0) und (0,0,5000) -- Euler und Zeilenvektor stimmen"
                : "ABWEICHUNG");

    /* 5. Der Aktivschalter ist auch hier die Bedingung: ein entschaerfter
     *    Satz darf sich in keinem Bild bewegen. Zwei Arme mit demselben
     *    Aufbau, nur `+0x4c` wechselt. */
    fake_soldier_init(1);
    int t5 = fake_soldier_spawn(a, fwd, a);
    for (int k = 0; k < 40; k++) fake_soldier_tick();
    const float *off_off = fake_soldier_aim_offset(t5);
    float still = off_off ? (fabsf(off_off[0]) + fabsf(off_off[1]) + fabsf(off_off[2])) : -1.0f;

    fake_soldier_set_field_4c(t5, 1.0f);
    for (int k = 0; k < 40; k++) fake_soldier_tick();
    const float *off_on = fake_soldier_aim_offset(t5);
    float moved = off_on ? (fabsf(off_on[0]) + fabsf(off_on[1]) + fabsf(off_on[2])) : -1.0f;

    fprintf(stderr, "[fake-test] Aktivschalter: aus -> Versatzsumme %.5f, "
                    "an -> %.5f  %s\n", still, moved,
            (still == 0.0f && moved > 0.0f)
                ? "entschaerft ruehrt sich nichts, scharf wandert das Ziel"
                : "ABWEICHUNG");

    /* 6. Der Zaehler laeuft ueber 16 Bilder, nicht 15: ausgeloest wird,
     *    wenn der ALTE Wert 0 war. Gemessen an drei Punkten, weil "nach
     *    16" allein auch zu 15 oder 17 passen wuerde. */
    fake_soldier_init(1);
    int t6 = fake_soldier_spawn(a, fwd, a);
    fake_soldier_set_field_4c(t6, 1.0f);
    int tm[3];
    fake_soldier_tick();  tm[0] = fake_soldier_aim_timer(t6);   /* 0 -> 15 */
    fake_soldier_tick();  tm[1] = fake_soldier_aim_timer(t6);   /* 15 -> 14 */
    for (int k = 0; k < 15; k++) fake_soldier_tick();
    tm[2] = fake_soldier_aim_timer(t6);                          /* wieder 15 */
    fprintf(stderr, "[fake-test] Zielzaehler: nach 1 Bild %d, nach 2 %d, "
                    "nach 17 %d  %s\n", tm[0], tm[1], tm[2],
            (tm[0] == FAKE_SOLDIER_AIM_TICKS && tm[1] == FAKE_SOLDIER_AIM_TICKS - 1 &&
             tm[2] == FAKE_SOLDIER_AIM_TICKS)
                ? "16 Bilder je Runde, der alte Wert entscheidet" : "ABWEICHUNG");

    /* 7. Der Kegel aus API[585]s letzten zwei Argumenten. Versatz von Hand
     *    ueber die Grenze treiben: der Winkel muss auf Ausgang+Grenze
     *    stehenbleiben und der Versatz auf -0.005 umschlagen. Kontrollarm:
     *    dieselbe Rechnung knapp INNERHALB der Grenze laesst beides in
     *    Ruhe. */
    fake_soldier_init(1);
    float cone[3] = { 0.5235988f, 0.5235988f, 0.0f };   /* 30 Grad, wie im Skript */
    int t7 = fake_soldier_spawn(a, fwd, cone);
    fake_soldier_set_field_4c(t7, 1.0f);
    float base = fake_soldier_angle(t7)[0];

    /* Der Versatz wird NICHT von Hand ueber die Grenze getrieben: der
     * Zufallslauf klemmt ihn selbst auf +-0.01 (0x8c0707b8), und die erste
     * Fassung dieses Arms setzte 0.4 und mass anschliessend 0.01 -- die
     * ROM-Klemmung hatte den Testaufbau gefressen, bevor er wirken konnte.
     * Der Kegel wird also ueber den WINKEL angefahren, mit dem Zaehler
     * angehalten (`f94 > 0`), damit der Zufallslauf in diesem Bild
     * schweigt und nur die Kegelpruefung misst. */
    g_slot[t7].f94 = 5;
    g_slot[t7].angle[0] = base; g_slot[t7].zero[0] = 0.01f;
    fake_soldier_tick();
    float in_ang = fake_soldier_angle(t7)[0], in_off = fake_soldier_aim_offset(t7)[0];

    g_slot[t7].f94 = 5;
    g_slot[t7].angle[0] = base + cone[0] - 0.005f;   /* knapp unter der Grenze */
    g_slot[t7].zero[0] = 0.01f;                      /* ein Schritt darueber */
    fake_soldier_tick();
    float out_ang = fake_soldier_angle(t7)[0], out_off = fake_soldier_aim_offset(t7)[0];

    /* Achse 2 hat hier Grenze 0 (API[585] uebergibt nur zwei Winkel), also
     * muss sie an ihre Ausgangslage GENAGELT sein -- der schaerfste
     * Kontrollpunkt fuer "alle drei Achsen werden geprueft", denn eine
     * uebersprungene Achse wuerde frei driften. */
    g_slot[t7].f94 = 5;
    g_slot[t7].zero[2] = 0.01f;
    float a2_before = fake_soldier_angle(t7)[2];
    fake_soldier_tick();
    float a2_after = fake_soldier_angle(t7)[2];

    fprintf(stderr, "[fake-test] Kegel (30 Grad = %.4f): innen Winkel %.4f "
                    "Versatz %.4f | aussen Winkel %.4f Versatz %.4f | "
                    "Achse 2 (Grenze 0) %.4f -> %.4f  %s\n",
            cone[0], in_ang, in_off, out_ang, out_off, a2_before, a2_after,
            (fabsf(in_ang - (base + 0.01f)) < 0.001f && fabsf(in_off - 0.01f) < 0.001f &&
             fabsf(out_ang - (base + cone[0])) < 0.001f &&
             fabsf(out_off + FAKE_SOLDIER_BOUNCE) < 0.001f &&
             fabsf(a2_after - a2_before) < 0.001f)
                ? "innen durchgelassen, aussen geklemmt, Achse 2 festgenagelt"
                : "ABWEICHUNG");

    /* 8. Das Visier: zehn Plaetze, und seine Sichtbarkeit haengt am
     *    SELBEN `+0x4c` wie der Beschuss -- das ist der eigentliche Fund
     *    von (516), also wird genau er geprueft. Zwei Arme, weil "sichtbar"
     *    ohne den Aus-Arm auch eine Konstante sein koennte. */
    fake_soldier_init(1);
    g_laser_count = 0;
    int t8 = fake_soldier_spawn(a, b, a);
    int l0 = fake_soldier_attach_laser(t8, 1, 2, 10, 50.0f, 4);
    int vis_off = fake_soldier_laser_visible(l0);
    fake_soldier_set_field_4c(t8, 1.0f);
    int vis_on = fake_soldier_laser_visible(l0);

    for (int k = 1; k < FAKE_SOLDIER_LASER_MAX; k++)
        fake_soldier_attach_laser(t8, 1, 2, 10, 50.0f, 4);
    int over_l = fake_soldier_attach_laser(t8, 1, 2, 10, 50.0f, 4);

    fprintf(stderr, "[fake-test] Visier: Platz %d, sichtbar aus=%d an=%d, "
                    "11. Visier -> %d  %s\n",
            l0, vis_off, vis_on, over_l,
            (l0 == 0 && vis_off == 0 && vis_on == 1 && over_l == -1)
                ? "zehn Plaetze, und +0x4c schaltet auch den Strahl"
                : "ABWEICHUNG");
    g_laser_count = 0;

    /* 9. `+0x48` ist ein GEDAECHTNIS, kein Bildzustand: einmal gesetzt,
     *    bleibt es ueber beliebig viele Bilder stehen, und der Zielblock
     *    ruehrt den Winkel dann nicht mehr an. Drei Messungen, weil
     *    "bleibt stehen" allein auch mit "wird nie gelesen" vereinbar
     *    waere -- der dritte zeigt, dass es das Zielen wirklich abschaltet. */
    fake_soldier_init(1);
    int t9 = fake_soldier_spawn(a, fwd, a);
    fake_soldier_set_field_4c(t9, 1.0f);
    g_slot[t9].f48 = 1;
    float ang_before = fake_soldier_angle(t9)[0];
    for (int k = 0; k < 40; k++) fake_soldier_tick();
    int   still_set = fake_soldier_locked(t9);
    float ang_after = fake_soldier_angle(t9)[0];
    fake_soldier_clear_field_48();               /* nur der Abbau loescht */
    int cleared = fake_soldier_locked(t9);

    fprintf(stderr, "[fake-test] Gedaechtnis: nach 40 Bildern +0x48=%d, "
                    "Winkel %.4f -> %.4f, nach dem Abbau %d  %s\n",
            still_set, ang_before, ang_after, cleared,
            (still_set == 1 && fabsf(ang_after - ang_before) < 0.0001f && cleared == 0)
                ? "bleibt stehen, stoppt das Zielen, faellt erst beim Abbau"
                : "ABWEICHUNG");

    /* 10. Der Feuerzweig: EIN Schuss je Scharfschaltung. `+0x50` wird auf
     *     `+0x44` gesetzt, und das ist die 4 aus API[586] -- also
     *     ungleich 0, also schliesst das Tor. Drei Messungen: der erste
     *     Tick feuert, die naechsten 20 nicht, und der Deskriptorindex
     *     kommt aus API[586] statt aus einer Konstante hier. */
    fake_soldier_init(1);
    int t10 = fake_soldier_spawn(a, fwd, a);
    fake_soldier_attach_laser(t10, 1, 2, 10, 50.0f, 4);
    fake_soldier_set_field_4c(t10, 1.0f);
    g_slot[t10].f48 = 1;                    /* als haette er gesichtet */
    fake_soldier_tick();
    int shots1 = fake_soldier_shots(t10);
    for (int k = 0; k < 20; k++) fake_soldier_tick();
    int shots2 = fake_soldier_shots(t10);
    fprintf(stderr, "[fake-test] Feuern: nach 1 Tick %d Schuss, nach 21 %d, "
                    "Deskriptor %d  %s\n",
            shots1, shots2, g_slot[t10].f5c_idx,
            (shots1 == 1 && shots2 == 1 && g_slot[t10].f5c_idx == 2)
                ? "einer je Scharfschaltung, Deskriptor aus API[586]"
                : "ABWEICHUNG");
    g_laser_count = 0;

    /* 11. Ohne Laservisier feuert der Schuetze ENDLOS. Der Feuerzweig
     *     schliesst sein Tor mit `+0x50 = +0x44`, und `+0x44` fuellt
     *     allein `API[586]`. Ohne es bleibt +0x44 auf 0, das Tor bleibt
     *     offen, und es faellt in jedem Bild ein Schuss. Das ist keine
     *     Panne des Nachbaus, sondern steht so im ROM -- und es ist der
     *     handfeste Grund, warum (516)s "keine Verzierung" stimmt.
     *     Zwei Arme: mit Visier genau einer, ohne Visier zwanzig. */
    fake_soldier_init(1);
    g_laser_count = 0;
    int t11 = fake_soldier_spawn(a, fwd, a);
    fake_soldier_set_field_4c(t11, 1.0f);
    g_slot[t11].f48 = 1;
    for (int k = 0; k < 20; k++) fake_soldier_tick();
    int no_laser = fake_soldier_shots(t11);

    fake_soldier_init(1);
    g_laser_count = 0;
    int t11b = fake_soldier_spawn(a, fwd, a);
    fake_soldier_attach_laser(t11b, 1, 2, 10, 50.0f, 4);
    fake_soldier_set_field_4c(t11b, 1.0f);
    g_slot[t11b].f48 = 1;
    for (int k = 0; k < 20; k++) fake_soldier_tick();
    int with_laser = fake_soldier_shots(t11b);

    fprintf(stderr, "[fake-test] Tor: ohne Visier %d Schuesse in 20 Bildern, "
                    "mit Visier %d  %s\n", no_laser, with_laser,
            (no_laser == 20 && with_laser == 1)
                ? "+0x44 = 0 laesst das Tor offen -- API[586] schliesst es"
                : "ABWEICHUNG");
    g_laser_count = 0;

    /* 12. Der Alarm haengt am SICHTUNGSzweig, nicht am Feuerzweig, und er
     *     meldet die Heldenposition + 80. Zwei Arme: eine Attrappe, die
     *     "getroffen" sagt, loest ihn aus; eine, die "nicht getroffen"
     *     sagt, nicht. Ohne den zweiten waere "der Alarm kommt" auch mit
     *     "der Alarm kommt immer" vereinbar. */
    t_alert_n = 0; t_alert_y = -1.0f;
    g_alert_fn = alert_probe;
    float hero[3] = { 10.0f, 20.0f, 30.0f };
    fake_soldier_set_hero_pos(hero);

    fake_soldier_init(1);
    int t12 = fake_soldier_spawn(a, fwd, a);
    fake_soldier_set_field_4c(t12, 1.0f);
    g_hit_fn = NULL;                        /* trifft nichts */
    fake_soldier_tick();
    int quiet = t_alert_n;

    fake_soldier_init(1);
    int t12b = fake_soldier_spawn(a, fwd, a);
    fake_soldier_set_field_4c(t12b, 1.0f);
    g_hit_fn = hit_always;                  /* trifft den Helden */
    fake_soldier_tick();
    int fired_alert = t_alert_n;

    fprintf(stderr, "[fake-test] Alarm: ohne Treffer %d, mit Treffer %d, "
                    "gemeldete Hoehe %.1f (Held 20 + %.0f)  %s\n",
            quiet, fired_alert, t_alert_y, FAKE_SOLDIER_ALERT_EYE,
            (quiet == 0 && fired_alert == 1 &&
             fabsf(t_alert_y - (20.0f + FAKE_SOLDIER_ALERT_EYE)) < 0.01f)
                ? "nur bei Sichtung, und auf Brusthoehe"
                : "ABWEICHUNG");
    (void)t12; (void)t12b;

    g_alert_fn = alert_saved;
    /* 13. Zwei Klaenge je Schuss, gleiche Stelle, VERSCHIEDENE Reichweite
     *     (5000 und 3500). Der Unterschied ist der Beleg: ein Nachbau, der
     *     denselben Aufruf zweimal macht, faellt hier auf. */
    t_snd_n = 0; t_snd_max[0] = t_snd_max[1] = -1.0f; t_snd_idx[0] = t_snd_idx[1] = -1;
    g_sound_fn = sound_probe;
    fake_soldier_init(1);
    g_laser_count = 0;
    int t13 = fake_soldier_spawn(a, fwd, a);
    fake_soldier_attach_laser(t13, 1, 2, 10, 50.0f, 4);
    fake_soldier_set_field_4c(t13, 1.0f);
    g_slot[t13].f48 = 1;
    for (int k = 0; k < 10; k++) fake_soldier_tick();
    fprintf(stderr, "[fake-test] Schussklaenge: %d Stueck, Unterindex %d/%d, "
                    "Reichweite %.0f/%.0f  %s\n",
            t_snd_n, t_snd_idx[0], t_snd_idx[1], t_snd_max[0], t_snd_max[1],
            (t_snd_n == 2 && t_snd_idx[0] == 0 && t_snd_idx[1] == 1 &&
             fabsf(t_snd_max[0] - FAKE_SOLDIER_SND_MAX_A) < 0.01f &&
             fabsf(t_snd_max[1] - FAKE_SOLDIER_SND_MAX_B) < 0.01f)
                ? "zwei je Schuss, 5000 und 3500 -- nicht zweimal derselbe"
                : "ABWEICHUNG");
    g_laser_count = 0;

    g_sound_fn = sound_saved;
    g_fire_fn = fire_saved;
    g_hit_fn = hit_saved;
    memcpy(g_slot, saved, sizeof(saved));
    g_count = c0; g_capacity = k0;
}
