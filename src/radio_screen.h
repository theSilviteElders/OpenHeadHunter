/* radio_screen.h -- das Videofon-Bild eines Funkspruchs (todo.md 864).
 *
 * ROM: `FUN_8c0b38a4` (API[591]) legt beim ersten Funkspruch zwei Objekte
 * an, `VMSCALL\VM_temp_angela` (DAT_8c151bdc) und `VMSCALL\VM_temp_hawke`
 * (DAT_8c151be0), beide im Ursprung. Der Takt des Funkspruchs
 * `FUN_8c0b3d08` beginnt mit `bsr FUN_8c0b3de6`:
 *
 *     if (satz[0xc] == 0) zeichne(DAT_8c151bdc);   // Angela
 *     else                zeichne(DAT_8c151be0);   // Hawke
 *     FUN_8c0e4006();                              // DANACH die Untertitel
 *
 * `satz[0xc]` ist die erste Zahl aus API[591] (0/1, je sechsmal im Korpus);
 * damit ist die Deutung aus (462), sie waehle den Sprecher, belegt.
 *
 * Die Modelle sind ein VOLLBILD in Bildschirmeinheiten: x -320..320,
 * z -271..240, y 0..2,5 als Ebenentiefe. Acht Ebenen (Schwarz,
 * zwei Hintergrundlagen, Schatten, Uhr, Rauschen, Bildzeilen, Gesicht mit
 * Textleiste). Die Kamera stellt `FUN_8c0b3a68` auf Platz 1 in den
 * Ursprung -- derselbe Platz wie das Pausenmenue.
 *
 * Der Port zeichnet die Flaechen in der Reihenfolge ihrer Tiefe von hinten
 * nach vorn, als Unterlage von `ui_text` (also vor den Untertiteln, wie die
 * DC). NICHT gebaut: die UV-Animationen (UVAN) der Hintergrundlagen und
 * des Rauschens -- `FUN_8c0f1d84` vor dem Zeichnen ist ihr Kandidat, nicht
 * gelesen. */
#ifndef RADIO_SCREEN_H
#define RADIO_SCREEN_H

void radio_screen_show(int speaker);   /* 0 = Angela, 1 = Hawke */
void radio_screen_hide(void);
int  radio_screen_shown(void);         /* -1 = aus, sonst der Sprecher */

#endif
