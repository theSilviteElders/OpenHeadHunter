/* (655) A* over an .AGD PATH graph -- see enemy_nav.h. */
#include "enemy_nav.h"
#include <math.h>
#include <string.h>

#define NAV_MAX_NODES 1024      /* the DC's node cap 0x400; never reached (3.4x room) */

static float dist3(const float a[3], const float b[3])
{
    float dx = a[0]-b[0], dy = a[1]-b[1], dz = a[2]-b[2];
    return sqrtf(dx*dx + dy*dy + dz*dz);
}

int enemy_nav_nearest(const AgdPath *path, const float pos[3])
{
    if (!path || path->is_search_points || path->point_count <= 0) return -1;
    int best = -1; float bd = 0.0f;
    for (int i = 0; i < path->point_count; i++) {
        float d = dist3(path->points[i].pos, pos);
        if (best < 0 || d < bd) { bd = d; best = i; }
    }
    return best;
}

int enemy_nav_next(const AgdPath *path, int *node_io, const float from[3],
                   const float goal[3], float out[3])
{
    if (!path || path->is_search_points || path->point_count <= 0) return 0;
    int n = path->point_count;
    if (n > NAV_MAX_NODES) n = NAV_MAX_NODES;

    int start = (node_io && *node_io >= 0 && *node_io < n) ? *node_io : enemy_nav_nearest(path, from);
    int target = enemy_nav_nearest(path, goal);
    if (start < 0 || target < 0) return 0;
    if (node_io) *node_io = start;
    if (start == target) return 0;

    static float g[NAV_MAX_NODES], f[NAV_MAX_NODES];
    static short prev[NAV_MAX_NODES];
    static unsigned char state[NAV_MAX_NODES];        /* 0 untouched, 1 open, 2 closed */
    for (int i = 0; i < n; i++) { g[i] = f[i] = 0.0f; prev[i] = -1; state[i] = 0; }

    const float *tp = path->points[target].pos;
    /* add_first_leg: the fine position's distance to the start node */
    g[start] = dist3(from, path->points[start].pos);
    f[start] = g[start] + dist3(path->points[start].pos, tp);
    state[start] = 1;

    for (;;) {
        int cur = -1; float bf = 0.0f;
        for (int i = 0; i < n; i++)
            if (state[i] == 1 && (cur < 0 || f[i] < bf)) { bf = f[i]; cur = i; }
        if (cur < 0) return 0;                         /* unreachable */
        if (cur == target) break;
        state[cur] = 2;
        const AgdPathPoint *cp = &path->points[cur];
        for (int k = 0; k < cp->link_count; k++) {
            int nb = cp->links[k];
            if (nb < 0 || nb >= n || nb == prev[cur]) continue;
            float ng = g[cur] + dist3(cp->pos, path->points[nb].pos);
            if (state[nb] == 0 || ng < g[nb]) {        /* reopening, as the DC does */
                g[nb] = ng;
                f[nb] = ng + dist3(path->points[nb].pos, tp);
                prev[nb] = (short)cur;
                state[nb] = 1;
            }
        }
    }
    /* Walk the predecessor chain back to the node after `start`. */
    int step = target;
    while (prev[step] >= 0 && prev[step] != start) step = prev[step];
    if (prev[step] < 0) return 0;
    out[0] = path->points[step].pos[0];
    out[1] = path->points[step].pos[1];
    out[2] = path->points[step].pos[2];
    return 1;
}
