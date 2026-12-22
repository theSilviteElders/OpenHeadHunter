#ifndef HH_SAVE_GAME_H
#define HH_SAVE_GAME_H
#include <stddef.h>

#include <stdint.h>

/* (678) The saved game.  The DC writes VMU files "H_HUNTER_%03d" (slot
 * save FUN_8c1178c0 -> FUN_8c117cd0 -> buSaveFile) whose 0x2c68-byte body
 * FUN_8c09c5ec gathers:
 *
 *      +0x00  active character (_DAT_8c2e1a3c: 0 Jack, 1 Angela)
 *      +0x04  "%02d/%02d/%d %02d:%02d" from the RTC (FUN_8c1181fe)
 *      +0x15  location caption (0x8c24766c, API[237]'s line) + " V%d" on
 *             New Game Plus (_DAT_8c238738)
 *      +0x48  disc (FUN_8c09ec68)
 *      +0x4c  current scene name (0x8c24d444, 0x32 bytes)
 *      +0x80  the checkpoint block (FUN_8c0dceb4, 0x2be4: HP, entry
 *             transform, the condition-flag banks, the numbered bytes,
 *             the inventory banks, ammo pool, weapon records ...)
 *      +0x2c64 New Game Plus counter
 *
 * The first 0x4c bytes double as the directory record the slot list
 * FUN_8c09c714 shows ("Player", "Date/time", "Disc", "Location").  The
 * list is the files present, in slot order (0x8c30e9bc[i] -> record).
 *
 * Port: one file per slot, "saves/H_HUNTER_%03d.sav" next to the binary,
 * holding the same header and this port's own state sections (flags,
 * numbered bytes, inventory, entry transform).  Loading restores the
 * state and stages the level change to the saved scene with the saved
 * position, exactly what FUN_8c0dcb04's "reload the scene" path does. */

#define SAVE_SLOTS 8

typedef struct {
    int  valid;
    int  character;         /* 0 Jack, 1 Angela */
    char stamp[24];         /* "dd/mm/yyyy hh:mm" */
    char caption[52];       /* the location line */
    int  disc;
    char scene[52];         /* archive base name, e.g. "S22_GS" */
    int  ngplus;
} SaveHeader;

/* (963) 0x8c238738 "NUMBER OF GAMES CLEARED", der New-Game-Plus-Zaehler.
 * Erhoeht nur das Endbild-Menue (Handler 0x8c072420, 0x8c072e9c, ueber
 * API[603] -- einzige Aufrufstelle in einem cd2-Skript) und Debugmenue-
 * Eintrag 27; genullt beim Spielstart (0x8c0eda56, 0x8c0f01fe).  Der
 * Spielstand traegt ihn bei +0x2c64 (FUN_8c09c5ec schreibt, FUN_8c09c6c2
 * liest).  Er skaliert .PPF Tag 4 (+0.15 N), Tag 10 (-5 N) und das
 * Raum-Budget (+2 N).  HH_NGPLUS=<n> setzt den Startwert (Pruefstand). */
int  save_game_ngplus(void);
void save_game_set_ngplus(int n);

/* (1672) 0x8c15174c, die Disc, mit der ein Spielstand fortgesetzt wird
 * (FUN_8c09c5ec schreibt sie nach Satz +0x48).  ROM-Schreiber: die
 * Erkennung beim Start FUN_8c09ebc4 (eingelegte Disc), das Disc-Ende
 * API[596] (2), das Endbild-Menue FUN_8c072420 (1 fuer den NG+-Stand).
 * Port: 1 bei Neues Spiel, 2 am Disc-Ende, beim Laden der Wert der Datei. */
int  save_game_disc(void);
void save_game_set_disc(int disc);

void save_game_scene_name(char *out, size_t cap);    /* "AHFDATA_S22_GS.AHF" -> "S22_GS" */
int  game_level_exists(const char *name);             /* game_main.c */
int  save_game_write(int slot);                      /* FUN_8c1178c0 */
int  save_game_header(int slot, SaveHeader *h);      /* the directory record */
int  save_game_count(void);                          /* FUN_8c09c47c(1) */
int  save_game_slot_of(int i);                       /* i-th file's slot, in slot order */
int  save_game_load(int slot);                       /* restore + stage the level change */
/* (1797) Disc of the save the last save_game_load() refused because its
 * level is missing (FUN_8c0eea20: "Load from Disc 1/2"), else 0. */
int  save_game_refused_disc(void);
int  save_game_delete(int slot);

/* FUN_8c09c714(x, y, dx, colour, editable): the four headers at y, the
 * files at y + 20 + 20 i; `cursor` = which file (or the "Empty Slot" row
 * when editable and there is room), -1 for none. */
void save_game_draw_list(int x, int y, int dx, uint32_t colour, int editable, int cursor);

/* (683) The system file "H_HUNTER_SYS" (FUN_8c1179ac / FUN_8c117bd8), whose
 * body FUN_8c09c4c0 builds at 0x8c24d3e8 and FUN_8c09c574 unpacks:
 *
 *      +0x00  two floats: the display centre (DAT_8c147b64/68, the SCREEN
 *             POSITION adjustment of FUN_8c018d80 -> kmAdjustDisplayCenter)
 *      +0x08  16 bytes: the all-time licence records (byte 0x8c30f3a3+2n of
 *             the licence whose run last beat them, DAT_8c152704; loaded
 *             into the s16 table 0x8c1526e4 from the title's VR menu)
 *      +0x18  8 u32 DAT_8c152708 -- written only by the load and by a
 *             max() against a copy of themselves (0x8c2369d8), no other
 *             writer in the ROM: always zero, a leftover.
 *
 * Port: "saves/H_HUNTER_SYS.sav" with the same 0x38-byte body behind a
 * magic; only the 16 record bytes carry anything here. */
int  save_game_sys_read(unsigned char rec[16]);    /* 1 when the file was there */
int  save_game_sys_write(const unsigned char rec[16]);

#endif /* HH_SAVE_GAME_H */
