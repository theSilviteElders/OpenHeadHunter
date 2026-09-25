/* patrol_halt.c -- siehe patrol_halt.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include <stdlib.h>

#include "patrol_halt.h"
#include "agd_loader.h"

static struct {
    int path;                              /* AgdFile.paths[]-Index, -1 = frei */
    int node[PATROL_HALT_MAX_POINTS];
    int count;
} g_tab[PATROL_HALT_MAX_PATHS];
static int g_used = 0;                     /* DAT_8c14b654 */

int patrol_halt_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PATROL_HALT"); on = (e && e[0] == '0') ? 0 : 1; }
    return on;
}

int patrol_halt_tracing(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_PATROL_HALT_TRACE") ? 1 : 0;
    return tr;
}

void patrol_halt_reset(void)
{
    for (int i = 0; i < PATROL_HALT_MAX_PATHS; i++) { g_tab[i].path = -1; g_tab[i].count = 0; }
    g_used = 0;
}

static int slot_for(int path_index, int create)
{
    for (int i = 0; i < g_used; i++)
        if (g_tab[i].path == path_index) return i;
    if (!create) return -1;
    if (g_used >= PATROL_HALT_MAX_PATHS) {
        /* FUN_8c07ab84s eigene Meldung: "Too many patrol paths. Increase
         * MAX_PATROL_PATHS..." -- die Grenze ist die der DC, nicht diese. */
        fprintf(stderr, "[patrol] zu viele Patrouillenpfade (Grenze %d)\n",
                PATROL_HALT_MAX_PATHS);
        return -1;
    }
    int i = g_used++;
    g_tab[i].path = path_index;
    g_tab[i].count = 0;
    return i;
}

int patrol_halt_add(int path_index, const AgdPath *path, float x, float y, float z)
{
    (void)y;   /* die DC rechnet ueber FUN_8c0a1d7c; hier zaehlt XZ, wie beim
                * Anfangspunkt des Patrouillenlaeufers */
    if (!path || path->point_count <= 0 || path->is_search_points) return -1;

    int best = -1; float bd = 1e30f;
    for (int k = 0; k < path->point_count; k++) {
        float dx = path->points[k].pos[0] - x, dz = path->points[k].pos[2] - z;
        float d = dx * dx + dz * dz;
        if (d < bd) { bd = d; best = k; }
    }
    if (best < 0) return -1;

    int s = slot_for(path_index, 1);
    if (s < 0) return -1;
    if (g_tab[s].count >= PATROL_HALT_MAX_POINTS) {
        fprintf(stderr, "[patrol] zu viele Haltepunkte in '%s' (Grenze %d)\n",
                path->name ? path->name : "?", PATROL_HALT_MAX_POINTS);
        return -1;
    }
    /* Doppelte nicht zweimal fuehren -- die DC prueft das nicht, aber sie
     * bekommt auch keine zwei Skripte auf denselben Pfad. */
    for (int k = 0; k < g_tab[s].count; k++)
        if (g_tab[s].node[k] == best) return best;

    g_tab[s].node[g_tab[s].count++] = best;
    if (patrol_halt_tracing())
        fprintf(stderr, "[patrol] Haltepunkt '%s' Knoten %d "
                        "(aus %.0f, %.0f, %.0f, %.0f Einheiten entfernt)\n",
                path->name ? path->name : "?", best,
                (double)x, (double)y, (double)z, (double)(bd > 0 ? __builtin_sqrtf(bd) : 0.0f));
    return best;
}

int patrol_halt_is(int path_index, int node)
{
    if (!patrol_halt_enabled()) return 0;
    int s = slot_for(path_index, 0);
    if (s < 0) return 0;
    for (int k = 0; k < g_tab[s].count; k++)
        if (g_tab[s].node[k] == node) return 1;
    return 0;
}

int patrol_halt_count(int path_index)
{
    int s = slot_for(path_index, 0);
    return s < 0 ? 0 : g_tab[s].count;
}
