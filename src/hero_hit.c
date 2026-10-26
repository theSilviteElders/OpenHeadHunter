/* hero_hit.c -- (722) Jack's reaction to a hit.  See hero_hit.h. */
#include "player_hp.h"
#include "asb_level.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "hero_hit.h"
#include "object.h"
#include "aoa_loader.h"

/* 0x8c10ea08: above this running total a light hit becomes a heavy one */
#define HEAVY_AFTER   25.0f

static float g_total = 0.0f;
static int   g_prev_clip = -1;
static float g_left = 0.0f;
static int   g_trace = -1;

float hero_hit_total(void) { return g_total; }

void hero_hit_reset(void)
{
    g_total = 0.0f;
    g_prev_clip = -1;
    g_left = 0.0f;
}

static int find_clip(const struct GameObject *pl, const char *name)
{
    if (!pl->anim) return -1;
    for (int i = 0; i < pl->anim->clip_count; i++)
        if (strcasecmp(pl->anim->clips[i].name, name) == 0) return i;
    return -1;
}

/* (977) DAT_8c15211c, API[265]: FUN_8c10e8b6's very first test
 * (0x8c10e8ca) -- set, every hit is kind 2 (the heavy reaction). */
static int g_force_heavy;
void hero_hit_force_heavy(int on) { g_force_heavy = on; }

int hero_hit_react(struct GameObject *pl, const float from[3], float amount, int kind)
{
    if (g_trace < 0) g_trace = getenv("HH_HERO_HIT_TRACE") ? 1 : 0;
    if (!pl || amount <= 0.0f) return -1;
    {   static int env = -1;                  /* HH_FORCE_HEAVY=1: Pruefstand, als haette API[265] 1 gesetzt */
        if (env < 0) env = getenv("HH_FORCE_HEAVY") ? 1 : 0;
        if (g_force_heavy || env) kind = 2; }

    g_total += amount;                       /* ctx+0xa8 */
    if (kind == 1 && g_total > HEAVY_AFTER) kind = 2;

    /* the direction the shot came from, in the hero's own frame: the DC
     * pushes him away from it (FUN_8c0a79e4 with -1), this port only uses
     * the sign to pick the stumble */
    int from_front = 1;
    if (from) {
        float fx, fz;
        obj_forward_from_yaw(pl->rot[1], &fx, &fz);
        float dx = from[0] - pl->pos[0], dz = from[2] - pl->pos[2];
        from_front = (dx * fx + dz * fz) >= 0.0f;
    }

    if (kind >= 2) {
        /* hit from the front throws him backwards and the other way round;
         * (1008) kind 3, the blast over 30 (0x8c06fcc0), is EXPLOSION_FRONT /
         * _BACK (0x8c10ed38: 77 / 78 by ctx+0x2d8, "from behind"), kind 2
         * STUMBLE_BACKWARD / _FORWARD (80 / 79) -- read, no longer invented */
        const char *want = (kind == 3) ? (from_front ? "EXPLOSION_FRONT" : "EXPLOSION_BACK")
                                       : (from_front ? "STUMBLE_BACKWARD" : "STUMBLE_FORWARD");
        int idx = find_clip(pl, want);
        if (idx >= 0) {
            if (g_left <= 0.0f) g_prev_clip = pl->anim_clip;
            obj_blend_to_clip(pl, idx);
            pl->anim_once = 1;
            const AoaClip *c = &pl->anim->clips[idx];
            g_left = (c->fps > 0) ? (float)c->frame_count / (float)c->fps : 0.6f;
            if (g_trace)
                fprintf(stderr, "[hero_hit] %.0f damage (total %.0f) -> kind %d, %s for %.2f s\n",
                        amount, g_total, kind, want, g_left);
            return kind;
        }
    }
    if (g_trace)
        fprintf(stderr, "[hero_hit] %.0f damage (total %.0f) -> kind %d (the light pose "
                        "sequence is not reproduced)\n", amount, g_total, kind);
    return kind;
}

void hero_hit_tick(struct GameObject *pl, float dt)
{
    if (g_left <= 0.0f || !pl) return;
    g_left -= dt;
    if (g_left > 0.0f) return;
    if (pl->anim && g_prev_clip >= 0 && g_prev_clip < pl->anim->clip_count) {
        obj_blend_to_clip(pl, g_prev_clip);
        pl->anim_once = 0;
    }
    g_prev_clip = -1;
}

float hero_hit_damage(struct GameObject *pl, const float from[3], float amount, int kind)
{
    float hp = amount;
    {   static int on = -1;                   /* HH_HERO_ARMOUR_BONUS=0 = ohne */
        if (on < 0) { const char *e = getenv("HH_HERO_ARMOUR_BONUS"); on = !(e && e[0] == '0'); }
        if (on && asb_cond_flag_query(0xbd, 6)) hp *= 0.75f;   /* 0x8c10e94e..0x8c10e968 */
    }
    float left = player_hp_damage(hp);
    hero_hit_react(pl, from, amount, kind);   /* ctx+0xa8 counts the full amount (0x8c10e9ac) */
    return left;
}
