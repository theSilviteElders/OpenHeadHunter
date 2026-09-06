/* glow_pool.c -- siehe glow_pool.h fuer die Grundwahrheit. */

#include "glow_pool.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

static GlowSlot  g_slot[GLOW_POOL_MAX];
static GlowPosFn g_pos_fn;
static int       g_debug;            /* _DAT_8c147b54 */
static unsigned  g_color = GLOW_COLOR_NORMAL;   /* _DAT_8c151434 */

void glow_pool_set_pos_fn(GlowPosFn fn) { g_pos_fn = fn; }

/* FUN_8c0958e4: nur `aktiv` und `obj` werden geleert, der Rest bleibt
 * stehen -- genau so steht es im ROM, und es faellt nicht auf, weil ein
 * Platz erst mit `aktiv` wieder gelesen wird. */
void glow_pool_reset(void)
{
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        g_slot[i].active = 0;
        g_slot[i].obj    = -1;
    }
    g_color = GLOW_COLOR_NORMAL;      /* _DAT_8c151438 = 0 */
}

int glow_pool_add(int obj, int lightmap, float radius, float uv_scale,
                  int life, float value, float rate, float accel)
{
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        if (g_slot[i].active) continue;           /* erster FREIER Platz */
        GlowSlot *s = &g_slot[i];
        s->radius   = radius;                     /* +0x14 */
        s->uv_scale = uv_scale;                   /* +0x18 */
        s->value    = value;                      /* +0x1c */
        s->lightmap = (int)(unsigned short)lightmap;  /* mov.w-Kuerzung */
        s->active   = 1;                          /* +0x00 */
        s->obj      = obj;                        /* +0x04 */
        s->age      = 0;                          /* +0x22 */
        s->life     = (int)(unsigned short)life;  /* +0x20, ebenfalls u16 */
        s->rate     = rate;                       /* +0x24 */
        s->accel    = accel;                      /* +0x28 */
        /* Die Position setzt der Erzeuger NICHT -- das macht der Takt. */
        return i;
    }
    /* Kein Verdraengungspfad: das elfte Leuchten faellt aus. */
    return -1;
}

void glow_pool_write(int index, const GlowSlot *s)
{
    if (index < 0 || index >= GLOW_POOL_MAX || !s) return;
    g_slot[index] = *s;
}

void glow_pool_tick(void)
{
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        GlowSlot *s = &g_slot[i];
        if (!s->active) continue;
        if (s->age >= s->life) { s->active = 0; continue; }   /* VOR der Rechnung */

        if (s->obj >= 0) {
            float p[3];
            if (g_pos_fn && g_pos_fn(s->obj, p)) {
                s->pos[0] = p[0]; s->pos[1] = p[1]; s->pos[2] = p[2];
            }
            s->value += s->rate;
            s->rate  += s->accel;
            if (0.0f > s->value) s->value = 0.0f;
        }
        s->age++;      /* auch ohne Objekt -- nur das Altern laeuft dann */
    }
}

const GlowSlot *glow_pool_slot(int i)
{ return (i >= 0 && i < GLOW_POOL_MAX) ? &g_slot[i] : NULL; }

int glow_pool_active_count(void)
{
    int n = 0;
    for (int i = 0; i < GLOW_POOL_MAX; i++) if (g_slot[i].active) n++;
    return n;
}

int glow_pool_select(const float center[3], float radius,
                     int out[GLOW_POOL_MAX])
{
    if (!center || !out) return 0;
    int n = 0;
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        const GlowSlot *s = &g_slot[i];
        if (!s->active) continue;
        float dx = s->pos[0] - center[0];
        float dy = s->pos[1] - center[1];
        float dz = s->pos[2] - center[2];
        float d  = sqrtf(dx*dx + dy*dy + dz*dz);
        /* `platz.radius + obj[+24] > abstand` -- echte Wurzel, kein
         * Quadratvergleich; der DC rechnet fipr + fsqrt. */
        if (s->radius + radius > d) out[n++] = i;
    }
    return n;
}

void glow_pool_set_debug(int on)
{
    g_debug = on ? 1 : 0;
    g_color = g_debug ? GLOW_COLOR_DEBUG : GLOW_COLOR_NORMAL;
}
unsigned glow_pool_color(void) { return g_color; }

void glow_pool_dump(const char *why)
{
    fprintf(stderr, "[glow] %s: %d von %d aktiv\n",
            why ? why : "", glow_pool_active_count(), GLOW_POOL_MAX);
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        const GlowSlot *s = &g_slot[i];
        if (!s->active) continue;
        fprintf(stderr, "[glow]   %d: lm=%d obj=%d (%.0f, %.0f, %.0f) "
                        "r=%.0f uv=%.5f wert=%.1f %d/%d rate=%.1f b=%.1f\n",
                i, s->lightmap, s->obj, s->pos[0], s->pos[1], s->pos[2],
                s->radius, s->uv_scale, s->value, s->age, s->life,
                s->rate, s->accel);
    }
}

/* ------------------------------------------------------------------ */
static float g_test_pos[3] = { 11.0f, 22.0f, 33.0f };
static int   g_test_pos_calls;
static int   test_pos(int obj, float out[3])
{
    (void)obj;
    g_test_pos_calls++;
    out[0] = g_test_pos[0]; out[1] = g_test_pos[1]; out[2] = g_test_pos[2];
    return 1;
}

void glow_pool_selftest(void)
{
    if (!getenv("HH_GLOW_TEST")) return;

    GlowSlot  saved[GLOW_POOL_MAX];
    memcpy(saved, g_slot, sizeof(saved));
    GlowPosFn pf0 = g_pos_fn;
    unsigned  c0  = g_color;

    /* Die sechs Zahlen, die ALLE 16 Korpusstellen von API[239] schieben. */
    #define K_RADIUS 900.0f
    #define K_UV     0.00075f
    #define K_LIFE   15
    #define K_VALUE  255.0f
    #define K_RATE   (-23.0f)
    #define K_ACCEL  1.0f

    /* 1. Der Erzeuger nimmt den ERSTEN FREIEN Platz, nicht den naechsten.
     *    Der Kontrollarm ist das Freigeben von Platz 0: danach muss der
     *    naechste wieder dort landen und nicht bei 2. */
    glow_pool_reset();
    int a0 = glow_pool_add(1, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    int a1 = glow_pool_add(2, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    g_slot[0].active = 0;
    int a2 = glow_pool_add(3, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    fprintf(stderr, "[glow-test] Erster freier Platz: %d, %d, nach Freigabe %d  %s\n",
            a0, a1, a2,
            (a0 == 0 && a1 == 1 && a2 == 0)
                ? "sucht, zaehlt nicht hoch" : "ABWEICHUNG");

    /* 2. Der elfte faellt aus. Kontrollarm ist der zehnte -- ohne ihn
     *    waere "-1" auch mit einer kleineren Kapazitaet vereinbar. */
    glow_pool_reset();
    int last = -2, over = -2;
    for (int i = 0; i < GLOW_POOL_MAX; i++)
        last = glow_pool_add(i, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    over = glow_pool_add(99, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    fprintf(stderr, "[glow-test] Kapazitaet: 10. -> %d, 11. -> %d  %s\n", last, over,
            (last == GLOW_POOL_MAX - 1 && over == -1)
                ? "kein Verdraengen, das elfte faellt aus" : "ABWEICHUNG");

    /* 3. Der Erzeuger setzt die Position NICHT -- erst der Takt tut es.
     *    Zwei Messungen, weil "0,0,0" allein auch heissen koennte, dass
     *    der Haken nie gerufen wurde. */
    glow_pool_reset();
    glow_pool_set_pos_fn(test_pos);
    g_test_pos_calls = 0;
    int b = glow_pool_add(4, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    float p_before = g_slot[b].pos[0];
    glow_pool_tick();
    float p_after = g_slot[b].pos[0];
    fprintf(stderr, "[glow-test] Position: nach dem Anlegen x=%.0f, nach einem "
                    "Takt x=%.0f (%d Haken-Aufrufe)  %s\n",
            p_before, p_after, g_test_pos_calls,
            (p_before == 0.0f && p_after == 11.0f && g_test_pos_calls == 1)
                ? "der Erzeuger laesst sie leer, der Takt fuellt sie" : "ABWEICHUNG");

    /* 4. Die Kurve mit den Korpusliteralen: 255 mit Rate -23 und
     *    Beschleunigung +1 gibt 232, 210, 189 -- drei Punkte, weil zwei
     *    auch zu einer geraden Linie passen wuerden. */
    glow_pool_reset();
    int c = glow_pool_add(4, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    float v[3];
    for (int i = 0; i < 3; i++) { glow_pool_tick(); v[i] = g_slot[c].value; }
    fprintf(stderr, "[glow-test] Kurve: %.0f %.0f %.0f (255, Rate -23, Beschl +1)  %s\n",
            v[0], v[1], v[2],
            (fabsf(v[0] - 232.0f) < 0.01f && fabsf(v[1] - 210.0f) < 0.01f &&
             fabsf(v[2] - 189.0f) < 0.01f)
                ? "Wert += Rate, dann Rate += Beschl." : "ABWEICHUNG");

    /* 5. Ablauf: Dauer 3 heisst GENAU drei Fortschreibungen, dann aus.
     *    Die Abfrage steht vor der Rechnung (`>=`), nicht danach. */
    glow_pool_reset();
    int d = glow_pool_add(4, 5, K_RADIUS, K_UV, 3, K_VALUE, K_RATE, 0.0f);
    int alive_after[5];
    for (int i = 0; i < 5; i++) { glow_pool_tick(); alive_after[i] = g_slot[d].active; }
    fprintf(stderr, "[glow-test] Ablauf (Dauer 3): aktiv nach 1..5 Takten = "
                    "%d %d %d %d %d, Alter %d  %s\n",
            alive_after[0], alive_after[1], alive_after[2], alive_after[3],
            alive_after[4], g_slot[d].age,
            (alive_after[0] && alive_after[1] && alive_after[2] &&
             !alive_after[3] && !alive_after[4] && g_slot[d].age == 3)
                ? "drei Fortschreibungen, dann aus" : "ABWEICHUNG");

    /* 6. Ohne Objekt altert der Platz NUR -- der Wert bleibt stehen. Der
     *    Kontrollarm ist derselbe Platz mit Objekt. */
    glow_pool_reset();
    int e = glow_pool_add(-1, 5, K_RADIUS, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    glow_pool_tick();
    float v_noobj = g_slot[e].value; int age_noobj = g_slot[e].age;
    g_slot[e].obj = 4;
    glow_pool_tick();
    float v_obj = g_slot[e].value;
    fprintf(stderr, "[glow-test] Ohne Objekt: Wert %.0f Alter %d; mit Objekt "
                    "dann %.0f  %s\n", v_noobj, age_noobj, v_obj,
            (fabsf(v_noobj - 255.0f) < 0.01f && age_noobj == 1 &&
             fabsf(v_obj - 232.0f) < 0.01f)
                ? "nur das Altern laeuft ohne Objekt" : "ABWEICHUNG");

    /* 7. Der Wert klemmt bei 0 und wird nicht negativ. */
    glow_pool_reset();
    int f = glow_pool_add(4, 5, K_RADIUS, K_UV, 100, 10.0f, -100.0f, 0.0f);
    glow_pool_tick();
    float v_clamp = g_slot[f].value;
    glow_pool_tick();
    float v_clamp2 = g_slot[f].value;
    fprintf(stderr, "[glow-test] Klemme: 10 - 100 -> %.1f, nochmal -> %.1f  %s\n",
            v_clamp, v_clamp2,
            (v_clamp == 0.0f && v_clamp2 == 0.0f) ? "bei 0" : "ABWEICHUNG");

    /* 8. Die Vorauswahl ist ein KUGELUEBERLAPPUNGSTEST: Platzradius plus
     *    Objektradius gegen den Abstand. Drei Abstaende -- knapp drunter,
     *    knapp drueber, und weit weg. */
    glow_pool_reset();
    int g = glow_pool_add(4, 5, 900.0f, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    g_slot[g].pos[0] = 0.0f; g_slot[g].pos[1] = 0.0f; g_slot[g].pos[2] = 0.0f;
    int sel[GLOW_POOL_MAX];
    float near_c[3] = {  999.0f, 0.0f, 0.0f };   /* 900 + 100 > 999  -> ja */
    float edge_c[3] = { 1001.0f, 0.0f, 0.0f };   /* 900 + 100 < 1001 -> nein */
    float far_c[3]  = { 5000.0f, 0.0f, 0.0f };
    int n_near = glow_pool_select(near_c, 100.0f, sel);
    int n_edge = glow_pool_select(edge_c, 100.0f, sel);
    int n_far  = glow_pool_select(far_c,  100.0f, sel);
    fprintf(stderr, "[glow-test] Ueberlappung (r=900, Objekt r=100): 999 -> %d, "
                    "1001 -> %d, 5000 -> %d  %s\n", n_near, n_edge, n_far,
            (n_near == 1 && n_edge == 0 && n_far == 0)
                ? "Radiensumme gegen den Abstand" : "ABWEICHUNG");

    /* 9. Der Ruecksetzer leert NUR `aktiv` und `obj`; der Rest bleibt
     *    stehen. Das faellt nie auf, weil ein Platz erst mit `aktiv`
     *    wieder gelesen wird -- gemessen wird es trotzdem, weil es der
     *    Unterschied zu einem memset ist. */
    glow_pool_reset();
    int h = glow_pool_add(4, 5, 777.0f, K_UV, K_LIFE, K_VALUE, K_RATE, K_ACCEL);
    glow_pool_reset();
    fprintf(stderr, "[glow-test] Ruecksetzer: aktiv=%d obj=%d Radius=%.0f "
                    "(bleibt 777)  %s\n", g_slot[h].active, g_slot[h].obj,
            g_slot[h].radius,
            (g_slot[h].active == 0 && g_slot[h].obj == -1 &&
             fabsf(g_slot[h].radius - 777.0f) < 0.01f)
                ? "kein memset, nur zwei Felder" : "ABWEICHUNG");

    /* 10. Die Debugfarbe. */
    glow_pool_set_debug(1);
    unsigned col_on = glow_pool_color();
    glow_pool_set_debug(0);
    unsigned col_off = glow_pool_color();
    fprintf(stderr, "[glow-test] Farbe: Debug an -> 0x%08x, aus -> 0x%08x  %s\n",
            col_on, col_off,
            (col_on == GLOW_COLOR_DEBUG && col_off == GLOW_COLOR_NORMAL)
                ? "gruen gegen weiss, _DAT_8c147b54" : "ABWEICHUNG");

    #undef K_RADIUS
    #undef K_UV
    #undef K_LIFE
    #undef K_VALUE
    #undef K_RATE
    #undef K_ACCEL
    memcpy(g_slot, saved, sizeof(saved));
    g_pos_fn = pf0; g_color = c0;
}
