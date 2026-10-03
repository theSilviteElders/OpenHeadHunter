/* punch_grid.h -- das 4x4-Lochgitter des Medaillon-Stanzraetsels (S27_HQ_2).
 *
 * ROM: ein einziges 32-Bit-Global, `DAT_8c15143c`, adressiert als
 * `bit = y * 4 + x`. Die Zugriffsfunktionen liegen beieinander:
 *
 *     FUN_8c09b7a4()       alles loeschen            (API[485])
 *     FUN_8c09b7ae(x, y)   ist das Bit gesetzt?
 *     FUN_8c09b758(x, y)   umschalten: += 1<<bit, oder -= wenn gesetzt
 *     FUN_8c09b7e6(i)      Bit i direkt testen        (Zeichner FUN_8c07ff4c)
 *     FUN_8c09b9fc()       == 0x96f9 ?               (API[427])
 *
 * `FUN_8c09b758` addiert bzw. subtrahiert die Zweierpotenz statt sie zu
 * XORen; weil es vorher fragt, ob das Bit steht, ist das dasselbe.
 *
 * Die Loesung 0x96f9, als Gitter (Zeile = y, Spalte = x, x waechst nach
 * rechts):
 *
 *     X . . X
 *     X X X X
 *     . X X .
 *     X . . X
 *
 * Nicht nachgebaut: `FUN_8c0dcb04` setzt das Global aus `_DAT_8c2d0394`
 * (Spielstandseite, ununtersucht) -- der Port speichert das Gitter nicht. */

#ifndef PUNCH_GRID_H
#define PUNCH_GRID_H

#include <stdint.h>

#define PUNCH_GRID_SOLUTION 0x96f9u

void     punch_grid_clear(void);              /* FUN_8c09b7a4 */
int      punch_grid_test(int x, int y);       /* FUN_8c09b7ae */
void     punch_grid_toggle(int x, int y);     /* FUN_8c09b758 */
int      punch_grid_bit(int i);               /* FUN_8c09b7e6 */
int      punch_grid_solved(void);             /* FUN_8c09b9fc */
uint32_t punch_grid_value(void);

#endif /* PUNCH_GRID_H */
