#ifndef HH_ENEMY_NAV_H
#define HH_ENEMY_NAV_H

#include "agd_loader.h"

/* (655) The enemy's path finder over an .AGD PATH graph -- the DC's
 * FUN_8c01e5d2 (project_astar_cost_function): a real A* (f = g + h, both
 * the 3D straight-line metric of FUN_8c01e580, admissible and consistent)
 * from the node nearest the enemy (enemy+0x2c patrol / +0x30 search) to
 * the node nearest the goal, returning THE NEXT WAYPOINT rather than the
 * path (0x8c01eb7c walks the predecessor chain back).  The graph is the
 * level's `Path_Search*` group: 63 nodes at the median, 3.16 links each.
 *
 * Two departures, both stated: the DC's search does not stop at the goal
 * and scans its open list linearly (~O(n^2)); this one stops when the
 * goal node closes, which yields the same path.  The DC's 5th argument
 * (add the first leg from the fine position) is 1 at all 14 sites and is
 * assumed here. */

/* Returns the index of the node nearest `pos`, or -1 for an empty path. */
int enemy_nav_nearest(const AgdPath *path, const float pos[3]);

/* Next waypoint from `from` toward `goal`.  Returns 1 and writes `out`
 * (a node position) while a graph step remains; returns 0 when the goal's
 * node is the current one -- the caller walks the last leg straight.
 * `*node_io` carries the node the enemy currently counts as reached
 * (-1 = unknown: the nearest is taken). */
int enemy_nav_next(const AgdPath *path, int *node_io, const float from[3],
                   const float goal[3], float out[3]);

#endif
