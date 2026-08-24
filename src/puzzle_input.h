/* puzzle_input.h -- die fehlende Eingaberichtung.
 *
 * Zwei Bausteine dieses Ports waren fertig, aber taub: nichts reichte je eine
 * Taste an sie weiter.
 *
 *   `inventory_ring_step()`  -- sagt es selbst im Quelltext: "the DC steps the
 *                               wheel from its own input handler, which this
 *                               port does not have yet". Aufgerufen wurde sie
 *                               nur aus dem Selbsttest in asb_vm.c.
 *   das Schrittfolgen-Raetsel -- `seq_puzzle_submit_guess()` gibt es, eine
 *                               Funktion, die den Zeiger des Spielers bewegt,
 *                               gab es nicht.
 *
 * ---------------------------------------------------------------------
 * Wo die DC das tut -- und wo NICHT
 * ---------------------------------------------------------------------
 * RUECKNAHME: `asb_api.c` fuehrt `API[459]` als `tick_menu_cursor_input` und
 * beschreibt sie als "per-frame input-polling tick for the menu cursor", der
 * "3 more input values (FUN_8c07107e(4)/(5)/(6), an untraced analog-axis/
 * D-pad reader)" liest. Beides ist falsch, und beide Bausteine sind
 * nachpruefbar:
 *
 *   FUN_8c07100c(bank, bit)  ist der Leser des Bedingungs-Flaggenfeldes bei
 *                            **0x8c235958** -- genau das Array mit den 194
 *                            Baenken, das dieses Projekt schon belegt hat.
 *                            `FUN_8c07100c(0xbc, 0)` ist also eine
 *                            Flaggenabfrage, keine Tastenabfrage. 0xbc = 188,
 *                            und dasselbe Flaggenpaar fragt das Skript
 *                            S52_BOMB_SEWER_1 elf Anweisungen spaeter selbst
 *                            ueber `API[273]` ab.
 *   FUN_8c07107e(n)          ist `*(int8_t *)(0x8c237198 + n)`. Dieses Feld
 *                            hat **keinen** Speicherbefehl im ganzen ROM; es
 *                            wird ausschliesslich per memset (FUN_8c070f76)
 *                            geleert und per memcpy aus dem VMU-Bereich
 *                            (0x8c0dca28 / 0x8c0dcb58 / 0x8c0dccc2) gefuellt.
 *                            Es ist der **Spielstandsblock**, keine Eingabe.
 *
 * `API[459]` stellt das Raetsel also aus dem Spielstand wieder her, wenn
 * Flagge 188 gesetzt ist -- Zustand 3, "scharf", und die Position aus drei
 * gespeicherten Bytes. Ein Wiederaufsetzen, kein Eingabeschritt.
 *
 * Die echte Eingabe liegt woanders: im selben Raetselmodul lesen genau zwei
 * Stellen das Pad (0x8c031584 und 0x8c0316c8, beide ueber
 * `FUN_8c08d890(*0x8c20cd44, achse)`), und beide schreiben danach das Byte
 * bei **Raetsel+0x35**. Der geschriebene Wert ist `2 * DAT_8c147b38`, und
 * dieses Globale ist in diesem Build 1.0f (schon in `seq_puzzle.h`
 * festgehalten) -- also **eine Wiederholsperre von 2 Ticks pro Richtung**.
 * Das ist die Form, die dieser Port nachbaut; die Achsennummern selbst sind
 * ohne Padbelegung nicht uebertragbar.
 *
 * ---------------------------------------------------------------------
 * Tasten (Portentscheidung)
 * ---------------------------------------------------------------------
 *   Rauf / Runter, W / S, linker Stick Y   Zeiger im Raetsel bewegen
 *   Eingabe / Gamepad A                    Schritt abgeben + pruefen
 *   Q / E, Schultertasten                  Auswahlrad einen Platz drehen
 *   I / Gamepad Y                          zwischen den beiden Raedern
 *                                          umschalten
 */

#ifndef PUZZLE_INPUT_H
#define PUZZLE_INPUT_H

/* Ein Bild. Aus asb_manager_execute_all(). */
void puzzle_input_tick(void);

void puzzle_input_reset(void);

/* Ablesbar, fuer Messungen. */
int  puzzle_input_cursor(void);      /* Zeigerposition im Raetsel */
int  puzzle_input_ring(void);        /* welches Rad gerade dran ist */
unsigned long puzzle_input_moves(void);    /* Zeigerbewegungen insgesamt */
unsigned long puzzle_input_submits(void);  /* abgegebene Schritte */
unsigned long puzzle_input_ring_steps(void);

void puzzle_input_dump(const char *why);

#endif /* PUZZLE_INPUT_H */
