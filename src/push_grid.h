/* push_grid.h -- the crate-grid placement table (API[328] / API[329]).
 *
 * Ground truth: the Dreamcast keeps 30 grid records of 0x6c bytes at
 * 0x8c149284, entirely as *initialised data*, so the whole layout is
 * readable out of 1ST_READ.BIN. src/push_grid_data.h is generated from
 * there by tools/gen_push_grid.py; see that script for the record layout
 * and the three ROM functions it was derived from.
 *
 * What the grids are: every script that fills one spawns `Crate\CrateN`
 * models into it first (API[49] -> API[14] -> API[329]), the DC's
 * per-frame probe FUN_8c048a0a walks the same table asking whether the
 * player may push or pull the crate in front of him, and the cells carry
 * a push flag, a pull flag and a 4-bit direction mask. So this is the
 * crate-pushing system, not a HUD or inventory grid.
 *
 * Implemented here: activation and placement -- the part that decides
 * where a crate stands. The push interaction itself lives in the player
 * state machine (FUN_8c10ba30, player state 8) and is not ported.
 */
#ifndef PUSH_GRID_H
#define PUSH_GRID_H

#include "object.h"

typedef struct {
    int   w, h;               /* cell counts; occupancy index = cy*w + cx */
    float cell_size;          /* world units per cell */
    float origin[3];          /* world position of cell (0,0) */
    int   count;              /* how many crate entries this grid defines */
    int   coord[6][2];        /* per-entry start cell, (cx, cy) */
    int   cell_ofs;           /* into PUSH_GRID_CELLS */
} PushGridDef;

/* Drop all runtime state (active flags, occupancy, object slots). */
void push_grid_reset(void);

/* (690) FUN_8c048724, from the Continue restore (FUN_8c0dcc50): occupancy
 * cleared (FUN_8c048984), every entry's cell back to the ROM's start cell,
 * and every registered crate placed there again (FUN_8c048842).  Returns
 * how many crates it moved back. */
int  push_grid_restore(void);

/* API[328]: mark a grid active. Returns 0 on a bad index. */
int  push_grid_activate(int grid);

/* API[329]: put `obj` on this grid's entry cell and move it there.
 * Returns 0 on a bad index or a NULL object. */
int  push_grid_place(int grid, int entry, GameObject *obj);

/* World position of a cell centre. Returns 0 on a bad grid index. */
int  push_grid_cell_world(int grid, int cx, int cy, float out[3]);

int  push_grid_is_active(int grid);
int  push_grid_count(void);
const PushGridDef *push_grid_def(int grid);

/* Occupancy writes the shipped data puts outside its own cell array --
 * see todo.md; grids 16 and 21 do this. Diagnostic only. */
int  push_grid_oob_writes(void);

#endif /* PUSH_GRID_H */
