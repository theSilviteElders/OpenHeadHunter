/* The five-slot laid-mine pool.  See mine_pool.h for the ROM cluster,
 * the record layout, and what is and is not ported. */

#include "mine_pool.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agd_loader.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"
#include "positional_audio.h"
#include "glow_pool.h"
#include "kamui2.h"

#define MINE_AOB      "HEADHUNTER\\OBJECT\\WEAPONFX\\MINE.AOB"
#define EXPLOSION_AOB "HEADHUNTER\\OBJECT\\WEAPONFX\\GRENADE_EXPLOSION.AOB"

/* FUN_8c09d6b0 fires this at the mine's own linked script; FUN_8c09d238
 * fires 0x1e when the mine is laid.  Both numbers are the DC's. */
#define MINE_EVENT_LAID      0x1e
#define MINE_EVENT_DETONATE  0x1f

typedef struct {
    int in_use;      /* +0x00 */
    int state;       /* +0x04 */
    int counter;     /* +0x08 */
    int index;       /* +0x0c */
    int mine;        /* +0x10, object handle or -1 */
    int explosion;   /* +0x14, object handle or -1 */
    float age;       /* (951) the port's +0x08 in seconds */
    float blink;     /* (964) state 1's own clock, seconds */
} MineSlot;

/* (964) FUN_8c09d2e8 writes the mine's runtime ALPA, *(obj+0x1a4)[0]:
 *   state 1: the counter runs modulo fps ticks (2 s, 0x8c09d3cc), s = 1 -
 *            |2 r - 1| with r its share, FUN_8c09cda4 = 0.5 - 0.5 cos(pi s),
 *            ALPA = (int)(c * 96) + 32 -- a soft 32..128 pulse;
 *   state 2: s = 1 - t / (fps/2 ticks = 1 s), ALPA = (int)(s * 224) + 31.
 * ALPA < 255 takes the translucent path (926).  HH_MINE_BLINK=0 = none. */
static void mine_set_alpa(GameObject *m, int a)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MINE_BLINK"); on = !(e && e[0] == '0'); }
    if (!m || !on) return;
    if (a < 0) a = 0;
    if (a > 255) a = 255;
    m->alpa0_set = 1;
    m->alpa0 = (uint8_t)a;
    if (getenv("HH_MINE_TRACE")) {
        static int n = 0;
        if ((n++ % 15) == 0) fprintf(stderr, "[mine] ALPA %d\n", a);
    }
}

static MineSlot s_slots[MINE_POOL_SLOTS];
static int      s_ready;      /* 1 = spawned, -1 = tried and the assets are absent */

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

/* FUN_8c09ce9e, minus the parts this port has no equivalent for (the
 * SFX bank FUN_8c0741b8(7) and the "lightmap" resource).  The light
 * binding IS reproduced: the DC binds every mine to "Sunlight" through
 * the same function API[24] uses. */
int mine_pool_init(void)
{
    if (s_ready ==  1) return MINE_POOL_SLOTS;
    if (s_ready == -1) return 0;

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;

    for (int i = 0; i < MINE_POOL_SLOTS; i++) {
        MineSlot *sl = &s_slots[i];
        memset(sl, 0, sizeof(*sl));
        sl->index     = i;
        sl->mine      = -1;
        sl->explosion = -1;

        GameObject *m = objman_create_from_aob(mgr, MINE_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        GameObject *e = objman_create_from_aob(mgr, EXPLOSION_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (!m || !e) {
            /* No mines in this level.  Not an error: the DC's own
             * resolver simply returns nothing and the pool stays empty. */
            s_ready = -1;
            fprintf(stderr, "[mine] WeaponFX\\Mine not in this archive -- pool stays empty\n");
            return 0;
        }
        m->flags &= ~OBJ_FLAG_VISIBLE;   /* both start hidden, as on the DC */
        e->flags &= ~OBJ_FLAG_VISIBLE;
        sl->mine      = handle_of(mgr, m);
        sl->explosion = handle_of(mgr, e);

        /* FUN_8c0c69dc(1.0, mine, "Sunlight") -- the same per-object SUN
         * intensity API[24] sets; see lighting.h. */
        asb_bind_object_to_named_light(sl->mine, "Sunlight", 1.0f);
        /* (951) the type's scripts (DSO_MINE: event 0x1e laid, 0x1d shot ->
         * API[531], 0x1f -> API[206] blast with the event's 300/500) come
         * with the object, as in grenade_pool.c; without them a detonation
         * hurt nobody. */
        int missing = 0;
        int ns = agd_attach_type_scripts(m, "Mine", &missing);
        if (i == 0) fprintf(stderr, "[mine] slot 0: %d Skript(e)%s\n", ns, missing ? ", fehlende" : "");
    }

    s_ready = 1;
    for (int i = 0; i < MINE_POOL_SLOTS; i++) {
        GameObject *m = slot_obj(s_slots[i].mine);
        fprintf(stderr, "[mine] slot %d: mine=%d '%s'  explosion=%d\n",
                i, s_slots[i].mine, (m && m->name[0]) ? m->name : "?",
                s_slots[i].explosion);
    }
    return MINE_POOL_SLOTS;
}

/* FUN_8c09d1ea: the DC walks until it finds a slot whose +0x00 is 0. */
int mine_pool_has_free_slot(void)
{
    if (s_ready != 1) return 0;
    for (int i = 0; i < MINE_POOL_SLOTS; i++)
        if (!s_slots[i].in_use) return 1;
    return 0;
}

int mine_pool_mine_handle(int slot)
{
    if (s_ready != 1 || slot < 0 || slot >= MINE_POOL_SLOTS) return -1;
    return s_slots[slot].mine;
}

/* Fire an ASB event at every script linked to `handle`, the way
 * API[44]/broadcast_event_to_linked_scripts already does -- the DC
 * reaches the same scripts through the object's own +0x18c. */
static void mine_dispatch(int handle, uint32_t event, uint32_t a0, uint32_t a1)
{
    asb_broadcast_event_to_object(handle, event, a0, a1);
}

/* FUN_8c09d238. */
int mine_pool_lay(const float pos[3])
{
    if (mine_pool_init() <= 0 || !pos) return -1;

    for (int i = 0; i < MINE_POOL_SLOTS; i++) {
        MineSlot *sl = &s_slots[i];
        if (sl->in_use) continue;

        GameObject *m = slot_obj(sl->mine);
        if (!m) continue;
        obj_set_pos(m, pos[0], pos[1], pos[2]);
        m->flags |= OBJ_FLAG_VISIBLE;
        sl->in_use  = 1;
        sl->state   = 0;
        sl->counter = 0;
        sl->age     = 0.0f;
        sl->blink   = 0.0f;
        m->alpa0_set = 0;                       /* (964) vor dem Scharfwerden: das ALPA der Datei */
        mine_dispatch(sl->mine, MINE_EVENT_LAID, 0x19, 0);
        fprintf(stderr, "[mine] laid in slot %d at (%.0f, %.0f, %.0f)\n",
                i, pos[0], pos[1], pos[2]);
        return i;
    }
    return -1;
}

/* FUN_8c09d640 + FUN_8c09d6b0.  Note the DC does NOT stop at the first
 * match -- FUN_8c09d640's loop runs all five slots and detonates every
 * one whose mine object equals the handle.  With one object per slot
 * that is at most one, but the loop is reproduced as written. */
int mine_pool_detonate_by_handle(int object_handle)
{
    if (s_ready != 1 || object_handle < 0) return -1;
    int hit = -1;

    for (int i = 0; i < MINE_POOL_SLOTS; i++) {
        MineSlot *sl = &s_slots[i];
        if (sl->mine != object_handle) continue;

        GameObject *m = slot_obj(sl->mine);
        GameObject *e = slot_obj(sl->explosion);

        mine_dispatch(sl->mine, MINE_EVENT_DETONATE, 300, 500);
        sl->state = 3;
        sl->age   = 0.0f;

        if (m) m->flags &= ~OBJ_FLAG_VISIBLE;
        if (e) {
            e->flags |= OBJ_FLAG_VISIBLE;
            if (m) obj_set_pos(e, m->pos[0], m->pos[1], m->pos[2]);
            /* (2081) FUN_8c113016(expl, 1), 0x8c09d754, as the grenade's */
            if (e->aob_model && !getenv("HH_BLAST_UVAN_OLD")) aob_uvan_play(e->aob_model, 1);
        }
        int map = glow_lightmap_named("lightmap");       /* (1751) 0x8c09d728, as the grenade's */
        if (map >= 0) glow_pool_add(sl->mine, map, 1200.0f, 0.0005f, 15, 255.0f, -23.0f, 1.0f);
        sl->counter++;
        hit = i;
        fprintf(stderr, "[mine] slot %d detonated (handle %d, display frame %u)\n", i, object_handle, (unsigned)kmyGetFrameCount());
    }
    return hit;
}

/* FUN_8c09cfe8: clear +0x00 and hide the mine.  The explosion object is
 * deliberately left alone, exactly as the DC leaves it. */
void mine_pool_deactivate_all(void)
{
    if (s_ready != 1) return;
    for (int i = 0; i < MINE_POOL_SLOTS; i++) {
        s_slots[i].in_use = 0;
        GameObject *m = slot_obj(s_slots[i].mine);
        if (m) m->flags &= ~OBJ_FLAG_VISIBLE;
    }
}

void mine_pool_reset(void)
{
    memset(s_slots, 0, sizeof(s_slots));
    s_ready = 0;
}

/* (951) FUN_8c09d03c: is `o` a MOVING object within r of the mine with a
 * free line from the mine?  The DC compares the object's transform with
 * its last-frame position obj+0x50 against 4*scale^2 (2 units a tick at
 * 30 ticks a second) -- the port keeps its own last positions and asks
 * for more than 60 units a second. */
#define MINE_TRACK 65
static float s_prev[MINE_TRACK][3];
static int   s_prev_ok[MINE_TRACK];

static int mine_sees_mover(const GameObject *m, const GameObject *o, int track, float r, float dt)
{
    if (!m || !o) return 0;
    float dx = o->pos[0] - m->pos[0], dy = o->pos[1] + obj_hip_height(o) - m->pos[1], dz = o->pos[2] - m->pos[2];   /* (1856) */
    if (dx*dx + dy*dy + dz*dz > r*r) return 0;
    if (track < 0 || track >= MINE_TRACK || !s_prev_ok[track] || dt <= 0.0f) return 0;
    float vx = o->pos[0] - s_prev[track][0], vy = o->pos[1] - s_prev[track][1], vz = o->pos[2] - s_prev[track][2];
    if (vx*vx + vy*vy + vz*vz < (60.0f*dt) * (60.0f*dt)) return 0;
    float a[3] = { m->pos[0], m->pos[1] + 20.0f, m->pos[2] };
    float hh = obj_hip_height(o);
    float b[3] = { o->pos[0], o->pos[1] + (hh > 0.0f ? hh : 50.0f), o->pos[2] };
    return asb_shot_line_clear(a, b);   /* (1264) FUN_8c09d03c: _dec, 0x1000, one-sided */
}

/* FUN_8c09d14c: the hero first, then every live enemy. */
static int mine_trigger_check(const GameObject *m, float r, float dt)
{
    ObjectManager *mgr = objman_get_global();
    int ps = asb_get_player_slot();
    GameObject *pl = (mgr && ps >= 0 && ps < mgr->count) ? mgr->slots[ps] : NULL;
    if (mine_sees_mover(m, pl, 0, r, dt)) return 1;
    int n = asb_enemy_spawn_count();
    for (int i = 0; i < n && i + 1 < MINE_TRACK; i++) {
        if (asb_enemy_is_dead(i)) continue;
        if (mine_sees_mover(m, asb_enemy_spawn_object(i), i + 1, r, dt)) return 1;
    }
    return 0;
}

static void mine_track_update(void)
{
    ObjectManager *mgr = objman_get_global();
    int ps = asb_get_player_slot();
    GameObject *pl = (mgr && ps >= 0 && ps < mgr->count) ? mgr->slots[ps] : NULL;
    if (pl) { memcpy(s_prev[0], pl->pos, sizeof(s_prev[0])); s_prev_ok[0] = 1; }
    int n = asb_enemy_spawn_count();
    for (int i = 0; i < n && i + 1 < MINE_TRACK; i++) {
        GameObject *o = asb_enemy_spawn_object(i);
        if (o) { memcpy(s_prev[i + 1], o->pos, sizeof(s_prev[0])); s_prev_ok[i + 1] = 1; }
        else s_prev_ok[i + 1] = 0;
    }
}

int mine_pool_slot_state(int slot, float pos[3])
{
    if (s_ready != 1 || slot < 0 || slot >= MINE_POOL_SLOTS || !s_slots[slot].in_use) return -1;
    GameObject *m = slot_obj(s_slots[slot].mine);
    if (pos && m) memcpy(pos, m->pos, 3 * sizeof(float));
    return s_slots[slot].state;
}

/* (951) FUN_8c09d2e8, per slot in use, the counter +0x08 in 30-Hz ticks
 * (fps>>1 = one second), here in seconds:
 *   0  arming: after 4 s -> 1
 *   1  armed, blinking (+0x1a4 of the mine, not ported); a mover within
 *      200 (FUN_8c09d14c) -> 2, the beep FUN_8c0d6462(cache slot 1)
 *      (name not read -- silent)
 *   2  triggered, full light; tick 1: FUN_8c09d8c4 (the enemies that see
 *      it, enemy+0x4cd4 -- asb_api.c); from 0.5 s a mover within 500 ->
 *      FUN_8c09d6b0, the detonation
 *   3  exploded: after 1 s the slot is free, the explosion's emitters stop
 * HH_MINE_TRIGGER=0 keeps (881)'s script-only detonation. */
static void mine_states_tick(float dt)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MINE_TRIGGER"); on = !(e && e[0] == '0'); }
    if (!on || s_ready != 1) return;
    for (int i = 0; i < MINE_POOL_SLOTS; i++) {
        MineSlot *sl = &s_slots[i];
        if (!sl->in_use) continue;
        GameObject *m = slot_obj(sl->mine);
        sl->age += dt;
        switch (sl->state) {
        case 0:
            if (sl->age >= 4.0f) { sl->state = 1; sl->age = 0.0f;
                                   fprintf(stderr, "[mine] slot %d scharf\n", i); }
            break;
        case 1: {
            sl->blink = fmodf(sl->blink + dt, 2.0f);
            float r = sl->blink / 2.0f;
            float sv = 1.0f - fabsf(2.0f * r - 1.0f);
            mine_set_alpa(m, (int)((0.5f - 0.5f * cosf(3.14159265f * sv)) * 96.0f) + 32);
            if (sl->age >= 1.0f) {
                sl->age -= 1.0f;                               /* the blink period */
                if (getenv("HH_MINE_TRACE") && m) {
                    float best = 1e9f; int bi = -2;
                    ObjectManager *mg = objman_get_global();
                    int ps = asb_get_player_slot();
                    GameObject *pl = (mg && ps >= 0 && ps < mg->count) ? mg->slots[ps] : NULL;
                    for (int k = -1; k < asb_enemy_spawn_count(); k++) {
                        GameObject *o = k < 0 ? pl : asb_enemy_spawn_object(k);
                        if (!o) continue;
                        float dx = o->pos[0]-m->pos[0], dy = o->pos[1]-m->pos[1], dz = o->pos[2]-m->pos[2];
                        float d = sqrtf(dx*dx+dy*dy+dz*dz);
                        if (d < best) { best = d; bi = k; }
                    }
                    fprintf(stderr, "[mine] slot %d: naechster %s %d bei %.0f\n", i, bi < 0 ? "Held" : "Gegner", bi, best);
                }
            }
            if (mine_trigger_check(m, 200.0f, dt)) {
                sl->state = 2; sl->age = 0.0f;
                {
                    ObjectManager *mg = objman_get_global();
                    int ps = asb_get_player_slot();
                    GameObject *pl = (mg && ps >= 0 && ps < mg->count) ? mg->slots[ps] : NULL;
                    fprintf(stderr, "[mine] slot %d ausgeloest (Held waagrecht %.0f)\n", i,
                            pl && m ? hypotf(pl->pos[0] - m->pos[0], pl->pos[2] - m->pos[2]) : -1.0f);
                }
                /* (955) cache slot 1 = "Weapons\BombTick" (0x8c07462c),
                 * FUN_8c0d6462(.., 1.0, 0, 2000) at the mine */
                if (m) pos_audio_emitter_start("Weapons\\BombTick", m->pos[0], m->pos[1], m->pos[2],
                                               0.0f, 2000.0f, 1.0f, 0, 1);
            }
            break;
        }
        case 2: {
            float sv = 1.0f - sl->age / 1.0f;
            mine_set_alpa(m, sv > 0.0f ? (int)(sv * 224.0f) + 31 : 31);
            if (sl->age >= 0.5f && mine_trigger_check(m, 500.0f, dt))
                mine_pool_detonate_by_handle(sl->mine);
            break;
        }
        case 3:
            if (sl->age >= 1.0f) {
                sl->in_use = 0;
                GameObject *e = slot_obj(sl->explosion);
                if (e) e->flags &= ~OBJ_FLAG_VISIBLE;
            }
            break;
        }
    }
    mine_track_update();
}

/* HH_MINE_TEST=1 lays a mine at the player and detonates it one second
 * later, through mine_pool_lay() and the same detonation path API[531]
 * reaches. */
void mine_pool_tick(float dt)
{
    static int   phase;
    static float t;

    {   /* HH_MINE_AT="<frame>:<x>:<y>:<z>": lay a live mine there (no detonation) */
        static int at = -2, fr = 0; static float p[3];
        if (at == -2) { const char *e = getenv("HH_MINE_AT"); at = -1;
                        if (e && sscanf(e, "%d:%f:%f:%f", &at, &p[0], &p[1], &p[2]) != 4) at = -1; }
        if (at >= 0 && ++fr >= at && mine_pool_init() > 0) {
            fprintf(stderr, "[mine] HH_MINE_AT: Platz %d bei (%.0f, %.0f, %.0f)\n", mine_pool_lay(p), p[0], p[1], p[2]);
            at = -1;
        }
    }
    mine_states_tick(dt);

    if (phase == 3) return;
    if (phase == 0) {
        const char *env = getenv("HH_MINE_TEST");
        if (!env || env[0] != '1') { phase = 3; return; }
        phase = 1;
    }

    if (phase == 1) {
        int slot = asb_get_player_slot();
        GameObject *pl = slot >= 0 ? slot_obj(slot) : NULL;
        if (!pl) return;
        if (mine_pool_init() <= 0) { phase = 3; return; }
        float at[3] = { pl->pos[0], pl->pos[1], pl->pos[2] };
        if (mine_pool_lay(at) < 0) { phase = 3; return; }
        phase = 2; t = 0.0f;
        return;
    }

    t += dt;
    if (t < 1.0f) return;
    int h = mine_pool_mine_handle(0);
    fprintf(stderr, "[mine] self-test: detonating handle %d\n", h);
    mine_pool_detonate_by_handle(h);
    phase = 3;
}
