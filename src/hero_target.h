#ifndef HH_HERO_TARGET_H
#define HH_HERO_TARGET_H

/* (789) The hero's target selection -- what he aims at, read from the ROM
 * instead of the cone heuristic player_fire.c used to carry.
 *
 * THE CANDIDATES are the perception-target records of API[330] (the
 * registry FUN_8c0e6084 fills) whose audience has bit 1 -- the PLAYER's
 * list at ctx+0x26c (FUN_8c0e5fde dispatches bit 1 there, bit 2 to every
 * AI record).  Who registers, counted in the code, not guessed:
 *   class 1  every enemy, from its constructor FUN_8c0571f4
 *            (fr4 = 40.0 height, fr5 = 1.0 weight, audience 1)
 *   class 2  scripted props (S22_GS: the fuel pumps, the bikes)
 *   class 3  the sewer rats, FUN_8c0b7194
 *   class 4  scripted small targets (S22_GS: the eight X-must cans of the
 *            "target practise" in the opening)
 *   class 0  FUN_8c0caa44, audience 2 -- never the player's
 *
 * THE SCORE, FUN_8c10dad4 (disassembly, 0x8c10dad4..0x8c10e0a2), per entry:
 *   0 when the record is disabled or its object invisible (obj+3), when the
 *   hero's weapon (ctx+0x1ac) is 7, 8 or 9, or when the current target's
 *   enemy is in state 22;
 *   E = ctx+0x50 + (0, 80, 0) (ctx+0x16c and yaw ctx+0x160 while peeking
 *   round a corner -- not in the port), T = the object's position +
 *   (0, rec+0x14, 0);  (p, y) = look_at(E, T), p negated, y - body yaw + pi,
 *   wrapped;  d2 = |E - T|^2;
 *   0 outside |p| <= 35 deg (0.6108653), |y| <= 45 deg (0.7853982),
 *   d2 < 6000^2 and d2 < (far clip - 1000)^2;
 *   score = (1 - |y in degrees| / 45) * 100 -- or, on the frame the hero
 *   starts to run (run factor ctx+0xfc > 0.1, last frame's ctx+0x100 not)
 *   with no wall side and no peek, (1 - min(1, sqrt(d2) * 0.0005)) * 50;
 *   0 if the world blocks E -> T (FUN_8c0470da, mode 2) at anything but
 *   the target;  += rec+0x0c (0 from the constructor);  clamped 0..100;
 *   0 for classes 3/4 while the global alert (_DAT_8c235594) is 2 or 3.
 * THE CHAIN, ctx+0x264 the mode: 0 keeps every scored entry lockable, 1
 *   only class 1 (and class 2 while the head is class 1) -- FUN_8c0e630c
 *   adds, FUN_8c0e63e6 removes.  Mode (FUN_8c10e0c0's head): at a wall 0
 *   becomes 1; the run starting (prev <= 0.1 < now) makes 1; the run
 *   ending (prev > 0.1 >= now) makes 0.
 * THE LOCK, FUN_8c0e6232: the entry with the highest score wins.
 *
 * Not built, named: the cycle order (FUN_8c0e6494/FUN_8c0e6524 -- the X
 * button walks the chain, ctx+0x298), mode 2 (ctx+0x238/ctx+0x268, a held
 * counter), the peek eye, and the weapon types (the port has the pistol
 * only).  HH_TARGET_TRACE=1 prints the scores, HH_HERO_TARGET=0 brings the
 * old cone back. */

struct GameObject;

/* Once a frame, after the run factor stepped.  Returns the locked
 * object's slot, or -1. */
int  hero_target_tick(const struct GameObject *hero, float dt);
int  hero_target_locked(void);          /* objman slot or -1 */
int  hero_target_locked_class(void);    /* the record's class, -1 */
float hero_target_aim_height(void);     /* rec+0x14 of the locked record */
int  hero_target_mode(void);            /* ctx+0x264 */
void hero_target_reset(void);
int  hero_target_enabled(void);

#endif
