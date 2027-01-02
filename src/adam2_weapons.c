/* (1724) Adam2's two lasers.  See adam2_weapons.h. */
#include "adam2_weapons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aob_loader.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "asw_loader.h"
#include "glow_pool.h"
#include "kamui2.h"
#include "morph_anim.h"
#include "object.h"
#include "positional_audio.h"
#include "projectile.h"
#include "video_mode.h"

int  asb_ground_height_dc(float x, float y, float z, float *out_y);
void asb_event_to_level_script(uint32_t event, uint32_t arg0, uint32_t arg1);

#define FX "HEADHUNTER\\OBJECT\\WEAPONFX\\"
enum { L1, L2, HIT, EXPL, N_OBJ };
static const char *const k_aob[N_OBJ] = {
    FX "LASER_1.AOB", FX "LASER_2.AOB", FX "LASER_2_HIT.AOB", FX "ADAM_LASER_1_EXPLOSION.AOB" };

#define AD2_SPEED  1.0e6f              /* row +0x14 * 100 */
#define AD2_RANGE  1.3e6f              /* row +0x18 */
#define AD2_REACH  1.0e5f              /* 0x8c06047c, the ray along the barrel */
#define AD2_BEAM   0.000588f           /* 0x3a1a33cd = 1 / 1700 */

static struct {
    int   ready;                       /* 1 = spawned, -1 = assets absent */
    int   obj[N_OBJ];
    int   proj;                        /* the cannon's shot, -1 = none */
    int   lightmap[2];                 /* row +0x28: LightMap_Blue (cannon), LightMap (laser) */
    int   owner;
    float quiet;                       /* ticks since the last ad2_frame */
    float expl_age;                    /* seconds, < 0 = hidden */
} A = { 0, { -1, -1, -1, -1 }, -1, { -1, -1 }, -1, 0.0f, -1.0f };

int ad2_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_ADAM_GOALS"); on = !(e && e[0] == '0'); }
    return on;
}

static GameObject *obj_of(int handle)
{
    ObjectManager *mgr = objman_get_global();
    return (mgr && handle >= 0 && handle < mgr->count) ? mgr->slots[handle] : NULL;
}

static void show(int k, int on)
{
    GameObject *o = obj_of(A.obj[k]);
    if (!o) return;
    if (on) o->flags |= OBJ_FLAG_VISIBLE; else o->flags &= ~OBJ_FLAG_VISIBLE;
}

static void part(int owner, const char *name, int on)
{
    GameObject *o = obj_of(owner);
    if (o && o->aob_model) aob_set_surface_visible_by_name(o->aob_model, name, on);
}

static void snd(const char *name, const float at[3])
{
    pos_audio_emitter_start(name, at[0], at[1], at[2], 3000.0f, 10000.0f, 1.0f, 0, 1);
}

/* PORT: the light pool takes its place from an object (the ROM from ai+0x1c8);
 * the weapon's own beam model sits at the muzzle, shown or not. */
static void light(int weapon, const float at[3], float radius, float uv, int life, float value, float rate)
{
    int k = weapon == 2 ? L2 : L1, map = A.lightmap[weapon == 2];
    GameObject *h = obj_of(A.obj[k]);
    if (!h || map < 0) return;
    obj_set_pos(h, at[0], at[1], at[2]);
    glow_pool_add(A.obj[k], map, radius, uv, life, value, rate, 0.0f);
}

int ad2_init(int owner)
{
    if (!ad2_on()) return 0;
    if (A.ready) return A.ready > 0;
    ObjectManager *mgr = objman_get_global();
    A.ready = -1;
    for (int k = 0; k < N_OBJ; k++) {
        A.obj[k] = -1;
        GameObject *o = mgr ? objman_create_from_aob(mgr, k_aob[k], 0.0f, 0.0f, 0.0f, 1.0f) : NULL;
        if (!o || !o->aob_model) continue;
        o->flags &= ~OBJ_FLAG_VISIBLE;
        o->hit_off = 1;
        for (int i = 0; i < mgr->count; i++) if (mgr->slots[i] == o) { A.obj[k] = i; break; }
    }
    if (A.obj[L1] >= 0 && A.obj[L2] >= 0) A.ready = 1;
    A.proj = -1; A.expl_age = -1.0f; A.owner = owner;
    A.lightmap[0] = glow_lightmap_load("LightMap_Blue");
    A.lightmap[1] = glow_lightmap_load("LightMap");
    ad2_stop(owner);
    fprintf(stderr, "[adam2] Laser_1 %d, Laser_2 %d, Treffer %d, Explosion %d, Lichtkarten %d/%d\n",
            A.obj[L1], A.obj[L2], A.obj[HIT], A.obj[EXPL], A.lightmap[0], A.lightmap[1]);
    return A.ready > 0;
}

/* The shot geometry (_dec, *0x8c148ce0, category 0x1000) along the barrel;
 * returns the length. */
static float reach(const float S[3], const float F[3], float at[3])
{
    float b[3] = { S[0] + F[0] * AD2_REACH, S[1] + F[1] * AD2_REACH, S[2] + F[2] * AD2_REACH };
    ActHit h;
    if (asb_dec_query_segment_mode3(S, b, 0x1000u, &h)) memcpy(at, h.point, 3 * sizeof(float));
    else memcpy(at, b, sizeof b);
    /* (2082) mode 3 has the dynamic phase as well: a console or Jack in the way
     * ends the beam.  HH_ADAM2_BEAM_OLD=1 = alt, straight through them. */
    float t;
    if (!getenv("HH_ADAM2_BEAM_OLD") && projectile_object_on_segment_but(S, at, A.owner, &t) >= 0)
        for (int k = 0; k < 3; k++) at[k] = S[k] + (at[k] - S[k]) * t;
    float d[3] = { at[0] - S[0], at[1] - S[1], at[2] - S[2] };
    return sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
}

/* z along the barrel, only that axis scaled.  PORT: a model with nodes is
 * drawn from pos/rot and its node matrices (obj_render_inner), so the length
 * goes into the root nodes' z row. */
static void beam(int k, const float S[3], const float F[3], float len)
{
    GameObject *o = obj_of(A.obj[k]);
    if (!o) return;
    AOBModel *m = o->aob_model;
    for (int n = 0; n < m->node_count; n++)
        if (m->nodes[n].parent < 0) { m->nodes[n].local_matrix[8] = m->nodes[n].local_matrix[9] = 0.0f; m->nodes[n].local_matrix[10] = len * AD2_BEAM; }
    obj_set_pos(o, S[0], S[1], S[2]);
    o->rot[0] = -asinf(F[1] < -1.0f ? -1.0f : F[1] > 1.0f ? 1.0f : F[1]);
    o->rot[1] = atan2f(F[0], F[2]);
    o->rot[2] = 0.0f;
    o->flags |= OBJ_FLAG_VISIBLE;
}

static int shoot(int owner, const float S[3], const float F[3], float damage, int kind, float inner, float outer)
{
    int ps = projectile_spawn(S, F, 1, AD2_SPEED, damage, 0.0f, AD2_RANGE / AD2_SPEED, 1, 0.0f, owner);
    if (ps < 0) return -1;
    projectile_set_kind(ps, kind);
    if (inner > 0.0f) projectile_set_blast(ps, inner, outer);
    return ps;
}

void ad2_stop(int owner)
{
    part(owner, "Laser_1_Flame", 0);
    part(owner, "Laser_2_Flame", 0);
    part(owner, "Laser_1_Charge", 0);
    show(L1, 0); show(L2, 0); show(HIT, 0);
    asb_emitter_named(owner, "Laser_P", 0);
}

/* (1975) FUN_8c060018's frame marks are trunc(0.5 + n * G); the frame runs
 * once a tick through the 25-fps take at 50 Hz.  HH_ADAM2_G_OLD=1 = alt. */
int ad2_mark(int n)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ADAM2_G_OLD"); old = e && e[0] == '1'; }
    return old ? n : video_ticks((float)n);
}

void ad2_frame(int owner, int weapon, int f, const float S[3], const float F[3])
{
    if (!ad2_init(owner)) return;
    A.quiet = 0.0f; A.owner = owner;
    float at[3], len;
    if (weapon == 2) {
        if (f == 0) {
            light(weapon, S, 300.0f, 0.002f, 60, 0.0f, 64.0f / (float)ad2_mark(60));
            part(owner, "Laser_2_Flame", 1);
        }
        if (f == ad2_mark(23)) snd("Weapons\\charge", S);
        if (f == ad2_mark(56)) snd("Weapons\\fire", S);
        if (f == ad2_mark(58)) { asb_event_to_level_script(0x1e, 99, 1); asb_event_to_level_script(0x1e, 99, 2); }
        if (f == ad2_mark(61)) asb_emitter_named(owner, "Laser_P", 1);
        if (f >= ad2_mark(60) && f < ad2_mark(140)) {
            len = reach(S, F, at);
            GameObject *h = obj_of(A.obj[HIT]);
            if (h) { obj_set_pos(h, at[0], at[1], at[2]); h->flags |= OBJ_FLAG_VISIBLE; }
            beam(L2, S, F, len);
            shoot(owner, S, F, 20.0f, 4, 0.0f, 0.0f);
            light(weapon, S, 500.0f, 0.001f, 1, 128.0f, 0.0f);
            if (f == ad2_mark(60)) fprintf(stderr, "[adam2] Laser an (Bild %u): (%.0f, %.0f, %.0f) laengs (%.2f, %.2f, %.2f), %.0f lang\n",
                                 (unsigned)kmyGetFrameCount(), S[0], S[1], S[2], F[0], F[1], F[2], len);
        }
        if (f == ad2_mark(135)) asb_event_to_level_script(0x1e, 99, (uint32_t)-1);
        if (f == ad2_mark(140)) {
            asb_event_to_level_script(0x1e, 99, (uint32_t)-2);
            ad2_stop(owner);
            light(weapon, S, 500.0f, 0.001f, 5, 128.0f, -25.6f);
        }
        return;
    }
    if (f == ad2_mark(34)) snd("Weapons\\Adamcannon_charge", S);
    if (f == ad2_mark(60) - 25) { light(weapon, S, 300.0f, 0.002f, ad2_mark(60) - 30, 0.0f, 64.0f / (float)(ad2_mark(60) - 25)); part(owner, "Laser_1_Charge", 1); }
    if (f == ad2_mark(53)) snd("Weapons\\JCANON", S);
    if (f == ad2_mark(56)) {
        len = reach(S, F, at);
        beam(L1, S, F, len);
        asw_cola_broadcast(7, 10);                       /* FUN_8c114abc(7) */
        part(owner, "Laser_1_Flame", 1);
    }
    if (f == ad2_mark(57)) { snd("Explosions\\ExplosionMineFull", S); snd("Explosions\\kablam1", S); }
    if (f == ad2_mark(60)) {
        part(owner, "Laser_1_Flame", 0); part(owner, "Laser_1_Charge", 0);
        A.proj = shoot(owner, S, F, 40.0f, 5, 100.0f, 200.0f);
        light(weapon, S, 500.0f, 0.001f, 1, 128.0f, 0.0f);
        fprintf(stderr, "[adam2] Kanone (Bild %u): Schuss %d von (%.0f, %.0f, %.0f) laengs (%.2f, %.2f, %.2f)\n",
                (unsigned)kmyGetFrameCount(), A.proj, S[0], S[1], S[2], F[0], F[1], F[2]);
    }
    if (f == ad2_mark(86)) show(L1, 0);
}

/* FUN_8c11d028(point): at the floor below the hit */
static void explosion(const float hit[3])
{
    GameObject *o = obj_of(A.obj[EXPL]);
    float y = hit[1], gy;
    if (asb_ground_height_dc(hit[0], hit[1], hit[2], &gy)) y = gy;
    fprintf(stderr, "[adam2] Einschlag bei (%.0f, %.0f, %.0f), Explosion auf %.0f\n", hit[0], hit[1], hit[2], y);
    if (!o) return;
    obj_set_pos(o, hit[0], y, hit[2]);
    o->flags |= OBJ_FLAG_VISIBLE;
    o->anim_time = 0.0f; o->anim_playing = 1; o->anim_once = 1;
    morph_anim_restart(o);
    /* (2081) FUN_8c113016(expl, 1), 0x8c11d062: the fireballs Laser_1_Expl_1..4 and
     * Tron_Expl_16fr are UVAN film strips, rewound here and played once.  HH_ADAM2_UVAN_OLD=1 = alt. */
    if (o->aob_model && !getenv("HH_ADAM2_UVAN_OLD")) aob_uvan_play(o->aob_model, 1);
    asw_cola_broadcast(8, 10);
    A.expl_age = 0.0f;
}

void ad2_tick(float dt)
{
    if (A.ready != 1) return;
    A.quiet += dt * (float)video_tick_rate();
    if (A.quiet > 4.0f && A.quiet - dt * (float)video_tick_rate() <= 4.0f) ad2_stop(A.owner);
    if (A.expl_age >= 0.0f) {
        A.expl_age += dt;
        GameObject *o = obj_of(A.obj[EXPL]);
        int n = (o && o->anim && o->anim->clip_count > 0) ? o->anim->clips[0].frame_count : 101;
        if (A.expl_age * (float)video_tick_rate() >= (float)n) { show(EXPL, 0); A.expl_age = -1.0f; }
    }
    if (A.proj >= 0) {
        const Projectile *p = projectile_get(A.proj);
        if (!p || !p->active || p->stopped) {
            if (p && p->stopped) explosion(p->pos);
            A.proj = -1;
        }
    }
}

void ad2_reset(void)
{
    memset(&A, 0, sizeof A);
    for (int k = 0; k < N_OBJ; k++) A.obj[k] = -1;
    A.proj = A.lightmap[0] = A.lightmap[1] = A.owner = -1;
    A.expl_age = -1.0f;
}
