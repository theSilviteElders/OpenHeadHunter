#ifndef ACM_PLAY_H
#include <stddef.h>
#define ACM_PLAY_H
/*
 * (445) Abspieler fuer `.ACM`-Cutscenes.
 *
 * Ground truth: der Bildhaken des Spielmodus 0x17. Die Modustabelle liegt bei
 * `0x8c14b4a8`, Schrittweite 0xc (`{u32 flags, fn *pre, fn *post}`), und
 * `FUN_8c073870(modus)` installiert daraus `DAT_8c14b498/90/94`. Eintrag 0x17
 * -- den `API[433]` setzt -- nennt `FUN_8c04bb68` als Bildfunktion. Ghidra hat
 * diese Funktion nie angelegt (nur ueber Funktionszeiger erreichbar, derselbe
 * blinde Fleck wie bei der `CALL_API`-Tabelle), sie wurde deshalb mit
 * `tools/sh4_disasm.py` gelesen:
 *
 *     szene = *0x8c20cc60;
 *     if (szene[0x28]) FUN_8c04b9f8();
 *     *0x8c238860 += 1;                     // Bildzaehler
 *     FUN_8c04b51a();                       // der Spurschritt
 *     if (*0x8c20ccd0) {                    // installierter Abbruchhaken
 *         sekunden = (float)szene[4] / (float)*0x8c20cc74;   // fps: 30 bzw. 25
 *         if ((*0x8c20ccd0)(sekunden)) abbruch = 1;
 *     } else if (FUN_8c08d910(*0x8c20cd44, 6)) abbruch = 1;  // Taste 6
 *
 * `FUN_8c04b51a` laeuft ueber `szene[0x24]` Spuren, verzweigt auf die
 * Spurart (`cmp/eq #0/#2/#4/#6/#8` -- genau die CTCH/CTCA/CTST/CTFX/CTRT-Werte
 * aus `acm_loader.h`), haengelt sich an der `next`-Kette der Schluesselbilder
 * entlang, vergleicht deren Zeitstempel per `cmp/ge` gegen den Bildzaehler und
 * verzweigt dann auf die Bildart (`cmp/eq #1/#3/#5/#7/#9`). Fuer `CHCK`
 * uebergibt es `schluessel+0x1c` -- die Positionsangabe -- an
 * `FUN_8c0ff994(0x8c2e1a14, ...)`.
 *
 * Nachgebaut sind daraus: der Bildzaehler, das Ende bei `length_frames`, das
 * Setzen der `CHCK`-Position und das Starten des `CACK`-Kamerapfades. Ton und
 * Effektlisten werden gezaehlt, aber nicht ausgefuehrt -- dafuer fehlen die
 * Untersysteme.
 */

/* Startet die Szene mit der Kennung aus `API[430]`. 0 = laeuft. */
int  acm_play_start(int handle);
void acm_play_stop(void);
/* (1740) FUN_8c04b1a6: *0x8c20ccd0, called once per scene frame with the scene's
 * seconds; returning 0 ends the scene at once.  While set, START does not skip. */
void acm_play_set_hook(int (*fn)(float sec));
int  acm_play_active(void);
/* (1699) 1 while the running scene asks for the cinematic bars (header +0x28) */
int  acm_play_letterbox(void);
/* (1106) 1 when object `slot` is an actor of the running scene */
int  acm_play_is_actor(int slot);
/* (1697) hip height of a figure posed by the running scene = HGT_(frame) + *b */
struct GameObject;
int  acm_actor_hip_base(const struct GameObject *o, float *b);


/* Einmal je Bild aufrufen. Der Bildzaehler laeuft mit 30 Hz, wie der
 * `_DAT_8c20cc74` der Konsole auf NTSC (siehe todo (440)). */
void acm_play_tick(float dt);

int  acm_play_frame(void);

/* (460) Einen Namen auf `STREAMS/<name>.ADP` aufloesen -- dieselbe Aufloesung,
 * die der Tonruf einer Cutscene benutzt: die Dateien liegen LOSE neben
 * `AHFDATA/`, nicht im Archiv, weil die Konsole `ADXT_StartFname` ruft.
 * Herausgezogen, weil `API[359]` (`play_stream`) denselben Weg braucht.
 * 1 = gefunden, `out` traegt dann den Pfad. */
int  acm_find_stream_path(const char *cue, char *out, size_t out_sz);
#endif
