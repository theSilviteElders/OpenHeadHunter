/* The five-slot laid-mine pool.  See mine_pool.h for the ROM cluster,
 * the record layout, and what is and is not ported. */

#include "mine_pool.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"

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
} MineSlot;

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

        if (m) m->flags &= ~OBJ_FLAG_VISIBLE;
        if (e) {
            e->flags |= OBJ_FLAG_VISIBLE;
            if (m) obj_set_pos(e, m->pos[0], m->pos[1], m->pos[2]);
        }
        sl->counter++;
        hit = i;
        fprintf(stderr, "[mine] slot %d detonated (handle %d)\n", i, object_handle);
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

/* The DC runs FUN_8c09d2e8 every frame from FUN_8c04d830 -- the update
 * that includes the proximity trigger.  This port has the hook but not
 * that logic; for now it only carries the self-test.
 *
 * HH_MINE_TEST=1 lays a mine at the player and detonates it one second
 * later, through mine_pool_lay() and the same detonation path API[531]
 * reaches.  It exists because nothing in this port lays a mine: the DC's
 * layer is FUN_8c09d238, whose caller was not found, and DSO_MINE.ASB
 * only calls API[531] from a branch something else has to reach first. */
void mine_pool_tick(float dt)
{
    static int   phase;
    static float t;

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
