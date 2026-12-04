/* interaction_ui.h -- die Widgetschicht zu `src/interaction_mode.c`.
 *
 * `interaction_mode.c` ist der Zustand: welcher Modalzustand laeuft, welche
 * Antwort steht, welche Ziffer wurde getippt. Diese Datei ist das Bild dazu.
 * Getrennt, weil der Zustand aus dem Skriptlauf getrieben wird und das Bild
 * aus dem Zeichenhaken -- dieselbe Aufteilung wie bei `use_prompt.c` /
 * `hud_sprite.c`.
 *
 * ---------------------------------------------------------------------
 * Die Namen aus dem ROM sind Dateien, und die Dateien existieren
 * ---------------------------------------------------------------------
 * `FUN_8c07fabc` & Co. legen ihre Widgets ueber `FUN_8c09934a` an, gefuettert
 * von `FUN_8c0a1914(<ordner>, <name>)`. Die Namen, die bisher nur als
 * Zeichenketten im Kommentar standen, sind 1:1 Pfade in den Archiven:
 *
 *   Interface_selection_*  -> OBJECT\INTERFACE\SELECTION\SELECT_BACK.AOB
 *                             SELECT_YES_HILIGHT / SELECT_YES_NOHILIGHT
 *                             SELECT_NO_HILIGHT  / SELECT_NO_NOHILIGHT
 *   Interface_elevator_*   -> OBJECT\INTERFACE\ELEVATOR\ELEVATOR_BACK
 *                             ELEVATOR_SELECT, ELEVATOR_KEY_1..4
 *   tendigit_*             -> OBJECT\INTERFACE\TENDIGIT\TENDIGIT_BACK
 *                             TENDIGIT_KEY, TENDIGIT_SELECT
 *   Interface_punch_*      -> OBJECT\INTERFACE\PUNCH\PUNCH_BACK, PUNCH_EMPTY,
 *                             PUNCH_SELECT, PUNCH_START_HILIGHT/NOHILIGHT,
 *                             PUNCH_FULL01..16
 *
 * Zwei Dinge bestaetigen die Zuordnung, ohne dass man sie glauben muss:
 *
 * 1. **Die Sprachvarianten.** Von genau den Teilen, die Text tragen
 *    (`SELECT_YES_*`, `SELECT_NO_*`, `PUNCH_START_*`), liegt je eine
 *    `_GERMAN`/`_FRENCH`/`_SPANISH`/`_ITALIAN`-Fassung im Archiv -- und
 *    `FUN_8c07fabc` waehlt laut seinem eigenen Rumpf ueber dieselbe
 *    Sprachglobale, die `API[332]`/`[562]` lesen und schreiben. Die
 *    Bildteile ohne Text (`SELECT_BACK`) haben keine Varianten.
 * 2. **Das Hilight-Paar.** `API[457]`/`FUN_8c030b78` setzt laut Ghidra bei
 *    zwei Objektreferenzen den Sichtbarkeitsbyte gegenlaeufig ("one gets
 *    `state`, the other `1-state`"). Genau dafuer liegen die Dateien als
 *    Paar vor: `SELECT_YES_HILIGHT` + `SELECT_YES_NOHILIGHT`. Die
 *    Beschreibung und der Dateibestand passen zusammen, ohne dass eines aus
 *    dem anderen abgeleitet waere.
 *
 * ---------------------------------------------------------------------
 * Was hier NICHT nachgebaut ist
 * ---------------------------------------------------------------------
 * Die DC legt pro Widget einen echten 0x204-Byte-Datensatz im Objektpool an
 * (`FUN_8c09934a` alloziert aus `0x8c24a50c` und haengt ihn in die Liste bei
 * `0x8c270df8`), samt Position, Skalierung, Farbe und Sichtbarkeitsbyte. Das
 * hier ist kein Objektpool, sondern ein direkter Zeichenaufruf pro Bild: die
 * Modale hat vier bis sechs Teile und keine Lebensdauer ueber sich hinaus.
 * Die Bildschirmkoordinaten sind gesetzt, nicht aus dem ROM gelesen -- die
 * DC bekommt sie als Gleitkommaargumente an `FUN_8c09934a`, und die stehen
 * in den Aufrufern, die diese Runde nicht ausgelesen hat.
 */

#ifndef INTERACTION_UI_H
#define INTERACTION_UI_H

/* Haengt den Zeichenhaken ein. Mehrfachaufruf ist harmlos. */
void interaction_ui_init(void);

/* Laedt den Satz fuer eine Modalart im Voraus -- das ist der Teil, den die
 * parameterlosen `API[469]`/`[471]`/`[473]`/`[476]` auf der DC tun. */
void interaction_ui_build(int kind);

void interaction_ui_shutdown(void);

/* Wie viele Teile im letzten Bild wirklich gezeichnet wurden. Der einzige
 * Messwert, der zwischen "verdrahtet" und "sichtbar" unterscheidet. */
int  interaction_ui_drawn(void);
void interaction_ui_dump(const char *why);

#endif /* INTERACTION_UI_H */
