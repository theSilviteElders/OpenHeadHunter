/* obj_use.c -- siehe obj_use.h fuer die ROM-Grundlage. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "obj_use.h"
#include "object.h"
#include "asb_vm.h"
#include "asb_fire.h"
#include "act_loader.h"

static int g_target  = -1;   /* _DAT_8c24d508 */
static int g_script  = -1;   /* DAT_8c151480  */
static int g_icon    = 0;    /* obj+0x1ea     */
static int g_visible = 0;    /* DAT_8c15147c  */
static int g_last    = -1;

void obj_use_reset(void)
{
    g_target = g_script = -1;
    g_icon = g_visible = 0;
    g_last = -1;
}

int obj_use_target(void)  { return g_target; }
int obj_use_script(void)  { return g_script; }
int obj_use_icon(void)    { return g_icon; }
int obj_use_visible(void) { return g_visible; }

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

/* FUN_8c0ce4c6(skript, 6): traegt die Sprungtabelle diesen Ereignistyp?
 * Wortwoertlich dieselbe Schleife -- `skript+0x1c` sind die Paare,
 * `skript+0xa4` ihre Zahl. */
static int script_has_handler(int slot, unsigned event)
{
    asb_manager_t *m = asb_get_manager();
    if (!m || slot < 0 || slot >= m->count) return 0;
    asb_script_t *s = m->scripts[slot];
    if (!s || !s->jumptable) return 0;
    for (unsigned i = 0; i < s->jumptable_count; i++) {
        unsigned ev;
        memcpy(&ev, s->jumptable + i * 8, 4);
        if (ev == event) return 1;
    }
    return 0;
}

/* FUN_8c09dcf8: der 50-Grad-Kegel. Die DC baut die Blickdrehung zum
 * Objekt, zieht die Heldengierung ab und addiert pi, weil Jacks Modell
 * nach -Z schaut; hier steht dieselbe Rechnung in einer Zeile. */
static float cone_error(const GameObject *hero, const GameObject *o)
{
    float dx = o->pos[0] - hero->pos[0];
    float dz = o->pos[2] - hero->pos[2];
    float look = atan2f(dx, dz);
    return wrap_pi(look - hero->rot[1] + 3.14159265f);
}

/* Der Sichttest. Die DC nimmt `FUN_8c0476e0` gegen den `_dec`-Baum von
 * Jacks Anker + 80 zur Objektmatrix; dieser Port hat dafuer
 * asb_collision_query_segment(). Ohne geladenen Baum liefert die Abfrage
 * 0 -- dann gilt die Linie als frei, wie auf der DC ohne Geometrie. */
static int line_of_sight(const GameObject *hero, const GameObject *o)
{
    float a[3] = { hero->pos[0], hero->pos[1] + OBJ_USE_EYE, hero->pos[2] };
    float b[3] = { o->pos[0],    o->pos[1]    + OBJ_USE_EYE, o->pos[2] };
    ActHit h;
    return !(asb_collision_query_segment(a, b, &h) && h.t < 0.97f);
}

/* Ein Kandidat im Sinne von FUN_8c09ddfc: sichtbar, mit Skript und Symbol,
 * und mindestens ein Skript mit Ereignis-6-Handler. Rueckgabe = der
 * Skriptplatz, oder -1. */
static int candidate_script(const GameObject *o)
{
    if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) return -1;
    if (o->linked_script_count <= 0) return -1;
    if (o->state_machine == 0) return -1;          /* obj+0x1ea */
    for (int k = 0; k < o->linked_script_count; k++)
        if (script_has_handler(o->linked_scripts[k], 6))
            return o->linked_scripts[k];
    return -1;
}

void obj_use_tick(const GameObject *hero)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_OBJ_USE"); on = (e && e[0] == '0') ? 0 : 1; }
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_OBJ_USE_TRACE") ? 1 : 0;

    g_target = g_script = -1;
    g_icon = g_visible = 0;
    if (!on || !hero) return;

    ObjectManager *m = objman_get_global();
    if (!m) return;

    /* HH_OBJ_USE_TEST=<Bild>: einmal alle Kandidaten ausdrucken. Kopflos
     * gibt es weder Eingabe noch Messwerte, und ein Ziel, das man nicht
     * sieht, laesst sich nicht von "kein Ziel" unterscheiden. */
    static long calls = 0;
    static int  listed = 0;
    const char *te = getenv("HH_OBJ_USE_TEST");
    calls++;
    int list = (te && !listed && calls >= atol(te));
    if (list) {
        listed = 1;
        fprintf(stderr, "[use] Held (%.0f, %.0f, %.0f) Gier %.2f -- Reichweite %.0f, "
                        "Kegel %.0f Grad ab %.0f Einheiten:\n",
                hero->pos[0], hero->pos[1], hero->pos[2], hero->rot[1],
                sqrtf(OBJ_USE_RANGE2), OBJ_USE_CONE * 57.2957795f, sqrtf(OBJ_USE_NEAR2));
    }

    float best = OBJ_USE_RANGE2;
    for (int i = 0; i < MAX_OBJECTS; i++) {
        const GameObject *o = m->slots[i];
        int sc = candidate_script(o);
        if (sc < 0) continue;

        float dx = o->pos[0] - hero->pos[0];
        float dy = o->pos[1] - hero->pos[1];
        float dz = o->pos[2] - hero->pos[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        float err = cone_error(hero, o);

        if (list)
            fprintf(stderr, "  Objekt %4d Skript %2d Symbol %3d: %.0f Einheiten, "
                            "%.1f Grad, bei (%.0f, %.0f, %.0f) %s%s\n",
                    i, sc, o->state_machine, sqrtf(d2), err * 57.2957795f,
                    o->pos[0], o->pos[1], o->pos[2], o->name,
                    d2 > OBJ_USE_RANGE2 ? " (zu weit)"
                        : (d2 >= OBJ_USE_NEAR2 && fabsf(err) >= OBJ_USE_CONE)
                          ? " (ausserhalb des Kegels)" : "");

        if (d2 > OBJ_USE_RANGE2) continue;
        if (d2 >= OBJ_USE_NEAR2 && fabsf(err) >= OBJ_USE_CONE) continue;
        if (d2 >= best) continue;
        best = d2;
        g_target = i;
        g_script = sc;
        g_icon   = o->state_machine;
    }

    if (g_target >= 0)
        g_visible = line_of_sight(hero, m->slots[g_target]);

    if (tr && g_target != g_last) {
        if (g_target >= 0)
            fprintf(stderr, "[use] Ziel: Objekt %d, Skript %d, Symbol %d, "
                            "%.0f Einheiten, Sicht %s\n",
                    g_target, g_script, g_icon, sqrtf(best), g_visible ? "frei" : "verdeckt");
        else
            fprintf(stderr, "[use] kein Ziel mehr\n");
        g_last = g_target;
    }

    if (list) obj_use_press();
}

int obj_use_press(void)
{
    asb_manager_t *m = asb_get_manager();
    /* FUN_8c09e114: ohne Ziel ODER mit verdeckter Sicht wird -1 gemeldet,
     * und zwar an dasselbe Skript. Ohne Skript gibt es gar keinen
     * Empfaenger -- die DC ruft FUN_8c0dc278 dann mit einem Nullzeiger,
     * der dort still zurueckkehrt. */
    int arg = (g_target >= 0 && g_visible) ? g_target : -1;
    if (!m || g_script < 0 || g_script >= m->count) {
        fprintf(stderr, "[use] Taste ohne Empfaenger (Ziel %d)\n", g_target);
        return -1;
    }
    fprintf(stderr, "[use] Taste -> Ereignis 6 (%d, 0) an Skript %d '%s'\n",
            arg, g_script,
            m->scripts[g_script] && m->scripts[g_script]->name
                ? m->scripts[g_script]->name : "?");
    asb_script_fire(m->scripts[g_script], 6, (uint32_t)arg, 0);
    return arg;
}
