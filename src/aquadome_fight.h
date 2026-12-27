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
int  aquadome_fight_dying(void);                          /* (1943) besiegt, noch auf den Beinen */
void aquadome_fight_reset(void);                          /* Levelwechsel */
int  aquadome_fight_active(void);
/* (1678) Ziel 41 Gladiator_Stumble (FUN_8c01beac): 1000 HP, wenn er schon beim
 * Einschlag am Feld stand (0x8c189da0 == 0), sonst 500; ohne volle Ladung die
 * Haelfte.  Gibt die Seite zurueck: 9 = Feld vor ihm (STUMBLE_FORWARDS),
 * 10 = dahinter; 0 = kein Kampf. */
void aquadome_snd(int n);                                   /* (1691) FUN_8c0d686c, Gruppe 48 */
void aquadome_snd_at(int n, const float p[3]);              /* (1691) FUN_8c0d6462 */
void aquadome_snd_queue(int delay, int n);                  /* (1691) FUN_8c01cfb4 */
void aquadome_snd_glad_hits_hero(void);                     /* (1691) 0x8c01ba04 */
int  aquadome_fight_stumble(const float glad_pos[3], float fwd_x, float fwd_z);

#endif
