#ifndef HH_REDFIGHT_H
#define HH_REDFIGHT_H
/* (1740) The knife fight with Hank Redwood in SXX_LAB_SEWER, API[582]/[583].
 *
 * ROM
 * ---
 * API[582] = FUN_8c02a3cc -> FUN_8c0c2cb8: load the scenes Lab_RedFight,
 *   Lab_RedFightDie, Lab_RedFightWin and the four button models of
 *   Interface\Redwood.
 * API[583] = FUN_8c02a3e0 -> FUN_8c0c333a, blocking: play Lab_RedFight with the
 *   frame hook FUN_8c0c2e70 (FUN_8c04b1a6 sets *0x8c20ccd0, the scene body
 *   FUN_8c04bb68 calls it with the scene's seconds; 0 = stop at once; while a
 *   hook is set START does not skip).  Lost -> three sounds, Lab_RedFightDie
 *   with the hook FUN_8c0c32d0 (hero yaw = pi every frame), returns 0 and the
 *   script calls the game over.  Otherwise Lab_RedFightWin, returns 1.
 *
 * FUN_8c0c2e70(t), tables 0x8c13e6e0..0x8c13e738:
 *   window  start    end      button      shot (from Redwood's gun) at
 *     0      8.333    9.100   4 = left     9.233
 *     1      9.667   10.433   5 = right   10.500
 *     2     10.667   11.433   3 = L       11.433
 *     3     11.667   12.433   6 = A        none
 *   Inside a window its model is drawn in the middle of the screen, alpha
 *   sin(25 * clock) * 100 + 100.  The last button seen (pad 1 / 7 / 8 > 0.5,
 *   2 pressed -- in that order, the later one wins) is kept; in the first
 *   frame after a window it must be the window's button, else the fight is
 *   lost.  It is only forgotten by a window that was passed. */
struct asb_script;
void redfight_load(void);                    /* API[582] */
int  redfight_start(struct asb_script *s);   /* API[583]; 1 = running, the answer is written later */
int  redfight_blocks(struct asb_script *s);
void redfight_tick(void);                    /* once per frame, after acm_play_tick() */
void redfight_draw(void);                    /* the button model */
void redfight_reset(void);                   /* level change */
#endif
