/* hero_trace.c -- siehe hero_trace.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "hero_trace.h"
#include "object.h"

#define JUMP_UNITS 50.0f

static int   g_frame = -1;
static float g_last[3];

void hero_trace_reset(void) { g_frame = -1; }

void hero_trace_tick(const GameObject *hero, int sim)
{
    static int on = -1;
    if (on < 0) on = getenv("HH_LOCO_TRACE") ? 1 : 0;
    if (!on || !hero || !sim) return;

    g_frame++;
    float jump = 0.0f;
    if (g_frame > 0) {
        float dx = hero->pos[0] - g_last[0];
        float dy = hero->pos[1] - g_last[1];
        float dz = hero->pos[2] - g_last[2];
        jump = sqrtf(dx * dx + dy * dy + dz * dz);
    }
    static int clip = -2;                       /* (1950) every change of his clip too */
    int changed = hero->anim_clip != clip;
    clip = hero->anim_clip;
    if ((g_frame % 60) == 0 || jump > JUMP_UNITS || changed)
        fprintf(stderr, "[loco] Bild %4d: Held (%.0f, %.0f, %.0f) d=(%.0f, %.0f, %.0f)%s Clip %d\n",
                g_frame, hero->pos[0], hero->pos[1], hero->pos[2],
                g_frame > 0 ? hero->pos[0] - g_last[0] : 0.0f,
                g_frame > 0 ? hero->pos[1] - g_last[1] : 0.0f,
                g_frame > 0 ? hero->pos[2] - g_last[2] : 0.0f,
                jump > JUMP_UNITS ? " SPRUNG" : "", hero->anim_clip);
    g_last[0] = hero->pos[0]; g_last[1] = hero->pos[1]; g_last[2] = hero->pos[2];
}
