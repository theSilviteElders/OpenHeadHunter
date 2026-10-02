/* hero_gear.h -- (818) Jack's two pairs of glasses.
 *
 * Ground truth, from the opcodes:
 *   THE HERO TICK (FUN_8c103168, 0x8c1031ba..0x8c10330e) sets them EVERY
 *   frame: All_Shades to 255 if ctx+0x424 else 0; and, for Jack only
 *   (ctx+0x28 == 0), Goggles + Goggles_Head to 255 and All_Head to 0 while
 *   DAT_8c147b54 is set, the other way round while it is not
 *   (FUN_8c0ffe74 on the surface FUN_8c0ca38c finds by name).
 *   ctx+0x424 -- the SHADES: written only by the item callback FUN_8c0902ae
 *     (item 90 in the use table 0x8c150d7c), which toggles it; 0 at boot,
 *     never reset (find_writers: 2 stores, both there).
 *   DAT_8c147b54 -- the night GOGGLES: API[552] FUN_8c029c34 stores its
 *     argument in _DAT_8c2444a8 and, unless the mode is 2 (the pause menu),
 *     in the flag too; the item callback FUN_8c090262 (item 50) clears it
 *     and broadcasts event 0x11 (item used) with (0, 50) to every script
 *     (FUN_8c0dc7e4(-4, 17, 0, 50)); the level reset FUN_8c094e6c clears it;
 *     the pause menu saves/clears it on opening (FUN_8c08a434) and puts it
 *     back on closing (FUN_8c08a948) -- (819).
 *   Both callbacks also clear DAT_8c151490 (not ported). */
#ifndef HERO_GEAR_H
#define HERO_GEAR_H

struct GameObject;

void hero_gear_tick(struct GameObject *hero);     /* the per-frame surfaces */
void hero_gear_use_shades(void);                  /* FUN_8c0902ae */
void hero_gear_use_goggles(void);                 /* FUN_8c090262 */
void hero_gear_set_goggles(int on, int mode);     /* API[552] */
void hero_gear_level_reset(void);                 /* FUN_8c094e6c */
void hero_gear_pause_open(void);                  /* (819) FUN_8c08a434 */
void hero_gear_pause_close(void);                 /* (819) FUN_8c08a948 */
int  hero_gear_shades(void);
int  hero_gear_goggles(void);
int  hero_gear_goggles_set(void);             /* (836) _DAT_8c2444a8, what the pause menu saved */
void hero_gear_selftest(void);                    /* HH_GEAR_TEST=1 */

#endif
