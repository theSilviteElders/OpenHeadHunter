#ifndef HH_HERO_GRENADE_H
#define HH_HERO_GRENADE_H

/* (1004) Jack throws a grenade -- hero state 9 of FUN_8c103172.
 *
 * ROM
 * ---
 * The state switch (0x8c103f04, braf base 0x8c103f1c) sends states 9 and
 * 10 to 0x8c107ea0: 9 throws a grenade (FUN_8c07734c, the pool of
 * grenade_pool.c), 10 a decoy (FUN_8c054d00, not built here).  The clip
 * ctx+0x194 is a JACK.AAD row:
 *   39 CROUCH_THROW  release at frame 26, hand (-35, 86.73, 15.7),
 *                    direction (0, 0.4, -0.5), strength 280 + 40 * frand
 *   40 THROW_SHORT   at frame 10, A still held -> becomes 41;
 *                    release at frame 20, hand (-35, 19.48, 10.15),
 *                    direction (0, 0.1, -0.5), strength 230 + 40 * frand
 *   41 THROW_LONG    release at frame 26, hand (-35, 86.73, 17.0),
 *                    direction (0, 0.1, -0.5), strength 480 + 40 * frand
 * Hand and direction go through the hero's matrix (FUN_8c09b2e8 /
 * FUN_8c09aee0); the spin is normalize(1,1,1) x 30 (0x8c108038..58).
 * Then item 7 is spent (FUN_8c08f460(7, 1), skipped while item 91 or the
 * G_8c14addc cheat), and with the weapon's item at 0 the hand changes to
 * item 2 if held, else 3 (item 12 when ctx+0x28).  The state ends 4
 * frames before the clip's last (0x8c108352).
 *
 * PORT
 * ----
 * No hero state machine: fire with weapon 7 starts the clip and holds
 * locomotion, like hero_mine.c.  The port has no crouch, so clip 39 is
 * never chosen.  Strength s is the DC impulse; one tick T gives the body
 * dv = s * T simulation units = s * 100 * T world units/s.
 * HH_HERO_GRENADE=0 = the old "nothing".
 */

struct GameObject;

int  hero_grenade_tick(struct GameObject *jack, int pressed, float dt);
void hero_grenade_reset(void);
/* (1927) hero states 9/10 own him: no steering, no gait clip over the throw.  A
 * heavy hit replaces the state (0x8c10ec92..0x8c10ed32): before the release no
 * grenade leaves the hand.  HH_THROW_OWNS_OLD=1 = alt (grenade and mine). */
int  hero_grenade_busy(void);
void hero_grenade_abort(void);

#endif
