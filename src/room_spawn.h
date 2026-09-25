#ifndef HH_ROOM_SPAWN_H
#define HH_ROOM_SPAWN_H

/* room_spawn -- welcher Spawnpunkt eines Raumes in Frage kommt. (758)
 *
 * ================= Grundlage im ROM =================
 *
 * `API[569]` (`FUN_8c02a108` -> `FUN_8c06f594`) hiess `configure_room_extra`
 * mit dem Zusatz "Exact semantics of this trio not confirmed by any string"
 * und der Absage "No such room field is modeled on this port". Der zweite
 * Teil war falsch: **beide Felder sind seit (662) modelliert** -- als
 * `AsbRoom.spawn_mode` (`room+0x474`) und `AsbRoom.spawn_mask`
 * (`room+0x478`). Was fehlte, war ihr ERZEUGER.
 *
 *     API[569](raum, modus, maske)  ->  raum+0x474 = modus
 *                                       raum+0x478 = maske
 *
 * Gelesen werden sie in `FUN_8c06e9b0`, dem Respawn, und zwar so:
 *
 *     if (maske == 0) waehler = -1;                 // "am weitesten weg"
 *     else            waehler = zufall % anzahl;    // FUN_8c0b6c4c + __modls
 *
 *     je Punkt:
 *       in_zelle = (punkt[5] == DAT_8c14d790 && punkt[6] == DAT_8c14d794);
 *       if (modus == 0
 *        || (modus == 1 &&  in_zelle)
 *        || (modus == 2 && !in_zelle))    -> Kandidat
 *
 * ---- Zwei Korrekturen an (662) ----
 *
 * **1. Modus 3 heisst "gar nicht".** Die Kette kennt nur 0, 1 und 2. Bei 3
 * faellt jeder Punkt durch, `local_54` bleibt NULL, und der Respawn tut
 * nichts. Das ist kein Randfall: **fuenf der neun Aufrufstellen des Korpus
 * setzen 3** --
 *
 *     S27_HQ_3          Raum  7   modus 3  maske 0
 *     S37_39_MALL_GAR   Raum 44   modus 3  maske 0
 *     S37_39_MALL_MF    Raum 53   modus 3  maske 0
 *     SXX_LAB_CORRIDOR  Raum 81   modus 3  maske 2
 *     SXX_LAB_ELEVATOR  Raum 89   modus 3  maske 2
 *     LICENCE_A03/AA03/B03/C03  Raum 35  modus 0  maske 2
 *
 * -- also: in den vier VR-Pruefungen wird nachgesetzt, in den fuenf
 * Spielraeumen nicht. (662) hat den Modus mangels Erzeuger auf 0 stehen
 * lassen ("so mode 0 = every point") und damit in Raeumen nachgesetzt, in
 * denen die DC es nicht tut.
 *
 * **2. Der Zufall haengt an `maske != 0`, nicht an `maske & 1`.** (662) hat
 * Bit 0 als "zufaellige Wahl" gelesen; das ROM prueft den GANZEN Wert. Das
 * Korpus benutzt nie Bit 0 -- die einzige vorkommende Maske ist 2 --, und
 * genau deshalb faellt der Unterschied ins Gewicht: unter `& 1` waehlt der
 * Port bei Maske 2 den entferntesten Punkt, das ROM einen zufaelligen.
 * Bit 1 bleibt, was (662) dazu sagt: es geht in die "Raum geraeumt"-Pruefung
 * ein (`!(raum+0x478 & 2) || raum+0x444 <= 0`).
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Die Zellenpruefung (`DAT_8c14d790`/`_794` gegen `punkt[5]`/`punkt[6]`)
 * braucht einen Zellenbegriff fuer Spawnpunkte, den dieser Port nicht hat.
 * Modus 0 und Modus 3 sind ohne ihn entscheidbar und werden exakt
 * nachgebaut; fuer 1 und 2 sagt `room_spawn_eligible()`, dass es nicht
 * entscheiden kann, und der Aufrufer behandelt sie wie Modus 0 -- benannt,
 * nicht stillschweigend.
 */

#define ROOM_SPAWN_MODE_ALL         0   /* jeder Punkt */
#define ROOM_SPAWN_MODE_IN_CELL     1   /* nur Punkte in der aktuellen Zelle */
#define ROOM_SPAWN_MODE_NOT_IN_CELL 2   /* nur Punkte ausserhalb */
#define ROOM_SPAWN_MODE_NONE        3   /* kein Zweig trifft -> kein Punkt */

/* Der Dreifachtest aus FUN_8c06e9b0. `in_cell` ist -1, wenn der Aufrufer es
 * nicht weiss. Rueckgabe: 1 = Kandidat, 0 = uebergehen. */
int room_spawn_eligible(int mode, int in_cell);

/* Gibt es fuer diesen Modus ueberhaupt einen Punkt? 0 nur fuer Modus 3 (und
 * jeden anderen unbekannten Wert) -- die billige Vorabfrage. */
int room_spawn_mode_can_spawn(int mode);

/* `maske != 0` -> ein zufaelliger Index in [0, count), sonst -1 fuer
 * "am weitesten von der Kamera". */
int room_spawn_pick(int mask, int count);

/* HH_ROOM_SPAWN_TEST=1 druckt die Wahrheitstafel beider Regeln. */
void room_spawn_selftest(void);

#endif /* HH_ROOM_SPAWN_H */
