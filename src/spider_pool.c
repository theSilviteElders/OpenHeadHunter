/* spider_pool.c -- siehe spider_pool.h fuer die Grundwahrheit. */

#include "spider_pool.h"
#include "game_mode.h"
#include "hero_body.h"
#include "dc_rng.h"   /* (1211) */
#include "object.h"
#include "video_mode.h"
#include "root_motion.h"   /* (1280) the leap is the JUMP clip's POS2 */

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
    RootMotionState rm; /* (1280) was die Sprungklammer schon bewegt hat */
} SpiderSlot;

static SpiderSlot g_slot[SPIDER_SLOTS];
static int g_enabled;                    /* DAT_8c151bf8 */
static int g_tracked = -1;               /* _DAT_8c25c1fc */
static int g_active;                     /* DAT_8c151bf0 */
static int g_wave_timer;                 /* _DAT_8c25c1f8 */
static int g_last_skipped = -1;
static SpiderGroundFn g_ground_fn;
static SpiderLosFn    g_los_fn;
static SpiderKilledFn g_killed_fn;
static int            g_in_selftest;     /* runs while the level loads, in mode 10 */
static SpiderEventFn  g_event_fn;        /* (1783) */
static SpiderHitFn    g_hit_fn;
static float    g_steer;                 /* axis 8 - axis 7, right positive */
static int      g_a_pressed;             /* held until the next logic tick */
static float    g_eye[3], g_eye_yaw;
static unsigned g_eye_serial;
/* Die vier Klammern des .AAD, nach Namen aufgeloest (todo.md 510). */
static int g_clip_move = -1, g_clip_elec = -1, g_clip_jump = -1, g_clip_act = -1;
static int g_moving;                     /* _DAT_8c25c204 */
static int g_attached;                   /* _DAT_8c25c104 -- zwei
                                          * Schreiber, kein Leser */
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
 * dokumentiert -- also 60 >> 1 = 30 Ticks/s, mal 5 = fuenf Sekunden.
 *
 * Seit (522) kommt die Rate aus `video_tick_rate()` statt aus einer
 * gedoppelten 60: `DAT_8c149f5c` ist die 60-Hz-Flagge, und `API[533]`
 * schaltet sie. Bei der Vorgabe (60 Hz) aendert sich nichts. */
#define SPIDER_RESET_TICKS (video_tick_rate() * 5)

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
void spider_pool_set_los_fn(SpiderLosFn fn)       { g_los_fn = fn; }
void spider_pool_set_killed_fn(SpiderKilledFn fn) { g_killed_fn = fn; }

void spider_pool_set_clips(int move, int electrified, int jump, int activate)
{
    g_clip_move = move; g_clip_elec = electrified;
    g_clip_jump = jump; g_clip_act  = activate;
    fprintf(stderr, "[spider] Klammern: MOVE=%d ELECTRIFIED=%d JUMP=%d ACTIVATE=%d\n",
            g_clip_move, g_clip_elec, g_clip_jump, g_clip_act);
}

/* Welche Klammer ein Zustand spielt -- siehe spider_pool.h. */
int spider_pool_clip_of(int state)
{
    switch (state) {
    case 1:            return g_clip_act;    /* FUN_8c0b630e: Klammer 3 */
    case 3: case 4:    return g_clip_move;   /* beide Bloecke: Klammer 0 */
    case 6:            return g_clip_elec;   /* Klammer 1 */
    case 7: case 11:   return g_clip_jump;   /* beide Bloecke: Klammer 2 */
    default:           return -1;            /* 5, 9 spielen nichts */
    }
}

/* FUN_8c0207f8(koerper) + FUN_8c0204e8(koerper, N). Der Port blendet dabei
 * ueber (`obj_blend_to_clip`), der DC schneidet hart -- eine bewusste
 * Abweichung dieses Ports, dieselbe wie bei jedem anderen Klammerwechsel. */
static void play_clip(int i, int clip)
{
    if (clip < 0 || i < 0 || i >= SPIDER_SLOTS) return;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    int h = g_slot[i].body;
    if (h < 0 || h >= mgr->count) return;
    GameObject *o = mgr->slots[h];
    if (!o || !o->anim) return;
    obj_blend_to_clip(o, clip);
}

void spider_pool_set_event_fn(SpiderEventFn fn) { g_event_fn = fn; }
void spider_pool_set_hit_fn(SpiderHitFn fn)     { g_hit_fn = fn; }

void spider_pool_control(float steer, int a_pressed)
{
    g_steer = steer;
    if (a_pressed) g_a_pressed = 1;
}

int spider_pool_eye(float eye[3], float *yaw, unsigned *serial)
{
    if (g_tracked < 0) return 0;
    memcpy(eye, g_eye, sizeof g_eye);
    *yaw = g_eye_yaw; *serial = g_eye_serial;
    return 1;
}

static void spider_event(int i, int what, int on) { if (g_event_fn) g_event_fn(i, what, on); }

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
    g_attached = 0;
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

/* (659) Is this objman handle one of the pool's bodies or collision
 * objects?  The pool moves them itself (FUN_8c0b5738 ground-snaps against
 * its own probe); object.c's character physics must leave them alone. */
int spider_pool_owns(int handle)
{
    for (int i = 0; i < SPIDER_SLOTS; i++)
        if (g_slot[i].body == handle || g_slot[i].coll == handle) return 1;
    return 0;
}
static int kill_slot(int i);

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

    /* FUN_8c0207f8(body) + FUN_8c0204e8(body, 3) -- Klammer 3, und das
     * Manifest nennt sie ACTIVATE (todo.md 510). */
    play_clip(i, g_clip_act);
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
    g_a_pressed = 0; g_steer = 0.0f;         /* (1783) */
    memcpy(g_eye, g_slot[i].pos, sizeof g_eye); g_eye_yaw = g_slot[i].facing; g_eye_serial++;
    g_moving = 0;                            /* _DAT_8c25c204 = 0 -- FUN_8c0b6876
                                              * loescht den Bahnschalter selbst */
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
        spider_event(slot, 0, 0);   /* (1783) FUN_8c0b630e, for every spawn */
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
        /* FUN_8c0b6cc4(0, n), n = the link count (0x8c0b55de mov.w @(16,r14)):
         * hi is INCLUDED, so the DC reads one u16 PAST the list with
         * chance 1/(n+1) -- whatever follows in memory (1211, recomp/bench).
         * The port keeps to the list. */
        next = p->links[dc_rand_range(0, p->link_count - 1)];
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

    float step = SPIDER_PATROL_PER_SEC / (float)video_tick_rate();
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

/* Zustand 4: 0x8c0b5c58..0x8c0b5dca -- baugleich mit dem Streifzug, aber
 * das Ziel ist der Held. Siehe spider_pool.h, "DIE VERFOLGUNG". */
static void chase(SpiderSlot *s, const float hero[3])
{
    s->facing = wrap_angle(s->facing);
    float d = wrap_angle(atan2f(hero[0] - s->pos[0], hero[2] - s->pos[2]) - s->facing);
    if (fabsf(d) > SPIDER_CHASE_TURN_RATE) {
        s->facing = wrap_angle(s->facing + (d < 0.0f ? -SPIDER_CHASE_TURN_RATE
                                                     :  SPIDER_CHASE_TURN_RATE));
        return;                 /* erst drehen, in diesem Bild kein Schritt */
    }
    /* Innerhalb 0,2 rad wird der Rest exakt ausgeglichen -- der Streifzug
     * tut das nicht, hier steht es bei 0x8c0b5cf8. */
    s->facing += d;

    /* Der Halbierungszweig ist auch hier tot (`+0x10` steht auf `+0x04`),
     * nur andersherum gebaut: der genommene Zweig rechnet K*2/2 = K, der
     * andere K*2. Also volle 150/(fps>>1) = 5 je Tick. */
    float step = SPIDER_CHASE_PER_SEC / (float)video_tick_rate();
    float vx = hero[0] - s->pos[0], vy = hero[1] - s->pos[1], vz = hero[2] - s->pos[2];
    float len2 = vx * vx + vy * vy + vz * vz;
    if (len2 <= 0.0f) return;
    float k = step / sqrtf(len2);
    s->pos[0] += vx * k;
    s->pos[1] += vy * k;
    s->pos[2] += vz * k;
}

/* Zustand 9: die Spinne sinkt, bis sie den Boden erreicht, und geht dann
 * in den Streifzug ueber. Rueckgabe: der neue Wunschzustand. */
static int descend(SpiderSlot *s)
{
    float h;
    if (!g_ground_fn || !g_ground_fn(s->pos[0], s->pos[1], s->pos[2], &h))
        return 9;                       /* ohne Boden kein Ziel: haengen bleiben */
    s->pos[1] -= SPIDER_DESCENT_PER_TICK;
    if (h >= s->pos[1]) { s->pos[1] = h; return 3; }
    return 9;
}

/* (1785) States 7, 9 and 11 skip the ground snap (0x8c0b6244) and the record
 * is the body's matrix position, so the JUMP clip's height (2.7 -> 109 -> 2.7)
 * is part of it: that is how the jump meets the Bank's door at mid height.
 * HH_SPIDER_JUMP_FLAT=1 = alt. */
static int jump_axes(void)
{
    static int flat = -1;
    if (flat < 0) { const char *e = getenv("HH_SPIDER_JUMP_FLAT"); flat = e && e[0] == '1'; }
    return flat ? (RM_X | RM_Z) : (RM_X | RM_Y | RM_Z);
}

/* Zustand 7, 0x8c0b5e20 -- der Sprung.  (1280) jetzt mit Bewegung:
 *   0x8c0b5e64: gelenkt wird nur, solange der Bildzaehler der Klammer
 *     koerper[0x1da] < (int)(0.5 + 12 * 1.0) = 12 ist;
 *   die Animation (Klammer 2 = JUMP, 38 Bilder, POS2-Summe lokal z +313.7)
 *     traegt die Koerpermatrix -- im Port root_motion_step() auf den
 *     Koerper, nur X/Z (die Hoehe heftet FUN_8c0b5738 jedes Bild an den
 *     Boden);
 *   0x8c0b5ec4: FUN_8c045000(_col, koerper, &satz+0x10, 0x400, 15.0) faehrt
 *     die Kugel vom Vorbild dorthin, die Rueckgabe wird NICHT gelesen;
 *   0x8c0b5ef0: FUN_8c09aeb2(koerper+8, &satz+4) -- die Position zurueck
 *     in den Satz.
 * HH_SPIDER_LEAP=0 = alt (nur Lenkung, Tor immer offen). */
static void leap(int i, const float hero[3])
{
    SpiderSlot *s = &g_slot[i];
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_SPIDER_LEAP"); on = !(e && e[0] == '0'); }
    ObjectManager *mgr = objman_get_global();
    GameObject *b = (on && mgr && s->body >= 0 && s->body < mgr->count) ? mgr->slots[s->body] : NULL;
    const AoaClip *cl = (b && b->anim && b->anim_clip >= 0 && b->anim_clip < b->anim->clip_count)
                        ? &b->anim->clips[b->anim_clip] : NULL;
    int frame = cl ? (int)(b->anim_time * (float)cl->fps) : 0;
    if (frame < video_ticks(12)) {                      /* (1975) the 25-fps take at 50 Hz */
        s->facing = wrap_angle(s->facing);
        float d = wrap_angle(atan2f(hero[0] - s->pos[0], hero[2] - s->pos[2]) - s->facing);
        /* FUN_8c0b5174: clamp(&d, -0.2, +0.2). Als Klemmung geschrieben gleicht
         * sie den Rest bei |d| < 0,2 in einem Ausdruck exakt aus. */
        if (d < -SPIDER_LEAP_TURN_CLAMP) d = -SPIDER_LEAP_TURN_CLAMP;
        if (d >  SPIDER_LEAP_TURN_CLAMP) d =  SPIDER_LEAP_TURN_CLAMP;
        s->facing += d;
    }
    if (!b) return;
    b->pos[0] = s->pos[0]; b->pos[1] = s->pos[1]; b->pos[2] = s->pos[2];
    b->rot[1] = s->facing;
    root_motion_step(b, &s->rm, 0, jump_axes());
    const GameObject *self = (s->coll >= 0 && s->coll < mgr->count) ? mgr->slots[s->coll] : NULL;
    float to[3] = { b->pos[0], b->pos[1], b->pos[2] }, res[3];
    walk_sweep_point(self, s->prev_pos, to, 15.0f, 0x400u, res);
    memcpy(s->pos, res, sizeof res);
    if (getenv("HH_SPIDER_LEAP_TRACE"))
        fprintf(stderr, "[spider] Platz %d Sprung Bild %d: Ziel (%.1f, %.1f) -> (%.1f, %.1f), Blick %.2f\n",
                i, frame, to[0], to[2], res[0], res[2], s->facing);
}

/* Zustand 5, 0x8c0b5f34 -- der Angriff, und er ist ein Tod. */
static void attack(int i)
{
    if (g_tracked >= 0 && g_tracked != i) {
        int t = g_tracked;
        if (kill_slot(t) == 1 && g_killed_fn) g_killed_fn(t, 1, 1);
    }
    int r = kill_slot(i);
    if (r >= 0 && g_killed_fn) g_killed_fn(i, r == 1, 1);
    g_attached = 1;                 /* _DAT_8c25c104 = 1 */
    fprintf(stderr, "[spider] Platz %d hat den Helden erreicht -- Zustand 5\n", i);
}

/* Der Zustandswaehler, 0x8c0b57bc..0x8c0b59b4. Siehe spider_pool.h. */
static int pick_state(SpiderSlot *s, const float hero[3])
{
    int want = 3;

    /* Die Sichtlinie zielt auf den Helden mit seiner Y auf Boden + 8.0
     * (`_DAT_8c0b5838`), nicht auf seine tatsaechliche Hoehe. */
    float target[3] = { hero[0], hero[1], hero[2] };
    float gy;
    if (g_ground_fn && g_ground_fn(hero[0], hero[1], hero[2], &gy))
        target[1] = gy + SPIDER_GROUND_OFFSET;
    if (!g_los_fn || g_los_fn(s->pos, target))
        want = 4;                       /* nichts im Weg -> gesichtet */

    float dx = s->pos[0] - hero[0], dz = s->pos[2] - hero[2];
    float d2 = dx * dx + dz * dz;       /* FUN_8c011574: QUADRAT, nur XZ */

    switch (s->state) {
    case 7:
        if (d2 < SPIDER_ATTACK_DIST2) { want = 5; break; }
        want = s->state;
        break;
    case 5: case 1:
        want = s->state;
        break;
    case 2: case 8:
        want = 3;
        break;
    case 4:
        if (want == 4 && d2 < SPIDER_CLOSE_DIST2) want = 7;
        break;
    case 10: want = 10; break;
    case 11: want = 11; set_visible(s->body, 1); break;
    case 9:  want = 9;  break;
    default: break;             /* 0, 3, 6: der Sichtlinienbefund bleibt */
    }

    /* Der Timer schlaegt alles -- 0x8c0b59b4. */
    if (s->timer > 0) { want = 6; s->timer--; }
    return want;
}

/* (1783) FUN_8c0b65d0, 0x8c0b668e..0x8c0b680e: the pad half, for the tracked
 * spider in state 10. */
static void control_tick(void)
{
    int a = g_a_pressed;
    g_a_pressed = 0;
    if (g_tracked < 0 || g_slot[g_tracked].state != 10) return;
    SpiderSlot *s = &g_slot[g_tracked];
    s->facing += g_steer * (g_moving ? 0.035f : 0.14f);        /* 0x8c0b6764 / 0x8c0b6768 */
    if (a && g_moving) {
        s->state = 11;
        set_visible(s->body, 1);
        play_clip(g_tracked, g_clip_jump);
        root_motion_reset(&s->rm);
        fprintf(stderr, "[spider] Platz %d springt bei (%.0f, %.0f, %.0f)\n", g_tracked, s->pos[0], s->pos[1], s->pos[2]);
    } else if (a) {
        g_moving = 1;
        fprintf(stderr, "[spider] Platz %d laeuft los\n", g_tracked);
    }
    memcpy(g_eye, s->pos, sizeof g_eye);                        /* -> camera +0x148, +0x154 */
    g_eye_yaw = s->facing;
    g_eye_serial++;
}

/* (1783) State 11, 0x8c0b6124: the JUMP clip carries it (the record is read
 * back from the body at 0x8c0b57a8), and the straight line from the last
 * position is tested with mask 0x400. An object ends it with mask 5, a wall
 * with mask 1. Returns 1 when it is gone. */
static int fly(int i)
{
    SpiderSlot *s = &g_slot[i];
    ObjectManager *mgr = objman_get_global();
    GameObject *b = (mgr && s->body >= 0 && s->body < mgr->count) ? mgr->slots[s->body] : NULL;
    if (b) {
        b->pos[0] = s->pos[0]; b->pos[1] = s->pos[1]; b->pos[2] = s->pos[2];
        b->rot[1] = s->facing;
        root_motion_step(b, &s->rm, 0, jump_axes());
        memcpy(s->pos, b->pos, sizeof s->pos);
    }
    int hit = g_hit_fn ? g_hit_fn(s->prev_pos, s->pos) : 0;
    if (!hit) return 0;
    fprintf(stderr, "[spider] Platz %d: Sprung trifft %s bei (%.0f, %.0f, %.0f)\n", i, hit == 5 ? "ein Objekt" : "die Welt",
            s->pos[0], s->pos[1], s->pos[2]);
    kill_slot(i);
    g_tracked = -1;
    if (g_killed_fn) g_killed_fn(i, 1, hit);
    return 1;
}

/* FUN_8c0b65d0s Zaehlerhaelfte. */
int spider_pool_tick(const float player_pos[3])
{
    if (spider_pool_count() == 0) return 0;      /* kein Vorrat */
    /* (1786) 0x8c0b65e8: DAT_8c151bf8 == 0 (API[540](0)) ends the whole tick,
     * the wave timer with it. The port went on sending waves after the Bank's
     * door was open. HH_SPIDER_ENABLE_OLD=1 = alt. */
    static int en_old = -1;
    if (en_old < 0) { const char *e = getenv("HH_SPIDER_ENABLE_OLD"); en_old = e && e[0] == '1'; }
    if (!g_enabled && !en_old && !g_in_selftest) return 0;
    control_tick();                              /* (1783) */

    /* FUN_8c0b5738: erst die Hoehe an den Boden heften, dann den Satz ins
     * Objekt schreiben -- beides je Bild. Die Reihenfolge zaehlt, weil der
     * DC die Anhaftung am SATZ macht (`*(float *)(slot + 8) = boden +
     * offset`) und nicht am Objekt; ein objektseitiger ground-snap wuerde
     * von push_position() im naechsten Bild wieder ueberschrieben. */
    for (int i = 0; i < SPIDER_SLOTS; i++) {
        if (!g_slot[i].alive) continue;
        if (game_mode_get() == 10 && !g_in_selftest) continue;   /* (1783) 0x8c0b574c: a message box stops them */

        /* FUN_8c0b5738 sichert +0x04 nach +0x10, bevor irgendein Zustand
         * laeuft -- der Streifzug misst daran seinen Anlauf. */
        g_slot[i].prev_pos[0] = g_slot[i].pos[0];
        g_slot[i].prev_pos[1] = g_slot[i].pos[1];
        g_slot[i].prev_pos[2] = g_slot[i].pos[2];

        /* Erst waehlen, dann handeln, dann zurueckschreiben -- genau die
         * Reihenfolge von FUN_8c0b5738. */
        int want = pick_state(&g_slot[i], player_pos);

        {   /* (1783) the script's sounds, 0x8c0b57be..0x8c0b599a: event 0x1e
             * with 3 = chase, 4 = steered, 5 = patrol, 6 = jump */
            int st = g_slot[i].state;
            if (st != 4) spider_event(i, 3, 0);
            if (st != 10 && st != 11) spider_event(i, 4, 0);
            else spider_event(i, 5, 0);
            if (st == 7 || st == 11) spider_event(i, 6, 1);
            if (st == 4)  spider_event(i, 3, 1);
            if (st == 10) spider_event(i, 4, 1);
            if (want == 3) spider_event(i, 5, 1);
        }

        /* Jeder Block beginnt mit `if (zustand != N) { anim zurueck;
         * Klammer spielen }` -- hier einmal zentral, weil die Bedingung in
         * allen fuenf Bloecken dieselbe ist. */
        if (want != g_slot[i].state) play_clip(i, spider_pool_clip_of(want));
        if (want != g_slot[i].state) root_motion_reset(&g_slot[i].rm);   /* (1280) neue Klammer ab Bild 0 */

        switch (want) {
        case 3:  patrol(&g_slot[i]); break;
        case 4:  chase(&g_slot[i], player_pos); break;
        case 5:  attack(i); break;
        case 7:  leap(i, player_pos); break;
        case 9:  want = descend(&g_slot[i]); break;
        case 10:
            /* (0,0,1) um `facing` gedreht, mal 600/Tickrate.
             * `_DAT_8c25c204` schaltet nur diesen Zweig. */
            if (g_moving) {
                float step = SPIDER_SPEED_PER_SEC / (float)video_tick_rate();
                g_slot[i].pos[0] += sinf(g_slot[i].facing) * step;
                g_slot[i].pos[2] += cosf(g_slot[i].facing) * step;
            }
            {   /* (1275) 0x8c0b60bc: FUN_8c045000(_col, koll, &+0x10 (vorher),
                 * 0x400, 15.0) -- the course swept as a sphere of 15; blocked
                 * means it hit something: FUN_8c0b51f4(dieser, 1),
                 * FUN_8c073870(5) (mode 5), event 0x1e/10, tracked = -1 --
                 * the killed callback's was_tracked path.  HH_SPIDER_SWEEP=0 = off. */
                static int on = -1;
                if (on < 0) { const char *e = getenv("HH_SPIDER_SWEEP"); on = !(e && e[0] == '0'); }
                if (on) {
                    ObjectManager *mgr = objman_get_global();
                    const GameObject *self = (mgr && g_slot[i].coll >= 0 && g_slot[i].coll < mgr->count) ? mgr->slots[g_slot[i].coll] : NULL;
                    float res[3];
                    if (walk_sweep_point(self, g_slot[i].prev_pos, g_slot[i].pos, 15.0f, 0x400u, res)) {
                        memcpy(g_slot[i].pos, res, sizeof res);
                        fprintf(stderr, "[spider] Platz %d: Bahn bei (%.0f, %.0f, %.0f) blockiert -- Aufschlag, Modus 5, Ereignis 0x1e/10\n",
                                i, res[0], res[1], res[2]);
                        int r = kill_slot(i);
                        g_tracked = -1;
                        if (g_killed_fn) g_killed_fn(i, 1, 1);
                        (void)r;
                        continue;
                    }
                }
            }
            break;
        case 11: if (fly(i)) continue; break;   /* (1783) */
        default: break;     /* 1 und 6 sind gelesen und LEER; 2 und 8
                             * sind toter Code (kein Schreiber setzt sie) */
        }

        /* Fuer 7, 11 und 9 ueberspringt der DC die Bodenanheftung -- ohne
         * diese Ausnahme wuerde sie den Abstieg sofort wieder aufheben. */
        if (want != 7 && want != 11 && want != 9) {
            float y;
            if (g_ground_fn && g_ground_fn(g_slot[i].pos[0], g_slot[i].pos[1], g_slot[i].pos[2], &y))
                g_slot[i].pos[1] = y + SPIDER_GROUND_OFFSET;
        }
        push_position(i);
        g_slot[i].state = want;     /* die allerletzte Zeile der Funktion */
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
    /* FUN_8c0207f8(body) + FUN_8c0204e8(body, 0) -- Klammer 0, also MOVE.
     * Sie ist im selben Bild wieder weg: der Timer, den die Zeile darueber
     * setzt, schickt die Spinne in Zustand 6, und dessen Eintritt spielt
     * ELECTRIFIED. Nachgebaut wird trotzdem beides -- so steht es im ROM. */
    play_clip(i, g_clip_move);
    fprintf(stderr, "[spider] Platz %d zurueckgesetzt, Timer %d Ticks, bei (%.0f, %.0f, %.0f)\n", i, g_slot[i].timer, g_slot[i].pos[0], g_slot[i].pos[1], g_slot[i].pos[2]);
}

/* API[542] / FUN_8c0b69a4 */
/* FUN_8c0b51f4s Vorratsteil: `+0x00 = 0`, beide Unterobjekte unsichtbar,
 * `DAT_8c151bf0--`. Nicht dabei: der Eintrag in der Lock-on-Registratur
 * (`coll+0x1ec`, siehe [[project_perception_target_registry]]) und
 * `FUN_8c06ffbc`, der Toetungseffekt. Rueckgabe: 1, wenn es der verfolgte
 * war -- dann setzt der DC zusaetzlich Modus 5 und Ereignis 0x1e/10. */
static int kill_slot(int i)
{
    if (i < 0 || i >= SPIDER_SLOTS || !g_slot[i].alive) return -1;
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

int spider_pool_kill(int coll_handle)
{
    return kill_slot(find_by_coll(coll_handle));   /* -1 deckt beide Faelle */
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

/* Zwei Sichtlinien-Attrappen fuer den Selbsttest: der Waehler haengt an
 * ihr, also muss der Test beide Seiten stellen koennen. */
static int los_blocked(const float a[3], const float b[3]) { (void)a; (void)b; return 0; }
static int los_clear  (const float a[3], const float b[3]) { (void)a; (void)b; return 1; }

/* Merkzettel fuer den Toetungsrueckruf im Test. */
static int t_killed_n, t_killed_slot, t_killed_tracked;
static void killed_probe(int slot, int was_tracked, int reason)
{ t_killed_n++; t_killed_slot = slot; t_killed_tracked = was_tracked; }

static void selftest_run(void);
void spider_pool_selftest(void)
{
    SpiderEventFn ev = g_event_fn;
    g_in_selftest = 1; g_event_fn = NULL;
    selftest_run();
    g_in_selftest = 0; g_event_fn = ev;
}

static void selftest_run(void)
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
    g_slot[0].state = 3;      /* die Welle setzt 9, und 9 heftet nicht an */
    float y_spawn = g_slot[0].pos[1];
    float ground = 0.0f;
    int have = g_ground_fn && g_ground_fn(g_slot[0].pos[0], g_slot[0].pos[1], g_slot[0].pos[2], &ground);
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
    float step = SPIDER_SPEED_PER_SEC / (float)video_tick_rate();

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
    SpiderLosFn    los_saved    = g_los_fn;
    SpiderKilledFn killed_saved = g_killed_fn;
    g_ground_fn = NULL;              /* sonst zieht der Boden Y mit */
    g_los_fn    = los_blocked;       /* sonst waehlt der Waehler Zustand 4 */
    g_killed_fn = NULL;              /* kein Skriptereignis aus einem Test */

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
    float half = SPIDER_PATROL_PER_SEC / (float)video_tick_rate() * 0.5f;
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
    float full = SPIDER_PATROL_PER_SEC / (float)video_tick_rate();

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

    /* ---------------------------------------------------------------- */
    /* Der Zustandswaehler (todo.md 508).                                 */
    /* ---------------------------------------------------------------- */

    /* 18. Die Sichtlinie entscheidet ueber 3 gegen 4 -- und nur aus
     *     Zustand 3. Zwei Arme mit denselben Zahlen, nur die Attrappe
     *     wechselt; ohne den blockierten Arm waere "der Waehler schaut
     *     hin" nicht von "der Waehler waehlt immer 4" zu unterscheiden. */
    float hero[3] = { 0.0f, 0.0f, 3000.0f };     /* weit weg, Richtung +Z */
    g_slot[pk].state = 3; g_slot[pk].path_pt = 2; g_slot[pk].prev_pt = 1;
    g_slot[pk].pos[0] = 0.0f; g_slot[pk].pos[1] = 0.0f; g_slot[pk].pos[2] = 0.0f;
    g_slot[pk].prev_pos[2] = 0.0f; g_slot[pk].facing = 0.0f;
    g_los_fn = los_blocked;
    spider_pool_tick(hero);
    int st_blocked = g_slot[pk].state;
    float z_blocked = g_slot[pk].pos[2];

    g_slot[pk].state = 3; g_slot[pk].path_pt = 2; g_slot[pk].prev_pt = 1;
    g_slot[pk].pos[2] = 0.0f; g_slot[pk].prev_pos[2] = 0.0f; g_slot[pk].facing = 0.0f;
    g_los_fn = los_clear;
    spider_pool_tick(hero);
    int st_clear = g_slot[pk].state;
    float z_clear = g_slot[pk].pos[2];

    fprintf(stderr, "[spider-test] Sichtlinie: verdeckt -> Zustand %d, Schritt "
                    "%.2f | frei -> Zustand %d, Schritt %.2f  %s\n",
            st_blocked, z_blocked, st_clear, z_clear,
            (st_blocked == 3 && fabsf(z_blocked - half) < 0.01f &&
             st_clear == 4 && fabsf(z_clear - full) < 0.01f)
                ? "verdeckt streift (2,5), frei verfolgt (5,0)" : "ABWEICHUNG");

    /* 19. Die Leiter 4 -> 7 -> 5. Die Schwellen sind Quadrate: 14400 sind
     *     120 Einheiten, 400 sind 20. Vier Messungen, je Schwelle ein
     *     Innen- und ein Aussenwert -- eine Schwelle, die man nur von
     *     innen prueft, ist mit jedem Wert vereinbar. */
    g_los_fn = los_clear;
    int lad[4];
    struct { int from; float dist; } probe[4] = {
        { 4, 200.0f }, { 4, 100.0f }, { 7, 30.0f }, { 7, 10.0f }
    };
    for (int k = 0; k < 4; k++) {
        g_slot[pk].state = probe[k].from;
        g_slot[pk].pos[0] = 0.0f; g_slot[pk].pos[1] = 0.0f;
        g_slot[pk].pos[2] = 0.0f;
        g_slot[pk].prev_pos[2] = 0.0f;
        g_slot[pk].facing = 0.0f;
        float h[3] = { 0.0f, 0.0f, probe[k].dist };
        spider_pool_tick(h);
        lad[k] = g_slot[pk].state;
    }
    fprintf(stderr, "[spider-test] Leiter: 4 bei 200 -> %d, 4 bei 100 -> %d, "
                    "7 bei 30 -> %d, 7 bei 10 -> %d  %s\n",
            lad[0], lad[1], lad[2], lad[3],
            (lad[0] == 4 && lad[1] == 7 && lad[2] == 7 && lad[3] == 5)
                ? "120 und 20 Einheiten, beide Quadrate" : "ABWEICHUNG");

    /* 20. Der Abstieg: Zustand 9 sinkt 10 je Bild und heftet NICHT an den
     *     Boden an; beim Aufsetzen geht er in den Streifzug ueber. Der
     *     zweite Arm ist der eigentliche Beleg -- mit Bodenanheftung saehe
     *     "sinkt" und "steht auf dem Boden" im ersten Bild gleich aus. */
    g_ground_fn = ground_saved ? ground_saved : NULL;
    SpiderGroundFn probe_ground = NULL;
    (void)probe_ground;
    /* eigene Bodenattrappe: konstant 100.0 */
    extern int spider_test_ground(float x, float y, float z, float *out_y);
    g_ground_fn = spider_test_ground;

    /* Der letzte Arm von 19 endet in Zustand 5, und der TOETET seit (509).
     * Ohne diese Zeile ueberspringt der Tick den Platz und der Abstieg
     * misst drei unveraenderte Werte -- genau so ist es beim ersten Lauf
     * passiert. */
    g_slot[pk].alive = 1;
    g_slot[pk].state = 9;
    g_slot[pk].pos[0] = 0.0f; g_slot[pk].pos[1] = 125.0f; g_slot[pk].pos[2] = 0.0f;
    spider_pool_tick(hero);
    float y1 = g_slot[pk].pos[1]; int s1 = g_slot[pk].state;
    spider_pool_tick(hero);
    float y2 = g_slot[pk].pos[1]; int s2 = g_slot[pk].state;
    spider_pool_tick(hero);
    float y3 = g_slot[pk].pos[1]; int s3 = g_slot[pk].state;

    /* Der letzte Wert ist 108, nicht 100: das Bild, das aufsetzt, waehlt
     * schon Zustand 3, und fuer 3 laeuft die Bodenanheftung wieder --
     * Boden + 8.0. Die erste Fassung dieses Arms erwartete 100 und lag
     * falsch; die Reihenfolge im ROM ist Block, dann Anheftung, dann
     * Rueckschreiben. */
    fprintf(stderr, "[spider-test] Abstieg (Boden 100): %.1f -> %.1f -> %.1f, "
                    "Zustand %d -> %d -> %d  %s\n", y1, y2, y3, s1, s2, s3,
            (fabsf(y1 - 115.0f) < 0.01f && fabsf(y2 - 105.0f) < 0.01f &&
             fabsf(y3 - (100.0f + SPIDER_GROUND_OFFSET)) < 0.01f &&
             s1 == 9 && s2 == 9 && s3 == 3)
                ? "10 je Bild ohne Anheftung, beim Aufsetzen Streifzug + Boden+8"
                : "ABWEICHUNG");

    /* ---------------------------------------------------------------- */
    /* Die restlichen Bloecke (todo.md 509).                              */
    /* ---------------------------------------------------------------- */
    g_killed_fn = killed_probe;
    g_ground_fn = NULL;
    g_los_fn    = los_clear;

    /* 21. Zustand 5 ist ein Tod, und er nimmt den VERFOLGTEN mit. Zwei
     *     Arme: aus 7 bei 30 Einheiten passiert nichts, bei 10 stirbt die
     *     Spinne. Ohne den ersten Arm waere "der Angriff toetet" nicht von
     *     "Zustand 7 toetet immer" zu unterscheiden. */
    for (int k = 0; k < SPIDER_SLOTS; k++) g_slot[k].alive = 0;
    g_active = 0; g_tracked = -1;
    int sa = spider_pool_spawn(0.0f, 0.0f, 0.0f);
    int sb = spider_pool_spawn(500.0f, 0.0f, 0.0f);
    g_tracked = sb;                       /* b ist der Verfolgte */
    t_killed_n = 0; t_killed_slot = -1; t_killed_tracked = -1;

    g_slot[sa].state = 7; g_slot[sa].timer = 0;
    g_slot[sa].pos[0] = 0.0f; g_slot[sa].pos[1] = 0.0f; g_slot[sa].pos[2] = 0.0f;
    float far_hero[3] = { 0.0f, 0.0f, 30.0f };
    spider_pool_tick(far_hero);
    int far_state = g_slot[sa].state, far_alive = g_slot[sa].alive;
    int far_kills = t_killed_n;

    g_slot[sa].state = 7; g_slot[sa].timer = 0;
    g_slot[sa].pos[2] = 0.0f;
    float near_hero[3] = { 0.0f, 0.0f, 10.0f };
    spider_pool_tick(near_hero);

    fprintf(stderr, "[spider-test] Angriff: bei 30 Zustand %d lebt %d (%d Tote) | "
                    "bei 10 Zustand %d lebt %d, Verfolgter %d lebt %d, %d Tote, "
                    "letzter (Platz %d, verfolgt %d)  %s\n",
            far_state, far_alive, far_kills,
            g_slot[sa].state, g_slot[sa].alive, sb, g_slot[sb].alive,
            t_killed_n, t_killed_slot, t_killed_tracked,
            (far_state == 7 && far_alive && far_kills == 0 &&
             g_slot[sa].state == 5 && !g_slot[sa].alive && !g_slot[sb].alive &&
             t_killed_n == 2 && t_killed_slot == sa && t_killed_tracked == 0 &&
             g_tracked == -1)
                ? "erst bei 20 Einheiten, und der Verfolgte faellt mit"
                : "ABWEICHUNG");

    /* 22. Zustand 7 dreht mit einer KLEMMUNG und bewegt sich nicht. Zwei
     *     Arme, weil die Klemmung genau darin von der Verfolgung
     *     abweicht: ein grosser Fehler gibt 0,2, ein kleiner gibt den
     *     Fehler selbst -- die Verfolgung gaebe auch dort 0,2. */
    for (int k = 0; k < SPIDER_SLOTS; k++) g_slot[k].alive = 0;
    g_active = 0; g_tracked = -1;
    int c = spider_pool_spawn(0.0f, 0.0f, 0.0f);
    g_slot[c].state = 7; g_slot[c].timer = 0; g_slot[c].facing = 0.0f;
    g_slot[c].pos[0] = 0.0f; g_slot[c].pos[1] = 0.0f; g_slot[c].pos[2] = 0.0f;
    float side[3] = { 1000.0f, 0.0f, 0.0f };        /* +90 Grad, weit weg */
    spider_pool_tick(side);
    float f_big = g_slot[c].facing;
    float moved_x = g_slot[c].pos[0], moved_z = g_slot[c].pos[2];

    g_slot[c].state = 7; g_slot[c].facing = 0.0f;
    g_slot[c].pos[0] = 0.0f; g_slot[c].pos[2] = 0.0f;
    /* Ziel bei atan2(x, z) = 0.05 rad, weit genug fuer Zustand 7 */
    float small[3] = { 1000.0f * sinf(0.05f), 0.0f, 1000.0f * cosf(0.05f) };
    spider_pool_tick(small);
    float f_small = g_slot[c].facing;

    fprintf(stderr, "[spider-test] Sprungsteuerung: quer -> %.4f (Schritt %.2f/%.2f) | "
                    "0,05 daneben -> %.4f  %s\n",
            f_big, moved_x, moved_z, f_small,
            (fabsf(f_big - SPIDER_LEAP_TURN_CLAMP) < 0.001f &&
             fabsf(moved_x) < 0.001f && fabsf(moved_z) < 0.001f &&
             fabsf(f_small - 0.05f) < 0.001f)
                ? "geklemmt auf 0,2, kleiner Rest exakt, kein Schritt"
                : "ABWEICHUNG");

    /* 23. Der Ausgang aus Zustand 1 fuehrt ueber 6 -- und nur der Timer
     *     von API[539] oeffnet ihn. Vier Bilder, weil genau die Abfolge
     *     der Befund ist: ohne Timer bleibt 1 stehen. */
    g_los_fn = los_blocked;                 /* damit am Ende 3 herauskommt */
    g_slot[c].state = 1; g_slot[c].timer = 0; g_slot[c].alive = 1;
    spider_pool_tick(far_hero);
    int s_idle = g_slot[c].state;
    g_slot[c].timer = 2;                    /* API[539] setzt 150 */
    spider_pool_tick(far_hero);
    int s_t1 = g_slot[c].state, tm1 = g_slot[c].timer;
    spider_pool_tick(far_hero);
    int s_t2 = g_slot[c].state, tm2 = g_slot[c].timer;
    spider_pool_tick(far_hero);
    int s_out = g_slot[c].state;

    fprintf(stderr, "[spider-test] Ausgang aus 1: ohne Timer %d, dann %d (Timer %d), "
                    "%d (Timer %d), danach %d  %s\n",
            s_idle, s_t1, tm1, s_t2, tm2, s_out,
            (s_idle == 1 && s_t1 == 6 && tm1 == 1 && s_t2 == 6 && tm2 == 0 &&
             s_out == 3)
                ? "1 steht, der Timer schickt ueber 6 in den Streifzug"
                : "ABWEICHUNG");

    /* 24. Die Klammer folgt dem Zustand. Vier Messungen an EINEM Platz,
     *     weil "die Klammer steht auf 0" und "die Umschaltung greift nicht"
     *     bei einem einzigen Wert gleich aussehen. Der Zustand 5 am Ende
     *     ist der Kontrollpunkt: er hat KEINE Klammer, also darf sich nichts
     *     aendern -- ein Umschalter, der immer schaltet, faellt hier auf. */
    ObjectManager *m4 = objman_get_global();
    int hb4 = spider_pool_body(c);
    GameObject *ob4 = (m4 && hb4 >= 0 && hb4 < m4->count) ? m4->slots[hb4] : NULL;
    if (ob4 && ob4->anim && spider_pool_clip_of(3) >= 0) {
        g_los_fn = los_blocked;
        int seen[4];
        int st_seq[4] = { 3, 6, 7, 5 };
        for (int k = 0; k < 4; k++) {
            g_slot[c].alive = 1;
            g_slot[c].state = (k == 0) ? 1 : st_seq[k - 1];
            g_slot[c].timer = (st_seq[k] == 6) ? 5 : 0;
            g_slot[c].pos[0] = 0.0f; g_slot[c].pos[1] = 0.0f; g_slot[c].pos[2] = 0.0f;
            /* Zustand 7 -> 5 braucht den Helden in Reichweite. */
            float h[3] = { 0.0f, 0.0f, (st_seq[k] == 5) ? 10.0f : 3000.0f };
            if (st_seq[k] == 7) { g_slot[c].state = 4; g_los_fn = los_clear;
                                  h[2] = 100.0f; }
            if (st_seq[k] == 5) { g_slot[c].state = 7; g_los_fn = los_clear; }
            if (st_seq[k] == 3 || st_seq[k] == 6) g_los_fn = los_blocked;
            spider_pool_tick(h);
            seen[k] = ob4->anim_clip;
        }
        /* Geprueft wird der NAME der laufenden Klammer, nicht ihr Index.
         * Die erste Fassung verglich `seen[k]` gegen `spider_pool_clip_of()`
         * -- also den Port gegen seine eigene Ueberzeugung. Sie war gruen,
         * waehrend Zustand 6 in Wahrheit MOVE_1 spielte: jede der vier
         * .AOA enthaelt ZWEI Klammern, die Dateien liegen am Objekt auf
         * 0, 2, 4, 6. Gefunden hat das nicht der Test, sondern eine
         * Messung der Klammerinhalte. */
        const char *nm[4];
        for (int k = 0; k < 4; k++)
            nm[k] = (seen[k] >= 0 && seen[k] < ob4->anim->clip_count)
                        ? ob4->anim->clips[seen[k]].name : "?";
        fprintf(stderr, "[spider-test] Klammerwechsel: Zustand 3 -> %d '%s', 6 -> %d '%s', "
                        "7 -> %d '%s', 5 -> %d '%s'  %s\n",
                seen[0], nm[0], seen[1], nm[1], seen[2], nm[2], seen[3], nm[3],
                (strncasecmp(nm[0], "MOVE", 4) == 0 && seen[0] == 0 &&   /* (1232) at 50 Hz the second block, "MOVE_1", sits at 0 */
                 strcasecmp(nm[1], "ELECTRIFIED") == 0 &&
                 strcasecmp(nm[2], "JUMP") == 0 &&
                 strcasecmp(nm[3], "JUMP") == 0)
                    ? "MOVE, ELECTRIFIED, JUMP -- und 5 laesst JUMP stehen"
                    : "ABWEICHUNG");
    } else {
        fprintf(stderr, "[spider-test] Klammerwechsel: keine Klammern geladen "
                        "(anim=%p, MOVE=%d) -- nicht geprueft\n",
                (void *)(ob4 ? ob4->anim : NULL), spider_pool_clip_of(3));
    }

    /* (1280) Der Sprung: Zustand 4 -> 7 mit dem Helden 114 entfernt (schraeg
     * vorn), dann je Tick die Klammer um 1/Tickrate weiter -- wie weit traegt
     * JUMP, und erreicht die Spinne den Helden (Zustand 5)? */
    if (ob4 && ob4->anim && spider_pool_clip_of(7) >= 0) {
        g_los_fn = los_clear;
        g_slot[c].alive = 1; g_slot[c].state = 4; g_slot[c].timer = 0;
        g_slot[c].pos[0] = 0.0f; g_slot[c].pos[1] = 0.0f; g_slot[c].pos[2] = 0.0f;
        g_slot[c].facing = 0.0f;
        float h[3] = { 30.0f, 0.0f, 110.0f };
        int t, last = 4; float mind = 1e9f;
        for (t = 0; t < 120; t++) {
            spider_pool_tick(h);
            obj_update_anim(ob4, 1.0f / (float)video_tick_rate());
            float dx = g_slot[c].pos[0] - h[0], dz = g_slot[c].pos[2] - h[2];
            float dd = sqrtf(dx * dx + dz * dz); if (dd < mind) mind = dd;
            last = g_slot[c].state;
            if (t > 0 && (last != 7 || !g_slot[c].alive)) break;
        }
        fprintf(stderr, "[spider-test] Sprung: %d Ticks, Ende Zustand %d (lebt %d), Weg (%.1f, %.1f), "
                        "naechster Abstand zum Helden %.1f, Blick %.2f\n",
                t, last, g_slot[c].alive, g_slot[c].pos[0], g_slot[c].pos[2], mind, g_slot[c].facing);
    }

    g_killed_fn = killed_saved;
    g_ground_fn = ground_saved;
    g_los_fn    = los_saved;
    memcpy(g_path, path_saved, sizeof(g_path));
    g_path_count = path_count_saved;

    memcpy(g_slot, saved, sizeof(saved));
    g_enabled = s_en; g_tracked = s_tr; g_active = s_ac;
    g_wave_timer = 0; g_last_skipped = -1;
}

/* Bodenattrappe fuer den Abstiegstest: konstant 100.0. Absichtlich keine
 * `static`, damit die Deklaration im Test daneben stehen darf. */
int spider_test_ground(float x, float y, float z, float *out_y)
{ (void)x; (void)z; *out_y = 100.0f; return 1; }
