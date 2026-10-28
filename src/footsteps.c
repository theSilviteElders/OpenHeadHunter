/* (658) Jack's footsteps -- see footsteps.h. */
#include "footsteps.h"
#include "positional_audio.h"
#include "ahf_manager.h"
#include "object.h"
#include "aoa_loader.h"
#include <math.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOOTSTEP_STRIDE 150.0f     /* port value: ~3.3 steps/s at the 500 u/s run */

static float s_walked;
static int   s_last_variant = -1;

/* (715) API[378]'s 13-slot material table (0x8c240168, FUN_8c076fc4): the
 * tier a level registers per .ACT material -- 1 = the seven-variant set,
 * 2 = the cheap 5/6 pair, 0 = no bank registered for that material.
 * Cleared per level by FUN_8c074160 (API[374]). */
static int   s_tier[16];
static int   s_tier_set;          /* any API[378] this level? else the archive probe decides */
void footsteps_reset(void) { s_walked = 0.0f; s_last_variant = -1; }
void footsteps_clear_tiers(void)
{
    memset(s_tier, 0, sizeof(s_tier)); s_tier_set = 0;
}
void footsteps_set_material_tier(unsigned material, int tier)
{
    if (material >= 16) return;
    s_tier[material] = tier; s_tier_set = 1;
}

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
static int pick_variant(const char *mat, unsigned material)
{
    static const int full[7] = { 1, 2, 3, 5, 6, 7, 8 };
    int have_full;
    if (s_tier_set) {
        /* the registered tier decides, as FUN_8c0741b8's bank cases do */
        int t = s_tier[material & 0xfu];
        if (t == 0) return 0;                 /* no bank for this material: silent */
        have_full = (t == 1);
    } else {
    char probe[128];
    snprintf(probe, sizeof(probe), "HEADHUNTER\\SAMPLES\\WALKSOUNDS\\JACK\\JACKFOOTSWALK%s1.ADP", mat);
    for (char *p = probe; *p; p++) *p = (char)((*p >= 'a' && *p <= 'z') ? *p - 32 : *p);
    have_full = game_ahf_find_entry(probe) != 0;
    }
    int v;
    for (int tries = 0; tries < 4; tries++) {
        v = have_full ? full[rand() % 7] : 5 + rand() % 2;
        if (v != s_last_variant) break;      /* FUN_8c0d6228 does not repeat either */
    }
    s_last_variant = v;
    return v;
}

static void play_step(unsigned material, const float pos[3], float gain)
{
    const char *mat = material_name(material);
    /* the DC maps every other material to concrete (FUN_8c103168, 0x8c10337c) */
    unsigned mkey = (material & 0xfu);
    if (mkey != 6 && mkey != 7 && mkey != 5) mkey = 2;
    int v = pick_variant(mat, mkey);
    if (v == 0) return;
    char name[96];
    snprintf(name, sizeof(name), "Hero\\JackFootsWalk%s%d", mat, v);
    int h = pos_audio_emitter_start(name, pos[0], pos[1], pos[2], 150.0f, 2500.0f, gain, 0, 1);
    static int lg = -1;   /* HH_FOOTSTEP_LOG=1: every step, with its time */
    if (lg < 0) lg = getenv("HH_FOOTSTEP_LOG") ? 1 : 0;
    static int shown = 0;
    if (lg) fprintf(stderr, "[steps] Schritt %s gain %.2f\n", name, gain);
    if (shown < 6) { shown++;
        fprintf(stderr, "[steps] %s (material %u, gain %.2f) -> %s\n", name, material & 0xfu, gain,
                h >= 0 ? "playing" : "no sample in this archive"); }
}

/* (1065) The DC trigger, hero side (0x8c10682e..0x8c106a12): gait phase
 * ctx+0x2c, last frame's in ctx+0x30, += the pose rate (+0x41c of the pose
 * the weapon module samples) and wrapped to [0,1); a step when it crosses
 * 0.1 or 0.6.  Measured in Flycast (todo (1065)): the rate is 1/(frames-1)
 * of the gait clip -- RUN 20 frames 0.0526 (peak 0.05278), WALK 40 frames,
 * blends between -- so one gait cycle is one pass of the clip and the two
 * steps sit at 10 % and 60 % of it.  The port takes its own playing gait
 * clip's normalised time.  Volume (0x8c106940): rate * (fps*120 / 190) *
 * 0.5, at most 1.  Returns 0 when the hero plays no gait clip (the caller
 * then falls back to the distance stride).  HH_FOOTSTEP_STRIDE=1 = alt. */
int footsteps_tick_hero(const GameObject *o, int moving, unsigned material)
{
    static int alt = -1;
    if (alt < 0) { const char *e = getenv("HH_FOOTSTEP_STRIDE"); alt = (e && e[0] == '1'); }
    static float last_p = -1.0f; static int last_clip = -1;
    if (alt || !o || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) { last_p = -1.0f; return 0; }
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    if (!(strncasecmp(c->name, "WALK", 4) == 0 || strncasecmp(c->name, "RUN", 3) == 0 ||
          strncasecmp(c->name, "STRAFE", 6) == 0) || c->frame_count < 2 || c->fps <= 0) {
        last_p = -1.0f; last_clip = -1; return 0;
    }
    float n = (float)c->frame_count;
    float p = fmodf(o->anim_time * (float)c->fps, n) / n;
    if (p < 0.0f) p += 1.0f;
    if (o->anim_clip != last_clip || last_p < 0.0f || !moving) {
        last_clip = o->anim_clip; last_p = p; return 1;
    }
    /* crossing test as 0x8c1068be..0x8c1068ee, with the wrap: a step at t
     * when last_p < t <= p, or (p < last_p, wrapped) t > last_p or t <= p */
    int step = 0;
    static const float k_at[2] = { 0.1f, 0.6f };
    for (int i = 0; i < 2; i++) {
        float t = k_at[i];
        if (p >= last_p ? (last_p < t && t <= p) : (t > last_p || t <= p)) step = 1;
    }
    last_p = p;
    if (step) {
        float rate = 1.0f / (n - 1.0f);                       /* one pass per cycle */
        float gain = rate * (30.0f * 120.0f / 190.0f) * 0.5f; /* 0x8c106940, fps>>1 = 30 */
        if (gain > 1.0f) gain = 1.0f;
        play_step(material, o->pos, gain);
    }
    return 1;
}

void footsteps_tick(float moved, unsigned material, const float pos[3])
{
    if (moved <= 0.0f) { if (s_walked > FOOTSTEP_STRIDE * 0.5f) s_walked = FOOTSTEP_STRIDE * 0.5f; return; }
    s_walked += moved;
    /* HH_FOOTSTEP_TRACE=1: the distance counter and the material, every 30th moving frame */
    static int tr = -1, trn = 0;
    if (tr < 0) tr = getenv("HH_FOOTSTEP_TRACE") ? 1 : 0;
    if (tr && (trn++ % 30) == 0)
        fprintf(stderr, "[footsteps] moved %.1f walked %.1f material %u tier %d\n",
                moved, s_walked, material & 0xfu, s_tier_set ? s_tier[material & 0xfu] : -1);
    if (s_walked < FOOTSTEP_STRIDE) return;
    s_walked -= FOOTSTEP_STRIDE;

    play_step(material, pos, 0.8f);
}
