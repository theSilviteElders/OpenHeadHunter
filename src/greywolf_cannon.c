/* (1722) Greywolf's cannon.  See greywolf_cannon.h. */
#include "greywolf_cannon.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aob_loader.h"
#include "asb_level.h"
#include "asw_loader.h"
#include "glow_pool.h"
#include "kamui2.h"
#include "morph_anim.h"
#include "object.h"
#include "positional_audio.h"
#include "projectile.h"
#include "video_mode.h"

int asb_ground_height_dc(float x, float y, float z, float *out_y);

#define BOLT_AOB  "HEADHUNTER\\OBJECT\\WEAPONFX\\TRON_PROJECTILE.AOB"
#define WAVE1_AOB "HEADHUNTER\\OBJECT\\WEAPONFX\\SHOCKWAVE_1.AOB"
#define WAVE2_AOB "HEADHUNTER\\OBJECT\\WEAPONFX\\SHOCKWAVE_2.AOB"

#define GW_DAMAGE  40.0f       /* row +0x08 */
#define GW_SPEED   4000.0f     /* row +0x14 * 100 */
#define GW_RANGE   13000.0f    /* row +0x18 */
#define GW_BLAST   100.0f      /* row +0x1c and +0x20 */

static struct {
    int   ready;               /* 1 = spawned, -1 = assets absent */
    int   bolt, wave[2];       /* object handles */
    int   proj;                /* projectile slot, -1 = none */
    int   lightmap;
    float last[3];
    float wave_age;            /* seconds since the impact, < 0 = hidden */
} G = { 0, -1, { -1, -1 }, -1, -1, { 0, 0, 0 }, -1.0f };

int gw_cannon_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_GW_CANNON"); on = !(e && e[0] == '0'); }
    return on;
}

static GameObject *obj_of(int handle)
{
    ObjectManager *mgr = objman_get_global();
    return (mgr && handle >= 0 && handle < mgr->count) ? mgr->slots[handle] : NULL;
}

static int spawn_hidden(const char *path)
{
    ObjectManager *mgr = objman_get_global();
    GameObject *o = mgr ? objman_create_from_aob(mgr, path, 0.0f, 0.0f, 0.0f, 1.0f) : NULL;
    if (!o || !o->aob_model) return -1;
    o->flags &= ~OBJ_FLAG_VISIBLE;
    for (int i = 0; i < mgr->count; i++) if (mgr->slots[i] == o) return i;
    return -1;
}

/* FUN_8c0cace2 / FUN_8c0cada8 over all emitters of the object */
static void emitters(int handle, int on)
{
    GameObject *o = obj_of(handle);
    if (!o || !o->aob_model) return;
    for (int k = 0; k < o->aob_model->emitter_count; k++)
        asb_emitter_named(handle, o->aob_model->emitters[k].name, on);
}

int gw_cannon_init(void)
{
    if (!gw_cannon_on()) return 0;
    if (G.ready) return G.ready > 0;
    G.bolt    = spawn_hidden(BOLT_AOB);
    G.wave[0] = spawn_hidden(WAVE1_AOB);
    G.wave[1] = spawn_hidden(WAVE2_AOB);
    G.proj = -1; G.wave_age = -1.0f;
    G.lightmap = glow_lightmap_load("LightMap_Blue");
    G.ready = G.bolt >= 0 ? 1 : -1;
    fprintf(stderr, "[gwcannon] Geschoss %d, Schockwellen %d/%d, Lichtkarte %d\n", G.bolt, G.wave[0], G.wave[1], G.lightmap);
    return G.ready > 0;
}

/* PORT: the light pool takes its place from an object; the hidden bolt model
 * stands in for the weapon matrix until it flies. */
void gw_cannon_charge_at(const float muzzle[3])
{
    GameObject *b = obj_of(G.bolt);
    if (G.ready > 0 && b && G.proj < 0) obj_set_pos(b, muzzle[0], muzzle[1], muzzle[2]);
}

void gw_cannon_charge(int owner, const float muzzle[3])
{
    if (!gw_cannon_init()) return;
    GameObject *o = obj_of(owner);
    int lit = 0;
    if (o && o->aob_model)
        for (int k = 0; k < o->aob_model->cola_count; k++) {
            int nd = o->aob_model->colas[k].nd - 1;   /* stored as node + 1 */
            if (nd >= 0 && nd < o->aob_model->node_count && strcasecmp(o->aob_model->nodes[nd].name, "Charging_FX") == 0)
                lit += asw_cola_play(o->aob_model->colas[k].group, 0, 2);
        }
    gw_cannon_charge_at(muzzle);
    if (G.lightmap >= 0 && G.proj < 0)
        glow_pool_add(G.bolt, G.lightmap, 300.0f, 0.002f, GW_CANNON_CHARGE_TICKS, 0.0f, 64.0f / 26.0f, 0.0f);
    pos_audio_emitter_start("Weapons\\GreywolfCannon_Charge", muzzle[0], muzzle[1], muzzle[2], 2000.0f, 5000.0f, 1.0f, 0, 1);
    fprintf(stderr, "[gwcannon] laedt (Bild %u, %d Farbbaenke)\n", (unsigned)kmyGetFrameCount(), lit);
}

int gw_cannon_fire(int owner, const float muzzle[3], const float barrel[3])
{
    if (!gw_cannon_init()) return -1;
    int ps = projectile_spawn(muzzle, barrel, 1, GW_SPEED, GW_DAMAGE, 0.0f, GW_RANGE / GW_SPEED, 1, 0.0f, owner);
    if (ps < 0) return -1;
    projectile_set_kind(ps, 1);
    projectile_set_blast(ps, GW_BLAST, GW_BLAST);
    G.proj = ps;
    memcpy(G.last, muzzle, sizeof G.last);
    GameObject *b = obj_of(G.bolt);
    if (b) {
        obj_set_pos(b, muzzle[0], muzzle[1], muzzle[2]);
        b->rot[1] = obj_yaw_for_direction(barrel[0], barrel[2]);
        b->rot[0] = asinf(barrel[1] < -1.0f ? -1.0f : barrel[1] > 1.0f ? 1.0f : barrel[1]);
        b->flags |= OBJ_FLAG_VISIBLE;
        emitters(G.bolt, 1);                             /* 0x8c0d8290..0x8c0d82d6 */
    }
    if (G.lightmap >= 0)
        glow_pool_add(G.bolt, G.lightmap, 500.0f, 0.001f, 5, 128.0f, -25.6f, 0.0f);
    asb_emitter_named(owner, "Particle System01", 1);
    asb_emitter_named(owner, "TRON_Smoke", 1);
    pos_audio_emitter_start("Weapons\\GreywolfCannon_Shot", muzzle[0], muzzle[1], muzzle[2], 2000.0f, 5000.0f, 1.0f, 0, 1);
    fprintf(stderr, "[gwcannon] Schuss (Bild %u): Geschoss %d von (%.0f, %.0f, %.0f) laengs (%.2f, %.2f, %.2f)\n",
            (unsigned)kmyGetFrameCount(), ps, muzzle[0], muzzle[1], muzzle[2], barrel[0], barrel[1], barrel[2]);
    return ps;
}

/* FUN_8c11ca8c(point): at the floor below it, 1 up */
static void shockwave(const float at[3])
{
    float p[3] = { at[0], at[1], at[2] }, gy;
    if (asb_ground_height_dc(at[0], at[1], at[2], &gy)) p[1] = gy;
    p[1] += 1.0f;
    for (int k = 0; k < 2; k++) {
        GameObject *w = obj_of(G.wave[k]);
        if (!w) continue;
        obj_set_pos(w, p[0], p[1], p[2]);
        w->flags |= OBJ_FLAG_VISIBLE;
        w->anim_time = 0.0f; w->anim_playing = 1; w->anim_once = 1;   /* +0x1da = 0 */
        morph_anim_restart(w);                           /* FUN_8c0ca634(wave, 0) */
    }
    G.wave_age = 0.0f;
    if (G.lightmap >= 0 && G.wave[1] >= 0)
        glow_pool_add(G.wave[1], G.lightmap, 100.0f, 0.001f, 48, 192.0f, -1.0f, -0.2f);
    pos_audio_emitter_start("Explosions\\GreywolfCannonRing", p[0], p[1], p[2], 2000.0f, 5000.0f, 1.0f, 0, 1);
    fprintf(stderr, "[gwcannon] Einschlag bei (%.0f, %.0f, %.0f), Welle auf %.0f\n", at[0], at[1], at[2], p[1]);
}

void gw_cannon_tick(float dt)
{
    if (G.ready != 1) return;
    if (G.wave_age >= 0.0f) {                            /* FUN_8c0e6814(wave, its frames): hidden again */
        G.wave_age += dt;
        GameObject *w = obj_of(G.wave[0]);
        int n = (w && w->anim && w->anim->clip_count > 0) ? w->anim->clips[0].frame_count : 26;
        if (G.wave_age * (float)video_tick_rate() >= (float)n) {
            for (int k = 0; k < 2; k++) if ((w = obj_of(G.wave[k]))) w->flags &= ~OBJ_FLAG_VISIBLE;
            G.wave_age = -1.0f;
        }
    }
    if (G.proj < 0) return;
    const Projectile *p = projectile_get(G.proj);
    GameObject *b = obj_of(G.bolt);
    if (!p || !p->active || p->stopped) {
        if (b) b->flags &= ~OBJ_FLAG_VISIBLE;            /* 0x8c0d8e5e, 0x8c0d95xx */
        emitters(G.bolt, 0);
        if (p && p->stopped) shockwave(p->pos);
        G.proj = -1;
        return;
    }
    memcpy(G.last, p->pos, sizeof G.last);
    if (b) obj_set_pos(b, p->pos[0], p->pos[1], p->pos[2]);   /* FUN_8c0d8fa4 */
    if (G.lightmap >= 0) glow_pool_keep(G.bolt, G.lightmap, 100.0f, 0.002f, 96.0f);   /* (1751) FUN_8c0d8fd4 */
}

void gw_cannon_reset(void)
{
    memset(&G, 0, sizeof G);
    G.bolt = G.wave[0] = G.wave[1] = G.proj = G.lightmap = -1;
    G.wave_age = -1.0f;
}
