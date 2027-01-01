/* traffic.c -- siehe traffic.h fuer die ROM-Herleitung. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "traffic.h"
#include "game_mode.h"
#include "dc_rng.h"   /* (1211) */
#include "traffic_geom.h"
#include "asw_loader.h"
#include "video_mode.h"
#include "asb_vm.h"
#include "object.h"
#include "object_type.h"
#include "ahf_manager.h"
#include "camera.h"
#include "kamui2.h"
#include "camera_script.h"   /* (1606) */
#include "bike.h"   /* (1631) */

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
    float lane_off;       /* (1201) Seitenversatz der Spur, eintrag+0x80 */
    float cruise;         /* (1201) Reisetempo eintrag+0x3c, Welteinheiten/s */
    float rnd;            /* (1202) eintrag+0x10, frand() beim Setzen     */
    int   cat, lane;      /* (1204) Kategorie eintrag+0x40, Spur +0x80    */
    int   in_jct;         /* (1204) faehrt ueber die Kreuzung (+0x84)     */
    float jfrom[3];       /* (1204) Ende der alten Strasse                */
    float bz[3][2];       /* (1206) Kurve: Start +0x88, Kontroll +0x90, Ziel +0x98 (x,z) */
    float jlen;           /* (1206) Kurvenlaenge, 0 = gerade (alt)        */
    float yaw;            /* (1207) Gierung eintrag+0x30 (Portkonvention) */
    unsigned yaw_frame;   /* (1207) Bild der letzten Lenkung, 0 = neu     */
    float rear[2];        /* (1214) nachgezogener Hinterpunkt +0x24 (x, z) */
    int   rear_ok;        /* (1214) 0 = beim naechsten Schritt neu setzen */
    int   old_road;       /* (1237) eintrag+0xb0: Strasse vor der Kreuzung  */
    float old_off;        /* (1237) eintrag+0xb4: Spur vor der Kreuzung     */
    int   delay;          /* (1597) eintrag+0x4c: Reaktionszeit in Takten   */
    int   lane_tgt;       /* (1602) eintrag+0x64: Zielspur                  */
    float tgt_off;        /* (1602) Versatz der Zielspur                    */
    int   lc_timer;       /* (1602) eintrag+0x60: Takte bis zum Spurwechsel */
    int   blink, blink_cnt;   /* (1606) eintrag+0xf8 Blinkerzustand, +0xfc Takt */
    int   lamp_cur[3], lamp_tgt[3];   /* (1606) +0x100.. Ist, +0x10c.. Soll */
    float v_rom, dv_rom;  /* (1606) +0x38 und seine Aenderung im letzten Takt */
    int   blink_pt;       /* (1606) Punkt der letzten Loeschpruefung */
    int   hazard;         /* (1612) eintrag+0x0c: Warnblinker-Takte */
    int   off50;          /* (1613) eintrag+0x50: Abstand zum Lenkziel > 10 */
} TrafficCar;
static void car_pick_lane(TrafficCar *c);   /* (1201) */
static int  car_spot_taken(const TrafficCar *c);   /* (1201) */
/* (1202)/(1203) traffic-light phases, see traffic_lights_tick */
static int   s_tl_phase[3] = { 0, 0, 0 }, s_tl_next[3] = { 1, 1, 1 };
static float s_tl_timer[3] = { 0.0f, 0.0f, 0.0f };
static int   s_tl_prev_green[3] = { 0, 0, 0 };   /* (1203) */

/* Die Fahrzeughoehen aus der ROM-Tabelle 0x8c148920 (+0x00, Schrittweite
 * 0x34, 17 Eintraege), byteweise ausgelesen -- nicht gefittet. Sie benennen
 * sich selbst: Slot 8 (Bigfoot, Monstertruck) hat den hoechsten Wert, Slot 7
 * (Cadillac) den niedrigsten. Die DC rechnet
 *     pos.y = FUN_8c078758(&pos) + hoehe[slot]
 * mit `FUN_8c078758` als Bodenabfrage. (888) Jetzt auch hier: siehe
 * car_set_height(). Der fruehere Ersatz (Y des Strassenpunkts) nahm an, die
 * Strassenpunkte laegen auf der Fahrbahn -- in S14_FA liegen die meisten
 * bei y ~396 ueber einem Boden bei ~0, die Autos schwebten (todo.md 887). */
/* ---------------------------------------------------------------------
 * Zwei Geometrieprimitive aus dem ROM, byteweise belegt
 * ---------------------------------------------------------------------
 * Beide gehoeren zum Nachsetzer `FUN_8c0394a6` und sind in diesem Port
 * bisher nirgends nachgebaut. Die Spezifikation stammt aus der
 * Opcode-Verteilung, nicht aus Ghidras Dekompilat -- bei FP-Code ist sie
 * die verlaesslichere Quelle:
 *
 *   FUN_8c0a8100(dst, b)   21 Befehle, 2x fsub   -> ZWEI Komponenten
 *   FUN_8c0a7fda(v)        19 Befehle, fmul + fmac + fsqrt
 *                                                -> sqrt(x*x + z*z)
 *   FUN_8c0a8198(a, b)     = laenge2d(a - b)
 *
 *   FUN_8c097a9a(A, B, P)  54 Befehle, 4x fsub, 2x fmul, 2x fmac, 1x fdiv
 *                          und **null** fcmp/bt/bf/bra
 *                                -> t = dot(P-A, B-A) / dot(B-A, B-A)
 *
 * Zwei Eigenschaften sind fuer den Port wichtig und beide sind BELEGT,
 * nicht angenommen:
 *   - Gerechnet wird in **XZ**, nie in drei Achsen. `FUN_8c0a8100` hat
 *     genau zwei `fsub`, `FUN_8c0a7fda` genau ein `fmul` plus ein `fmac`.
 *     Eine dritte Achse braeuchte je einen mehr.
 *   - `t` wird **nicht geklemmt**. Die Funktion hat keinen einzigen
 *     Vergleich und keinen Sprung; sie endet auf `fdiv`, `fmov fr2,fr0`,
 *     `rts`. Auch gegen eine Strecke der Laenge 0 ist nicht gesichert.
 * Die Klemmung unten ist deshalb als ZUTAT beschriftet -- dieser Port
 * braucht sie, das ROM hat sie nicht. */

/* FUN_8c0a8198 / FUN_8c097a9a / FUN_8c03a1d0 / FUN_8c0963de: src/traffic_geom.h (1210) */

static const float s_ride_height[17] = {
    37.000f, 34.400f, 34.500f, 34.500f, 34.500f, 34.500f, 37.000f, 32.600f,
    58.500f, 39.700f, 39.900f, 41.700f, 41.700f, 48.200f, 39.200f, 36.600f,
    47.200f
};

/* (872) Feld +0x00 derselben 0x34-Tabelle bei 0x8c148908, Startwerte aus
 * dem Abbild (kein Schreiber im ROM): der TEXA-RAHMEN, den `FUN_8c0394a6`
 * beim Indienststellen in `obj+0x1a8 [+8][0]` legt. Nur die vier Honda-
 * Plaetze 2-5 tragen etwas -- 0, 1, 2, 3, die vier Farbrahmen der Honda-
 * TEXA (Flag 1, 4 Rahmen). Ohne das liefen die Hondas durch alle Farben. */
static const int s_colour_frame[17] = {
    0, 0, 0, 1, 2, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* Das Tor aus der Bildschleife. Anfangswert wie im ROM-Abbild: 1. */
static int s_enabled = 1;

/* Der Ring aus (346)/(352)/(353): nachsetzen, wo eine Strasse den Rand des
 * NAH-Trapezes kreuzt, abwerfen, wenn ein Fahrzeug das FERNE verlaesst.
 * `HH_TRAFFIC_RING=0` faellt auf das alte Verhalten zurueck (zufaelliger
 * Polylinienpunkt, faehrt ewig weiter) -- der Kontrollarm. */
static int ring_mode(void)
{
    static int m = -1;
    if (m < 0) {
        const char *e = getenv("HH_TRAFFIC_RING");
        m = (e && e[0] == '0') ? 0 : 1;
    }
    return m;
}

/* Zaehler fuer die Messung: wie oft in diesem Level nachgesetzt und
 * abgeworfen wurde. */
static int s_spawned, s_dropped;
static long s_succ_used, s_succ_random;   /* (1204) */
static unsigned s_placed_frame[TRAFFIC_MAX];   /* (1205) Diagnose */
static float s_lag_max; static long s_lag_frames;   /* (1207) Diagnose */
static float s_body_max; static long s_body_frames, s_body_n;   /* (1214) Diagnose */
int traffic_spawn_count(void) { return s_spawned; }
int traffic_drop_count(void)  { return s_dropped; }

void traffic_set_enabled(int on) { s_enabled = on ? 1 : 0; }
int  traffic_enabled(void)       { return s_enabled; }

static TrafficCar s_cars[TRAFFIC_MAX];
static int        s_count;
/* Die Freiliste. Im ROM ein Zeigerstapel bei 0x8c2070d8 mit dem Kopf in
 * 0x8c207128: `API[103]` legt jeden angelegten Satz darauf, `FUN_8c0394a6`
 * nimmt einen herunter und setzt ihn am Schnittpunkt, `FUN_8c039008` legt
 * ihn beim Abwurf zurueck (todo (346)/(352)). Hier dieselbe LIFO-Ordnung
 * ueber Indizes. */
static int        s_free[TRAFFIC_MAX];
static int        s_free_top;
static int        s_want;      /* was API[103] bestellt hat */
static float      s_radius;    /* radius*100, wie *0x8c2070c4 */

/* (1595) Typwahl beim Einsetzen (FUN_8c0394a6 0x8c039be4..0x8c039d5e):
 * fr = frand(); erster Slot i (0..16) mit Eintrag+0x28 != 0 und
 * fr <= Summe[i] (+0x30, von FUN_8c03a368 als normierte laufende Summe der
 * Gewichte gebaut) -> Typ i, Modell aus *0x8c24dab8[Typhandle], TEXA-Rahmen
 * +0x08; dann Abbruch (bra 0x8c039d74).  Die DC tauscht nur den
 * Modellzeiger; der Port haelt dafuer je Typ einen Vorrat fertiger Objekte
 * (Animation, Morph und Lichtsaetze haengen am Objekt) und tauscht das
 * ganze Objekt.  HH_TRAFFIC_PLACE_OLD=1 = kein Tausch. */
static float       s_type_cum[17];
static int         s_type_ok[17];
static GameObject *s_spare[17][TRAFFIC_MAX];
static int         s_spare_n[17];
static int         s_swaps;
int traffic_swap_count(void) { return s_swaps; }

void traffic_set_type_cum(const float cum[17], const int ok[17])
{
    for (int i = 0; i < 17; i++) { s_type_cum[i] = cum[i]; s_type_ok[i] = ok[i]; }
}

void traffic_reset(void)
{
    memset(s_spare, 0, sizeof(s_spare));
    memset(s_spare_n, 0, sizeof(s_spare_n));
    memset(s_type_ok, 0, sizeof(s_type_ok));
    s_swaps = 0;
    for (int g = 0; g < 3; g++) {   /* (1203) FUN_8c0f0e80: phase 0, timer 1 */
        s_tl_phase[g] = 0; s_tl_next[g] = 1; s_tl_timer[g] = 0.0f; s_tl_prev_green[g] = 0;
    }
    memset(s_cars, 0, sizeof(s_cars));
    memset(s_free, 0, sizeof(s_free));
    s_free_top = 0;
    s_spawned = 0;
    s_dropped = 0;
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

static int  road_usable(int i);
static float cross2(const float P[3], const float Q[3], const float X[3]);
static void road_point(int road, int idx, float out[3]);

/* Die Kandidatensuche des Nachsetzers, aus denselben zwei Primitiven
 * gebaut wie im ROM: `FUN_8c0a8198` misst den Abstand, `FUN_8c097a9a`
 * projiziert auf die Strecke. Was `FUN_8c0394a6` damit ANSTELLT, ist
 * nicht ausgelesen (siehe todo (347)) -- diese Funktion ist deshalb der
 * Baustein, nicht der Nachsetzer.
 *
 * Der geklemmte `t` und der Abstand zur Strecke (statt zum Stuetzpunkt)
 * sind ZUTATEN dieses Ports; das ROM klemmt nicht und der Vergleich dort
 * ist nicht nachgelesen. */
int traffic_nearest_road(const float pos[3], int *out_road, int *out_point,
                         float *out_t)
{
    int   best_road = -1, best_point = -1;
    float best_t = 0.0f, best_d = 0.0f;

    for (int r = 0; r < g_roas.node_count; r++) {
        if (!road_usable(r)) continue;
        const RoasNode *n = &g_roas.nodes[r];
        for (int i = 0; i + 1 < n->point_count; i++) {
            float A[3], B[3];
            road_point(r, i,     A);
            road_point(r, i + 1, B);

            int ok = 0;
            float t = hh_seg_t(A, B, pos, &ok);
            if (!ok) continue;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;

            float on[3] = { A[0] + (B[0] - A[0]) * t,
                            A[1] + (B[1] - A[1]) * t,
                            A[2] + (B[2] - A[2]) * t };
            float d = hh_dist2d(pos, on);
            if (best_road < 0 || d < best_d) {
                best_road = r; best_point = i; best_t = t; best_d = d;
            }
        }
    }
    if (best_road < 0) return 0;
    if (out_road)  *out_road  = best_road;
    if (out_point) *out_point = best_point;
    if (out_t)     *out_t     = best_t;
    return 1;
}

/* ---------------------------------------------------------------------
 * Das NAH-Viereck und die Schnittpunkte -- siehe traffic.h
 * --------------------------------------------------------------------- */

/* Gemeinsamer Bauer fuer beide Trapeze. `scale` ist 1 fuer das NAH-Gebiet
 * (`*0x8c2070c4`) und 2 fuer das FERNE (`*0x8c2070c8`, im ROM der verdoppelte
 * Wert -- siehe todo (346)). */
static int build_quad(float out[4][3], float scale)
{
    float proj[16], view[16];
    if (!camera_get_world_matrices(proj, view)) return 0;
    if (s_radius <= 0.0f) return 0;

    /* `camera_get_world_matrices` liefert die Sichtmatrix (Welt -> Kamera)
     * spaltenweise wie GL: Element (Zeile r, Spalte c) = view[c*4+r].
     * Gebraucht wird die Umkehrung. Mit R = obere 3x3 und t = view[12..14]
     * gilt p_kamera = R*p_welt + t, also p_welt = R^T * (p_kamera - t).
     * (R^T * v)[r] = view[r*4+0]*v0 + view[r*4+1]*v1 + view[r*4+2]*v2. */
    /* Vorwaerts ist **-z**, und das ist fuer diesen Port belegt, nicht
     * angenommen: `mat4_look_at` (sh4math.c) setzt `m[2] = -f[0]`,
     * `m[6] = -f[1]`, `m[10] = -f[2]` -- Zeile 2 der Rotation ist minus die
     * Blickrichtung, ein Punkt vor der Kamera landet also bei negativem z.
     * Die erste Fassung hier nahm +z und legte das Trapez damit HINTER die
     * Kamera. Aufgefallen ist es nicht an der Schnittzahl (beide Vorzeichen
     * liefern gueltige Schnitte, 4 gegen 6 -- eine Zahl, die nichts
     * entscheidet), sondern erst am Nachlesen der Matrixkonvention.
     *
     * Welches Vorzeichen die DC-Kameramatrix bei `+0x10` benutzt, ist damit
     * NICHT beantwortet -- das ist eine eigene, ungelesene Frage. Hier gilt
     * die Konvention dieses Ports, weil hier dessen Matrix benutzt wird.
     * `HH_TRAFFIC_FWD=+1` dreht es zurueck. */
    float fwd = -1.0f;
    {
        const char *e = getenv("HH_TRAFFIC_FWD");
        if (e && e[0] == '+') fwd = 1.0f;
    }

    const float R = s_radius * scale;
    const float q = R / 4.0f;          /* die Konstante 4.0 bei 0x8c039e18 */
    const float cam_space[4][3] = {
        {  R, 0.0f,  R * fwd },
        { -R, 0.0f,  R * fwd },
        { -q, 0.0f, -q * fwd },
        {  q, 0.0f, -q * fwd },
    };

    for (int i = 0; i < 4; i++) {
        float v[3] = { cam_space[i][0] - view[12],
                       cam_space[i][1] - view[13],
                       cam_space[i][2] - view[14] };
        for (int r = 0; r < 3; r++)
            out[i][r] = view[r * 4 + 0] * v[0]
                      + view[r * 4 + 1] * v[1]
                      + view[r * 4 + 2] * v[2];
    }
    return 1;
}

int traffic_build_near_quad(float out[4][3]) { return build_quad(out, 1.0f); }
int traffic_build_far_quad (float out[4][3]) { return build_quad(out, 2.0f); }

/* Punkt im Trapez? Konsistente Umlaufrichtung vorausgesetzt -- alle vier
 * Kreuzprodukte muessen dasselbe Vorzeichen haben. */
int traffic_point_in_quad(const float quad[4][3], const float p[3])
{
    int pos = 0, neg = 0;
    for (int i = 0; i < 4; i++) {
        float c = cross2(quad[i], quad[(i + 1) & 3], p);
        if (c > 0.0f) pos++; else if (c < 0.0f) neg++;
    }
    return (pos == 0 || neg == 0);
}

/* Vorzeichen des 2D-Kreuzprodukts (Q-P) x (X-P) -- die Gestalt aus dem
 * Schleifenrumpf (todo (350)): zwei fmul und ein fsub, dann ein fcmp. */
static float cross2(const float P[3], const float Q[3], const float X[3])
{
    return (Q[0] - P[0]) * (X[2] - P[2]) - (Q[2] - P[2]) * (X[0] - P[0]);
}

int traffic_border_crossings(const float quad[4][3], float out[][3], int max)
{
    int found = 0;
    for (int r = 0; r < g_roas.node_count; r++) {
        if (!road_usable(r)) continue;
        const RoasNode *n = &g_roas.nodes[r];
        for (int k = 0; k + 1 < n->point_count; k++) {
            float A[3], B[3];
            road_point(r, k,     A);
            road_point(r, k + 1, B);

            for (int i = 0; i < 4; i++) {
                const float *P = quad[i];
                const float *Q = quad[(i + 1) & 3];   /* (i+1)&3, wie im ROM */

                /* Kreuzen sich die Strecken? Beide Paare muessen die
                 * jeweils andere Strecke trennen. */
                float d1 = cross2(P, Q, A), d2 = cross2(P, Q, B);
                float d3 = cross2(A, B, P), d4 = cross2(A, B, Q);
                if (!((d1 > 0.0f) != (d2 > 0.0f) && (d3 > 0.0f) != (d4 > 0.0f)))
                    continue;

                float den = (B[0] - A[0]) * (Q[2] - P[2])
                          - (B[2] - A[2]) * (Q[0] - P[0]);
                if (den > -1e-6f && den < 1e-6f) continue;
                float t = ((P[0] - A[0]) * (Q[2] - P[2])
                         - (P[2] - A[2]) * (Q[0] - P[0])) / den;

                if (found < max) {
                    /* basis + t * richtung, nur XZ -- y kommt aus der
                     * Strasse, weil dieser Port keine Bodenabfrage hat. */
                    out[found][0] = A[0] + (B[0] - A[0]) * t;
                    out[found][1] = A[1] + (B[1] - A[1]) * t;
                    out[found][2] = A[2] + (B[2] - A[2]) * t;
                }
                found++;
            }
        }
    }
    return found;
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

/* (1586) Die Erstbelegung FUN_8c03a368 wuerfelt je Fahrzeug mit dem
 * GEMEINSAMEN DC-LCG, in dieser Reihenfolge (roh): Strasse cc4(0, n-1)
 * @0x8c03a6ea, frand @0x8c03a758 (Tempo), Kategorie cc4(0, Byte+0x36 - 1)
 * @0x8c03a900, Spur cc4(0, Byte+0x37+Kat - 1) @0x8c03a978.  Einen
 * Startpunkt wuerfelt das ROM NICHT (+0x7c = 1, Lage aus Punkt 0/1); der
 * Punktwurf und die Ausweichwuerfe des Ports sind eigene Zutaten und
 * bleiben bei libc-rand, damit sie die DC-Folge nicht verschieben.  Die
 * Kreuzungswahl zur Laufzeit ist ungelesen und bleibt ebenfalls libc.
 * HH_TRAFFIC_RNG_OLD=1 = alt. */
static int s_use_dc = 0;
static int trng(int n)
{
    if (n <= 0) return 0;
    return s_use_dc ? dc_rand_range(0, n - 1) : rand() % n;
}
static int traffic_rng_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TRAFFIC_RNG_OLD"); old = (e && e[0] == '1'); }
    return old;
}

static int pick_road(void)
{
    if (g_roas.node_count <= 0) return -1;
    /* Wie im ROM ein Wurf ueber den ganzen Bereich; taugt der Treffer
     * nicht, wird linear weitergesucht, statt endlos zu wuerfeln. */
    int start = trng(g_roas.node_count);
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

/* (888) pos.y = FUN_8c078758(&pos) + hoehe[slot] -- the DC puts a car on the
 * GROUND under its road point, not on the point's own y. The (8051ff0)
 * stand-in used the road y because the port had no ground query then; the
 * ROAS y of most S14_FA roads is ~396 while the collision under them is ~0,
 * so every car hovered ~400 units in the air (todo.md 887). FUN_8c078758 is
 * handed the whole position, so the query starts at the road's own height:
 * a vertical segment through the .ACT collision, else the GBSP ground
 * (FUN_8c077d9c), else the road y as before. HH_TRAFFIC_ROAD_Y=1 = control
 * arm (the old stand-in). */
int asb_ground_height_dc(float x, float y, float z, float *out_y);   /* asb_api.c */
static void car_set_height(TrafficCar *c)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TRAFFIC_ROAD_Y"); old = (e && e[0] == '1'); }
    float ride = c->slot >= 0 ? s_ride_height[c->slot] : 0.0f;
    if (!old) {
        /* (1616) FUN_8c078758 waehlt unter allen Boeden unter (x, z) zuerst
         * den hoechsten innerhalb 100 um die Strassenhoehe, sonst den
         * hoechsten darunter, sonst den niedrigsten (0x8c078bd4..; Schwelle
         * 100.0 bei 0x8c078c2c).  Das Segment ab y+300 traf dagegen eine
         * Bruecke 100..300 ueber der Strasse zuerst -- in S36_FA sprangen
         * Fahrzeuge unter der Bruecke auf die Fahrbahndecke (live gesehen).
         * HH_TRAFFIC_GROUND_DC=0 = das Segment wie bisher. */
        static int dc = -1;
        if (dc < 0) { const char *e = getenv("HH_TRAFFIC_GROUND_DC"); dc = !(e && e[0] == '0'); }
        float gy0;
        if (dc && asb_ground_height_dc(c->pos[0], c->pos[1], c->pos[2], &gy0)) {
            if (getenv("HH_TRAFFIC_GROUND_CMP")) {   /* Diagnose: gegen das alte Segment */
                static long n, diff;
                float a[3] = { c->pos[0], c->pos[1] + 300.0f, c->pos[2] }, b[3] = { c->pos[0], c->pos[1] - 3000.0f, c->pos[2] };
                ActHit h; memset(&h, 0, sizeof(h));
                n++;
                if (asb_collision_query_segment(a, b, &h) && fabsf(h.point[1] - gy0) > 50.0f) {
                    if (diff++ < 5) fprintf(stderr, "[verkehr-boden] (%.0f, %.0f, %.0f) Strasse y %.0f: ROM %.0f, Segment %.0f\n", c->pos[0], c->pos[1], c->pos[2], c->pos[1], gy0, h.point[1]);
                }
                if (n % 20000 == 0) fprintf(stderr, "[verkehr-boden] %ld Abfragen, %ld abweichend > 50\n", n, diff);
            }
            c->pos[1] = gy0 + ride; return;
        }
        float a[3] = { c->pos[0], c->pos[1] + 300.0f,  c->pos[2] };
        float b[3] = { c->pos[0], c->pos[1] - 3000.0f, c->pos[2] };
        ActHit h; memset(&h, 0, sizeof(h));
        if (asb_collision_query_segment(a, b, &h)) { c->pos[1] = h.point[1] + ride; return; }
        float gy = 0.0f; int surf = 0;
        if (asw_ground_probe(c->pos[0], c->pos[1], c->pos[2], &gy, &surf)) { c->pos[1] = gy + ride; return; }
    }
    c->pos[1] += ride;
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
    if (getenv("HH_TRAFFIC_ROADS")) {   /* (1204) successor fields +0x28/+0x2a/+0x2c */
        for (int i = 0; i < g_roas.node_count; i++) {
            const RoasNode *n = &g_roas.nodes[i];
            if (n->point_count < 1) continue;
            const float *e = n->points + 3 * (n->point_count - 1);
            fprintf(stderr, "[traffic] Strasse %d (%d Punkte) Ende (%.0f,%.0f) Nachfolger:", i, n->point_count, e[0], e[2]);
            for (int c = 0; c < 3; c++) {
                int nx = traffic_road_header_u16(i, 1 + c);
                if (nx >= 0 && nx < g_roas.node_count && g_roas.nodes[nx].point_count > 0) {
                    const float *b = g_roas.nodes[nx].points;
                    fprintf(stderr, " %d(%.0f)", nx, hh_dist2d(e, b));
                } else fprintf(stderr, " %d(-)", nx);
            }
            {   const uint8_t *h = n->header; fprintf(stderr, "  Spuren %d Kat-Bytes:", h[0]);
                for (int q = 0; q < h[0] && q < 5; q++) fprintf(stderr, " [%d %d %d]", h[14+3*q], h[15+3*q], h[16+3*q]); }
            fprintf(stderr, "\n");
        }
    }
    return count;
}

int traffic_add(int slot, int type_handle, int type_space,
                const char *aob_path, const char *archive)
{
    if (s_count >= s_want || s_count >= TRAFFIC_MAX) return 0;
    if (!aob_path || !aob_path[0]) return 0;

    s_use_dc = !traffic_rng_old();
    int road = pick_road();
    s_use_dc = 0;
    if (road < 0) return 0;

    TrafficCar *c = &s_cars[s_count];
    memset(c, 0, sizeof(*c));
    c->road  = road;
    c->point = rand() % (g_roas.nodes[road].point_count - 1);
    c->t     = 0.0f;
    if (traffic_rng_old()) car_pick_lane(c);   /* alt: Spur VOR dem Tempo */
    /* (890) FUN_8c03a368, roh gelesen (0x8c03a758..0x8c03a86e):
     *     rec+0x10 = frand()                       FUN_8c0b6d16
     *     rec+0x14 = 1 + 0.5 * rec+0x10            (0.5 bei 0x8c03a7c0)
     *     rec+0x38 = rec+0x3c = (float)strasse+0x2e * rec+0x14
     * +0x2e ist auf allen gemessenen Strassen 50 (8051ff0), also 50..75.
     * Der Takt FUN_8c03ae0a beschleunigt +0x3c gegen +0x38 (Felder +0xa4/
     * +0xbc, nicht portiert). EINHEIT: je Spieltakt -- angenommen wie beim
     * Motorrad desselben Fahrzeugcodes (API[519]: Tempo 100 = 3000/s), nicht
     * am Verkehr selbst belegt. Der Port faehrt das Zieltempo sofort.
     * Bisher: fest 400/s (14 km/h). HH_TRAFFIC_SPEED_OLD=1 = Kontrollarm. */
    {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_TRAFFIC_SPEED_OLD"); old = (e && e[0] == '1'); }
        int f2e = traffic_road_field_2e(road);
        if (old || f2e <= 0) c->speed = 400.0f;
        else {
            float fr = dc_frand();   /* (1211) FUN_8c0b6d16 */
            c->speed = (float)f2e * (1.0f + 0.5f * fr) * (float)video_tick_rate();
        }
        c->cruise = c->speed;
        /* (1211) the SAME frand as the speed: rec+0x10 is both the speed
         * factor (rec+0x14 = 1 + 0.5 * rec+0x10) and the red-light test
         * (>= 0.99) -- so the fastest 1 % are the ones that run red. */
        c->rnd = (old || f2e <= 0) ? dc_frand() : (c->speed / ((float)f2e * (float)video_tick_rate()) - 1.0f) * 2.0f;
    }
    if (!traffic_rng_old()) { s_use_dc = 1; car_pick_lane(c); s_use_dc = 0; }   /* (1586) nach dem Tempo */
    road_point(road, c->point, c->pos);
    for (int tries = 0; tries < 8 && car_spot_taken(c); tries++) {   /* (1201) */
        int r2 = pick_road(); if (r2 < 0) break;
        c->road = r2; c->point = rand() % (g_roas.nodes[r2].point_count - 1); c->t = 0.0f;
        car_pick_lane(c);
        road_point(r2, c->point, c->pos);
    }
    /* Der Slot steckt im Griff (Griff = Slot+1, siehe asb_api.c). */
    c->slot = (slot >= 0 && slot < 17) ? slot : -1;   /* (974) getrennt vom Typgriff */
    car_set_height(c);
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
            if (c->slot >= 0)
                aob_texa_index_set(o->aob_model, 0, s_colour_frame[c->slot]);
            c->obj = o;
        }
    }

    if (ring_mode()) {
        /* Wie `API[103]` auf der DC: der Satz wird angelegt und **auf den
         * Stapel gelegt**, nicht aktiviert. Aktiv wird er erst, wenn der
         * Nachsetzer ihn an einem Schnittpunkt herunternimmt. */
        c->active = 0;
        if (c->obj) c->obj->flags &= ~OBJ_FLAG_ACTIVE;
        s_free[s_free_top++] = s_count;
    } else {
        c->active = 1;
    }
    s_count++;
    return 1;
}

/* (1595) Ein Vorratsobjekt fuer Typ `slot` anlegen, unsichtbar. */
int traffic_add_spare(int slot, int type_handle, int type_space,
                      const char *aob_path, const char *archive)
{
    if (slot < 0 || slot >= 17 || s_spare_n[slot] >= TRAFFIC_MAX) return 0;
    if (!aob_path || !aob_path[0]) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    const char *cur = game_ahf_get_name();
    int swapped = 0;
    if (archive && archive[0] && (!cur || strcasecmp(archive, cur) != 0))
        swapped = game_ahf_swap_to(archive);
    GameObject *o = objman_create_from_aob(mgr, aob_path, 0.0f, 0.0f, 0.0f, 1.0f);
    if (swapped) game_ahf_swap_restore();
    if (!o) return 0;
    o->flags &= ~OBJ_FLAG_ACTIVE;
    if (!o->aob_model) return 0;
    o->type_handle = type_handle;
    o->type_space  = type_space;
    aob_texa_index_set(o->aob_model, 0, s_colour_frame[slot]);
    s_spare[slot][s_spare_n[slot]++] = o;
    return 1;
}

static int pick_type_rom(float fr)
{
    for (int i = 0; i < 17; i++)
        if (s_type_ok[i] && !(fr > s_type_cum[i])) return i;
    return -1;
}

static void car_swap_type(TrafficCar *c, int pick)
{
    if (getenv("HH_TRAFFIC_TYPE_TRACE"))   /* (1595) Diagnose: gewuerfelter Typ */
        fprintf(stderr, "[traffic-typ] fr%u wurf %d (vorher %d, vorrat %d)\n", kmyGetFrameCount(), pick, c->slot,
                pick >= 0 ? s_spare_n[pick] : -1);
    if (pick < 0 || pick == c->slot || s_spare_n[pick] <= 0) return;
    GameObject *n = s_spare[pick][--s_spare_n[pick]];
    if (c->obj && c->slot >= 0 && c->slot < 17 && s_spare_n[c->slot] < TRAFFIC_MAX) {
        c->obj->flags &= ~OBJ_FLAG_ACTIVE;
        s_spare[c->slot][s_spare_n[c->slot]++] = c->obj;
    }
    c->obj = n;
    c->slot = pick;
    s_swaps++;
}

/* Ein Fahrzeug an einem Schnittpunkt in Dienst stellen. Strasse, Punktindex
 * und `t` kommen aus der Kandidatensuche (348), die aus denselben zwei
 * ROM-Primitiven gebaut ist, die der Nachsetzer benutzt. */
/* (1201) Lane choice, ROM FUN_8c03a368 0x8c03a902..0x8c03a9b2, and the
 * lateral offset FUN_8c0391fc 0x8c039288..0x8c0392ca.  ROAS header (raw 29
 * bytes): [0] u8 lane count -> road+0x24; [1..2] u16 lane width -> +0x26;
 * [14..28] 5 lanes x 3 category bytes (byte c in FILE order = successor
 * slot c, road+0x28+2c -- checked on all 9 E2_HQ_1 roads, (1204)).  The
 * loader groups the first [0] lanes by category (+0x33.. present, +0x37+c
 * count, +0x3a+5c lanes).  A car takes a random present category, then a
 * random lane in it; offset = (lane - (lanes-1)/2) * width, along (dz, -dx)
 * of the current segment.  The port drove every car on the centre line --
 * a faster car drove THROUGH a slower one (S27_HQ_1: Jeep, Volvo and
 * Chevrolet inside each other).  HH_TRAFFIC_LANE=0 = centre line (old). */
static void car_pick_lane(TrafficCar *c)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_LANE"); on = !(e && e[0] == '0'); }
    c->lane_off = 0.0f;
    if (!on || c->road < 0 || c->road >= g_roas.node_count) return;
    const uint8_t *h = g_roas.nodes[c->road].header;
    int nl = h[0]; if (nl < 1 || nl > 5) return;
    float width = (float)((uint16_t)h[1] | ((uint16_t)h[2] << 8));
    int list[3][5], cnt[3] = { 0, 0, 0 };
    for (int i = 0; i < nl; i++)
        for (int cat = 0; cat < 3; cat++)
            if (h[14 + 3 * i + cat]) list[cat][cnt[cat]++] = i;   /* (1204) file order = successor slot */
    int present[3], np = 0;
    for (int cat = 0; cat < 3; cat++) if (cnt[cat]) present[np++] = cat;
    if (np == 0) return;
    int cat = present[trng(np)];
    if (c->cat >= 0 && c->cat < 3 && cnt[c->cat] && c->in_jct) cat = c->cat;   /* (1204) keep the category */
    int lane = list[cat][trng(cnt[cat])];
    if (c->in_jct && c->cat == cat)   /* (1204) keep the lane when it serves the category */
        for (int k = 0; k < cnt[cat]; k++) if (list[cat][k] == c->lane) lane = c->lane;
    c->cat = cat; c->lane = lane;
    c->lane_off = ((float)lane - (float)(nl - 1) * 0.5f) * width;
}

/* (1201) HH_TRAFFIC_PLACE_OLD=1 only -- the DC's own test is rom_gap_blocked()
 * below (1591).  Port condition: no new car within
 * 700 of another on the same road and lane -- two cars rolled onto the same
 * point stayed glued together under the follow rule.  Tied to
 * HH_TRAFFIC_FOLLOW. */
static int car_spot_taken(const TrafficCar *c)
{
    const char *e = getenv("HH_TRAFFIC_FOLLOW");
    if (e && e[0] == '0') return 0;
    for (int j = 0; j < s_count; j++) {
        const TrafficCar *o = &s_cars[j];
        if (o == c || !o->active || o->road != c->road) continue;
        if (fabsf(o->lane_off - c->lane_off) > 1.0f) continue;
        if (hh_dist2d(o->pos, c->pos) < 700.0f) return 1;
    }
    return 0;
}

/* (1591) Einsetzen nach FUN_8c0394a6 (todo (1587) Nachtraege 6-8, (1590)).
 * Abstandstest VOR allen Wuerfen: fuer jedes aktive Fahrzeug j derselben
 * Strasse, das nicht im Kreuzungsuebergang ist (+0x84 == 0):
 *   s   = 0.5 f^2 + 0.5 f,  f = Strasse+0x2e        (0x8c0394ec..0x8c03951a)
 *   thr = s + T1[typ j] - T2[typ j] + 1000           (0x8c039584..0x8c0395ae)
 *   thr^2 > d^2 (xz, Einsetzpunkt zu j)  -> zurueck auf den Stapel.
 * T1/T2 = Tabelle 0x8c148914/0x8c148918 (Schritt 0x34), nur gelesen, Werte
 * aus dem Abbild.  Danach frand (Tempo), Kategorie, Spur, frand (Typwahl) --
 * alle DC-LCG.  Der Typ-MODELLTAUSCH ist nicht gebaut; sein Wurf wird
 * verbraucht, damit die gemeinsame Folge gleich lang bleibt.
 * HH_TRAFFIC_PLACE_OLD=1 = alt (700 je Spur, Tempo/Typ behalten, libc). */
static const float s_type_t1[17] = { 95,110,82,82,82,82,103,82,82,79,99,86,103,98,123,124,88 };
static const float s_type_t2[17] = { 499,557,490,490,490,490,490,570,570,559,448,502,517,585,517,508,505 };
static int place_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TRAFFIC_PLACE_OLD"); old = (e && e[0] == '1'); }
    return old;
}
static int rom_gap_blocked(int road, const float p[3])
{
    int f = traffic_road_field_2e(road);
    float ff = (float)(f > 0 ? f : 0);
    float sv = 0.5f * ff * ff + 0.5f * ff;
    for (int j = 0; j < s_count; j++) {
        const TrafficCar *o = &s_cars[j];
        if (!o->active || o->in_jct || o->road != road) continue;
        int t = (o->slot >= 0 && o->slot < 17) ? o->slot : 0;
        float thr = sv + s_type_t1[t] - s_type_t2[t] + 1000.0f;
        float dx = o->pos[0] - p[0], dz = o->pos[2] - p[2];
        if (thr * thr > dx * dx + dz * dz) return 1;
    }
    return 0;
}

static void car_place_at(TrafficCar *c, const float p[3])
{
    int road = -1, pt = -1; float t = 0.0f;
    if (!traffic_nearest_road(p, &road, &pt, &t)) return;
    c->road  = road;
    c->point = pt;
    c->t     = t;
    c->in_jct = 0;   /* (1205) a car dropped mid-junction kept its old junction segment */
    c->jlen = 0.0f;
    c->rear_ok = 0;   /* (1214) */
    if (!place_old()) {
        if (rom_gap_blocked(road, p)) return;          /* (1591) vor allen Wuerfen */
        int f2e = traffic_road_field_2e(road);
        float fr = dc_frand();                            /* Tempo */
        if (f2e > 0) {
            c->speed = (float)f2e * (1.0f + 0.5f * fr) * (float)video_tick_rate();
            c->cruise = c->speed;
        }
        c->rnd = fr;
        s_use_dc = 1; car_pick_lane(c); s_use_dc = 0;     /* Kategorie, Spur */
        car_swap_type(c, pick_type_rom(dc_frand()));      /* (1595) Typwahl + Objekttausch */
        c->pos[0] = p[0]; c->pos[1] = p[1]; c->pos[2] = p[2];
    } else {
    car_pick_lane(c);
    c->pos[0] = p[0]; c->pos[1] = p[1]; c->pos[2] = p[2];
    if (car_spot_taken(c)) return;   /* (1201) stays inactive -> back to the free list */
    }
    car_set_height(c);
    c->lane_tgt = c->lane; c->tgt_off = c->lane_off; c->lc_timer = 0;   /* (1602) */
    c->blink = 0; c->blink_cnt = 1; c->blink_pt = -1; c->hazard = 0; c->off50 = 0;   /* (1606) FUN_8c03a368: +0xf8 = 0, +0xfc = 1 */
    memset(c->lamp_cur, 0, sizeof c->lamp_cur); memset(c->lamp_tgt, 0, sizeof c->lamp_tgt);
    c->v_rom = 0.0f; c->dv_rom = 0.0f;
    c->active = 1;
    if (c->obj) {
        c->obj->flags |= OBJ_FLAG_ACTIVE;
        obj_set_pos(c->obj, c->pos[0], c->pos[1], c->pos[2]);
    }
    s_spawned++;
    if (c - s_cars >= 0 && c - s_cars < TRAFFIC_MAX) s_placed_frame[c - s_cars] = kmyGetFrameCount();
}

/* (1594) Einsetzpunkte wie FUN_8c039d90 (roh 0x8c039e8e..0x8c03a162):
 * KEINE Schnittsuche, sondern Zuschneiden des Abschnitts S=Punkt k,
 * T=Punkt k+1 am Trapez (Sutherland-Hodgman), Kante fuer Kante.  Je Kante:
 *   c1 = Seite von S, c2 = Seite von T (positiv = innen), eps 0.001;
 *   c1 >  eps: T aussen (c2 < -eps) -> T := Schnitt, Bit 4;
 *   c1 < -eps: T innen  (c2 >  eps) -> S := Schnitt, Bit 2;
 *              sonst Bit 1 (beide aussen) -> Abbruch, Abschnitt verworfen;
 *   |c1| <= eps: nichts.
 * Die naechste Kante prueft den GEKUERZTEN Abschnitt -- darum liegen die
 * Endpunkte am Schluss auf dem Rand.  Eingesetzt wird an S (Bit 2), dann an
 * T (Bit 4); nur x/z werden geschnitten, y bleibt vom Endpunkt.  Innen =
 * Seite des Trapezmittelpunkts (die Portwelt ist gespiegelt, (661)).
 * (1593) war der gescheiterte Versuch ohne Kuerzen.
 * HH_TRAFFIC_EDGE_OLD=1 = traffic_border_crossings (Strecke/Strecke). */
static int edge_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TRAFFIC_EDGE_OLD"); old = (e && e[0] == '1'); }
    return old;
}
static int rom_clip_points(const float quad[4][3], float out[][3], int max)
{
    float cen[3] = { 0, 0, 0 };
    for (int i = 0; i < 4; i++) { cen[0] += quad[i][0] * 0.25f; cen[2] += quad[i][2] * 0.25f; }
    const float eps = 0.001f;
    int found = 0;
    for (int r = 0; r < g_roas.node_count; r++) {
        if (!road_usable(r)) continue;
        const RoasNode *nd = &g_roas.nodes[r];
        for (int k = 0; k + 1 < nd->point_count; k++) {
            float S[3], T[3];
            road_point(r, k, S); road_point(r, k + 1, T);
            int mask = 0;
            for (int i = 0; i < 4 && !(mask & 1); i++) {
                const float *E = quad[i], *F = quad[(i + 1) & 3];
                float sg = cross2(E, F, cen) >= 0.0f ? 1.0f : -1.0f;
                float c1 = sg * cross2(E, F, S), c2 = sg * cross2(E, F, T);
                if (c1 > eps) {
                    if (c2 < -eps) {
                        float t = c1 / (c1 - c2);          /* S + t (T - S) liegt auf der Geraden */
                        T[0] = S[0] + t * (T[0] - S[0]); T[2] = S[2] + t * (T[2] - S[2]);
                        mask |= 4;
                    }
                } else if (c1 < -eps) {
                    if (c2 > eps) {
                        float t = c1 / (c1 - c2);
                        S[0] = S[0] + t * (T[0] - S[0]); S[2] = S[2] + t * (T[2] - S[2]);
                        mask |= 2;
                    } else mask |= 1;
                }
            }
            if ((mask & 1) || !mask) continue;
            if ((mask & 2) && found < max) { memcpy(out[found], S, sizeof S); found++; }
            if ((mask & 4) && found < max) { memcpy(out[found], T, sizeof T); found++; }
        }
    }
    return found;
}

/* Der Ring, ein Bild. Reihenfolge wie im Tick der DC: erst `FUN_8c039d90`
 * (nachsetzen), dann `FUN_8c039008` (abwerfen). */
static void ring_tick(void)
{
    float near_q[4][3], far_q[4][3];
    if (!traffic_build_near_quad(near_q)) return;
    if (!traffic_build_far_quad(far_q))   return;

    /* Abwurf zuerst, damit die freigewordenen Plaetze noch in diesem Bild
     * nachgesetzt werden koennen.  (1592) BELEGT: FUN_8c03ae0a ruft unter
     * `*0x8c205998 != 0` erst FUN_8c039008 (Abwurf), dann FUN_8c039d90
     * (Einsetzen), beide VOR der Fahrzeugschleife -- wie hier. */
    for (int i = 0; i < s_count; i++) {
        TrafficCar *c = &s_cars[i];
        if (!c->active) continue;
        if (traffic_point_in_quad(far_q, c->pos)) continue;
        c->active = 0;
        if (c->obj) c->obj->flags &= ~OBJ_FLAG_ACTIVE;
        if (s_free_top < TRAFFIC_MAX) s_free[s_free_top++] = i;
        s_dropped++;
    }

    if (s_free_top <= 0) return;          /* Freiliste leer -> raus, wie im ROM */

    float xs[32][3];
    int nx = edge_old() ? traffic_border_crossings(near_q, xs, 32) : rom_clip_points(near_q, xs, 32);
    if (nx > 32) nx = 32;
    for (int k = 0; k < nx && s_free_top > 0; k++) {
        int idx = s_free[--s_free_top];
        car_place_at(&s_cars[idx], xs[k]);
        if (!s_cars[idx].active) s_free[s_free_top++] = idx;   /* zurueck */
    }
}

/* (1202) Traffic lights.  FUN_8c0f1020 (main loop 0x8c04d834, one call per
 * logic tick) runs three phase machines, one per junction TYPE -- the u16
 * array at 0x8c2dfd7c, index = road+0x31 (ROAS header byte [12]): group g
 * has g+2 directions, phases 0..g+1 with 100 (amber) between them; green
 * lasts (rate/2)*5 ticks = 5 s, amber (rate/2)*4 = 4 s; FUN_8c0f0e80 starts
 * every group at phase 0 with timer 1 (straight to amber).  The traffic tick
 * (FUN_8c03ae0a 0x8c03d70e..0x8c03d812): a road with road+0x30 != 0 (byte
 * [11]) whose group phase != road+0x32 (byte [13], its green phase) makes a
 * car with 0 < stop < 4000 and stop < gap slow to (stop/4000)*cruise, stop =
 * remaining road length - 300; 1 % of drivers (car+0x10 >= 0.99) run it.
 * The lamp meshes (byte +5 in G_8c2d3030 via FUN_8c0f0ce0/0db0): tl_lamps().
 * HH_TRAFFIC_LIGHTS=0 = no lights (old). */
static int traffic_lights_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_LIGHTS"); on = !(e && e[0] == '0'); }
    return on;
}
/* (1203) FUN_8c0f0ce0 (on) / FUN_8c0f0db0 (off): byte +5 of every lamp of
 * one colour of one direction in the object register G_8c2d3030 -- the
 * OBJS reader starts every static object at +5 = 1 (0x8c0baecc), the start of
 * the traffic then sets green / red (2023, traffic_lights_init).  The port
 * maps +5 to OBJ_FLAG_VISIBLE.  HH_TRAFFIC_LAMPS=0 = lamps left alone. */
static void tl_lamps(int g, int dir, int col, int on)
{
    static int en = -1;
    if (en < 0) { const char *e = getenv("HH_TRAFFIC_LAMPS"); en = !(e && e[0] == '0'); }
    const AswTlGroup *t = asw_tl_group(g);
    if (!en || !t || dir < 0 || dir >= t->ndir) return;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    for (int k = 0; k < t->n[dir]; k++) {
        int ri = t->lamp[dir][col][k];
        const AswRegEntry *re = (ri < asw_registry_count()) ? asw_registry_entry(ri) : NULL;
        GameObject *o = (re && re->obj_index >= 0) ? objman_get(mgr, re->obj_index) : NULL;
        if (getenv("HH_TRAFFIC_LIGHT_TRACE")) {
            static int said = 0;
            if (said < 6) { said++; fprintf(stderr, "[traffic] Lampe Gruppe %d Richtung %d Farbe %d: Register %d -> %s%s\n",
                g, dir, col, ri, o ? o->name : "(kein Objekt)", on ? " an" : " aus"); }
        }
        if (!o) continue;
        if (on) o->flags |= OBJ_FLAG_VISIBLE; else o->flags &= ~OBJ_FLAG_VISIBLE;
    }
}
/* (2023) FUN_8c0f0f1c, called by the start of the traffic (0x8c03a38a, before
 * anything can end it): in every group direction 0 gets green, all others red,
 * the rest is dark.  Without it every lamp of a direction burnt until that
 * direction switched for the first time.  HH_TRAFFIC_LAMP_INIT=0 = alt. */
static int s_tl_init;
void traffic_lights_init(void) { s_tl_init = 1; }
static void traffic_lights_tick(float dt)
{
    if (!traffic_lights_on()) return;
    if (s_tl_init) {
        const char *v = getenv("HH_TRAFFIC_LAMP_INIT");
        s_tl_init = 0;
        if (!(v && v[0] == '0'))
            for (int g = 0; g < 3; g++)
                for (int d = 0; d < g + 2; d++) { tl_lamps(g, d, 0, d != 0); tl_lamps(g, d, 1, 0); tl_lamps(g, d, 2, d == 0); }
    }
    for (int g = 0; g < 3; g++) {
        s_tl_timer[g] -= dt;
        if (s_tl_timer[g] > 0.0f) continue;
        if (s_tl_phase[g] != 100) {
            int p = s_tl_phase[g];
            tl_lamps(g, p, 1, 1); tl_lamps(g, p, 2, 0);          /* this way: amber on, green off */
            s_tl_next[g]  = (p + 1) % (g + 2);
            s_tl_prev_green[g] = p;
            s_tl_phase[g] = 100;
            s_tl_timer[g] = 4.0f;
        } else {
            int p = s_tl_prev_green[g], q = s_tl_next[g];
            tl_lamps(g, p, 0, 1); tl_lamps(g, p, 1, 0);          /* old way: red on, amber off */
            tl_lamps(g, q, 2, 1); tl_lamps(g, q, 0, 0);          /* next way: green on, red off */
            s_tl_phase[g] = q;
            s_tl_timer[g] = 5.0f;
        }
        if (getenv("HH_TRAFFIC_LIGHT_TRACE"))
            fprintf(stderr, "[traffic] Ampelgruppe %d -> Phase %d (Bild %u)\n", g, s_tl_phase[g], kmyGetFrameCount());
    }
}
/* remaining road length from the car (ground plane, like FUN_8c0a8198) */
static float car_road_left(const TrafficCar *c)
{
    const RoasNode *n = &g_roas.nodes[c->road];
    float a[3], b[3], left = 0.0f;
    road_point(c->road, c->point, a); road_point(c->road, c->point + 1, b);
    left += hh_dist2d(a, b) * (1.0f - c->t);
    for (int k = c->point + 1; k + 1 < n->point_count; k++) {
        road_point(c->road, k, a); road_point(c->road, k + 1, b);
        left += hh_dist2d(a, b);
    }
    return left;
}

/* (1201) Car following, ROM FUN_8c03ae0a 0x8c03cdbc..0x8c03da74: the nearest
 * car ahead on the same road and lane (gap minus the vehicle table at
 * 0x8c148914 + 52*code: +0 front, +4 length, +8 width) sets the target --
 * gap > 3000 free; 200..3000 blend leader speed -> own cruise; <= 200 half
 * the leader's speed; < 50 and faster: snap to the leader.  Speed moves to
 * the target by 10 per tick (the ROM's brake step).  Port simplifications:
 * gap = centre distance - half of both lengths (the DC measures to the
 * leader's four corners), and no look-ahead onto the connecting road.
 * HH_TRAFFIC_FOLLOW=0 = every car at its cruise speed, through each other. */
static const float s_veh_len[17] = {
    499, 557, 490, 490, 490, 490, 490, 570, 570, 559, 448, 502, 517, 585, 517, 508, 505
};
/* (1238) Vehicle table 0x8c148908 + 52*code: +0xc front overhang ahead of the
 * origin, +0x10 length, +0x14 width (0x8c148914/18/1c). */
static const float s_veh_front[17] = { 95, 110, 82, 82, 82, 82, 103, 82, 82, 79, 99, 86, 103, 98, 123, 124, 88 };
static const float s_veh_width[17] = { 205, 224, 214, 214, 214, 214, 198.5f, 222, 261, 230, 177, 208, 208, 231, 209, 223, 237 };

/* (1238) ROM FUN_8c03ae0a 0x8c03cf92..0x8c03d2ba: the gap to another car is
 * a ray along MY body heading against ITS four corners (FUN_8c039300:
 * front ahead of the origin, length-front behind, +/- width/2).  Per corner:
 * t = projection on my heading (FUN_8c097a9a); t <= 0 skip; gap = max(0,
 * t - my front); gap <= 3000; accepted when the corners lie on both sides
 * of my line, else when the corner is within my half width of it
 * (FUN_8c0a81d0).  The leader's speed counts as speed * cos^2 of the angle
 * between the bodies, 0 when it comes towards me (0x8c03d23c..0x8c03d2a6).
 * Returns 1 and the gap / effective speed when the box is in my way. */
static int car_box_gap(const TrafficCar *c, const TrafficCar *o, float *gap_out, float *v_out)
{
    if (!c->obj || !o->obj) return 0;
    float fx, fz, ox, oz;
    obj_forward_from_yaw(c->obj->rot[1], &fx, &fz);
    obj_forward_from_yaw(o->obj->rot[1], &ox, &oz);
    int cs = (c->slot >= 0 && c->slot < 17) ? c->slot : 0, os = (o->slot >= 0 && o->slot < 17) ? o->slot : 0;
    float of = s_veh_front[os], ob = s_veh_len[os] - of, ow = 0.5f * s_veh_width[os];
    float cx[4], cz[4];
    const float lz[4] = { of, of, -ob, -ob }, lx[4] = { -ow, ow, ow, -ow };
    for (int k = 0; k < 4; k++) { cx[k] = o->pos[0] + ox * lz[k] + oz * lx[k]; cz[k] = o->pos[2] + oz * lz[k] - ox * lx[k]; }
    int left = 0, right = 0;
    for (int k = 0; k < 4; k++) { float cr = fx * (cz[k] - c->pos[2]) - fz * (cx[k] - c->pos[0]); if (cr > 0) left = 1; else right = 1; }
    float hw = 0.5f * s_veh_width[cs], best = 1e10f; int hit = 0;
    for (int k = 0; k < 4; k++) {
        float t = (cx[k] - c->pos[0]) * fx + (cz[k] - c->pos[2]) * fz;
        if (t <= 0.0f) continue;
        float g = t - s_veh_front[cs]; if (g < 0.0f) g = 0.0f;
        if (g >= best || g > 3000.0f) continue;
        if (!(left && right)) {
            float qx = c->pos[0] + t * fx - cx[k], qz = c->pos[2] + t * fz - cz[k];
            if (qx * qx + qz * qz >= hw * hw) continue;
        }
        best = g; hit = 1;
    }
    if (!hit) return 0;
    float d = fx * ox + fz * oz;
    *gap_out = best;
    *v_out = d < 0.0f ? 0.0f : o->speed * d * d;
    return 1;
}

/* (1597) Anfahren/Bremsen wie FUN_8c03ae0a 0x8c03d93c..0x8c03da76, je
 * Logiktakt, Tempo in ROM-Einheiten je Takt (Port: je Sekunde = * rate):
 *   d = Ziel - Tempo
 *   d > 0:  Verzoegerung +0x4c == 0 ? (d < 1 ? Tempo = Ziel : Tempo += 1)
 *                                   : +0x4c -= 1
 *   d <= 0: fr = frand(); +0x4c = Tempo < 4 ? cc4(10,25) + (int)(20 fr^8)
 *                                         : cc4(0,6);
 *           d > -1 ? Tempo = Ziel : Tempo -= (+0x118 > 0 ? 10 : 1)
 * +0x118 (Haltezeit 5 s, Ziel 0) braucht **0x8c151ddc == 1; den Satz legt
 * nur API[276] an, das im cd1-Korpus keinen Aufrufer hat (1598) -- auf cd1
 * also nie, immer -1 wie hier.  Vorher: +-10 je Takt in beide Richtungen
 * (die Notbremsstufe), keine Reaktionszeit.  HH_TRAFFIC_ACCEL_OLD=1 = alt. */
static int s_frame_ticks;   /* (1602) */
static int accel_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TRAFFIC_ACCEL_OLD"); old = (e && e[0] == '1'); }
    return old;
}
static void speed_step(TrafficCar *c, float tgt, float rate, float dt, int nt)
{
    if (accel_old()) {
        float step = 10.0f * rate * (dt * rate);
        if (c->speed > tgt) { c->speed -= step; if (c->speed < tgt) c->speed = tgt; }
        else if (c->speed < tgt) { c->speed += step; if (c->speed > tgt) c->speed = tgt; }
        return;
    }
    if (rate <= 0.0f) return;
    float v = c->speed / rate, t = tgt / rate;
    for (int k = 0; k < nt; k++) {
        float d = t - v;
        float v0 = v;   /* (1606) */
        if (d > 0.0f) {
            if (c->delay == 0) v = (d < 1.0f) ? t : v + 1.0f;
            else c->delay--;
        } else {
            float fr = dc_frand();
            float f8 = fr * fr; f8 *= f8; f8 *= f8;
            if (v < 4.0f) c->delay = dc_rand_range(10, 25) + (int)(20.0f * f8);
            else          c->delay = dc_rand_range(0, 6);
            v = (d > -1.0f) ? t : v - 1.0f;
        }
        c->dv_rom = v - v0; c->v_rom = v;   /* (1606) Bremslicht */
    }
    c->speed = v * rate;
}

/* (1604) Vordermann ueber Spuren hinweg, FUN_8c03ae0a 0x8c03d304..0x8c03d522:
 * gleiche Strasse, anderer vorn, keiner im Uebergang; Kandidat, wenn
 *   (eigene+0x60 <= 60 und Flagge 124: seine Spur in [meine Spur, mein Ziel])
 *   oder (seine+0x60 <= 60 und Flagge 120: meine Spur in [seine Spur, sein Ziel])
 *   (oder die +0x50-Faelle 116/112 -- wirken nur im Wechseltakt, nicht gebaut).
 * Ohne anstehenden Wechsel (Ziel = Spur, Zaehler 0) ist das "gleiche Spur".
 * HH_TRAFFIC_LANECAND_OLD=1 = nur gleicher Versatz (alt). */
static int drive_mode(void);
static int off50_exact(void);   /* (1613) */
static long s_cand_extra, s_cand_lost;   /* (1604) */
static int in_iv(int x, int a, int b) { return (a <= b) ? (x >= a && x <= b) : (x <= a && x >= b); }
static int lc_old(void);
static int rom_lane_cand(const TrafficCar *c, const TrafficCar *o)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_TRAFFIC_LANECAND_OLD"); old = (e && e[0] == '1'); }
    if (old || !drive_mode() || lc_old()) return fabsf(o->lane_off - c->lane_off) <= 1.0f;
    int r = (c->lc_timer <= 60 && in_iv(o->lane, c->lane, c->lane_tgt))       /* 124 */
         || (o->lc_timer <= 60 && in_iv(c->lane, o->lane, o->lane_tgt))       /* 120 */
         || (o->lane == c->lane && (!off50_exact() || c->off50 || o->off50));   /* (1613) mit +0x50; (1606) 116 = seine Spur in [meine Spur, meine vorige]
                                   * (0x8c03d3f6..0x8c03d450), 112 umgekehrt (..0x8c03d4a6),
                                   * je mit +0x50; +0x54 = Spur ausser im Wechseltakt -> "gleiche
                                   * Spur". +0x50 (Abstand zum Lenkziel > 10) als 1 angenommen. */
    int same = fabsf(o->lane_off - c->lane_off) <= 1.0f;
    if (r && !same) s_cand_extra++;      /* Diagnose: nur die ROM-Regel */
    if (!r && same) s_cand_lost++;       /* Diagnose: nur die alte Regel */
    return r;
}

static long s_stop_hold, s_emerg;   /* (1611) */
static long s_hazards;   /* (1612) */
static int hazard_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_HAZARD"); on = !(e && e[0] == '0'); }
    return on;
}
/* (1631) Der SPIELER als Vordermann, ROM FUN_8c03ae0a 0x8c03c900..0x8c03cb88,
 * VOR der Fahrzeugschleife (sie vergleicht dann gegen dieses Ergebnis):
 *   H = Blickrichtung des eigenen Wagens (Objektmatrix 0x8c09ae84, negiert),
 *   P = Lage des besessenen Objekts *0x8c25abac (0x8c09aeb2);
 *   t = Projektion von P auf die Linie Wagen -> Wagen+H (FUN_8c097a9a);
 *   0 <= t <= 3000, sonst kein Kandidat;
 *   Querabstand |Wagen + t*H - P| (2D) < 200 + 0.5*Breite (0x8c14891c);
 *   Luecke = t + Tabelle+0xc - Tabelle+0x10 - 100 (0x8c03cb4a..cb5e);
 *   Tempo  = *0x8c2e1584 (Fahrzeugtempo, km/h) * d^2, d = Skalarprodukt der
 *            beiden 2D-Blickrichtungen, < 0 -> 0 (0x8c03cae8..cb78).
 * Die km/h-Zahl steht im ROM unmittelbar neben Wagentempi in Einheiten je
 * Takt (100 km/h = 2778 cm/s ~ 93 Einheiten je 1/30 s); der Port fuehrt
 * Wagentempi je Sekunde, also * Takt.  Zu Fuss ist das Fahrzeugtempo 0 --
 * die Wagen halten vor Jack.  HH_TRAFFIC_PLAYER_LEAD=0 = alt (Spieler
 * unsichtbar fuer den Verkehr). */
static int player_lead(const TrafficCar *c, float *gap_out, float *v_out)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_PLAYER_LEAD"); on = !(e && e[0] == '0'); }
    if (!on || !c->obj) return 0;
    int ps = asb_get_player_slot();
    const GameObject *p = (ps >= 0) ? objman_get(objman_get_global(), ps) : NULL;
    if (!p) return 0;
    float fx, fz, px, pz;
    obj_forward_from_yaw(c->obj->rot[1], &fx, &fz);
    obj_forward_from_yaw(p->rot[1], &px, &pz);
    float dx = p->pos[0] - c->pos[0], dz = p->pos[2] - c->pos[2];
    float t = dx * fx + dz * fz;
    if (t < 0.0f || t > 3000.0f) return 0;
    float qx = c->pos[0] + t * fx - p->pos[0], qz = c->pos[2] + t * fz - p->pos[2];
    int cs = (c->slot >= 0 && c->slot < 17) ? c->slot : 0;
    if (!(sqrtf(qx * qx + qz * qz) < 200.0f + 0.5f * s_veh_width[cs])) return 0;
    float d = fx * px + fz * pz;
    if (d < 0.0f) d = 0.0f;
    float kmh = bike_active() ? bike_speed() * 0.036f : 0.0f;
    *gap_out = t + s_veh_front[cs] - s_veh_len[cs] - 100.0f;
    *v_out = kmh * d * d * (float)video_tick_rate();
    return 1;
}

static void traffic_follow(float dt)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_FOLLOW"); on = !(e && e[0] == '0'); }
    if (!on) return;
    float rate = (float)video_tick_rate();
    static float tick_acc = 0.0f;   /* (1597) Logiktakte dieses Bildes */
    tick_acc += dt * rate;
    int nt = (int)tick_acc;
    tick_acc -= (float)nt;
    s_frame_ticks = nt;   /* (1602) auch fuer den Spurwechsel-Zaehler */
    for (int i = 0; i < s_count; i++) {
        TrafficCar *c = &s_cars[i];
        if (!c->active) continue;
        if (c->cruise <= 0.0f) c->cruise = c->speed;
        float prog = (float)c->point + c->t, best = 1e10f, vlead = 0.0f;
        int lead = -1;   /* (1612) Platz 80 */
        int lead_player = 0;   /* (1631) Stapel+0x6c == 0 */
        float vpre = c->speed;   /* (1612) Platz 32 vor dem Takt */
        float li = (c->slot >= 0 && c->slot < 17) ? s_veh_len[c->slot] : 500.0f;
        static int boxr = -1;
        if (boxr < 0) { const char *e = getenv("HH_TRAFFIC_BOX"); boxr = !(e && e[0] == '0'); }
        {   /* (1631) erst der Spieler, dann die Wagen */
            float g, v;
            if (player_lead(c, &g, &v) && g < best) { best = g; vlead = v; lead = -1; lead_player = 1;
                static int pt = -1; if (pt < 0) pt = getenv("HH_TRAFFIC_PLAYER_TRACE") != NULL;
                if (pt && kmyGetFrameCount() % 30 == 0)
                    fprintf(stderr, "[spielerlead] Bild %u: #%d Luecke %.0f v_lead %.0f eigenes %.0f Reise %.0f Wagen %.1f %.1f\n",
                            kmyGetFrameCount(), i, (double)g, (double)v, (double)c->speed, (double)c->cruise, (double)c->pos[0], (double)c->pos[2]); }
        }
        if (boxr) {   /* (1238) ROM candidate cases 0x8c03cde0..0x8c03cf32 + box gap */
            for (int j = 0; j < s_count; j++) {
                TrafficCar *o = &s_cars[j];
                if (j == i || !o->active) continue;
                int cand;
                if (!o->in_jct) cand = (o->road == c->road && (c->in_jct ? fabsf(o->lane_off - c->lane_off) <= 1.0f : rom_lane_cand(c, o)));   /* (1604) */
                else if (!c->in_jct) cand = (o->old_road != c->road) || fabsf(o->old_off - c->lane_off) <= 1.0f;
                else cand = (o->old_road != c->old_road) || fabsf(o->old_off - c->old_off) <= 1.0f;
                if (!cand) continue;
                float g, v;
                if (getenv("HH_TRAFFIC_BOX_WHO") && c->speed < 5.0f && kmyGetFrameCount() % 100 == 0) {
                    int hit2 = car_box_gap(c, o, &g, &v);
                    fprintf(stderr, "[boxwho] Bild %u: #%d (S%d jct %d alt S%d) sieht #%d (S%d jct %d alt S%d bei %.0f,%.0f v %.0f): %s Luecke %.0f v_eff %.0f\n",
                            kmyGetFrameCount(), i, c->road, c->in_jct, c->old_road, j, o->road, o->in_jct, o->old_road,
                            (double)o->pos[0], (double)o->pos[2], (double)o->speed, hit2 ? "TREFFER" : "frei", hit2 ? (double)g : 0.0, hit2 ? (double)v : 0.0);
                }
                if (car_box_gap(c, o, &g, &v) && g < best) { best = g; vlead = v; lead = j; lead_player = 0;
                    static long nk[4]; static int said_k = 0; static const char *bt = (const char *)1;
                    if (bt == (const char *)1) bt = getenv("HH_TRAFFIC_BOX_TRACE");
                    if (bt) { int k = !o->in_jct ? 0 : (!c->in_jct ? (o->old_road != c->road ? 1 : 2) : (o->old_road != c->old_road ? 3 : 2));
                        nk[k]++; if (kmyGetFrameCount() % 500 == 0 && said_k < 20) { said_k++;
                        fprintf(stderr, "[box] Bild %u: Vordermann-Wahlen gleiche Strasse %ld, Kreuzung quer %ld, Kreuzung gleiche Herkunft %ld, beide quer %ld\n",
                                kmyGetFrameCount(), nk[0], nk[1], nk[2], nk[3]); } } }
            }
            goto have_leader;
        }
        static int jlook = -1;
        if (jlook < 0) { const char *e = getenv("HH_TRAFFIC_JCT_LEAD"); jlook = !(e && e[0] == '0'); }
        for (int j = 0; j < s_count; j++) {
            TrafficCar *o = &s_cars[j];
            if (j == i || !o->active) continue;
            /* (1237) ROM 0x8c03cde0..0x8c03cf32: besides "same road, same
             * lane", a car IN the junction (+0x84) counts for a car not in
             * it when its old road (+0xb0) is my road and its old lane
             * (+0xb4) my lane -- it has just left my road ahead of me; and
             * two cars in the junction from the same old road and lane
             * follow each other.  Without these, a car behind ran into one
             * that had turned off (S36_BA, 468 overlap frames). */
            int junction_lead = 0;
            if (jlook && o->in_jct && !c->in_jct && o->old_road == c->road && fabsf(o->old_off - c->lane_off) <= 1.0f)
                junction_lead = 1;
            else if (jlook && o->in_jct && c->in_jct && o->old_road == c->old_road && fabsf(o->old_off - c->old_off) <= 1.0f) {
                if (o->road == c->road && (float)o->point + o->t <= prog) continue;
                if (o->road != c->road) continue;
                junction_lead = 1;
            }
            if (!junction_lead) {
                if (o->road != c->road) continue;
                if (fabsf(o->lane_off - c->lane_off) > 1.0f) continue;
                if ((float)o->point + o->t <= prog) continue;
                if (o->in_jct && !c->in_jct) continue;   /* it is behind me in the junction leading here */
            }
            float lj = (o->slot >= 0 && o->slot < 17) ? s_veh_len[o->slot] : 500.0f;
            float gap = hh_dist2d(o->pos, c->pos) - 0.5f * (li + lj);
            if (gap < best) { best = gap; vlead = o->speed; lead = j; lead_player = 0; }
        }
    have_leader:
        if (traffic_lights_on() && c->road >= 0 && c->road < g_roas.node_count) {   /* (1202) red light */
            const uint8_t *h = g_roas.nodes[c->road].header;
            if (h[11] && h[12] < 3 && s_tl_phase[h[12]] != (int)h[13] && c->rnd < 0.99f) {
                float stop = car_road_left(c) - 300.0f;
                if (getenv("HH_TRAFFIC_BOX_WHO") && c->speed < 5.0f && kmyGetFrameCount() % 100 == 0)
                    fprintf(stderr, "[redwho] Bild %u: #%d S%d jct %d Ampelgruppe %d Phase %d gruen %d Rest %.0f stop %.0f\n", kmyGetFrameCount(), i, c->road, c->in_jct,
                            h[12], s_tl_phase[h[12]], h[13], (double)car_road_left(c), (double)stop);
                if (stop > 0.0f && stop < 4000.0f && stop < best) {
                    float tgt = (stop / 4000.0f) * c->cruise;
                    if (hazard_on() && c->hazard > 0) tgt = 0.0f;   /* (1612) Warnblinker zuerst */
                    speed_step(c, tgt, rate, dt, nt);   /* (1597) */
                    continue;
                }
            }
        }
        float target = c->cruise;
        if (best <= 3000.0f) {
            if (best > 200.0f) target = vlead + (c->cruise - vlead) * ((best - 200.0f) / 2800.0f);
            else               target = vlead * 0.5f;
            static int sr = -1;
            if (sr < 0) { const char *e = getenv("HH_TRAFFIC_STOPRULE"); sr = !(e && e[0] == '0'); }
            if (sr) {
                /* (1611) 0x8c03d630..0x8c03d66a: Abstand < 250, Tempo < 5 (ROM-
                 * Einheiten je Takt) und < erlaubt -> Ziel 0 (nicht anrollen).
                 * 0x8c03d88c..0x8c03d8ca: Abstand < 50, Tempo > erlaubt -> Tempo,
                 * Ziel UND +0x3c = erlaubt; danach der normale Temposchritt
                 * (0x8c03d93c..).  Die +0x3c-Absenkung haelt bis zur Kreuzung (1610). */
                if (best < 250.0f && c->speed < 5.0f * rate && c->speed < vlead) { target = 0.0f; s_stop_hold++; }
                /* (1631) nur hinter einem WAGEN: 0x8c03d898 fragt Stapel+0x6c, den
                 * die Wagenfaelle auf 1 setzen (0x8c03d2a8, 0x8c03d5b4), der
                 * Spielerfall auf 0 (0x8c03cb78). */
                if (best < 50.0f && c->speed > vlead && !lead_player) { c->speed = vlead; c->cruise = vlead; target = vlead; s_emerg++; }
            } else
            if (best < 50.0f && c->speed > vlead) { c->speed = vlead; continue; }
        }
        if (hazard_on() && c->hazard > 0) target = 0.0f;   /* (1612) 0x8c03d608: Warnblinker -> Ziel 0 */
        speed_step(c, target, rate, dt, nt);   /* (1597) */
        if (c->speed < 0.0f) c->speed = 0.0f;
        /* (1612) 0x8c03da88..0x8c03db0a: Abstand < 50, Hindernis, Tempo-
         * aenderung im Takt < -9,259 (ROM-Einheiten) -> eigenes +0x0c =
         * 15 s, Hindernis-Fahrzeug 10 s (Takte/s = rate). */
        if (hazard_on() && nt > 0 && best < 50.0f && lead >= 0 && (c->speed - vpre) / rate < -9.259259f) {
            c->hazard = 15 * (int)rate; s_cars[lead].hazard = 10 * (int)rate; s_hazards++;
        }
    }
}

/* point p offset sideways by off along (dz,-dx) of the segment a->b, xz */
static void lane_shift(const float a[3], const float b[3], float off, float out[2], const float p[3])
{
    float dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz);
    out[0] = p[0]; out[1] = p[2];
    if (l > 1e-3f) { out[0] += dz / l * off; out[1] += -dx / l * off; }
}
static int curve_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_CURVE"); on = !(e && e[0] == '0'); }
    return on;
}
/* (1206) FUN_8c03ae0a 0x8c03c04e..0x8c03c2d8: control point = intersection
 * of the lane-shifted last segment of the old road (old lane) with the
 * lane-shifted first segment of the new road (new lane), FUN_8c0963de; kept
 * only when its projection onto old end -> new start (FUN_8c097a9a) lies in
 * [0,1], else the midpoint (0x8c03c29a, * 0.5).  Start = the car (+0x18),
 * end = new road point 0 shifted by the new lane.  Called after the road and
 * lane switched; old_off = the old lane offset. */
static void car_build_curve(TrafficCar *c, int old_road, float old_off, const float start[3])
{
    c->jlen = 0.0f;
    if (!curve_on()) return;
    const RoasNode *on = &g_roas.nodes[old_road], *nn = &g_roas.nodes[c->road];
    if (on->point_count < 2 || nn->point_count < 2) return;
    float a0[3], a1[3], b0[3], b1[3], A0[2], A1[2], B0[2], B1[2];
    road_point(old_road, on->point_count - 2, a0); road_point(old_road, on->point_count - 1, a1);
    road_point(c->road, 0, b0); road_point(c->road, 1, b1);
    lane_shift(a0, a1, old_off, A0, a0); lane_shift(a0, a1, old_off, A1, a1);
    lane_shift(b0, b1, c->lane_off, B0, b0); lane_shift(b0, b1, c->lane_off, B1, b1);
    c->bz[0][0] = start[0]; c->bz[0][1] = start[2];
    c->bz[2][0] = B0[0];    c->bz[2][1] = B0[1];
    int ok = 0;
    float X_[2];
    if (hh_line_isect(A0, A1, B0, B1, X_)) {
        float X = X_[0], Z = X_[1];
        float ex = B0[0] - A1[0], ez = B0[1] - A1[1], ee = ex * ex + ez * ez;
        if (ee > 1e-6f) {
            float u = ((X - A1[0]) * ex + (Z - A1[1]) * ez) / ee;
            if (u >= 0.0f && u <= 1.0f) { c->bz[1][0] = X; c->bz[1][1] = Z; ok = 1; }
        }
    }
    if (!ok) { c->bz[1][0] = (c->bz[0][0] + c->bz[2][0]) * 0.5f; c->bz[1][1] = (c->bz[0][1] + c->bz[2][1]) * 0.5f; }
    float prev[2] = { c->bz[0][0], c->bz[0][1] }, len = 0.0f;
    for (int k = 1; k <= 16; k++) {
        float q[2]; bez_eval(c->bz, (float)k / 16.0f, q);
        len += sqrtf((q[0] - prev[0]) * (q[0] - prev[0]) + (q[1] - prev[1]) * (q[1] - prev[1]));
        prev[0] = q[0]; prev[1] = q[1];
    }
    c->jlen = len;
    if (getenv("HH_TRAFFIC_CURVE_TRACE")) {
        static int said = 0;
        if (said < 6) { said++; fprintf(stderr, "[traffic] Kurve %d->%d: Start (%.0f,%.0f) Kontroll (%.0f,%.0f)%s Ziel (%.0f,%.0f) Laenge %.0f (gerade %.0f)\n",
            old_road, c->road, c->bz[0][0], c->bz[0][1], c->bz[1][0], c->bz[1][1], ok ? "" : " [Mitte]",
            c->bz[2][0], c->bz[2][1], len, sqrtf((c->bz[2][0]-c->bz[0][0])*(c->bz[2][0]-c->bz[0][0])+(c->bz[2][1]-c->bz[0][1])*(c->bz[2][1]-c->bz[0][1]))); }
    }
}

/* (1204) the segment the car is on: across the junction (old end -> first
 * point of the new road) or between two points of its road */
static void car_segment(const TrafficCar *c, float a[3], float b[3])
{
    if (c->in_jct) { a[0] = c->jfrom[0]; a[1] = c->jfrom[1]; a[2] = c->jfrom[2]; road_point(c->road, 0, b); return; }
    road_point(c->road, c->point,     a);
    road_point(c->road, c->point + 1, b);
}

/* (1600) Fahren ENTLANG DER GIERUNG auf offener Strasse, wie FUN_8c03ae0a:
 *   Lenken (0x8c03b4b4..0x8c03b670, Gesetz aus (1207)) auf das Ziel
 *   P[k] + Spurversatz, k = +0x7c = point+1;
 *   Fahren entlang +0x30 mit Tempo * 0.9259259 (0x8c03b69c, FUN_8c038f10);
 *   Weiterschalten (0x8c03bcca..0x8c03bd60): FUN_8c0977c2 = Seitentest der
 *   Lage gegen die Gerade durch P[k] in Richtung des Versatzvektors, also
 *   die Senkrechte durch P[k] -- hier als Skalarprodukt mit der
 *   Abschnittsrichtung (spiegelungsfest).  `t` ist nur noch die Projektion
 *   (fuer Folgen, Ampel, Strassenende).  Vorher klebte die Lage an der
 *   Spurlinie; Spurwechsel/Neuwuerfe waeren Seitenspruenge gewesen.
 *   HH_TRAFFIC_DRIVE=0 = alt.  In der Kreuzung bleibt die Kurve (1206). */
static int drive_mode(void)
{
    static int m = -1;
    if (m < 0) { const char *e = getenv("HH_TRAFFIC_DRIVE"); m = !(e && e[0] == '0'); }
    return m;
}
static float steer_toward(float y, float tgt, float ticks)
{
    const float DEG = 0.01745329f, PI = 3.14159265f;
    for (int it = 0; it < 8 && ticks > 1e-4f; it++) {
        float f = ticks > 1.0f ? 1.0f : ticks; ticks -= f;
        float d = tgt - y; while (d > PI) d -= 2 * PI; while (d < -PI) d += 2 * PI;
        float k = fabsf(d) > PI * 0.5f ? 1.0f : fabsf(d) * 0.6366197f;
        float step = DEG * (0.5f + 10.0f * k) * f;
        if (fabsf(d) < DEG || fabsf(d) <= step) y = tgt;
        else y += d > 0 ? step : -step;
    }
    while (y > PI) y -= 2 * PI;
    while (y < -PI) y += 2 * PI;
    return y;
}
static void lane_target(const TrafficCar *c, int k, float out[3])
{
    float a[3], b[3];
    road_point(c->road, k - 1, a); road_point(c->road, k, b);
    out[0] = b[0]; out[1] = b[1]; out[2] = b[2];
    float dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz);
    if (l > 1e-3f && c->lane_off != 0.0f) { out[0] += dz / l * c->lane_off; out[2] += -dx / l * c->lane_off; }
}
static float s_xte_max; static long s_xte_frames, s_xte_n;   /* (1600) Diagnose */
static long s_rerolls;   /* (1601) */
long traffic_reroll_count(void) { return s_rerolls; }
static void lc_tick(TrafficCar *c);
static int lc_old(void);
/* (1613) Blinker aus genau nach ROM: +0x50 = 2D-Abstand zum versetzten
 * Lenkziel > 10 (FUN_8c0a7fda); faellt er auf <= 10 (und > 0), werden +0x50
 * und +0xf8 geloescht.  HH_TRAFFIC_OFF50=0 = Naeherung aus (1606). */
static long s_off50_clears;
static int off50_exact(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_OFF50"); on = !(e && e[0] == '0'); }
    return on;
}
static void drive_step(TrafficCar *c, int i, float dt)
{
    if (!lc_old()) lc_tick(c);   /* (1602) */
    int n = g_roas.nodes[c->road].point_count;
    if (c->point + 1 >= n) return;
    unsigned now = kmyGetFrameCount();
    float T[3]; lane_target(c, c->point + 1, T);
    float tx = T[0] - c->pos[0], tz = T[2] - c->pos[2];
    if (off50_exact()) {   /* (1613) 0x8c03b76a..0x8c03b882 */
        float dd = sqrtf(tx * tx + tz * tz);
        if (dd > 10.0f) c->off50 = 1;
        else if (dd > 0.0f && c->off50) { c->off50 = 0; c->blink = 0; s_off50_clears++; }
    }
    float tgt = (tx * tx + tz * tz > 1e-6f) ? obj_yaw_for_direction(tx, tz) : c->yaw;
    if (c->yaw_frame == 0 || now - c->yaw_frame > 2 || s_placed_frame[i] + 1 >= now) c->yaw = tgt;
    else c->yaw = steer_toward(c->yaw, tgt, dt * (float)video_tick_rate());
    c->yaw_frame = now;
    static float k926 = -1.0f;
    if (k926 < 0.0f) { const char *e = getenv("HH_TRAFFIC_926"); k926 = (e && e[0] == '0') ? 1.0f : 0.9259259f; }
    float fx = 0.0f, fz = 0.0f; obj_forward_from_yaw(c->yaw, &fx, &fz);
    float stepl = c->speed * k926 * dt;
    c->pos[0] += fx * stepl; c->pos[2] += fz * stepl;
    /* Weiterschalten: Senkrechte durch P[point+1] ueberquert? */
    while (c->point + 1 < n) {
        float a[3], b[3];
        road_point(c->road, c->point, a); road_point(c->road, c->point + 1, b);
        float dx = b[0] - a[0], dz = b[2] - a[2];
        if ((c->pos[0] - b[0]) * dx + (c->pos[2] - b[2]) * dz >= 0.0f) c->point++;
        else break;
    }
    if (c->point + 1 < n) {
        float a[3], b[3];
        road_point(c->road, c->point, a); road_point(c->road, c->point + 1, b);
        float dx = b[0] - a[0], dz = b[2] - a[2], l2 = dx * dx + dz * dz;
        float t = l2 > 1e-6f ? ((c->pos[0] - a[0]) * dx + (c->pos[2] - a[2]) * dz) / l2 : 0.0f;
        c->t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        float l = sqrtf(l2);   /* Abweichung von der Spurlinie (quer) */
        if (l > 1e-3f) {
            float q = ((c->pos[0] - a[0]) * dz - (c->pos[2] - a[2]) * dx) / l;
            float e = fabsf(q - c->lane_off);
            s_xte_n++;
            if (e > s_xte_max) s_xte_max = e;
            if (e > 50.0f) s_xte_frames++;
            /* (1606) Blinker aus (0x8c03b870): naeherungsweise beim Erreichen
             * eines Punktes auf der Spur (ROM: Abstand zum Lenkziel <= 10). */
            if (!off50_exact() && c->point != c->blink_pt) {
                c->blink_pt = c->point;
                if (e <= 10.0f && c->lc_timer == 0 && c->lane == c->lane_tgt) c->blink = 0;
            }
        }
    } else c->t = 0.0f;
}

/* (1602) Spurwechsel-Zaehler +0x60 nach dem Kreuzungsende:
 *   q = (Strasse+0x58 - 4000) / (f * v),  f = Strasse+0x2e, v = +0x14
 *   q < 1:  +0x60 = 0 (sofort)
 *   sonst:  +0x60 = 1000 / (int)(f * v) + (int)(frand() * q)   (__divls r1/r0)
 * Strasse+0x58 = Laenge der Strasse in der Bodenebene -- BELEGT (1653):
 * die Nachbearbeitung FUN_8c0c9316 setzt +0x58 = 0 (0x8c0c93e0) und
 * summiert FUN_8c0a8198((P[i].x,P[i].z),(P[i+1].x,P[i+1].z)) fuer
 * i = 0..n-2 (0x8c0c93f0..0x8c0c9478), n = u16 Strasse+0.  Je Takt (nicht in der Kreuzung): ist
 * 0 < +0x60 < 90, ein frand (Blinkerwurf, 0x8c03b3ca; der Blinker selbst
 * ist nicht gebaut); dann +0x60 -= 1; bei 0 +0x80 = +0x64.
 * HH_TRAFFIC_LC_OLD=1 = (1601): Spur sofort. */
static int lc_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_TRAFFIC_LC_OLD"); o = (e && e[0] == '1'); }
    return o;
}
static float road_len2d(int r)
{
    float L = 0.0f;
    for (int k = 0; k + 1 < g_roas.nodes[r].point_count; k++) {
        float a[3], b[3]; road_point(r, k, a); road_point(r, k + 1, b);
        L += hh_dist2d(a, b);
    }
    return L;
}
static long s_lc_armed, s_lc_done;
static long s_jct_rolls;   /* (1607) */
static int jct_blink_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_JCT_BLINK"); on = !(e && e[0] == '0'); }
    return on;
}
/* Restweg in der Ebene vom Fahrzeug bis zum Strassenende (ROM:
 * Strasse+0x58 * (1 - +0x74)). */
static float road_rem2d(const TrafficCar *c)
{
    int n = g_roas.nodes[c->road].point_count;
    if (c->point + 1 >= n) return 0.0f;
    float a[3], b[3]; road_point(c->road, c->point, a); road_point(c->road, c->point + 1, b);
    float L = hh_dist2d(a, b) * (1.0f - c->t);
    for (int k = c->point + 1; k + 1 < n; k++) { road_point(c->road, k, a); road_point(c->road, k + 1, b); L += hh_dist2d(a, b); }
    return L;
}
/* Zahl der Kategorien mit mindestens einer Spur (Strasse+0x36). */
static int road_ncat(int r)
{
    if (r < 0 || r >= g_roas.node_count) return 0;
    const uint8_t *h = g_roas.nodes[r].header;
    int nl = h[0], np = 0; if (nl < 1 || nl > 5) return 0;
    for (int cat = 0; cat < 3; cat++) { int any = 0; for (int i = 0; i < nl; i++) if (h[14 + 3 * i + cat]) any = 1; np += any; }
    return np;
}
static void lc_arm(TrafficCar *c)
{
    float f = (float)traffic_road_field_2e(c->road);
    float v = 1.0f + 0.5f * c->rnd;
    float fv = f * v;
    c->lc_timer = 0;
    if (fv > 0.0f) {
        float q = (road_len2d(c->road) - 4000.0f) / fv;
        if (!(q < 1.0f)) {
            int ifv = (int)fv;
            c->lc_timer = (ifv != 0 ? 1000 / ifv : 0) + (int)(dc_frand() * q);
        }
    }
    {   /* Diagnose (1604): HH_TRAFFIC_LC_FORCE=<Takte> erzwingt eine lange
         * Ankuendigung, damit die Kandidatenregel ueberhaupt greifen kann. */
        const char *e = getenv("HH_TRAFFIC_LC_FORCE");
        if (e && c->lane != c->lane_tgt) c->lc_timer = atoi(e);
    }
    c->blink = 0;   /* (1607) 0x8c03b396: beide Zweige (q < 1 ueber 0x8c03b340) loeschen +0xf8 */
    s_lc_armed++;
    if (c->lc_timer == 0 && c->lane != c->lane_tgt) { c->lane = c->lane_tgt; c->lane_off = c->tgt_off; s_lc_done++; }
}
static void lc_tick(TrafficCar *c)
{
    for (int k = 0; k < s_frame_ticks; k++) {
        if (c->lc_timer != 0) {
            if (c->lc_timer < 90) {   /* Blinkerwurf, 0x8c03b3ca..0x8c03b42c (1606) */
                float fr = dc_frand();
                if (fr > c->rnd) { if (c->lane < c->lane_tgt) c->blink = 1; else if (c->lane > c->lane_tgt) c->blink = 2; }
            }
            c->lc_timer--;
            if (c->lc_timer == 0 && c->lane != c->lane_tgt) { c->lane = c->lane_tgt; c->lane_off = c->tgt_off; s_lc_done++; }
        }
        /* (1607) Kreuzungsblinker, 0x8c03d6e2..0x8c03d764: nicht in der
         * Kreuzung, Restweg L*(1-Fortschritt) - 300 < 1500, mehr als eine
         * Kategorie (Strasse+0x36): je Takt frand; > Fahrerzufall ->
         * Kategorie 0 = links (2), 2 = rechts (1).  HH_TRAFFIC_JCT_BLINK=0 = aus. */
        if (jct_blink_on() && !c->in_jct && road_rem2d(c) - 300.0f < 1500.0f && road_ncat(c->road) > 1) {
            float fr = dc_frand();
            if (fr > c->rnd) { if (c->cat == 0) c->blink = 2; else if (c->cat == 2) c->blink = 1; }
            s_jct_rolls++;
        }
    }
}

/* (1606) Lampen, FUN_8c03ae0a 0x8c03db26..0x8c03ddb0 + FUN_8c03ad28:
 * nur Modelle mit 9 bzw. 11 Zeilen in obj+0x1a4 (COLS zaehlt mit, (1605)).
 * Rampe Ist->Soll -85/+127; Blinkertakt alle (rand(0,4)+25)/2 Takte;
 * Bremslicht bei dv <= -0,5, v == 0 oder (dv < 0 und v < 18,52); bei 11
 * Zeilen Byte 9 = 255, Byte 10 nach Kameraabstand 1000..3000.
 * HH_TRAFFIC_CARLAMPS=0 = Lampen wie in der Datei (alt). */
static int s_lamp_set, s_lamp_blinks;
static void lamps_tick(TrafficCar *c)
{
    static int en = -1;
    if (en < 0) { const char *e = getenv("HH_TRAFFIC_CARLAMPS"); en = !(e && e[0] == '0'); }
    if (!en || !c->obj || !c->obj->aob_model) return;
    int rc = c->obj->aob_model->row_count;
    if (rc != 9 && rc != 11) { c->obj->row_ovr_mask = 0; return; }
    static const int byte_of[3] = { 7, 6, 8 };
    for (int k = 0; k < s_frame_ticks; k++) {
        if (--c->blink_cnt == 0) {
            int *T = c->lamp_tgt, *C = c->lamp_cur;
            switch (c->blink) {
            case 0: T[0] = 0; T[1] = 0; break;
            case 1: T[1] = C[1] < 255 ? 255 : 0; T[0] = 0; break;
            case 2: T[0] = C[0] < 255 ? 255 : 0; T[1] = 0; break;
            case 3: T[0] = T[1] = C[0] < 255 ? 255 : 0; break;
            }
            c->blink_cnt = (dc_rand_range(0, 4) + 25) / 2;
            if (c->blink) s_lamp_blinks++;
        }
        float v = c->v_rom, dv = c->dv_rom;
        c->lamp_tgt[2] = (!(dv > -0.5f) || v == 0.0f || (dv < 0.0f && v < 18.518518f)) ? 255 : 0;
        for (int s = 0; s < 3; s++) {
            int *C = &c->lamp_cur[s], T = c->lamp_tgt[s];
            if (T < *C) { *C -= 0x55; if (*C < 0) *C = 0; }
            else if (*C < T) { *C += 0x7f; if (*C > 255) *C = 255; }
            c->obj->row_ovr[byte_of[s]] = (uint8_t)*C;
        }
    }
    c->obj->row_ovr_mask = (1u << 6) | (1u << 7) | (1u << 8);
    {   /* (1606) Diagnose: HH_TRAFFIC_LAMP_TRACE=1 druckt die Lampen blinkender/bremsender Fahrzeuge, =2 nur blinkender, =3 nur Warnblinker */
        static int tr = -1, said = 0;
        if (tr < 0) { const char *e = getenv("HH_TRAFFIC_LAMP_TRACE"); tr = e ? atoi(e) : 0; }
        if (tr && said < 60 && (tr == 3 ? c->blink == 3 : tr == 2 ? c->blink != 0 : (c->blink || c->lamp_cur[2]))) {
            said++;
            fprintf(stderr, "[lampe] Bild %u Fahrzeug %ld: Blinker %d Takt %d, links %d rechts %d Bremse %d (v %.2f dv %.2f)\n",
                    kmyGetFrameCount(), (long)(c - s_cars), c->blink, c->blink_cnt,
                    c->obj->row_ovr[7], c->obj->row_ovr[6], c->obj->row_ovr[8], (double)c->v_rom, (double)c->dv_rom);
        }
    }
    if (rc == 11) {
        float eye[3], up[3], d = 0.0f;
        if (camera_view_eye_up(eye, up)) {
            float dx = c->obj->pos[0] - eye[0], dy = c->obj->pos[1] - eye[1], dz = c->obj->pos[2] - eye[2];
            d = sqrtf(dx * dx + dy * dy + dz * dz);
        }
        int a = d > 3000.0f ? 255 : (d < 1000.0f ? 0 : (int)((d - 1000.0f) / 2000.0f * 255.0f));
        c->obj->row_ovr[9] = 255; c->obj->row_ovr[10] = (uint8_t)a;
        c->obj->row_ovr_mask |= (1u << 9) | (1u << 10);
    }
    s_lamp_set++;
}

/* (1610) Reisetempo +0x3c je Strasse/Kategorie (vorher lebenslang das
 * Starttempo).  Kreuzungseintritt: Kategorietempo Strasse+0x4c+4*Kat =
 * FUN_8c0c9164(alt, neu) (Nachbearbeitung FUN_8c0c9316 0x8c0c9368..0x8c0c93d8):
 * u = P[n-2]-P[n-1] der alten, w = Q0-Q1 der neuen Strasse (x,z;
 * FUN_8c0a8100 a -= b), beide normiert, x = pi - acos(u.w) = Ablenkung;
 * x > pi/2: (x - pi/2)/(pi/2) * (f_neu - 30) + 30, sonst 20 * x/(pi/2) + 10.
 * Kreuzungsende: f_neu * (1 + 0.5 rnd) (0x8c03c2f4..0x8c03c312).
 * HH_TRAFFIC_CRUISE=0 = alt. */
static long s_cruise_jct, s_cruise_end, s_cruise_early;
static int cruise_early(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_CRUISE_EARLY"); on = !(e && e[0] == '0'); }
    return on;
}
static int cruise_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRAFFIC_CRUISE"); on = !(e && e[0] == '0'); }
    return on;
}
static float cat_speed(int A, int B)
{
    if (A < 0 || B < 0 || A >= g_roas.node_count || B >= g_roas.node_count) return -1.0f;
    int na = g_roas.nodes[A].point_count, nb = g_roas.nodes[B].point_count;
    if (na < 2 || nb < 2) return -1.0f;
    float p0[3], p1[3], q0[3], q1[3];
    road_point(A, na - 2, p0); road_point(A, na - 1, p1); road_point(B, 0, q0); road_point(B, 1, q1);
    float ux = p0[0] - p1[0], uz = p0[2] - p1[2], wx = q0[0] - q1[0], wz = q0[2] - q1[2];
    float lu = sqrtf(ux * ux + uz * uz), lw = sqrtf(wx * wx + wz * wz);
    if (lu < 1e-6f || lw < 1e-6f) return -1.0f;
    float d = (ux * wx + uz * wz) / (lu * lw);
    if (d > 1.0f) d = 1.0f; if (d < -1.0f) d = -1.0f;
    float x = 3.14159265f - acosf(d), h = 1.5707963f;
    int f = traffic_road_field_2e(B);
    if (x > h) return (x - h) / h * ((float)f - 30.0f) + 30.0f;
    return 20.0f * (x / h) + 10.0f;
}

void traffic_tick(float dt)
{
    if (!game_mode_sim_runs()) return;     /* (2065) FUN_8c0f1020 / FUN_8c03ae0a: 0x8c04d834, 0x8c04d842 */
    {   /* (1615) Diagnose: HH_TRAFFIC_CATSPEED=1 druckt einmal je Level die
         * Kategorietempi aller Abzweige (Vergleich mit dem Original). */
        static int said_n = -1;
        if (getenv("HH_TRAFFIC_CATSPEED") && g_roas.node_count > 0 && said_n != g_roas.node_count) {
            said_n = g_roas.node_count;
            for (int r = 0; r < g_roas.node_count; r++)
                for (int k = 0; k < 3; k++) {
                    int nx = traffic_road_header_u16(r, 1 + k);
                    if (nx < 0 || nx >= g_roas.node_count) continue;
                    fprintf(stderr, "[katv] S%d -> S%d Kat %d: %.2f (f_neu %d)\n", r, nx, k, (double)cat_speed(r, nx), traffic_road_field_2e(nx));
                }
        }
    }
    {   /* HH_TRAFFIC_WATCH=<von>:<bis>: every car's road/point/t/lane/jct each frame in the window */
        static long w0 = -2, w1 = 0;
        if (w0 == -2) { const char *e = getenv("HH_TRAFFIC_WATCH"); w0 = -1; if (e) { w0 = atol(e); const char *c2 = strchr(e, ':'); w1 = c2 ? atol(c2 + 1) : w0 + 100; } }
        long fr = (long)kmyGetFrameCount();
        if (w0 >= 0 && fr >= w0 && fr <= w1 && fr % 5 == 0)
            for (int i = 0; i < s_count; i++) { const TrafficCar *c = &s_cars[i]; if (!c->active) continue;
                fprintf(stderr, "[watch] %ld #%d S%d P%d t%.2f Spur %.0f jct %d v %.0f bei (%.0f,%.0f) gesetzt %u\n", fr, i, c->road, c->point, (double)c->t,
                        (double)c->lane_off, c->in_jct, (double)c->speed, (double)c->pos[0], (double)c->pos[2], s_placed_frame[i]); }
    }
    if (!s_enabled || s_count <= 0 || dt <= 0.0f) return;
    if (ring_mode()) ring_tick();
    traffic_lights_tick(dt);   /* (1202) */
    traffic_follow(dt);   /* (1201) */
    {   /* (1201) HH_TRAFFIC_GAP_TRACE=<frame>: smallest centre distance of two
         * cars on the same road and lane, over the run so far */
        static long at = -2; static float mn = 1e10f;
        if (at == -2) { const char *e = getenv("HH_TRAFFIC_GAP_TRACE"); at = e ? atol(e) : -1; }
        if (at >= 0) {
            for (int i = 0; i < s_count; i++) for (int j = i + 1; j < s_count; j++) {
                TrafficCar *a = &s_cars[i], *b = &s_cars[j];
                if (!a->active || !b->active || a->road != b->road || fabsf(a->lane_off - b->lane_off) > 1.0f) continue;
                float d = hh_dist2d(a->pos, b->pos); if (d < mn) mn = d;
                static int said = 0;
                if (d < 300.0f && said < 12) { said++;
                    fprintf(stderr, "[traffic] Bild %u: Fahrzeug %d/%d Abstand %.0f Strasse %d Punkte %d/%d t %.2f/%.2f Tempo %.0f/%.0f\n",
                            kmyGetFrameCount(), i, j, (double)d, a->road, a->point, b->point, (double)a->t, (double)b->t,
                            (double)a->speed, (double)b->speed); }
            }
            static long any_hits = 0, slow = 0, jumps = 0, jumps_placed = 0, yawjumps = 0; static float maxyaw = 0.0f;
            static float lastp[TRAFFIC_MAX][3]; static int lastact[TRAFFIC_MAX];
            for (int i = 0; i < s_count; i++) {
                TrafficCar *a = &s_cars[i];
                if (a->active && lastact[i] && hh_dist2d(a->pos, lastp[i]) > 400.0f) {
                    jumps++;
                    if (s_placed_frame[i] == kmyGetFrameCount()) jumps_placed++;
                    else {
                        static int said_j = 0;
                        if (said_j < 6) { said_j++; fprintf(stderr, "[traffic] Bild %u: Fahrzeug %d springt %.0f (Strasse %d Punkt %d t %.2f jct %d)\n",
                            kmyGetFrameCount(), i, (double)hh_dist2d(a->pos, lastp[i]), a->road, a->point, (double)a->t, a->in_jct); }
                    }
                }
                {   static float lastyaw[TRAFFIC_MAX]; static int haveyaw[TRAFFIC_MAX];
                    if (a->active && a->obj) {
                        float y = a->obj->rot[1];
                        if (haveyaw[i] && kmyGetFrameCount() - s_placed_frame[i] > 1 && kmyGetFrameCount() > 10) {
                            float dy = fabsf(y - lastyaw[i]); while (dy > 3.14159265f) dy = fabsf(dy - 6.2831853f);
                            if (dy > maxyaw) maxyaw = dy;
                            if (dy > 0.2f) {
                                yawjumps++;
                                static int said_y = 0;
                                if (said_y < 10) { said_y++; fprintf(stderr, "[traffic] Bild %u: Fahrzeug %d dreht %.2f (Strasse %d Punkt %d/%d t %.2f jct %d Tempo %.0f)\n",
                                    kmyGetFrameCount(), i, (double)dy, a->road, a->point, g_roas.nodes[a->road].point_count, (double)a->t, a->in_jct, (double)a->speed); }
                            }
                        }
                        lastyaw[i] = y; haveyaw[i] = 1;
                    } else haveyaw[i] = 0;
                }
                lastact[i] = a->active; lastp[i][0] = a->pos[0]; lastp[i][1] = a->pos[1]; lastp[i][2] = a->pos[2];
            }
            for (int i = 0; i < s_count; i++) if (s_cars[i].active && s_cars[i].speed < 100.0f) {
                slow++;
                static int said_slow = 0;
                if (said_slow < 3) { said_slow++; fprintf(stderr, "[traffic] Bild %u: Fahrzeug %d steht bei (%.0f,%.0f,%.0f), Strasse %d\n",
                    kmyGetFrameCount(), i, (double)s_cars[i].pos[0], (double)s_cars[i].pos[1], (double)s_cars[i].pos[2], s_cars[i].road); }
            }
            for (int i = 0; i < s_count; i++) for (int j = i + 1; j < s_count; j++) {
                TrafficCar *a = &s_cars[i], *b = &s_cars[j];
                if (a->active && b->active && hh_dist2d(a->pos, b->pos) < 150.0f) any_hits++;
            }
            if ((long)kmyGetFrameCount() == at)
                fprintf(stderr, "[traffic] kleinster Abstand gleicher Spur bis Bild %ld: %.0f; Paarbilder unter 150 (alle Strassen): %ld; Fahrzeugbilder unter 100/s: %ld; Spruenge > 400: %ld (davon neu gesetzt %ld); Strassenende Nachfolger %ld / Zufall %ld; Drehung je Bild max %.2f rad, > 0.2: %ld; Lenkverzug max %.2f rad, Bilder > 5 Grad: %ld; Karosserie gegen Fahrtrichtung max %.2f rad, Fahrzeugbilder > 10 Grad: %ld von %ld; Spurabweichung max %.0f, Fahrzeugbilder > 50: %ld von %ld; Kreuzungs-Neuwuerfe %ld, Spurwechsel-Zaehler gesetzt %ld, Wechsel %ld; Kandidaten nur ROM %ld / nur alt %ld; Lampenbilder %d, Blinktakte %d, Kreuzungswuerfe %ld; Reisetempo vorab %ld / Eintritt %ld / Ende %ld; Anrollsperre %ld, Notbremse %ld, Warnblinker %ld, +0x50-Loeschungen %ld\n",
                        at, (double)mn, any_hits, slow, jumps, jumps_placed, s_succ_used, s_succ_random, (double)maxyaw, yawjumps, (double)s_lag_max, s_lag_frames, (double)s_body_max, s_body_frames, s_body_n, (double)s_xte_max, s_xte_frames, s_xte_n, s_rerolls, s_lc_armed, s_lc_done, s_cand_extra, s_cand_lost, s_lamp_set, s_lamp_blinks, s_jct_rolls, s_cruise_early, s_cruise_jct, s_cruise_end, s_stop_hold, s_emerg, s_hazards, s_off50_clears);
        }
    }

    for (int i = 0; i < s_count; i++) {
        TrafficCar *c = &s_cars[i];
        if (!c->active || !road_usable(c->road)) continue;

        float a[3], b[3];
        car_segment(c, a, b);   /* (1204) */

        /* Die Laenge misst das ROM in der BODENEBENE (`FUN_8c0a8198`,
         * zwei `fsub` und ein `fmul`+`fmac`), nicht dreidimensional. Die
         * erste Fassung hier nahm alle drei Achsen -- auf einer geneigten
         * Strasse faehrt ein Fahrzeug dadurch zu langsam, weil die
         * Steigung die Strecke verlaengert. `HH_TRAFFIC_LEN3D=1` schaltet
         * das alte Verhalten zurueck, damit der Unterschied im selben
         * Programm messbar ist. */
        static int len3d = -1;
        if (len3d < 0) {
            const char *e = getenv("HH_TRAFFIC_LEN3D");
            len3d = (e && e[0] == '1') ? 1 : 0;
        }
        float len;
        if (c->in_jct && c->jlen > 1e-3f) len = c->jlen;   /* (1206) along the curve */
        else if (len3d) {
            float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
            len = sqrtf(dx * dx + dy * dy + dz * dz);
        } else {
            len = hh_dist2d(b, a);
        }
        if (cruise_rom() && cruise_early() && !c->in_jct && c->cat >= 0 && c->cat < 3) {
            /* (1614) 0x8c03c3fe..0x8c03c5b0: Zielpunkt = letzter Punkt der
             * Strasse und 2D-Abstand dorthin <= 2000 -> +0x3c = +0xb8 =
             * Kategorietempo der gewaehlten Ausfahrt (live gemessen: F4 ~48
             * Bilder vor dem Eintritt).  HH_TRAFFIC_CRUISE_EARLY=0 = erst am Eintritt. */
            int n = g_roas.nodes[c->road].point_count;
            if (n >= 2 && c->point + 1 == n - 1) {
                float L[3]; road_point(c->road, n - 1, L);
                if (hh_dist2d(c->pos, L) <= 2000.0f) {
                    int nx = traffic_road_header_u16(c->road, 1 + c->cat);
                    float v = cat_speed(c->road, nx);
                    if (v > 0.0f) { float cr = v * (float)video_tick_rate(); if (c->cruise != cr) s_cruise_early++; c->cruise = cr; }
                }
            }
        }
        if (hazard_on()) for (int k = 0; k < s_frame_ticks; k++)   /* (1612) 0x8c03ae8c / 0x8c03db36 */
            if (c->hazard > 0 && --c->hazard == 0) c->blink = 0;
        if (hazard_on() && c->hazard > 0) c->blink = 3;
        lamps_tick(c);   /* (1606) */
        if (drive_mode() && !c->in_jct && !(s_placed_frame[i] + 1 >= kmyGetFrameCount())) {
            drive_step(c, i, dt);   /* (1600) */
        } else if (len < 1e-3f) {
            /* Doppelter Punkt: einen weiter, sonst steht das Fahrzeug fuer
             * immer auf der Nullstrecke. */
            if (c->in_jct) c->in_jct = 0; else c->point++;
            c->t = 0.0f;
        } else {
            /* (1209) the DC moves +0x38 * 0.9259259 per tick, on the road
             * (0x8c03b69c, FUN_8c0a812a on the heading) and on the junction
             * curve (FUN_8c03ab88's chord target).  HH_TRAFFIC_926=0 = old. */
            static float k926 = -1.0f;
            if (k926 < 0.0f) { const char *e = getenv("HH_TRAFFIC_926"); k926 = (e && e[0] == '0') ? 1.0f : 0.9259259f; }
            c->t += (c->speed * k926 * dt) / len;
            while (c->t >= 1.0f) {
                c->t -= 1.0f;
                if (c->in_jct) {   /* (1204) on the new road */
                    c->in_jct = 0; c->t = 0.0f;
                    if (cruise_rom()) {   /* (1610) 0x8c03c2f4: f_neu * (1 + 0.5 rnd) */
                        int f = traffic_road_field_2e(c->road);
                        if (f > 0) { c->cruise = (float)f * (1.0f + 0.5f * c->rnd) * (float)video_tick_rate(); s_cruise_end++; }
                    }
                    /* (1601) FUN_8c03ae0a: am ENDE des Uebergangs (+0xa0 >= 1)
                     * Kategorie cc4(0, Strasse+0x36-1) und Spur cc4(0, ...-1)
                     * frisch, ohne Beibehalten (todo (1589)).  Mit (1600)
                     * gleitet der Wagen ueber die Lenkung hinueber.
                     * HH_TRAFFIC_JCT_REROLL=0 = alt (Spur vom Eintritt). */
                    static int rr = -1;
                    if (rr < 0) { const char *e = getenv("HH_TRAFFIC_JCT_REROLL"); rr = !(e && e[0] == '0'); }
                    if (rr && drive_mode()) {
                        /* (1602) Korrektur zu (1601): die Kategorie (+0x40) gilt
                         * sofort, die gewuerfelte Spur wird nur ZIELspur (+0x64);
                         * +0x80 bleibt, bis der Zaehler +0x60 ablaeuft
                         * (0x8c03b17e..0x8c03b394, 0x8c03b43c..0x8c03b464). */
                        int old_lane = c->lane; float old_off = c->lane_off;
                        s_use_dc = 1; car_pick_lane(c); s_use_dc = 0; s_rerolls++;
                        c->lane_tgt = c->lane; c->tgt_off = c->lane_off;
                        if (!lc_old()) { c->lane = old_lane; c->lane_off = old_off; lc_arm(c); }
                    }
                    break;
                }
                c->point++;
            }
            {   /* HH_TRAFFIC_TRACE=1: Fahrzeug 0 alle 60 Bilder */
                static int tr = -1;
                if (tr < 0) tr = getenv("HH_TRAFFIC_TRACE") ? 1 : 0;
                if (tr == 1 && getenv("HH_TRAFFIC_TRACE")[0] == '2' && kmyGetFrameCount() == 300 && c->obj)
                    fprintf(stderr, "[traffic] Bild 300: '%s' bei (%.0f,%.0f,%.0f)\n", c->obj->name,
                            (double)c->pos[0], (double)c->pos[1], (double)c->pos[2]);
                if (tr && c == &s_cars[0] && kmyGetFrameCount() % 60 == 0)
                    fprintf(stderr, "[traffic] Bild %u: Fahrzeug 0 Tempo %.0f/s bei (%.0f,%.0f,%.0f)\n",
                            kmyGetFrameCount(), (double)c->speed,
                            (double)c->pos[0], (double)c->pos[1], (double)c->pos[2]);
            }
        }

        if (!c->in_jct && c->point >= g_roas.nodes[c->road].point_count - 1) {
            /* (1204) FUN_8c03ae0a 0x8c03be34..0x8c03c04e: at the road's end
             * the next road is road+0x28/+0x2a/+0x2c by the car's category
             * (+0x40, kept), the lane is remapped and +0x84 = 1 marks the
             * drive across the junction.  ROAS header [3..8]; 16 / out of
             * range = none.  Port: a straight segment from the old end to
             * the new road's first point; lane kept when it serves the
             * category, else a random one of it.  Without a successor (or
             * HH_TRAFFIC_SUCC=0) the old port jump to a random road. */
            static int succ_on = -1;
            if (succ_on < 0) { const char *e = getenv("HH_TRAFFIC_SUCC"); succ_on = !(e && e[0] == '0'); }
            int nx = (succ_on && c->cat >= 0 && c->cat < 3) ? traffic_road_header_u16(c->road, 1 + c->cat) : -1;
            if (nx >= 0 && nx < g_roas.node_count && road_usable(nx)) {
                road_point(c->road, g_roas.nodes[c->road].point_count - 1, c->jfrom);
                int old_road = c->road; float old_off = c->lane_off;
                c->old_road = old_road; c->old_off = old_off;   /* (1237) */
                float start[3] = { c->pos[0], c->pos[1], c->pos[2] };
                c->road = nx; c->point = 0; c->t = 0.0f; c->in_jct = 1;
                car_pick_lane(c);
                car_build_curve(c, old_road, old_off, start);   /* (1206) */
                if (cruise_rom()) {   /* (1610) 0x8c03c5ae: +0x3c = +0xb8 = Kategorietempo */
                    float v = cat_speed(old_road, nx);
                    if (v > 0.0f) { c->cruise = v * (float)video_tick_rate(); s_cruise_jct++; }
                    if (getenv("HH_TRAFFIC_CRUISE_TRACE") && s_cruise_jct <= 12)
                        fprintf(stderr, "[reise] S%d -> S%d Kat %d: Kategorietempo %.2f (f_neu %d, Fahrer vorher %.2f)\n",
                                old_road, nx, c->cat, (double)v, traffic_road_field_2e(nx),
                                (double)(traffic_road_field_2e(old_road) * (1.0f + 0.5f * c->rnd)));
                }
                s_succ_used++;
            } else {
                int r = pick_road();
                if (r < 0) { c->active = 0; continue; }
                c->road  = r;
                c->point = 0;
                c->t     = 0.0f;
                c->in_jct = 0;
                car_pick_lane(c);
                s_succ_random++;
            }
        }

        /* Erst JETZT die Strecke bestimmen -- nach jedem moeglichen Wechsel
         * von Strasse und Punkt. Die Fassung davor hat Position und Blick
         * aus der alten Strecke gebaut. */
        car_segment(c, a, b);   /* (1204) */
        int drv_pos = drive_mode() && !c->in_jct && !(s_placed_frame[i] + 1 >= kmyGetFrameCount());
        if (drv_pos) {   /* (1600) Lage ist Zustand; nur y aus der Strasse */
            c->pos[1] = a[1] + (b[1] - a[1]) * c->t;
        } else {
        c->pos[0] = a[0] + (b[0] - a[0]) * c->t;
        c->pos[1] = a[1] + (b[1] - a[1]) * c->t;
        c->pos[2] = a[2] + (b[2] - a[2]) * c->t;
        }
        if (drv_pos) {
        } else if (c->in_jct && c->jlen > 1e-3f) {   /* (1206) on the curve, no extra shift */
            float q[2], q2[2];
            bez_eval(c->bz, c->t, q);
            bez_eval(c->bz, c->t + 0.02f > 1.0f ? 1.0f : c->t + 0.02f, q2);
            if (c->t + 0.02f > 1.0f) { float q0[2]; bez_eval(c->bz, c->t - 0.02f, q0); a[0] = q0[0]; a[2] = q0[1]; b[0] = q[0]; b[2] = q[1]; }
            else { a[0] = q[0]; a[2] = q[1]; b[0] = q2[0]; b[2] = q2[1]; }
            c->pos[0] = q[0]; c->pos[2] = q[1];
        } else if (c->lane_off != 0.0f) {   /* (1201) */
            float dx = b[0] - a[0], dz = b[2] - a[2], l = sqrtf(dx * dx + dz * dz);
            if (l > 1e-3f) { c->pos[0] += dz / l * c->lane_off; c->pos[2] += -dx / l * c->lane_off; }
        }
        car_set_height(c);

        if (c->obj) {
            obj_set_pos(c->obj, c->pos[0], c->pos[1], c->pos[2]);
            float fx = b[0] - a[0], fz = b[2] - a[2];
            if (fx * fx + fz * fz > 1e-6f) {
                float tgt = obj_yaw_for_direction(fx, fz);
                /* (1207) FUN_8c03ae0a 0x8c03b4b4..0x8c03b670: yaw +0x30 turns
                 * toward the target +0x34 (direction to the next lane-shifted
                 * point) by 1 deg * (0.5 + 10*k) per logic tick, k =
                 * min(|d|/(pi/2), 1); under 1 deg it snaps.  Port: only the
                 * heading follows this law -- the position stays on the
                 * lane line (the DC drives along +0x30 and cuts corners a
                 * little).  Snap on placement.  HH_TRAFFIC_STEER=0 = old. */
                static int steer = -1;
                if (steer < 0) { const char *e = getenv("HH_TRAFFIC_STEER"); steer = !(e && e[0] == '0'); }
                unsigned now = kmyGetFrameCount();
                if (drv_pos) { tgt = c->yaw; }   /* (1600) gelenkt in drive_step */
                else if (!steer || c->in_jct || c->yaw_frame == 0 || now - c->yaw_frame > 2 || s_placed_frame[i] + 1 >= now)
                    c->yaw = tgt;   /* in the junction the DC skips this block (0x8c03b3aa) */
                else {
                    float ticks = dt * (float)video_tick_rate(), y = c->yaw;
                    const float DEG = 0.01745329f, PI = 3.14159265f;
                    for (int it = 0; it < 8 && ticks > 1e-4f; it++) {
                        float f = ticks > 1.0f ? 1.0f : ticks; ticks -= f;
                        float d = tgt - y; while (d > PI) d -= 2 * PI; while (d < -PI) d += 2 * PI;
                        float k = fabsf(d) > PI * 0.5f ? 1.0f : fabsf(d) * 0.6366197f;
                        float step = DEG * (0.5f + 10.0f * k) * f;
                        if (fabsf(d) < DEG || fabsf(d) <= step) y = tgt;
                        else y += d > 0 ? step : -step;
                    }
                    while (y > PI) y -= 2 * PI;
                    while (y < -PI) y += 2 * PI;
                    c->yaw = y;
                    float lag = fabsf(tgt - y);
                    if (lag > PI) lag = 2 * PI - lag;
                    if (lag > s_lag_max) s_lag_max = lag;
                    if (lag > 5.0f * DEG) s_lag_frames++;
                }
                c->yaw_frame = now;
                c->obj->rot[1] = c->yaw;
                /* (1214) FUN_8c03ae0a 0x8c03b994..0x8c03bcbe, after BOTH the road
                 * and the junction branch: the rear point +0x24 is dragged to
                 * a fixed distance L behind the car (rear = pos + norm(rear -
                 * pos) * L, FUN_8c0a792c / FUN_8c0114e0; L = table 0x8c14890c
                 * + 52*code, 275..369), and the BODY faces from the rear point
                 * to the car (FUN_8c098b88 at 0x8c03c6f2).  +0x30 (1207) is the
                 * direction of travel; the body follows it like a trailer, so
                 * it turns smoothly in every bend and across junctions -- the
                 * answer to (1209)'s open question.  HH_TRAFFIC_TRAIL=0 = the
                 * body takes +0x30 directly (1207). */
                static int trail = -1;
                if (trail < 0) { const char *e = getenv("HH_TRAFFIC_TRAIL"); trail = !(e && e[0] == '0'); }
                static const float k_wheelbase[17] = { 305, 353, 319, 319, 319, 319, 298, 340, 340, 369, 275, 327, 310, 338, 278, 280, 310 };
                float L = (c->slot >= 0 && c->slot < 17) ? k_wheelbase[c->slot] : 310.0f;
                if (!c->rear_ok || s_placed_frame[i] + 1 >= now) {
                    float fx_ = 0, fz_ = 0; obj_forward_from_yaw(tgt, &fx_, &fz_);
                    c->rear[0] = c->pos[0] - fx_ * L; c->rear[1] = c->pos[2] - fz_ * L; c->rear_ok = 1;
                } else {
                    float rx = c->rear[0] - c->pos[0], rz = c->rear[1] - c->pos[2], rl = sqrtf(rx * rx + rz * rz);
                    if (rl > 1e-3f) { c->rear[0] = c->pos[0] + rx / rl * L; c->rear[1] = c->pos[2] + rz / rl * L; }
                }
                if (trail) {
                    float bx = c->pos[0] - c->rear[0], bz = c->pos[2] - c->rear[1];
                    if (bx * bx + bz * bz > 1e-6f) c->obj->rot[1] = obj_yaw_for_direction(bx, bz);
                }
                {   float dv = fabsf(c->obj->rot[1] - tgt);
                    while (dv > 6.2831853f) dv -= 6.2831853f;
                    if (dv > 3.14159265f) dv = 6.2831853f - dv;
                    s_body_n++;
                    if (dv > s_body_max) s_body_max = dv;
                    if (dv > 0.1745f) s_body_frames++;
                    if (dv > 0.3f && getenv("HH_TRAFFIC_BODY_TRACE")) {
                        static int said_b = 0;
                        if (said_b < 25) { said_b++; fprintf(stderr, "[traffic] Bild %u: Fahrzeug %d Karosserie %.2f rad daneben (Strasse %d Punkt %d/%d t %.2f jct %d Tempo %.0f)\n",
                            now, i, (double)dv, c->road, c->point, g_roas.nodes[c->road].point_count, (double)c->t, c->in_jct, (double)c->speed); }
                    } }
            }
        }
    }
}

int traffic_count(void) { return s_count; }
int traffic_slot(int i) { return (i >= 0 && i < s_count) ? s_cars[i].slot : -1; }   /* (1595) */

struct GameObject *traffic_object(int i)
{
    if (i < 0 || i >= s_count) return NULL;
    return s_cars[i].obj;
}

int traffic_active_count(void)
{
    int n = 0;
    for (int i = 0; i < s_count; i++) if (s_cars[i].active) n++;
    return n;
}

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
