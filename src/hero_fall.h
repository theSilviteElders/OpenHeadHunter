/* hero_fall.h -- (1072) the hero's fall: its gravity and its landing.
 *
 * Ground truth, the hero tick 0x8c10a204..0x8c10a338: with the ground more
 * than 20 below him (and not in state 11) ctx+0xc4 = 1, ctx+0xc8 = 0; each
 * frame then ctx+0xc8 += 2 * G_8c147b44 and his y -= ctx+0xc8 -- 2 units
 * per 30-Hz frame squared, 1800 units/s^2; on reaching the ground (the
 * GBSP probe FUN_8c0791f2) ctx+0xc4 = 0, ctx+0x184 = -0.34 and
 * FUN_8c0d686c(G_8c2400e4, 0, 0, 0.28) -- slot 0 of sound group 0x18,
 * JackFootsJumpWater1, which FUN_8c0741b8 fills only in the water section
 * (0x8c075234): the landing is heard only where that bank exists (the three
 * sewer archives ship the sample).  The port keeps its own 50-unit step
 * threshold (its stairs are _col steps of ~36; the DC's are GBSP ramps). */
#ifndef HERO_FALL_H
#define HERO_FALL_H

struct GameObject;

/* Gravity for the hero in units/s^2 (the DC's 1800; HH_HERO_GRAVITY_OLD=1
 * returns the port's former 1000). */
float hero_fall_gravity(void);
/* (1855) hero state 11 (0x8c107482, 0x8c1097ec..0x8c10995e): while he falls
 * (ctx+0xc4) clip 42 FALL comes in by 0.1 a tick and runs to frame 10; he keeps the
 * way of the last tick on the ground (ctx+0xcc/+0xd0, * 0.99 a tick) and cannot
 * steer.  Landing with the clip fully in: frames 11 .. count - 5, standing;
 * before that (under ten ticks) it just fades out.
 * Every hero tick, before the walk.  1 = he falls or lands, no walking.
 * HH_HERO_FALL_POSE=0 = alt (steerable, no pose). */
int   hero_fall_tick(struct GameObject *hero, float dt);

/* Call when the hero lands after a fall. */
void  hero_fall_landed(const struct GameObject *hero);

#endif
