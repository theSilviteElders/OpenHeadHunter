#include "push_grid.h"
#include "push_grid_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Runtime half of the DC's grid record: the two fields the image ships as
 * zero (+0x50 object slots, +0x68 active) plus a mutable copy of the cell
 * bytes, whose 4th byte is the DC's occupancy flag. */
static struct {
    int active;
    GameObject *obj[PUSH_GRID_MAX_ENTRIES];   /* NULL = empty */
    int coord[PUSH_GRID_MAX_ENTRIES][2];      /* (693) the record's mutable coord pair */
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
        for (int e = 0; e < PUSH_GRID_MAX_ENTRIES; e++) {
            g_state_pg[i].obj[e] = NULL;
            g_state_pg[i].coord[e][0] = PUSH_GRIDS[i].coord[e][0];
            g_state_pg[i].coord[e][1] = PUSH_GRIDS[i].coord[e][1];
        }
    }
}

/* FUN_8c048724: occupancy cleared, every entry's coord pair back to the
 * start cell, every crate placed there again. */
int push_grid_restore(void)
{
    ensure_init();
    int n = 0;
    for (int i = 0; i < PUSH_GRID_COUNT; i++) {           /* FUN_8c048984 */
        const PushGridDef *g = &PUSH_GRIDS[i];
        for (int c = 0; c < g->w * g->h && g->cell_ofs + c * 4 + 3 < (int)sizeof g_cells; c++)
            g_cells[g->cell_ofs + c * 4 + 3] = 0;
        for (int e = 0; e < PUSH_GRID_MAX_ENTRIES; e++) {
            g_state_pg[i].coord[e][0] = g->coord[e][0];
            g_state_pg[i].coord[e][1] = g->coord[e][1];
        }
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
    g_state_pg[grid].coord[entry][0] = cx;
    g_state_pg[grid].coord[entry][1] = cy;
    if (getenv("HH_CRATE_TEST") && obj->aob_model) {
        float mn[3], mx[3];
        if (push_grid_entry_box(grid, entry, mn, mx))
            fprintf(stderr, "[crate] grid %d entry %d '%s': box x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f (cell %.0f)\n",
                    grid, entry, obj->name, mn[0], mx[0], mn[1], mx[1], mn[2], mx[2], g->cell_size);
    }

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

int push_grid_entry_cell(int grid, int entry, int *cx, int *cy)
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    if (entry < 0 || entry >= PUSH_GRID_MAX_ENTRIES) return 0;
    if (cx) *cx = g_state_pg[grid].coord[entry][0];
    if (cy) *cy = g_state_pg[grid].coord[entry][1];
    return 1;
}

GameObject *push_grid_entry_object(int grid, int entry)
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return NULL;
    if (entry < 0 || entry >= PUSH_GRID_MAX_ENTRIES) return NULL;
    return g_state_pg[grid].obj[entry];
}

int push_grid_entry_box(int grid, int entry, float out_min[3], float out_max[3])
{
    const GameObject *o = push_grid_entry_object(grid, entry);
    if (!o || !o->aob_model || o->aob_model->vertex_count <= 0) return 0;
    const AOBModel *m = o->aob_model;
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    int used = 0;
    /* The crate body only: Crate1 carries an 'alphashadow' plane 185
     * wide under a 110 crate, and that must not be footing. */
    for (int si = 0; si < m->surface_count; si++) {
        if (strcasestr(m->surf_texture[si], "shadow")) continue;
        for (int k = 0; k < m->surf_idx_count[si]; k++) {
            int idx = m->surf_idx_start[si] + k;
            if (idx < 0 || idx >= m->index_count) continue;
            int vi = m->indices[idx];
            if (vi < 0 || vi >= m->vertex_count) continue;
            const AOBVertex *v = &m->vertices[vi];
            if (v->x < mn[0]) mn[0] = v->x; if (v->x > mx[0]) mx[0] = v->x;
            if (v->y < mn[1]) mn[1] = v->y; if (v->y > mx[1]) mx[1] = v->y;
            if (v->z < mn[2]) mn[2] = v->z; if (v->z > mx[2]) mx[2] = v->z;
            used++;
        }
    }
    if (!used)
        for (int i = 0; i < m->vertex_count; i++) {
            const AOBVertex *v = &m->vertices[i];
            if (v->x < mn[0]) mn[0] = v->x; if (v->x > mx[0]) mx[0] = v->x;
            if (v->y < mn[1]) mn[1] = v->y; if (v->y > mx[1]) mx[1] = v->y;
            if (v->z < mn[2]) mn[2] = v->z; if (v->z > mx[2]) mx[2] = v->z;
            used++;
        }
    if (!used) return 0;
    for (int k = 0; k < 3; k++) { out_min[k] = o->pos[k] + mn[k]; out_max[k] = o->pos[k] + mx[k]; }
    return 1;
}

int push_grid_cell_flags(int grid, int cx, int cy, unsigned char out[4])
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    const PushGridDef *g = &PUSH_GRIDS[grid];
    if (cx < 0 || cy < 0 || cx >= g->w || cy >= g->h) return 0;
    int ofs = g->cell_ofs + (cy * g->w + cx) * 4;
    if (ofs + 4 > (int)sizeof g_cells) return 0;
    memcpy(out, g_cells + ofs, 4);
    return 1;
}

/* (1696) The crate's OWN cell, as FUN_8c048a0a reads it for the climb mask:
 * cells[cy * w + cx] with no bounds check (only the push and pull targets are
 * checked).  Four shipped grids name start cells outside their own w x h:
 * 16, 21, 22 and 23, the sewer's invisible climbing crates along the
 * walkway -- and the DC then reads on in the next grid's cells, which lie
 * gaplessly behind: all 0x0f, climbable from every side.  The bounds check
 * above refused them.  HH_CLIMB_CELL_OLD=1 = alt. */
int push_grid_entry_flags(int grid, int entry, unsigned char out[4])
{
    static int old = -1;
    int cx, cy;
    if (old < 0) { const char *e = getenv("HH_CLIMB_CELL_OLD"); old = (e && e[0] == '1'); }
    if (!push_grid_entry_cell(grid, entry, &cx, &cy)) return 0;
    if (old) return push_grid_cell_flags(grid, cx, cy, out);
    int ofs = PUSH_GRIDS[grid].cell_ofs + (cy * PUSH_GRIDS[grid].w + cx) * 4;
    if (ofs < 0 || ofs + 4 > (int)sizeof g_cells) return 0;
    memcpy(out, g_cells + ofs, 4);
    return 1;
}

/* FUN_8c048de4(push): the entry's current cell is freed, then the push
 * cell (push) or the pull-step cell (pull) is occupied and becomes the
 * entry's coord pair.  Both cells were computed by the caller's scan, so
 * the DC writes without bounds checks; here an off-grid target is refused. */
int push_grid_move_entry(int grid, int entry, int dx, int dy)
{
    ensure_init();
    if (grid < 0 || grid >= PUSH_GRID_COUNT) return 0;
    if (entry < 0 || entry >= PUSH_GRID_MAX_ENTRIES) return 0;
    const PushGridDef *g = &PUSH_GRIDS[grid];
    int cx = g_state_pg[grid].coord[entry][0], cy = g_state_pg[grid].coord[entry][1];
    int nx = cx + dx, ny = cy + dy;
    if (nx < 0 || ny < 0 || nx >= g->w || ny >= g->h) return 0;
    int o0 = g->cell_ofs + (cy * g->w + cx) * 4 + 3;
    int o1 = g->cell_ofs + (ny * g->w + nx) * 4 + 3;
    if (o0 >= 0 && o0 < (int)sizeof g_cells && cx >= 0 && cy >= 0 && cx < g->w && cy < g->h)
        g_cells[o0] = 0;
    if (o1 < (int)sizeof g_cells) g_cells[o1] = 1;
    g_state_pg[grid].coord[entry][0] = nx;
    g_state_pg[grid].coord[entry][1] = ny;
    return 1;
}
