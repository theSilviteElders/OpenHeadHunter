/* traffic.c -- siehe traffic.h fuer die ROM-Herleitung. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "traffic.h"
#include "asw_loader.h"
#include "object.h"
#include "object_type.h"
#include "ahf_manager.h"

/* Der DC-Satz ist 0x128 Byte breit und liegt in einem Feld, dessen Groesse
 * `API[103]`s Anzahl bestimmt. Der Korpus fordert hoechstens 10; 32 laesst
 * Luft, ohne eine Zahl zu erfinden, die das ROM nicht kennt. */
#define TRAFFIC_MAX 32

typedef struct {
    int   active;
    GameObject *obj;      /* Instanz, NULL wenn ohne Modell               */
    int   road;           /* eintrag[0x1e] -- Index in g_roas             */
    int   point;          /* eintrag[0x1f] -- Punktindex in der Strasse   */
    float t;              /* 0..1 zwischen point und point+1              */
    float speed;          /* Welteinheiten je Sekunde                     */
    float pos[3];
    int   slot;           /* Fahrzeugslot 0..16, -1 unbekannt          */
} TrafficCar;

/* Die Fahrzeughoehen aus der ROM-Tabelle 0x8c148920 (+0x00, Schrittweite
 * 0x34, 17 Eintraege), byteweise ausgelesen -- nicht gefittet. Sie benennen
 * sich selbst: Slot 8 (Bigfoot, Monstertruck) hat den hoechsten Wert, Slot 7
 * (Cadillac) den niedrigsten. Die DC rechnet
 *     pos.y = FUN_8c078758(&pos) + hoehe[slot]
 * mit `FUN_8c078758` als Bodenabfrage. Dieser Port hat keine Bodenabfrage,
 * also tritt der Y-Wert des Strassenpunkts an ihre Stelle. Das ist ein
 * ERSATZ, kein Nachbau -- die Strassenpunkte liegen aber selbst auf der
 * Fahrbahn, der Fehler ist also die Differenz zwischen Fahrbahn und
 * Kollisionsboden, nicht die ganze Hoehe. */
static const float s_ride_height[17] = {
    37.000f, 34.400f, 34.500f, 34.500f, 34.500f, 34.500f, 37.000f, 32.600f,
    58.500f, 39.700f, 39.900f, 41.700f, 41.700f, 48.200f, 39.200f, 36.600f,
    47.200f
};

/* Das Tor aus der Bildschleife. Anfangswert wie im ROM-Abbild: 1. */
static int s_enabled = 1;

void traffic_set_enabled(int on) { s_enabled = on ? 1 : 0; }
int  traffic_enabled(void)       { return s_enabled; }

static TrafficCar s_cars[TRAFFIC_MAX];
static int        s_count;
static int        s_want;      /* was API[103] bestellt hat */
static float      s_radius;    /* radius*100, wie *0x8c2070c4 */

void traffic_reset(void)
{
    memset(s_cars, 0, sizeof(s_cars));
    s_count  = 0;
    s_want   = 0;
    s_radius = 0.0f;
    /* Das Tor selbst NICHT anfassen: `DAT_8c14adc0` ist eine ROM-Variable,
     * die kein Levelwechsel zurueckstellt. Wer es schliesst, hat es auch
     * ueber den Wechsel hinweg geschlossen. */
}

int traffic_road_count(void)
{
    return g_roas.node_count;
}

int traffic_road_header_u16(int road, int which)
{
    if (road < 0 || road >= g_roas.node_count) return -1;
    if (which < 0 || which > 4) return -1;
    const uint8_t *h = g_roas.nodes[road].header + 1 + which * 2;
    return (int)((uint16_t)h[0] | ((uint16_t)h[1] << 8));
}

int traffic_road_field_2e(int road)
{
    if (road < 0 || road >= g_roas.node_count) return -1;
    /* Der Kopf ist im Port die rohe 29-Byte-Folge aus der Datei:
     *     [0]      u8
     *     [1..2]   u16   -> Speicher 0x26
     *     [3..4]   u16   -> 0x28
     *     [5..6]   u16   -> 0x2a
     *     [7..8]   u16   -> 0x2c
     *     [9..10]  u16   -> 0x2e   <- der gesuchte
     *     [11..28] 18 x u8
     * Die erste Fassung las [10..11] und bekam ueber zwei Level nur die
     * Werte 0 und 256 -- ein Byteversatz sieht genau so aus: eine Haelfte
     * immer 0, die andere 0/1. Der gedruckte Verlauf hat den Fehler
     * gezeigt, eine Zusammenfassung haette ihn verdeckt. */
    const uint8_t *h = g_roas.nodes[road].header;
    return (int)((uint16_t)h[9] | ((uint16_t)h[10] << 8));
}

/* Nur Knoten mit mindestens zwei Punkten taugen als Fahrweg -- ein
 * Einzelpunkt hat keine Richtung. Das ist eine Portbedingung, keine des
 * ROMs: dort steht der Punktindex einfach still. */
static int road_usable(int i)
{
    return i >= 0 && i < g_roas.node_count &&
           g_roas.nodes[i].point_count >= 2 &&
           g_roas.nodes[i].points != NULL;
}

static int pick_road(void)
{
    if (g_roas.node_count <= 0) return -1;
    /* Wie im ROM ein Wurf ueber den ganzen Bereich; taugt der Treffer
     * nicht, wird linear weitergesucht, statt endlos zu wuerfeln. */
    int start = rand() % g_roas.node_count;
    for (int k = 0; k < g_roas.node_count; k++) {
        int i = (start + k) % g_roas.node_count;
        if (road_usable(i)) return i;
    }
    return -1;
}

static void road_point(int road, int idx, float out[3])
{
    const RoasNode *n = &g_roas.nodes[road];
    if (idx < 0) idx = 0;
    if (idx >= n->point_count) idx = n->point_count - 1;
    out[0] = n->points[idx * 3 + 0];
    out[1] = n->points[idx * 3 + 1];
    out[2] = n->points[idx * 3 + 2];
}

int traffic_begin(int count, int radius)
{
    traffic_reset();

    /* `if (*0x8c151d14 == 0) return;` -- der Zaehler ist die Zahl der
     * ROAS-Saetze, die `WROA` angekuendigt hat. Ohne Strassen kein
     * Verkehr, und das ist der Normalfall in Innenraeumen. */
    if (g_roas.node_count <= 0) {
        fprintf(stderr, "[traffic] keine Strassen in diesem Level -- "
                        "kein Verkehr (wie auf der DC)\n");
        return 0;
    }

    /* Kontrollarm des Selbsttests: derselbe Lauf, aber ohne Fahrzeuge.
     * Steht hier und nicht im Selbsttest, damit wirklich der GANZE Pfad
     * ausfaellt und nicht nur die Ausgabe. */
    const char *ctl = getenv("HH_TRAFFIC_OFF");
    if (ctl && ctl[0] == '1') {
        fprintf(stderr, "[traffic] HH_TRAFFIC_OFF=1 -- Kontrollarm, "
                        "kein Fahrzeug wird gesetzt\n");
        return 0;
    }

    if (count < 0) count = 0;
    if (count > TRAFFIC_MAX) {
        fprintf(stderr, "[traffic] %d Fahrzeuge bestellt, Feld fasst %d -- "
                        "gekuerzt\n", count, TRAFFIC_MAX);
        count = TRAFFIC_MAX;
    }
    s_want   = count;
    s_radius = (float)radius * 100.0f;   /* *0x8c2070c4 */
    return count;
}

int traffic_add(int type_handle, int type_space,
                const char *aob_path, const char *archive)
{
    if (s_count >= s_want || s_count >= TRAFFIC_MAX) return 0;
    if (!aob_path || !aob_path[0]) return 0;

    int road = pick_road();
    if (road < 0) return 0;

    TrafficCar *c = &s_cars[s_count];
    memset(c, 0, sizeof(*c));
    c->road  = road;
    c->point = rand() % (g_roas.nodes[road].point_count - 1);
    c->t     = 0.0f;
    /* Ohne einen ausgelesenen Geschwindigkeitswert: eine feste Rate, damit
     * die Bewegung sichtbar ist. Das ROM haelt die Geschwindigkeit im
     * 0x128-Satz, welches Feld, ist nicht ausgelesen. */
    c->speed = 400.0f;
    road_point(road, c->point, c->pos);
    /* Der Slot steckt im Griff (Griff = Slot+1, siehe asb_api.c). */
    c->slot = (type_handle > 0 && type_handle <= 17) ? type_handle - 1 : -1;
    if (c->slot >= 0) c->pos[1] += s_ride_height[c->slot];
    c->obj = NULL;

    ObjectManager *mgr = objman_get_global();
    if (mgr) {
        const char *cur = game_ahf_get_name();
        int swapped = 0;
        if (archive && archive[0] && (!cur || strcasecmp(archive, cur) != 0))
            swapped = game_ahf_swap_to(archive);

        GameObject *o = objman_create_from_aob(mgr, aob_path,
                                               c->pos[0], c->pos[1], c->pos[2],
                                               1.0f);
        if (swapped) game_ahf_swap_restore();

        if (o) {
            /* Ohne Geometrie waere es ein unsichtbarer Platzhalter, der den
             * Schattenzaehler faelscht -- dann lieber gar keiner. Dass
             * objman_create_from_aob bei fehlendem Modell TROTZDEM ein
             * Objekt liefert, ist in asb_api.c (api_173) schon einmal teuer
             * geworden. */
            if (!o->aob_model) {
                o->flags &= ~OBJ_FLAG_ACTIVE;
                fprintf(stderr, "[traffic] %s ohne Geometrie -- ausgelassen\n",
                        aob_path);
                return 0;
            }
            o->type_handle = type_handle;
            o->type_space  = type_space;
            c->obj = o;
        }
    }

    c->active = 1;
    s_count++;
    return 1;
}

void traffic_tick(float dt)
{
    if (!s_enabled || s_count <= 0 || dt <= 0.0f) return;

    for (int i = 0; i < s_count; i++) {
        TrafficCar *c = &s_cars[i];
        if (!c->active || !road_usable(c->road)) continue;

        float a[3], b[3];
        road_point(c->road, c->point,     a);
        road_point(c->road, c->point + 1, b);

        float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
        float len = sqrtf(dx * dx + dy * dy + dz * dz);
        if (len < 1e-3f) {
            /* Doppelter Punkt: einen weiter, sonst steht das Fahrzeug fuer
             * immer auf der Nullstrecke. */
            c->point++;
            c->t = 0.0f;
        } else {
            c->t += (c->speed * dt) / len;
            while (c->t >= 1.0f) { c->t -= 1.0f; c->point++; }
        }

        if (c->point >= g_roas.nodes[c->road].point_count - 1) {
            /* Ende der Strasse: neu wuerfeln, wie das ROM es bei jedem
             * Nachsetzen tut. */
            int r = pick_road();
            if (r < 0) { c->active = 0; continue; }
            c->road  = r;
            c->point = 0;
            c->t     = 0.0f;
        }

        /* Erst JETZT die Strecke bestimmen -- nach jedem moeglichen Wechsel
         * von Strasse und Punkt. Die Fassung davor hat Position und Blick
         * aus der alten Strecke gebaut. */
        road_point(c->road, c->point,     a);
        road_point(c->road, c->point + 1, b);
        c->pos[0] = a[0] + (b[0] - a[0]) * c->t;
        c->pos[1] = a[1] + (b[1] - a[1]) * c->t;
        c->pos[2] = a[2] + (b[2] - a[2]) * c->t;
        if (c->slot >= 0) c->pos[1] += s_ride_height[c->slot];

        if (c->obj) {
            obj_set_pos(c->obj, c->pos[0], c->pos[1], c->pos[2]);
            float fx = b[0] - a[0], fz = b[2] - a[2];
            if (fx * fx + fz * fz > 1e-6f)
                c->obj->rot[1] = obj_yaw_for_direction(fx, fz);
        }
    }
}

int traffic_count(void) { return s_count; }

int traffic_get(int i, float out_pos[3], int *out_road, int *out_point)
{
    if (i < 0 || i >= s_count || !s_cars[i].active) return 0;
    if (out_pos) {
        out_pos[0] = s_cars[i].pos[0];
        out_pos[1] = s_cars[i].pos[1];
        out_pos[2] = s_cars[i].pos[2];
    }
    if (out_road)  *out_road  = s_cars[i].road;
    if (out_point) *out_point = s_cars[i].point;
    return 1;
}
