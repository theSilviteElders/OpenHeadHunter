#ifndef HH_END_CREDITS_H
#define HH_END_CREDITS_H

/* (1763) The end of the game: API[603], called once, by GAMEEND.ASB on disc 2.
 *
 * FUN_8c07209c loads "menu\end_picture" and LOCALE\Credits.txt and hooks
 * FUN_8c072420 into game mode 0x16 (flags 0x203).  Each tick (30 a second)
 * that draws the picture (FUN_8c0c57ec at z 1.2), a window {x, y, w, h} as a
 * 2-pixel black frame and a fill of 0x05121f, then by state (+0x30):
 *
 *  0  the roll: 20 ticks a line (21 from the second on), the line height is
 *     Font_Small's, the text enters at the bottom (26 lines of lead, +0x0c);
 *     y = (n + lead) * h - scroll - 30, centred on 320.  A line after an
 *     empty one is a heading: Font_ESTILE, the others FONT_MENU.  The window
 *     is the whole screen, opacity 230.
 *  1  the statistics: in 30 ticks the window shrinks to (20, 100, 600, 200)
 *     and its opacity goes to 128; from 90 % on the text fades in, 30 ticks.
 *     Title row 161; rows 136..139 right-aligned at 460, the values 0xff6000
 *     at 470.  Row 125 (special award) when all 16 licence records are set or
 *     flag (189,8) already was.  START goes on.
 *  2  0x8c238738 + 1 (New Game Plus), the entrance of S05_LAB, all flags
 *     cleared (189,8 = the award), NEWGAME.ASB's equipment, and the menu's
 *     SAVE page as at the end of disc 1 (FUN_8c083534).  After the save the
 *     DC returns to "MainMenu": the new game starts from that save.
 *
 * HH_END_CREDITS=0 = old (nothing), HH_END_CREDITS_AT=<line> starts the roll
 * there, HH_END_CREDITS_START=<s> presses START that long after state 1. */
void end_credits_open(void);
void end_credits_tick(float dt);
void end_credits_close(void);                      /* level teardown */
int  end_credits_active(void);
#endif
