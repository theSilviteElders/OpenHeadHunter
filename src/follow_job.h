/* follow_job.h -- die Positions-Folgeaufträge hinter `API[40]`/`API[41]`
 * (todo.md 553).
 *
 * BEIDE APIS HINGEN AN DERSELBEN FALSCHEN PRAEMISSE. Ihre Absagen sagten:
 * die Warteschlange ist verstanden, aber „ihr einziges bekanntes Ziel
 * (`0x8c24d8a8`, aus `API[40]`) hat im ganzen Abbild nur zwei
 * Literalverweise und keinen Leser" -- ohne Ziel sei ein Folgeauftrag
 * geraten und ein Abbruchbefehl eine leere Geste.
 *
 * `0x8c24d8a8` ist kein einzelnes Wort. `FUN_8c0a1340` -- derselbe
 * Anwender, der je Bild die Warteschlange abarbeitet -- fuellt es
 * VORHER, mit einem 48-Byte-Blockkopieren:
 *
 *     r2 = [0x8c148848]        ; Zeiger
 *     r1 = 0x8c24d8a8 ; r0 = 48 ; FUN_8c123e14      ; memcpy(r1 <- r2, r0)
 *
 * Und `0x8c148848` ist die **aktive Kamera**: `FUN_8c0236b8` vergleicht
 * `kameraslots[i] == DAT_8c148848` (Slottabelle `0x8c2051d0`, in diesem
 * Projekt seit langem bekannt) und veroeffentlicht dann genau deren Feld
 * `+0x124`. Das Global hat 73 Literalverweise -- es ist einer der
 * meistbenutzten Zeiger des Spiels, nicht ein toter Puffer.
 *
 * Damit steht die ganze Kette:
 *
 *     je Bild:  0x8c24d8a8 <- die ersten 48 Byte der AKTIVEN KAMERA
 *     API[40]:  FUN_8c0a1278(src = 0x8c24d8a8, dst = objekt, typ = 0)
 *     Anwender: dst[+0x14] = src[+0x0c]
 *               dst[+0x24] = src[+0x1c]
 *               dst[+0x34] = src[+0x2c]
 *
 * Die drei Quelloffsets sind die Translationszellen einer 3x4-Matrix, die
 * Zieloffsets dieselben Zellen in der Matrix, die ein GameObject bei `+8`
 * haelt. **`API[40]` heisst also: „dieses Objekt uebernimmt je Bild die
 * Position der aktiven Kamera."** Und `API[41]` bricht so einen Auftrag
 * wieder ab (`FUN_8c0a12dc(idx)`: Eintrag `idx` entfernen, den Rest
 * nachruecken, Zaehler minus eins).
 *
 * KAPAZITAET 40, aus dem Adressabstand -- dieselbe Methode wie beim
 * Scheinwerferpool (512): die Reihe beginnt bei `0x8c24d8d8` mit
 * Schrittweite `0xc`, und das naechste stark benutzte Global ist
 * `_DAT_8c24dab8` (die Objekttyptabelle, 52 Verweise) bei `+480` Byte.
 * 480 / 12 = 40.
 *
 * WAS DER PORT ANDERS MACHT, benannt: der DC kopiert je Bild erst die
 * Kamera in einen Zwischenpuffer und liest die Auftraege dann daraus.
 * Dieser Port liest die Kameraposition direkt -- der Zwischenpuffer ist
 * eine Folge davon, dass der DC eine Matrix kopieren muss, um an ihre
 * Translationszellen zu kommen. Das Ergebnis ist dasselbe, solange
 * innerhalb eines Bildes niemand die Kamera zwischen zwei Auftraegen
 * verschiebt -- und die Auftraege laufen alle in einer Schleife.
 */
#ifndef HH_FOLLOW_JOB_H
#define HH_FOLLOW_JOB_H

#define FOLLOW_JOB_MAX          40
/* (2025) FUN_8c0a1340 runs at the head of the draw pass FUN_8c0c3b34, i.e. with
 * this frame's camera.  The port did it in the update, before camera_update():
 * a frame late.  The rain cylinder is 12.3 wide and the camera of a running
 * Jack does more than that in a frame -- it stood outside and the rain was
 * gone.  HH_FOLLOW_EARLY=1 = alt. */
int follow_job_early(void);
#define FOLLOW_JOB_TYPE_CAMERA   0

/* `API[40]`. Ergebnis: der Auftragsindex, oder -1 wenn die Reihe voll ist
 * oder das Objekt nicht auflösbar. Der DC gibt den Index ebenfalls zurück
 * und die Skripte reichen ihn an `API[41]` weiter. */
int  follow_job_add(int obj_handle);

/* `API[41]`. Entfernt den Eintrag `idx` und rueckt den Rest nach. */
void follow_job_cancel(int idx);

/* Je Bild: jedes Zielobjekt uebernimmt die Position der aktiven Kamera. */
void follow_job_tick(void);

int  follow_job_count(void);
int  follow_job_object(int idx);
void follow_job_reset(void);

/* HH_FOLLOW_TEST=1 */
void follow_job_selftest(void);

#endif /* HH_FOLLOW_JOB_H */
