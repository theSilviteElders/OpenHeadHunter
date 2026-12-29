/* video_mode.h -- `DAT_8c149f5c`, die 60-Hz-Flagge (todo.md 522).
 *
 * GRUNDWAHRHEIT. `API[533]` (`FUN_8c02991c` -> `FUN_8c0cde44`) hatte in
 * diesem Port keinen einzigen Kommentar -- nach der eigenen Regel also
 * nie untersucht. Gelesen ist es der **50/60-Hz-Schalter**:
 *
 *     FUN_8c0cde44(will60):
 *         kabel = (*(u16 *)0xFF800030 >> 8) & 3;    PDTRA, Kabelerkennung
 *         if (kabel == 2 || kabel == 3) {           RGB / Composite -> TV
 *             land = FUN_8c15dedc();                Kennung aus dem Flash
 *             if (land == 0 || land == 2) DAT_8c149f5c = 1;          NTSC
 *             else {                                                 PAL
 *                 if (DAT_8c149f5c) FUN_8c159c20(122, 1, 1, 0);      50 Hz
 *                 DAT_8c149f5c = 0;
 *                 if (will60) { DAT_8c149f5c = 1;
 *                               FUN_8c159c20(56, 1, 1, 0); }         60 Hz
 *             }
 *         } else if (kabel == 0) {                  VGA
 *             DAT_8c149f5c = 1;  FUN_8c159c20(49, 1, 1, 0);
 *         }
 *
 * `0xFF800030` ist **PDTRA**, das Port-Data-Register des SH-4, und die
 * zwei Bits 9:8 sind die bekannte Dreamcast-Kabelerkennung (0 = VGA,
 * 2 = RGB/SCART, 3 = Composite). `FUN_8c15dedc` vergleicht ein Byte
 * gegen 49 und 50 -- die ASCII-Ziffern '1' und '2' der Landeskennung.
 * `FUN_8c159c20(modus, 1, 1, 0)` ist der Videomodus-Setzer; 122 ist
 * PAL-50, 56 ist PAL-60, 49 ist VGA.
 *
 * DAMIT IST EIN WIDERSPRUCH AUFGELOEST. `DAT_8c149f5c` wird an vielen
 * Stellen als `fps = flagge ? 60 : 50` gelesen -- der Spinnenvorrat, der
 * Projektil-Spawner, die Scheinwerfer, `API[539]`s Timer. `api_535`s
 * Kommentar nennt dieselbe Adresse dagegen "the confirmed 'cutscene
 * playing' flag". Das war falsch: die einzige Funktion, die sie
 * SCHREIBT, ist die hier, und sie schreibt eine Bildwiederholrate.
 *
 * > Ein Global, das zwei Namen hat, hat einen falschen. Welcher, sagt
 * > sein SCHREIBER -- nicht die Zahl der Leser.
 *
 * WAS DIESER PORT DARAUS MACHT. Er laeuft nicht auf einem Dreamcast, hat
 * kein PDTRA und keine Landeskennung; die Vorgabe ist deshalb 60 Hz --
 * derselbe Wert, den jede `(60 >> 1)`-Stelle im Port bisher fest
 * verdrahtet hatte. `API[533]` schaltet die Flagge jetzt wirklich um, und
 * die Tickrate wird von hier gelesen statt gedoppelt.
 */
#ifndef HH_VIDEO_MODE_H
#define HH_VIDEO_MODE_H

/* 1 = 60 Hz (NTSC/VGA/PAL-60), 0 = 50 Hz. Vorgabe 1. */
int  video_60hz(void);

/* `API[533]`. Auf dem DC entscheidet zusaetzlich das Kabel und die
 * Landeskennung; hier gilt der Wunsch unmittelbar, weil es weder das eine
 * noch das andere gibt -- die Abweichung steht hier, nicht im Aufrufer. */
void video_set_60hz(int on);

/* `(fps >> 1)` -- der Takt, mit dem die Spiellogik laeuft: 30 oder 25.
 * Genau diese Rechnung steht im ROM an jeder Zeitgeberstelle. */
static inline int video_tick_rate(void) { return video_60hz() ? 30 : 25; }

/* (1963) G_8c147b38: 1.0 at 60 Hz, 25/30 at 50 Hz (0.833 read live, S22_GS).
 * The ROM turns a length n written for 60 Hz into ticks with trunc(0.5 + n * G),
 * so that it lasts as long at 50 Hz.  Only for counters that step once a tick
 * (video_tick_rate()); a counter in 1/30 s takes n itself. */
static inline float video_g(void) { return video_60hz() ? 1.0f : 25.0f / 30.0f; }
/* (1984) steps the ROM takes raw once a tick (no dt, no G): 25 a second at
 * 50 Hz.  HH_STEP30_OLD=1 = the fixed 30 a second of before. */
float video_step_rate(void);
/* (1985) the ROM's dt, 0x8c147b44: 1.0 at 60 Hz, 1.2 at 50 Hz -- what one tick
 * of an ENEMY smoothing is worth.  HH_ENEMY_DT_OLD=1 = 1.0 always. */
float video_enemy_dt(void);
static inline int video_ticks(float n) { return (int)(0.5f + n * video_g()); }
/* (1964) the hero's clip frame counters: the rate they run at and a mark in
 * them.  At 50 Hz the loader hands out the shorter 25-fps take, so both change.
 * HH_HERO_MARKS30=1 = alt (30 a second, marks unscaled). */
float video_mark_rate(void);
int   video_mark(int n);

/* ---- DAT_8c147b28, die Sekundenuhr (todo.md 529) -------------------
 *
 * `FUN_8c016df8` schreibt sie so:
 *
 *     if (_DAT_8c149f5c) {                       60 Hz
 *         DAT_8c147b30 = DAT_8c14a220 / 30;      ganze Sekunden
 *         DAT_8c147b28 = DAT_8c14a220 * (1/30);  Sekunden als float
 *     } else {                                   50 Hz
 *         DAT_8c147b30 = DAT_8c14a218 / 25;
 *         DAT_8c147b28 = DAT_8c14a218 * (1/25);
 *     }
 *
 * Also: **Bildzaehler geteilt durch `video_tick_rate()`** -- verzweigt
 * ueber dieselbe 60-Hz-Flagge, mit denselben Konstanten 30 und 25.
 * Deshalb steht die Uhr hier und nicht anderswo.
 *
 * DAS LOEST EINEN ZWEITEN WIDERSPRUCH. Dieser Port fuehrte fuer
 * `DAT_8c147b28` zwei Beschreibungen: `skillpoint_hud.c` nennt es
 * „seconds since init", `todo.md` (2026-07-23) „frame-rate-normalization
 * scalar ... consumed elsewhere for dt-scaling". Die zweite ist falsch --
 * ein Skalar waere der Faktor 1/30, nicht das Produkt. Und wieder
 * entscheidet der Schreiber, nicht die Zahl der Leser. */
void  video_clock_advance(void);   /* ein Bild weiter */
/* (882) Der Bildzaehler selbst: DC-Spielbilder (30/s bei 60 Hz), nicht
 * gezeichnete Bilder. Das ist `DAT_8c14a218`, aus dem FUN_8c0ecbb4 die freie
 * TEXA-Position nimmt. `video_frames_driven()` ist 0, solange niemand
 * video_clock_advance() ruft -- in den Werkzeugen ohne Logikschleife. */
unsigned video_frames(void);
void  video_clock_set(unsigned f);   /* (1358) Menue: gesicherten Stand zurueck */
int      video_frames_driven(void);
float video_clock(void);           /* DAT_8c147b28 -- Sekunden */
int   video_clock_seconds(void);   /* DAT_8c147b30 -- ganze Sekunden */
void  video_clock_reset(void);

/* HH_VIDEO_TEST=1 -- aus dem Levelaufbau gerufen. */
void video_mode_selftest(void);

#endif /* HH_VIDEO_MODE_H */
