/* hull_world.c -- see hull_world.h. */
#include "hull_world.h"
#include "aob_loader.h"

#include <stdlib.h>
#include <string.h>

/* v x M, the 3x4 layout bone_point() and mul_3x4 share */
static void node_point(const float m[12], const float v[3], float w[3])
{
    w[0] = v[0]*m[0] + v[1]*m[4] + v[2]*m[8]  + m[3];
    w[1] = v[0]*m[1] + v[1]*m[5] + v[2]*m[9]  + m[7];
    w[2] = v[0]*m[2] + v[1]*m[6] + v[2]*m[10] + m[11];
}

void obj_hull_point_world(const GameObject *o, int hull, const float v[3], float out[3])
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HULL_NODE"); on = !(e && e[0] == '0'); }
    const AOBModel *m = o->aob_model;
    int slot = (on && m && hull >= 0 && hull < m->hull_count) ? m->hulls[hull].node : -1;
    obj_slot_point_world(o, slot, v, out);
}

void obj_slot_point_world(const GameObject *o, int slot, const float v[3], float out[3])
{
    const AOBModel *m = o->aob_model;
    float p[3] = { v[0], v[1], v[2] };
    if (m && slot >= 0) {
        int ni = (slot < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[slot] : -1;
        for (int g = 0; ni >= 0 && ni < m->node_count && g < 64; ni = m->nodes[ni].parent, g++) {
            float t[3];
            node_point(m->nodes[ni].local_matrix, p, t);
            memcpy(p, t, sizeof p);
        }
    }
    obj_local_to_world(o, p, out);
}
