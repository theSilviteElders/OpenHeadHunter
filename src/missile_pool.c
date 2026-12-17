/* (968) The missile pool.  See missile_pool.h. */
#include "missile_pool.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asb_level.h"
#include "aob_loader.h"
#include "glow_pool.h"
#include "object.h"
#include "positional_audio.h"
#include "projectile.h"
#include "kamui2.h"

#define MISSILE_SLOTS  2
#define ROCKET_AOB     "HEADHUNTER\\OBJECT\\WEAPONFX\\ROCKET.AOB"
#define EXPLOSION_AOB  "HEADHUNTER\\OBJECT\\WEAPONFX\\GRENADE_EXPLOSION.AOB"

typedef struct {
    int   rocket, explosion;   /* object handles */
    int   proj;                /* projectile slot, -1 = free */
    int   jet;                 /* jet-loop emitter, -1 */
    float boom_age;            /* >= 0 while the explosion shows */
    float last[3], dir[3];     /* the projectile's last position and heading */
} MissileSlot;

static MissileSlot s_slots[MISSILE_SLOTS];
static int s_ready;            /* 1 = spawned, -1 = assets absent */
static int s_lightmap = -1;

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MISSILE_FX"); on = !(e && e[0] == '0'); }
    return on;
}

static int handle_of(ObjectManager *mgr, const GameObject *obj)
{
    if (!mgr || !obj) return -1;
    for (int i = 0; i < mgr->count; i++)
        if (mgr->slots[i] == obj) return i;
    return -1;
}

static GameObject *slot_obj(int handle)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr || handle < 0 || handle >= mgr->count) return NULL;
    return mgr->slots[handle];
}

/* FUN_8c11cbaa. */
int missile_pool_init(void)
{
    if (s_ready) return s_ready > 0 ? MISSILE_SLOTS : 0;
    if (!enabled()) { s_ready = -1; return 0; }
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    for (int i = 0; i < MISSILE_SLOTS; i++) {
        MissileSlot *sl = &s_slots[i];
        memset(sl, 0, sizeof(*sl));
        sl->rocket = sl->explosion = sl->proj = sl->jet = -1;
        sl->boom_age = -1.0f;
        GameObject *r = objman_create_from_aob(mgr, ROCKET_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (!r) {
            s_ready = -1;
            fprintf(stderr, "[missile] WeaponFX\\Rocket not in this archive -- no visible rocket\n");
            return 0;
        }
        r->flags &= ~OBJ_FLAG_VISIBLE;
        sl->rocket = handle_of(mgr, r);
        GameObject *e = objman_create_from_aob(mgr, EXPLOSION_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (e) { e->flags &= ~OBJ_FLAG_VISIBLE; sl->explosion = handle_of(mgr, e); }
    }
    s_lightmap = glow_lightmap_load("lightmap");
    s_ready = 1;
    fprintf(stderr, "[missile] pool: rockets %d/%d, explosions %d/%d\n",
            s_slots[0].rocket, s_slots[1].rocket, s_slots[0].explosion, s_slots[1].explosion);
    return MISSILE_SLOTS;
}

/* FUN_8c11ce9c: the slot takes the projectile, the jet loop starts. */
int missile_pool_attach(int proj_slot)
{
    if (missile_pool_init() <= 0 || proj_slot < 0) return -1;
    const Projectile *p = projectile_get(proj_slot);
    if (!p || !p->active) return -1;
    /* (969) FUN_8c11cd2e: G_8c30f5b4 = (G_8c30f5b4 + 1) mod 2, IM WECHSEL --
     * kein Suchen nach einem freien Platz; ein noch fliegender wird
     * uebernommen */
    static int next = -1;
    next = (next + 1) & 1;
    {
        int i = next;
        MissileSlot *sl = &s_slots[i];
        GameObject *r = slot_obj(sl->rocket);
        if (!r) return -1;
        if (sl->jet >= 0) { pos_audio_emitter_stop(sl->jet); sl->jet = -1; }
        sl->proj = proj_slot;
        memcpy(sl->last, p->pos, sizeof(sl->last));
        obj_set_pos(r, p->pos[0], p->pos[1], p->pos[2]);
        r->flags |= OBJ_FLAG_VISIBLE;
        sl->jet = pos_audio_emitter_start("Weapons\\MissileJetBurst_Loop", p->pos[0], p->pos[1], p->pos[2],
                                          1000.0f, 3000.0f, 0.5f, 1, 1);
        fprintf(stderr, "[missile] slot %d fliegt (Geschoss %d, Bild %u)\n", i, proj_slot, (unsigned)kmyGetFrameCount());
        return i;
    }
    return -1;
}

/* FUN_8c11cd6c. */
static void explode(MissileSlot *sl, int i)
{
    GameObject *r = slot_obj(sl->rocket), *e = slot_obj(sl->explosion);
    /* FUN_8c0d8d98 case 3: the point 100 back along the flight */
    float at[3] = { sl->last[0] - sl->dir[0] * 100.0f, sl->last[1] - sl->dir[1] * 100.0f,
                    sl->last[2] - sl->dir[2] * 100.0f };
    if (r) r->flags &= ~OBJ_FLAG_VISIBLE;
    if (e) {
        obj_set_pos(e, at[0], at[1], at[2]); e->flags |= OBJ_FLAG_VISIBLE;
        if (e->aob_model) aob_uvan_play(e->aob_model, 1);   /* (969) FUN_8c113016(e, 1): die UVAN einmal */
    }
    if (s_lightmap >= 0 && sl->explosion >= 0)
        glow_pool_add(sl->explosion, s_lightmap, 300.0f, 0.002f, 98, 255.0f, -2.0f, 0.0f);
    asb_alert_enemies_at(at, 5000.0f, 0, 1);   /* (969) FUN_8c05ce84(0, .., 1, 5000): r6 = 1 ueberspringt die Sichtlinie (0x8c05cdb4) */
    if (sl->jet >= 0) { pos_audio_emitter_stop(sl->jet); sl->jet = -1; }        /* FUN_8c0d4b9c */
    pos_audio_emitter_start("Explosions\\ExplosionMineFull", at[0], at[1], at[2], 2000.0f, 7500.0f, 1.0f, 0, 1);
    pos_audio_emitter_start("Explosions\\ExplosionDynamiteFull", at[0], at[1], at[2], 2000.0f, 7500.0f, 1.0f, 0, 1);
    sl->boom_age = 0.0f;
    fprintf(stderr, "[missile] slot %d explodiert bei (%.0f, %.0f, %.0f)\n", i, at[0], at[1], at[2]);
}

void missile_pool_tick(float dt)
{
    if (s_ready != 1) return;
    for (int i = 0; i < MISSILE_SLOTS; i++) {
        MissileSlot *sl = &s_slots[i];
        /* (969) die DC versteckt die Explosion nie: ihre UVAN laeuft einmal
         * und haelt das letzte Bild (FUN_8c112e14) */
        if (sl->boom_age >= 0.0f) sl->boom_age += dt;
        if (sl->proj < 0) continue;
        const Projectile *p = projectile_get(sl->proj);
        GameObject *r = slot_obj(sl->rocket);
        if (!p || !p->active || p->stopped) {
            if (p && p->stopped) { memcpy(sl->last, p->pos, sizeof(sl->last)); explode(sl, i); }
            else {
                if (r) r->flags &= ~OBJ_FLAG_VISIBLE;
                if (sl->jet >= 0) { pos_audio_emitter_stop(sl->jet); sl->jet = -1; }
            }
            sl->proj = -1;
            continue;
        }
        float vl = sqrtf(p->vel[0]*p->vel[0] + p->vel[1]*p->vel[1] + p->vel[2]*p->vel[2]);
        if (vl > 0.0f) { sl->dir[0] = p->vel[0]/vl; sl->dir[1] = p->vel[1]/vl; sl->dir[2] = p->vel[2]/vl; }
        memcpy(sl->last, p->pos, sizeof(sl->last));
        if (r) {
            obj_set_pos(r, p->pos[0], p->pos[1], p->pos[2]);
            if (s_lightmap >= 0) glow_pool_keep(sl->rocket, s_lightmap, 300.0f, 0.001f, 96.0f);   /* (1751) FUN_8c0d92e0 */
            /* (971) FUN_8c098b88(out, V, 0): gier = atan2(-Vx, -Vz),
             * neigung = asin(Vy/|V|); FUN_8c09ab4a(rakete, neigung, gier) */
            r->rot[1] = obj_yaw_for_direction(p->vel[0], p->vel[2]);
            r->rot[0] = vl > 0.0f ? asinf(p->vel[1] / vl) : 0.0f;
            const char *pt = getenv("HH_MISSILE_PITCH_TEST");      /* Pruefstand: feste Neigung in Grad */
            if (pt) r->rot[0] = (float)atof(pt) / 57.2958f;
        }
        if (sl->jet >= 0) pos_audio_emitter_set_position(sl->jet, p->pos[0], p->pos[1], p->pos[2]);
    }
}

void missile_pool_reset(void)
{
    memset(s_slots, 0, sizeof(s_slots));
    s_ready = 0;
    s_lightmap = -1;
}
