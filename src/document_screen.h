/* document_screen.h -- die Liste und die Seitenansicht der Dokumentendatenbank.
 *
 * Das letzte fehlende Stueck. Vorhanden waren:
 *   Tabelle + Freischaltung   src/document_db.c        (308)
 *   Beschriftungen            DATABASE_CAPTIONS.CSV    (593)
 *   Dokumenttext, 5 Sprachen  HIGHPOLY.AHF
 *   Markierungen              txt_doc_parse()          geprueft (591)
 *   Umbruch                   txt_doc_layout()         (592)
 *
 * Es fehlte der ZEICHNER. Die Geometrie kommt aus zwei ROM-Funktionen:
 *
 * LISTE (`FUN_8c11bba8`) -- sieben Zeilen, die gewaehlte in der Mitte:
 *     x = ((0xa2 - breite(beschriftung)) >> 1) + basis_x + 0x38
 *     y = (zeile + 3) * 0x14 + basis_y + 0xb0
 * Die Beschriftung wird also in einem 162 Pixel breiten Kasten ZENTRIERT,
 * von Hand -- weil dieser Aufrufer den linksbuendigen Zeichner benutzt
 * (siehe (587): die Ausrichtung steckt sonst in der Wahl des Zeichners).
 * Der Cursor faerbt seine Zeile 0xffff6e00.
 *
 * SEITE (`FUN_8c11c090`) -- der Fliesstext:
 *     x = 250, oder 340 wenn der Satz einen Bildindex traegt (nur
 *         DBF_Greywolf = 7 und DBF_Ramirez = 8)
 *     y = 0x98
 *     kasten = 0x23a - x         (0x23a ist der RECHTE RAND, nicht die Breite)
 *     zeilen = (0x160 - 0x98) / Zeilenhoehe
 */

#ifndef DOCUMENT_SCREEN_H
#define DOCUMENT_SCREEN_H

/* Zurueck auf Anfang (Auswahl auf den ersten sichtbaren Eintrag). */
void document_screen_reset(void);

/* Auswahl bewegen; ueberspringt Trenner und Unsichtbares. `dir` ist -1
 * oder +1. Gibt den neuen Satzindex zurueck. */
int  document_screen_move(int dir);

/* Seite blaettern. */
void document_screen_page(int dir);

int  document_screen_selected(void);
int  document_screen_page_index(void);
int  document_screen_page_count(void);

/* Nur die Liste, mit verschobenem Ursprung -- `FUN_8c119900` setzt ihn im
 * Pausenmenue auf (anker+4, 3) und im VR-Menue auf (0, 0). */
int  document_screen_draw_list(float base_x, float base_y);

/* Zeichnet Liste und Seite. Gibt die Zahl der gezeichneten Zeilen zurueck. */
int  document_screen_draw(void);
/* (1811) the pause menu's Database page: FUN_8c11a362 (returns the sound
 * 1..3 or 0) and FUN_8c119900 */
int  document_screen_pause_tick(int up, int down, int ok, int back, int prev);
int  document_screen_draw_pause(float anchor);
void document_screen_draw_plates(float anchor);      /* (2096) before the menu's translucent parts */

/* y eines Listenplatzes, `versatz` = Abstand zur Auswahl (-3..+2).
 * -1 ausserhalb. */
int  document_screen_row_y(int versatz);

/* Haengt den Zeichner ein, wenn HH_DOCSCREEN=1 gesetzt ist. */
void document_screen_install(void);

void document_screen_selftest(void);

#endif /* DOCUMENT_SCREEN_H */
