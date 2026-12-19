#ifndef HH_MUSIC_FADE_H
#define HH_MUSIC_FADE_H

/* music_fade -- die zwei Blendenkanaele der Musik. (749)
 *
 * ================= Grundlage im ROM =================
 *
 * Zwei Zahlenbloecke im selben Datenbereich, und sie gehoeren zusammen:
 *
 *   `0x8c24d850, 854, 858, 85c, 860`  die **Basispegel**, Schrittweite 4.
 *       `API[607]` (`set_music_levels`) schreibt vier davon: 854/858/85c/860.
 *       `0x8c24d850` schreibt es NICHT -- das ist ein fuenfter, eigener Wert.
 *
 *   `0x8c24d888` und `0x8c24d894`     die **Blenden**, Schrittweite 12, je
 *       ein Tripel `(aktuell, Ziel, Schritt)`. `API[610]` schreibt genau
 *       diese zwei.
 *
 * Verbunden werden sie in `FUN_8c09ed38(n)`. Das Dekompilat liest sich dort
 * wie "paarweise aufeinanderfolgende Basiswerte" -- (457) hat es so gelesen
 * und daraus eine stueckweise Rampe geschlossen. Die Rohbefehle sagen etwas
 * anderes, und zwar unmissverstaendlich:
 *
 *     n == 0 :  [0x8c24d850] * [0x8c24d888]      Basis x BLENDE
 *     n == 1 :  [0x8c24d854] * [0x8c24d894]      Basis x BLENDE
 *     n == 2 :  [0x8c24d858]                     nur Basis
 *     n == 3 :  [0x8c24d860]                     nur Basis
 *     n == 4 :  [0x8c24d85c]                     nur Basis
 *     sonst  :  0
 *
 * Die zwei Operanden jedes Produkts stammen aus **verschiedenen Bloecken**;
 * Ghidra packt zwei Floats in ein `double` und laesst `850/854` benachbart
 * aussehen. Und genau die zwei Kanaele, die eine Blende haben, sind die
 * zwei, die `API[610]` schreiben kann -- das ist kein Zufall, sondern die
 * Antwort auf "wofuer stehen die zwei Kanaele": es sind **die blendbaren**.
 *
 * Damit faellt die Absage von (458). Dort stand, `API[607]` und `API[610]`
 * seien "ein zweiter Schreiber auf dieselbe Zahl" und machten sich
 * gegenseitig bedeutungslos. Sie sind **zwei Faktoren eines Produkts**.
 *
 * Die Verbraucher (`FUN_8c09f1dc`, `FUN_8c09f010`, `FUN_8c09ef84`) rechnen
 * immer `FUN_8c09ed38(k) * FUN_8c09ed38(0)` und geben das an
 * `FUN_8c02e488(pegel, platz)`. **Kanal 0 ist also der Hauptregler**, 1/2/4
 * die Stroeme.
 *
 * ---- Was API[610] wirklich uebergibt ----
 *
 * Das Etikett war `set_music_fade_channel(kanal, pegel)`. Der Pegel ist gar
 * kein Argument. `FUN_8c02ac88` poppt zwei Ints und ruft
 * `FUN_8c09ff64(r4 = zweiter Pop, r5 = erster Pop)`; diese Huelle setzt
 * `fldi0 fr4` -- **den Pegel fest auf 0,0** -- und ruft
 * `FUN_8c09fe68(kanal, dauer, pegel)`:
 *
 *     @(8,r15) = r4 = kanal;  @r15 = r5 = dauer;  @(4,r15) = fr4 = pegel
 *     FUN_8c09ecb8(0.0, 1.0, &pegel)            // auf [0,1] klemmen
 *     if (dauer == 0) { aktuell = Ziel = pegel; Schritt = 0; }
 *     else            { Ziel = pegel; Schritt = (pegel - aktuell) / dauer; }
 *
 * Also: **`API[610](kanal, dauer)` blendet Kanal `kanal` in `dauer` Bildern
 * auf NULL.** Der zweite Wert ist eine Dauer, kein Pegel. Das Korpus
 * bestaetigt beides -- 52 Aufrufe in 26 Skripten, erstes Argument immer 0
 * oder 1, zweites aus {0, 10, 15, 20, 30}: Bildzahlen, keine Pegel. Der
 * haeufigste Aufruf ist `(0, 20)` mit 37 Vorkommen -- den Hauptregler in
 * 20 Bildern ausblenden.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Der Port hat einen Musikpegel (`a64SetMusicVolume`, 0..255). Der
 * zusammengesetzte Wert ist das Produkt der vier Faktoren des Musikstroms
 * (Kanal 1):
 *
 *     pegel = basis[1] * blende[1] * basis[0] * blende[0]
 *
 * `basis[1]` ist der erste Wert von `API[607]` (den der Port schon benutzt),
 * `basis[0]` bleibt 1,0, bis ein Schreiber dafuer gefunden ist -- er wird
 * NICHT geraten. Beide Blenden starten bei 1,0, also aendert sich ohne
 * `API[610]` nichts am bisherigen Verhalten.
 *
 * Der Schrittmacher laeuft je Bild, wie `FUN_8c09f72a` aus der Hauptschleife
 * `FUN_8c04efe0`. Die DC rechnet in 30-Hz-Bildern; `music_fade_tick()`
 * bekommt deshalb die Zahl der 30-Hz-Schritte uebergeben, nicht Sekunden.
 *
 * ---- Warum der Reset dazugehoert ----
 *
 * `API[610]` kann nur auf NULL blenden. Gaebe es nur das, waere die Musik
 * nach dem ersten Ausblenden fuer immer stumm -- ein einseitiger Bau, der
 * schlechter waere als keiner. Zwei Gegenstuecke gibt es, und beide sind
 * belegt:
 *
 *   `API[612]` (`FUN_8c02ace0`) ruft denselben Rumpf mit einem Pegel VOM
 *       SKRIPT: `music_fade_to(kanal, pegel, dauer)`. 7 Aufrufe in 3
 *       Skripten.
 *   `FUN_8c09edbe` setzt `0x8c24d888`/`0x8c24d88c` per `fldi1` auf 1,0 und
 *       die Schrittweiten auf 0 -- und es laeuft aus `FUN_8c094e6c`, dem
 *       Level-Vollreset. Das ist `music_fade_reset()`, und es steht
 *       deshalb in der Reset-Kette der VM.
 *
 * Engine-seitig gibt es ausserdem `FUN_8c09ffa2`: Kanal 0 auf 1,0, Dauer
 * aus der Bildratenglobalen `0x8c147b38`. Seine drei Aufrufer liegen
 * ausserhalb der Skript-API und sind hier nicht nachgebaut.
 */

/* Zahl der Kanaele mit eigener Blende -- genau die zwei aus FUN_8c09ed38. */
#define MUSIC_FADE_CHANNELS 2

/* API[607]: den Basispegel des Musikstroms setzen (Kanal 1). */
void  music_fade_set_base(float level);
/* Der fuenfte Basiswert 0x8c24d850 (Kanal 0). Vorgabe 1,0; kein Schreiber
 * dafuer ist belegt, also ruft ihn bisher niemand. */
void  music_fade_set_master_base(float level);

/* API[612]: `FUN_8c09fe68(kanal, dauer, pegel)` -- der allgemeine Fall.
 * `frames <= 0` setzt sofort. */
void  music_fade_to(int channel, float level, int frames);
/* API[610]: derselbe Rumpf mit fest verdrahtetem Pegel 0,0. */
void  music_fade_start(int channel, int frames);

/* Ein Bild des Schrittmachers (FUN_8c09f72a). `steps` = 30-Hz-Schritte.
 * Rueckgabe 1, wenn sich ein Kanal bewegt hat -- nur dann muss der Aufrufer
 * den Pegel neu setzen, sonst wuerde er jedes Bild gegen jeden anderen
 * Schreiber des Musikpegels antreten. */
int   music_fade_tick(int steps);

/* Der zusammengesetzte Pegel [0,1] und sein 0..255-Gegenstueck. */
float music_fade_level(void);
float music_fade_master(void);   /* (1764) FUN_8c09ed38(0): master base * channel 0 */
int   music_fade_volume255(void);

/* Die aktuelle Blende eines Kanals -- fuer Messung und Selbsttest. */
float music_fade_channel(int channel);

void  music_fade_reset(void);

/* (873) API[364] / FUN_8c02b8b8: der ABZUG je ADXT-Platz (0x8c1f5284[k]).
 * FUN_8c02b804(pegel, k) rechnet wirksam = pegel * (1 - abzug[k]) * master
 * -- 0 = voll, 0,5 = halb, 1 = stumm. Die Plaetze: 0/1 Musik, 2 Alarm-
 * perkussion, 3 Cutscene-Ruf (positional_audio.h). Der Port hat EINEN
 * Musikstrom fuer die Plaetze 0 und 1 und nimmt den groesseren Abzug der
 * beiden -- benannte Abweichung; im Korpus setzt LEILA_OFFICE_AS beide
 * immer gleich. Kein Reset: das Feld liegt im BSS, und das Skript nimmt
 * seinen Abzug selbst zurueck. */
void  music_fade_set_duck(int slot, float amount);
float music_fade_duck(int slot);
/* HH_MUSIC_DUCK_TEST=1: die Rechnung mit Werten, einmal beim Start. */
void  music_fade_duck_selftest(void);

/* HH_MUSIC_FADE=0 schaltet die Blenden ab (Kontrollarm: der Pegel bleibt
 * dann der von API[607]). HH_MUSIC_FADE_TRACE=1 druckt jeden Start und
 * jedes Erreichen des Ziels. */

#endif /* HH_MUSIC_FADE_H */
