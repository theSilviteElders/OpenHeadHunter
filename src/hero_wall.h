/* hero_wall.h -- (727) die Wandfuehrung des Helden.
 *
 * Der DC hat einen eigenen Schritt dafuer, dass Jack an einer Wand nicht
 * haengenbleibt: `FUN_8c111862` (der Nachlauf des Heldencontrollers) ruft
 * jedes Bild die Sonde `FUN_8c1114dc(ctx, &seite, ctx+0x32c, ctx+0x32c)`.
 * Die Sonde schiesst von ctx+0x5c (dem Kameraanker, Fuesse+80) **70
 * Einheiten** (0x8c111580) entgegen der zuletzt gemerkten Wandnormalen
 * ctx+0x32c gegen die Weltkollision (`FUN_8c0470da`, Ebene 2, Baum
 * DAT_8c148cb8). Ein Treffer zaehlt nur, wenn der Betrag der
 * Y-Komponente seiner Normalen unter **0,01** liegt (0x8c11169c) -- eine
 * senkrechte Wand, kein Boden und keine Rampe. Die getroffene Normale
 * wandert zurueck nach ctx+0x32c und traegt die Sonde des naechsten
 * Bildes. Danach prueft die Sonde mit der um 90 Grad gedrehten Normalen
 * **35** (0x8c1115a8) bzw. **45** Einheiten (0x8c111678) zur Seite, ob
 * ein Weg an der Wand entlang frei ist, und gibt die Seite zurueck.
 *
 * Fand die Sonde etwas, dann
 *   - ctx+0x324 = 1 (in diesem Bild an einer Wand),
 *   - ctx+0x88 += **0,1** * wrap(Wandrichtung - ctx+0x88)  (0x8c111e10):
 *     die Koerpergier gleitet ein Zehntel je Bild auf die Wandrichtung,
 *   - ctx+0x338 = Seite (-1 / +1), ctx+0x340 = ctx+0x34c = 1,
 *   - ctx+0x33c rampt mit **0,2** je Bild (0x8c111f4c) auf ctx+0x338 zu.
 *
 * Das Ganze haengt an einer Taste: `FUN_8c08d910(pad, 5)` = **Y** schaltet
 * die Gierfuehrung AB (ausser ctx+0x350 steht, der Merker der zweiten
 * Aufrufstelle). Genau das meinte reference_pad_mapping mit „Y = Umsteuern
 * um Hindernisse": nicht Y steuert um, sondern Y laesst es bleiben.
 *
 * Wofuer die Seite gut ist, steht in `FUN_8c10c266` (dem Posenmischer des
 * Helden): ctx+0x338 == -1 waehlt Platz 2/6 der Posenliste, == +1 die
 * Plaetze 4/8 -- `StandWallLeft`/`CrouchStandWallLeft` gegen
 * `StandWallRight`/`CrouchStandWallRight`, entschieden von ctx+0x1fc
 * (der Hocke). Diese Deckungsposen hat der Port nicht, deshalb baut
 * dieses Modul die Seite nur zur Messung und nicht als Posenwahl.
 * (730) Die Seite ist inzwischen aus dem ROM ganz gelesen, siehe
 * `hero_wall_side()` -- die erste Fassung hatte sie geraten.
 *
 * (1024) KORREKTUR: die DC-Zielgier ist atan2(ctx+0x32c, ctx+0x334) + pi
 * = Blick ENTLANG der Normalen, also Ruecken zur Wand (Wand-Deckung:
 * Vor/Zurueck gesperrt, Seitwaertsschieben mit STRAFE_*_WALL, Spaehen an
 * der Kante).  Die Parallelfuehrung unten ist eine Abweichung; Bauplan und
 * offene Fragen in todo.md (1024).
 *
 * Was der Port anders macht und warum:
 *   - Er merkt sich keine Normale ueber Bilder hinweg, sondern tastet
 *     jedes Bild entlang der BLICKRICHTUNG 70 Einheiten nach vorn. Die
 *     DC-Sonde braucht eine schon gemerkte Normale; die zweite
 *     Aufrufstelle (0x8c1119d4, Seitenweite 35) saet sie, sitzt aber in
 *     einem noch ungelesenen Block. Vorwaerts tasten liefert dieselbe
 *     Wand, sobald Jack auf sie zulaeuft -- und nur dann greift die
 *     Fuehrung ueberhaupt.
 *   - Die Wandrichtung nimmt er als die der beiden zur Normalen
 *     senkrechten Richtungen, die naeher an seiner Blickrichtung liegt.
 *     Der DC rechnet sie aus atan2 + pi eines gespeicherten Paares
 *     (0x8c111cc0 ff., mit +-pi/2 als Sonderfall) -- dasselbe Ergebnis,
 *     ohne dass dafuer die Achsenkonvention des DC geraten werden muss.
 *   - 0,1 und 0,2 werden mit dem Bildmass g skaliert (der DC laeuft mit
 *     30 Hz, G = DAT_8c147b44 = 1,0), wie in hero_turn.c.
 *
 * HH_HERO_WALL=0 schaltet das Modul ab, HH_HERO_WALL_TRACE=1 misst. */
#ifndef HERO_WALL_H
#define HERO_WALL_H

#define HERO_WALL_REACH   70.0f    /* 0x8c111580 */
#define HERO_WALL_SIDE_A  35.0f    /* 0x8c1115a8, Aufrufstelle 0x8c1119d4 */
#define HERO_WALL_SIDE_B  45.0f    /* 0x8c111678, Aufrufstelle 0x8c111d98 */
#define HERO_WALL_FLAT     0.01f   /* 0x8c11169c: |n.y| darunter = Wand */
#define HERO_WALL_SLIDE    0.1f    /* 0x8c111e10 */
#define HERO_WALL_RAMP     0.2f    /* 0x8c111f4c */

/* Ein 30-Hz-Schritt. pos = Fussposition, yaw = Koerpergier, suppress =
 * die Y-Taste (1 laesst die Fuehrung aus), g = Bildmass. Gibt die neue
 * Koerpergier zurueck -- unveraendert, wenn keine Wand da ist. */
float hero_wall_tick(const float pos[3], float yaw, int suppress, float g);

/* ctx+0x338. (730) KORRIGIERT: nicht "auf welcher Seite die Wand steht",
 * sondern **in welche Richtung sie ENDET**.  FUN_8c1114dc prueft je Seite
 * zweierlei -- der Schritt um B zur Seite muss frei sein
 * (FUN_8c046e96, 0x8c111656), und derselbe Vorwaertsstrahl von dort aus
 * darf die Wand NICHT mehr treffen (FUN_8c0470da, 0x8c11170c).  Erst -B
 * (-1, 0x8c11172e), dann +B (+1, 0x8c111820); trifft beides zu oder
 * keines, bleibt 0.  Das ist die Kante, um die Jack spaehen kann -- was
 * StandWallLeft/Right in FUN_8c10c266 verlangt. */
int   hero_wall_side(void);
/* ctx+0x33c: die gerampte Fassung derselben Zahl. */
float hero_wall_weight(void);
/* Die zuletzt getroffene Wandnormale (ctx+0x32c), waagerecht normiert. */
const float *hero_wall_normal(void);

/* (786) ctx+0x328: Wandkontakt, +0,3 je Bild an der Wand bis 1, -0,3
 * ohne (FUN_8c111862, 0x8c111b10).  Liest der Kamerazustand FUN_8c036950. */
float hero_wall_contact(void);
/* (786) ctx+0x34c: 1 an der Wand, 0 erst wenn ctx+0x328 unter 0 faellt. */
int   hero_wall_end(void);

void  hero_wall_reset(void);

/* (1025) Die Wand-Deckung (todo (1024)): Y startet sie an einer Wand in
 * einem der acht 70er-Strahlen, Y erneut, die Wandkante oder eine Rolle
 * beendet sie.  Jack blickt dann von der Wand weg; vorwaerts/rueckwaerts
 * ist durch hero_wall_cover_forward() ersetzt, nur seitwaerts geht es
 * (STRAFE_LEFT_WALL / STRAFE_RIGHT_WALL).  HH_WALL_COVER=0 = alte
 * Parallelfuehrung mit hero_wall_tick(). */
int   hero_wall_cover_enabled(void);
float hero_wall_cover_tick(const float pos[3], float yaw, int y_down, float g);
/* (1924) ctx+0x358: no entry into the cover this tick (trigger zone 255, API[245]);
 * _tick_end() clears it, as the end of FUN_8c10ee2c does. */
void  hero_wall_cover_forbid(void);
void  hero_wall_cover_tick_end(void);
int   hero_wall_cover_active(void);
float hero_wall_cover_forward(void);     /* ctx+0xe4 an der Wand */
void  hero_wall_cover_leave(void);

/* (1026) Spaehen an der Kante (ctx+0x158/+0x154): in der Deckung, ganz an
 * einem Wandende, mit Abzug und Waffe tritt Jack in 10 Takten 90 zur
 * offenen Seite und dreht sich um 180 Grad um die Ecke; der Stick dreht
 * dann +-45 Grad nach; Abzug los = zurueck.  Gibt 1 zurueck, solange es
 * Ort und Gier selbst setzt.  HH_WALL_PEEK=0 = aus, HH_PEEK_TEST=<n>. */
struct GameObject;
int hero_wall_peek_tick(struct GameObject *jack, int aim_held, int has_weapon, float stick_x, int crouched, float g);
int hero_wall_peek_active(void);
/* (1704) ctx+0x340 (free wall end) and the eye behind the edge; NOT
 * hero_wall_end(), which is ctx+0x34c.  HH_WALL_EDGE_TARGET=0 = old. */
int hero_wall_edge_view(const struct GameObject *jack, float E[3], float *yaw, int *eye);
int hero_wall_peek_dir(void);      /* ctx+0x158: 0, 1 hinaus, -1 zurueck */
float hero_wall_peek_time(void);   /* ctx+0x154 */

#endif
