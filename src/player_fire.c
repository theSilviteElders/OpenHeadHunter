/* player_fire.c -- see player_fire.h. */
#include "player_fire.h"
#include "weapon_table.h"
#include "hero_input.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"
#include "aoa_loader.h"
#include "projectile.h"
#include "positional_audio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Port values -- see the header.  The range is the ordinary enemy's own
 * alert sight (S22_GS profiles: sight 1200 / 4000), the cone is a hair
 * wider than the 80-degree horizontal FOV. */
#define FIRE_RANGE        2500.0f
#define FIRE_CONE_COS       0.5f     /* +-60 degrees */
#define FIRE_CHEST_Y      120.0f
#define FIRE_DAMAGE        10.0f     /* four shots for a 40-hp biker */
#define FIRE_LIFE_S         3.0f
#define FIRE_SPREAD_RAD     0.01f
#define FIRE_DESC_IDX       0
/* the pistol row of the ROM table (0x8c152124): GUN_RELOAD .. GUN_WIGGLE */
#define HERO_WEAPON         1
/* the descriptor row of the pistol (0x8c15225c, indexed by ctx+0x1f8 --
 * a DIFFERENT index from the clip table's ctx+0x1ac, see (720)) */
#define HERO_WEAPON_DESC    0

static int g_target = -1;

/* FUN_8c1000c8 plays the weapon's fire clip; Jack's is GUN_FIRE_MID (HERO
 * has HIGH/LOW/MID per weapon -- the aim height, not chosen here).  The
 * clip runs once, then the clip that was playing before comes back. */
static int   g_fire_clip_prev = -1;
static float g_fire_clip_left = 0.0f;
/* (725) ctx+0x114, the hero's steadiness: 0.9 standing, 0.75 at full
 * tempo, one second to travel there, and every shot knocks
 * weapon_shot_spoil() off it.  The DC's movement measure is ctx+0xe4 /
 * ctx+0xe8; this port has no such pair in here and uses the run factor
 * (hero_input.c) instead -- the one substitution. */
static float g_steady = 0.9f;

float player_fire_steadiness(void) { return g_steady; }

static void steady_tick(float dt)
{
    float g = dt * 30.0f;
    if (g <= 0.0f) return;
    float target = weapon_steady_target(hero_run_factor());
    float rate = 1.0f / 30.0f;                 /* FUN_8c0ff514: 1/(fps/2) */
    float step = rate * g;
    if (g_steady < target) { g_steady += step; if (g_steady > target) g_steady = target; }
    else                   { g_steady -= step; if (g_steady < target) g_steady = target; }
}

static void fire_anim_start(GameObject *pl, float aim)
{
    if (!pl->anim) return;
    /* (720) the clip comes from the ROM's weapon table (weapon_table.c):
     * FIRE_MID, or its HIGH/LOW sibling once the aim height |ctx+0x220|
     * passes a half.  The port has no weapon selection yet, so it is
     * always the pistol row (weapon 1). */
    const char *want = weapon_fire_clip(HERO_WEAPON, aim);
    if (!want) want = "GUN_FIRE_MID";
    int idx = -1;
    for (int ci = 0; ci < pl->anim->clip_count; ci++)
        if (strcasecmp(pl->anim->clips[ci].name, want) == 0) { idx = ci; break; }
    if (idx < 0) return;
    if (g_fire_clip_left <= 0.0f) g_fire_clip_prev = pl->anim_clip;
    obj_blend_to_clip(pl, idx);
    const AoaClip *c = &pl->anim->clips[idx];
    g_fire_clip_left = (c->fps > 0) ? (float)c->frame_count / (float)c->fps : 0.5f;
}

static void fire_anim_tick(GameObject *pl, float dt)
{
    if (g_fire_clip_left <= 0.0f) return;
    g_fire_clip_left -= dt;
    if (g_fire_clip_left > 0.0f) return;
    if (pl->anim && g_fire_clip_prev >= 0 && g_fire_clip_prev < pl->anim->clip_count)
        obj_blend_to_clip(pl, g_fire_clip_prev);
    g_fire_clip_prev = -1;
}

int player_fire_target(void) { return g_target; }

static int pick_target(const GameObject *pl, float chest[3])
{
    float fx = -sinf(pl->rot[1]), fz = -cosf(pl->rot[1]);   /* object.h: facing */
    int best = -1; float best_d = FIRE_RANGE;
    /* (724) the DC's aim assist (weapon_table.c): a target whose lateral
     * offset from the aim line stays inside the distance ramp wins over
     * one that is merely inside the cone.  Used to PREFER, never to
     * reject -- what FUN_8c1000c8 does with the radius exactly is not
     * read yet. */
    int assist = -1; float assist_d = FIRE_RANGE;
    int n = asb_enemy_spawn_count();
    for (int i = 0; i < n; i++) {
        if (asb_enemy_is_dead(i)) continue;
        GameObject *e = asb_enemy_spawn_object(i);
        if (!e || !(e->flags & OBJ_FLAG_ACTIVE) || e->render_mode == 2) continue;
        float dx = e->pos[0] - pl->pos[0], dz = e->pos[2] - pl->pos[2];
        float d = sqrtf(dx*dx + dz*dz);
        if (d <= 1.0f || d >= FIRE_RANGE) continue;
        float along = dx*fx + dz*fz;
        if (along / d < FIRE_CONE_COS) continue;
        float eye[3] = { e->pos[0], e->pos[1] + FIRE_CHEST_Y, e->pos[2] };
        if (!asb_line_of_sight(chest, eye)) continue;
        float lat2 = dx*dx + dz*dz - along*along;          /* squared lateral offset */
        float r = weapon_aim_assist_radius(d);
        if (lat2 <= r * r && d < assist_d) { assist = i; assist_d = d; }
        if (d < best_d) { best = i; best_d = d; }
    }
    {
        static int tr = -1;
        if (tr < 0) tr = getenv("HH_FIRE_TRACE") ? 1 : 0;
        if (tr && assist >= 0 && assist != best)
            fprintf(stderr, "[fire] aim assist picks enemy %d (%.0f away, radius %.0f) "
                            "over the cone's enemy %d (%.0f away)\n",
                    assist, assist_d, weapon_aim_assist_radius(assist_d), best, best_d);
    }
    return (assist >= 0) ? assist : best;
}

void player_fire_tick(int pressed)
{
    static int auto_fire = -1, frames = 0;
    if (auto_fire < 0) { const char *e = getenv("HH_FIRE_TEST"); auto_fire = (e && e[0] == '1'); }

    int slot = asb_get_player_slot();
    ObjectManager *mgr = objman_get_global();
    GameObject *pl = (mgr && slot >= 0 && slot < mgr->count) ? mgr->slots[slot] : NULL;
    if (!pl) { g_target = -1; return; }

    fire_anim_tick(pl, projectile_last_dt());
    steady_tick(projectile_last_dt());

    float chest[3] = { pl->pos[0], pl->pos[1] + FIRE_CHEST_Y, pl->pos[2] };
    int prev = g_target;
    g_target = pick_target(pl, chest);
    if (g_target != prev) {
        static int shown = 0;
        if (shown < 12) { shown++;
            fprintf(stderr, "[fire] lock-on -> %s%d\n", g_target < 0 ? "none " : "enemy ", g_target); }
    }

    if (auto_fire) { if (++frames % 30 == 0) pressed = 1; }
    if (!pressed) return;

    if (g_target < 0) {
        /* FUN_8c10ee2c: no resolved target, no shot. */
        return;
    }
    GameObject *e = asb_enemy_spawn_object(g_target);
    if (!e) return;
    float to[3]  = { e->pos[0], e->pos[1] + FIRE_CHEST_Y, e->pos[2] };
    float dir[3] = { to[0] - chest[0], to[1] - chest[1], to[2] - chest[2] };
    float len = sqrtf(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
    if (len <= 0.0f) return;
    dir[0] /= len; dir[1] /= len; dir[2] /= len;

    /* (725) the DC's deviation: a radius at the target's distance, turned
     * into the angle this port's projectile spawner wants. */
    float dev = weapon_shot_deviation(len, g_steady, HERO_WEAPON_DESC);
    float spread = (len > 1.0f) ? atan2f(dev, len) : FIRE_SPREAD_RAD;
    int ps = projectile_spawn_desc(chest, dir, FIRE_DESC_IDX, FIRE_DAMAGE, FIRE_LIFE_S,
                                   1, spread, slot);
    /* FUN_8c0ff4dc: the shot spoils the aim */
    g_steady -= weapon_shot_spoil(HERO_WEAPON_DESC);
    if (g_steady < 0.0f) g_steady = 0.0f;
    /* (720) the aim height: the pitch to the target over 35 degrees */
    float flat = sqrtf(dir[0]*dir[0] + dir[2]*dir[2]);
    float aim  = weapon_aim_height(atan2f(dir[1], flat));
    fire_anim_start(pl, aim);
    pos_audio_emitter_start("Weapons\\Phat4_Shot", chest[0], chest[1], chest[2],
                            0.0f, 0.0f, 1.0f, 0, 0);
    /* FUN_8c1000c8's noise alarm (project_noise_alert_system.md): r4 = 1,
     * i.e. FUN_8c05cbbe -- the NEAREST enemy within the weapon's radius,
     * line of sight on -- and Wp_Gun (type 10) carries radius 500. */
    asb_alert_enemies_at(chest, 500.0f, 1, 0);
    fprintf(stderr, "[fire] shot at enemy %d (%.0f away) -> projectile %d, aim %+.2f clip %s\n",
            g_target, len, ps, aim, weapon_fire_clip(HERO_WEAPON, aim));
    {
        static int tr2 = -1;
        if (tr2 < 0) tr2 = getenv("HH_FIRE_TRACE") ? 1 : 0;
        if (tr2) fprintf(stderr, "[fire] steadiness %.2f -> deviation %.0f units "
                                 "(%.3f rad) at %.0f, after the shot %.2f\n",
                         g_steady + weapon_shot_spoil(HERO_WEAPON_DESC),
                         dev, spread, len, g_steady);
    }
}
