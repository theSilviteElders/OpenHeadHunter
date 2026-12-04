/* ped_path.h -- die Fussgaenger-/Verkehrspfade, `API[98]` und `API[99]`.
 *
 * Das System benennt sich selbst: `FUN_8c0a29e4` bricht bei vollem Pfad mit
 * **"Too many points added to pedestrian path"** ab (`0x8c13c780`). Beide APIs
 * standen im Port als `crowd_system_*` mit `(tentative)` und speicherten
 * nichts.
 *
 * ---------------------------------------------------------------------
 * Aus dem ROM
 * ---------------------------------------------------------------------
 * `API[98]` -> `FUN_8c0a28e4(kapazitaet, b)`:
 *
 *     i = *0x8c15187c;                      Zaehler der Pfade
 *     p = alloc(pool, 52);                  ein 52-Byte-Datensatz
 *     ((void **)0x8c25aa10)[i] = p;         Zeigerfeld der Pfade
 *     p[0x00] = alloc(pool, kapazitaet*12); die Punkte, **12 Byte je Punkt**
 *     p[0x04] = b;
 *     p[0x08] = 0;                          Anzahl
 *     p[0x0c] = kapazitaet;
 *
 * Der Zaehlervergleich `p[8] == p[12]` ist die Stelle, an der die Zusicherung
 * feuert -- daher sind `+8` Anzahl und `+0xc` Kapazitaet.
 *
 * `API[99]` -> `FUN_8c0a29e4(index, x, z)`:
 *
 *     pt = p[0] + p[8] * 12;
 *     pt[0] = x;                            (0x8c0a2a4a)
 *     pt[8] = z;                            (0x8c0a2a70)
 *     p[8]++;
 *
 * **`pt[4]`, also y, wird nicht geschrieben.** Ein Punkt ist eine Stelle auf
 * der Bodenebene; die Hoehe kommt woanders her. Das ist ausgelesen, nicht
 * angenommen: die beiden Speicherbefehle stehen bei den genannten Adressen,
 * dazwischen liegt keiner.
 *
 * ---------------------------------------------------------------------
 * Wozu
 * ---------------------------------------------------------------------
 * Diese Pfade sind der Fuss der Kette zu sichtbarem Verkehr (todo.md (341)):
 * `API[98]`/`[99]` legen sie an, `API[103]` setzt Fahrzeuge darauf, und erst
 * dann hat der Bodenschatten aus (329) Instanzen. `API[100]`/`[101]`/`[102]`
 * bleiben unangetastet -- sie sind Befehle und Abfragen, die hier nicht
 * ausgelesen wurden.
 */

#ifndef HH_PED_PATH_H
#define HH_PED_PATH_H

#define PED_PATH_MAX        32
#define PED_PATH_POINTS_MAX 256

/* `API[98]`. Gibt den Index des neuen Pfades zurueck, -1 wenn kein Platz. */
int  ped_path_create(int capacity, int arg_b);

/* `API[99]`. 1 bei Erfolg. Ein voller Pfad meldet sich -- die DC bricht hier
 * mit ihrer Zusicherung ab, dieser Port meldet und macht weiter. */
int  ped_path_add_point(int index, float x, float z);

int  ped_path_count(void);
int  ped_path_point_count(int index);
int  ped_path_capacity(int index);
/* Punkt `k` des Pfades `index`; `out[0]`=x, `out[1]`=z. 0 wenn es ihn nicht
 * gibt. */
int  ped_path_point(int index, int k, float out[2]);

void ped_path_reset_all(void);
void ped_path_dump(const char *why);

#endif /* HH_PED_PATH_H */
