/* searchlight.c -- siehe searchlight.h fuer die Grundwahrheit. */

#include "searchlight.h"
#include "object.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
    int   used;
    int   mode;        /* +0x30 */
    int   alive;       /* +0x34 */
    float point[3];    /* +0x38 -- Zielpunkt */
    int   target;      /* +0x44 -- objman-Griff des Zielobjekts, oder -1 */
    float size;        /* +0x64 */
    int   fx_obj;      /* +0x70 -- objman-Griff des FX-Modells, oder -1 */
} SearchlightSlot;

static SearchlightSlot g_slot[SEARCHLIGHT_MAX];
static int g_count;             /* DAT_8c151e3c */
static int g_fx_type = -1;      /* _DAT_8c2d39b0 */
static int g_lightmap = -1;     /* _DAT_8c2d39e4 */

void searchlight_reset_all(void)
{
    memset(g_slot, 0, sizeof(g_slot));
    for (int i = 0; i < SEARCHLIGHT_MAX; i++) { g_slot[i].target = -1; g_slot[i].fx_obj = -1; }
    g_count = 0;
    g_fx_type = -1;
    g_lightmap = -1;
}

/* API[553] / FUN_8c0e4208 */
void searchlight_init(int fx_type, int lightmap)
{
    /* Der DC setzt den Zaehler auf 0 und nullt 0x30 Byte hinter der
     * Tabelle -- also: der Vorrat faengt bei jedem [553] von vorn an. Die
     * schon angelegten Objekte raeumt er dabei NICHT weg; dieser Port tut
     * dasselbe und laesst sie stehen, damit die Abweichung nicht in eine
     * Richtung geht, die der DC nicht kennt. */
    memset(g_slot, 0, sizeof(g_slot));
    for (int i = 0; i < SEARCHLIGHT_MAX; i++) { g_slot[i].target = -1; g_slot[i].fx_obj = -1; }
    g_count    = 0;
    g_fx_type  = fx_type;
    g_lightmap = lightmap;
    fprintf(stderr, "[searchlight] init: FX-Typ=%d Lightmap=%d, Vorrat geleert\n",
            g_fx_type, g_lightmap);
}

int searchlight_fx_type(void)  { return g_fx_type; }
int searchlight_lightmap(void) { return g_lightmap; }

/* API[554] / FUN_8c0e4264 */
int searchlight_spawn(int mode, const float pos[3], float size, int fx_obj)
{
    if (g_count >= SEARCHLIGHT_MAX) {
        fprintf(stderr, "[searchlight] Vorrat voll (%d) -- kein Platz\n", SEARCHLIGHT_MAX);
        return -1;
    }
    int i = g_count++;
    SearchlightSlot *s = &g_slot[i];
    memset(s, 0, sizeof(*s));           /* der DC nullt die vollen 0x88 */
    s->used   = 1;
    s->alive  = 1;                      /* +0x34 = 1 */
    s->mode   = mode;                   /* +0x30 */
    s->size   = size;                   /* +0x64 */
    s->fx_obj = fx_obj;                 /* +0x70 */
    s->target = -1;
    if (pos) { s->point[0] = pos[0]; s->point[1] = pos[1]; s->point[2] = pos[2]; }

    /* Das FX-Objekt steht dort, wo der Strahl seinen Ursprung hat. Der DC
     * setzt seine Position nicht hier -- FUN_8c09934a legt es am Ursprung
     * an, und die Ausrichtung macht FUN_8c0e4584. Dieser Port setzt sie
     * auf den Startpunkt, damit ueberhaupt etwas an einer sinnvollen
     * Stelle steht; das ist eine ABWEICHUNG und keine Grundwahrheit. */
    ObjectManager *mgr = objman_get_global();
    if (mgr && fx_obj >= 0 && fx_obj < mgr->count) {
        GameObject *o = mgr->slots[fx_obj];
        if (o) { o->pos[0] = s->point[0]; o->pos[1] = s->point[1]; o->pos[2] = s->point[2]; }
    }

    /* Die Vertexzahl steht dabei, weil "FX-Objekt 66" auch ein Objekt ohne
     * Geometrie sein kann -- derselbe blinde Fleck wie beim Bankhack. */
    int nv = -1;
    if (mgr && fx_obj >= 0 && fx_obj < mgr->count) {
        GameObject *o = mgr->slots[fx_obj];
        if (o && o->aob_model) nv = o->aob_model->vertex_count;
    }
    fprintf(stderr, "[searchlight] Platz %d: Modus %d, Groesse %.2f (Radius %.0f), "
                    "Start (%.0f, %.0f, %.0f), FX-Objekt %d (Vertices %d)\n",
            i, mode, size, searchlight_radius(i),
            s->point[0], s->point[1], s->point[2], fx_obj, nv);
    return i;
}

/* API[555] / FUN_8c0e4512 */
void searchlight_set_target(int slot, int obj)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !g_slot[slot].used) return;
    g_slot[slot].target = obj;
    if (obj <= 0) return;               /* `if (+0x44 != 0)` -- Punkt bleibt */

    ObjectManager *mgr = objman_get_global();
    if (!mgr || obj >= mgr->count) return;
    GameObject *o = mgr->slots[obj];
    if (!o) return;
    /* FUN_8c09aeb2(obj + 8, &punkt) -- die Translation aus der Objektmatrix.
     * Dieser Port fuehrt die Weltposition in `pos`, also von dort. */
    g_slot[slot].point[0] = o->pos[0];
    g_slot[slot].point[1] = o->pos[1];
    g_slot[slot].point[2] = o->pos[2];
}

int   searchlight_count(void) { return g_count; }
int   searchlight_alive(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].alive : 0; }
int   searchlight_mode(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].mode : -1; }
float searchlight_size(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].size : 0.0f; }
int   searchlight_fx_obj(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].fx_obj : -1; }
int   searchlight_target(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].target : -1; }
const float *searchlight_point(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX && g_slot[slot].used) ? g_slot[slot].point : NULL; }

float searchlight_radius(int slot)
{
    float s = searchlight_size(slot);
    return s * s * SEARCHLIGHT_RADIUS_SCALE;
}

void searchlight_dump(const char *why)
{
    fprintf(stderr, "[searchlight] %s: %d Platz/Plaetze, FX-Typ=%d Lightmap=%d\n",
            why ? why : "", g_count, g_fx_type, g_lightmap);
    for (int i = 0; i < g_count; i++)
        fprintf(stderr, "[searchlight]   %d: Modus %d Groesse %.2f Ziel %d FX %d "
                        "Punkt (%.0f, %.0f, %.0f)\n",
                i, g_slot[i].mode, g_slot[i].size, g_slot[i].target, g_slot[i].fx_obj,
                g_slot[i].point[0], g_slot[i].point[1], g_slot[i].point[2]);
}

/* ------------------------------------------------------------------ */
void searchlight_selftest(void)
{
    if (!getenv("HH_SEARCHLIGHT_TEST")) return;

    SearchlightSlot saved[SEARCHLIGHT_MAX];
    memcpy(saved, g_slot, sizeof(saved));
    int c0 = g_count, t0 = g_fx_type, l0 = g_lightmap;

    /* 1. Der Radius ist QUADRATISCH in der Groesse. Zwei Werte, weil ein
     *    einzelner mit jeder Formel vereinbar waere -- 0.6 und 1.5 sind
     *    genau die beiden, die im Korpus vorkommen. */
    float p[3] = { 100.0f, 200.0f, 300.0f };
    g_count = 0;
    int a = searchlight_spawn(0, p, 0.6f, -1);
    int b = searchlight_spawn(1, p, 1.5f, -1);
    fprintf(stderr, "[searchlight-test] Radius: 0.6 -> %.0f, 1.5 -> %.0f  %s\n",
            searchlight_radius(a), searchlight_radius(b),
            (a == 0 && b == 1 &&
             searchlight_radius(a) > 413.0f && searchlight_radius(a) < 415.0f &&
             searchlight_radius(b) > 2586.0f && searchlight_radius(b) < 2588.0f)
                ? "414 und 2587, wie (214) aus dem ROM gelesen hat" : "ABWEICHUNG");

    /* 2. Zehn Plaetze, und der elfte faellt durch. Der Kontrollarm ist der
     *    zehnte: ohne ihn waere "voll" auch mit einer kleineren Kapazitaet
     *    vereinbar. */
    g_count = 0;
    int last = -2, over = -2;
    for (int i = 0; i < SEARCHLIGHT_MAX; i++) last = searchlight_spawn(0, p, 1.0f, -1);
    over = searchlight_spawn(0, p, 1.0f, -1);
    fprintf(stderr, "[searchlight-test] Kapazitaet: 10. Platz -> %d, 11. -> %d  %s\n",
            last, over,
            (last == SEARCHLIGHT_MAX - 1 && over == -1)
                ? "zehn, aus dem Adressabstand hergeleitet" : "ABWEICHUNG");

    /* 3. API[555] mit 0 loescht das Ziel, laesst den Punkt aber stehen --
     *    der DC schreibt den Punkt nur im Nicht-Null-Zweig. Zwei Arme, weil
     *    genau das der Unterschied ist. */
    g_count = 0;
    int s3 = searchlight_spawn(0, p, 1.0f, -1);
    searchlight_set_target(s3, 0);
    const float *pt = searchlight_point(s3);
    float keep = pt ? pt[0] : -1.0f;
    int   tgt0 = searchlight_target(s3);
    fprintf(stderr, "[searchlight-test] Ziel 0: Griff %d, Punkt x=%.0f (Start 100)  %s\n",
            tgt0, keep,
            (tgt0 == 0 && keep > 99.0f && keep < 101.0f)
                ? "Griff gesetzt, Punkt unberuehrt" : "ABWEICHUNG");

    memcpy(g_slot, saved, sizeof(saved));
    g_count = c0; g_fx_type = t0; g_lightmap = l0;
}
