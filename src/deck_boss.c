#define _GNU_SOURCE
/* (1747) see deck_boss.h */
#include "deck_boss.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "agd_loader.h"
#include "anim_state.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "camera.h"
#include "camera_script.h"
#include "dc_rng.h"
#include "grenade_pool.h"
#include "hero_body.h"
#include "hud_gauge.h"
#include "object.h"
#include "player_hp.h"
#include "hero_hit.h"
#include "positional_audio.h"
#include "projectile.h"
#include "ui_text.h"
#include "locale.h"
#include "video_mode.h"

int asb_ground_height_dc(float x, float y, float z, float *out_y);

#define PI_F 3.14159265f

static struct {
    int   active;              /* 0x8c151be8 */
    int   gun, boss, flag;     /* c080, c084, c0ec */
    float at[3];               /* c088, the gun */
    float seen[3];             /* c094, the point of Jack it saw last */
    float aim[3];              /* c0a0 */
    int   clip;                /* c0bc, a throw or the death is running */
    int   sees;                /* c0c0 */
    int   dying;               /* c0c4 */
    int   mode;                /* c0c8 */
    int   wait, thrown;        /* c0cc, c0d0 */
    int   decoy_left;          /* c0d4 */
    float decoy[3];            /* c0d8 */
    float refire;              /* c0b8 */
    int   start;               /* c07c */
    int   sight;               /* c0e4 */
    float turn;                /* c0e8 */
    float wave;                /* c0f0 */
    float hp0;                 /* c0f4, -1000 = the hint was shown */
    int   flag_rot_ok; float flag_rot;
    int   invulnerable;        /* 0x8c14adac */
    int   shots;
} D = { .gun = -1, .boss = -1, .flag = -1 };

static int on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_DECK_BOSS"); v = !(e && e[0] == '0'); }
    return v;
}
static int trace(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_DECK_TRACE"); v = e ? atoi(e) : 0; }
    return v;
}

static GameObject *obj_of(int h)
{
    ObjectManager *m = objman_get_global();
    return (m && h >= 0 && h < m->count) ? m->slots[h] : NULL;
}
static float len3(const float v[3]) { return sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]); }
static void  sub3(float o[3], const float a[3], const float b[3]) { for (int i = 0; i < 3; i++) o[i] = a[i] - b[i]; }
static void  setlen(float v[3], float l) { float n = len3(v); if (n > 0.0f) for (int i = 0; i < 3; i++) v[i] *= l / n; }

static void bone_at(const GameObject *o, int slot, float out[3])
{
    const float *m = o->aob_model->bone_table[slot];
    out[0] = m[3]; out[1] = m[7]; out[2] = m[11];
}

/* ctx+0x50, his hip; the port keeps the feet */
static void hero_point(const GameObject *hero, float out[3])
{
    if (hero->aob_model) bone_at(hero, 0, out); else out[0] = out[2] = 1e9f;
    /* not posed yet (the first frame): standing height */
    if (hypotf(out[0] - hero->pos[0], out[2] - hero->pos[2]) > 200.0f) { memcpy(out, hero->pos, 12); out[1] += 97.6f; }
}

/* FUN_8c0b4d9c */
static int gun_sees(const GameObject *hero)
{
    static const int slot[5] = { 4, 6, 6, 8, 12 };
    if (!hero->aob_model) return 0;
    for (int i = 0; i < 5; i++) {
        float p[3]; ActHit h;
        bone_at(hero, slot[i], p);
        if (i == 2) p[1] += 15.0f;
        float ht, hn[3];                                  /* FUN_8c046e96(_dec, ., ., 2): the tree, then the hulls */
        if (!asb_dec_query_segment_rom(D.at, p, 2, 0x400u, &h) && !dyn_hull_hit_mask(obj_of(D.gun), D.at, p, 0x400u, &ht, hn)) { memcpy(D.seen, p, 12); return 1; }
    }
    return 0;
}

/* FUN_8c0b4efc: the aim point walks to `to`, the gun and Ramirez turn with
 * it.  Returns the angle down, the DC's positive pitch. */
static float gun_turn(const float to[3])
{
    float a[3], b[3], d[3];
    sub3(a, D.aim, D.at); a[1] = 0.0f; setlen(a, 1.0f);
    /* 0x8c0b4f36..0x8c0b4f70: the second direction is taken from the world's
     * origin, not from the gun -- the ROM never subtracts it */
    for (int i = 0; i < 3; i++) b[i] = (to[i] - D.aim[i]) * D.turn + to[i];
    b[1] = 0.0f; setlen(b, 1.0f);
    sub3(d, b, a);
    float off = len3(d), k = off > 0.0f ? 0.5f / off : 1.0f;
    if (k > 1.0f) k = 1.0f;
    k *= D.turn;
    for (int i = 0; i < 3; i++) D.aim[i] += (to[i] - D.aim[i]) * k;

    sub3(d, D.aim, D.at);
    float flat = hypotf(d[0], d[2]), up = atan2f(d[1], flat);
    GameObject *g = obj_of(D.gun), *r = obj_of(D.boss);
    if (!g || !g->aob_model) return -up;
    AOBModel *m = g->aob_model;
    int n1 = m->slot_to_node[1];
    if (n1 >= 0 && n1 < m->node_count) {                  /* FUN_8c09aa62(m, 0, -pitch): about Z, the barrel is +X */
        float *l = m->nodes[n1].local_matrix, c = cosf(up), s = sinf(up);
        l[0] = c;  l[1] = s; l[2] = 0.0f;
        l[4] = -s; l[5] = c; l[6] = 0.0f;
        l[8] = 0.0f; l[9] = 0.0f; l[10] = 1.0f;
    }
    obj_set_rot(g, 0.0f, atan2f(d[0], d[2]) - 0.5f * PI_F, 0.0f);
    g->rot_from_file = 0;
    if (r) {                                              /* he sits on node 4, 15 up */
        int n4 = m->slot_to_node[4];
        const float *l = (n4 >= 0 && n4 < m->node_count) ? m->nodes[n4].local_matrix : NULL;
        float s = sinf(g->rot[1]), c = cosf(g->rot[1]), x = l ? l[3] : 0.0f, y = l ? l[7] : 0.0f, z = l ? l[11] : 0.0f;
        obj_set_pos(r, D.at[0] + x * c + z * s, D.at[1] + y + 15.0f, D.at[2] - x * s + z * c);
        obj_set_rot(r, 0.0f, obj_yaw_for_direction(d[0], d[2]), 0.0f);
        r->rot_from_file = 0;
        r->flags |= OBJ_FLAG_ORIGIN_IS_ROOT;
    }
    return -up;
}

/* his arms on the gun: frame 0 -> 1 of RAMIREZ_CANNON_POSE_02 by the pitch */
static void pose(GameObject *r, float pitch)
{
    float v = pitch * 1.5f;
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    if (!r || !r->anim || r->anim->clip_count < 1) return;
    const AoaClip *k = &r->anim->clips[0];
    r->anim_clip = 0; r->anim_once = 0; r->anim_playing = 1; r->anim_frozen = 1;
    r->anim_time = (k->frame_count > 1 && k->fps > 0) ? (v > 0.999f ? 0.999f : v) / (float)k->fps : 0.0f;
}

static void throw_grenade(void)
{
    GameObject *hero = obj_of(asb_get_player_slot()), *r = obj_of(D.boss);
    if (!hero || !r || !r->aob_model) return;
    float hip[3], d[3], s[3];
    hero_point(hero, hip);
    const float *to = (D.mode == 1 || D.decoy_left > 0) ? D.seen : hip;
    sub3(d, to, D.at); d[1] = 0.0f; setlen(d, 0.866f);
    d[1] = 0.5f; setlen(d, 1.0f);
    bone_at(r, 24, s);
    for (int i = 0; i < 3; i++) s[i] += d[i] * 30.0f;
    float f = 430.0f;
    if (D.mode == 1) {
        float e[3]; sub3(e, hip, D.at);
        float l = len3(e); if (l > 3000.0f) l = 3000.0f;
        f *= l / 2500.0f;
    }
    f *= 100.0f / 30.0f;                        /* as hero_grenade.c's release() */
    float v[3] = { d[0] * f, d[1] * f, d[2] * f };
    grenade_pool_throw_spin(s, v, D.boss, 0.0f);         /* (1940) 0x8c0b4d0c: no spin */
}

/* FUN_8c0b4b60, the .AAD's cues */
static void cue(GameObject *r, int code)
{
    if (trace()) fprintf(stderr, "[deck] Marke %d\n", code);
    if (code == 0) throw_grenade();
    else if (code == 1) { anim_state_transition(r, 0); D.clip = 0; }
    else if (code == 2) { D.clip = 0; D.active = 0; }
    asb_event_to_level_script(0x20, (uint32_t)D.boss, (uint32_t)code);   /* 0x8c0f1f.. after the callback */
}

static void fire(void)
{
    /* FUN_8c0d80c8(gun, aim, 0, row 0, 10): +-10 sideways and up at the aim point */
    float p[3], d[3];
    sub3(d, D.aim, D.at);
    float flat = hypotf(d[0], d[2]), e = (2.0f * dc_frand() - 1.0f) * 10.0f, u = (2.0f * dc_frand() - 1.0f) * 10.0f;
    if (flat > 0.0f) { float x = d[0] / flat, z = d[2] / flat; d[0] += z * e; d[2] -= x * e; }
    d[1] += u;
    setlen(d, 1.0f);
    for (int i = 0; i < 3; i++) p[i] = D.at[i] + d[i] * 190.0f;   /* PORT: from the muzzle, clear of his own hull */
    const ProjDescriptor *row = projectile_descriptor(0);
    int slot = projectile_spawn_desc(p, d, 0, row ? row->damage : 10.0f, 5.0f, 1, 0.0f, D.gun);
    GameObject *g = obj_of(D.gun);
    if (g) {                                              /* Muzzle_Fire, sub-object 3, turned about the barrel */
        g->row_ovr[3] = 255;
        float a = dc_frand() * 0.5f * PI_F, c = cosf(a), s = sinf(a);
        int n = g->aob_model ? g->aob_model->slot_to_node[3] : -1;
        if (n >= 0 && n < g->aob_model->node_count) {
            float *l = g->aob_model->nodes[n].local_matrix;
            l[0] = 1.0f; l[1] = l[2] = l[4] = l[8] = 0.0f;
            l[5] = c; l[6] = s; l[9] = -s; l[10] = c;
        }
    }
    pos_audio_emitter_start("Weapons\\RamirezGun", D.at[0], D.at[1], D.at[2], 3000.0f, 10000.0f, 1.0f, 0, 1);
    D.shots++;
    if (trace() > 1) fprintf(stderr, "[deck] Schuss %d, Platz %d, auf (%.0f, %.0f, %.0f)\n", D.shots, slot, D.aim[0], D.aim[1], D.aim[2]);
}

static void step(GameObject *hero)
{
    int r = video_tick_rate();
    GameObject *boss = obj_of(D.boss), *gun = obj_of(D.gun), *fl = obj_of(D.flag);
    hud_gauge_show(1, 0);                                 /* FUN_8c07cac4(1, 0) */
    if (player_hp_get() < D.hp0) {
        D.hp0 = -1000.0f;
        /* (2090) 0x8c0b4354 passes *0x8c2e31bc, STRING_COLLECTION row 172 -- the translated line */
        const char *t = locale_table_row("STRING_COLLECTION", 172);
        ui_text_show_message_box("Font_Big", t && *t ? t : "I must find a way to distract him.");
    }
    if (fl) {                                             /* Boss_Flag swings 30 degrees in five seconds */
        if (!D.flag_rot_ok) { D.flag_rot = fl->rot[1]; D.flag_rot_ok = 1; }
        fl->rot[1] = sinf(D.wave) * PI_F / 6.0f; fl->rot_from_file = 0; fl->rot[0] = fl->rot[2] = 0.0f;
        D.wave += 2.0f * PI_F / (float)(r * 10);
        if (D.wave > 2.0f * PI_F) D.wave -= 2.0f * PI_F;
    }
    if (D.start > 0) { D.start--; return; }

    /* (1752) 0x8c0b45e0..0x8c0b4634: while a blast has Jack on the ground
     * (clips 77 / 78, EXPLOSION_FRONT / _BACK) there is no sight test and
     * no shot; the grenade's clock runs on as if he were hidden. */
    D.sees = !hero_hit_knocked_down(hero) && gun_sees(hero);
    if (D.sees) {
        if (++D.sight > r * 2) D.sight = r * 2;
        D.turn = (float)D.sight * 0.8f / (float)(r * 2) + 0.2f;
    } else D.sight = 0;

    const float *to = D.seen;
    if (D.mode == 0 && D.decoy_left > 0) { D.decoy_left--; to = D.decoy; }
    float pitch = gun_turn(to);

    int hit = 0;
    if (!D.clip && D.sees) {
        float v[3], w[3];
        sub3(v, D.seen, D.at); float d = len3(v);
        sub3(w, D.aim, D.at); setlen(w, d);
        sub3(v, v, w);
        hit = len3(v) < 50.0f;
    }

    if (D.mode == 0) {
        if (D.sees || D.wait == 0) D.wait = r * 7;
        else if (!D.clip && D.wait > 0) {
            if (D.decoy_left <= 0) D.wait--;
            if (D.wait == 0) D.clip = 1;
        }
    } else if (D.mode == 1) {
        hit = 0;
        if (!D.clip && D.wait <= 0) {
            D.wait = r;
            if (D.thrown >= 3) { D.wait *= 5; D.thrown = 0; }
        } else if (D.wait > 0 && --D.wait == 0) { D.thrown++; D.clip = 1; }
    }

    if (gun) { gun->row_ovr[3] = 0; gun->row_ovr_mask |= 1u << 3; }
    if (hit && !D.clip) {
        if (D.refire > 0.0f) D.refire -= 1.0f;
        else { D.refire = (float)r * 0.2f; fire(); }
    }

    if (!boss) return;
    if (!D.clip) pose(boss, pitch);
    else {
        if (boss->anim_frozen) { boss->anim_frozen = 0; boss->anim_playing = 0; }   /* the held pose does not count as a running clip */
        anim_state_transition(boss, D.dying ? 2 : 1);
    }
}

static void test_tick(void);

void deck_boss_tick(int ticks)
{
    if (!on()) return;
    for (int t = 0; t < ticks; t++) {
        GameObject *hero = obj_of(asb_get_player_slot());
        if (!D.active || !hero || player_hp_get() <= 0.0f) return;
        if (ui_text_message_box_active()) return;         /* the DC's box is modal */
        test_tick();
        step(hero);
        if (trace() && D.gun >= 0) {
            static int n = 0;
            if (n++ % 30 == 0) {
                GameObject *b = obj_of(D.boss);
                fprintf(stderr, "[deck] Art %d sieht %d Takt %d Lockvogel %d Ziel (%.0f, %.0f, %.0f) Dreh %.2f Schuesse %d Held (%.0f, %.0f, %.0f) HP %.0f Ramirez (%.0f, %.0f, %.0f)\n",
                        D.mode, D.sees, D.wait, D.decoy_left, D.aim[0], D.aim[1], D.aim[2], D.turn, D.shots,
                        hero->pos[0], hero->pos[1], hero->pos[2], player_hp_get(), b ? b->pos[0] : 0, b ? b->pos[1] : 0, b ? b->pos[2] : 0);
            }
        }
    }
}

void deck_boss_api(int sub, int a, int b)
{
    if (!on()) return;
    int r = video_tick_rate();
    if (trace() || sub == 0) fprintf(stderr, "[deck] API[590](%d, %d, %d)\n", sub, a, b);
    switch (sub) {
    case 0: {
        a = agd_dyno_object_from_id(a);                   /* FUN_8c0567f8 */
        GameObject *g = obj_of(a), *hero = obj_of(asb_get_player_slot()), *bo = obj_of(b);
        if (!g || !hero) { fprintf(stderr, "[deck] kein Geschuetz (%d) oder kein Held\n", a); return; }
        int inv = D.invulnerable;
        memset(&D, 0, sizeof D);
        D.invulnerable = inv;
        D.active = 1; D.gun = a; D.boss = b;
        memcpy(D.at, g->pos, 12);
        hero_point(hero, D.seen); memcpy(D.aim, D.seen, 12);
        D.wait = r * 7; D.start = r * 3; D.turn = 0.2f;
        D.hp0 = player_hp_get();
        D.flag = -1;
        ObjectManager *m = objman_get_global();
        for (int i = 0; m && i < m->count; i++)           /* FUN_8c056848("Boss_Flag") */
            if (m->slots[i] && (strcasestr(m->slots[i]->name, "Boss_Flag") || strcasestr(m->slots[i]->aob_path, "Boss_Flag"))) { D.flag = i; break; }
        g->row_ovr[3] = 0; g->row_ovr_mask |= 1u << 3;
        if (bo) {
            anim_state_set_cue_callback(bo, cue);
            anim_state_transition(bo, 0);
            pose(bo, gun_turn(D.aim));
        }
        camera_script_boss(D.at);                         /* FUN_8c03550c(0), FUN_8c033660(0, gun, 0, 0, 0) */
        fprintf(stderr, "[deck] Kampf beginnt: Geschuetz (%.0f, %.0f, %.0f), Ramirez %d, Fahne %d\n",
                D.at[0], D.at[1], D.at[2], D.boss, D.flag);
        break;
    }
    case 1:
        hud_gauge_set_value((float)a, (float)b, 0);
        if (a < 1) { D.dying = 1; D.clip = 1; }
        break;
    case 3:
        D.mode = a;
        D.wait = r * 4;
        break;
    case 4:
        if (!D.active || D.decoy_left) break;
        D.decoy[0] = (float)a; D.decoy[1] = 0.0f; D.decoy[2] = (float)b;
        { float y; if (asb_ground_height_dc(D.decoy[0], 0.0f, D.decoy[2], &y)) D.decoy[1] = y; }
        if (!D.sees) {
            const float *q = D.decoy;
            if (hypotf(q[0] - D.at[0], q[2] - D.at[2]) < 10000.0f) D.decoy_left = r * 7;
        }
        break;
    case 5: light_anim_set_key(a); break;   /* (1750) FUN_8c056080(10, a) */
    case 6: D.active = 0; break;
    case 7: D.invulnerable = a != 0; break;
    default: break;                                       /* 8: sounds load by name */
    }
}

int deck_boss_active(void) { return D.active; }
int deck_boss_owns(int handle) { return handle >= 0 && (handle == D.boss || handle == D.gun); }
int deck_boss_is_boss(int handle) { return handle >= 0 && handle == D.boss; }
int deck_boss_invulnerable(void) { return D.invulnerable; }

/* 0x8c0b43fe..0x8c0b4456: (x, 0, z) / |.|, y = -1, normalised */
int deck_boss_shadow_dir(float out[3])
{
    GameObject *hero = obj_of(asb_get_player_slot());
    if (!D.active || !hero) return 0;
    out[0] = hero->pos[0] - D.at[0]; out[1] = 0.0f; out[2] = hero->pos[2] - D.at[2];
    setlen(out, 1.0f); out[1] = -1.0f; setlen(out, 1.0f);
    return 1;
}

void deck_boss_reset(void)
{
    memset(&D, 0, sizeof D);
    D.gun = D.boss = D.flag = -1;
}

/* HH_DECK_TEST="<tick>[:<every>]": from that tick on Jack's shots, out of the
 * air 400 units before their target: the four spotlights, then Ramirez. */
static void test_tick(void)
{
    static int from = -2, every = 10, n = 0, k = 0, lure = -1, dx = 0, dz = 0;
    if (lure == -1) {                                     /* HH_DECK_LURE="<tick>:<x>:<z>": a decoy lands there */
        const char *e = getenv("HH_DECK_LURE"); lure = 0;
        if (e) sscanf(e, "%d:%d:%d", &lure, &dx, &dz);
    }
    if (lure > 0 && --lure == 0) { lure = -2; deck_boss_api(4, dx, dz); }
    if (from == -2) { const char *e = getenv("HH_DECK_TEST"); from = -1; if (e) sscanf(e, "%d:%d", &from, &every); }
    if (from < 0 || ++n < from || (n - from) % every) return;
    int h = D.boss;
    if (D.mode == 0) h = agd_dyno_object_from_id(3 + k++ % 4);
    GameObject *o = obj_of(h);
    if (!o || !(o->flags & OBJ_FLAG_VISIBLE)) return;
    float p[3], d[3] = { D.seen[0] - o->pos[0], 0.0f, D.seen[2] - o->pos[2] };
    setlen(d, 400.0f);
    for (int i = 0; i < 3; i++) { p[i] = o->pos[i] + d[i]; d[i] = -d[i]; }
    projectile_spawn_desc(p, d, 0, 10.0f, 1.0f, 1, 0.0f, asb_get_player_slot());
}
