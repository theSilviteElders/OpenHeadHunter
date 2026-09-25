#ifndef HH_ENEMY_ALERT_H
#define HH_ENEMY_ALERT_H

/* enemy_alert -- die globale Alarmposition und wer sie bekommt. (755)
 *
 * ================= Grundlage im ROM =================
 *
 * `0x8c235588` ist ein Zwoelf-Byte-Global, das nirgends einen Namen hat und
 * das Ghidra nur als Zeigerargument zeigt -- die Suche nach `DAT_8c235588`
 * findet drei Dateien, die es weiterreichen, und keine, die es schreibt. Der
 * Schreiber steht im Rohdisassemblat von `FUN_8c059384`, bei `0x8c0596d0`:
 *
 *     r1 = 0x8c235588        Ziel
 *     r2 = 0x8c2e1a64        Quelle  -- der Heldenspiegel
 *     r0 = 12 ; FUN_8c123e20 -- zwoelf Byte, also ein Ortstripel
 *     0x8c23558c += 80.0     -- die Y-Komponente
 *
 * Also: **die letzte Alarmposition ist die Heldenposition, um 80 angehoben.**
 * Dieselben 80, die `obj_use.h` als `OBJ_USE_EYE` fuehrt. Aufgefrischt wird
 * sie im Gegnertakt, wenn `DAT_8c14b0dc` gesetzt ist und der Gegnerzustand
 * (`+0x11c`) weder 7 noch 8 ist; danach wird `DAT_8c14b0e0` genullt.
 *
 * ---- Die 80 steht ZWEIMAL in der Kette ----
 *
 * Beide Verbraucher holen sich das Global mit demselben Befehlspaar:
 *
 *     gegner+0x4bb0 <- 0x8c235588   (12 Byte)
 *     gegner+0x4bb4 += 80.0
 *
 * -- `FUN_8c06e948`, das ist `API[570]`, und `FUN_8c06e9b0`, der
 * Raum-Respawn aus (662). Der Gegner bekommt den Ort also mit **Held + 160**
 * in Y, nicht mit +80.
 *
 * Das ist eine Korrektur an (662): `asb_room_respawn()` in `asb_api.c` hat
 * `hero->pos[1] + 80.0f` geschrieben und damit die zwei Schritte der Kette zu
 * einem zusammengezogen. Fuer eine Figur dieser Groesse ist +160 auch die
 * plausiblere Zahl -- +80 liegt auf Huefthoehe. Der Fehler war nicht zu
 * sehen, solange nur ein Ende der Kette gelesen war.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * `enemy_alert_global_set()` bildet den Schreiber ab, `enemy_alert_deliver()`
 * die zwei Zeilen der Verbraucher. Die **Bedingungen**, unter denen die DC
 * auffrischt, sind hier nicht nachgebaut: der Port setzt das Global je Bild
 * aus der Heldenposition. Das steht so hier, damit niemand es fuer belegt
 * haelt -- es ist eine Vereinfachung, keine Lesung.
 */

/* Die 80 aus `fmov 0x42a00000` -- an beiden Enden der Kette dieselbe. */
#define ENEMY_ALERT_EYE 80.0f

/* FUN_8c059384 bei 0x8c0596d0: Heldenposition, Y um 80 angehoben. */
void enemy_alert_global_set(const float hero_pos[3]);

/* Das Global selbst. Rueckgabe 0, solange es nie gesetzt wurde. */
int  enemy_alert_global(float out[3]);

/* Was ein Gegner bekommt: das Global plus nochmals 80 auf Y --
 * `gegner+0x4bb0 <- global; gegner+0x4bb4 += 80`. Rueckgabe wie oben. */
int  enemy_alert_deliver(float out[3]);

void enemy_alert_reset(void);

/* HH_ENEMY_ALERT_TRACE=1 druckt den Erzeuger (jedes 300. Bild) und jede
 * Auslieferung. HH_ENEMY_ALERT_TEST=1 rechnet die Kette einmal ohne
 * Spielzustand nach und druckt die Werte. */
int  enemy_alert_tracing(void);
void enemy_alert_selftest(void);

#endif /* HH_ENEMY_ALERT_H */
