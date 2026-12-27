#ifndef HH_HERO_MINE_H
#define HH_HERO_MINE_H

/* (950) Jack lays a mine -- hero state 2 of FUN_8c103172.
 *
 * ROM
 * ---
 * FUN_8c103172 switches on ctx+0x80 (0x8c103f04, 14 cases, table
 * 0x8c103f2c); case 2 starts at 0x8c10784c.  Per frame it plays the clip
 * ctx+0x194 (JACK.AAD's CROUCH_ADAPT_MINE) and:
 *   clip frame 18 (0.5 + 18 * G_8c147b38): FUN_8c0d6462(cache G_8c2400a0,
 *     slot 2, ctx+0x50, gain 0.7, 0, 2000) -- the placing sound;
 *   clip frame 31 (0x8c107990): the hand point (-24.64, -37.32, -39.61)
 *     through the hero object's matrix (FUN_8c0a78a2 + FUN_8c09b2e8),
 *     FUN_8c077d9c on it, then FUN_8c09d238 -- the mine pool's LAY
 *     (mine_pool_lay), whose caller mine_pool.h had not found; then
 *     FUN_8c0ffe74 (the weapon row), and item 91 is counted (FUN_8c08f608)
 *     and spent (FUN_8c08f460).
 *
 * PORT
 * ----
 * The port has no hero state machine: fire with weapon 9 starts the clip
 * and stops locomotion until it ends.  The mine goes 40 units in front of
 * the feet (the matrix offset is in the DC's model space, untranscribed),
 * one of the weapon's item is removed.  The sound's name behind cache
 * slot 2 is not read -- silent.  HH_HERO_MINE=0 = the old "nothing".
 */

struct GameObject;

/* Call every hero frame with the fire edge; returns 1 while Jack is
 * busy laying (the caller skips its own fire path then). */
int  hero_mine_tick(struct GameObject *jack, int pressed, float dt);
void hero_mine_reset(void);
int  hero_mine_busy(void);       /* (1927) the laying clip runs */
void hero_mine_abort(void);

#endif
