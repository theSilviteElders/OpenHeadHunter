#ifndef HH_AQUADOME_FIGHT_H
#define HH_AQUADOME_FIGHT_H

/* aquadome_fight.c -- (1674) der Gladiator-Kampf im Aquadome (SXX_AQ_MAIN,
 * Disc 2): API[589] = FUN_8c02a828 -> FUN_8c01c040(Modus, Objekt, Wert) und
 * die Bildschleife FUN_8c01c694 (aus FUN_8c04d830, je Logiktakt).
 * Ablauf und Adressen: todo.md (1673)/(1674).
 *
 * Fuenf Bodenfelder (Ambience-Zonen 2..6, Tabelle 0x8c147bf0).  Steht Jack
 * auf einem, laedt es sich ueber 72 Zonenaufrufe auf (Lichter der Gruppe an);
 * voll geladen schlaegt nach 1,5 s ein Blitz ein, verlaesst er es halb
 * geladen, nach 0,5 s ein halber.  Steht der Gladiator beim Einschlag auf
 * demselben Feld, verliert er 2000 HP (Mitte 3000; halb geladen die Haelfte).
 * Das Mittelfeld (Zone 6) HEILT Jack (Hoechst-HP / 1800 je Aufruf). */

void aquadome_fight_api(int mode, int obj, int value);   /* API[589] */
void aquadome_fight_tick(int ticks);                      /* FUN_8c01c694 */
void aquadome_fight_reset(void);                          /* Levelwechsel */
int  aquadome_fight_active(void);

#endif
