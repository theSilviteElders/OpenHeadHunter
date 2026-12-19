/* safe_puzzle.h -- (1746) the hidden monitor and the code lock of
 * SXX_LAB_ZWEIBERGS (and the dial plate in SXX_LAB_CATHEDRAL).
 *
 * The code (FUN_8c0ac4e4): nine symbols 0..8 out of the generator, seeded with
 * variant * 40 + numbered flag 30; the generator's own state is put back.
 *   API[401](object, variant)  FUN_8c0ac5c0: sub-objects 1..9 of the dial plate
 *                              show the code (UVAN frame = symbol, paused)
 *   API[402]                   FUN_8c0ac664: loads the models
 *   API[403]                   FUN_8c0acb10, hook FUN_8c0accc0: the monitor.
 *                              Turns and zooms the active camera (slot 110):
 *                              pitch 1.45 - tilt, yaw pan + 2.67, focal length
 *                              280 + z * z.  Answers 1; B leaves.
 *   API[404](variant)          FUN_8c0ad0d4, hook FUN_8c0ad24c: the lock, nine
 *                              rings.  Left/right picks the ring, up/down goes
 *                              to CANCEL and back, A turns the ring by one.
 *                              1 the moment all nine fit, 0 on CANCEL or B.  The
 *                              rings stay as they were left, per variant.
 *
 * Keys: arrows / WASD, E or Enter (pad A), Backspace (pad B) leaves; on the
 * monitor E zooms out and Q zooms in (pad A / X, as on the DC).
 * HH_SAFE_PUZZLE=0 = the old stubs.  HH_SAFE_PUZZLE_AUTO=win|lose plays the
 * lock, =view looks around on the monitor and leaves. */
#ifndef SAFE_PUZZLE_H
#define SAFE_PUZZLE_H

struct asb_script;
struct GameObject;

void safe_puzzle_load(void);                                  /* API[402] */
void safe_puzzle_show_code(struct GameObject *o, int variant);/* API[401] */
/* Both return 1 when the mode opened; the caller then pushes its placeholder
 * and blocks while safe_puzzle_blocks(). */
int  safe_puzzle_monitor(struct asb_script *s);               /* API[403] */
int  safe_puzzle_lock(struct asb_script *s, int variant);     /* API[404] */
int  safe_puzzle_blocks(struct asb_script *s);
void safe_puzzle_tick(float dt);
void safe_puzzle_draw(void);
void safe_puzzle_reset(void);
#endif
