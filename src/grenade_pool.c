/* The six-slot grenade pool.  See grenade_pool.h for the ROM cluster and
 * what is and is not ported. */

#include "grenade_pool.h"
int asb_get_player_slot(void);

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agd_loader.h"
#include "asb_level.h"
#include "glow_pool.h"
#include "kamui2.h"
#include "object.h"
#include "rigid_body.h"

#define GRENADE_AOB   "HEADHUNTER\\OBJECT\\GRENADES\\GRENADE.AOB"
#define LIGHT_AOB     "HEADHUNTER\\OBJECT\\FX\\GRENADEEXPLOSIONLIGHT.AOB"   /* (1751) +0x24 */
#define EXPLOSION_AOB "HEADHUNTER\\OBJECT\\WEAPONFX\\GRENADE_EXPLOSION.AOB"

#define GRENADE_EVENT_THROWN   30   /* FUN_8c07734c -> FUN_8c0dc278(.., 30, ..) */
#define GRENADE_EVENT_EXPLODE  31   /* FUN_8c0775dc -> FUN_8c0dc278(.., 31, ..) */

typedef struct {
    int   grenade;     /* +0x00, object handle or -1 */
    int   active;      /* +0x04 */
    float age;         /* +0x08, frames on the DC -- seconds here */
    float pos[3];      /* +0x0c */
    int   owner;       /* +0x2c */
    int   explosion;   /* +0x20, object handle or -1 */
    int   light;       /* +0x24, carries only a light (1751) */
    int   exploded;    /* port: the 1-s step has run */
} GrenadeSlot;

static GrenadeSlot s_slots[GRENADE_POOL_SLOTS];
static int s_ready;       /* 1 = spawned, -1 = the assets are not in this archive */
static int s_lightmap = -1;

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

/* FUN_8c077094.  The scripts come with the object: the type's ASLF names
 * DSO_Grenade, and the constructor hands it event 1, in which the script
 * builds its rigid body (API[110]-[118]) and its world (API[114]). */
int grenade_pool_init(void)
{
    if (s_ready ==  1) return GRENADE_POOL_SLOTS;
    if (s_ready == -1) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;

    for (int i = 0; i < GRENADE_POOL_SLOTS; i++) {
        GrenadeSlot *sl = &s_slots[i];
        memset(sl, 0, sizeof(*sl));
        sl->grenade = sl->explosion = sl->light = -1;
        GameObject *g = objman_create_from_aob(mgr, GRENADE_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (!g) {
            s_ready = -1;
            fprintf(stderr, "[grenade] Grenades\\Grenade not in this archive -- pool stays empty\n");
            return 0;
        }
        g->flags &= ~OBJ_FLAG_VISIBLE;
        sl->grenade = handle_of(mgr, g);
        int missing = 0;
        int n = agd_attach_type_scripts(g, "Grenade", &missing);
        GameObject *e = objman_create_from_aob(mgr, EXPLOSION_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (e) { e->flags &= ~OBJ_FLAG_VISIBLE; sl->explosion = handle_of(mgr, e); }
        GameObject *l = objman_create_from_aob(mgr, LIGHT_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (l) { sl->light = handle_of(mgr, l); asb_static_light_remove(sl->light); }   /* 0x8c0771xx: FUN_8c055e24 */
        asb_bind_object_to_named_light(sl->grenade, "Sunlight", 1.0f);
        if (i == 0)
            fprintf(stderr, "[grenade] slot 0: grenade=%d (%d script(s)%s, world %s) explosion=%d\n",
                    sl->grenade, n, missing ? ", some missing" : "",
                    rb_world_for_object(sl->grenade) >= 0 ? "yes" : "NO", sl->explosion);
    }
    s_lightmap = glow_lightmap_load("lightmap");
    s_ready = 1;
    return GRENADE_POOL_SLOTS;
}

int grenade_pool_throw(const float pos[3], const float vel[3], int owner) { return grenade_pool_throw_spin(pos, vel, owner, 30.0f); }
int grenade_pool_throw_spin(const float pos[3], const float vel[3], int owner, float spin)
{
    if (grenade_pool_init() <= 0 || !pos || !vel) return -1;
    for (int i = 0; i < GRENADE_POOL_SLOTS; i++) {
        GrenadeSlot *sl = &s_slots[i];
        if (sl->active) continue;
        GameObject *g = slot_obj(sl->grenade);
        if (!g) continue;
        memcpy(sl->pos, pos, sizeof(sl->pos));
        obj_set_pos(g, pos[0], pos[1], pos[2]);
        sl->active = 1;
        sl->owner = owner;
        sl->age = 0.0f;
        sl->exploded = 0;
        rb_world_set_lead(sl->grenade, 1);
        int pushed = rb_world_impulse(sl->grenade, vel);
        {   /* (1003) FUN_8c07734c gives the body its spin too (FUN_8c0a41f4);
             * its third argument is {axis, magnitude}.  (1063) All four
             * callers read: the enemy FUN_8c01b404 (0x8c01b7c0..d4), the
             * hero (0x8c108044/0x8c108056) and 0x8c05b6c0 (literal
             * 0x8c05b6f0) pass normalize(1,1,1) x 30; only the cd2 ship
             * boss FUN_8c0b4b60 (0x8c0b4d0c) throws with 0. */
            const float axis[3] = { 1.0f, 1.0f, 1.0f };
            rb_world_spin(sl->grenade, axis, spin);
        }
        asb_broadcast_event_to_object(sl->grenade, GRENADE_EVENT_THROWN, 0, 0);
        g->flags |= OBJ_FLAG_VISIBLE;     /* DSO_GRENADE's API[22] does the same */
        fprintf(stderr, "[grenade] slot %d thrown from (%.0f, %.0f, %.0f) v=(%.0f, %.0f, %.0f)%s\n",
                i, pos[0], pos[1], pos[2], vel[0], vel[1], vel[2],
                pushed ? "" : " -- no rigid world, it will not fly");
        return i;
    }
    return -1;
}

/* FUN_8c0775dc. */
static void explode(int i)
{
    GrenadeSlot *sl = &s_slots[i];
    if (sl->exploded) return;
    sl->exploded = 1;
    if (sl->age < 1.0f) sl->age = getenv("HH_GRENADE_FUSE1") ? 1.0f : 2.0f;   /* +0x08 = fps (API[532] zuendet frueher) */
    GameObject *g = slot_obj(sl->grenade);
    if (g) memcpy(sl->pos, g->pos, sizeof(sl->pos));
    asb_broadcast_event_to_object(sl->grenade, GRENADE_EVENT_EXPLODE, (uint32_t)sl->owner, 0);
    GameObject *e = slot_obj(sl->explosion);
    if (e) {
        obj_set_pos(e, sl->pos[0], sl->pos[1] + 60.0f, sl->pos[2]);
        e->flags |= OBJ_FLAG_VISIBLE;
        /* (2081) FUN_8c113016(expl, 1), 0x8c0776b8: the film strip from its first picture, once */
        if (e->aob_model && !getenv("HH_BLAST_UVAN_OLD")) aob_uvan_play(e->aob_model, 1);
    }
    GameObject *l = slot_obj(sl->light);
    if (l) {
        obj_set_pos(l, sl->pos[0], sl->pos[1], sl->pos[2]);
        int n = asb_static_light_add_object(sl->light);  /* 0x8c077688: 20 ticks from 3.0 down to 0 */
        if (getenv("HH_LIGHT_ANIM_TRACE")) fprintf(stderr, "[grenade] Explosionslicht: %d\n", n);
    }
    if (s_lightmap >= 0)
        glow_pool_add(sl->explosion >= 0 ? sl->explosion : sl->grenade, s_lightmap,
                      1200.0f, 0.0005f, 15, 255.0f, -23.0f, 1.0f);   /* (1751) fr8 = fldi1, 0x8c07768c */
    fprintf(stderr, "[grenade] slot %d explodes at (%.0f, %.0f, %.0f), display frame %u\n",
            i, sl->pos[0], sl->pos[1], sl->pos[2], (unsigned)kmyGetFrameCount());
}

/* FUN_8c0779ac. */
static void cleanup(int i)
{
    GrenadeSlot *sl = &s_slots[i];
    GameObject *g = slot_obj(sl->grenade), *e = slot_obj(sl->explosion);
    if (g) g->flags &= ~OBJ_FLAG_VISIBLE;
    if (e) e->flags &= ~OBJ_FLAG_VISIBLE;
    asb_static_light_remove(sl->light);
    sl->active = 0;
    rb_world_set_lead(sl->grenade, 0);
}

/* (1778) FUN_8c077280, from Continue: every grenade in play cleared */
int grenade_pool_deactivate_all(void)
{
    int n = 0;
    if (s_ready != 1) return 0;
    for (int i = 0; i < GRENADE_POOL_SLOTS; i++) if (s_slots[i].active) { cleanup(i); n++; }
    return n;
}

/* FUN_8c077572 (API[532]). */
int grenade_pool_explode_by_handle(int object_handle)
{
    if (s_ready != 1 || object_handle < 0) return -1;
    int hit = -1;
    for (int i = 0; i < GRENADE_POOL_SLOTS; i++) {
        if (s_slots[i].grenade != object_handle || !s_slots[i].active) continue;
        explode(i);
        hit = i;
    }
    return hit;
}

/* FUN_8c07746c. */
void grenade_pool_tick(float dt)
{
    {   /* HH_GRENADE_TEST="<tick>:<x>:<y>:<z>:<vx>:<vy>:<vz>" -- one throw at a place (2092) */
        static const char *e; static int parsed, n;
        if (!parsed) { parsed = 1; e = getenv("HH_GRENADE_TEST"); }
        int f; float p[3], v[3];
        if (e && sscanf(e, "%d:%f:%f:%f:%f:%f:%f", &f, &p[0], &p[1], &p[2], &v[0], &v[1], &v[2]) == 7 && ++n == f)
            grenade_pool_throw(p, v, asb_get_player_slot());
    }
    if (s_ready != 1) return;
    for (int i = 0; i < GRENADE_POOL_SLOTS; i++) {
        GrenadeSlot *sl = &s_slots[i];
        if (!sl->active) continue;
        GameObject *g = slot_obj(sl->grenade);
        if (g && !sl->exploded) memcpy(sl->pos, g->pos, sizeof(sl->pos));
        /* (980) FUN_8c07746c zaehlt +0x08 je Takt und zuendet bei
         * (fps>>1)<<1 = fps Takten (0x8c0774e6), raeumt bei fps + fps/2 auf
         * (0x8c07754a).  Ein Takt ist 1/(fps>>1) s -- derselbe Schritt, den
         * der Weltschritt rechnet (FUN_8c0a425c) --, der Zuender brennt
         * also 2,0 s und das Aufraeumen folgt nach 3,0 s.  Bisher 1,0/1,5.
         * HH_GRENADE_FUSE1=1 = Kontrollarm. */
        static float fuse = -1.0f, gone;
        if (fuse < 0.0f) { int old = getenv("HH_GRENADE_FUSE1") != NULL; fuse = old ? 1.0f : 2.0f; gone = old ? 1.5f : 3.0f; }
        if (!sl->exploded && sl->age >= fuse) explode(i);
        else if (sl->exploded && sl->age >= gone) { cleanup(i); continue; }
        sl->age += dt;
    }
}

int grenade_pool_live(int slot, float pos[3])
{
    if (s_ready != 1 || slot < 0 || slot >= GRENADE_POOL_SLOTS) return 0;
    const GrenadeSlot *sl = &s_slots[slot];
    if (!sl->active || sl->exploded) return 0;
    if (pos) memcpy(pos, sl->pos, sizeof(sl->pos));
    return 1;
}

float grenade_pool_age(int slot)
{
    if (s_ready != 1 || slot < 0 || slot >= GRENADE_POOL_SLOTS || !s_slots[slot].active) return -1.0f;
    return s_slots[slot].age;
}

void grenade_pool_reset(void)
{
    memset(s_slots, 0, sizeof(s_slots));
    s_ready = 0;
    s_lightmap = -1;
}

/* (2092) is this object one of the pool's grenades (0x8c077948: the body's
 * definition against the pool's) */
int grenade_pool_is_grenade(int object_slot)
{
    for (int i = 0; i < (int)(sizeof s_slots / sizeof s_slots[0]); i++)
        if (s_slots[i].grenade == object_slot && object_slot > 0) return 1;
    return 0;
}
