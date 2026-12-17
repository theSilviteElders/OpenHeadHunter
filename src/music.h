/* music.h -- die Musikwiedergabe, `API[609]` und `API[611]`.
 *
 * `API[609]` (`play_music_track`) hat **91 Aufrufstellen in 65 Skripten** --
 * die breiteste Streuung aller untaetigen Eintraege; nahezu jedes Level setzt
 * so seine Musik. `API[611]` (`queue_music_track`) schreibt denselben
 * Namenspuffer `0x8c24d7e0` und setzt `DAT_8c151750 = 1`, also "ein Wechsel
 * steht an".
 *
 * ---------------------------------------------------------------------
 * Wo die Titel liegen, und warum der vorhandene Dekoder NICHT reichte
 * ---------------------------------------------------------------------
 * Die Namen, die Skripte uebergeben, enden alle auf `GML` (`JackWalkGML`,
 * `LEILA2GML`, `JacksThemeGML`, ...). Auf der Disc liegen genau **21**
 * `*GML.ADP` unter `STREAMS/` -- dieselbe Zahl wie die Titeltabelle bei
 * `FUN_8c09f1dc`. Das ROM haengt die Endung selbst an: bei `0x8c133178`
 * steht `'.ADP'`.
 *
 * **Die Ueberraschung**: diese Dateien sind trotz der Endung kein ADPCM im
 * Sinne von `sdk/impl/adpcm.c`, das die Klaenge in den Archiven dekodiert.
 * Sie sind **CRI ADX** -- Magic `0x8000`, `(c)CRI` vor den Daten, und das ROM
 * nennt die Bibliothek in seinen eigenen Debugtexten (`ADXT_STAT_PLAYING` /
 * `ADXT_STAT_PLAYEND` bei `0x8c1331a0`/`0x8c1331b8`). Der Port brauchte also
 * einen zweiten Dekoder; er steht in `sdk/impl/adx.c` und ist gegen ffmpegs
 * `adpcm_adx` **bitgleich** auf allen 21 Titeln geprueft.
 *
 * ---------------------------------------------------------------------
 * Was nachgebaut ist und was nicht
 * ---------------------------------------------------------------------
 * Nachgebaut: Namensaufloesung, Stroemen, Schleife, Titelwechsel, und dass
 * ein erneutes Anfordern desselben Titels ihn **nicht** neu startet (die DC
 * fuehrt in `FUN_8c09f010` denselben Vergleich).
 *
 * (1764) Die Alarmmusik (`AlertModeLongGML`/`ShortGML`/`PercGML`) ist
 * nachgebaut, siehe music_alert_tick() = FUN_8c09f72a.
 */

#ifndef HH_MUSIC_H
#define HH_MUSIC_H

/* `API[609]`. (1764) `a` != 0: this level has alert music (0x8c24d7c8 = 0);
 * `b` = loop flag (ADXT_SetLpFlg, FUN_8c159170).  The port loops ADX titles
 * and plays RIFF ones once, which is what every script asks for.
 * Returns 1 when the title plays. */
int  music_play(const char *track, int a, int b);

/* `API[611]`: nur den Namen vormerken. Der naechste `music_play(NULL, ...)`
 * nimmt ihn. */
void music_queue(const char *track);

void music_stop(void);
/* (1764) alert music: levels 0x8c24d858 / 85c / 860 from API[607], and the
 * per-frame state machine FUN_8c09f72a on the global alert level. */
void music_alert_set_levels(float alert, float perc, float note);
void music_alert_tick(int steps, int alert_level);
/* (1382) hold / resume the stream around a movie (FUN_8c09ffd4/FUN_8c0a007a) */
void music_pause(int on);

/* Ablesbar, fuer Messungen. */
const char   *music_current(void);     /* "" wenn nichts laeuft            */
const char   *music_queued(void);
int           music_is_playing(void);
long          music_position(void);    /* Abtastwert je Kanal              */
long          music_length(void);
unsigned long music_frames_delivered(void);
int           music_track_count(void); /* wie viele *GML gefunden wurden   */

void music_reset(void);
void music_dump(const char *why);

#endif /* HH_MUSIC_H */
