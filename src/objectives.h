/* objectives.h -- die Zielliste des DATA-Reiters.
 *
 * ROM-Grundlage: eine 31-Eintraege-Tabelle bei `0x8c14d7b4`, Schrittweite
 * 0x14, mit dem Feldlayout
 *
 *     +0x00  Flaggen, Bit 0 = sichtbar
 *     +0x04  Zeilenzahl (zwischengespeichert, 0 = noch nicht geladen)
 *     +0x08  Dateiname, `Objective\<NAME>.txt`
 *     +0x0c  Textzeiger (von `FUN_8c08608c` nachgeladen)
 *
 * `FUN_8c086326` zeichnet daraus ein Fenster von ZEHN Zeilen ueber den
 * aneinandergehaengten Text aller sichtbaren Eintraege; `FUN_8c0861b0`
 * setzt die Zeilen bei `anker+0x50`, beginnend bei y=0xa1, mit dem
 * Abstand `Zeilenhoehe+2` der Schrift `Font_menu`.
 *
 * WICHTIG: es wird NICHT umbrochen. `FUN_8c0861b0` misst keine Breite --
 * es trennt an `\n` und verwirft `\r`. Die Zeilenumbrueche stehen in der
 * Datei; die 31 `.TXT` sind CRLF-Text mit von Hand gesetzten Zeilen. Das
 * erklaert, warum der Umbruch (`FUN_8c0947ce`, 470 Pixel) hier gar nicht
 * vorkommt: er gehoert einem anderen Bildschirm.
 *
 * Die Dateien liegen in `HIGHPOLY.AHF` unter `LOCALE\<SPRACHE>\`, 31 je
 * Sprache mal fuenf Sprachen = 155 Eintraege. Die 31 Namen im ROM und die
 * 31 im Archiv stimmen ueberein, in beide Richtungen geprueft.
 */

#ifndef OBJECTIVES_H
#define OBJECTIVES_H

#define OBJ_SLOTS   31   /* `local_c < 0x1f` in FUN_8c086326 */
#define OBJ_WINDOW  10   /* `9 < local_20 + zeilen` bzw. `10 - local_20` */

/* ------------------------------------------------------------------ */
/* Der Weg, auf dem Skripte Ziele setzen                                */
/* ------------------------------------------------------------------ */
/*
 * `API[302]` -> `FUN_8c026614` -> `FUN_8c083658(index, reset_all)`:
 *   reset_all != 0  ->  alle 31 Flaggen loeschen (Bank 0xc0 und Tabelle)
 *   dann             ->  Flagge [0xc0, index] = 1 und Tabelle[index] = 1
 *   dann             ->  index als ANGEMELDET merken (`DAT_8c14da4c`) und
 *                        eine Einblendung + einen Klang ausloesen
 *
 * `API[303]` -> `FUN_8c083772(index)`: dasselbe Feld auf 0, ohne Aufhebens.
 *
 * Beim Oeffnen des Pausenmenues (`FUN_8c08a434`) wird ein angemeldeter
 * Index eingeloest: Tabelleneintrag auf 1, DATA-Unterauswahl auf 1
 * (Objective) und die Anmeldung zurueck auf -1. So landet der Spieler
 * direkt auf dem neuen Ziel.
 *
 * BERICHTIGT: `asb_api.c` beschrieb `DAT_8c14d7b4` als "31-Eintraege-
 * Tabelle" einer vermuteten Erfolgs-/Lizenzherausforderung -- geraten aus
 * den 16 `LICENCE_*`-Ordnern. Es ist die ZIELLISTE. Und die Notiz, Bank
 * 0xc0 sei folgenlos ("0 bit(s) in use"), mass die FLAGGENBANK; die
 * Wirkung liegt in der TABELLE, und die hat 30 + 40 Aufrufstellen.
 */
void objectives_api_unlock(int index, int reset_all);
void objectives_api_clear(int index);
/* (1810) FUN_8c083720: the table from flag bank 0xc0 (API[289]); count or -1 (old) */
int  objectives_restore_from_flags(void);

/* Der angemeldete Index (`DAT_8c14da4c`), -1 wenn keiner. */
int  objectives_pending(void);
/* Einloesen: setzt den Eintrag aktiv, gibt seinen Index zurueck, -1 wenn
 * nichts anlag. Der Aufrufer schaltet dann auf die Unterauswahl 1. */
int  objectives_take_pending(void);

/* Alles vergessen (Levelwechsel, Neustart). */
void objectives_reset(void);

/* Bit 0 der Flaggen: ob der Eintrag ueberhaupt in der Liste steht. */
void objectives_set_active(int slot, int on);
int  objectives_active(int slot);

/* Der Dateiname ohne `Objective\` und ohne `.txt` -- aus dem ROM erhoben. */
const char *objectives_name(int slot);

/* Der Text, bei Bedarf nachgeladen. NULL, wenn die Datei fehlt. */
const char *objectives_text(int slot);

/* Zeilen eines Eintrags (`\n`-Zahl + 1), 0 wenn er nicht ladbar ist.
 * Das ROM zaehlt genauso und legt das Ergebnis in +0x04 ab. */
int objectives_line_count(int slot);

/* Summe ueber alle SICHTBAREN Eintraege -- der Scrollbereich. */
int objectives_total_lines(void);

/* Der Rampenzaehler aus `FUN_8c086326`: die Anzeige laeuft mit einer Zeile
 * je Bild auf `ziel*10` zu, statt zu springen. Gibt die neue Zeile zurueck.
 * `ziel` ist der Blaetterindex (Seiten zu zehn Zeilen), den das Menue haelt. */
int objectives_scroll_step(int ziel);
int objectives_scroll_page(int *page);   /* (1342) FUN_8c086326 mit Rueckschreiben */
int objectives_scroll_line(void);

/* Zeichnet das Zehnzeilenfenster. `anchor` ist der Reiteranker in
 * DC-Einheiten, `scale`/`ox`/`oy` das Geraetepixel-Raster aus
 * `pause_menu_place_text()`. Gibt die Zahl der gezeichneten Zeilen zurueck. */
int objectives_draw(float anchor, unsigned int argb);

void objectives_selftest(void);

#endif /* OBJECTIVES_H */
