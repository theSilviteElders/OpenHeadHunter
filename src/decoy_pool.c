/* The three-slot decoy pool.  See decoy_pool.h. */

#include "decoy_pool.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agd_loader.h"
#include "asb_level.h"
#include "object.h"
#include "rigid_body.h"

#define DECOY_AOB   "HEADHUNTER\\OBJECT\\WEAPONFX\\DECOY.AOB"
#define DECOY_SLOTS 3
#define DECOY_EVENT_THROWN 30   /* FUN_8c054d00 -> FUN_8c0dc278(.., 30, 0, 0) */

static int s_obj[DECOY_SLOTS];
static int s_ready;              /* 1 = spawned, -1 = no assets in this archive */
static int s_next;               /* G_8c14b09c */

static int handle_of(ObjectManager *mgr, const GameObject *obj)
{
    if (!mgr || !obj) return -1;
    for (int i = 0; i < mgr->count; i++)
        if (mgr->slots[i] == obj) return i;
    return -1;
}

int decoy_pool_init(void)
{
    if (s_ready ==  1) return DECOY_SLOTS;
    if (s_ready == -1) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    for (int i = 0; i < DECOY_SLOTS; i++) {
        GameObject *o = objman_create_from_aob(mgr, DECOY_AOB, 0.0f, 0.0f, 0.0f, 1.0f);
        if (!o) {
            s_ready = -1;
            fprintf(stderr, "[decoy] WeaponFx\\Decoy not in this archive -- pool stays empty\n");
            return 0;
        }
        o->flags &= ~OBJ_FLAG_VISIBLE;
        s_obj[i] = handle_of(mgr, o);
        int missing = 0;
        int n = agd_attach_type_scripts(o, "Decoy", &missing);
        asb_bind_object_to_named_light(s_obj[i], "Sunlight", 1.0f);
        if (i == 0)
            fprintf(stderr, "[decoy] slot 0: object %d (%d script(s)%s, world %s)\n", s_obj[i], n,
                    missing ? ", some missing" : "", rb_world_for_object(s_obj[i]) >= 0 ? "yes" : "NO");
    }
    s_next = 0;
    s_ready = 1;
    return DECOY_SLOTS;
}

int decoy_pool_throw(const float pos[3], const float vel[3], const float spin_axis[3], float spin)
{
    if (decoy_pool_init() <= 0 || !pos || !vel) return -1;
    int i = s_next;
    s_next = (s_next + 1) % DECOY_SLOTS;
    ObjectManager *mgr = objman_get_global();
    GameObject *o = (mgr && s_obj[i] >= 0 && s_obj[i] < mgr->count) ? mgr->slots[s_obj[i]] : NULL;
    if (!o) return -1;
    rb_world_notify_owner(s_obj[i]);              /* FUN_8c0a6b04 */
    obj_set_pos(o, pos[0], pos[1], pos[2]);
    o->flags |= OBJ_FLAG_VISIBLE;
    rb_world_set_lead(s_obj[i], 1);               /* + FUN_8c0a6c64 */
    int pushed = rb_world_impulse(s_obj[i], vel);
    if (spin_axis) rb_world_spin(s_obj[i], spin_axis, spin);
    asb_broadcast_event_to_object(s_obj[i], DECOY_EVENT_THROWN, 0, 0);
    fprintf(stderr, "[decoy] slot %d thrown from (%.0f, %.0f, %.0f) v=(%.0f, %.0f, %.0f)%s\n",
            i, pos[0], pos[1], pos[2], vel[0], vel[1], vel[2], pushed ? "" : " -- no rigid world");
    return i;
}

void decoy_pool_reset(void)
{
    memset(s_obj, 0, sizeof s_obj);
    s_ready = 0;
    s_next = 0;
}
