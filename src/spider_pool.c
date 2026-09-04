/* spider_pool.c -- siehe spider_pool.h fuer die Grundwahrheit. */

#include "spider_pool.h"
#include "object.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int used;
    int alive;      /* +0x00 -- FUN_8c0b69a4 bricht ab, wenn 0 */
    int timer;      /* +0x24 */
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
    s->alive = 1;
    s->timer = 0;
    s->body  = body_handle;
    s->coll  = coll_handle;
    /* FUN_8c0b5380 loescht beide Sichtbarkeitsbytes gleich beim Anlegen --
     * die Begegnung startet unsichtbar und wird erst geschaltet. */
    set_visible(body_handle, 0);
    set_visible(coll_handle, 0);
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

    /* 3. Toeten: nur der VERFOLGTE Platz meldet die Bossfolge. */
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

    memcpy(g_slot, saved, sizeof(saved));
    g_enabled = s_en; g_tracked = s_tr; g_active = s_ac;
}
