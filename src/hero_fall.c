/* hero_fall.c -- see hero_fall.h; the numbers are todo.md (1072)'s. */
#include <stdio.h>
#include <stdlib.h>
#include "hero_fall.h"
#include "object.h"
#include "positional_audio.h"

static int old_arm(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HERO_GRAVITY_OLD"); old = (e && e[0] == '1'); }
    return old;
}

float hero_fall_gravity(void)
{
    /* 0x8c10a2c6: ctx+0xc8 += 2 per frame, y -= ctx+0xc8 per frame:
     * 2 * 30 * 30 = 1800 units/s^2 */
    return old_arm() ? 1000.0f : 1800.0f;
}

void hero_fall_landed(const struct GameObject *o)
{
    if (old_arm() || !o) return;
    /* 0x8c10a334: FUN_8c0d686c(G_8c2400e4, slot 0, 0.0, 0.28) */
    int h = pos_audio_emitter_start("WalkSounds\\Jack\\JackFootsJumpWater1", o->pos[0], o->pos[1], o->pos[2],
                                    0.0f, 1000.0f, 0.28f, 0, 1);
    if (getenv("HH_HERO_FALL_TRACE"))
        fprintf(stderr, "[fall] gelandet bei (%.0f, %.0f, %.0f), Landeklang %s\n", o->pos[0], o->pos[1], o->pos[2],
                h >= 0 ? "spielt" : "nicht im Archiv");
}
