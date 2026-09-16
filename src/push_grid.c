#include "push_grid.h"
#include "push_grid_data.h"

#include <stdio.h>
#include <string.h>

/* Runtime half of the DC's grid record: the two fields the image ships as
 * zero (+0x50 object slots, +0x68 active) plus a mutable copy of the cell
 * bytes, whose 4th byte is the DC's occupancy flag. */
static struct {
    int active;
    GameObject *obj[PUSH_GRID_MAX_ENTRIES];   /* NULL = empty */
} g_state_pg[PUSH_GRID_COUNT];

static unsigned char g_cells[sizeof PUSH_GRID_CELLS];
static int g_oob_writes;
static int g_inited;

static void ensure_init(void)
{
    if (g_inited) return;
    g_inited = 1;
    push_grid_reset();
}

void push_grid_reset(void)
{
    g_inited = 1;
    g_oob_writes = 0;
    memcpy(g_cells, PUSH_GRID_CELLS, sizeof g_cells);
    for (int i = 0; i < PUSH_GRID_COUNT; i++) {
        g_state_pg[i].active = 0;
        for (int e = 0; e < PUSH_GRID_MAX_ENTRIES; e++)
            g_state_pg[i].obj[e] = NULL;
    }
}

/* FUN_8c048724.  This port keeps the start cells in the ROM table itself
 * (crates do not move here yet -- FUN_8c048a0a, the pushing loop, is not
 * ported), so "back to the start cell" is a re-placement. */
int push_grid_restore(void)
{
    ensure_init();
    int n = 0;
    for (int i = 0; i < PUSH_GRID_COUNT; i++) {           /* FUN_8c048984 */
        const PushGridDef *g = &PUSH_GRIDS[i];
        for (int c = 0; c < g->w * g->h && g->cell_ofs + c * 4 + 3 < (int)sizeof g_cells; c++)
            g_cells[g->cell_ofs + c * 4 + 3] = 0;
    }
    for (int i = 0; i < PUSH_GRID_COUNT; i++)
        for (int e = 0; e < PUSH_GRID_MAX_ENTRIES; e++)
            if (g_state_pg[i].obj[e] && push_grid_place(i, e, g_state_pg[i].obj[e])) n++;
    return n;
}

int push_grid_count(void) { return PUSH_GRID_COUNT; }

const PushGridDef *push_grid_def(int grid)
{
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return NULL;
    return &PUSH_GRIDS[grid];
}

int push_grid_oob_writes(void) { return g_oob_writes; }

int push_grid_is_active(int grid)
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    return g_state_pg[grid].active;
}

/* FUN_8c0489e8: sets the record's active flag and a parallel per-grid int. */
int push_grid_activate(int grid)
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    g_state_pg[grid].active = 1;
    return 1;
}

/* The position half of FUN_8c048842, verbatim: the record's origin vec3 is
 * copied, then X and Z get `cell * cell_size` fused-multiply-added onto
 * them. Y is never touched -- the grid is flat, its height comes from the
 * origin alone. */
int push_grid_cell_world(int grid, int cx, int cy, float out[3])
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    const PushGridDef *g = &PUSH_GRIDS[grid];
    out[0] = g->origin[0] + (float)cx * g->cell_size;
    out[1] = g->origin[1];
    out[2] = g->origin[2] + (float)cy * g->cell_size;
    return 1;
}

int push_grid_place(int grid, int entry, GameObject *obj)
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    if (entry < 0 || entry >= PUSH_GRID_MAX_ENTRIES) return 0;
    if (!obj) return 0;

    const PushGridDef *g = &PUSH_GRIDS[grid];
    int cx = g->coord[entry][0];
    int cy = g->coord[entry][1];

    float p[3];
    push_grid_cell_world(grid, cx, cy, p);
    obj_set_pos(obj, p[0], p[1], p[2]);

    g_state_pg[grid].obj[entry] = obj;

    /* FUN_8c048842's last statement: mark the cell occupied. Two of the
     * shipped grids (16 and 21) name a start cell that lies outside their
     * own w*h array -- on the DC that write lands in the next grid's
     * cells. Counted here instead of reproduced. */
    int idx = cy * g->w + cx;
    if (idx >= 0 && idx < g->w * g->h)
        g_cells[g->cell_ofs + idx * 4 + 3] = 1;
    else
        g_oob_writes++;

    return 1;
}
