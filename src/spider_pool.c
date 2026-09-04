/* spider_pool.c -- siehe spider_pool.h fuer die Grundwahrheit. */

#include "spider_pool.h"
#include "object.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int used;
    int alive;      /* +0x00 -- FUN_8c0b69a4 bricht ab, wenn 0 */
    int hp;         /* +0x20 -- 100 beim Spawn */
    int timer;      /* +0x24 */
    int state;      /* +0x28 -- 1 gespawnt, 10 im Nahkampf */
    int body;       /* +0x34 -- objman-Griff des sichtbaren Modells */
    int coll;       /* +0x38 -- objman-Griff des Kollisionsobjekts */
} SpiderSlot;

static SpiderSlot g_slot[SPIDER_SLOTS];
static int g_enabled;                    /* DAT_8c151bf8 */
static int g_tracked = -1;               /* _DAT_8c25c1fc */
static int g_active;                     /* DAT_8c151bf0 */

/* FUN_8c0b64cc: `(fps >> 1) * 5`. DAT_8c149f5c waehlt 0x32/0x3c und ist 1 in
 * diesem Abbild -- dieselbe PAL/NTSC-Weiche, die seq_puzzle.c schon
 * dokumentiert -- also 60 >> 1 = 30 Ticks/s, mal 5 = fuenf Sekunden. */
#define SPIDER_RESET_TICKS ((60 >> 1) * 5)

static void set_visible(int handle, int on)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr || handle < 0 || handle >= mgr->count) return;
    GameObject *o = mgr->slots[handle];
    if (!o) return;
    /* Das Sichtbarkeitsbyte +3, dasselbe Feld wie API[21]/[22]. */
    if (on) o->flags |=  OBJ_FLAG_VISIBLE;
    else    o->flags &= ~OBJ_FLAG_VISIBLE;
}

void spider_pool_reset_all(void)
{
    memset(g_slot, 0, sizeof(g_slot));
    for (int i = 0; i < SPIDER_SLOTS; i++) { g_slot[i].body = -1; g_slot[i].coll = -1; }
    g_enabled = 0;
    g_tracked = -1;
    g_active  = 0;
}

void spider_pool_set_slot(int slot, int body_handle, int coll_handle)
{
    if (slot < 0 || slot >= SPIDER_SLOTS) return;
    SpiderSlot *s = &g_slot[slot];
    s->used  = 1;
    s->alive = 0;      /* FUN_8c0b5380 laesst +0x00 auf 0 -- erst API[538] belegt */
    s->hp    = 0;
    s->timer = 0;
    s->state = 0;
    s->body  = body_handle;
    s->coll  = coll_handle;
    /* FUN_8c0b5380 loescht beide Sichtbarkeitsbytes gleich beim Anlegen --
     * die Begegnung startet unsichtbar und wird erst geschaltet. */
    set_visible(body_handle, 0);
    set_visible(coll_handle, 0);
}

static int find_by_coll(int coll_handle);

/* API[538] / FUN_8c0b630e */
int spider_pool_spawn(float x, float y, float z)
{
    int i = -1;
    for (int k = 0; k < SPIDER_SLOTS; k++)
        if (g_slot[k].used && !g_slot[k].alive) { i = k; break; }
    if (i < 0) return -1;                    /* alle voll: der DC laeuft aus */

    SpiderSlot *s = &g_slot[i];
    s->alive = 1;                            /* +0x00 = 1 */
    s->hp    = 100;                          /* +0x20 = 100 */
    s->timer = 0;                            /* +0x24 = 0 */
    s->state = 1;                            /* +0x28 = 1 */

    /* FUN_8c011130(body + 8, pos) -- die Position sitzt am KOERPERobjekt.
     * Der Kollisionsstellvertreter folgt ihm im DC ueber sein eigenes
     * Verhalten; hier bekommt er sie gleich mit, sonst stuende er im
     * Ursprung. Das ist eine Abweichung und steht deshalb hier. */
    ObjectManager *mgr = objman_get_global();
    for (int k = 0; k < 2; k++) {
        int h = k ? s->coll : s->body;
        if (!mgr || h < 0 || h >= mgr->count) continue;
        GameObject *o = mgr->slots[h];
        if (!o) continue;
        o->pos[0] = x; o->pos[1] = y; o->pos[2] = z;
    }

    /* FUN_8c0207f8(body) + FUN_8c0204e8(body, 3) -- Klammer 3 ist die
     * Spawn-Animation; die Klammern dieses Gegners laedt dieser Port nicht
     * (siehe spider_pool.h), also bleibt es bei Position und Sichtbarkeit. */
    set_visible(s->body, 1);
    set_visible(s->coll, 1);
    g_active++;

    fprintf(stderr, "[spider] Platz %d gespawnt bei (%.0f, %.0f, %.0f), "
                    "Leben %d, sichtbar -- %d aktiv\n",
            i, x, y, z, s->hp, g_active);
    return i;
}

/* API[541] / FUN_8c0b6876 */
void spider_pool_engage(int coll_handle)
{
    int i = find_by_coll(coll_handle);
    if (i < 0) return;
    g_slot[i].state = 10;                    /* +0x28 = 10 */
    g_slot[i].timer = 0;                     /* +0x24 = 0 */
    set_visible(g_slot[i].body, 0);          /* der KOERPER verschwindet */
    g_tracked = i;                           /* _DAT_8c25c1fc = i */
    fprintf(stderr, "[spider] Platz %d im Nahkampf: Koerper versteckt, "
                    "jetzt der verfolgte\n", i);
}

/* API[543] / FUN_8c0b6a40 -- den Ereignisteil macht der Aufrufer. */
void spider_pool_reset_encounter(void)
{
    ObjectManager *mgr = objman_get_global();
    (void)mgr;
    for (int i = 0; i < SPIDER_SLOTS; i++) {
        g_slot[i].alive = 0;
        /* NUR der Koerper -- FUN_8c0b6a40 fasst das Kollisionsobjekt nicht
         * an. enable(0) versteckt beide; die zwei sind nicht dasselbe. */
        set_visible(g_slot[i].body, 0);
        g_slot[i].state = 0;
    }
    g_active  = 0;
    g_tracked = -1;
    fprintf(stderr, "[spider] Begegnung abgeraeumt (nur die Koerper versteckt)\n");
}

/* API[540] / FUN_8c0b654c */
void spider_pool_enable(int on)
{
    g_enabled = (on != 0);
    if (g_enabled) return;          /* der DC tut im !=0-Zweig nichts weiter */

    g_tracked = -1;
    g_active  = 0;
    for (int i = 0; i < SPIDER_SLOTS; i++) {
        set_visible(g_slot[i].body, 0);
        set_visible(g_slot[i].coll, 0);
    }
    fprintf(stderr, "[spider] aus: %d Platz/Plaetze versteckt\n", spider_pool_count());
}

int spider_pool_enabled(void) { return g_enabled; }

static int find_by_coll(int coll_handle)
{
    for (int i = 0; i < SPIDER_SLOTS; i++)
        if (g_slot[i].used && g_slot[i].coll == coll_handle) return i;
    return -1;
}

/* API[539] / FUN_8c0b64cc */
void spider_pool_reset_one(int coll_handle)
{
    int i = find_by_coll(coll_handle);
    if (i < 0) return;                       /* kein Treffer: der DC laeuft aus */
    g_slot[i].timer = SPIDER_RESET_TICKS;
    /* FUN_8c0207f8(body) + FUN_8c0204e8(body, 0) -- Animationszustand
     * zuruecksetzen und Klammer 0 spielen. Der Port hat die Klammern dieses
     * Gegners nicht geladen (das .AAD-Manifest gehoert zum Verhalten, nicht
     * zum Vorrat), also bleibt es beim Timer -- das ist die Stelle, an der
     * eine spaetere Verhaltensschicht anzusetzen hat. */
    fprintf(stderr, "[spider] Platz %d zurueckgesetzt, Timer %d Ticks\n",
            i, g_slot[i].timer);
}

/* API[542] / FUN_8c0b69a4 */
int spider_pool_kill(int coll_handle)
{
    int i = find_by_coll(coll_handle);
    if (i < 0) return 0;
    if (!g_slot[i].alive) return 0;          /* `if (slot->+0x00 == 0) return` */

    g_slot[i].alive = 0;
    set_visible(g_slot[i].body, 0);
    set_visible(g_slot[i].coll, 0);
    if (g_active > 0) g_active--;

    if (i != g_tracked) {
        fprintf(stderr, "[spider] Platz %d erledigt (nicht der verfolgte)\n", i);
        return 0;
    }
    g_tracked = -1;
    fprintf(stderr, "[spider] Platz %d war der VERFOLGTE -- Modus 5, Ereignis 0x1e\n", i);
    return 1;
}

/* API[544] / FUN_8c0b6adc -- beide Unterobjekte zaehlen. */
int spider_pool_is_part(int handle)
{
    for (int i = 0; i < SPIDER_SLOTS; i++) {
        if (!g_slot[i].used) continue;
        if (g_slot[i].coll == handle || g_slot[i].body == handle) return 1;
    }
    return 0;
}

int  spider_pool_tracked(void) { return g_tracked; }

void spider_pool_set_tracked(int slot)
{
    g_tracked = (slot >= 0 && slot < SPIDER_SLOTS && g_slot[slot].used) ? slot : -1;
}

int spider_pool_count(void)
{
    int n = 0;
    for (int i = 0; i < SPIDER_SLOTS; i++) if (g_slot[i].used) n++;
    return n;
}

int spider_pool_alive(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].alive : 0; }
int spider_pool_body(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].body : -1; }
int spider_pool_coll(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].coll : -1; }
int spider_pool_timer(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].timer : 0; }
int spider_pool_state(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].state : 0; }
int spider_pool_hp(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].hp : 0; }

void spider_pool_dump(const char *why)
{
    fprintf(stderr, "[spider] %s -- %d Platz/Plaetze, geschaltet=%d, verfolgt=%d\n",
            why ? why : "", spider_pool_count(), g_enabled, g_tracked);
    for (int i = 0; i < SPIDER_SLOTS; i++) {
        if (!g_slot[i].used) continue;
        fprintf(stderr, "[spider]   %d: Koerper=%d Kollision=%d lebt=%d Timer=%d\n",
                i, g_slot[i].body, g_slot[i].coll, g_slot[i].alive, g_slot[i].timer);
    }
}

/* HH_SPIDER_TEST=1 -- die vier Skript-APIs an dem einen Moment geprueft, in
 * dem der Vorrat nachweislich frisch ist: unmittelbar nach dem Anlegen. Die
 * drei Skripte, die sie wirklich rufen, laufen erst, wenn die Begegnung
 * ausgeloest wird (DSO_SPIDER.ASB ist ein Objektskript), und dazu braucht es
 * gespieltes Spiel. Die Sonde stellt den Zustand danach wieder her. */
static int vis_of(int handle)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr || handle < 0 || handle >= mgr->count) return -1;
    GameObject *o = mgr->slots[handle];
    return o ? ((o->flags & OBJ_FLAG_VISIBLE) != 0) : -1;
}

void spider_pool_selftest(void)
{
    const char *env = getenv("HH_SPIDER_TEST");
    if (!env || !*env || env[0] == '0') return;
    if (spider_pool_count() == 0) return;

    SpiderSlot saved[SPIDER_SLOTS];
    memcpy(saved, g_slot, sizeof(saved));
    int s_en = g_enabled, s_tr = g_tracked, s_ac = g_active;

    int body0 = g_slot[0].body, coll0 = g_slot[0].coll, coll2 = g_slot[2].coll;

    /* 1. Zugehoerigkeit: BEIDE Unterobjekte zaehlen, ein Fremdgriff nicht. */
    fprintf(stderr, "[spider-test] is_part: Koerper0=%d Kollision0=%d fremd(9999)=%d  %s\n",
            spider_pool_is_part(body0), spider_pool_is_part(coll0),
            spider_pool_is_part(9999),
            (spider_pool_is_part(body0) && spider_pool_is_part(coll0) &&
             !spider_pool_is_part(9999)) ? "beide, und nur die" : "ABWEICHUNG");

    /* 2. Zuruecksetzen trifft ueber das KOLLISIONSobjekt, nicht den Koerper. */
    g_slot[0].timer = 0;
    spider_pool_reset_one(body0);
    int t_body = g_slot[0].timer;
    spider_pool_reset_one(coll0);
    int t_coll = g_slot[0].timer;
    fprintf(stderr, "[spider-test] reset ueber Koerper -> Timer %d, ueber Kollision -> %d  %s\n",
            t_body, t_coll,
            (t_body == 0 && t_coll == SPIDER_RESET_TICKS) ? "nur die Kollision zaehlt"
                                                          : "ABWEICHUNG");

    /* 3. Toeten: nur der VERFOLGTE Platz meldet die Bossfolge.
     *
     * Erst spawnen. `FUN_8c0b5380` laesst +0x00 auf 0 -- ein Platz ist nach
     * dem Anlegen belegt, aber nicht LEBENDIG, und `FUN_8c0b69a4` bricht bei
     * 0 ab. Die erste Fassung dieser Sonde toetete ungespawnte Plaetze und
     * bekam ueberall 0; das war die Sonde, nicht der Code. */
    for (int k = 0; k < SPIDER_SLOTS; k++) spider_pool_spawn(0.0f, 0.0f, 0.0f);
    spider_pool_set_tracked(2);
    int r_other  = spider_pool_kill(coll0);
    int r_track  = spider_pool_kill(coll2);
    int r_again  = spider_pool_kill(coll2);      /* schon tot -> 0 */
    fprintf(stderr, "[spider-test] kill: anderer=%d verfolgter=%d nochmal=%d  %s\n",
            r_other, r_track, r_again,
            (!r_other && r_track && !r_again) ? "nur der verfolgte, und nur einmal"
                                              : "ABWEICHUNG");

    /* 4. Der Schalter: 0 versteckt alles, !=0 zeigt NICHTS -- der DC setzt im
     *    !=0-Zweig nur das Flag, sichtbar macht sie erst ihr Verhalten. */
    memcpy(g_slot, saved, sizeof(saved));
    spider_pool_enable(1);
    ObjectManager *mgr = objman_get_global();
    GameObject *b = (mgr && body0 >= 0 && body0 < mgr->count) ? mgr->slots[body0] : NULL;
    int vis_on = b ? ((b->flags & OBJ_FLAG_VISIBLE) != 0) : -1;
    spider_pool_enable(0);
    int vis_off = b ? ((b->flags & OBJ_FLAG_VISIBLE) != 0) : -1;
    fprintf(stderr, "[spider-test] enable(1) sichtbar=%d, enable(0) sichtbar=%d  %s\n",
            vis_on, vis_off,
            (vis_on == 0 && vis_off == 0) ? "beide versteckt, wie im ROM" : "ABWEICHUNG");

    /* 5. Spawnen zeigt BEIDE Unterobjekte; ein voller Vorrat liefert -1. */
    memcpy(g_slot, saved, sizeof(saved));
    int vis_before = vis_of(body0);
    int sl = spider_pool_spawn(100.0f, 200.0f, 300.0f);
    fprintf(stderr, "[spider-test] spawn: Platz=%d vorher sichtbar=%d, danach "
                    "Koerper=%d Kollision=%d Leben=%d  %s\n",
            sl, vis_before, vis_of(g_slot[0].body), vis_of(g_slot[0].coll),
            spider_pool_hp(0),
            (sl == 0 && !vis_before && vis_of(g_slot[0].body) &&
             vis_of(g_slot[0].coll) && spider_pool_hp(0) == 100)
                ? "aus versteckt wird sichtbar" : "ABWEICHUNG");
    for (int i = 0; i < SPIDER_SLOTS; i++) spider_pool_spawn(0, 0, 0);
    fprintf(stderr, "[spider-test] spawn bei vollem Vorrat: %d  %s\n",
            spider_pool_spawn(0, 0, 0),
            (spider_pool_spawn(0, 0, 0) == -1) ? "kein Platz, wie im ROM"
                                               : "ABWEICHUNG");

    /* 6. engage versteckt NUR den Koerper und macht den Platz zum
     *    verfolgten -- die Kollision bleibt stehen. */
    spider_pool_engage(coll0);
    fprintf(stderr, "[spider-test] engage: Koerper=%d Kollision=%d Zustand=%d "
                    "verfolgt=%d  %s\n",
            vis_of(g_slot[0].body), vis_of(g_slot[0].coll),
            spider_pool_state(0), spider_pool_tracked(),
            (!vis_of(g_slot[0].body) && vis_of(g_slot[0].coll) &&
             spider_pool_state(0) == 10 && spider_pool_tracked() == 0)
                ? "nur der Koerper weg" : "ABWEICHUNG");

    /* 7. Der Unterschied, der beim Zusammenfassen verlorenginge:
     *    reset_encounter laesst die Kollision stehen, enable(0) nicht. */
    for (int i = 0; i < SPIDER_SLOTS; i++) spider_pool_spawn(0, 0, 0);
    spider_pool_reset_encounter();
    int r_body = vis_of(g_slot[1].body), r_coll = vis_of(g_slot[1].coll);
    for (int i = 0; i < SPIDER_SLOTS; i++) spider_pool_spawn(0, 0, 0);
    spider_pool_enable(0);
    int e_body = vis_of(g_slot[1].body), e_coll = vis_of(g_slot[1].coll);
    fprintf(stderr, "[spider-test] reset_encounter: Koerper=%d Kollision=%d | "
                    "enable(0): Koerper=%d Kollision=%d  %s\n",
            r_body, r_coll, e_body, e_coll,
            (!r_body && r_coll && !e_body && !e_coll)
                ? "543 laesst die Kollision stehen, 540 nicht" : "ABWEICHUNG");

    memcpy(g_slot, saved, sizeof(saved));
    g_enabled = s_en; g_tracked = s_tr; g_active = s_ac;
}
