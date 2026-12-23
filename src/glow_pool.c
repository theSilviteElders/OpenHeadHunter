/* glow_pool.c -- siehe glow_pool.h fuer die Grundwahrheit. */

#include "glow_pool.h"
#include "video_mode.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>

static GlowSlot  g_slot[GLOW_POOL_MAX];
static GlowPosFn g_pos_fn;
static int       g_debug;            /* _DAT_8c147b54 */
static unsigned  g_color = GLOW_COLOR_NORMAL;   /* _DAT_8c151434 */

static GlowLightmap  g_lightmap[GLOW_LIGHTMAP_MAX];
static int           g_lightmap_count;      /* _DAT_8c151438 */
static GlowTextureFn g_tex_fn;

void glow_set_texture_fn(GlowTextureFn fn) { g_tex_fn = fn; }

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
    /* KORRIGIERT (todo.md 536): `_DAT_8c151438` ist der Zaehler der
     * Lightmap-Registratur, nicht das Farbwort. Das Farbwort ist
     * `_DAT_8c151434`, vier Byte davor, und FUN_8c0958e4 fasst es nicht
     * an. Der Ruecksetzer leert Vorrat UND Registratur. */
    g_lightmap_count = 0;
}

/* ------------------------------------------------------------------
 * Die Lightmap-Registratur -- FUN_8c095930. Grundwahrheit im Header.
 */
int glow_lightmap_load(const char *name)
{
    /* Der DC gibt bei voller Tabelle 0 zurueck -- denselben Wert wie fuer
     * Platz 0. Nicht repariert; siehe Header. */
    if (g_lightmap_count >= GLOW_LIGHTMAP_MAX || !name) return 0;

    int i = g_lightmap_count;
    GlowLightmap *m = &g_lightmap[i];
    m->type = GLOW_LIGHTMAP_TYPE;

    char path[128];
    snprintf(path, sizeof(path), "%s%s", GLOW_LIGHTMAP_PREFIX, name);
    snprintf(m->name, sizeof(m->name), "%s", name);
    m->handle = g_tex_fn ? g_tex_fn(path) : 0;

    g_lightmap_count = i + 1;
    return i;
}

int glow_lightmap_count(void) { return g_lightmap_count; }

const GlowLightmap *glow_lightmap(int i)
{ return (i >= 0 && i < GLOW_LIGHTMAP_MAX) ? &g_lightmap[i] : NULL; }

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
        s->gun      = 0;                          /* (1833) */
        s->life     = (int)(unsigned short)life;  /* +0x20, ebenfalls u16 */
        s->rate     = rate;                       /* +0x24 */
        s->accel    = accel;                      /* +0x28 */
        /* Die Position setzt der Erzeuger NICHT -- das macht der Takt. */
        return i;
    }
    /* Kein Verdraengungspfad: das elfte Leuchten faellt aus. */
    return -1;
}

#define GLOW_FIXED (-2)        /* a place, not an object */
int glow_pool_add_at(const float pos[3], int lightmap, float radius, float uv_scale,
                     int life, float value, float rate, float accel)
{
    int i = pos ? glow_pool_add(GLOW_FIXED, lightmap, radius, uv_scale, life, value, rate, accel) : -1;
    if (i >= 0) memcpy(g_slot[i].pos, pos, sizeof g_slot[i].pos);
    return i;
}

int glow_pool_keep(int obj, int lightmap, float radius, float uv_scale, float value)
{
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        GlowSlot *s = &g_slot[i];
        if (!s->active || s->obj != obj || s->life != 1 || s->radius != radius) continue;
        s->age = 0; s->value = value; s->lightmap = lightmap;
        return i;
    }
    return glow_pool_add(obj, lightmap, radius, uv_scale, 1, value, 0.0f, 0.0f);
}

int glow_lightmap_named(const char *name)
{
    for (int i = 0; name && i < g_lightmap_count; i++)
        if (strcasecmp(g_lightmap[i].name, name) == 0) return i;
    return name && g_lightmap_count < GLOW_LIGHTMAP_MAX ? glow_lightmap_load(name) : -1;
}

int asb_object_muzzle(int slot, float pos[3]);
void glow_muzzle(int owner, const float pos[3], float peak, int life)
{
    int map = glow_lightmap_named("LightMap");
    int i = map >= 0 ? glow_pool_add_at(pos, map, 300.0f, 0.002f, life, 40.0f * peak, -5.0f * peak, peak / 6.0f) : -1;
    static int stay = -1;
    if (stay < 0) { const char *e = getenv("HH_MUZZLE_LIGHT_STAY"); stay = e && e[0] == '1'; }
    if (i >= 0 && !stay) g_slot[i].gun = owner + 1;       /* (1833) */
}

int glow_pool_add_seconds(int obj, int lightmap, float radius, float uv_scale,
                          float life_seconds, float value, float rate,
                          float accel)
{
    /* `(int)((float)video_tick_rate() * sekunden)` -- ftrc schneidet ab. */
    int life = (int)((float)video_tick_rate() * life_seconds);
    return glow_pool_add(obj, lightmap, radius, uv_scale, life,
                         value, rate, accel);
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

        if (s->obj >= 0 || s->obj == GLOW_FIXED) {
            float p[3];
            if (s->obj >= 0 && g_pos_fn && g_pos_fn(s->obj, p)) {
                s->pos[0] = p[0]; s->pos[1] = p[1]; s->pos[2] = p[2];
            } else if (s->gun > 0 && asb_object_muzzle(s->gun - 1, p)) memcpy(s->pos, p, sizeof p);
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

/* ------------------------------------------------------------------
 * Die Lichtrechnung -- FUN_8c010e1e. Grundwahrheit im Header.
 */
int glow_project(const GlowSlot *s, const float plane[4], GlowProjection *out)
{
    if (!s || !plane || !out) return 0;
    out->lit = 0; out->t = 0.0f; out->alpha = 0;
    out->base[0] = out->base[1] = out->base[2] = 0.0f;

    float d = plane[0]*s->pos[0] + plane[1]*s->pos[1]
            + plane[2]*s->pos[2] + plane[3];

    float limit;
    if (d > 0.0f) {
        if (d > s->radius) return 0;      /* `>`: der Rand zaehlt noch mit */
        limit = s->radius;
    } else {
        if (!(d > GLOW_BACK_FALLOFF)) return 0;  /* -200 selbst faellt raus */
        limit = GLOW_BACK_FALLOFF;
    }
    if (limit == 0.0f) return 0;          /* der DC teilt hier durch 0 */
    float t = d / limit;

    /* Q = licht - n*d */
    out->base[0] = s->pos[0] - plane[0] * d;
    out->base[1] = s->pos[1] - plane[1] * d;
    out->base[2] = s->pos[2] - plane[2] * d;

    /* alpha = wert - wert*t, dann ftrc -- also Abschneiden, nicht Runden. */
    float a = s->value - s->value * t;
    out->t     = t;
    out->alpha = (int)a;
    out->lit   = 1;
    return 1;
}

void glow_project_uv(const GlowSlot *s, const GlowProjection *pr,
                     const float u_axis[3], const float v_axis[3],
                     const float p[3], float out_uv[2])
{
    if (!s || !pr || !u_axis || !v_axis || !p || !out_uv) return;
    float dx = p[0] - pr->base[0];
    float dy = p[1] - pr->base[1];
    float dz = p[2] - pr->base[2];
    out_uv[0] = GLOW_UV_CENTER + s->uv_scale *
                (dx*u_axis[0] + dy*u_axis[1] + dz*u_axis[2]);
    out_uv[1] = GLOW_UV_CENTER + s->uv_scale *
                (dx*v_axis[0] + dy*v_axis[1] + dz*v_axis[2]);
}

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
static int   test_tex(const char *p)
{ return (p && strstr(p, "Lightmap")) ? 42 : 0; }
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

    /* 10b. Der zweite Erzeuger nimmt SEKUNDEN und rechnet sie mit
     *      video_tick_rate() in Bilder um. Beide Raten, weil eine allein
     *      auch zu einer verdrahteten 30 passt. */
    glow_pool_reset();
    int was60 = video_60hz();
    video_set_60hz(1);
    int q60 = glow_pool_add_seconds(4, 5, K_RADIUS, K_UV, 0.5f,
                                    K_VALUE, K_RATE, K_ACCEL);
    int l60 = g_slot[q60].life;
    glow_pool_reset();
    video_set_60hz(0);
    int q50 = glow_pool_add_seconds(4, 5, K_RADIUS, K_UV, 0.5f,
                                    K_VALUE, K_RATE, K_ACCEL);
    int l50 = g_slot[q50].life;
    video_set_60hz(was60);
    fprintf(stderr, "[glow-test] API[240] in Sekunden: 0.5 s bei 60 Hz -> %d "
                    "Bilder, bei 50 Hz -> %d  %s\n", l60, l50,
            (l60 == 15 && l50 == 12)
                ? "video_tick_rate() * sekunden, abgeschnitten" : "ABWEICHUNG");

    /* ---- die Lightmap-Registratur, FUN_8c095930 -------------------- */

    /* 10c. Die Registratur zaehlt hoch und gibt den ALTEN Index zurueck.
     *      Der Kontrollarm ist der 33.: er liefert 0 -- denselben Wert wie
     *      Platz 0, und genau das tut der DC auch. */
    GlowTextureFn tf0 = g_tex_fn;
    glow_set_texture_fn(test_tex);
    g_lightmap_count = 0;
    int m0 = glow_lightmap_load("Lightmap");
    int m1 = glow_lightmap_load("Lightmap_Search");
    for (int i = 2; i < GLOW_LIGHTMAP_MAX; i++) glow_lightmap_load("x");
    int mover = glow_lightmap_load("zuviel");
    fprintf(stderr, "[glow-test] Registratur: 1. -> %d, 2. -> %d, 33. -> %d "
                    "(%d belegt)  %s\n", m0, m1, mover, glow_lightmap_count(),
            (m0 == 0 && m1 == 1 && mover == 0 &&
             glow_lightmap_count() == GLOW_LIGHTMAP_MAX)
                ? "voll gibt 0 -- derselbe Wert wie Platz 0" : "ABWEICHUNG");

    /* 10d. Der Satz: Typ-Tag 0x54 und das Handle vom Aufloeser. Der
     *      Kontrollfall ist ein Name, den der Haken NICHT findet -- dann
     *      steht 0 im Handle und der Platz entsteht trotzdem. */
    g_lightmap_count = 0;
    int ok  = glow_lightmap_load("Lightmap");
    int bad = glow_lightmap_load("gibtsnicht");
    const GlowLightmap *lm_ok  = glow_lightmap(ok);
    const GlowLightmap *lm_bad = glow_lightmap(bad);
    fprintf(stderr, "[glow-test] Lightmap-Satz: Typ 0x%02x/0x%02x, Handle "
                    "%d/%d, Namen '%s'/'%s'  %s\n",
            lm_ok->type, lm_bad->type, lm_ok->handle, lm_bad->handle,
            lm_ok->name, lm_bad->name,
            (lm_ok->type == GLOW_LIGHTMAP_TYPE &&
             lm_bad->type == GLOW_LIGHTMAP_TYPE &&
             lm_ok->handle == 42 && lm_bad->handle == 0)
                ? "Platz entsteht auch ohne Textur" : "ABWEICHUNG");

    /* 10e. Der Vorrats-Ruecksetzer leert AUCH die Registratur -- das ist
     *      `_DAT_8c151438`, nicht das Farbwort. Die Farbe muss dabei
     *      stehen bleiben; das ist der Kontrollarm zur Korrektur aus
     *      (536). */
    glow_pool_set_debug(1);
    glow_pool_reset();
    fprintf(stderr, "[glow-test] Ruecksetzer + Registratur: %d Lightmaps, "
                    "Farbe 0x%08x (bleibt gruen)  %s\n",
            glow_lightmap_count(), glow_pool_color(),
            (glow_lightmap_count() == 0 && glow_pool_color() == GLOW_COLOR_DEBUG)
                ? "_DAT_8c151438 ist der Zaehler, nicht die Farbe"
                : "ABWEICHUNG");
    glow_pool_set_debug(0);
    glow_set_texture_fn(tf0);

    /* ---- die Lichtrechnung, FUN_8c010e1e -------------------------- */

    /* Ein Licht 100 Einheiten ueber der Ebene y = 0. Die Ebene ist
     * (0,1,0, 0), also d = P.y. */
    GlowSlot L; memset(&L, 0, sizeof(L));
    L.active = 1; L.radius = 900.0f; L.uv_scale = K_UV; L.value = 255.0f;
    L.pos[0] = 10.0f; L.pos[1] = 100.0f; L.pos[2] = 20.0f;
    float plane_up[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
    GlowProjection pr;

    /* 11. Die Vorderseite faellt linear ueber den RADIUS ab, und der Rand
     *     zaehlt noch mit (`>`, nicht `>=`). Vier Abstaende. */
    int  lit_v[4]; int al_v[4];
    const float dy[4] = { 0.0f, 450.0f, 900.0f, 901.0f };
    for (int i = 0; i < 4; i++) {
        L.pos[1] = dy[i];
        lit_v[i] = glow_project(&L, plane_up, &pr);
        al_v[i]  = pr.alpha;
    }
    fprintf(stderr, "[glow-test] Vorderseite (r=900): d=0 -> %d/%d, 450 -> %d/%d, "
                    "900 -> %d/%d, 901 -> %d/%d  %s\n",
            lit_v[0], al_v[0], lit_v[1], al_v[1], lit_v[2], al_v[2],
            lit_v[3], al_v[3],
            (lit_v[0] && al_v[0] == 255 && lit_v[1] && al_v[1] == 127 &&
             lit_v[2] && al_v[2] == 0 && !lit_v[3])
                ? "linear bis zum Rand, erst dahinter aus" : "ABWEICHUNG");

    /* 12. Die Rueckseite hat ihre EIGENE Grenze: -200, unabhaengig vom
     *     Radius. Der Kontrollarm ist -200 selbst, das herausfaellt --
     *     dort prueft der DC `!(d > -200)`, also andersherum als vorn. */
    int  lit_r[3]; int al_r[3];
    const float dyr[3] = { -100.0f, -200.0f, -201.0f };
    for (int i = 0; i < 3; i++) {
        L.pos[1] = dyr[i];
        lit_r[i] = glow_project(&L, plane_up, &pr);
        al_r[i]  = pr.alpha;
    }
    fprintf(stderr, "[glow-test] Rueckseite (-200): d=-100 -> %d/%d, "
                    "-200 -> %d, -201 -> %d  %s\n",
            lit_r[0], al_r[0], lit_r[1], lit_r[2],
            (lit_r[0] && al_r[0] == 127 && !lit_r[1] && !lit_r[2])
                ? "eigene Grenze, und der Rand faellt hier RAUS" : "ABWEICHUNG");

    /* 13. Q ist das Licht auf die Ebene projiziert -- x und z bleiben,
     *     y wird 0. */
    L.pos[0] = 10.0f; L.pos[1] = 300.0f; L.pos[2] = 20.0f;
    glow_project(&L, plane_up, &pr);
    fprintf(stderr, "[glow-test] Projektion: Licht (10, 300, 20) -> Q "
                    "(%.0f, %.0f, %.0f)  %s\n", pr.base[0], pr.base[1], pr.base[2],
            (pr.base[0] == 10.0f && pr.base[1] == 0.0f && pr.base[2] == 20.0f)
                ? "Q = licht - n*d" : "ABWEICHUNG");

    /* 14. Die Texturkoordinate: im Fusspunkt genau die Mitte, und eine
     *     Einheit `1/uv` entlang U genau eine ganze Texel-Einheit weiter.
     *     Zwei Punkte, weil einer die Mitte nicht von einer Konstanten
     *     unterscheidet. */
    float ua[3] = { 1.0f, 0.0f, 0.0f }, va[3] = { 0.0f, 0.0f, 1.0f };
    float uv_mid[2], uv_off[2];
    float p_mid[3] = { pr.base[0], pr.base[1], pr.base[2] };
    float p_off[3] = { pr.base[0] + 1.0f / K_UV, pr.base[1], pr.base[2] };
    glow_project_uv(&L, &pr, ua, va, p_mid, uv_mid);
    glow_project_uv(&L, &pr, ua, va, p_off, uv_off);
    fprintf(stderr, "[glow-test] UV: Fusspunkt (%.2f, %.2f), +1/uv entlang U "
                    "(%.2f, %.2f)  %s\n", uv_mid[0], uv_mid[1],
            uv_off[0], uv_off[1],
            (fabsf(uv_mid[0] - 0.5f) < 0.001f && fabsf(uv_mid[1] - 0.5f) < 0.001f &&
             fabsf(uv_off[0] - 1.5f) < 0.001f && fabsf(uv_off[1] - 0.5f) < 0.001f)
                ? "0.5 + uv * (P-Q)·U" : "ABWEICHUNG");

    /* 15. Bei d = 0 wechselt der Zweig. Beide treffen sich dort bei 255,
     *     aber mit VERSCHIEDENEN Steigungen (900 gegen 200), also faellt
     *     die Rueckseite schneller ab. Waeren die zwei Grenzen vertauscht,
     *     kaeme (256, 255) statt (254, 253) heraus -- genau das misst
     *     dieser Arm, und genau das stand in der eigenen Notiz zu (213)
     *     falsch herum. */
    L.pos[1] =  0.9f; glow_project(&L, plane_up, &pr); int a_up = pr.alpha;
    L.pos[1] = -0.9f; glow_project(&L, plane_up, &pr); int a_dn = pr.alpha;
    fprintf(stderr, "[glow-test] Naht bei d=0: +0.9 -> %d, -0.9 -> %d  %s\n",
            a_up, a_dn,
            (a_up == 254 && a_dn == 253)
                ? "Rueckseite faellt steiler; vertauscht waere es 256/255"
                : "ABWEICHUNG");

    #undef K_RADIUS
    #undef K_UV
    #undef K_LIFE
    #undef K_VALUE
    #undef K_RATE
    #undef K_ACCEL
    memcpy(g_slot, saved, sizeof(saved));
    g_pos_fn = pf0; g_color = c0;
}
