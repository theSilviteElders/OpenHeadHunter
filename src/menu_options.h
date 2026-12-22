/* menu_options.h -- die Optionsseite des DATA-Reiters (Unterauswahl 3).
 *
 * Ground truth: `FUN_8c0866a4`, Zweig `DAT_8c14da20 == 3`. Vier Zeilen,
 * jede aus Etikett und ZWEI Werten; der zutreffende Wert steht hell, der
 * andere gedimmt, und die Zeile unter dem Cursor bekommt ein weisses
 * Etikett.
 *
 *   y    Etikett            Wert A (x=300)   Wert B (Fliesssatz)  Zustand
 *   210  AUDIO      (67)    stereo   (66)    mono     (65)   FUN_8c0d7514()==1
 *   240  VIBRATION  (70)    on       (69)    off      (68)   FUN_8c115560()!=0
 *   270  SUBTITLE   (114)   on       (69)    off      (68)   FUN_8c07100c(0xbd,9)
 *   300  RADAR      (30)    rotating (31)    static   (32)   FUN_8c0b2526()==0
 *
 * Die Zeilennummern sind die von `String_Collection.csv`; sie stehen nicht
 * im Code, sondern folgen aus der Adresse: `(zeiger - 0x8c2e2f0c) / 4`.
 * Die vierte Zeile heisst RADAR, nicht "Karte" -- das war zu raten
 * verlockend und ist nachgeschlagen.
 *
 * DREI FARBEN, und ihre Rollen sind nicht die, die man erwartet:
 *   0xff828282  der GUELTIGE Wert (der hellere)
 *   0xff454545  der andere, gedimmt
 *   0xffffffff  das Etikett der Zeile unter dem Cursor
 * `FUN_8c115584() == 0` dimmt die ganze VIBRATION-Zeile -- kein Ruettelpack.
 *
 * Der zweite Wert haengt im FLIESSSATZ hinter dem ersten:
 * `x = anker + breite(wertA) + 0x131` (siehe (588)).
 */

#ifndef MENU_OPTIONS_H
#define MENU_OPTIONS_H

#define MO_AUDIO      0
#define MO_VIBRATION  1
#define MO_SUBTITLE   2
#define MO_RADAR      3
#define MO_ROWS       4

/* Zustand einer Zeile: 1 = Wert A (stereo/on/on/rotating), 0 = Wert B. */
int  menu_options_value(int row);
void menu_options_set_value(int row, int on);

/* Der Cursor (`DAT_8c14d7b0`), 0..3. */
int  menu_options_cursor(void);
void menu_options_move(int dir);
void menu_options_step(int dir);   /* (1802) pad up/down: wrap, VIBRATION skipped without a pack */
/* Schaltet die Zeile unter dem Cursor um. */
void menu_options_toggle(void);

/* Die Farbe, die das ROM fuer ein Stueck der Zeile setzt. `part`:
 * 0 = Etikett, 1 = Wert A, 2 = Wert B. */
unsigned int menu_options_colour(int row, int part);

/* y der Zeile im DC-Raster. */
int  menu_options_row_y(int row);

/* Zeichnet die vier Zeilen. `anchor` ist der Reiteranker. */
int  menu_options_draw(float anchor);

void menu_options_selftest(void);

#endif /* MENU_OPTIONS_H */
