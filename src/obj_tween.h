#ifndef HH_OBJ_TWEEN_H
#define HH_OBJ_TWEEN_H

/* obj_tween -- die geskripteten Bewegungen eines Objekts ueber Zeit. (754)
 *
 * ================= Grundlage im ROM =================
 *
 * `API[216]` (`FUN_8c024d28`) und `API[217]` (`FUN_8c024d88`) hiessen hier
 * `add_track_attach_node_type0/1`, mit der Absage "No such attachment-node
 * system exists on this port". Das Etikett stand ausdruecklich als
 * INFERENZ da -- aus der Nachbarschaft zum Motorrad-Block und daraus, dass
 * `API[216]` sich in `S22_GS_AS.ASB` ballt. Es ist falsch. Es gibt kein
 * "attachment node": es ist eine **Bewegungsspur**.
 *
 * Beide Huellen poppen dieselben sechs Werte und rufen dasselbe:
 *
 *     API[216|217](objekt, x, y, z, verzoegerung, bilder)
 *
 * Die drei Floats landen ueber `FUN_8c123e20` -- den Blockkopierer aus
 * (611), hier mit `mov #12,r0` -- als **12 Byte am Stueck** im Knoten. Die
 * Reihenfolge im Speicher ist die Reihenfolge im Skript; das Rohdisassemblat
 * von `FUN_8c0e6768` zeigt es Befehl fuer Befehl:
 *
 *     mov.l @r15,r1 ; add #16,r1     -> Ziel = Knoten+0x10
 *     mov.l @(12,r15),r2             -> Quelle = der Stapelblock der Huelle
 *     mov #12,r0                     -> 12 Byte
 *
 * `FUN_8c0e6650(objekt)` holt 0x24 Byte aus dem Pool `DAT_8c24a50c` und
 * haengt sie an eine doppelt verkettete Liste an `objekt+0x1bc`. Der Knoten:
 *
 *     +0x00  Art: 0 = drehen, 1 = verschieben, 2 = blinken
 *     +0x04  verbleibende Bilder
 *     +0x08  Verzoegerung, heruntergezaehlt bevor irgendetwas geschieht
 *     +0x0c  Arbeitsfeld (nur Art 2)
 *     +0x10  die drei Floats
 *     +0x1c  naechster, +0x20  vorheriger
 *
 * ---- Der Verbraucher, und damit die Bedeutung ----
 *
 * `FUN_8c0f1bd8` laeuft ueber das globale Objektfeld (`_DAT_8c270df8/_dfc`,
 * dasselbe wie in (216)s Aufraeumer) und ruft fuer jedes Objekt der Art 3
 * `FUN_8c0e68f0(objekt)`: erst `FUN_8c0e683c` je Knoten, dann
 * `FUN_8c0e692e`, das jeden Knoten mit `+0x04 == 0` aus der Liste nimmt.
 * `FUN_8c0e683c` ist der ganze Inhalt des Systems:
 *
 *     if (knoten[2] != 0) { knoten[2]--; return; }       // Verzoegerung
 *     if (art == 0) FUN_8c0ca67c(objekt, &knoten[4]);    // DREHEN
 *     if (art == 1) FUN_8c01113e(objekt + 8, &knoten[4]);// VERSCHIEBEN
 *     if (art == 2) ... schaltet Byte objekt+3 um        // BLINKEN
 *     knoten[1]--;
 *
 * Die zwei Anwender sind belegt, nicht geraten:
 *
 *   `FUN_8c01113e(matrix, vec3)` addiert die drei Werte auf `+0xc`, `+0x1c`
 *       und `+0x2c` der Matrix -- genau die drei Translationsfelder der
 *       3x4-Zeilenmatrix dieses Ports (m[3], m[7], m[11]). Es ist die
 *       Funktion, die (164) schon in `api_219` als "adds it to the
 *       character's matrix" gelesen hat.
 *   `FUN_8c0ca67c(objekt, vec3)` hebt die Translation aus `objekt+8` heraus
 *       (`FUN_8c09aeb2`/`FUN_8c011130`), baut aus dem Tripel eine Drehmatrix
 *       (`FUN_8c09a69c`), multipliziert (`FUN_8c011236`), setzt die
 *       Translation zurueck und orthonormiert (`FUN_8c09b166`). Also eine
 *       Drehung **um den eigenen Ursprung**, je Bild.
 *
 * ---- Warum die Einheit sicher ist ----
 *
 * Das Korpus rechnet die Winkel selbst um. An vier Aufrufstellen steht im
 * Bytecode `PUSH 45.0; PUSH 0.017453293; MUL` -- das ist **pi/180**, die
 * Gradumrechnung, im Skript ausgerechnet. Damit ist die Einheit der drei
 * Floats von `API[216]` nicht erschlossen, sondern vom Erzeuger belegt:
 * **Bogenmass je Bild**. Die Beispiele lesen sich danach von selbst:
 *
 *     S28_30_HQ_4  216(obj, 0, 0.007, 0, 0, 0x7fffffff)  0,4 Grad/Bild, ewig
 *     S41_46_BANK  216(obj, 0, 0.008727, 0, 0, 180)      0,5 Grad x 180 = 90 Grad
 *     S41_46_BANK  216(obj, 0, 45*pi/180, 0, 0, 1)       45 Grad in EINEM Bild
 *     S27_HQ_3     216(obj, 2*pi/180, 0, 0, 0, 90)       2 Grad x 90 = 180 Grad
 *     S22_GS       217(obj, 0, -0.5, 0, 0, 440)          220 Einheiten abwaerts
 *     S27_HQ_2     217(obj, 0, -0.2, 0, 8, 50)           nach 8 Bildern 10 tief
 *
 * `0x7fffffff` als Bilderzahl ist die Selbstauskunft des Systems, dass die
 * zweite Zahl eine DAUER ist und kein Pegel: "nie aufhoeren".
 *
 * ---- Art 2: kein Skript-Erzeuger, aber DISSAPEAR (1571)/(1573) ----
 *
 * Der Blinker schaltet `objekt+3` um -- dasselbe Byte, das `FUN_8c0f1bd8`
 * gleich danach abfragt, um `FUN_8c0f1d84` zu rufen. Kein Eintrag der
 * Skript-API legt so einen Knoten an. (1571) Der Erzeuger ist gefunden:
 * `FUN_8c0e67e8`, der Ausfuehrer des Gegner-Teilziels 0x2c DISSAPEAR
 * (FUN_8c05a510 Fall ','), Knoten Art 2, 50 Bilder, Arbeitsfeld 2,
 * `objekt+3` = 0. `FUN_8c0e683c` schaltet das Byte jedes dritte Bild um
 * (16 Mal in 50 Bildern), am Ende steht es wieder auf 0. Im Port noch nicht
 *  (1573) gebaut, HH_DIE_SEQ_OLD=1 = sofort verstecken wie vorher.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Die DC haengt die Knoten an das Objekt und gibt sie mit ihm frei. Dieser
 * Port hat keine solche Kopplung, also liegt hier ein fester Pool mit einem
 * Objektgriff je Knoten; ein Knoten auf ein verschwundenes Objekt laeuft
 * einfach leer und stirbt an seiner Bilderzahl.
 *
 * Die Drehung addiert auf `rot[]`, die Verschiebung auf `pos[]`. Fuer die
 * Faelle des Korpus ist das dasselbe wie die Matrixrechnung der DC: **an
 * jeder einzelnen der 33 Aufrufstellen ist hoechstens eine der drei
 * Komponenten ungleich null**, und fuer eine einzelne Achse sind "Winkel
 * addieren" und "um die eigene Achse nachdrehen" identisch. Bei zwei
 * gleichzeitigen Achsen waeren sie es nicht -- das ist hier als Grenze
 * notiert, nicht stillschweigend gleichgesetzt. Objekte mit eigener
 * Weltmatrix (`OBJ_FLAG_USE_WORLD_MATRIX`) bekommen beides direkt auf die
 * Matrix, dort exakt wie im ROM.
 */

#define OBJ_TWEEN_ROTATE 0   /* FUN_8c0e6768, *knoten = 0 */
#define OBJ_TWEEN_MOVE   1   /* FUN_8c0e67a8, *knoten = 1 */
#define OBJ_TWEEN_BLINK  2   /* FUN_8c0e67e8 (DISSAPEAR, Ziel 6 Klasse 0), (1573) gebaut */

/* Wie viele Spuren gleichzeitig laufen koennen. Die DC kennt keine Grenze
 * (Poolgroesse); gemessen am Korpus sind es je Level hoechstens 14. */
#define OBJ_TWEEN_MAX    64

/* API[216]/[217]: eine Spur anlegen. `frames` ist die Dauer in 30-Hz-Bildern,
 * `delay` die Wartezeit davor. Rueckgabe 1, wenn sie angelegt wurde. */
int  obj_tween_add(int kind, int obj_handle,
                   float x, float y, float z, int delay, int frames);

/* FUN_8c0e68f0 + FUN_8c0e692e: ein Takt. `steps` = 30-Hz-Schritte.
 * Rueckgabe: wie viele Spuren in diesem Takt etwas bewegt haben. */
int  obj_tween_tick(int steps);

/* Wie viele Spuren gerade leben (inklusive der noch wartenden). */
int  obj_tween_count(void);

/* FUN_8c0e69a8: alle Spuren aller Objekte loeschen. */
void obj_tween_reset(void);

/* FUN_8c0e6974: nur die Spuren EINES Objekts. Die DC ruft es aus
 * `FUN_8c056dd8`, dem Gegner-Ruecksetzer hinter API[570] (755). */
void obj_tween_reset_object(int obj_handle);
int  obj_tween_blink_old(void);   /* (2012) */

/* HH_OBJ_TWEEN=0 schaltet die Spuren ab (Kontrollarm: `obj_tween_add`
 * nimmt sie an und tut nichts). HH_OBJ_TWEEN_TRACE=1 druckt jede angelegte
 * Spur, ihren Start nach der Verzoegerung und ihr Ende. */
int  obj_tween_enabled(void);
int  obj_tween_tracing(void);

#endif /* HH_OBJ_TWEEN_H */
