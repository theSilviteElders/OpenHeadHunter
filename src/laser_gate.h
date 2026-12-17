#ifndef HH_LASER_GATE_H
#define HH_LASER_GATE_H
/* (1748) The laser gates of SXX_LAB_UGROUND -- API[53], FUN_8c092ba0; tick
 * FUN_8c092916, reset FUN_8c09290c.
 *
 * A gate is a beam object and its two ends (empty models that swing on
 * their own looping clips).  Every logic tick: FUN_8c046e96(_dec, A, B,
 * mode 3, mask 0x1000); is the first thing on the line Jack or an enemy,
 * the foot of his plumb line on the beam (FUN_8c097a0c; only while the beam
 * is level, |dy| < 50), at his own height, becomes the centre of
 * FUN_8c06ffbc(beam, ., 50, 50): 20 damage to Jack, 5 to an enemy.
 *
 * The beam is drawn only with the night goggles on (0x8c147b54). */
void laser_gate_add(int beam, int a, int b);
void laser_gate_tick(int ticks);
void laser_gate_reset(void);
#endif
