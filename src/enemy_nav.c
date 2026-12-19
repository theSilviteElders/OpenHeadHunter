/* (655) A* over an .AGD PATH graph -- see enemy_nav.h. */
#include "enemy_nav.h"
#include <math.h>
#include <stdlib.h>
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

static float s_last_len = -1.0f;   /* (956) G_8c189ed4 */
float enemy_nav_last_length(void) { return s_last_len; }

int enemy_nav_next(const AgdPath *path, int *node_io, const float from[3],
                   const float goal[3], float out[3])
{
    s_last_len = -1.0f;
    if (!path || path->is_search_points || path->point_count <= 0) return 0;
    int n = path->point_count;
    if (n > NAV_MAX_NODES) n = NAV_MAX_NODES;

    int start = (node_io && *node_io >= 0 && *node_io < n) ? *node_io : enemy_nav_nearest(path, from);
    int target = enemy_nav_nearest(path, goal);
    if (start < 0 || target < 0) return 0;
    if (node_io) *node_io = start;
    if (start == target) { s_last_len = dist3(from, path->points[start].pos); return 0; }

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
        if (cur < 0) return -1;                        /* (774) unreachable: FUN_8c01e5d2 -> -1 */
        if (cur == target) { s_last_len = g[target]; break; }
        state[cur] = 2;
        const AgdPathPoint *cp = &path->points[cur];
        for (int k = 0; k < cp->link_count; k++) {
            int nb = cp->links[k];
            if (nb < 0 || nb >= n || nb == prev[cur]) continue;
            if (enemy_nav_edge_broken(path, cur, nb)) continue;   /* (771) */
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

/* (771) The broken-edge table -- see enemy_nav.h. */
#define NAV_BROKEN_PATHS 16     /* records; the DC has no cap check at all */
#define NAV_BROKEN_PAIRS 128    /* (0x208 - 8) / 4 */

static struct {
    const AgdPath *path;
    short pair[NAV_BROKEN_PAIRS][2];
    short count;
} s_broken[NAV_BROKEN_PATHS];
static int s_broken_n;

void enemy_nav_broken_reset(void) { s_broken_n = 0; }

static int broken_find(const AgdPath *path)
{
    for (int i = 0; i < s_broken_n; i++) if (s_broken[i].path == path) return i;
    return -1;
}

void enemy_nav_break_edge(const AgdPath *path, int a, int b)
{
    if (!path) return;
    int r = broken_find(path);
    if (r < 0) {
        if (s_broken_n >= NAV_BROKEN_PATHS) return;
        r = s_broken_n++;
        s_broken[r].path = path;
        s_broken[r].count = 0;
    }
    for (int i = 0; i < s_broken[r].count; i++) {
        short p0 = s_broken[r].pair[i][0], p1 = s_broken[r].pair[i][1];
        if ((p0 == a && p1 == b) || (p0 == b && p1 == a)) return;
    }
    if (s_broken[r].count >= NAV_BROKEN_PAIRS) return;
    s_broken[r].pair[s_broken[r].count][0] = (short)a;
    s_broken[r].pair[s_broken[r].count][1] = (short)b;
    s_broken[r].count++;
}

/* FUN_8c01f100/FUN_8c01f2ba's form.  FUN_8c01e5d2's inline "exactly two
 * of four" agrees with it for every u != v, which is all the A* asks; the
 * two differ only for u == v, where this one lets a repair of a
 * degenerate (x,x) pair find it. */
static int pair_hits(const short p[2], int u, int v)
{
    return (p[0] == u || p[0] == v) && (p[1] == u || p[1] == v);
}

void enemy_nav_repair_edge(const AgdPath *path, int a, int b)
{
    int r = broken_find(path);
    if (r < 0) return;
    for (int i = 0; i < s_broken[r].count; i++) {
        if (!pair_hits(s_broken[r].pair[i], a, b)) continue;
        s_broken[r].count--;
        memmove(&s_broken[r].pair[i], &s_broken[r].pair[i + 1],
                (size_t)(s_broken[r].count - i) * sizeof(s_broken[r].pair[0]));
        return;
    }
}

/* (1749) by node.  FUN_8c01eddc appends without looking for doubles, and
 * FUN_8c01ef14 removes every pair of the node, so a doubled one does no harm;
 * the port's record stops at 128 pairs. */
void enemy_nav_break_node(const AgdPath *path, int n)
{
    if (!path || n < 0 || n >= path->point_count) return;
    for (int i = 0; i < path->points[n].link_count; i++) enemy_nav_break_edge(path, n, path->points[n].links[i]);
}

void enemy_nav_repair_node(const AgdPath *path, int n)
{
    int r = broken_find(path);
    if (r < 0) return;
    for (int i = 0; i < s_broken[r].count; ) {
        if (s_broken[r].pair[i][0] != n && s_broken[r].pair[i][1] != n) { i++; continue; }
        s_broken[r].count--;
        memmove(&s_broken[r].pair[i], &s_broken[r].pair[i + 1],
                (size_t)(s_broken[r].count - i) * sizeof(s_broken[r].pair[0]));
    }
}

int enemy_nav_edge_broken(const AgdPath *path, int u, int v)
{
    static int off = -1;             /* HH_NAV_BROKEN=0: the control -- ignore the table */
    if (off < 0) { const char *e = getenv("HH_NAV_BROKEN"); off = (e && *e == '0'); }
    if (off) return 0;
    int r = broken_find(path);
    if (r < 0) return 0;
    for (int i = 0; i < s_broken[r].count; i++)
        if (pair_hits(s_broken[r].pair[i], u, v)) return 1;
    return 0;
}

int enemy_nav_broken_count(const AgdPath *path)
{
    int r = broken_find(path);
    return r < 0 ? 0 : s_broken[r].count;
}
