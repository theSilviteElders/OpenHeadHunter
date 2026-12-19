/* spider_view.h -- (1783) steering one of Ramirez's spiders in the Bank.
 *
 * Using a stunned spider (event 6, DSO_SPIDER -> API[541], FUN_8c0b6876) sets
 * mode 29.  While the tracked spider is in state 10, FUN_8c0b65d0 reads the
 * pad per logic tick: stick left/right turns it, A sends it off at 600 units/s
 * and a second A makes it jump (state 11).  The picture is what the spider
 * sees: eye = its position, 110 degrees across.  FUN_8c0b6b34 draws the frame
 * Spider_Interface with "Move" and "Jump" (STRING_COLLECTION 147/148). */
#ifndef HH_SPIDER_VIEW_H
#define HH_SPIDER_VIEW_H

void spider_view_init(void);             /* hooks the HUD, harmless to repeat */
int  spider_view_active(void);           /* mode 29 and a tracked spider */
/* Per drawn frame: stick -1..1 (right positive) and A held. */
void spider_view_input(float steer, int a_down);
/* Per drawn frame: the eye and the yaw, smoothed between two logic ticks. */
int  spider_view_camera(float dt, float eye[3], float *yaw);
#define SPIDER_VIEW_FOV_H 1.9198622f     /* 2 * 0.95993 (0x8c0b6988) */

#endif
