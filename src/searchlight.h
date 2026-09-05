/* searchlight.h -- das Scheinwerfer-/ScanCam-System, API[553]..[556].
 *
 * GRUNDWAHRHEIT (todo.md 512). Vier ASB-APIs, zehn Aufrufstellen, vier
 * Skripte: `LICENCE_A04`, `SXX_LAB_CORRIDOR` (sechs davon),
 * `SXX_SHIP_DECK_WATER` und `SXX_SHIP_MAIN_F3`. Die Skripte reichen genau
 * zwei Namenspaare herum -- `("ScanCam", "ScanCam_Lightmap_02")` und
 * `("Searchlight", "Lightmap_Search")` --, und beide Modelle liegen als
 * `.AOB` unter `OBJECT/FX/` der jeweiligen Archive vor.
 *
 * DIE TABELLE. `FUN_8c0e4264` schreibt in eine Tabelle bei **0x8C2D3460**
 * mit Schrittweite **0x88**; der Zaehler ist `DAT_8c151e3c`. Die Kapazitaet
 * steht nicht im Code, laesst sich aber ausrechnen: das naechste benutzte
 * Global ist `_DAT_8c2d39b0` (der Typindex aus `API[553]`), und
 * (0x8c2d39b0 - 0x8c2d3460) / 0x88 = **10**. Zehn Plaetze, und der Korpus
 * hat genau zehn Aufrufstellen -- die Tabelle ist exakt auf das gebaut, was
 * die Skripte anfordern.
 *
 *     +0x30  int    Modus            aus API[554]s letztem Argument
 *     +0x34  int    lebt             1 beim Anlegen
 *     +0x38  vec3   ZIELPUNKT        Startwert aus API[554], dann API[555]
 *     +0x44  ptr    Zielobjekt       API[555]
 *     +0x5c/+0x60   von FUN_8c0e4584 beim Eintritt genullt
 *     +0x64  float  GROESSE          treibt den Leuchtradius
 *     +0x6c  float  1.0
 *     +0x70  ptr    das FX-Objekt    FUN_8c09934a mit dem Typindex aus [553]
 *     +0x74  ?      aus obj->+4 +0xc
 *
 * WAS DIE VIER APIS TUN
 *
 *   API[553]  FUN_8c0e4208  `_DAT_8c2d39b0 = FUN_8c0a1914("FX\", name)`
 *             -- der Typgriff, den [554] beim Spawnen benutzt --, dann
 *             `DAT_8c151e3c = 0` (Vorrat leeren), 0x30 Byte bei 0x8c2d39b4
 *             nullen, und `_DAT_8c2d39e4 = FUN_8c095930(lightmap)` -- der
 *             Lightmap-Platz, denselben Lader benutzt `API[238]`.
 *   API[554]  FUN_8c0e4264  einen Platz anlegen: 0x88 Byte nullen, das
 *             FX-Objekt erzeugen, Modus, Groesse und den Startpunkt
 *             eintragen, `+0x34 = 1`. Rueckgabe: der Platz.
 *   API[555]  FUN_8c0e4512  `+0x44 = objekt`, und wenn es nicht 0 ist,
 *             `FUN_8c09aeb2(objekt + 8, +0x38)` -- die Translation aus der
 *             Objektmatrix wird zum Zielpunkt. Damit ueberschreibt der
 *             erste [555]-Aufruf den Startpunkt aus [554]; genau deshalb
 *             ist der an allen zehn Aufrufstellen byte-identisch.
 *   API[556]  FUN_8c0e4584  der Richtungsloeser, 546 Zeilen FPU. NICHT
 *             nachgebaut -- siehe unten.
 *
 * WAS HIER NICHT DRIN IST. `FUN_8c0e4584` (die Ausrichtung des Strahls) und
 * `FUN_8c0e4ac6` (1507 Zeilen: je Bild zwei Strahlen gegen die `.ACT`-Ebene,
 * Eintrag einer projizierten Lightmap in den 10-Platz-Leuchtvorrat bei
 * 0x8c2483ac mit Staerke 70.8 und Lebensdauer 3 Bildern, und beim Erfassen
 * des Spielers Ereignis 0x1e). Beide sind FPU-schwer, und Ghidras Rendering
 * ist dort nicht belastbar -- das braucht das Disassemblat, nicht dieses
 * Modul. Was hier steht, ist der VORRAT: anlegen, spawnen, zielen.
 */
#ifndef HH_SEARCHLIGHT_H
#define HH_SEARCHLIGHT_H

/* Aus dem Adressabstand hergeleitet, nicht gewaehlt: siehe oben. */
#define SEARCHLIGHT_MAX 10

/* Levelwechsel: Vorrat leeren, Typgriff und Lightmap vergessen. */
void searchlight_reset_all(void);

/* API[553] / FUN_8c0e4208. `fx_type` ist der Griff aus der
 * Namensregistratur (`FX\<name>`), `lightmap` der Platz aus dem
 * Lightmap-Lader -- beide loest der Aufrufer auf, weil beides am Archiv
 * haengt. -1 heisst "nicht aufgeloest". Leert den Vorrat, wie der DC. */
void searchlight_init(int fx_type, int lightmap);
int  searchlight_fx_type(void);
int  searchlight_lightmap(void);

/* API[554] / FUN_8c0e4264. Das FX-Objekt erzeugt der Aufrufer (das haengt
 * am Archiv) und reicht seinen objman-Griff herein; -1 ist erlaubt und
 * heisst "kein Modell", der Platz entsteht trotzdem -- so wie der DC einen
 * Platz auch dann anlegt, wenn FUN_8c09934a nichts liefert.
 * Rueckgabe: der Platz, oder -1 wenn die zehn voll sind. */
int  searchlight_spawn(int mode, const float pos[3], float size, int fx_obj);

/* API[555] / FUN_8c0e4512. `obj` = 0/-1 loescht das Ziel, ohne den Punkt
 * anzufassen -- genau wie der DC, der den Punkt nur beim Nicht-Null-Fall
 * schreibt. */
void searchlight_set_target(int slot, int obj);

/* Inspektion. */
int   searchlight_count(void);
int   searchlight_alive(int slot);
int   searchlight_mode(int slot);
float searchlight_size(int slot);
int   searchlight_fx_obj(int slot);
int   searchlight_target(int slot);
const float *searchlight_point(int slot);   /* +0x38, oder NULL */

/* Der Leuchtradius, den FUN_8c0e4ac6 aus `+0x64` rechnet:
 * `(+0x64)^2 * 1150.0` (todo.md 214). Hier als Abfrage, damit der Wert
 * benutzbar ist, bevor der Strahl selbst steht. */
float searchlight_radius(int slot);
#define SEARCHLIGHT_RADIUS_SCALE 1150.0f

void searchlight_dump(const char *why);

/* HH_SEARCHLIGHT_TEST=1 -- Selbsttest, aus API[553] gerufen. */
void searchlight_selftest(void);

#endif /* HH_SEARCHLIGHT_H */
