/* (1726) THE FIGHT AGAINST ADAM1 (SXX_LAB_BOSSROOM, disc 2) -- the gas pipes.
 *
 * API[581](mode, arg, sound, 0) = FUN_8c02a37c -> FUN_8c019c84:
 *   0  start: arg = the enemy.  Full HP on the boss bar; the objects
 *      GasPipe_100..103 with their places
 *   1  both valves (DYNO 4 and 5) are open: the pipes carry gas
 *   2  arg = object that was shot (event 0x1d): if it is a pipe and idle its
 *      emitter starts (2 s), with sound, fading over 70 ticks; once, if Adam
 *      stands in no zone, the hint "I must slow him down near the pipes"
 *   3  Adam is in the zone of pipe arg (event 0x1a, every frame)
 *        the pipe does not emit: remember the pipe
 *        it emits, he is not charging (urge < 2):
 *           he came in from outside -> message 0x400, he stumbles
 *           he stood there already  -> in the gas, half the damage
 *   4  he left the zone (event 0x1b)
 *   5  over (event 0x0d)
 *
 * Tick FUN_8c01a0fa: hits on him never count up (+0x4be0 = 0); every 7th tick
 * one ShotAt hit is forgiven and the pipe nearest to him becomes the only one
 * Jack can lock on to; while the remembered pipe still has particles he loses
 * 20 HP a tick (10 in the gas) of 7500, at 0 message 8 and the wounded walk.
 * His DIE clip at frame 0x80 sends event 0x1e to the level script.
 * PORT: if a wall hides Adam from Jack the ROM takes the pipe nearest to JACK
 * in front of him; here always the one nearest to Adam. */
#ifndef HH_ADAM1_PIPES_H
#define HH_ADAM1_PIPES_H

int   a1p_call(int mode, int arg, const char *sound);   /* FUN_8c019c84 */
void  a1p_tick(void);                                   /* FUN_8c01a0fa */
void  a1p_reset(void);

void  a1p_shot_at(void);              /* goal 34 */
void  a1p_primary(int on);            /* _DAT_8c189cdc */
int   a1p_in_gas(void);               /* _DAT_8c189d04 */
float a1p_urge(float want);           /* FUN_8c019598's step; 0 = read, < 0 = back to 1 */
void  a1p_wounded(void);
void  a1p_dead(void);
void  a1p_voice(int slot, int n, const float at[3]);    /* group 0x33, unless that slot still speaks */

#endif
