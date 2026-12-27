/* hero_hit.h -- (722) what happens to Jack when he is hit.
 *
 * Ground truth, hand-decoded from 1ST_READ.BIN:
 *
 *   FUN_8c10e8b6(ctx, amount, kind)  the damage primitive player_hp.h
 *   already named (FUN_8c0d8410 calls it when a projectile strikes the
 *   player).  It adds the damage to ctx+0xa8, a running total, rumbles
 *   the pad (FUN_8c1154c0, 24 / -3) and then switches on the kind:
 *
 *     0  the fixed light reaction  -- pose sequence 0
 *     1  the random light reaction -- pose sequence FUN_8c0b6cc4(0, 2),
 *        i.e. one of three; BUT when the running total ctx+0xa8 has
 *        passed 25.0 (0x8c10ea08) the kind is raised to 2 first
 *     2  the heavy reaction, 3 a further one -- both skip the pose
 *        sequence and go through FUN_8c0a79e4 / FUN_8c0cfa24 (the push
 *        away from the shot, with -1 as the distance)
 *
 *   The light reaction is a POSE SEQUENCE, not a clip: ctx+0x2dc picks a
 *   record of the 32-byte table at 0x8c1523cc (4 records: a total of 7
 *   frames, three key times such as 0/2/4 and three pose slots), the
 *   sequencer at 0x8c10f900-0x8c10fc14 walks it with the counter
 *   ctx+0x2e8 and hands FUN_8c10fc30 two slots (ctx+0x2f0, ctx+0x2f4)
 *   and a weight (ctx+0x2ec), which lerps them over the locomotion pose
 *   with FUN_8c08ef88.  See (721) for that pose array.
 *
 * (1008) READ, the stand-in retired: the heavy kinds go to hero state 12
 * (0x8c10ec88), kind 2 with STUMBLE_FORWARD (79, hit from behind) /
 * STUMBLE_BACKWARD (80), kind 3 with EXPLOSION_BACK (78) / _FRONT (77);
 * at 0 HP the same 77/78 are the death clips.  The blast (0x8c06fcc0)
 * passes kind 3 above 30 damage, else 2.
 *
 * (1022) The light reaction is BUILT: the 4 records at 0x8c1523cc, the
 * sequencer 0x8c10f900 and the 15 % layer of FUN_8c10fc30 (0x8c110562)
 * over bones 0..14 through hero_aim_pose_bone(); the 12 HitFront/HitBack
 * .AIA poses come from HERO (swapped in once).  HH_HERO_FLINCH=0 = off,
 * HH_FLINCH_TEST=<frame>[:h] fires one, HH_FLINCH_TRACE=1 prints bone 2.
 *
 * Port: the running total and the 25-point threshold are the DC's; the
 * light reaction has no equivalent here (this port switches clips and
 * cannot lay a pose over the walk), so it only traces, while the heavy
 * one plays Jack's STUMBLE_FORWARD / STUMBLE_BACKWARD by the direction
 * the shot came from -- a stand-in, and the only invented part. */
#ifndef HERO_HIT_H
#define HERO_HIT_H

struct GameObject;

/* One hit.  from = where it came from (NULL = unknown), amount = the
 * damage, kind as above (1 for an ordinary shot).  Returns the kind that
 * was actually played. */
int  hero_hit_react(struct GameObject *pl, const float from[3], float amount, int kind);

/* (1021) FUN_8c10e8b6 as a whole: the HP loss (FUN_8c1125b0(ctx, -amount),
 * * 0.75 while condition flag (0xbd, 6) -- the last Extras tier -- is set;
 * 0x8c10e94e) and then the reaction above.  Every kind takes damage; the
 * blast's 30 only picks kind 3 over 2.  Returns the HP left. */
float hero_hit_damage(struct GameObject *pl, const float from[3], float amount, int kind);

/* (977) API[265] / DAT_8c15211c: nonzero = every hit is the heavy kind 2
 * (FUN_8c10e8b6 0x8c10e8ca, before the 25-point threshold).  Only
 * S01_04_MOVIE sets it (1 for one scripted stretch, 0 around it). */
void hero_hit_force_heavy(int on);

/* Per frame: gives the clip that was running before back. */
void hero_hit_tick(struct GameObject *pl, float dt);

/* (1022) the light reaction for hero_aim_pose.c: the two pose slots
 * (0 = none, 10..21), the weight between them and the envelope ctx+0x2e4.
 * Returns 1 while it shows. */
int         hero_hit_pose_state(int *a, int *b, float *w, float *env);
const char *hero_hit_pose_name(int slot);
/* (1029) append .AIA poses from HERO.AHF to Jack (swaps the archive once) */
int         hero_poses_from_hero(struct GameObject *pl, const char *const *names, int n);

/* The running total ctx+0xa8, and the level reset. */
float hero_hit_total(void);
void  hero_hit_reset(void);
/* (1862) 0x8c10ec28..0x8c10ec6e: a HIT that empties the health does not play DIE
 * but EXPLOSION_FRONT / _BACK (77 / 78, by the side it came from), with the
 * way and the turn of the heavy hit.  Starts it; 0 = he did not die by a hit. */
int   hero_hit_death(struct GameObject *pl);
void  hero_hit_death_end(void);
/* (1752) ctx+0x188 != 0 and ctx+0x194 == 77 / 78: a blast has thrown him down */
int   hero_hit_knocked_down(const struct GameObject *pl);
/* (1926) hero state 12 runs: EXPLOSION_* / STUMBLE_* own him -- no steering, no gait clip */
int   hero_hit_owns(const struct GameObject *pl);
/* (1929) may a fall begin now?  0 = the reaction has him (state 12); in its first
 * four ticks, while it fades in, he is still in state 0 and the fall wins
 * (0x8c107482).  _give_way() ends the reaction for it. */
int   hero_hit_running(void);                          /* a heavy reaction has time left */
int   hero_hit_lets_fall(const struct GameObject *pl);
void  hero_hit_give_way(struct GameObject *pl);
int   hero_hit_lost(const struct GameObject *pl);      /* its time still runs, but another clip took over */

#endif
