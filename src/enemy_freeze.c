/* (772) DAT_8c14b0e8 / DAT_8c14b0e4 -- see enemy_freeze.h. */
#include "enemy_freeze.h"

static int s_frames;     /* DAT_8c14b0e8 */
static int s_latched;    /* DAT_8c14b0e4 */

void enemy_freeze_set(int frames) { s_frames = (frames == -1) ? 99999999 : frames; }
void enemy_freeze_clear(void)     { s_frames = 0; }
int  enemy_freeze_frames(void)    { return s_frames; }

int enemy_freeze_step(int *edge)
{
    int e = 0;
    if (s_frames < 1) {
        if (s_latched) { s_latched = 0; e = -1; }
    } else {
        if (!s_latched) { s_latched = 1; e = 1; }
        s_frames--;
    }
    if (edge) *edge = e;
    return s_latched;
}
