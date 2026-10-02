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

/* (810) the enemies a cutscene holds -- see enemy_freeze.h */
#define HOLD_MAX 32
static int s_held[HOLD_MAX], s_held_n;

void enemy_scene_hold(int obj, int on)
{
    for (int i = 0; i < s_held_n; i++)
        if (s_held[i] == obj) {
            if (!on) s_held[i] = s_held[--s_held_n];
            return;
        }
    if (on && obj >= 0 && s_held_n < HOLD_MAX) s_held[s_held_n++] = obj;
}

int enemy_scene_held(int obj)
{
    for (int i = 0; i < s_held_n; i++) if (s_held[i] == obj) return 1;
    return 0;
}

void enemy_scene_release_all(void) { s_held_n = 0; }
