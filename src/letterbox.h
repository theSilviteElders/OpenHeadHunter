#ifndef HH_LETTERBOX_H
#define HH_LETTERBOX_H

/* letterbox.c -- the cinematic bars, API[580] (todo.md 629).
 *
 * Ground truth: FUN_8c02a35c pops one int into DAT_8c14a230. Two readers:
 *   FUN_8c04dc12 (per frame)  if (DAT_8c14a230) FUN_8c04b9f8();
 *   FUN_8c04ddb4 (per frame)  the HUD/gadget-wheel tick runs only while
 *                             the flag is 0 (and a debug bit is set).
 * FUN_8c04b9f8 draws two 640-wide quads through the 2D quad drawer
 * (*0x8c1899f4) at alpha 0xfe: one 100 high at y = 0 and one from y = 376
 * to 480 -- letterbox bars, 100 px top and 104 px bottom of a 640x480
 * frame. The same routine runs for an .ACM scene whose header flag +0x28
 * is set (acm_play.h), which is not yet mirrored here.
 *
 * The corpus is all 0/1 (17x off, 12x on) from the terminal set-piece
 * levels (Gas Station, HQ, Mall Sewer, Bank). The flag is never cleared by
 * the level reset in the ROM either; it is left to the scripts, which do
 * clear it. */

void letterbox_set(int on);
int  letterbox_on(void);
void letterbox_init(void);   /* registers the overlay hook, idempotent */

#endif /* HH_LETTERBOX_H */
