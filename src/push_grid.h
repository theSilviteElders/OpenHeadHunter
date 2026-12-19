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
 * Implemented here: activation, placement and the cell bookkeeping of a
 * push (FUN_8c048de4).  The interaction itself -- the player's state 8,
 * FUN_8c10ba30 and the state-8 tick -- is src/crate_push.c (693).
 */
#ifndef PUSH_GRID_H
#define PUSH_GRID_H

#include "object.h"

#ifndef PUSH_GRID_MAX_ENTRIES
#define PUSH_GRID_MAX_ENTRIES 6   /* entries per grid record, as push_grid_data.h */
#endif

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

/* (693) Runtime cell of an entry (the record's coord pair, which
 * FUN_8c048de4 rewrites after every push).  Returns 0 on a bad index. */
int  push_grid_entry_cell(int grid, int entry, int *cx, int *cy);
/* The crate object registered on an entry, NULL when none. */
GameObject *push_grid_entry_object(int grid, int entry);
/* (696) The crate's world-space box, from its model's vertices (the
 * crate models are not all centred: CrateSmall is, Crate1 is not).
 * Returns 0 without an object or model. */
int  push_grid_entry_box(int grid, int entry, float out_min[3], float out_max[3]);
/* The four cell bytes {push_ok, pull_ok, dir_mask, occupied}; returns 0
 * when (cx,cy) lies outside the grid -- FUN_8c048a0a's bounds test. */
int  push_grid_cell_flags(int grid, int cx, int cy, unsigned char out[4]);
/* (1696) the cell an entry stands on, unchecked like the DC. */
int  push_grid_entry_flags(int grid, int entry, unsigned char out[4]);
/* FUN_8c048de4: the old cell freed, the cell (cx+dx, cy+dy) occupied and
 * written into the entry's coord pair.  No checks -- the caller did them. */
int  push_grid_move_entry(int grid, int entry, int dx, int dy);

int  push_grid_is_active(int grid);
int  push_grid_count(void);
const PushGridDef *push_grid_def(int grid);

/* Occupancy writes the shipped data puts outside its own cell array --
 * see todo.md; grids 16 and 21 do this. Diagnostic only. */
int  push_grid_oob_writes(void);

#endif /* PUSH_GRID_H */
