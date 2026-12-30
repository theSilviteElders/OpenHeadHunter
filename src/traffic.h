/* traffic.h -- der Strassenverkehr, `API[103]`.
 *
 * ---------------------------------------------------------------------
 * Aus dem ROM
 * ---------------------------------------------------------------------
 * `API[103]` -> `FUN_8c0230b4` -> `FUN_8c03a368(anzahl, radius)`.
 *
 * Das Trampolin holt ZWEI Werte und dreht sie dabei um:
 *
 *     uVar1 = pop();            erster Pop  -> radius
 *     uVar2 = pop();            zweiter Pop -> anzahl
 *     FUN_8c03a368(uVar2, uVar1);
 *
 * Im Korpus steht an allen 15 Aufrufstellen dasselbe Muster
 * `PUSH anzahl; PUSH radius; CALL_API 103`, mit anzahl aus {3, 5, 10} und
 * radius aus {50, 150}. Der Rumpf:
 *
 *     *0x8c2070c0 = 0;  *0x8c205998 = 0;
 *     if (*0x8c151d14 == 0) return;          <- keine Strassen, nichts zu tun
 *     radius *= 100;
 *     *0x8c2070c4 = radius;                  ( 5000 bzw. 15000)
 *     *0x8c2070c8 = radius + radius;         (10000 bzw. 30000)
 *     for (i = 0; i < 17; i++)               Fahrzeugtabelle 0x8c148928
 *         if (typtabelle[slot[i].typ] == 0) slot[i].gewicht = 0;
 *         else summe += slot[i].gewicht;
 *     if (summe == 0) { *0x8c205998 = 0; return; }
 *     *0x8c2070c0 = anzahl;  *0x8c205998 = 1;
 *
 * ---------------------------------------------------------------------
 * Woher die Positionen kommen -- die Frage aus todo.md (342)/(343)
 * ---------------------------------------------------------------------
 * Aus den **Strassen der `.ASW`**, nicht aus den Fussgaengerpfaden. Beleg
 * sind zwei Zeilen im Spawnrumpf von `FUN_8c03a368`:
 *
 *     eintrag[0x1e] = FUN_8c0b6cc4(0, *0x8c151d14 - 1);   Zufallsstrasse
 *     satz          = eintrag[0x1e] * 0x6c + *0x8c270d3c;
 *     FUN_8c098d44(&DAT_8c2070cc, eintrag + 6,
 *                  *(int*)(satz + 4) + eintrag[0x1f] * 0xc);
 *
 * `FUN_8c0b6cc4` ist der bestaetigte LCG (`API[48]`), `0x6c` = 108 Byte je
 * Strassensatz, `+4` ist genau der Punktzeiger, den der Strassenleser dort
 * ablegt, und `0xc` die POIN-Schrittweite. Ein Fahrzeug **wuerfelt eine
 * Strasse und laeuft deren Polylinie ab**; `eintrag[0x1f]` ist der
 * Punktindex darin.
 *
 * **Berichtigung (todo.md (345)): `FUN_8c098d44` setzt NICHT die Position.**
 * Die Zeile oben stand hier als "Positionssetzer" -- sie ist ein `atan2`.
 * Die Funktion nimmt zwei Punkte, bildet `dx = b.x-a.x` und `dz = b.z-a.z`
 * (die Mitte, y, wird uebersprungen) und schreibt in ihr Ausgabefeld
 * `(0, yaw, 0)`. Der Sonderfall `dz == 0` legt +/-1.5707964 auf, also
 * +/-pi/2 -- byteweise aus `0x8c098d9c`/`0x8c098da0` gelesen, und das ist
 * der Fingerabdruck, an dem die Funktion kenntlich wird. Ausgabefeld ist
 * das globale Tripel `0x8c2070cc`; die Mitte `0x8c2070d0` ist der Winkel
 * und wird danach nach `eintrag+0x30` und `eintrag+0xd4` kopiert.
 *
 * Die Position selbst entsteht anders (`FUN_8c03a368` bei 0x8c03a530):
 *
 *     pos_y = FUN_8c078758(&eintrag.pos) + fahrzeugtabelle[slot].hoehe;
 *
 * `eintrag+6` (also `+0x18`) ist die Position, `eintrag+7` (`+0x1c`) ihr Y.
 * `FUN_8c078758` ist die Bodenabfrage, `fahrzeugtabelle[slot]+0x00` die
 * Fahrzeughoehe.
 *
 * ---------------------------------------------------------------------
 * Der 0x128-Satz (Basis 0x8c20599c)
 * ---------------------------------------------------------------------
 *     +0x00  Objekt          (API[107] bindet daran das Licht)
 *     +0x04  Fahrzeugslot    (Index in die 0x34er-Tabelle)
 *     +0x18  Position x,y,z
 *     +0x30  Blickwinkel     (aus FUN_8c098d44)
 *     +0x78  Strassenindex
 *     +0x7c  Punktindex
 *     +0xd4  zweite Kopie des Blickwinkels
 *
 * ---------------------------------------------------------------------
 * Die Fahrzeugtabelle 0x8c148920, Schrittweite 0x34, 17 Eintraege
 * ---------------------------------------------------------------------
 * `+0x00` ist eine **Fahrzeughoehe** und benennt sich selbst: Slot 8 ist
 * Bigfoot, der Monstertruck, mit dem hoechsten Wert 58.5; Slot 7 ist der
 * Cadillac mit dem niedrigsten, 32.6. Die Zahlen wurden nicht angepasst,
 * sie stehen so im ROM. `+0x08` (Gewicht, `API[106]`) und `+0x18`
 * (Typgriff, `API[104]`) sind im Abbild 0 und werden zur Laufzeit gefuellt
 * -- was die Basisadresse `0x8c148920` zusaetzlich bestaetigt.
 *
 * ---------------------------------------------------------------------
 * Der Bildtick und sein Tor
 * ---------------------------------------------------------------------
 * `FUN_8c04d830` (die Bildschleife) ruft `FUN_8c03ae0a`, den Verkehrstick,
 * hinter `if (DAT_8c14adc0 != 0)`. Dieses Tor hat im ganzen ROM **genau
 * einen** Schreiber (`FUN_8c052d1a`, aufgerufen nur von `FUN_8c0295ec` =
 * `API[520]`) und **null** Aufrufstellen im Korpus -- geprueft ueber alle
 * 456 `.ASB`, mit `API[519]` als Gegenprobe (22 Treffer).
 *
 * **Daraus folgt NICHT, dass der Tick tot ist.** `0x8c14adc0` liegt
 * innerhalb des ROM-Abbilds und traegt dort den Anfangswert **1**. Das Tor
 * ist also von Haus aus offen; `API[520]` kann es nur schliessen, und kein
 * Skript tut das. Der Tick laeuft jedes Bild.
 *
 * Die Kette dahinter steht schon im Port: `.ASW`s `WROA` liefert die Anzahl
 * (`0x8c151d14`, danach als Fuellindex wiederverwendet), jedes `ROAS`
 * schreibt einen 108-Byte-Satz (`FUN_8c0ba8d8`, Untertags `POIN`/`2BOX`/
 * `ROAE`) -- geparst in `asw_loader.c`s `g_roas`, byte-exakt gegen 578
 * echte Knoten geprueft. Der Port muss also nichts neu einlesen.
 *
 * ---------------------------------------------------------------------
 * Berichtigung zu ped_path.h
 * ---------------------------------------------------------------------
 * `ped_path.h` sagt noch "`API[103]` setzt Fahrzeuge darauf". Das gilt
 * nicht: eine vollstaendige Aufzaehlung aller Literale im Rumpf von
 * `FUN_8c03a368` enthaelt das Pfadfeld `0x8c25aa10` nicht (todo.md (343)).
 * Die Fussgaengerpfade und der Verkehr sind auf cd1 zwei getrennte Systeme.
 *
 * ---------------------------------------------------------------------
 * Wozu
 * ---------------------------------------------------------------------
 * Der Bodenschatten aus todo.md (329) zeichnet ueber objman-Objekte mit
 * `type_handle`. `API[152]` setzt den Schattenquader an einen FAHRZEUGtyp
 * (`FUN_8c023b50` -> `FUN_8c03eefc`, der einzige Aufrufer) -- deshalb gibt
 * es Schatten nur fuer Verkehr. Alles daran war verdrahtet ausser den
 * Fahrzeugen selbst; dieses Modul liefert sie.
 */
#ifndef HH_TRAFFIC_H
#define HH_TRAFFIC_H

/* Alles vergessen -- pro Levelskriptwechsel, wie die Fahrzeugtabelle. */
void traffic_reset(void);
void traffic_lights_init(void);            /* (2023) FUN_8c0f0f1c */

/* Das Tor `DAT_8c14adc0` aus der Bildschleife, gesetzt von `API[520]`.
 * Anfangswert im ROM-Abbild ist 1, also offen. */
void traffic_set_enabled(int on);
int  traffic_enabled(void);

/* Der Torwaechter aus dem ROM: 0 zurueck, wenn es keine Strassen gibt
 * (`*0x8c151d14 == 0`). `radius` wird wie dort mit 100 multipliziert und
 * gemerkt; verbraucht wird er noch nicht -- auf der DC begrenzt er, wie weit
 * vom Spieler entfernt nachgesetzt wird, und dafuer fehlt hier der
 * Nachsetzer. Rueckgabe ist die Zahl, die platziert werden SOLL. */
int  traffic_begin(int count, int radius);

/* Ein Fahrzeug auf eine gewuerfelte Strasse setzen. `aob_path` und
 * `archive` kommen aus der Fahrzeugtabelle in `asb_api.c`; `archive` darf
 * NULL sein, wenn das Modell im gemounteten Archiv liegt.
 * (974) `slot` = der Katalogplatz 0..16 (Farbe, Fahrhoehe), `type_handle`
 * = die Typnummer aus der Registrierung (>= 95 wie G_8c24dabc), die das
 * Objekt als obj->type_handle traegt.
 * Rueckgabe: 1 wenn platziert. */
/* (1595) Typvorrat und Summentabelle fuer die Typwahl beim Einsetzen. */
int  traffic_add_spare(int slot, int type_handle, int type_space,
                       const char *aob_path, const char *archive);
void traffic_set_type_cum(const float cum[17], const int ok[17]);
int  traffic_swap_count(void);
int  traffic_slot(int i);
int  traffic_add(int slot, int type_handle, int type_space,
                 const char *aob_path, const char *archive);

/* Ein Bild weiter entlang der Polylinie. */
void traffic_tick(float dt);

/* Wie viele Fahrzeuge wirklich stehen -- der Messwert, der "verdrahtet" von
 * "platziert" trennt. */
int  traffic_count(void);

/* Wie oft in diesem Level nachgesetzt bzw. abgeworfen wurde -- die beiden
 * Zahlen, an denen sich der Ring von "faehrt einfach weiter" unterscheidet. */
int  traffic_spawn_count(void);
int  traffic_drop_count(void);

/* Wie viele Fahrzeuge gerade wirklich fahren (der Rest liegt auf der
 * Freiliste). `traffic_count()` ist die angelegte Zahl, nicht die aktive. */
int  traffic_active_count(void);

/* Die objman-Instanz eines Fahrzeugs, oder NULL. Gebraucht fuer die
 * A/B-Probe "alles ausser dem Verkehr abschalten". */
struct GameObject *traffic_object(int i);

/* Position und Wegzustand eines Fahrzeugs; 0 wenn es den Platz nicht gibt. */
int  traffic_get(int i, float out_pos[3], int *out_road, int *out_point);

/* Wie viele Strassenknoten der aktuelle Level ueberhaupt hat -- die
 * Kontrollgroesse fuer den Selbsttest. */
int  traffic_road_count(void);

/* Der fuenfte u16 des ROAS-Kopfes, also `header[10..11]` -- im ROM
 * `*(ushort*)(strasse + 0x2e)`. `FUN_8c03a368` multipliziert ihn beim
 * Setzen in ein Fahrzeugfeld hinein. Wofuer, ist NICHT ausgelesen; der
 * Selbsttest druckt ihn, damit die Verteilung ueber echte Strassen zeigt,
 * ob es eine Kennzahl weniger Stufen ist (dann eine Klasse) oder eine
 * breite Streuung (dann eine Laenge o.ae.). -1, wenn es die Strasse nicht
 * gibt. */
int  traffic_road_field_2e(int road);

/* Alle fuenf u16 des Kopfes, damit sich der gesuchte gegen seine Nachbarn
 * pruefen laesst -- ein Byteversatz faellt nur im Vergleich auf. */
int  traffic_road_header_u16(int road, int which);

/* Naechster Punkt auf dem Strassennetz zu `pos`, in der Bodenebene --
 * gebaut aus den beiden ROM-Primitiven `FUN_8c0a8198` (Abstand) und
 * `FUN_8c097a9a` (Parameter auf der Strecke). Der Nachsetzer im ROM
 * benutzt genau dieses Paar; was er mit dem Ergebnis tut, ist offen.
 * 0, wenn es keine brauchbare Strasse gibt. */
int  traffic_nearest_road(const float pos[3], int *out_road, int *out_point,
                          float *out_t);

/* Das NAH-Viereck aus `FUN_8c039d90`, in Weltkoordinaten.
 *
 * Im Kameraraum ist es kein Rechteck, sondern ein **Trapez** -- byteweise aus
 * dem Vorspann `0x8c039d90..0x8c039e34` gelesen, mit R = `*0x8c2070c4` =
 * `API[103]`s radius * 100 und der Konstanten 4.0 bei `0x8c039e18`:
 *
 *     Ecke 0 = ( R,    0,  R    )
 *     Ecke 1 = (-R,    0,  R    )
 *     Ecke 2 = (-R/4,  0, -R/4  )
 *     Ecke 3 = ( R/4,  0, -R/4  )
 *
 * Breit vorn, schmal hinten: ein Sichtkegel-Fussabdruck. Die FERN-Haelfte
 * `FUN_8c039008` baut dasselbe aus `*0x8c2070c8` (= 2R) und benutzt dieselbe
 * Konstante 4.0 an ihrer eigenen Adresse `0x8c039088`.
 *
 * Vorwaerts ist **-z**. Fuer diesen Port ist das belegt: `mat4_look_at`
 * setzt `m[2] = -f[0]` ff., Zeile 2 der Rotation ist also minus die
 * Blickrichtung. Welches Vorzeichen die DC-Matrix bei `+0x10` benutzt, ist
 * damit nicht beantwortet -- eine eigene, ungelesene Frage.
 * `HH_TRAFFIC_FWD=+1` dreht es zurueck.
 *
 * 0, wenn keine Kameramatrix vorliegt. */
int  traffic_build_near_quad(float out[4][3]);

/* Dasselbe aus dem verdoppelten Radius (`*0x8c2070c8`) -- das Gebiet, dessen
 * Verlassen `FUN_8c039008` als Abwurf wertet. */
int  traffic_build_far_quad(float out[4][3]);

/* Liegt ein Punkt im Trapez? (XZ, konsistente Umlaufrichtung.) */
int  traffic_point_in_quad(const float quad[4][3], const float p[3]);

/* Alle Schnittpunkte zwischen den Strassenpolylinien und dem Rand des
 * Vierecks -- das, was `FUN_8c039d90` je Durchgang sucht. Rueckgabe: wie
 * viele gefunden wurden (auch wenn mehr als `max` da waeren). */
int  traffic_border_crossings(const float quad[4][3], float out[][3], int max);

#endif /* HH_TRAFFIC_H */
