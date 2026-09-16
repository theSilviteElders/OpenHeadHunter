#ifndef HH_SAVE_GAME_H
#define HH_SAVE_GAME_H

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

int  save_game_write(int slot);                      /* FUN_8c1178c0 */
int  save_game_header(int slot, SaveHeader *h);      /* the directory record */
int  save_game_count(void);                          /* FUN_8c09c47c(1) */
int  save_game_slot_of(int i);                       /* i-th file's slot, in slot order */
int  save_game_load(int slot);                       /* restore + stage the level change */
int  save_game_delete(int slot);

/* FUN_8c09c714(x, y, dx, colour, editable): the four headers at y, the
 * files at y + 20 + 20 i; `cursor` = which file (or the "Empty Slot" row
 * when editable and there is room), -1 for none. */
void save_game_draw_list(int x, int y, int dx, uint32_t colour, int editable, int cursor);

#endif /* HH_SAVE_GAME_H */
