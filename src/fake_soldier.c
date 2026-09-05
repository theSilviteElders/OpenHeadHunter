/* fake_soldier.c -- siehe fake_soldier.h fuer die Grundwahrheit. */

#include "fake_soldier.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

typedef struct {
    int   used;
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
    int   f94;         /* +0x94 */
} FakeSoldier;

static FakeSoldier g_slot[FAKE_SOLDIER_MAX];
static int g_count;       /* DAT_8c14b41c */
static int g_capacity;    /* DAT_8c14b420 */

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

int fake_soldier_count(void)    { return g_count; }
int fake_soldier_capacity(void) { return g_capacity; }

static int ok(int slot) { return slot >= 0 && slot < FAKE_SOLDIER_MAX && g_slot[slot].used; }

const float *fake_soldier_pos(int slot)    { return ok(slot) ? g_slot[slot].pos    : NULL; }
const float *fake_soldier_angle(int slot)  { return ok(slot) ? g_slot[slot].angle  : NULL; }
const float *fake_soldier_angle0(int slot) { return ok(slot) ? g_slot[slot].angle0 : NULL; }
float fake_soldier_field_4c(int slot)      { return ok(slot) ? g_slot[slot].f4c    : 0.0f; }
int   fake_soldier_field_48(int slot)      { return ok(slot) ? g_slot[slot].f48    : 0; }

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

    memcpy(g_slot, saved, sizeof(saved));
    g_count = c0; g_capacity = k0;
}
