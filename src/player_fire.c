/* player_fire.c -- see player_fire.h. */
#include "player_fire.h"
#include "hero_crouch.h"
#include "hero_roll.h"
#include "player_death.h"
#include "kamui2.h"   /* kmyGetFrameCount */
#include "lockon_reticle.h"
#include "weapon_table.h"
#include "hero_input.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"
#include "aoa_loader.h"
#include "projectile.h"
#include "missile_pool.h"
#include "hero_target.h"
#include "hero_wall.h"
#include "hero_aim_pose.h"
#include "hero_weapon.h"
#include "hero_hit.h"
#include "hero_stealth.h"
#include "glow_pool.h"
#include "light_anim.h"
#include "hero_mine.h"
#include "hero_grenade.h"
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
 * weapon_shot_spoil() off it.  The movement measure is ctx+0xe4 /
 * ctx+0xe8, hero_aim_pose.c (1704). */
static float g_steady = 0.9f;

float player_fire_steadiness(void) { return g_steady; }

static void steady_tick(float dt)
{
    float g = dt * 30.0f;
    if (g <= 0.0f) return;
    /* (1704) 0x8c0ff530..0x8c0ff54a: max(|ctx+0xe8|, ctx+0xe4), the walking
     * weights.  (725) took the trigger factor ctx+0xfc for it, which (792)
     * showed to be AIMING: raising the gun made him unsteady. */
    float mv = hero_aim_pose_side(), fw = hero_aim_pose_forward();
    if (fw > mv) mv = fw;
    static int so = -1;
    if (so < 0) { const char *e = getenv("HH_STEADY_OLD"); so = (e && e[0] == '1'); }
    float target = weapon_steady_target(so ? hero_run_factor() : mv);
    /* (1704) 0x8c0ff55e..0x8c0ff584: at a free wall end, not stepped out
     * (ctx+0x340, ctx+0x154 == 0), times |ctx+0xe8| -- standing there the
     * steadiness falls to 0 and the red bracket stays at its full 30 px */
    if (hero_target_wall() && hero_wall_peek_time() <= 0.0f) target *= hero_aim_pose_side();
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

/* (1711) THE SHOT, FUN_8c1000c8 0x8c100126..0x8c1004aa.
 *   S = translation, F = row 1 of the muzzle matrix ctx+0x1c8
 *   lock and X not held: T = the target's matrix + rec+0x14, D = T - S;
 *     acos(D . F) < 15 degrees (0x8c100278): AIMED -- F = D and T leads the
 *     target by its velocity * |D| / speed
 *   not aimed, desc+0x0c < 0 (Spas, launcher) or X held: T = S + F * range
 *   deviation = ramp(|T-S|) * (1 - 0.7 * steadiness; only desc+0x0c >= 0)
 *     * |desc+0x0c| * rec+0x18 (aimed and desc+0x0c >= 0)
 *   weapon 5 fires TEN, the rest one; speed desc+0x14 * 100, damage
 *   desc+0x08, range desc+0x18 -- each from the weapon's OWN row.
 * Before: feet + 120, always the pistol's row, one pellet.  HH_SHOT_OLD=1 = alt. */
#define SHOT_AIM_CONE   0.2617994f
typedef struct { float S[3], dir[3], len, spread, weight; int aimed, pellets; const WeaponDesc *d; } HeroShot;

static int shot_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SHOT_OLD"); v = (e && e[0] == '1'); }
    return v;
}

/* (1834) The ROM needs NO target to shoot: 0x8c1059c0..0x8c105c5c parks the
 * press on the aim factor alone, 0x8c10f5a0..0x8c10f5c4 is the branch "no
 * ctx+0x290 but a parked shot" (the gun comes up level), 0x8c10f784 fires on
 * weight and factor, FUN_8c1000c8 then shoots along the barrel (it
 * reads the target only when ctx+0x290 != 0 and X is up).  The port dropped the press.
 * HH_FREE_FIRE_OLD=1 = alt. */
static int free_fire(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_FREE_FIRE_OLD"); v = !(e && e[0] == '1') && !shot_old(); }
    return v;
}

static float g_tvel[3];                /* the locked target's velocity, units/s */

static void shot_track_target(const GameObject *t, float dt)
{
    static const GameObject *last; static float lp[3];
    g_tvel[0] = g_tvel[1] = g_tvel[2] = 0.0f;
    if (t && t == last && dt > 1e-4f)
        for (int k = 0; k < 3; k++) g_tvel[k] = (t->pos[k] - lp[k]) / dt;
    if (g_tvel[0]*g_tvel[0] + g_tvel[1]*g_tvel[1] + g_tvel[2]*g_tvel[2] > 3000.0f * 3000.0f)
        g_tvel[0] = g_tvel[1] = g_tvel[2] = 0.0f;         /* PORT: a script moved it */
    last = t;
    if (t) memcpy(lp, t->pos, sizeof lp);
}

/* 0 = no muzzle on this model */
static int shot_solve(const GameObject *pl, const GameObject *e, HeroShot *h)
{
    float M[12];
    if (!hero_weapon_muzzle(pl, M)) return 0;
    memset(h, 0, sizeof *h);
    h->S[0] = M[3]; h->S[1] = M[7]; h->S[2] = M[11];
    float rx = h->S[0] - pl->pos[0], ry = h->S[1] - pl->pos[1], rz = h->S[2] - pl->pos[2];
    if (rx*rx + ry*ry + rz*rz > 350.0f * 350.0f) return 0;   /* PORT: not posed this frame */
    float F[3] = { M[4], M[5], M[6] };
    float fl = sqrtf(F[0]*F[0] + F[1]*F[1] + F[2]*F[2]);
    if (fl < 1e-4f) return 0;
    F[0] /= fl; F[1] /= fl; F[2] /= fl;
    h->d = weapon_desc(hero_weapon_desc_row(hero_weapon_current()));
    if (!h->d) return 0;
    h->pellets = hero_weapon_current() == 5 ? 10 : 1;
    h->weight = 1.0f;
    int x = hero_target_x_held();
    float T[3] = { 0, 0, 0 };
    if (e && !x) {
        T[0] = e->pos[0]; T[2] = e->pos[2];
        T[1] = hero_target_base_y(e, hero_target_locked_class()) + hero_target_aim_height();
        float D[3] = { T[0] - h->S[0], T[1] - h->S[1], T[2] - h->S[2] };
        float dist = sqrtf(D[0]*D[0] + D[1]*D[1] + D[2]*D[2]);
        if (dist > 1e-3f) {
            D[0] /= dist; D[1] /= dist; D[2] /= dist;
            float c = D[0]*F[0] + D[1]*F[1] + D[2]*F[2];
            c = c < -1.0f ? -1.0f : c > 1.0f ? 1.0f : c;
            float ang = acosf(c);
            h->aimed = ang < SHOT_AIM_CONE;
            int fa, fb; float fw, fl_env = 0.0f;
            if (!hero_hit_pose_state(&fa, &fb, &fw, &fl_env)) fl_env = 0.0f;
            if (getenv("HH_FIRE_TRACE"))
                fprintf(stderr, "[fire] Bild %u Gier %.2f Gewicht %.2f: Muendung (%+.0f, %+.0f, %+.0f) ab Fuessen, Lauf (%.2f, %.2f, %.2f), Ziel (%.2f, %.2f, %.2f), Winkel %.1f Grad, %.0f weit, Koerper %.2f Treffer %.2f Wand %.2f Clip %s\n",
                        (unsigned)kmyGetFrameCount(), pl->rot[1], hero_aim_pose_weight(), rx, ry, rz, F[0], F[1], F[2], D[0], D[1], D[2], ang * 57.2958f, dist, hero_aim_pose_body_weight(), fl_env, hero_wall_contact(),
                        pl->anim && pl->anim_clip >= 0 && pl->anim_clip < pl->anim->clip_count ? pl->anim->clips[pl->anim_clip].name : "-");
            if (h->aimed) {
                float sp = h->d->ammo_max * 100.0f;
                float t = sp > 0.0f ? dist / sp : 0.0f;
                for (int k = 0; k < 3; k++) { T[k] += g_tvel[k] * t; F[k] = D[k]; }
            }
        }
    }
    int neg = h->d->dev_scale < 0.0f;
    if (!h->aimed || neg || x)
        for (int k = 0; k < 3; k++) T[k] = h->S[k] + F[k] * h->d->range;
    for (int k = 0; k < 3; k++) h->dir[k] = T[k] - h->S[k];
    h->len = sqrtf(h->dir[0]*h->dir[0] + h->dir[1]*h->dir[1] + h->dir[2]*h->dir[2]);
    if (h->len < 1e-3f) return 0;
    for (int k = 0; k < 3; k++) h->dir[k] /= h->len;
    float dev = weapon_aim_assist_radius(h->len) * fabsf(h->d->dev_scale);
    if (!neg) dev *= 1.0f - 0.7f * g_steady;
    if (h->aimed && !neg) dev *= hero_target_weight();
    if (h->d->projectile == PROJ_MOTION_GUIDED) dev = 0.0f;   /* 0x8c10041c: fldi0 fr4 */
    h->spread = atan2f(dev > 0.0f ? dev : 0.0f, h->len);
    return 1;
}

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
    {   /* (732) HH_WEAPON_TEST=1: einmal die elf Zeilen ausdrucken */
        static int done = 0;
        if (!done && getenv("HH_WEAPON_TEST")) { done = 1; weapon_table_selftest(); }
    }
    static int auto_fire = -1, frames = 0;
    if (auto_fire < 0) { const char *e = getenv("HH_FIRE_TEST"); auto_fire = (e && e[0] == '1'); }

    int slot = asb_get_player_slot();
    ObjectManager *mgr = objman_get_global();
    GameObject *pl = (mgr && slot >= 0 && slot < mgr->count) ? mgr->slots[slot] : NULL;
    if (!pl) { g_target = -1; return; }

    fire_anim_tick(pl, projectile_last_dt());
    {   /* (797) FUN_8c102ef8: a reload sets the steadiness ctx+0x114 to 0 */
        static int prev_rl = 0;
        int rl = hero_weapon_reloading();
        if (rl && !prev_rl) g_steady = 0.0f;
        prev_rl = rl;
    }
    steady_tick(projectile_last_dt());

    float chest[3] = { pl->pos[0], pl->pos[1] + FIRE_CHEST_Y, pl->pos[2] };
    int prev = g_target;
    /* (789) the ROM's selection (hero_target.c) over API[330]'s registry --
     * enemies, but also the scripted props and the opening's cans; the
     * cone below stays as HH_HERO_TARGET=0 */
    int tobj = -1;
    if (hero_target_enabled()) {
        tobj = hero_target_tick(pl, projectile_last_dt());
        lockon_reticle_init();                           /* (1320) */
        lockon_reticle_tick(projectile_last_dt());       /* FUN_8c07bea0 + FUN_8c07c896 */
        g_target = (tobj >= 0) ? asb_enemy_index_for_object(tobj) : -1;
        if (tobj >= 0 && g_target < 0) g_target = 1000000 + tobj;   /* a prop: only for the change test */
    } else
    g_target = pick_target(pl, chest);
    if (g_target != prev) {
        static int shown = 0;
        if (shown < 12) { shown++;
            fprintf(stderr, "[fire] lock-on -> %s%d\n", g_target < 0 ? "none " : "enemy ", g_target); }
    }

    shot_track_target((mgr && tobj >= 0 && tobj < mgr->count) ? mgr->slots[tobj] : NULL, projectile_last_dt());

    /* (794) the weapon layer: the gun comes up (hero_aim_pose.h) */
    hero_aim_pose_tick(pl, hero_run_factor(), projectile_last_dt() * 30.0f);
    /* (795) which weapon surfaces show, the muzzle flame */
    hero_weapon_tick(pl, projectile_last_dt() * 30.0f);

    if (auto_fire) { if (++frames % 30 == 0) pressed = 1; }
    int hand_press = pressed;
    {   /* (1845)/(1846) grenade, decoy, mine: the same latch and the same aim
         * factor > 0.6 as the guns (0x8c1059e0, 0x8c105272) -- no throw without
         * the aim trigger; no mine with his back to a wall (0x8c105284); not
         * while a body action runs (0x8c1059c0).  HH_THROW_OLD=1 = alt. */
        static int old = -1, want = 0;
        if (old < 0) { const char *v = getenv("HH_THROW_OLD"); old = v && v[0] == '1'; }
        int w = hero_weapon_current();
        if (!old && w >= 7 && w <= 9) {
            if (pressed) want = 1;
            hand_press = want && hero_run_factor() > 0.6f &&
                         (w == 9 ? hero_wall_contact() <= 0.0f : hero_aim_pose_body_clear());
            if (hand_press || !hero_weapon_fire_held()) want = 0;
        } else want = 0;
    }
    if ((hero_hit_owns(pl) || hero_roll_active() || (hero_crouch_busy() && !hero_mine_busy())) && !getenv("HH_THROW_OWNS_OLD")) hand_press = 0;   /* (1927) state 12: no throw, no mine */
    if (hero_mine_tick(pl, hand_press, projectile_last_dt())) return;   /* (950) Zustand 2: Mine legen */
    if (hero_grenade_tick(pl, hand_press, projectile_last_dt())) return;   /* (1004) Zustand 9: Granate werfen */
    /* (804) the NeuroStunner fires on RELEASE after a full charge */
    if (hero_weapon_current() == 3)
        pressed = hero_weapon_charge_tick(pl, hero_run_factor() > 0.6f, projectile_last_dt() * 30.0f);
    /* (794) FUN_8c10ee2c: a press is parked in ctx+0x128 and the shot only
     * leaves once the weight ctx+0x104 > 0.99 and the aim ctx+0xfc > 0.9 */
    if (hero_aim_pose_enabled()) {
        static int pending = 0;
        /* (1711) 0x8c105c3c: no press is parked while ctx+0x328 != 0 -- with
         * his back to the wall the gun hangs down and he never fires; he
         * must have stepped out (contact 0 from ctx+0x154 = 0.3 on) */
        /* (1823) 0x8c105c3a parks it in hero state 0 only: while he stumbles
         * the gun hangs down, and the port shot into the floor.
         * HH_STUMBLE_FIRE_OLD=1 = alt. */
        static int sf_old = -1;
        if (sf_old < 0) { const char *v = getenv("HH_STUMBLE_FIRE_OLD"); sf_old = (v && v[0] == '1'); }
        /* (1835) the latch ctx+0x12c: a NEW press counts as long as the key is
         * down (0x8c105914 sets it on release, 0x8c105c76 clears it when the
         * shot is parked), and nothing is parked before the aim factor
         * ctx+0xfc > 0.6 (0x8c1059e0).  HH_FIRE_LATCH_OLD=1 = alt. */
        static int la_old = -1, want = 0;
        if (la_old < 0) { const char *v = getenv("HH_FIRE_LATCH_OLD"); la_old = (v && v[0] == '1') || shot_old(); }
        int edge = pressed;
        if (!la_old) {
            if (pressed) want = 1;
            if (want && hero_run_factor() > 0.6f) edge = 1;
            else {
                edge = 0;
                if (want && !hero_weapon_fire_held()) {
                    want = 0;
                    if (hero_run_factor() > 0.0f && getenv("HH_FIRE_TRACE"))
                        fprintf(stderr, "[fire] Bild %u: Taste vor Zielfaktor 0,6 losgelassen (%.2f), kein Schuss\n",
                                (unsigned)kmyGetFrameCount(), hero_run_factor());
                }
            }
        }
        int parked = 0;
        if (edge && (g_target >= 0 || free_fire()) && (shot_old() || hero_wall_contact() <= 0.0f) &&
            (sf_old || hero_aim_pose_body_clear())) { pending = 1; parked = 1; }   /* (1827) 0x8c1059c0: ctx+0x188 == 0 or the crouch */
        if (parked || !hero_weapon_fire_held()) want = 0;
        if (hero_aim_pose_gun_wall()) pending = 0;        /* 0x8c10f520 */
        { int w = hero_weapon_current(); if (w == 0 || (w >= 7 && w <= 9)) pending = want = 0; }   /* (1879) 0x8c10f4d6..0x8c10f520: 7..9 drop it too */
        if (player_death_active()) pending = want = 0;    /* (1862) the shot parked before the last hit */
        if (hero_aim_pose_close_enemy() >= 0) {           /* (1831) 0x8c10effc..0x8c10f032 */
            if (pressed && hero_aim_pose_gun_down() && !hero_aim_pose_body_busy())
                hero_stealth_press(hero_aim_pose_close_enemy());
            pending = 0;
        }
        if ((g_target < 0 && !free_fire()) || hero_run_factor() <= 0.0f) pending = 0;
        if (!hero_aim_pose_pending() && pending && hero_weapon_reloading()) pending = 0;  /* cleared at the reload's end */
        hero_aim_pose_set_pending(pending);
        /* (797) no shot while reloading (0x8c10f6f2: ctx+0x130 == 0) */
        pressed = pending && !hero_weapon_reloading() && hero_aim_pose_up() && hero_aim_pose_can_fire() && hero_run_factor() > 0.9f;
        /* (1827) hero state 12 (stumble) and the like never call FUN_8c10ee2c:
         * the parked shot waits until he is back in state 0 */
        if (!sf_old && hero_aim_pose_body_busy()) pressed = 0;
        if (pressed && hero_weapon_magazine() <= 0) {
            /* (1540) 0x8c105be6..0x8c105c16: a press with an EMPTY magazine
             * first calls the reload FUN_8c102ef8; only if the magazine is
             * still empty afterwards (no reserve) is the shot parked as the
             * click below.  Measured live: MP5 and Spas reload 1-2 ticks
             * after the last round.  HH_EMPTY_RELOAD_OLD=1 = alt (click only). */
            static int er_old = -1;
            if (er_old < 0) { const char *v = getenv("HH_EMPTY_RELOAD_OLD"); er_old = (v && v[0] == '1'); }
            if (!er_old) {
                hero_weapon_reload();
                if (hero_weapon_reloading() || hero_weapon_magazine() > 0) {
                    if (getenv("HH_WEAPON_TRACE")) fprintf(stderr, "[weapon] empty press -> reload (Bild %u)\n", (unsigned)kmyGetFrameCount());
                    pressed = 0;
                }
            }
        }
        if (pressed && hero_weapon_magazine() <= 0) {
            /* 0x8c10f7b6: an empty magazine clicks and drops the shot --
             * (802) FUN_8c0d6462(cache[0], slot 0, ..., fr4 = 0.15 gain,
             * fr5 = 0 ref, fr6 = 1000 max: instance +0x28/+0x1c/+0x20) */
            pos_audio_emitter_start("Weapons\\EmptyFire", chest[0], chest[1], chest[2],
                                    0.0f, 1000.0f, 0.15f, 0, 1);
            if (getenv("HH_WEAPON_TRACE")) fprintf(stderr, "[weapon] click: magazine empty\n");
            pressed = 0;
        }
        if (pressed || (pending && hero_weapon_magazine() <= 0 && hero_aim_pose_up())) { pending = 0; hero_aim_pose_set_pending(0); }
    }
    if (!pressed) return;
    /* (795) unarmed, or a thrown/placed weapon: not this path */
    { int w = hero_weapon_current(); if (w == 0 || (w >= 7 && w <= 9)) return; }

    if (g_target < 0 && !free_fire()) return;
    GameObject *e = NULL;
    float aim_y = FIRE_CHEST_Y;
    if (hero_target_enabled()) {
        e = (mgr && tobj >= 0 && tobj < mgr->count) ? mgr->slots[tobj] : NULL;
        /* a prop is aimed at its record's height (rec+0x14, the point the
         * scorer looked at); an enemy keeps the port's chest height -- the
         * DC's 40 sits above an object origin this port puts at the feet */
        if (e && hero_target_locked_class() != 1) aim_y = hero_target_aim_height();
    } else if (g_target >= 0)
        e = asb_enemy_spawn_object(g_target);
    if (!e && !free_fire()) return;
    float to[3]  = { chest[0] - sinf(pl->rot[1]) * FIRE_RANGE, chest[1], chest[2] - cosf(pl->rot[1]) * FIRE_RANGE };
    if (e) { to[0] = e->pos[0]; to[1] = e->pos[1] + aim_y; to[2] = e->pos[2]; }
    float dir[3] = { to[0] - chest[0], to[1] - chest[1], to[2] - chest[2] };
    float len = sqrtf(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
    if (len <= 0.0f) return;
    dir[0] /= len; dir[1] /= len; dir[2] /= len;

    /* (725) the DC's deviation: a radius at the target's distance, turned
     * into the angle this port's projectile spawner wants. */
    float dev = weapon_shot_deviation(len, g_steady, HERO_WEAPON_DESC);
    float spread = (len > 1.0f) ? atan2f(dev, len) : FIRE_SPREAD_RAD;
    int ps;
    HeroShot hs; int rom = !shot_old() && shot_solve(pl, e, &hs);   /* (1711) */
    float from[3] = { chest[0], chest[1], chest[2] };
    if (rom) { memcpy(from, hs.S, sizeof from); memcpy(dir, hs.dir, sizeof dir); spread = hs.spread; }
    int drow = rom ? hero_weapon_desc_row(hero_weapon_current()) : HERO_WEAPON_DESC;
    const WeaponDesc *wrow = weapon_desc(hero_weapon_desc_row(hero_weapon_current()));
    static int guided_on = -1;
    if (guided_on < 0) { const char *ge = getenv("HH_MISSILE"); guided_on = !(ge && ge[0] == '0'); }
    if (guided_on && wrow && wrow->projectile == PROJ_MOTION_GUIDED) {
        /* (966) the missile row: desc+4 = motion 2 (FUN_8c0d9044), speed
         * desc+0x14 * 100, damage +0x08, blast +0x1c/+0x20; rec+0x30 = the
         * locked target, its record's height +0x14 */
        int tslot = -1;
        ObjectManager *mg = objman_get_global();
        for (int k = 0; e && mg && k < mg->count; k++) if (mg->slots[k] == e) { tslot = k; break; }
        /* (971) 0x8c10045a..0x8c100486: keine Erfassung (ctx+0x290 == 0)
         * oder X gehalten (FUN_8c08d910(pad, 4)) -> FUN_8c11ce98(rakete, 0):
         * die Rakete fliegt UNGELENKT geradeaus */
        if (hero_target_x_held() || getenv("HH_MISSILE_X")) tslot = -1;
        const char *off = getenv("HH_MISSILE_OFFSET");   /* Pruefstand: Startkurs um N Grad drehen */
        if (off) { float o = (float)atof(off) / 57.2958f, c = cosf(o), sn = sinf(o);
                   float x = dir[0] * c + dir[2] * sn, z = -dir[0] * sn + dir[2] * c; dir[0] = x; dir[2] = z; }
        ps = projectile_spawn(from, dir, PROJ_MOTION_GUIDED, wrow->ammo_max * 100.0f, wrow->damage,
                              0.0f, FIRE_LIFE_S, 1, spread, slot);
        projectile_set_guided(ps, tslot, aim_y);
        projectile_set_blast(ps, wrow->blast_inner, wrow->blast_outer);
        missile_pool_attach(ps);                          /* (968) die sichtbare Rakete */
        fprintf(stderr, "[fire] Rakete %d auf Objekt %d (Tempo %.0f, Wirkradius %.0f/%.0f)\n", ps, tslot,
                wrow->ammo_max * 100.0f, wrow->blast_inner, wrow->blast_inner + wrow->blast_outer);
    } else if (rom) {
        float sp = hs.d->ammo_max * 100.0f;
        ps = -1;
        for (int k = 0; k < hs.pellets; k++) {
            int q = projectile_spawn(from, dir, hs.d->projectile, sp, hs.d->damage, 0.0f,
                                     sp > 0.0f ? hs.d->range / sp : FIRE_LIFE_S, 1, spread, slot);
            if (q >= 0) {
                projectile_set_kind(q, (int)(hs.d->flags >> 24));
                projectile_set_heavy(q, (int)((hs.d->flags >> 16) & 0xff));
                projectile_set_trail(q, (int)((hs.d->flags >> 8) & 0xff));
            }
            if (ps < 0) ps = q;
        }
    } else
    ps = projectile_spawn_desc(chest, dir, FIRE_DESC_IDX, FIRE_DAMAGE, FIRE_LIFE_S,
                               1, spread, slot);
    if (!rom || hs.pellets == 1) {   /* (946) rec+0x2c = the weapon's descriptor row; byte 3 is the kind */
        const WeaponDesc *wd = weapon_desc(hero_weapon_desc_row(hero_weapon_current()));
        if (wd) projectile_set_kind(ps, (int)(wd->flags >> 24));
        if (wd) projectile_set_heavy(ps, (int)((wd->flags >> 16) & 0xff));   /* (1755) */
        if (wd) projectile_set_trail(ps, (int)((wd->flags >> 8) & 0xff));   /* (1317) row byte +1 */
    }
    /* FUN_8c0ff4dc: the shot spoils the aim */
    g_steady -= weapon_shot_spoil(drow);
    if (g_steady < 0.0f) g_steady = 0.0f;
    /* (720) the aim height: the pitch to the target over 35 degrees */
    float flat = sqrtf(dir[0]*dir[0] + dir[2]*dir[2]);
    float aim  = weapon_aim_height(atan2f(dir[1], flat));
    if (hero_aim_pose_enabled()) hero_aim_pose_fire();   /* (794) on the layer */
    else fire_anim_start(pl, aim);
    hero_weapon_shot();                                    /* (795) the flame */
    hero_weapon_shot_fx(slot, pl);                         /* (1771) the weapon's emitters */
    {   /* (1751) 0x8c1007b6..0x8c100812: spot and flash light at the muzzle */
        static const float rgb[3] = { 1.0f, 0.847f, 0.0f };
        int w = hero_weapon_current(), life = w == 6 ? 30 : 5;   /* row +0x3c */
        float m[12];
        if (w != 0 && (w < 7 || w > 9) && hero_weapon_muzzle(pl, m)) {
            float at[3] = { m[3], m[7], m[11] };
            glow_muzzle(slot, at, 1.0f, life);
            muzzle_light(slot, at, rgb, 1.0f, 0, 0, life);
        }
    }
    hero_weapon_shot_sound(chest);                         /* (803) per weapon */
    /* FUN_8c1000c8's noise alarm (project_noise_alert_system.md): r4 = 1,
     * i.e. FUN_8c05cbbe -- the NEAREST enemy within the weapon's radius,
     * line of sight on -- and Wp_Gun (type 10) carries radius 500. */
    {   /* (1711) 0x8c1004ac..0x8c100540: 500 only for weapon 10 (Angela's
         * Wp_Gun), NONE for the NeuroStunner (3), 2500 for the rest; Jack's
         * pistol is weapon 1 / 2, not 10. */
        int w = hero_weapon_current();
        float r = shot_old() || w == 10 ? 500.0f : w == 3 ? 0.0f : 2500.0f;
        if (r > 0.0f) asb_alert_enemies_at(from, r, 1, 0);
    }
    fprintf(stderr, "[fire] shot at %s %d (%.0f away) -> projectile %d, aim %+.2f clip %s, Bild %u\n",
            g_target < 0 ? "nothing" : g_target >= 1000000 ? "object" : "enemy",
            g_target >= 1000000 ? g_target - 1000000 : g_target, len, ps, aim,
            weapon_fire_clip(HERO_WEAPON, aim), (unsigned)kmyGetFrameCount());
    {
        static int tr2 = -1;
        if (tr2 < 0) tr2 = getenv("HH_FIRE_TRACE") ? 1 : 0;
        if (tr2) fprintf(stderr, "[fire] steadiness %.2f -> deviation %.0f units "
                                 "(%.3f rad) at %.0f, after the shot %.2f\n",
                         g_steady + weapon_shot_spoil(drow),
                         rom ? tanf(spread) * hs.len : dev, spread, rom ? hs.len : len, g_steady);
    }
}
