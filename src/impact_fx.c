/* impact_fx.c -- see impact_fx.h; the numbers are todo.md (1086)'s. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "impact_fx.h"
#include "object.h"
#include "asb_level.h"

#define IMPACT_RING 15

static const struct { unsigned mat; const char *path; } k_kind[5] = {
    { 7,  "OBJECT\\ParticleSystem\\Metal_Hit_FX.AOB" },
    { 2,  "OBJECT\\ParticleSystem\\Concrete_Hit_FX.AOB" },
    { 6,  "OBJECT\\ParticleSystem\\Wood_Hit_FX.AOB" },
    { 9,  "OBJECT\\ParticleSystem\\Glass_Hit_FX.AOB" },
    { 11, "OBJECT\\ParticleSystem\\SmokeBurst.AOB" },
};

/* the ring: object slot + the pointer it had, so a level change (objman_clear)
 * is noticed instead of reusing a stale slot */
static struct { int slot; const GameObject *ptr; } s_ring[5][IMPACT_RING];
static int s_next[5];
static int s_init;

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_IMPACT_FX"); on = !(e && e[0] == '0'); }
    return on;
}

void impact_fx_world(unsigned material, const float point[3], const float normal[3])
{
    if (!enabled()) return;
    int k = -1;
    for (int i = 0; i < 5; i++) if (k_kind[i].mat == (material & 0x3fu)) { k = i; break; }
    if (k < 0) return;                                       /* FUN_8c0d82ee: nothing */
    if (!s_init) { s_init = 1; for (int i = 0; i < 5; i++) for (int j = 0; j < IMPACT_RING; j++) s_ring[i][j].slot = -1; }

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    int j = s_next[k];
    s_next[k] = (j + 1) % IMPACT_RING;                       /* G_8c151da4.. = (n + 1) % 15 */
    GameObject *o = (s_ring[k][j].slot >= 0) ? objman_get(mgr, s_ring[k][j].slot) : NULL;
    if (!o || o != s_ring[k][j].ptr || strcmp(o->aob_path, k_kind[k].path) != 0) {
        o = objman_create_from_aob(mgr, k_kind[k].path, point[0], point[1], point[2], 1.0f);
        if (!o || !o->aob_model) { s_ring[k][j].slot = -1; return; }
        s_ring[k][j].slot = mgr->count - 1;
        s_ring[k][j].ptr  = o;
        /* no physics, no snapping; invisible so the 8-corner helper box
         * (*_Hit_Dummy) neither draws nor catches shots -- the particle pass
         * draws running emitters whatever the owner's flags */
        o->flags &= ~(OBJ_FLAG_ACTIVE | OBJ_FLAG_VISIBLE);
    }
    obj_set_pos(o, point[0], point[1], point[2]);
    /* (1100) CORRECTED: not a random turn.  0x8c0d87f4..0x8c0d8814:
     * FUN_8c098b88(&G_8c23fc74, v, zero) with v = the hit normal (glass,
     * material 9: -normal), i.e. the direction d = -v -- into the surface,
     * out of it for glass; FUN_8c09ab4a turns the object's local z onto it
     * (roll 0).  Port: obj_local_to_world maps local z to (-sin b,
     * sin a cos b, cos a cos b), so b = asin(-dx), a = atan2(dy, dz).
     * HH_IMPACT_FX_RANDOM=1 = the (1086) random yaw. */
    static int rnd = -1;
    if (rnd < 0) { const char *e = getenv("HH_IMPACT_FX_RANDOM"); rnd = (e && e[0] == '1'); }
    float nl = normal ? sqrtf(normal[0]*normal[0] + normal[1]*normal[1] + normal[2]*normal[2]) : 0.0f;
    if (rnd || nl < 1e-6f) {
        o->rot[0] = 0.0f; o->rot[2] = 0.0f;
        o->rot[1] = (float)rand() / (float)RAND_MAX * 6.2831853f;
    } else {
        float sg = (material & 0x3fu) == 9 ? 1.0f : -1.0f;
        float d[3] = { sg * normal[0] / nl, sg * normal[1] / nl, sg * normal[2] / nl };
        if (d[0] > 1.0f) d[0] = 1.0f;
        if (d[0] < -1.0f) d[0] = -1.0f;
        o->rot[1] = asinf(-d[0]);
        o->rot[0] = atan2f(d[1], d[2]);
        o->rot[2] = 0.0f;
    }
    int started = 0;
    for (int e = 0; e < o->aob_model->emitter_count; e++) {
        started += asb_emitter_named(s_ring[k][j].slot, o->aob_model->emitters[e].name, 1);
    }
    if (getenv("HH_IMPACT_TRACE"))
        fprintf(stderr, "[impact] Effekt %s #%d bei (%.0f, %.0f, %.0f): %d/%d Emitter gestartet\n",
                k_kind[k].path, j, point[0], point[1], point[2], started, o->aob_model->emitter_count);
}
