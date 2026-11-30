/* obj_use.c -- siehe obj_use.h fuer die ROM-Grundlage. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "obj_use.h"
#include "hero_crouch.h"
#include "object.h"
#include "asb_vm.h"
#include "asb_fire.h"
#include "act_loader.h"
#include "indicator.h"
#include "locale.h"
#include "game_mode.h"
#include "player_control.h"
#include "hero_input.h"
#include "hero_turn.h"
#include "asw_loader.h"
unsigned int kmyGetFrameCount(void);

static int g_target  = -1;   /* _DAT_8c24d508 */
static int g_script  = -1;   /* DAT_8c151480  */
static int g_verb    = 0;    /* obj+0x1ea     */
static int g_prompt_on = 1; /* DAT_8c151474, API[599] */
static int g_debounce  = 0; /* DAT_8c15148c nach DAT_8c151478 */
static int g_prev_mode = -1;
static int g_visible = 0;    /* DAT_8c15147c  */
static float g_best = 0.0f;  /* 0x8c24d50c, WAAGERECHTES Quadrat */
static int g_last    = -1;

void obj_use_reset(void)
{
    g_target = g_script = -1;
    g_verb = g_visible = 0;
    g_last = -1;
    g_debounce = 0;
    g_prev_mode = -1;
}

int obj_use_target(void)  { return g_target; }
int obj_use_script(void)  { return g_script; }
int obj_use_verb(void)    { return g_verb; }
int obj_use_visible(void) { return g_visible; }
/* Der waagerechte Abstand zum Ziel, oder 0. */
float obj_use_distance(void) { return g_best > 0.0f ? sqrtf(g_best) : 0.0f; }

/* API[599] -- FUN_8c02aa54 schreibt genau dieses Wort. */
void obj_use_set_prompt_enabled(int on) { g_prompt_on = on ? 1 : 0; }
int  obj_use_prompt_enabled(void)       { return g_prompt_on; }

/* Der Schwanz von FUN_8c09ddfc. Kennung 0x69 bei (0x46, 0x1a4), 5 Bilder
 * Blende, und der Text ist die Zeile `verb` aus STRING_COLLECTION.CSV.
 *
 * Drei Feinheiten stehen so im ROM und werden hier nicht vereinfacht:
 *   - verdeckte Sichtlinie: RUECKKEHR ohne Verbergen, der Hinweis bleibt;
 *   - Hinweis abgeschaltet (API[599]): ebenso, nur nichts Neues;
 *   - 5 Bilder nach einem Moduswechsel bleibt er aus (die Entprellung). */
static void prompt_update(void)
{
    int mode = game_mode_get();
    if (mode != g_prev_mode) { g_prev_mode = mode; g_debounce = 5; }

    if (g_target >= 0 && g_visible) {
        if (!g_prompt_on) return;
        if (g_debounce > 0) { g_debounce--; return; }
        indicator_show(0x69, 0x46, 0x1a4, 5,
                       locale_table_row("STRING_COLLECTION", g_verb));
        return;
    }
    if (g_target >= 0) return;      /* Ziel da, aber verdeckt: stehen lassen */
    if (g_debounce > 0) g_debounce--;
    indicator_hide(0x69, 5, 1);
}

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
/* (1411) Jacks Objektlage auf der DC ist der animierte Wurzelknochen, das
 * BECKEN: live +97,6 ueber dem Boden, geduckt +40,6 (1374).  Die Geste misst
 * von dort (Abstand) und setzt die Sichtlinie bei Anker + 80 an; der Port
 * nahm die Fuesse, und hoch haengende Ziele (ANGELA_F1: Bild Stern, MIT-
 * Urkunde, 187 ueber dem Boden) waren raeumlich 208 statt 127 weit -- "zu
 * weit" bei 160.  HH_USE_PELVIS_OLD=1 = Fuesse. */
static float hero_ref_y(const GameObject *hero)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_USE_PELVIS_OLD"); old = (e && e[0] == '1'); }
    if (old) return hero->pos[1];
    return hero->pos[1] + (hero_crouch_active() ? 40.6f : 97.6f);
}

static int line_of_sight(const GameObject *hero, const GameObject *o)
{
    float a[3] = { hero->pos[0], hero_ref_y(hero) + OBJ_USE_EYE, hero->pos[2] };
    float b[3] = { o->pos[0],    o->pos[1]    + OBJ_USE_EYE, o->pos[2] };
    ActHit h;
    /* (1267) 0x8c09e040: FUN_8c0476e0(*0x8c148ce0 = _dec, ...) with rec+0x28 =
     * 0x400 (0x8c09dfd8) -> FUN_8c045900, whose verdicts match the two-sided
     * walk on 22 000 bench segments (t_actq, BENCH_ACTQ_MODE=0) -- the enemy
     * sight line itself.  HH_USE_ROM=0 = the old _col test with t < 0.97. */
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_USE_ROM"); rom = !(e && e[0] == '0'); }
    if (rom) return asb_enemy_sight_line(a, b);
    return !(asb_collision_query_segment(a, b, &h) && h.t < 0.97f);
}

/* Ein Kandidat im Sinne von FUN_8c09ddfc: sichtbar, mit Skript und Symbol,
 * und mindestens ein Skript mit Ereignis-6-Handler. Rueckgabe = der
 * Skriptplatz, oder -1. */
static int candidate_script(const GameObject *o)
{
    {   /* HH_USE_WHY=<slot>: die vier Pruefgroessen eines Objekts, einmal */
        static int why = -2, done = 0; static long seen = 0;
        if (why == -2) { const char *e = getenv("HH_USE_WHY"); why = e ? atoi(e) : -1; }
        ObjectManager *mm = objman_get_global();
        if (why >= 0 && !done && o && why < mm->count && mm->slots[why] == o && ++seen >= 900) {
            done = 1;
            fprintf(stderr, "[use] Objekt %d '%s': aktiv %d sichtbar %d Skripte %d Verb 0x%x Handler6 %d\n", why,
                    o->name, !!(o->flags & OBJ_FLAG_ACTIVE), !!(o->flags & OBJ_FLAG_VISIBLE),
                    o->linked_script_count, o->state_machine,
                    o->linked_script_count > 0 ? script_has_handler(o->linked_scripts[0], 6) : -1);
        }
    }
    if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) return -1;
    /* (985) 0x8c09deaa: `mov.b @(3,r14)` -- ein VERSTECKTES Objekt (obj+3 = 0,
     * API[21]) ist kein Kandidat.  Die drei anderen Pruefungen der Schleife
     * (obj[0] == 3, +0x1e0, +0x1ea) standen schon hier; diese fehlte, und
     * S27_HQ_2s versteckter Seilpunkt (Objekt 417) blieb benutzbar.
     * HH_USE_HIDDEN=1 = Kontrollarm. */
    static int use_hidden = -1;
    if (use_hidden < 0) { const char *e = getenv("HH_USE_HIDDEN"); use_hidden = (e && e[0] == '1'); }
    if (!use_hidden && !(o->flags & OBJ_FLAG_VISIBLE)) {
        if (getenv("HH_USE_HIDDEN_LIST") && o->linked_script_count > 0 && o->state_machine) {
            static const GameObject *seen[64]; static int ns;
            int k = 0; while (k < ns && seen[k] != o) k++;
            if (k == ns && ns < 64) { seen[ns++] = o;
                fprintf(stderr, "[use] versteckt, kein Kandidat: '%s' bei (%.0f, %.0f, %.0f)\n",
                        o->name, o->pos[0], o->pos[1], o->pos[2]); }
        }
        return -1;
    }
    if (o->linked_script_count <= 0) return -1;
    if (o->state_machine == 0) return -1;          /* obj+0x1ea */
    for (int k = 0; k < o->linked_script_count; k++)
        if (script_has_handler(o->linked_scripts[k], 6))
            return o->linked_scripts[k];
    return -1;
}

void obj_use_tick(const GameObject *hero)
{
    {   /* (1404) HH_USE_GOTO="<bild>:<objekt>[:<abstand>]": kopflose Wegprobe fuer
         * Tueren/Aufzuege. Ab dem Bild Jack <abstand> (Vorgabe 90) vor das
         * Objekt stellen, mit Blick darauf, auf den Boden; 20 Bilder spaeter
         * einmal die Benutzen-Taste. */
        static int st = 0; static long fr0 = 0;
        const char *ug = getenv("HH_USE_GOTO");
        int uf = 0, uo = -1; float ud = 90.0f, uang = -1000.0f;   /* (1439) 4. Wert: Startrichtung in Grad */
        if (ug && st < 2 && hero && sscanf(ug, "%d:%d:%f:%f", &uf, &uo, &ud, &uang) >= 2 && (long)kmyGetFrameCount() >= uf) {
            ObjectManager *om = objman_get_global();
            const GameObject *o = (om && uo >= 0 && uo < om->count) ? om->slots[uo] : NULL;
            if (st == 0) {
                st = 1; fr0 = (long)kmyGetFrameCount();
                if (!o) { fprintf(stderr, "[use-goto] Objekt %d fehlt\n", uo); st = 2; }
                else {
                    GameObject *h = (GameObject *)hero;
                    float dx = h->pos[0] - o->pos[0], dz = h->pos[2] - o->pos[2];
                    float l = sqrtf(dx * dx + dz * dz);
                    if (l < 1.0f) { dx = 0.0f; dz = 1.0f; l = 1.0f; }
                    float px = o->pos[0] + dx / l * ud, pz = o->pos[2] + dz / l * ud, gy = o->pos[1];
                    int surf;
                    if (!asw_ground_probe(px, o->pos[1] + 200.0f, pz, &gy, &surf)) gy = o->pos[1];
                    {   /* (1405) acht Richtungen: statischer Boden (ohne Huellen) nahe der
                         * Objekthoehe und freie Sicht; die erste passende gewinnt */
                        float a0 = uang > -999.0f ? uang * 0.017453293f : atan2f(dx, dz);
                        int found = 0, tree = 1;
                        for (int k = 0; k < 8; k++) {
                            float a = a0 + (float)k * 0.785398f;
                            float cx = o->pos[0] + sinf(a) * ud, cz = o->pos[2] + cosf(a) * ud, cy;
                            int rr = asw_ground_probe_tree(cx, o->pos[1] + 150.0f, cz, &cy, &surf);
                            if (getenv("HH_USE_GOTO_TRACE")) fprintf(stderr, "[use-goto] Richtung %d: rr=%d y=%.0f (Objekt %.0f)\n", k, rr, rr > 0 ? cy : 0.0f, o->pos[1]);
                            if (rr == -1) { tree = 0; break; }        /* kein Baum: alter Weg */
                            if (!rr || fabsf(cy - o->pos[1]) > 250.0f) continue;
                            GameObject t = *h; t.pos[0] = cx; t.pos[1] = cy; t.pos[2] = cz;
                            if (!line_of_sight(&t, o) && !getenv("HH_USE_GOTO_NOLOS")) continue;   /* (1442) Ursprung unter dem Boden */
                            px = cx; pz = cz; gy = cy; found = 1;
                            fprintf(stderr, "[use-goto] Richtung %d gewaehlt\n", k);
                            break;
                        }
                        if (tree && !found) {
                            fprintf(stderr, "[use-goto] Objekt %d '%s': kein Standplatz (kein statischer Boden mit Sicht)\n", uo, o->name);
                            st = 2;
                        }
                    }
                    if (st == 2) goto use_goto_done;
                    obj_set_pos(h, px, gy, pz);
                    h->rot[1] = atan2f(o->pos[0] - px, o->pos[2] - pz) + 3.14159265f;
                    {   /* (1443) HH_USE_GOTO_YAWADD=<grad>: Blick nachdrehen (Heldenaktionen mit festem Winkel) */
                        const char *ya = getenv("HH_USE_GOTO_YAWADD");
                        if (ya) h->rot[1] += (float)atof(ya) * 0.017453293f;
                    }
                    hero_turn_reset();
                    h->phys_last_safe_valid = 0;
                    fprintf(stderr, "[use-goto] Objekt %d '%s': Held nach (%.0f, %.0f, %.0f), Bild %ld\n",
                            uo, o->name, px, gy, pz, fr0);
                }
                use_goto_done: ;
            } else if ((long)kmyGetFrameCount() >= fr0 + 20) {
                st = 2;
                fprintf(stderr, "[use-goto] E: Ziel %d (gewuenscht %d)\n", g_target, uo);
                obj_use_press();
            }
        }
    }
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_OBJ_USE"); on = (e && e[0] == '0') ? 0 : 1; }
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_OBJ_USE_TRACE") ? 1 : 0;

    g_target = g_script = -1;
    g_verb = g_visible = 0;
    if (!on || !hero) { prompt_update(); return; }

    /* (746) Die Tore, die im Kopf dieser Datei schon beschrieben standen --
     * und von denen keines gebaut war.
     *
     * `FUN_8c04ceac` prueft VOR der Suche `FUN_8c073980() == 5`
     * (0x8c04d4c8: `cmp/eq #5,r0`), also den Spielmodus LEVEL, und
     * `*(float*)0x8c2e1b10 == 0.0f`. Diese Adresse ist kein fremdes
     * Global: der Heldenkontext liegt bei 0x8c2e1a14, also ist das
     * **ctx+0xfc** -- der Rennfaktor, den hero_input.h laengst beschreibt
     * und hero_run_factor() fuehrt. Die Geste ist also aus, solange Jack
     * rennt ODER noch aus dem Rennen ausrollt (die DC verlangt exakt 0).
     *
     * Von den vier Sperren in `FUN_8c09ddfc` selbst gilt dasselbe: alle
     * vier sind Kontextfelder, nicht unbekannte Globale --
     * 0x8c2e1ad8 = ctx+0xc4, 0x8c2e1b6c = ctx+0x158,
     * 0x8c2e1b9c = ctx+0x188, 0x8c2e1d3c = ctx+0x328. ctx+0x188 ist der
     * BILDZAEHLER einer geskripteten Heldenaktion (gegen ctx+0x18c
     * verglichen, Zustand ctx+0x194 = 0x4d/0x4e in FUN_8c01c694 und
     * FUN_8c0b4306); dafuer hat dieser Port player_control_enabled(),
     * das genau bei solchen Aktionen faellt. ctx+0xc4, +0x158 und +0x328
     * bleiben unbenannt und werden NICHT geraten -- todo.md (711) findet
     * dieselbe Gruppe in der Kamerataste wieder. */
    const char *blocked = NULL;
    if (game_mode_get() != 5)      blocked = "Spielmodus nicht 5";
    else if (hero_run_factor() != 0.0f) blocked = "Jack zielt (ctx+0xfc, Waffe oben)";
    else if (!player_control_enabled()) blocked = "keine Spielerkontrolle";
    if (blocked) {
        prompt_update();
        /* Ein Tor, das still zuschlaegt, ist von "kein Ziel in der Naehe"
         * nicht zu unterscheiden -- also sagt es, welches es war. */
        if (tr && g_last != -1) {
            fprintf(stderr, "[use] Suche aus: %s\n", blocked);
            g_last = -1;
        }
        return;
    }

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

        /* (745) ZWEI Abstaende, und die DC benutzt sie an drei Stellen
         * UNTERSCHIEDLICH -- am Rohdisassemblat abgelesen, nicht an
         * Ghidra: `FUN_8c011574` ist das WAAGERECHTE Quadrat (nur x und z,
         * `mov #8,r0` greift Komponente 0 und 2), `FUN_8c01155a` das
         * raeumliche (drei `fsub`, dann `fipr fv0,fv0`). */
        float dx = o->pos[0] - hero->pos[0];
        float dy = o->pos[1] - hero_ref_y(hero);
        float dz = o->pos[2] - hero->pos[2];
        float d3  = dx * dx + dy * dy + dz * dz;   /* FUN_8c01155a */
        float dxz = dx * dx + dz * dz;             /* FUN_8c011574 */
        float err = cone_error(hero, o);

        if (list)
            fprintf(stderr, "  Objekt %4d Skript %2d Verb %3d: %.0f raeumlich, "
                            "%.0f waagerecht, %.1f Grad, bei (%.0f, %.0f, %.0f) %s%s\n",
                    i, sc, o->state_machine, sqrtf(d3), sqrtf(dxz),
                    err * 57.2957795f,
                    o->pos[0], o->pos[1], o->pos[2], o->name,
                    d3 > OBJ_USE_RANGE2 ? " (zu weit)"
                        : (dxz >= OBJ_USE_NEAR2 && fabsf(err) >= OBJ_USE_CONE)
                          ? " (ausserhalb des Kegels)" : "");

        /* 0x8c09def2: `fcmp/gt 25600, d3` -> zu weit. RAEUMLICH. */
        if (d3 > OBJ_USE_RANGE2) continue;
        /* 0x8c09df02: `fcmp/gt d_xz, 1600` -> Kegel UEBERSPRINGEN.
         * Die Schwelle liest den WAAGERECHTEN Abstand. */
        if (dxz >= OBJ_USE_NEAR2 && fabsf(err) >= OBJ_USE_CONE) continue;
        /* 0x8c09df58: der laufende Bestwert bei 0x8c24d50c wird gegen
         * `@(52,r15)` verglichen, und dort steht der WAAGERECHTE. */
        if (dxz >= best) continue;
        best = dxz;
        g_target = i;
        g_script = sc;
        g_verb   = o->state_machine;
    }

    /* 0x8c09dfb0: der Hinweis (und mit ihm DAT_8c15147c, das den Druck
     * freigibt) haengt an `25600 > bester WAAGERECHTER Abstand`. Ein Ziel
     * kann also raeumlich in Reichweite und trotzdem zu weit fuer den
     * Hinweis sein -- das ist im ROM so und wird hier nicht geglaettet. */
    if (g_target >= 0 && best < OBJ_USE_RANGE2)
        g_visible = line_of_sight(hero, m->slots[g_target]);
    g_best = best;
    prompt_update();

    if (tr && g_target != g_last) {
        if (g_target >= 0)
            fprintf(stderr, "[use] Ziel: Objekt %d, Skript %d, Verb %d '%s', "
                            "%.0f Einheiten, Sicht %s\n",
                    g_target, g_script, g_verb,
                    locale_table_row("STRING_COLLECTION", g_verb),
                    sqrtf(best), g_visible ? "frei" : "verdeckt");
        else
            fprintf(stderr, "[use] kein Ziel mehr\n");
        g_last = g_target;
    }

    if (list) obj_use_press();
}

/* (847) FUN_8c09e400(id): an item from the pause menu's ITEM page that is
 * neither a weapon nor usable on its own (record +0x14 clear -- e.g. the
 * Medallion, 22) is used ON something.  Read from the opcodes:
 *   DAT_8c151490 = 1; the objects near the hero (FUN_8c116018, radius 160)
 *   are walked; each with linked scripts (obj+0x1e0 count, obj+0x18c list)
 *   that passes the cone FUN_8c09dcf8, and each of its scripts that handles
 *   event 17 (FUN_8c0ce4c6(script, 0x11)), is measured SPATIALLY
 *   (FUN_8c01155a) from the hero; the nearest wins (start 1e8);
 *   then FUN_8c0dc278(script, 17, object, id) when that distance^2 is under
 *   25600 (0x8c09e5a8), else (script, 17, -1, id).  No script: nothing.
 * The object's own type byte (== 3) and byte +3 checks are stood in for by
 * OBJ_FLAG_ACTIVE and a linked script.  Returns the script slot, or -1. */
int obj_use_item_find(const GameObject *hero, int item_id, int *arg_out)
{
    ObjectManager *om = objman_get_global();
    asb_manager_t *m = asb_get_manager();
    if (!hero || !om || !m) return -1;
    float best = 1e8f;
    int bs = -1, bo = -1;
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_OBJ_USE_TRACE") ? 1 : 0;
    if (tr) fprintf(stderr, "[use] Gegenstand %d: Held bei (%.0f, %.0f, %.0f)\n", item_id, hero->pos[0], hero->pos[1], hero->pos[2]);
    for (int i = 0; i < MAX_OBJECTS; i++) {
        const GameObject *o = om->slots[i];
        if (!o || o == hero || !(o->flags & OBJ_FLAG_ACTIVE) || o->linked_script_count <= 0) continue;
        if (tr) fprintf(stderr, "[use] Gegenstand %d: Kandidat %d '%s' %d Skript(e), Kegel %.0f Grad, %.0f Einheiten, bei (%.0f, %.0f, %.0f)\n",
                        item_id, i, o->name, o->linked_script_count, cone_error(hero, o) * 57.2957795f,
                        sqrtf((o->pos[0]-hero->pos[0])*(o->pos[0]-hero->pos[0]) + (o->pos[2]-hero->pos[2])*(o->pos[2]-hero->pos[2])),
                        o->pos[0], o->pos[1], o->pos[2]);
        if (fabsf(cone_error(hero, o)) >= OBJ_USE_CONE) continue;      /* FUN_8c09dcf8 */
        for (int k = 0; k < o->linked_script_count; k++) {
            if (!script_has_handler(o->linked_scripts[k], 0x11)) continue;
            float dx = o->pos[0] - hero->pos[0], dy = o->pos[1] - hero->pos[1], dz = o->pos[2] - hero->pos[2];
            float d = dx * dx + dy * dy + dz * dz;
            if (d < best) { best = d; bs = o->linked_scripts[k]; bo = i; }
        }
    }
    if (bs < 0 || bs >= m->count || !m->scripts[bs]) {
        fprintf(stderr, "[use] Gegenstand %d: kein Skript mit Ereignis 17 im Kegel\n", item_id);
        return -1;
    }
    if (arg_out) *arg_out = best < OBJ_USE_RANGE2 ? bo : -1;
    return bs;
}

void obj_use_item_fire(int script, int arg, int item_id)
{
    asb_manager_t *m = asb_get_manager();
    if (!m || script < 0 || script >= m->count || !m->scripts[script]) return;
    fprintf(stderr, "[use] Gegenstand %d -> Ereignis 17 (%d, %d) an Skript %d '%s'\n",
            item_id, arg, item_id, script, m->scripts[script]->name ? m->scripts[script]->name : "?");
    asb_script_fire(m->scripts[script], 0x11, (uint32_t)arg, (uint32_t)item_id);
}

int obj_use_item(const GameObject *hero, int item_id)
{
    int arg = -1, sc = obj_use_item_find(hero, item_id, &arg);
    if (sc >= 0) obj_use_item_fire(sc, arg, item_id);
    return sc;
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
