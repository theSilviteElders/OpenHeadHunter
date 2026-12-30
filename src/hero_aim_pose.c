/* hero_aim_pose.c -- see hero_aim_pose.h. */
#include "hero_aim_pose.h"
#include "hero_mine.h"
#include "hero_grenade.h"
#include "video_mode.h"   /* (1542) */
#include "kamui2.h"
#include "hero_target.h"
#include "hero_input.h"
#include "weapon_table.h"
#include "hero_weapon.h"
#include "object.h"
#include "aoa_loader.h"
#include "aob_loader.h"
#include "hero_hit.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "projectile.h"
#include "positional_audio.h"
#include "hero_wall.h"
#include "hero_roll.h"
#include "hero_crouch.h"
#include "hero_action.h"
#include "hero_stealth.h"
#include "hero_turn.h"
#include "footsteps.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* (803) the hero's four rotating emitters ctx+0x39c.. (ctx+0x398 = next),
 * made in FUN_8c112378 by FUN_8c0d5884(owner = ctx+0x24, flag 1, fr4 =
 * 3000 -> +0x1c ref, fr5 = 10000 -> +0x20 max): attached to the hero,
 * full volume to 3000, silent from 10000.  (ctx+0x390/+0x394 are two more,
 * 300..1000.)  The port starts a world-space source at the hero instead. */
#define HERO_EMIT(name, h, gain) \
    pos_audio_emitter_start((name), (h)->pos[0], (h)->pos[1], (h)->pos[2], \
                            3000.0f, 10000.0f, (gain), 0, 1)

#define AIM_BONE_LAST   14        /* FUN_8c07f258(.., 0, 14): 0..14 inclusive */
#define AIM_MIN_WEIGHT  0.01f     /* 0x8c1102b0 */
/* (981) ctx+0x10c = (int)((fps>>1) * 2.0 / G) (0x8c10f754..0x8c10f774),
 * -1 je Takt (0x8c10f5e6): fps Takte zu 1/(fps>>1) s = 2 s, nicht 1 s
 * (derselbe Lesefehler wie der Granatenzuender, 980).
 * HH_AIM_HOLD1=1 = Kontrollarm. */
#define AIM_HOLD_S      (getenv("HH_AIM_HOLD1") ? 1.0f : 2.0f)
#define AIM_PITCH_DECAY 0.7f      /* 0x8c10f740 */
/* (795) the weapon Jack carries, ctx+0x1ac */
#define AIM_WEAPON      hero_weapon_current()
#define AIM_WEAPON_SLOT 10        /* the weapon hand's bone slot */
#define AIM_EYE_Y       80.0f     /* hero_target.c's E: ctx+0x50 + (0, 80, 0) */

static float s_v, s_m;            /* ctx+0x104, ctx+0x108 */
static float s_height;            /* ctx+0x220 */
static float s_aim;               /* ctx+0xfc of this frame */
static float s_hold;              /* ctx+0x10c, seconds here (fps Takte = 2 s) */
static float s_fire_t = -1.0f;    /* ctx+0x118 as time; < 0 = at rest */
/* (1415) ctx+0x11c: nach dem Feuerclip die Sperre aus Zeilenbyte +3
 * (0x8c10f8a6 = row[0x8c15212b]; Pistole 2 Bilder), je Heldenbild -1
 * (0x8c106118); erst bei 0 darf ein neuer Druck geparkt werden (0x8c105c3a). */
static float s_refire = 0.0f;
static int   s_pending;           /* ctx+0x128 */
static float s_reload_f = -1.0f;  /* ctx+0x134, clip frames at video_mark_rate(); < 0 = none */
static int   s_reload_len;        /* the RELOAD clip's frame count (anim+10) */
static float s_wig_phase;         /* (1119) ctx+0x110 = gait phase ctx+0x2c + 0.25 */
static float s_wig_fwd, s_wig_side, s_wig_run;   /* ctx+0xe4 / +0xe8 / +0xec */
static float s_body;              /* (1130) ctx+0x188, the full-body action weight */
static int   s_body_crouch;       /* ctx+0x194 == 24: the CROUCH idle keeps the layer */
static float s_turn_ph;           /* (1131) phase of the turning step's gait clip */
/* HH_CROUCH_TURN_OLD=1 = the weight, rate and phase before (1864) */
static int turn_step_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CROUCH_TURN_OLD"); old = e && e[0] == '1'; }
    return old;
}

void hero_aim_pose_set_pending(int p) { s_pending = p; }
int  hero_aim_pose_pending(void) { return s_pending; }

int hero_aim_pose_enabled(void)
{
    static int e = -1;
    if (e < 0) { const char *s = getenv("HH_AIM_POSE"); e = !(s && s[0] == '0'); }
    return e;
}

void hero_aim_pose_reset(void)
{
    s_v = s_m = s_height = s_aim = s_hold = 0.0f;
    s_wig_phase = s_wig_fwd = s_wig_side = s_wig_run = 0.0f;   /* (1119) */
    s_body = 0.0f; s_body_crouch = 0;                    /* (1130) */
    s_fire_t = -1.0f;
    s_refire = 0.0f;
    s_pending = 0;
    s_reload_f = -1.0f;
}

/* (1415) FUN_8c10ee2c 0x8c10f6e8..0x8c10f8a6: ein geparkter Schuss geht nur
 * bei ctx+0x118 == 0 ab (kein Feuerclip laeuft) und ctx+0x11c == 0.
 * HH_REFIRE_OLD=1 = alt (Schuss sobald der Arm oben ist). */
int hero_aim_pose_can_fire(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_REFIRE_OLD"); old = (e && e[0] == '1'); }
    if (old) return 1;
    return s_fire_t < 0.0f && s_refire <= 0.0f;
}

/* (1823) FUN_8c10ee2c 0x8c10f2d6..0x8c10f46e: the gun against a wall.  A level
 * segment from his axis straight ahead, length and height above the hip by
 * weapon, against the _dec tree (mode 2, mask 0x3000).  A hit is the same
 * flag S[0x24] as the weapons 7..9: the gun goes down, the parked shot is
 * dropped -- unless its fire clip already runs (0x8c10f4fe).
 * HH_GUN_WALL_OLD=1 = alt (never blocked). */
static int s_gun_wall;
static int gun_at_wall(const GameObject *hero, int w)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_GUN_WALL_OLD"); old = (e && e[0] == '1'); }
    if (old || !hero) return 0;
    float len = 90.0f, up = 40.0f;
    if (w == 1 || w == 2 || w == 3 || w == 10) { len = 100.0f; up = 60.0f; }
    else if (w == 5 || w == 6)                 { len =  95.0f; up = 23.0f; }
    else if (w == 4)                           { len =  90.0f; up = 50.0f; }
    float fx, fz, y = hero->pos[1] + hero_hip_height() + up;
    obj_forward_from_yaw(hero->rot[1], &fx, &fz);
    float a[3] = { hero->pos[0], y, hero->pos[2] };
    float b[3] = { a[0] + fx * len, y, a[2] + fz * len };
    ActHit h; memset(&h, 0, sizeof h);
    return asb_dec_query_segment_rom(a, b, 2, 0x3000u, &h) != 0;
}
/* (1831) FUN_8c10ee2c's head, 0x8c10eec6..0x8c10efee: 90 ahead of his hip a
 * body with a 0x1000 hull (_dec mode 2, then the moving ones).  Is it an
 * ordinary enemy (FUN_8c05b92a, ai+0x28 == 0), ctx+0x29c = him and the flag
 * S[0x24] = 1: the gun goes DOWN, no shot -- the muzzle is 92 ahead, he
 * would fire from behind the man.  With the gun down (ctx+0x108 == 0) the
 * fire button pushes him or, from behind, kills him silently.
 * HH_CLOSE_ENEMY_OLD=1 = alt.  -1 = nobody. */
static int s_close = -1;
int asb_enemy_ordinary(int i);
int asb_enemy_index_for_object(int obj_slot);
int asb_get_player_slot(void);
static int close_enemy(const GameObject *hero)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CLOSE_ENEMY_OLD"); old = (e && e[0] == '1'); }
    if (old || !hero) return -1;
    float fx, fz, y = hero->pos[1] + hero_hip_height();
    obj_forward_from_yaw(hero->rot[1], &fx, &fz);
    float a[3] = { hero->pos[0], y, hero->pos[2] };
    float b[3] = { a[0] + fx * 90.0f, y, a[2] + fz * 90.0f };
    ActHit h; memset(&h, 0, sizeof h);
    if (asb_dec_query_segment_rom(a, b, 2, 0x1000u, &h)) return -1;
    int o = projectile_body_on_segment(a, b, 0x1000u, asb_get_player_slot(), -1);
    int i = o >= 0 ? asb_enemy_index_for_object(o) : -1;
    return i >= 0 && asb_enemy_ordinary(i) ? i : -1;
}
int hero_aim_pose_close_enemy(void) { return s_close; }
int hero_aim_pose_gun_down(void) { return s_m <= 0.0f; }      /* ctx+0x108 == 0 */
int hero_aim_pose_gun_wall(void) { return s_gun_wall; }
/* (1823) ctx+0x188 == 1 with a clip that is not the crouch: he is in another
 * hero state (stumble, roll ...), whose tick does not park a press */
float hero_aim_pose_body_weight(void) { return s_body; }
int hero_action_slot_taken(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ACTION_GATE_OLD"); old = e && e[0] == '1'; }
    /* (1929) s_body rises one picture after the action began: a throw and a roll
     * (or getting up) begun in the same picture both went through */
    return !old && (s_body > 0.0f || hero_grenade_busy() || hero_mine_busy() || hero_hit_running());
}
int hero_aim_pose_body_clear(void) { return s_body <= 0.0f || s_body_crouch; }
int hero_aim_pose_body_busy(void) { return s_body >= 1.0f && !s_body_crouch; }

/* FUN_8c0fef54 */
static void spring(float T, float S, float R, float G)
{
    float r = R * G;
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    if (T > s_m) { s_m += S * G; if (s_m > T) s_m = T; }
    else         { s_m -= S * G; if (s_m < T) s_m = T; }
    s_v += (s_m - s_v) * r;
}

void hero_aim_pose_fire(void)
{
    s_fire_t = 0.0f;
    s_hold = AIM_HOLD_S;
}

static const AoaClip *find_clip(const GameObject *obj, const char *name)
{
    if (!name || !obj || !obj->anim) return NULL;
    for (int ci = 0; ci < obj->anim->clip_count; ci++)
        if (strcasecmp(obj->anim->clips[ci].name, name) == 0) return &obj->anim->clips[ci];
    return NULL;
}

/* (797) the reload clip of the weapon row, by name (weapon_table.c) */
static const char *reload_clip_name(void)
{
    static const char *const k[] = { NULL, "GUN_RELOAD", "GUN_RELOAD", "GUN_RELOAD",
        "MP5_RELOAD", "SPAS_RELOAD", "ML_RELOAD", NULL, NULL, NULL, "GUN_RELOAD" };
    int w = hero_weapon_current();
    return (w >= 0 && w < 11) ? k[w] : NULL;
}

/* FUN_8c10fc30 0x8c10fc9c..: the fade of the reload layer */
static float reload_weight(void)
{
    if (s_reload_f < 0.0f || s_reload_len <= 0) return 0.0f;
    int f = (int)s_reload_f;
    if (f < 3) return (float)(f + 1) * 0.25f;                       /* 0x8c10fd8c */
    if (f > s_reload_len - 7) return (float)(s_reload_len - f) * 0.14285715f;   /* 0x8c10fd90 */
    return 1.0f;
}

int   hero_aim_pose_up(void)     { return s_v > 0.99f; }
float hero_aim_pose_weight(void) { return s_v; }

/* (1119) THE HERO'S WIGGLE.  FUN_8c10fc30 0x8c10fef2..0x8c1101ce builds,
 * over slots 0..14, the WIGGLE pose of the weapon row (+24, table
 * 0x8c15213c) with pose_wiggle's formula: phase ctx+0x110 (= ctx+0x2c +
 * 0.25, 0x8c1058ea), the swing scaled by ctx+0xe4 < 0 ? 0.5 : 0.75 - 0.25 *
 * ctx+0xec, laid on frame 1 by min(1, sqrt(e4^2 + (e8/2)^2)).  The aim
 * layer goes over it with ctx+0x104 (0x8c110386..ae), and the whole stack
 * over the locomotion pose with ctx+0xfc * max(1 - ctx+0x328, reload fade,
 * fire fade) (0x8c110514..0x8c110552) -- nothing at all while ctx+0xfc
 * is 0 (0x8c10feec).  So with the trigger held and no lock the gun comes
 * to the ready and swings with the steps; the port showed the walk clip
 * alone until a lock pulled the aim pose up.  ctx+0xe4/+0xe8/+0xec step
 * 0.3 a tick (0x8c104d34.., 0x8c104e84..); the port sets their targets
 * from its gait clip: WALK* 1 forward, RUN 1 forward and run, STRAFE* 1
 * side.  HH_HERO_WIGGLE=0 = alt. */
static int hero_wiggle_on(void)
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("HH_HERO_WIGGLE"); on = !(v && v[0] == '0'); }
    return on;
}
static void wig_step(float *x, float t, float g)
{
    float k = 0.3f * g;
    if (*x > t) { *x += (k > 1.0f ? 1.0f : k) * (t - *x); if (t == 0.0f && *x < 0.01f) *x = 0.0f; }
    else        { *x += k; if (*x > t) *x = t; }
}
#include "hero_gait.h"
static void wiggle_tick(const GameObject *hero, float g)
{
    const AoaClip *c = (hero->anim && hero->anim_clip >= 0 && hero->anim_clip < hero->anim->clip_count)
                     ? &hero->anim->clips[hero->anim_clip] : NULL;
    float tf = 0.0f, ts = 0.0f, tr = 0.0f;
    if (c && !hero->anim_frozen) {
        if (strncmp(c->name, "STRAFE", 6) == 0)      ts = 1.0f;
        else if (strncmp(c->name, "RUN", 3) == 0)    { tf = 1.0f; tr = 1.0f; }
        else if (strstr(c->name, "WALK"))            tf = 1.0f;
        if ((tf > 0.0f || ts > 0.0f) && c->frame_count > 1 && c->fps > 0) {
            float n = (float)c->frame_count;
            float p = fmodf(hero->anim_time * (float)c->fps, n) / n;
            if (p < 0.0f) p += 1.0f;
            if (hero_gait_on()) p = hero_gait_phase(hero);         /* (1850) */
            p += 0.25f;
            s_wig_phase = p >= 1.0f ? p - 1.0f : p;
        }
    }
    wig_step(&s_wig_fwd, tf, g);
    wig_step(&s_wig_side, ts, g);
    wig_step(&s_wig_run, tr, g);
    if (hero_gait_on() && tf > 0.0f) { s_wig_fwd = hero_gait_walk(); s_wig_run = hero_gait_run(); }   /* (1849) the values themselves */
}

float hero_aim_pose_side(void)    { return s_wig_side; }
float hero_aim_pose_forward(void) { return s_wig_fwd; }
float hero_aim_pose_run(void)     { return s_wig_run; }   /* ctx+0xec (1734) */

void hero_aim_pose_tick(const GameObject *hero, float aim, float g)
{
    if (g <= 0.0f || !hero) return;
    /* (1769) 0x8c103f48..0x8c104070: the sounds of the gun coming up (ctx+0xfc
     * crosses 0.2; not at the wall, ctx+0x328, unless peeking, ctx+0x158) and
     * going down (below 0.9 again). */
    if (aim > 0.2f && s_aim <= 0.2f && (hero_wall_contact() == 0.0f || hero_wall_peek_dir() != 0)) {
        int wp = hero_weapon_current();
        hero_rustle(hero, 0, 0.2f);
        pos_audio_emitter_start("WalkSounds\\Jack\\ArmWoosh", hero->pos[0], hero->pos[1] + 80.0f, hero->pos[2], 0.0f, 1000.0f, 0.1f, 0, 1);
        if (wp != 0 && wp != 7 && wp != 8 && wp != 9) 
            pos_audio_emitter_start("Weapons\\CockHammer", hero->pos[0], hero->pos[1] + 80.0f, hero->pos[2], 0.0f, 1000.0f, 0.2f, 0, 1);   /* 0x8c14aea4 */
        if (getenv("HH_WEAPON_TRACE")) fprintf(stderr, "[weapon] Waffe %d hoch: ArmWoosh, CockHammer\n", wp);
    } else if (aim < 0.9f && s_aim > 0.9f) {
        hero_rustle(hero, 1, 0.3f);                      /* 0x8c14aec8 */
    }
    s_aim = aim;
    wiggle_tick(hero, g);                                /* (1119) */
    {   /* (1131) 170 / ((fps>>1) * 120) a tick; (1864) crouched the turning clip
         * runs at 238 * (1.5 - 0.5 * ctx+0xfc) (0x8c10c884..0x8c10c8a2), mixed in
         * with |ctx+0xe0| */
        float r = 170.0f;
        if (hero_crouch_active() && !turn_step_old()) {
            float e = fabsf(hero_turn_steer());
            r += (238.0f * (1.5f - 0.5f * s_aim) - r) * (e > 1.0f ? 1.0f : e);
        }
        s_turn_ph += r / (30.0f * 120.0f) * g;
    }
    s_turn_ph -= floorf(s_turn_ph);
    {   /* (1130) THE FULL-BODY MASK, FUN_8c10fc30 0x8c10febe..0x8c10fee2:
         * S[0x10] *= 1 - ctx+0x188 unless ctx+0x194 == 24 (JACK.AAD row 24 =
         * CROUCH) -- ctx+0x188 is the weight of a full-body action (obj_use.h),
         * the twin of the enemy's ai+0x108 (1125).  The port has no single
         * field: the roll, the crouch transition, a scripted action, the
         * stealth attack and every anim_once clip (grenade, mine, heavy hit)
         * count; stepped 1/3 a tick like the enemy's.  HH_HERO_BODY_MASK=0 = alt. */
        static int on = -1;
        if (on < 0) { const char *v = getenv("HH_HERO_BODY_MASK"); on = !(v && v[0] == '0'); }
        const char *cn = (hero->anim && hero->anim_clip >= 0 && hero->anim_clip < hero->anim->clip_count)
                       ? hero->anim->clips[hero->anim_clip].name : "";
        s_body_crouch = strcmp(cn, "CROUCH") == 0 || strcmp(cn, "CROUCH_HW") == 0;
        int busy = on && (hero_roll_active() || hero_crouch_busy() || hero_action_active() || hero_stealth_busy() ||
                          (hero->anim_once && !s_body_crouch));
        s_body += (busy ? 1.0f : -1.0f) * g / 3.0f;
        s_body = s_body < 0.0f ? 0.0f : s_body > 1.0f ? 1.0f : s_body;
    }
    int locked = hero_target_locked();
    ObjectManager *mgr = objman_get_global();
    GameObject *t = (mgr && locked >= 0 && locked < mgr->count) ? mgr->slots[locked] : NULL;

    int w = hero_weapon_current();
    int blocked = (w == 7 || w == 8 || w == 9);          /* 0x8c10f4cc: no layer for these */
    {   /* (1823) */
        int was = s_gun_wall;
        s_gun_wall = hero_run_factor() > 0.0f && !(s_pending && s_fire_t >= 0.0f) && gun_at_wall(hero, w);
        if (s_gun_wall) blocked = 1;
        int cw = s_close;                                /* (1831) */
        s_close = hero_run_factor() > 0.0f ? close_enemy(hero) : -1;
        if (s_close >= 0 && !(s_pending && s_fire_t >= 0.0f)) blocked = 1;
        if (s_close != cw && getenv("HH_AIM_TRACE"))
            fprintf(stderr, "[aim] Gegner vor der Waffe: %d (vorher %d), Bild %u, Jack (%.0f %.0f) Gier %.2f Gewicht %.2f\n", s_close, cw, (unsigned)kmyGetFrameCount(), hero->pos[0], hero->pos[2], hero->rot[1], s_v);
        if (s_gun_wall != was && getenv("HH_AIM_TRACE"))
            fprintf(stderr, "[aim] Waffe %s (%.0f, %.0f, %.0f) Gier %.2f\n", s_gun_wall ? "an der Wand: gesenkt" : "wieder frei",
                    hero->pos[0], hero->pos[1], hero->pos[2], hero->rot[1]);
    }
    if (blocked) {
        spring(0.0f, 0.2f, 0.2f, g);
    } else if (t) {
        spring(1.0f, 0.4f, 0.6f, g);
        /* ctx+0x23c: the pitch from the eye to the lock, up positive */
        /* (1709) 0x8c10e2d4..0x8c10e3a4: from Jack's axis at the height of the
         * WEAPON matrix ctx+0x1c8 (last frame's) to the target's object matrix
         * (the hip for a figure) + the record's offset.  Before: feet + 80 to
         * feet + offset.  HH_AIM_PITCH_OLD=1 = alt. */
        static int pold = -1;
        if (pold < 0) { const char *v = getenv("HH_AIM_PITCH_OLD"); pold = (v && v[0] == '1'); }
        float E[3] = { hero->pos[0], hero->pos[1] + AIM_EYE_Y, hero->pos[2] };
        float ty = t->pos[1] + hero_target_aim_height();
        const AOBModel *hm = hero->aob_model;
        int hn = (hm && !pold) ? hm->slot_to_node[AIM_WEAPON_SLOT] : -1;
        if (hn >= 0 && hn < hm->node_count) {
            float wy = hm->nodes[hn].world_matrix[7];
            if (wy - hero->pos[1] > 10.0f && wy - hero->pos[1] < 250.0f) {
                E[1] = wy;
                ty = hero_target_base_y(t, hero_target_locked_class()) + hero_target_aim_height();
            }
        }
        float dx = t->pos[0] - E[0], dz = t->pos[2] - E[2];
        float pitch = atan2f(ty - E[1], sqrtf(dx * dx + dz * dz));
        if (!pold) hero_target_aim_angles(&pitch, NULL, NULL);   /* (1820) with lead and filter */
        s_height = weapon_aim_height(pitch);
    } else {
        if (s_pending || s_hold > 0.0f) {
            if (s_hold > 0.0f) s_hold -= g / 30.0f;
            spring(1.0f, 0.4f, 0.6f, g);
        } else {
            spring(0.0f, 0.2f, 0.2f, g);
        }
        s_height *= powf(AIM_PITCH_DECAY, g);
    }

    /* (1542) the lock ctx+0x11c counts logic ticks: 30 or 25 a second */
    if (s_refire > 0.0f) { s_refire -= g * (float)video_tick_rate() / 30.0f; if (s_refire < 0.0f) s_refire = 0.0f; }
    /* ctx+0x118: the fire clip runs once on the layer */
    if (s_fire_t >= 0.0f) {
        float before_t = s_fire_t;
        s_fire_t += g / 30.0f;
        /* (803) the hero tick 0x8c10a9cc..0x8c10aa68: for the Spas only,
         * fire frame ctx+0x118 == trunc(0.5 + 20 * G) plays group 5 slot 1
         * = Weapons\ShotgunReload (the pump) at gain 0.5 on the hero's
         * emitter -- the other weapons' cases are empty */
        if (hero_weapon_current() == 5 && before_t < 20.0f / 30.0f && s_fire_t >= 20.0f / 30.0f) {
            int h = HERO_EMIT("Weapons\\ShotgunReload", hero, 0.5f);
            if (getenv("HH_WEAPON_TRACE"))
                fprintf(stderr, "[weapon] fire frame 20: Weapons\\ShotgunReload gain 0.50 -> source %d\n", h);
        }
        float len = 0.0f;
        if (hero->anim) {
            const char *n = weapon_fire_clip(AIM_WEAPON, 0.0f);
            for (int ci = 0; n && ci < hero->anim->clip_count; ci++)
                if (strcasecmp(hero->anim->clips[ci].name, n) == 0) {
                    const AoaClip *c = &hero->anim->clips[ci];
                    /* (1541) FUN_8c10ee2c 0x8c10f86e..0x8c10f876: the fire
                     * clip ends when ctx+0x118 (+1 a hero tick) reaches
                     * frame_count - 1, not frame_count.  Live (PAL): MP5 2,
                     * Spas 33 ticks = (frames * 25/30) - 1.  HH_FIRE_LEN_OLD=1 = alt. */
                    static int lold = -1;
                    if (lold < 0) { const char *v = getenv("HH_FIRE_LEN_OLD"); lold = (v && v[0] == '1'); }
                    int fc = c->frame_count;
                    /* (1542) at 50 Hz aoa_loader already hands out the second
                     * ANIM block, the 25-Hz take ((1232): MP5 3, Spas 34 frames
                     * @ 25 fps), so length - 1 in its own frames is the PAL rule */
                    float rate = (float)c->fps;
                    if (!lold) fc -= 1;
                    if (fc < 1) fc = 1;
                    len = rate > 0.0f ? (float)fc / rate : 0.0f;
                    {   static int shown = 0;
                        if (getenv("HH_WEAPON_TRACE") && shown < 4) { shown++;
                            fprintf(stderr, "[weapon] fire clip %s: %d frames @ %.1f fps\n", n, c->frame_count, (double)c->fps); } }
                    break;
                }
        }
        if (s_fire_t >= len) {
            s_fire_t = -1.0f;
            {   const WeaponClips *wc = weapon_clips(hero_weapon_current());
                s_refire = wc ? (float)((wc->flags >> 24) & 0xffu) : 0.0f; }
            int sz = hero_weapon_magazine_size(hero_weapon_current());
            if (sz == 1 || sz == -1) hero_weapon_reload();   /* 0x8c10f8c0 */
        }
    }

    /* (797) the reload layer's frame, FUN_8c100b8c: +1 a frame, done at the
     * clip's length -- then ctx+0x130 and ctx+0x128 are cleared (0x8c110494) */
    if (hero_weapon_reloading()) {
        const AoaClip *rc = find_clip(hero, reload_clip_name());
        s_reload_len = rc ? rc->frame_count : 0;
        float before = s_reload_f;
        if (s_reload_f < 0.0f) s_reload_f = 0.0f;
        else s_reload_f += g * video_mark_rate() / 30.0f;      /* (1964) */
        /* (801) FUN_8c1022c8 0x8c1025d2..0x8c102c70: per weapon, the reload
         * frame ctx+0x134 against trunc(0.5 + n * G) (G = 0x8c147b38 = 1.0),
         * then FUN_8c0d5204(emitter[ctx+0x398], cache[group], slot, {k}, 1)
         * with ctx+0x398 stepping round the 4 emitters at ctx+0x39c.  Groups
         * (docs/formats.md): 0 = EmptyFire, CockHammer, RemoveClip, InsertClip;
         * 3 = Mp5_Shot, Mp5_Shot_Mec, Mp5_Reload; 5 = ShotGunShot,
         * ShotgunReload.  (802) k IS THE GAIN: with flag bit 0 set
         * FUN_8c0d5204 copies {k}+0x10 into instance +0x28, the gain
         * FUN_8c0d707c scales by (docs/formats.md); without it +0x28 = 1.0 --
         * which is the shot's case (flags 2, 0x8c1008b4).  0.3, 0.2 for
         * Mp5_Reload, 0.5 for ShotgunReload.
         * The Spas also swaps its model: frame 1 hides Wp_Spas (+0x04) and
         * shows Wp_Spas_Second (+0x10), frame 69 the reverse (0x8c102a10..,
         * FUN_8c0ffe74 with 0 / 0xff). */
        int w = hero_weapon_current();
        static const struct { int w, f; const char *n; float gain; } k[] = {
            { 1, 10, "Weapons\\RemoveClip", 0.3f }, { 1, 24, "Weapons\\InsertClip", 0.3f },   /* 1,2,3,10 */
            { 4,  7, "Weapons\\RemoveClip", 0.3f }, { 4, 36, "Weapons\\InsertClip", 0.3f },
            { 4, 48, "Weapons\\Mp5_Reload", 0.2f },
            { 5, 28, "Weapons\\InsertClip", 0.3f }, { 5, 44, "Weapons\\InsertClip", 0.3f },
            { 5, 68, "Weapons\\ShotgunReload", 0.5f },
            { 6, 12, "Weapons\\RemoveClip", 0.3f }, { 6, 51, "Weapons\\InsertClip", 0.3f },
            { 6, 65, "Weapons\\CockHammer", 0.3f },
        };
        int row = (w == 2 || w == 3 || w == 10) ? 1 : w;
        for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++)
            if (k[i].w == row && before < (float)video_mark(k[i].f) && s_reload_f >= (float)video_mark(k[i].f)) {
                int h = HERO_EMIT(k[i].n, hero, k[i].gain);
                if (getenv("HH_WEAPON_TRACE"))
                    fprintf(stderr, "[weapon] reload frame %d: %s gain %.2f -> source %d\n", k[i].f, k[i].n, k[i].gain, h);
            }
        if (w == 5) {
            GameObject *ho = (GameObject *)hero;
            if (before < 1.0f && s_reload_f >= 1.0f) {
                hero_weapon_show_field(ho, 5, 0x04, 0); hero_weapon_show_field(ho, 5, 0x10, 1);
            }
            if (before < (float)video_mark(69) && s_reload_f >= (float)video_mark(69)) {
                hero_weapon_show_field(ho, 5, 0x04, 1); hero_weapon_show_field(ho, 5, 0x10, 0);
            }
            if (getenv("HH_WEAPON_TRACE") && ((before < 1.0f && s_reload_f >= 1.0f) || (before < 69.0f && s_reload_f >= 69.0f)))
                fprintf(stderr, "[weapon] reload frame %d: Wp_Spas %s, Wp_Spas_Second %s\n",
                        s_reload_f >= 69.0f ? 69 : 1, s_reload_f >= 69.0f ? "on" : "off", s_reload_f >= 69.0f ? "off" : "on");
        }
        if (s_reload_len <= 0 || s_reload_f >= (float)s_reload_len) {
            s_reload_f = -1.0f;
            s_pending = 0;
            hero_weapon_reload_done();
        }
    } else s_reload_f = -1.0f;

    static int tr = -1;
    if (tr < 0) tr = getenv("HH_AIM_POSE_TRACE") ? 1 : 0;
    if (tr) {
        static int fr = 0;
        if ((++fr % 30) == 0)
            fprintf(stderr, "[aimpose] aim %.2f lock %d weight %.3f (m %.2f) height %+.2f hold %.2f fire %.2f reload %.0f/%d (%.2f) mag %d\n",
                    aim, locked, s_v, s_m, s_height, s_hold, s_fire_t, s_reload_f, s_reload_len, reload_weight(), hero_weapon_magazine());
    }
}

static void slerp4(float *o, const float *a, const float *b, float t)
{
    float dot = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
    float c[4] = { b[0], b[1], b[2], b[3] };
    if (dot < 0) { dot = -dot; c[0] = -c[0]; c[1] = -c[1]; c[2] = -c[2]; c[3] = -c[3]; }
    if (dot > 0.9999f) {
        float n = 0.0f;
        for (int k = 0; k < 4; k++) { o[k] = a[k] + t * (c[k] - a[k]); n += o[k] * o[k]; }
        n = 1.0f / sqrtf(n);
        for (int k = 0; k < 4; k++) o[k] *= n;
        return;
    }
    float th = acosf(dot), s = sinf(th);
    float s0 = sinf((1 - t) * th) / s, s1 = sinf(t * th) / s;
    for (int k = 0; k < 4; k++) o[k] = a[k] * s0 + c[k] * s1;
}

/* FUN_8c07eb2c for one bone: the keyframe at a time, frame-interpolated */
static int sample(const GameObject *obj, const char *name, int slot, float t, float q[4])
{
    if (!name || !obj->anim) return 0;
    const AoaClip *c = NULL;
    for (int ci = 0; ci < obj->anim->clip_count; ci++)
        if (strcasecmp(obj->anim->clips[ci].name, name) == 0) { c = &obj->anim->clips[ci]; break; }
    if (!c || !c->keyframes || slot >= c->bone_count || c->frame_count <= 0) return 0;
    float ff = (t > 0.0f ? t : 0.0f) * (float)c->fps;
    int fa = (int)ff, fb;
    if (fa >= c->frame_count) fa = c->frame_count - 1;
    fb = fa + 1 < c->frame_count ? fa + 1 : fa;
    float fr = ff - (float)fa;
    if (fr < 0.0f) fr = 0.0f;
    if (fr > 1.0f) fr = 1.0f;
    const AoaBoneKeyframe *ka = &c->keyframes[slot * c->frame_count + fa];
    const AoaBoneKeyframe *kb = &c->keyframes[slot * c->frame_count + fb];
    float a[4] = { ka->qx, ka->qy, ka->qz, ka->qw }, b[4] = { kb->qx, kb->qy, kb->qz, kb->qw };
    if (a[0]*a[0] + a[1]*a[1] + a[2]*a[2] + a[3]*a[3] < 0.001f) return 0;
    if (fa == fb || fr < 0.001f) { memcpy(q, a, sizeof(a)); return 1; }
    slerp4(q, a, b, fr);
    return 1;
}

static void aim_layer(const GameObject *obj, int slot,
                      float *qx, float *qy, float *qz, float *qw);

/* (1124) THE HERO'S STACK AS THE ROM BUILDS IT (FUN_8c10fc30):
 *     L   = WIGGLE -> aim (ctx+0x104) -> RELOAD (fade)     0x8c10fef2..0x8c11046a
 *     buf = slerp(pose, L, fc * max(1 - wall, reload, fire))     0x8c110552
 *     buf = 15 % toward the hit poses                       0x8c110562..0x8c1106a6
 *     pose: pose_split_upper with S[0x10] = max(fc * (1 - wall), ctx+0x2e4),
 *           at a wall also max with the reload fade and fc  0x8c10fc88..0x8c10fee2
 * The reload and the flinch sit IN the buffer: with the gun down (fc = 0)
 * the reload does not show, the flinch carries itself by its envelope,
 * and neither turns root or pelvis.  The port laid both on after the stack,
 * on slots 0..14.  HH_HERO_STACK=0 = alt. */
static int hero_flinch_target(const GameObject *obj, int slot, float x[4], float *k, float *env)
{
    int pa, pb; float pw;
    if (!hero_hit_pose_state(&pa, &pb, &pw, env)) return 0;
    float qa[4], qb[4];
    int ha = pa && sample(obj, hero_hit_pose_name(pa), slot, 0.0f, qa);
    int hb = pb && sample(obj, hero_hit_pose_name(pb), slot, 0.0f, qb);
    *k = 0.15f;
    if (ha && hb)  slerp4(x, qa, qb, pw);
    else if (hb) { memcpy(x, qb, 4 * sizeof(float)); *k *= pw; }
    else if (ha) { memcpy(x, qa, 4 * sizeof(float)); *k *= 1.0f - pw; }
    else return 0;
    return 1;
}
static void hero_stack_split(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw)
{
    float base[4] = { *qx, *qy, *qz, *qw }, buf[4], L[4], out[4];
    memcpy(buf, base, sizeof buf);
    float wall = hero_wall_contact(), rw = reload_weight();
    float s0 = 1.0f - wall;
    if (rw > s0) s0 = rw;
    if (s_pending && s0 < 1.0f) s0 = 1.0f;
    if (s_aim > 0.0f) {
        const char *wc = weapon_wiggle_clip(AIM_WEAPON);
        float side = 0.5f * s_wig_side, ww = sqrtf(s_wig_fwd * s_wig_fwd + side * side);
        if (!(wc && pose_wiggle(obj, slot, wc, s_wig_phase, s_wig_fwd, s_wig_run, ww > 1.0f ? 1.0f : ww, L)))
            memcpy(L, base, sizeof L);
        aim_layer(obj, slot, &L[0], &L[1], &L[2], &L[3]);
        float rq[4];
        if (rw > 0.0f && sample(obj, reload_clip_name(), slot, s_reload_f / video_mark_rate(), rq))
            slerp4(L, L, rq, rw > 1.0f ? 1.0f : rw);
        pose_slerp(buf, base, L, s_aim * s0);
    }
    float x[4], k = 0.0f, env = 0.0f;
    if (hero_flinch_target(obj, slot, x, &k, &env)) slerp4(buf, buf, x, k);
    float w2 = s_aim * (1.0f - wall);
    if (env > w2) w2 = env;
    if (wall != 0.0f) { if (rw > w2) w2 = rw; if (s_aim > w2) w2 = s_aim; }
    if (!s_body_crouch) w2 *= 1.0f - s_body;             /* (1130) */
    static float cache[4][4];
    pose_split_upper(slot, base, buf, 1.0f, w2 > 1.0f ? 1.0f : w2, cache, out);
    if (slot == 8 && getenv("HH_HERO_WIGGLE_TRACE")) {
        static int n = 0;
        if (n++ % 30 == 0) {
            float d = fabsf(base[0]*out[0] + base[1]*out[1] + base[2]*out[2] + base[3]*out[3]);
            fprintf(stderr, "[aim] Jack Stapel: Zielfaktor %.2f Wand %.2f Nachladen %.2f Huelle %.2f Koerper %.2f vor %.2f Phase %.2f Ziel %.2f -> Knochen 8 um %.1f Grad\n",
                    s_aim, wall, rw, env, s_body, s_wig_fwd, s_wig_phase, s_v, 2.0f * acosf(d > 1.0f ? 1.0f : d) * 57.29578f);
        }
    }
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
}
static int hero_stack_on(void)
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("HH_HERO_STACK"); on = !(v && v[0] == '0'); }
    return on && pose_split_on() && hero_wiggle_on();
}

/* (1131) THE HERO'S TURNING STEP, FUN_8c10c266 0x8c10c6a8..0x8c10c8d4 and
 * 0x8c10d83e..0x8c10d868 -- the twin of the enemy's (1126): while
 * |ctx+0xe4| < 0.9 and the steer value ctx+0xe0 is not 0, a pose
 *     STAND frame 0 (row 0) + WALK (row 4) by 0.45, phase 170 / ((fps>>1)*120)
 *     crouched (ctx+0x1fc): CROUCH_STAND (row 26) + CROUCH_STAND_ROTATE,
 *     reversed for a positive steer
 * goes on the gait pose with 1 - (1 - |ctx+0xe0|)^3, the whole body.  So
 * Jack treads round when he turns on the spot.  The steer value is
 * hero_turn.h's (the DC derivation); ctx+0xe4 is wiggle_tick's forward
 * share.  HH_HERO_TURN_STEP=0 = alt. */
static void hero_turn_step_bone(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw)
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("HH_HERO_TURN_STEP"); on = !(v && v[0] == '0'); }
    float e0 = hero_turn_steer();
    if (!on || e0 == 0.0f || fabsf(s_wig_fwd) >= 0.9f || hero_roll_active()) return;   /* (1955) the roll's weight is 1 */
    int cr = hero_crouch_active();
    char b0[32], b1[32];
    const char *n0 = weapon_clip_variant(cr ? "CROUCH_STAND" : "STAND", AIM_WEAPON, b0, sizeof b0);
    const char *n1 = weapon_clip_variant(cr ? "CROUCH_STAND_ROTATE" : "WALK", AIM_WEAPON, b1, sizeof b1);
    float q[4], qs[4];
    if (!sample(obj, n0, slot, 0.0f, q)) return;
    const AoaClip *c = NULL;
    for (int ci = 0; obj->anim && ci < obj->anim->clip_count; ci++)
        if (strcasecmp(obj->anim->clips[ci].name, n1) == 0) { c = &obj->anim->clips[ci]; break; }
    if (c && c->frame_count > 1 && c->fps > 0) {
        /* (1864) the clip's weight: 0.45 standing (0x8c10c706), but crouched it is
         * |ctx+0xe0| itself (0x8c10c83c); the 0.45 there made his legs jerk some
         * nine times too far at every small correction of the aim.  Phase with
         * the clip's sync number, as in hero_gait.h. */
        float k = 0.45f, ph = (cr && e0 > 0.0f) ? 1.0f - s_turn_ph : s_turn_ph;
        float t = ph * (float)(c->frame_count - 1) / (float)c->fps;
        if (!turn_step_old()) {
            if (cr) k = fabsf(e0) > 1.0f ? 1.0f : fabsf(e0);
            t = hero_gait_frac(c->name, c->frame_count, s_turn_ph, cr && e0 > 0.0f) * (float)c->frame_count / (float)c->fps;
        }
        if (sample(obj, n1, slot, t, qs))
            slerp4(q, q, qs, k);
    }
    float a = 1.0f - fabsf(e0 > 1.0f ? 1.0f : e0 < -1.0f ? -1.0f : e0);
    float w = 1.0f - a * a * a;
    /* (2028) the clip of a full-body action is pushed AFTER the turning step,
     * with ctx+0x188 (0x8c10d95c..0x8c10d978), and states 4/5 (push, silent
     * attack) play nothing but their clip (0x8c108400..0x8c108434).  The port
     * laid the step on top: whoever grabbed a guard while aiming still steered
     * towards the lock, and the arm round the neck faded into STAND.
     * HH_TURN_OVER_BODY_OLD=1 = alt. */
    static int bold = -1;
    if (bold < 0) { const char *v = getenv("HH_TURN_OVER_BODY_OLD"); bold = v && v[0] == '1'; }
    if (!bold && !s_body_crouch) w *= 1.0f - s_body;
    float base[4] = { *qx, *qy, *qz, *qw }, out[4];
    slerp4(out, base, q, w);
    if (slot == 15 && getenv("HH_HERO_TURN_TRACE")) {
        static int n = 0;
        if (n++ % (getenv("HH_HERO_TURN_TRACE")[0] == '2' ? 1 : 10) == 0) fprintf(stderr, "[aim] Jack Drehschritt: Lenkwert %.2f vor %.2f Gewicht %.2f (%s + %s)\n", e0, s_wig_fwd, w, n0, n1);
    }
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
}

void hero_aim_pose_bone(const GameObject *obj, int slot,
                        float *qx, float *qy, float *qz, float *qw)
{
    if (slot < 0 || !hero_aim_pose_enabled()) return;
    int ps = asb_get_player_slot();
    if (ps < 0 || objman_get(objman_get_global(), ps) != obj) return;
    hero_turn_step_bone(obj, slot, qx, qy, qz, qw);      /* (1131) every slot, under the weapon layer */
    hero_roll_bone(obj, slot, qx, qy, qz, qw);           /* (1955) 0x8c10d95c: pushed after the turning step (0x8c10d86a) */
    if (slot > AIM_BONE_LAST) return;
    if (hero_stack_on()) { hero_stack_split(obj, slot, qx, qy, qz, qw); return; }   /* (1124) */
    {   /* (1119) WIGGLE under the aim layer, the stack by ctx+0xfc */
        const char *wc = weapon_wiggle_clip(AIM_WEAPON);
        float L[4], base[4] = { *qx, *qy, *qz, *qw };
        float side = 0.5f * s_wig_side, ww = sqrtf(s_wig_fwd * s_wig_fwd + side * side);
        if (hero_wiggle_on() && s_aim > 0.0f && wc &&
            pose_wiggle(obj, slot, wc, s_wig_phase, s_wig_fwd, s_wig_run, ww > 1.0f ? 1.0f : ww, L)) {
            aim_layer(obj, slot, &L[0], &L[1], &L[2], &L[3]);
            float k = 1.0f - hero_wall_contact(), rw = reload_weight();
            if (rw > k) k = rw;
            if (s_pending && k < 1.0f) k = 1.0f;
            float out[4];
            static float split_cache[4][4];
            if (pose_split_on()) pose_split_upper(slot, base, L, s_aim * k, s_aim, split_cache, out);   /* (1121) */
            else pose_slerp(out, base, L, s_aim * k);
            if (slot == 8 && getenv("HH_HERO_WIGGLE_TRACE")) {
                static int n = 0;
                if (n++ % 30 == 0) {
                    float d = fabsf(base[0]*out[0] + base[1]*out[1] + base[2]*out[2] + base[3]*out[3]);
                    fprintf(stderr, "[aim] Jack Wackeln %s: Zielfaktor %.2f vor %.2f seit %.2f Lauf %.2f Phase %.2f Ziel %.2f -> Knochen 8 um %.1f Grad\n",
                            wc, s_aim, s_wig_fwd, s_wig_side, s_wig_run, s_wig_phase, s_v,
                            2.0f * acosf(d > 1.0f ? 1.0f : d) * 57.29578f);
                }
            }
            *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
        } else {
            if (slot == 8 && getenv("HH_HERO_WIGGLE_TRACE") && s_aim > 0.0f) {
                static int m = 0;
                if (m++ % 60 == 0) fprintf(stderr, "[aim] Jack Wackeln aus: Clip %s %s\n", wc ? wc : "(keiner)",
                                           wc && !obj->anim ? "ohne Animation" : "nicht geladen?");
            }
            aim_layer(obj, slot, qx, qy, qz, qw);
        }
    }
    /* (797) the reload layer over it, 0x8c1103b2..: RELOAD at ctx+0x134 with
     * the fade -- independent of the aim factor */
    /* (1022) the hit flinch, 0x8c110562..0x8c1106a6: the layer moves 15 %
     * toward the hit poses (lerped by ctx+0x2ec) and goes on with the
     * envelope ctx+0x2e4 -- FUN_8c08ef88 mode 3 at 0x8c110790 */
    {
        int pa, pb; float pw, env;
        if (hero_hit_pose_state(&pa, &pb, &pw, &env)) {
            float qa[4], qb[4], x[4], k = 0.15f;
            int ha = pa && sample(obj, hero_hit_pose_name(pa), slot, 0.0f, qa);
            int hb = pb && sample(obj, hero_hit_pose_name(pb), slot, 0.0f, qb);
            int ok = 1;
            if (ha && hb)  slerp4(x, qa, qb, pw);
            else if (hb) { memcpy(x, qb, sizeof x); k *= pw; }
            else if (ha) { memcpy(x, qa, sizeof x); k *= 1.0f - pw; }
            else ok = 0;
            if (ok) {
                float base[4] = { *qx, *qy, *qz, *qw }, layer[4], out[4];
                slerp4(layer, base, x, k);
                slerp4(out, base, layer, env > 1.0f ? 1.0f : env);
                if (slot == 2 && getenv("HH_FLINCH_TRACE")) {
                    float d = fabsf(base[0]*out[0] + base[1]*out[1] + base[2]*out[2] + base[3]*out[3]);
                    fprintf(stderr, "[flinch] Posen %d->%d w %.2f Huelle %.2f: Knochen 2 um %.2f Grad\n",
                            pa, pb, pw, env, 2.0f * acosf(d > 1.0f ? 1.0f : d) * 57.29578f);
                }
                *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
            }
        }
    }
    float rw = reload_weight();
    float rq[4];
    if (rw > 0.0f && sample(obj, reload_clip_name(), slot, s_reload_f / video_mark_rate(), rq)) {
        float base[4] = { *qx, *qy, *qz, *qw }, out[4];
        slerp4(out, base, rq, rw > 1.0f ? 1.0f : rw);
        *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
    }
}

static void aim_layer(const GameObject *obj, int slot,
                      float *qx, float *qy, float *qz, float *qw)
{
    if (s_aim == 0.0f || s_v < AIM_MIN_WEIGHT) return;     /* ctx+0xfc, 0x8c1102b0 */

    float t = s_fire_t > 0.0f ? s_fire_t : 0.0f;
    float mid[4], side[4], layer[4];
    if (!sample(obj, weapon_fire_clip(AIM_WEAPON, 0.0f), slot, t, mid)) return;
    float h = s_height;
    const char *other = weapon_fire_clip(AIM_WEAPON, h < 0.0f ? -1.0f : 1.0f);
    if (h != 0.0f && sample(obj, other, slot, t, side))
        slerp4(layer, mid, side, fabsf(h));
    else
        memcpy(layer, mid, sizeof(mid));
    float base[4] = { *qx, *qy, *qz, *qw }, out[4];
    slerp4(out, base, layer, s_v > 1.0f ? 1.0f : s_v);
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
}

/* (1101) the same reload layer for an ENEMY: the class-0 weapon module
 * 0x8c06760c..0x8c06778c -- FUN_8c07f258(ctx, 0, 14, 0) picks slots
 * 0..14, FUN_8c07eb2c samples the RELOAD clip at frame +0xdc and the
 * weight is (f + 1) / 4 at the start, (n - f) / 7 in the last 7 frames
 * (0x8c06769a / 0x8c0676d4), else 1 -- FUN_8c10fc30's rule. */
int pose_reload_layer(const GameObject *obj, int slot, const char *clip, float frame, int len,
                      float *qx, float *qy, float *qz, float *qw)
{
    if (slot < 0 || slot > AIM_BONE_LAST || !clip || len <= 0 || frame < 0.0f) return 0;
    int f = (int)frame;
    float w = f < 3 ? (float)(f + 1) * 0.25f : f > len - 7 ? (float)(len - f) * 0.14285715f : 1.0f;
    if (w <= 0.0f) return 0;
    float rq[4];
    if (!sample(obj, clip, slot, frame / (float)video_tick_rate(), rq)) return 0;
    float base[4] = { *qx, *qy, *qz, *qw }, out[4];
    slerp4(out, base, rq, w > 1.0f ? 1.0f : w);
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
    return 1;
}

/* (1119) out = slerp(a, b, t) for a layer stack outside this file */
void pose_slerp(float out[4], const float a[4], const float b[4], float t)
{
    slerp4(out, a, b, t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t);
}

/* (1121) THE UPPER-BODY SPLIT.  FUN_8c08ef88(a, b, lo, hi, w, out) is
 * `out[i] = slerp(a[i], b[i], w)` for slots lo..hi (FUN_8c01174c, 16 bytes
 * a slot; not a "mode" -- (1022) read the 3 that way).  Both weapon layers
 * end the same way (enemy 0x8c067a2a..0x8c067b28, hero 0x8c1106ba..
 * 0x8c1107a4):
 *     buf     = slerp(pose, layer, w1)          slots 0..14 (0x8c0678a0)
 *     q       = slerp(P2 P1 P0 qo^-1, B2 B1 B0 qo^-1, w2)   (FUN_8c011616 /
 *               FUN_8c0115b2 products, qo = the object matrix's quaternion,
 *               w negated)
 *     pose    = slerp(pose, buf, w2)            slots 3..14 only
 *     pose[2] = q                               (the 16-byte copy at 0x8c067b28)
 * Slots 0 and 1 keep the locomotion: root and pelvis carry the legs (15..
 * hang off slot 1), so the walk's hip sway stays; the spine takes the
 * layer's whole 0..2 orientation.  The port's skeleton is the same chain
 * 0 -> 1 -> 2 -> 3, so slot 2 becomes T (M1 M0)^-1 with T the slerp of the
 * two chain orientations (row vectors, child first, as object.c composes;
 * qo cancels).  w1 * w2 is the slots 3..14 weight.  HH_POSE_SPLIT=0 = alt
 * (the layer on 0..14 with one weight). */
static void q_to_m3(const float q[4], float m[9])
{
    float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = 1 - 2*(y*y + z*z); m[1] = 2*(x*y - w*z);     m[2] = 2*(x*z + w*y);
    m[3] = 2*(x*y + w*z);     m[4] = 1 - 2*(x*x + z*z); m[5] = 2*(y*z - w*x);
    m[6] = 2*(x*z - w*y);     m[7] = 2*(y*z + w*x);     m[8] = 1 - 2*(x*x + y*y);
}
static void m3_to_q(const float m[9], float q[4])
{
    float tr = m[0] + m[4] + m[8];
    if (tr > 0.0f) {
        float s = sqrtf(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (m[7] - m[5]) / s; q[1] = (m[2] - m[6]) / s; q[2] = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        float s = sqrtf(1.0f + m[0] - m[4] - m[8]) * 2.0f;
        q[3] = (m[7] - m[5]) / s; q[0] = 0.25f * s; q[1] = (m[1] + m[3]) / s; q[2] = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
        float s = sqrtf(1.0f + m[4] - m[0] - m[8]) * 2.0f;
        q[3] = (m[2] - m[6]) / s; q[0] = (m[1] + m[3]) / s; q[1] = 0.25f * s; q[2] = (m[5] + m[7]) / s;
    } else {
        float s = sqrtf(1.0f + m[8] - m[0] - m[4]) * 2.0f;
        q[3] = (m[3] - m[1]) / s; q[0] = (m[2] + m[6]) / s; q[1] = (m[5] + m[7]) / s; q[2] = 0.25f * s;
    }
}
static void m3_mul(const float a[9], const float b[9], float o[9])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            o[r*3+c] = a[r*3]*b[c] + a[r*3+1]*b[3+c] + a[r*3+2]*b[6+c];
}
int pose_split_on(void)
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("HH_POSE_SPLIT"); on = !(v && v[0] == '0'); }
    return on;
}
void pose_split_upper(int slot, const float base[4], const float layer[4], float w1, float w2,
                      float cache[4][4], float out[4])
{
    if (slot == 0 || slot == 1) {                       /* the locomotion stays */
        memcpy(cache[slot * 2], base, 4 * sizeof(float));
        slerp4(cache[slot * 2 + 1], base, layer, w1 < 0.0f ? 0.0f : w1 > 1.0f ? 1.0f : w1);   /* buf */
        memcpy(out, base, 4 * sizeof(float));
        return;
    }
    if (slot == 2) {
        float b2[4], m0[9], m1[9], m2[9], t01[9], pc[9], bc[9], qp[4], qb[4], qt[4], mt[9], inv[9], x[9];
        slerp4(b2, base, layer, w1 < 0.0f ? 0.0f : w1 > 1.0f ? 1.0f : w1);
        q_to_m3(cache[2], m1); q_to_m3(cache[0], m0); m3_mul(m1, m0, t01);
        q_to_m3(base, m2); m3_mul(m2, t01, pc);                         /* P2 P1 P0 */
        {   float n1[9], n0[9], u[9];
            q_to_m3(cache[3], n1); q_to_m3(cache[1], n0); m3_mul(n1, n0, u);
            q_to_m3(b2, m2); m3_mul(m2, u, bc); }                       /* B2 B1 B0 */
        m3_to_q(pc, qp); m3_to_q(bc, qb);
        slerp4(qt, qp, qb, w2 < 0.0f ? 0.0f : w2 > 1.0f ? 1.0f : w2);
        q_to_m3(qt, mt);
        for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) inv[r*3+c] = t01[c*3+r];
        m3_mul(mt, inv, x);
        m3_to_q(x, out);
        return;
    }
    float w = w1 * w2;
    slerp4(out, base, layer, w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w);
}

/* one keyframe of a clip by its frame index (FUN_8c07eb2c with a whole
 * frame and no fraction) */
static int sample_frame(const GameObject *obj, const char *name, int slot, int frame, float q[4])
{
    if (!name || !obj->anim) return 0;
    for (int ci = 0; ci < obj->anim->clip_count; ci++) {
        const AoaClip *c = &obj->anim->clips[ci];
        if (strcasecmp(c->name, name) != 0) continue;
        if (!c->keyframes || slot >= c->bone_count || c->frame_count <= 0) return 0;
        int f = frame < c->frame_count ? frame : c->frame_count - 1;
        const AoaBoneKeyframe *k = &c->keyframes[slot * c->frame_count + f];
        q[0] = k->qx; q[1] = k->qy; q[2] = k->qz; q[3] = k->qw;
        return q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3] >= 0.001f;
    }
    return 0;
}

/* (1126) a clip at time t (seconds, frame-interpolated) for a slot */
int pose_clip_time(const GameObject *obj, int slot, const char *clip, float t, float q[4])
{
    return sample(obj, clip, slot, t, q);
}

/* (1122) one clip frame for a slot, for layers outside this file */
int pose_clip_frame(const GameObject *obj, int slot, const char *clip, int frame, float q[4])
{
    return sample_frame(obj, clip, slot, frame, q);
}

/* (1119) THE WIGGLE POSE, class-0 weapon module 0x8c067202..0x8c067470.
 * The clip is a set of three poses: frame 1 the gun held ready, 0 and 2
 * the swing to either side (FODDER_GUN_WIGGLE has 11 frames, 3.. repeat 2).
 * With the phase c = ai+0xc8 (gait phase ai+0x30 + 0.25, wrapped,
 * 0x8c0fbe94):
 *     c < 0.25: frame 2, u = 1 - 4c       c < 0.5:  frame 2, u = 4(c - 0.25)
 *     c < 0.75: frame 0, u = 1 - 4(c-0.5) else:     frame 0, u = 4(c - 0.75)
 *     s = (1 - u^2) * (walk < 0 ? 0.5 : 0.75 - 0.25 * run)   (+0x9c, +0xa4)
 *     bob = slerp(frame 1, frame k, s)                         (0x8c0673c6)
 *     q   = slerp(frame 1, bob, w)    w = +0x9c for an enemy (0x8c067438..70);
 *           for the hero min(1, sqrt(e4^2 + (e8/2)^2)), forward and side
 *           (FUN_8c10fc30 0x8c11014a..0x8c110194)
 * so the gun swings once per step and only as far as the enemy walks. */
int pose_wiggle(const GameObject *obj, int slot, const char *clip, float c, float walk, float run, float w,
                float q[4])
{
    if (slot < 0 || slot > AIM_BONE_LAST || !clip) return 0;
    float q1[4], qk[4], bob[4];
    if (!sample_frame(obj, clip, slot, 1, q1)) return 0;
    int k; float u;
    if      (c < 0.25f) { k = 2; u = 1.0f - 4.0f * c; }
    else if (c < 0.5f)  { k = 2; u = (c - 0.25f) * 4.0f; }
    else if (c < 0.75f) { k = 0; u = 1.0f - (c - 0.5f) * 4.0f; }
    else                { k = 0; u = (c - 0.75f) * 4.0f; }
    float s = (1.0f - u * u) * (walk < 0.0f ? 0.5f : 0.75f - 0.25f * run);
    if (!sample_frame(obj, clip, slot, k, qk)) { memcpy(q, q1, sizeof q1); return 1; }
    slerp4(bob, q1, qk, s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s);
    slerp4(q, q1, bob, w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w);
    return 1;
}

/* (1102) an enemy's aim layer: FIRE_MID at `frame`, mixed by `h` with
 * `other` (HIGH/LOW), laid on with weight `w` -- the class-0 weapon module
 * 0x8c067372..0x8c0675fe, the shape of aim_layer above. */
int pose_aim_layer(const GameObject *obj, int slot, const char *mid, const char *other, float h,
                   float frame, float w, float *qx, float *qy, float *qz, float *qw)
{
    if (slot > AIM_BONE_LAST) return 0;
    return pose_aim_layer_any(obj, slot, mid, other, h, frame, w, qx, qy, qz, qw);
}
/* (2025) the same without the 0..14 limit: the bosses' weapon arm lies higher */
int pose_aim_layer_any(const GameObject *obj, int slot, const char *mid, const char *other, float h,
                       float frame, float w, float *qx, float *qy, float *qz, float *qw)
{
    if (slot < 0 || !mid || w <= 0.0f) return 0;
    float qm[4], qo[4], layer[4];
    if (!sample(obj, mid, slot, frame / 30.0f, qm)) return 0;
    if (other && h > 0.0f && sample(obj, other, slot, frame / 30.0f, qo))
        slerp4(layer, qm, qo, h > 1.0f ? 1.0f : h);
    else
        memcpy(layer, qm, sizeof layer);
    float base[4] = { *qx, *qy, *qz, *qw }, out[4];
    slerp4(out, base, layer, w > 1.0f ? 1.0f : w);
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
    return 1;
}
