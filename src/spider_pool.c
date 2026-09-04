/* spider_pool.c -- siehe spider_pool.h fuer die Grundwahrheit. */

#include "spider_pool.h"
#include "object.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct {
    int used;
    int alive;      /* +0x00 -- FUN_8c0b69a4 bricht ab, wenn 0 */
    int hp;         /* +0x20 -- 100 beim Spawn */
    int timer;      /* +0x24 */
    int state;      /* +0x28 -- 1 gespawnt, 10 im Nahkampf */
    float pos[3];   /* +0x04 -- die Wahrheit; das Objekt folgt je Bild */
    float prev_pos[3]; /* +0x10 -- die Position des VORIGEN Bildes; FUN_8c0b5738
                        * kopiert sie ganz am Anfang aus +0x04, noch vor jeder
                        * Zustandsentscheidung, und der Streifzug misst daran
                        * seinen Anlauf. */
    float facing;   /* +0x1c -- Bogenmass, normalisiert auf -pi..+pi */
    int path_pt;    /* +0x2c -- wohin es geht */
    int prev_pt;    /* +0x30 -- woher es kam; FUN_8c0b55b2 wuerfelt so lange,
                     * bis der neue Nachbar NICHT dieser ist */
    int body;       /* +0x34 -- objman-Griff des sichtbaren Modells */
    int coll;       /* +0x38 -- objman-Griff des Kollisionsobjekts */
} SpiderSlot;

static SpiderSlot g_slot[SPIDER_SLOTS];
static int g_enabled;                    /* DAT_8c151bf8 */
static int g_tracked = -1;               /* _DAT_8c25c1fc */
static int g_active;                     /* DAT_8c151bf0 */
static int g_wave_timer;                 /* _DAT_8c25c1f8 */
static int g_last_skipped = -1;
static SpiderGroundFn g_ground_fn;
static int g_moving;                     /* _DAT_8c25c204 */
static SpiderPathPoint g_path[SPIDER_PATH_MAX];
static int   g_path_count;

/* 0x8c151c00, vier vec3 -- die Ecken des Raums, auf einer Hoehe.
 * Aus dem ROM gelesen, nicht gemessen. */
static const float k_wave_point[4][3] = {
    { -2731.8f, 823.7f,   -96.4f },
    { -3834.1f, 823.7f,   -41.3f },
    { -3834.1f, 823.7f, 1121.3f },
    { -2767.7f, 823.7f, 1121.3f },
};

/* FUN_8c0b64cc: `(fps >> 1) * 5`. DAT_8c149f5c waehlt 0x32/0x3c und ist 1 in
 * diesem Abbild -- dieselbe PAL/NTSC-Weiche, die seq_puzzle.c schon
 * dokumentiert -- also 60 >> 1 = 30 Ticks/s, mal 5 = fuenf Sekunden. */
#define SPIDER_RESET_TICKS ((60 >> 1) * 5)

/* FUN_8c0b51a4: 2*pi addieren/abziehen, bis der Winkel in -pi..+pi liegt.
 * Die beiden Konstanten des ROMs (DAT_8c0b51e8 = 6.2831855,
 * DAT_8c0b51ec = -3.1415927) stehen hier als das, was sie sind. */
static float wrap_angle(float a)
{
    const float two_pi = 6.2831855f, pi = 3.1415927f;
    int guard = 0;
    while (a >  pi && guard++ < 64) a -= two_pi;
    guard = 0;
    while (a < -pi && guard++ < 64) a += two_pi;
    return a;
}

/* FUN_8c011130(body + 8, &slot->pos) plus FUN_8c09acc8 fuer die
 * Ausrichtung -- beides je Bild aus dem Satz ins Objekt. */
static void push_position(int slot)
{
    if (slot < 0 || slot >= SPIDER_SLOTS || !g_slot[slot].used) return;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    const SpiderSlot *s = &g_slot[slot];
    for (int k = 0; k < 2; k++) {
        int h = k ? s->coll : s->body;
        if (h < 0 || h >= mgr->count) continue;
        GameObject *o = mgr->slots[h];
        if (!o) continue;
        o->pos[0] = s->pos[0]; o->pos[1] = s->pos[1]; o->pos[2] = s->pos[2];
        o->rot[1] = s->facing;
    }
}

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

void spider_pool_set_ground_fn(SpiderGroundFn fn) { g_ground_fn = fn; }

void spider_pool_set_moving(int on) { g_moving = (on != 0); }
int  spider_pool_moving(void)       { return g_moving; }

void spider_pool_set_path(const SpiderPathPoint *points, int count)
{
    memset(g_path, 0, sizeof(g_path));
    g_path_count = 0;
    if (!points || count <= 0) return;
    if (count > SPIDER_PATH_MAX) count = SPIDER_PATH_MAX;
    int links = 0;
    for (int i = 0; i < count; i++) {
        g_path[i] = points[i];
        /* Nachbarn, die ausserhalb des uebernommenen Ausschnitts zeigen,
         * fallen weg -- sonst liefe der Zufallsweg in einen Punkt, den
         * dieser Vorrat gar nicht kennt. */
        int keep = 0;
        for (int k = 0; k < points[i].link_count && k < SPIDER_PATH_LINKS_MAX; k++)
            if (points[i].links[k] < (unsigned)count)
                g_path[i].links[keep++] = points[i].links[k];
        g_path[i].link_count = keep;
        links += keep;
    }
    g_path_count = count;
    fprintf(stderr, "[spider] Spiders_Path: %d Punkt(e), %d Nachbarschaft(en)\n",
            g_path_count, links);
}

int spider_pool_path_count(void) { return g_path_count; }

int spider_pool_path_point(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].path_pt : -1; }

int spider_pool_prev_path_point(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].prev_pt : -1; }

void spider_pool_set_position(int slot, float x, float y, float z)
{
    if (slot < 0 || slot >= SPIDER_SLOTS || !g_slot[slot].used) return;
    g_slot[slot].pos[0] = x; g_slot[slot].pos[1] = y; g_slot[slot].pos[2] = z;
}

const float *spider_pool_position(int slot)
{
    if (slot < 0 || slot >= SPIDER_SLOTS || !g_slot[slot].used) return NULL;
    return g_slot[slot].pos;
}

void spider_pool_set_facing(int slot, float radians)
{
    if (slot < 0 || slot >= SPIDER_SLOTS || !g_slot[slot].used) return;
    g_slot[slot].facing = wrap_angle(radians);
}

float spider_pool_facing(int slot)
{ return (slot >= 0 && slot < SPIDER_SLOTS) ? g_slot[slot].facing : 0.0f; }

/* FUN_8c0a1ce4: der naechstgelegene Punkt des Pfads, oder -1 ohne Pfad.
 * Der DC gibt bei leerem Pfad 0 zurueck; hier -1, damit „kein Pfad" nicht
 * wie „Punkt 0" aussieht. */
static int nearest_path_point(float x, float y, float z)
{
    int best = -1; float bd = 0.0f;
    for (int i = 0; i < g_path_count; i++) {
        float dx = g_path[i].pos[0] - x, dy = g_path[i].pos[1] - y,
              dz = g_path[i].pos[2] - z;
        float d = dx * dx + dy * dy + dz * dz;
        if (best < 0 || d < bd) { bd = d; best = i; }
    }
    return best;
}

void spider_pool_reset_all(void)
{
    memset(g_slot, 0, sizeof(g_slot));
    for (int i = 0; i < SPIDER_SLOTS; i++) { g_slot[i].body = -1; g_slot[i].coll = -1; }
    g_enabled = 0;
    g_tracked = -1;
    g_active  = 0;
    g_moving = 0;
    g_wave_timer = 0;
    g_last_skipped = -1;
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
    s->path_pt = -1;
    s->prev_pt = -1;
    s->facing  = 0.0f;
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
    s->path_pt = nearest_path_point(x, y, z);/* +0x2c und +0x30, beim Spawn gleich */
    s->prev_pt = s->path_pt;

    /* Die Position gehoert in den SATZ (+0x04) -- FUN_8c0b630e kopiert sie
     * dorthin, und FUN_8c0b5738 schreibt sie je Bild ins Koerperobjekt.
     * spider_pool_tick() tut hier dasselbe. Der Kollisionsstellvertreter
     * bekommt sie gleich mit, weil dieser Port sein eigenes Verhalten nicht
     * hat -- eine Abweichung, die hier stehenbleibt. */
    s->pos[0] = x; s->pos[1] = y; s->pos[2] = z;
    s->prev_pos[0] = x; s->prev_pos[1] = y; s->prev_pos[2] = z;
    s->facing = 0.0f;                        /* FUN_8c0b5380: piVar1[7] = 0 */
    push_position(i);

    /* FUN_8c0207f8(body) + FUN_8c0204e8(body, 3) -- Klammer 3 ist die
     * Spawn-Animation; die Klammern dieses Gegners laedt dieser Port nicht
     * (siehe spider_pool.h), also bleibt es bei Position und Sichtbarkeit. */
    set_visible(s->body, 1);
    set_visible(s->coll, 1);
    g_active++;

    fprintf(stderr, "[spider] Platz %d gespawnt bei (%.0f, %.0f, %.0f), "
                    "Leben %d, Pfadpunkt %d, sichtbar -- %d aktiv\n",
            i, x, y, z, s->hp, s->path_pt, g_active);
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

/* FUN_8c0b63fc -- die Welle. */
int spider_pool_spawn_wave(const float player_pos[3])
{
    /* Den dem Spieler naechsten Punkt suchen; FUN_8c01155a misst gegen
     * &DAT_8c2e1a64, den Helden. */
    int nearest = 0;
    float best = 0.0f;
    for (int i = 0; i < 4; i++) {
        float dx = k_wave_point[i][0] - (player_pos ? player_pos[0] : 0.0f);
        float dy = k_wave_point[i][1] - (player_pos ? player_pos[1] : 0.0f);
        float dz = k_wave_point[i][2] - (player_pos ? player_pos[2] : 0.0f);
        float d  = dx * dx + dy * dy + dz * dz;
        if (i == 0 || d < best) { best = d; nearest = i; }
    }
    g_last_skipped = nearest;

    /* `local_14 = (local_10 == 0)` -- Start bei 1, wenn der naechste Punkt
     * 0 ist, sonst bei 0; und beim Weiterzaehlen wird er uebersprungen. */
    int k = (nearest == 0) ? 1 : 0;
    int made = 0;
    for (int c = 0; c < 3 && k < 4; c++) {
        int slot = spider_pool_spawn(k_wave_point[k][0], k_wave_point[k][1],
                                     k_wave_point[k][2]);
        if (slot < 0) break;
        /* Der DC schreibt den Zustand nach `slot[c]`, nicht nach dem vom
         * Spawner gelieferten Platz. Unter der Wellenbedingung (kein Platz
         * aktiv) sind beide dasselbe, weil FUN_8c0b630e den ersten freien
         * nimmt -- hier steht der zurueckgegebene Platz, weil er auch dann
         * stimmt, wenn die Bedingung einmal nicht gilt. */
        g_slot[slot].state = 9;
        made++;
        do { k++; } while (k == nearest);
    }
    fprintf(stderr, "[spider] Welle: %d gespawnt, Punkt %d ausgelassen "
                    "(dem Spieler am naechsten)\n", made, nearest);
    return made;
}

/* FUN_8c0b55b2 -- der naechste Pfadpunkt.
 *
 *     p = pfad[satz->path_pt];
 *     if ((u16)p[+0x10] > 1)
 *         do { k = FUN_8c0b6cc4(0, n); next = ((u16 *)p[+0x14])[k]; }
 *         while (next == satz->+0x30);
 *     else next = ((u16 *)p[+0x14])[0];
 *
 * Der DC wuerfelt unbegrenzt weiter. Das ist bei seinen Daten sicher (die
 * Nachbarlisten sind bidirektional und ein Punkt mit n>1 hat mindestens
 * einen Nachbarn ausser dem, aus dem man kam), hier aber nicht -- dieser
 * Port nimmt fremde .AGD-Dateien entgegen. Deshalb eine Deckelung, und
 * wenn sie greift, wird der Punkt trotzdem genommen: haengenbleiben waere
 * schlimmer als einmal umkehren. */
static int next_path_point(const SpiderSlot *s)
{
    if (s->path_pt < 0 || s->path_pt >= g_path_count) return s->path_pt;
    const SpiderPathPoint *p = &g_path[s->path_pt];
    if (p->link_count <= 0) return s->path_pt;      /* Sackgasse: stehenbleiben */
    if (p->link_count == 1) return p->links[0];     /* kein Wuerfeln */

    int next = p->links[0];
    for (int tries = 0; tries < 16; tries++) {
        next = p->links[rand() % p->link_count];    /* FUN_8c0b6cc4(0, n) */
        if (next != s->prev_pt) break;
    }
    return next;
}

/* Zustand 3, der Vorgabezustand: 0x8c0b5a1c..0x8c0b5c32.
 * Siehe spider_pool.h, "DER STREIFZUG", fuer die Zeile-fuer-Zeile-Ableitung. */
static void patrol(SpiderSlot *s)
{
    if (s->path_pt < 0 || s->path_pt >= g_path_count) return;

    /* FUN_8c011574: QUADRAT, und nur XZ. 1600 = 40 Einheiten. */
    float dx = s->pos[0] - g_path[s->path_pt].pos[0];
    float dz = s->pos[2] - g_path[s->path_pt].pos[2];
    if (dx * dx + dz * dz < SPIDER_ARRIVE_DIST2) {
        int next = next_path_point(s);
        s->prev_pt = s->path_pt;
        s->path_pt = next;
    }

    const float *t = g_path[s->path_pt].pos;
    s->facing = wrap_angle(s->facing);

    /* FUN_8c01dd0e: atan2(dx, dz) -- +Z ist 0 -- minus der Blickrichtung,
     * auf -pi..+pi normalisiert. */
    float d = wrap_angle(atan2f(t[0] - s->pos[0], t[2] - s->pos[2]) - s->facing);
    if (fabsf(d) > SPIDER_TURN_RATE) {
        s->facing = wrap_angle(s->facing + (d < 0.0f ? -SPIDER_TURN_RATE
                                                     :  SPIDER_TURN_RATE));
        return;                 /* erst drehen; in diesem Bild kein Schritt */
    }

    /* FUN_8c011526(&pos, &prev_pos): echte 3D-Laenge, unter einer Einheit
     * halbe Geschwindigkeit. Aus diesem Zustand ist das Ergebnis IMMER 0 --
     * `+0x10` wird ganz am Anfang von FUN_8c0b5738 aus `+0x04` gefuellt,
     * also vor jeder Zustandsentscheidung, und dieser Zustand liest es,
     * bevor er etwas bewegt. Der Vergleich steht trotzdem hier, weil er im
     * ROM steht; Zustand 10 liest dasselbe Feld NACH seiner Bewegung, dort
     * traegt es. */
    float mx = s->pos[0] - s->prev_pos[0];
    float my = s->pos[1] - s->prev_pos[1];
    float mz = s->pos[2] - s->prev_pos[2];
    float moved = sqrtf(mx * mx + my * my + mz * mz);

    float step = SPIDER_PATROL_PER_SEC / (float)(60 >> 1);
    if (moved < 1.0f) step *= 0.5f;

    /* FUN_8c0114e0: normalisieren und auf Laenge `step` bringen; bei
     * Laenge 0 bleibt der Vektor unveraendert, dann bewegt sich nichts. */
    float vx = t[0] - s->pos[0], vy = t[1] - s->pos[1], vz = t[2] - s->pos[2];
    float len2 = vx * vx + vy * vy + vz * vz;
    if (len2 <= 0.0f) return;
    float k = step / sqrtf(len2);
    s->pos[0] += vx * k;
    s->pos[1] += vy * k;
    s->pos[2] += vz * k;
}

/* FUN_8c0b65d0s Zaehlerhaelfte. */
int spider_pool_tick(const float player_pos[3])
{
    if (spider_pool_count() == 0) return 0;      /* kein Vorrat */

    /* FUN_8c0b5738: erst die Hoehe an den Boden heften, dann den Satz ins
     * Objekt schreiben -- beides je Bild. Die Reihenfolge zaehlt, weil der
     * DC die Anhaftung am SATZ macht (`*(float *)(slot + 8) = boden +
     * offset`) und nicht am Objekt; ein objektseitiger ground-snap wuerde
     * von push_position() im naechsten Bild wieder ueberschrieben. */
    for (int i = 0; i < SPIDER_SLOTS; i++) {
        if (!g_slot[i].alive) continue;

        /* FUN_8c0b5738 sichert +0x04 nach +0x10, bevor irgendein Zustand
         * laeuft -- der Streifzug misst daran seinen Anlauf. */
        g_slot[i].prev_pos[0] = g_slot[i].pos[0];
        g_slot[i].prev_pos[1] = g_slot[i].pos[1];
        g_slot[i].prev_pos[2] = g_slot[i].pos[2];

        /* Der Verteiler bei 0x8c0b59cc kennt neun Zustaende. Dieser Port
         * hat zwei davon gelesen: 10 (der Verfolgte, 600/s geradeaus) und
         * 3 (der Vorgabezustand, der Streifzug). Welchen der neun der DC je
         * Bild waehlt, haengt am Abstand zum Helden und am Animationsstand
         * -- das ist noch nicht gelesen, deshalb entscheidet hier der im
         * Satz stehende Zustand. */
        if (g_slot[i].state == 10) {
            /* Zustand 10: (0,0,1) um `facing` gedreht, mal 600/Tickrate.
             * `_DAT_8c25c204` schaltet nur diesen Zweig. */
            if (g_moving) {
                float step = SPIDER_SPEED_PER_SEC / (float)(60 >> 1);
                g_slot[i].pos[0] += sinf(g_slot[i].facing) * step;
                g_slot[i].pos[2] += cosf(g_slot[i].facing) * step;
            }
        } else {
            patrol(&g_slot[i]);
        }

        float y;
        if (g_ground_fn && g_ground_fn(g_slot[i].pos[0], g_slot[i].pos[2], &y))
            g_slot[i].pos[1] = y + SPIDER_GROUND_OFFSET;
        push_position(i);
    }

    if (g_active != 0 || g_tracked != -1) return 0;

    if (g_wave_timer < 1) { g_wave_timer = SPIDER_WAVE_TICKS; return 0; }
    if (g_wave_timer == 1) { g_wave_timer--; spider_pool_spawn_wave(player_pos); return 1; }
    g_wave_timer--;
    return 0;
}

int spider_pool_last_skipped(void) { return g_last_skipped; }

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
    if (i < 0) return -1;
    if (!g_slot[i].alive) return -1;         /* `if (slot->+0x00 == 0) return` */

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
            (r_other == 0 && r_track == 1 && r_again == -1)
                ? "0 getoetet / 1 der verfolgte / -1 schon tot" : "ABWEICHUNG");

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

    /* 8. Die Welle: drei Spinnen, und der dem Spieler naechste Punkt wird
     *    ausgelassen. Kontrollarm: derselbe Aufruf mit einer Spielerposition
     *    an einer ANDEREN Ecke muss eine andere auslassen. */
    memcpy(g_slot, saved, sizeof(saved));
    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    float near0[3] = { -2731.8f, 823.7f, -96.4f };   /* auf Punkt 0 */
    int made0 = spider_pool_spawn_wave(near0);
    int skip0 = spider_pool_last_skipped();

    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    float near2[3] = { -3834.1f, 823.7f, 1121.3f };  /* auf Punkt 2 */
    int made2 = spider_pool_spawn_wave(near2);
    int skip2 = spider_pool_last_skipped();

    fprintf(stderr, "[spider-test] Welle: bei Punkt 0 -> %d gespawnt, %d "
                    "ausgelassen | bei Punkt 2 -> %d gespawnt, %d ausgelassen  %s\n",
            made0, skip0, made2, skip2,
            (made0 == 3 && skip0 == 0 && made2 == 3 && skip2 == 2)
                ? "drei, und die naechste Ecke bleibt leer" : "ABWEICHUNG");

    /* 9. Der Zaehler laeuft nur, solange nichts aktiv ist. */
    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    g_active = 0; g_tracked = -1; g_wave_timer = 0;
    int t0 = spider_pool_tick(near0);          /* setzt den Zaehler */
    int armed = g_wave_timer;
    g_active = 1;                              /* jetzt ist eine aktiv */
    int t_busy = spider_pool_tick(near0);
    int held = g_wave_timer;
    fprintf(stderr, "[spider-test] Zaehler: erst %d (Welle=%d), mit aktiver "
                    "Spinne %d (Welle=%d)  %s\n",
            armed, t0, held, t_busy,
            (armed == SPIDER_WAVE_TICKS && !t0 && held == armed && !t_busy)
                ? "laeuft nur im Leerlauf" : "ABWEICHUNG");

    /* 10. Der Satz ist die Wahrheit: eine Aenderung an +0x04 muss beim
     *     naechsten Tick im Objekt ankommen -- und ohne Tick NICHT. */
    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    spider_pool_spawn_wave(near0);
    ObjectManager *m2 = objman_get_global();
    int hb = g_slot[0].body;
    GameObject *ob = (m2 && hb >= 0 && hb < m2->count) ? m2->slots[hb] : NULL;

    spider_pool_set_position(0, 4242.0f, 77.0f, -1313.0f);
    float before = ob ? ob->pos[0] : -1.0f;      /* noch nicht uebernommen */
    g_active = 0; g_tracked = -1;                /* damit der Tick laeuft */
    spider_pool_tick(near0);
    float after = ob ? ob->pos[0] : -1.0f;

    fprintf(stderr, "[spider-test] Satz->Objekt: Satz x=4242, Objekt vor dem "
                    "Tick %.0f, danach %.0f  %s\n", before, after,
            (ob && before != 4242.0f && after == 4242.0f)
                ? "das Objekt folgt dem Satz, und zwar erst im Tick"
                : "ABWEICHUNG");

    /* 11. Die Ausrichtung: normalisiert auf -pi..+pi, und je Bild ins
     *     Objekt. Zwei Arme, weil ein Wert AUSSERHALB und einer INNERHALB
     *     des Bereichs verschiedene Zweige der Schleife nehmen. */
    g_slot[0].state = 10;                    /* sonst dreht der Streifzug mit */
    spider_pool_set_facing(0,  7.0f);        /* 7.0 - 2pi = 0.7168 */
    float w_hi = spider_pool_facing(0);
    spider_pool_set_facing(0, -4.0f);        /* -4.0 + 2pi = 2.2832 */
    float w_lo = spider_pool_facing(0);
    spider_pool_set_facing(0,  1.0f);        /* schon im Bereich */
    float w_in = spider_pool_facing(0);
    g_active = 0; g_tracked = -1;
    spider_pool_tick(near0);
    float rot = ob ? ob->rot[1] : -99.0f;

    fprintf(stderr, "[spider-test] Winkel: 7.0->%.4f  -4.0->%.4f  1.0->%.4f, "
                    "Objekt rot[1]=%.4f  %s\n", w_hi, w_lo, w_in, rot,
            (fabsf(w_hi - 0.7168f) < 0.001f && fabsf(w_lo - 2.2832f) < 0.001f &&
             fabsf(w_in - 1.0f) < 0.001f && fabsf(rot - 1.0f) < 0.001f)
                ? "beide Richtungen gewickelt, Innenwert unberuehrt, Objekt folgt"
                : "ABWEICHUNG");

    /* 12. Die Bodenanhaftung. Zwei Arme: der Satzwert nach dem Tick muss
     *     `boden + SPIDER_GROUND_OFFSET` sein, und ohne Bodendaten darf er
     *     sich NICHT veraendern -- „keine Kollision geladen" und „Boden
     *     liegt zufaellig auf Spawnhoehe" sehen sonst gleich aus. */
    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    spider_pool_spawn_wave(near0);
    float y_spawn = g_slot[0].pos[1];
    float ground = 0.0f;
    int have = g_ground_fn && g_ground_fn(g_slot[0].pos[0], g_slot[0].pos[2], &ground);
    g_active = 0; g_tracked = -1;
    spider_pool_tick(near0);
    float y_after = g_slot[0].pos[1];

    if (have)
        fprintf(stderr, "[spider-test] Boden: Spawn Y=%.1f, Boden %.1f, nach dem "
                        "Tick %.1f (= Boden + %.1f)  %s\n",
                y_spawn, ground, y_after, SPIDER_GROUND_OFFSET,
                (fabsf(y_after - (ground + SPIDER_GROUND_OFFSET)) < 0.01f)
                    ? "angeheftet" : "ABWEICHUNG");
    else
        fprintf(stderr, "[spider-test] Boden: keine .ACT-Kollision geladen, "
                        "Y bleibt %.1f  %s\n", y_after,
                (fabsf(y_after - y_spawn) < 0.01f)
                    ? "unveraendert, wie es sein muss" : "ABWEICHUNG");

    /* 13. Die Bahn: mit gesetztem Schalter wandert die Position je Tick um
     *     600/30 = 20 Einheiten in Blickrichtung, ohne ihn gar nicht.
     *     Beide Arme, weil der DC seinen Schalter beim Anlegen auf 0 setzt
     *     und „bewegt sich nicht" der NORMALFALL ist -- ein Test nur mit
     *     eingeschalteter Bewegung wuerde das nie bemerken. */
    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    spider_pool_spawn_wave(near0);
    g_active = 0; g_tracked = -1;

    spider_pool_set_facing(0, 0.0f);          /* nach +Z */
    g_slot[0].state = 10;                     /* nur Zustand 10 laeuft so */
    spider_pool_set_moving(0);
    float z0 = g_slot[0].pos[2];
    spider_pool_tick(near0);
    float z_still = g_slot[0].pos[2];

    spider_pool_set_moving(1);
    spider_pool_tick(near0);
    float z_moved = g_slot[0].pos[2];
    float step = SPIDER_SPEED_PER_SEC / (float)(60 >> 1);

    fprintf(stderr, "[spider-test] Bahn: Schalter aus %.1f -> %.1f, an -> %.1f "
                    "(Schritt %.1f)  %s\n", z0, z_still, z_moved, step,
            (fabsf(z_still - z0) < 0.01f &&
             fabsf(z_moved - (z_still + step)) < 0.01f)
                ? "ohne Schalter keinen Zoll, mit Schalter genau einen Schritt"
                : "ABWEICHUNG");
    spider_pool_set_moving(0);

    /* ---------------------------------------------------------------- */
    /* Der Streifzug (todo.md 507). Vier Messungen, jede mit Kontrollarm. */
    /* Eigener Pfad, damit der Test nicht davon abhaengt, ob dieses Level */
    /* einen `Spiders_Path` hat -- der alte wird danach zurueckgelegt.    */
    /* ---------------------------------------------------------------- */
    SpiderPathPoint path_saved[SPIDER_PATH_MAX];
    int path_count_saved = g_path_count;
    memcpy(path_saved, g_path, sizeof(g_path));

    /* Eine Kette A(0) -- B(1) -- C(2) auf der Z-Achse, 1000 auseinander. */
    SpiderPathPoint chain[3];
    memset(chain, 0, sizeof(chain));
    for (int i = 0; i < 3; i++) { chain[i].pos[2] = (float)i * 1000.0f; }
    chain[0].link_count = 1; chain[0].links[0] = 1;
    chain[1].link_count = 2; chain[1].links[0] = 0; chain[1].links[1] = 2;
    chain[2].link_count = 1; chain[2].links[0] = 1;
    spider_pool_set_path(chain, 3);

    SpiderGroundFn ground_saved = g_ground_fn;
    g_ground_fn = NULL;              /* sonst zieht der Boden Y mit */

    for (int i = 0; i < SPIDER_SLOTS; i++) g_slot[i].alive = 0;
    g_active = 0; g_tracked = -1;
    int pk = spider_pool_spawn(0.0f, 0.0f, 0.0f);   /* auf A */

    /* 14. Ankunftsradius: 1600 ist ein QUADRAT und misst nur XZ, also 40
     *     Einheiten. Zwei Arme -- bei 50 darf der Index NICHT weiterlaufen,
     *     bei 30 muss er. Ohne den ersten Arm waere "1600 Einheiten" mit
     *     jeder Messung vereinbar, weil dann immer weitergeschaltet wird. */
    g_slot[pk].state = 3;
    g_slot[pk].path_pt = 1; g_slot[pk].prev_pt = 0;
    g_slot[pk].pos[0] = 0.0f; g_slot[pk].pos[1] = 0.0f; g_slot[pk].pos[2] = 950.0f;
    g_slot[pk].facing = 0.0f;                       /* schon auf B ausgerichtet */
    spider_pool_tick(near0);
    int pt_far = g_slot[pk].path_pt;

    g_slot[pk].path_pt = 1; g_slot[pk].prev_pt = 0;
    g_slot[pk].pos[2] = 970.0f;
    g_slot[pk].facing = 0.0f;
    spider_pool_tick(near0);
    int pt_near = g_slot[pk].path_pt;

    fprintf(stderr, "[spider-test] Ankunft: 50 Einheiten entfernt -> Punkt %d, "
                    "30 entfernt -> Punkt %d  %s\n", pt_far, pt_near,
            (pt_far == 1 && pt_near == 2)
                ? "der Radius ist 40, nicht 1600" : "ABWEICHUNG");

    /* 15. Kein sofortiges Umkehren: von A nach B angekommen, muss C kommen
     *     -- nie wieder A. Zwanzig Laeufe, weil der DC hier wuerfelt; ein
     *     einzelner Lauf koennte C auch zufaellig treffen. */
    int back = 0;
    for (int k = 0; k < 20; k++) {
        g_slot[pk].path_pt = 1; g_slot[pk].prev_pt = 0;
        g_slot[pk].pos[2] = 1000.0f;
        g_slot[pk].facing = 0.0f;
        spider_pool_tick(near0);
        if (g_slot[pk].path_pt == 0) back++;
    }
    fprintf(stderr, "[spider-test] Zufallsweg: aus A nach B angekommen, in "
                    "%d von 20 Laeufen zurueck nach A  %s\n", back,
            (back == 0) ? "keine Kehrtwende" : "ABWEICHUNG");

    /* 16. Erst drehen, dann laufen. Ziel liegt 90 Grad neben der
     *     Blickrichtung: der erste Tick darf die Position NICHT anfassen
     *     und muss `facing` um genau 0,1 drehen. Kontrollarm: mit bereits
     *     passender Blickrichtung laeuft derselbe Aufbau sofort los. */
    g_slot[pk].path_pt = 2; g_slot[pk].prev_pt = 1;
    g_slot[pk].pos[0] = 0.0f; g_slot[pk].pos[1] = 0.0f; g_slot[pk].pos[2] = 0.0f;
    g_slot[pk].prev_pos[2] = 0.0f;
    g_slot[pk].facing = 1.5707964f;                 /* nach +X, Ziel liegt +Z */
    spider_pool_tick(near0);
    float turn_z = g_slot[pk].pos[2], turn_f = g_slot[pk].facing;

    g_slot[pk].path_pt = 2; g_slot[pk].prev_pt = 1;
    g_slot[pk].pos[2] = 0.0f; g_slot[pk].prev_pos[2] = 0.0f;
    g_slot[pk].facing = 0.0f;                       /* schon richtig */
    spider_pool_tick(near0);
    float walk_z = g_slot[pk].pos[2];

    /* 150/30 = 5, und halb, weil +0x10 vor dem Zustand geschrieben wird: 2,5. */
    float half = SPIDER_PATROL_PER_SEC / (float)(60 >> 1) * 0.5f;
    fprintf(stderr, "[spider-test] Streifzug: quer -> Z %.2f, Winkel %.4f | "
                    "ausgerichtet -> Z %.2f (halber Schritt %.2f)  %s\n",
            turn_z, turn_f, walk_z, half,
            (fabsf(turn_z) < 0.001f &&
             fabsf(turn_f - (1.5707964f - SPIDER_TURN_RATE)) < 0.001f &&
             fabsf(walk_z - half) < 0.01f)
                ? "beim Drehen kein Schritt, danach der halbe"
                : "ABWEICHUNG");

    /* 17. Der halbe Schritt ist KEIN Anlauf -- er ist der Normalfall.
     *     FUN_8c0b5738 kopiert +0x04 nach +0x10 ganz am Anfang, VOR der
     *     Zustandsentscheidung, und Zustand 3 liest +0x10, BEVOR er etwas
     *     bewegt. Der Abstand ist also immer 0, die Bedingung `< 1.0` immer
     *     wahr, der Vollschritt-Zweig aus Zustand 3 unerreichbar.
     *
     *     Zwei Arme, und der zweite ist der Beleg: durch den Tick bleibt es
     *     bei 2,5 je Bild; ruft man `patrol()` direkt mit einer echten
     *     Vorbildposition, kommen 5,0 heraus. Der Zweig ist da, er wird nur
     *     nie erreicht. Ohne diesen Arm sahen "Zweig tot" und "Zweig falsch
     *     nachgebaut" gleich aus. */
    float z_a = g_slot[pk].pos[2];
    spider_pool_tick(near0);
    float z_b = g_slot[pk].pos[2];
    float full = SPIDER_PATROL_PER_SEC / (float)(60 >> 1);

    g_slot[pk].path_pt = 2; g_slot[pk].prev_pt = 1;
    g_slot[pk].pos[2] = 0.0f; g_slot[pk].facing = 0.0f;
    g_slot[pk].prev_pos[0] = 0.0f; g_slot[pk].prev_pos[1] = 0.0f;
    g_slot[pk].prev_pos[2] = -100.0f;        /* als waere sie schon gelaufen */
    patrol(&g_slot[pk]);
    float z_forced = g_slot[pk].pos[2];

    fprintf(stderr, "[spider-test] Schrittweite: 1. Tick %.2f, 2. Tick %.2f, "
                    "mit echter Vorbildposition %.2f (halb %.2f, voll %.2f)  %s\n",
            walk_z, z_b - z_a, z_forced, half, full,
            (fabsf(walk_z - half) < 0.01f && fabsf((z_b - z_a) - half) < 0.01f &&
             fabsf(z_forced - full) < 0.01f)
                ? "durch den Tick immer halb -- der Vollschritt ist aus "
                  "Zustand 3 unerreichbar"
                : "ABWEICHUNG");

    g_ground_fn = ground_saved;
    memcpy(g_path, path_saved, sizeof(g_path));
    g_path_count = path_count_saved;

    memcpy(g_slot, saved, sizeof(saved));
    g_enabled = s_en; g_tracked = s_tr; g_active = s_ac;
    g_wave_timer = 0; g_last_skipped = -1;
}
