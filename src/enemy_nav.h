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
 * node is the current one -- the caller walks the last leg straight;
 * returns -1 when the goal's node cannot be reached (FUN_8c01e5d2's -1,
 * e.g. behind a broken edge, (771)).  (774) The DC's three walk executors
 * (FUN_8c0dd57c/FUN_8c0dd7f0/FUN_8c0dda44) do NOT walk straight then: they
 * set enemy+0x148 = 1 and end the step, and the enemy tick FUN_8c0582f4
 * answers +0x148 (with +0x15c) with FUN_8c05ba24 -- subgoal stack cleared,
 * speed 0, goal released: the enemy stops and replans.
 * `*node_io` carries the node the enemy currently counts as reached
 * (-1 = unknown: the nearest is taken). */
int enemy_nav_next(const AgdPath *path, int *node_io, const float from[3],
                   const float goal[3], float out[3]);

/* (771) "BROKEN PATHS" -- the DC's name, from the debug menu's RENDER
 * BROKEN PATHS (0x8c1367d0).  A global table of blocked edges, one record
 * per path (0x8c189ed8, 0x208 bytes: path pointer, 128 u16 pairs, count;
 * DAT_8c147c44 records in use, zeroed with the level by FUN_8c094e6c).
 *   break  FUN_8c01ec40: find/append the path's record, append (a,b)
 *          unless (a,b) or (b,a) is already there
 *   repair FUN_8c01f100: remove the FIRST pair matching either way round
 *          (the rest shift down)
 *   test   FUN_8c01f2ba: a pair blocks the edge (u,v) when p0 is u or v
 *          AND p1 is u or v -- undirected, and a degenerate pair (x,x)
 *          (both points nearest the same node) blocks every edge at x.
 *          FUN_8c01e5d2's neighbour loop inlines it as "exactly two of
 *          the four compare equal", the same for u != v.
 * enemy_nav_next() skips blocked edges.  Scripts reach this through
 * API[479]/[480] with two points; enemy_nav_nearest() is the DC's
 * FUN_8c01f048 lookup (squared 3D distance, FUN_8c01155a, lowest index
 * on a tie). */
/* (956) G_8c189ed4: the path length (g at the goal's node, the first leg
 * from the fine position included) of the last enemy_nav_next() search;
 * -1 when it found no path.  FUN_8c018614 compares these lengths. */
float enemy_nav_last_length(void);

void enemy_nav_break_edge(const AgdPath *path, int a, int b);
void enemy_nav_repair_edge(const AgdPath *path, int a, int b);
void enemy_nav_break_node(const AgdPath *path, int n);    /* (1749) FUN_8c01eddc: every edge (n, neighbour), no check for doubles */
void enemy_nav_repair_node(const AgdPath *path, int n);   /* FUN_8c01ef14: every pair that names n */
int  enemy_nav_edge_broken(const AgdPath *path, int u, int v);
int  enemy_nav_broken_count(const AgdPath *path);
void enemy_nav_broken_reset(void);        /* with the level's .AGD */

#endif
