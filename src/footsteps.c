/* (658) Jack's footsteps -- see footsteps.h. */
#include "footsteps.h"
#include "positional_audio.h"
#include "ahf_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOOTSTEP_STRIDE 150.0f     /* port value: ~3.3 steps/s at the 500 u/s run */

static float s_walked;
static int   s_last_variant = -1;

void footsteps_reset(void) { s_walked = 0.0f; s_last_variant = -1; }

static const char *material_name(unsigned material)
{
    switch (material & 0xfu) {
    case 6:  return "Wood";
    case 7:  return "Metal";
    case 5:  return "Water";
    default: return "Concrete";    /* 2 and the catch-all */
    }
}

/* The bank as shipped: the seven-variant set when the level carries it,
 * else the cheap 5/6 pair (docs/formats.md: 68 levels measured). */
static int pick_variant(const char *mat)
{
    static const int full[7] = { 1, 2, 3, 5, 6, 7, 8 };
    char probe[128];
    snprintf(probe, sizeof(probe), "HEADHUNTER\\SAMPLES\\WALKSOUNDS\\JACK\\JACKFOOTSWALK%s1.ADP", mat);
    for (char *p = probe; *p; p++) *p = (char)((*p >= 'a' && *p <= 'z') ? *p - 32 : *p);
    int have_full = game_ahf_find_entry(probe) != 0;
    int v;
    for (int tries = 0; tries < 4; tries++) {
        v = have_full ? full[rand() % 7] : 5 + rand() % 2;
        if (v != s_last_variant) break;      /* FUN_8c0d6228 does not repeat either */
    }
    s_last_variant = v;
    return v;
}

void footsteps_tick(float moved, unsigned material, const float pos[3])
{
    if (moved <= 0.0f) { if (s_walked > FOOTSTEP_STRIDE * 0.5f) s_walked = FOOTSTEP_STRIDE * 0.5f; return; }
    s_walked += moved;
    if (s_walked < FOOTSTEP_STRIDE) return;
    s_walked -= FOOTSTEP_STRIDE;

    const char *mat = material_name(material);
    int v = pick_variant(mat);
    char name[96];
    snprintf(name, sizeof(name), "Hero\\JackFootsWalk%s%d", mat, v);
    int h = pos_audio_emitter_start(name, pos[0], pos[1], pos[2], 150.0f, 2500.0f, 0.8f, 0, 1);
    static int shown = 0;
    if (shown < 6) { shown++;
        fprintf(stderr, "[steps] %s (material %u) -> %s\n", name, material & 0xfu,
                h >= 0 ? "playing" : "no sample in this archive"); }
}
