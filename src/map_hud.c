/* map_hud.c -- see map_hud.h for the ground truth and the scope note. */

#include "map_hud.h"
#include "hud_sprite.h"   /* (1464) hud_sprite_bind_filter */
#include "agd_loader.h"
#include "asb_level.h"
#include "object.h"
#include "aob_loader.h"
#include "kamui2.h"
#include "asb_vm.h"
#include "hud_radar.h"

#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char  name[64];
    char  label[64];
    int   handle;        /* map object, objman slot (-1 = none) */
    int   bank;          /* DC 0x8C245038[i] */
    int   tag;           /* DC 0x8C245718[i] */
    float place[5];      /* API[297]'s five floats */
    int   placed;
} MapInstance;

static MapInstance g_maps[MAP_HUD_MAX];
static int         g_map_count = 0;
static int         g_map_active = -1;
static int         g_map_mode   = 0;    /* (1450) 0x8c244410 */

/* The five singletons. The DC creates each at most once per session and never
 * frees them; here they are dropped with the pool, since this port's object
 * manager is cleared per level anyway. */
static int  g_marker[5] = { -1, -1, -1, -1, -1 };
static const char *const MARKER_NAME[5] = {
    "MapTargetTriggerDevice",
    "MapTargetPrimary",
    "MapTargetReference",
    "MapTargetJack",
    "MapOriginJack",
};

typedef struct {
    int   used;      /* DC +0x00 */
    int   arg3;      /* DC +0x04 */
    float x, y;      /* DC +0x08 / +0x10, map space */
    int   marker;    /* DC +0x14, as an index into g_marker[] */
    int   kind;      /* DC +0x18 */
    int   arg5;      /* DC +0x1c */
} MapIcon;

static MapIcon g_icons[MAP_ICON_MAX];

void map_hud_init(void);   /* defined at the bottom, next to the draw hook */

static int spawn_hidden(const char *prefix, const char *name)
{
    char path[300];
    if (!agd_resolve_object_model(prefix, name, path, sizeof(path))) {
        fprintf(stderr, "[map] model not found: %s%s\n", prefix, name);
        return -1;
    }
    ObjectManager *mgr = objman_get_global();
    GameObject *obj = objman_create_from_aob(mgr, path, 0.0f, 0.0f, 0.0f, 1.0f);
    if (!obj) { fprintf(stderr, "[map] spawn failed: %s%s\n", prefix, name); return -1; }

    /* A map mesh is a HUD element. The DC draws it from the menu pass, which
     * this port does not have -- leaving it visible would put a floor plan in
     * the middle of the level. See map_hud.h. */
    obj->flags       &= ~OBJ_FLAG_VISIBLE;
    obj->anim_playing = 0;
    obj->anim_time    = 0.0f;
    snprintf(obj->name, sizeof(obj->name), "%s", name);
    return mgr->count - 1;
}

static void ensure_markers(void)
{
    for (int i = 0; i < 5; i++)
        if (g_marker[i] < 0) g_marker[i] = spawn_hidden("IngameMenu\\", MARKER_NAME[i]);
}

static AOBModel *map_model(int index)
{
    if (index < 0 || index >= g_map_count) return NULL;
    int h = g_maps[index].handle;
    if (h < 0) return NULL;
    ObjectManager *mgr = objman_get_global();
    if (h >= mgr->count || !mgr->slots[h]) return NULL;
    return mgr->slots[h]->aob_model;
}

/* FUN_8c08c52c's reveal loop:
 *
 *     for (i = 0; i < surface_count; i++)
 *         icon_state[i] = cond_flag(bank, i) ? 0xfe : 0;
 *
 * `icon_state` is the object's `+0x1a4` per-surface byte array; 0 means the
 * surface is not drawn, 0xfe means it is, and 0xff is used for the one surface
 * the creation path force-reveals. This port has the same array one bit wide
 * (AOBModel::surf_visible), so the three states collapse to drawn / not drawn.
 * The nuance that is lost: the DC can tell "revealed normally" from "revealed
 * because it is the origin", and nothing here reads that difference yet. */
static void apply_reveal(int index)
{
    AOBModel *m = map_model(index);
    if (!m) return;

    /* HH_MAP_REVEAL=1 reveals everything. Not a cheat: an unexplored map is
     * correctly blank, so without this there is no way to tell "the reveal
     * gate works" apart from "the mesh does not draw" -- the two look
     * identical on screen. It is the control surface for the draw path. */
    static int force = -1;
    if (force < 0) {
        const char *e = getenv("HH_MAP_REVEAL");
        force = (e && e[0] == '1');
    }

    int bank = g_maps[index].bank;
    /* FUN_8c08ca08, the per-frame alpha writer the two map draw routines
     * (FUN_8c08bc4c / FUN_8c08bd1c) call, reads ONE bit past the last
     * surface as an override:
     *
     *     if (flag(bank, i) || flag(bank, surface_count)) alpha[i] = a * f;
     *     else                                             alpha[i] = 0;
     *
     * So bit `surface_count` of the map's bank means "draw the whole map",
     * whatever the per-surface bits say. Its only writer is FUN_8c08cb24 =
     * API[298]; the creation loop (FUN_8c08c52c) never consults it. (622) */
    int all = asb_cond_flag_query(bank, m->surface_count);
    for (int si = 0; si < m->surface_count && si < AOB_MAX_SURFACES; si++)
        m->surf_visible[si] = (uint8_t)(force || all || asb_cond_flag_query(bank, si) ? 1 : 0);
}

int map_hud_create(const char *name, int bank, int tag)
{
    if (!name) name = "";

    /* NO find-or-create, despite the API's inherited name. FUN_8c08c52c has no
     * scan of any kind: it fills slot DAT_8c14d78c and post-increments, every
     * single call. A dedup pass was written here first, from the name
     * "create_or_get_radar_map_instance" rather than from the function, and it
     * was wrong in a way that showed up immediately -- collapsing two
     * registrations shifts every later pool index, and API[297] addresses
     * instances BY INDEX. The measured symptom was a level whose region labels
     * landed one map too early and whose last place call reported "index 3 out
     * of range (3 registered)". Appending unconditionally fixed both.
     *
     * Consequence worth knowing: a level that registers the same map asset
     * twice really does get two objects. That is what the DC does. */

    if (g_map_count >= MAP_HUD_MAX) {
        fprintf(stderr, "[map] pool full, dropping '%s'\n", name);
        return -1;
    }

    int idx = g_map_count++;
    MapInstance *mi = &g_maps[idx];
    memset(mi, 0, sizeof(*mi));
    mi->handle = -1;
    mi->bank   = bank;
    mi->tag    = tag;
    snprintf(mi->name, sizeof(mi->name), "%s", name);
    if (getenv("HH_MAP_TRACE"))
        fprintf(stderr, "[map] Karte %d '%s' Bank 0x%x Hoehe %d\n", idx, name, bank, tag);   /* (1162) */

    /* `if (strlen(name) < 4) pool[count] = 0;` -- the DC registers the slot
     * without an object. Transcribed rather than tidied away: a script that
     * passes a stub name still consumes an index, and the returned index is
     * what every following API[297] uses.
     *
     * ANSWERED 2026-08-20, and the guard is not defensive padding -- shipped
     * data really does this. S27_HQ_3.ASB registers four map slots and its
     * first two pass `ADDR_B 0x30`, which is data-section offset 48, which
     * holds the four bytes `64 00 00 00` -- the one-character string "d",
     * sitting between 'HQ_4_MAP' and the region labels 'F1'/'F2'/'F3'/'F4'.
     * The archive ships map meshes for floors 3 and 4 only, so the level
     * registers F1 and F2 as deliberately assetless slots to keep the index
     * space lined up with the labels.
     *
     * That closes an open question from the previous pass, which suspected
     * this port was mis-resolving a computed string argument. It is not: the
     * bytes are literal, ADDR_B points straight at them, and both the DC and
     * this port read the same "d". */
    if (strlen(name) < 4) return idx;

    /* FUN_8c08c52c's own first act, before anything else: `_memset(0x8c245c68,
     * 0, 0x200)` -- creating a map clears the whole 16-slot icon table. */
    memset(g_icons, 0, sizeof(g_icons));

    /* Hook the overlay the first time a level actually registers a map, so no
     * startup path outside this file has to know about it. */
    map_hud_init();

    ensure_markers();
    mi->handle = spawn_hidden("Maps\\", name);
    /* (1450) FUN_8c08c52c's tail, which (1341) read only for the tipping:
     *   if (*0x8c244410 != 0) { ... tip sub-object 0 into the screen plane;
     *       state[0] = 0xff; FUN_8c070f98(bank, 0, 1); }
     *   si = FUN_8c08cc18(0);   -- "Map00" in the ACTIVE map
     *   if (si >= 0) FUN_8c070f98(bank, si, 1);
     * So with the map mode of API[289] set (the outdoor/motorbike levels
     * pass 1) sub-object 0 is revealed at creation: FORTUNE_HILL's only one
     * is `Angelas_MAP`, the blue road line the original radar shows from the
     * first frame (Originalvideo 2026-11-30); in the port it never appeared,
     * no script sets bank 143.  HH_MAP_CREATE_REVEAL_OLD=1 = without. */
    {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_MAP_CREATE_REVEAL_OLD"); old = (e && e[0] == '1'); }
        if (!old && mi->handle >= 0) {
            if (g_map_mode != 0) asb_cond_flag_write(bank, 0, 1);
            if (g_map_active >= 0 && g_map_active < g_map_count) {
                AOBModel *am = map_model(g_map_active);
                int si = am ? aob_find_surface_by_name(am, "Map00") : -1;
                if (si >= 0) asb_cond_flag_write(bank, si, 1);
            }
            if (getenv("HH_MAP_TRACE"))
                fprintf(stderr, "[map] Karte %d '%s': Kartenmodus %d -> Bit 0 %s\n", idx, name, g_map_mode,
                        g_map_mode ? "gesetzt" : "nicht gesetzt");
        }
    }
    apply_reveal(idx);
    return idx;
}

/* (1450) 0x8c244410, written by API[289] (FUN_8c083bcc, (1341)) */
void map_hud_set_mode(int mode) { g_map_mode = mode; }

void map_hud_place_region(int index, const char *label, const float v[5])
{
    if (index == -1) {
        for (int i = 0; i < g_map_count; i++) map_hud_place_region(i, label, v);
        return;
    }
    if (index < 0 || index >= g_map_count) {
        /* The DC asserts here with "Map is out of range, cannot place ...". */
        fprintf(stderr, "[map] place: index %d out of range (%d registered)\n",
                index, g_map_count);
        return;
    }
    MapInstance *mi = &g_maps[index];
    if (label) snprintf(mi->label, sizeof(mi->label), "%s", label);
    for (int i = 0; i < 5; i++) mi->place[i] = v[i];
    mi->placed = 1;
    if (getenv("HH_MAP_TRACE"))
        fprintf(stderr, "[map] API[297] Karte %d '%s': %.3f %.3f %.3f %.3f %.3f\n", index, mi->label, v[0], v[1], v[2], v[3], v[4]);

    /* FUN_8c08cd08 writes obj+8 (the position triple) plus two further pairs
     * at +0x1c/+0x20 and +0x2c/+0x30, each of the five popped floats scaled by
     * a constant (DAT_8c08cdb0) that sits in paired-single FPU code and was not
     * read out. The position is the one field with an unambiguous equivalent
     * here, so it is the one that is written; the other two pairs are DC struct
     * offsets whose meaning on that object type is not established, and are
     * kept as data on the instance instead of being aimed at a guessed field.
     *
     * The DC additionally gates the index == -1 sweep on game mode 6 -- the
     * MOTORBIKE/outdoor mode, not "the map screen is open" (that misreading is
     * corrected in API[297]'s own comment). Not reproduced: this port's mode 6
     * is not entered by the same route, and gating on it would silently drop
     * every call rather than approximate one. */
    ObjectManager *mgr = objman_get_global();
    if (mi->handle >= 0 && mi->handle < mgr->count && mgr->slots[mi->handle])
        obj_set_pos(mgr->slots[mi->handle], v[0], v[1], v[2]);
}

void map_hud_set_icon_state(int index, int icon)
{
    if (index < 0 || index >= g_map_count || icon < 0) return;
    /* FUN_8c08cb60: writes 0xfe into the icon-state array and then calls
     * FUN_8c070f98(bank, icon, 1) -- the same flag write the creation path
     * uses, so the reveal survives a refresh. Setting the flag is the part
     * that carries state; the byte write is what apply_reveal() recomputes. */
    asb_cond_flag_write(g_maps[index].bank, icon, 1);
    apply_reveal(index);
}

void map_hud_clear_icon_state(int index, int icon)
{
    if (index < 0 || index >= g_map_count || icon < 0) return;
    /* FUN_8c08cbd4 (API[294]): byte-for-byte the mirror of FUN_8c08cb60 --
     * writes 0 instead of 0xfe into the icon-state array and clears the same
     * flag instead of setting it. (622) */
    asb_cond_flag_write(g_maps[index].bank, icon, 0);
    apply_reveal(index);
}

void map_hud_reveal_all(int index)
{
    AOBModel *m = map_model(index);
    if (!m) return;
    /* FUN_8c08cb24 (API[298]): `flag_write(bank[idx], model->surface_count, 1)`
     * -- the u16 at model+6 is the sub-mesh count, so the bit it sets is the
     * one just past the last surface: the whole-map override apply_reveal()
     * reads. There is no per-surface byte write here, unlike the two
     * siblings. (622) */
    asb_cond_flag_write(g_maps[index].bank, m->surface_count, 1);
    apply_reveal(index);
}

void map_hud_refresh(void)
{
    for (int i = 0; i < g_map_count; i++) apply_reveal(i);
}

void map_hud_place_icon(float x, float y, int kind, int arg3, int arg5)
{
    ensure_markers();

    /* FUN_8c08d020's search, verbatim: from slot 3 upward, stop at the slot
     * that already holds this exact (x, y) -- an exact float compare, which is
     * fine because the coordinates come straight from the script's literals
     * and are never arithmetic results -- or at the first unoccupied one. If
     * neither is found before slot 16 the call is dropped, which is also what
     * the DC does (its loop simply returns). */
    int slot = -1;
    for (int i = MAP_ICON_FIRST; i < MAP_ICON_MAX; i++) {
        if (g_icons[i].x == x && g_icons[i].y == y) { slot = i; break; }
        if (!g_icons[i].used) { slot = i; break; }
    }
    if (slot < 0) return;

    /* `if (param_4 == 2) marker = _DAT_8c245fd4; else marker = (&_fd0)[param_4]`
     * -- kind 2 picks marker 1, not marker 2. That reads like an original slip
     * (MapTargetReference then has no way to be selected), and it is left
     * alone: this port has no evidence about which behaviour the game wants,
     * only about which one it has. */
    int marker = (kind == 2) ? 1 : kind;
    /* MEASURED: the corpus passes kinds well outside 0..4 (2, 8 and 10 at
     * S31_FA's sites), so the DC's indexed array reaches past the five
     * markers the map-creation path fills. Anything out of range keeps its
     * kind and gets no mesh, instead of being folded onto a marker that
     * happens to exist -- a wrong icon is worse than a missing one, and the
     * kind is what a later pass needs to resolve the rest of the array. */
    if (marker < 0 || marker >= 5) marker = -1;

    MapIcon *ic = &g_icons[slot];
    ic->used   = 1;
    ic->x      = x;
    ic->y      = y;
    ic->kind   = kind;
    ic->arg3   = arg3;
    ic->arg5   = arg5;
    ic->marker = marker;
}

int map_hud_icon_count(void)
{
    int n = 0;
    for (int i = 0; i < MAP_ICON_MAX; i++) if (g_icons[i].used) n++;
    return n;
}


int map_hud_active(void) { return g_map_active; }

static int g_region_si = -2;      /* (1780) surface of the current cell, -2 = look it up */

void map_hud_reset(void)
{
    g_region_si = -2;
    memset(g_maps, 0, sizeof(g_maps));
    memset(g_icons, 0, sizeof(g_icons));
    g_map_count = 0;
    /* (559) Der DC setzt hier auch den AKTIVEN Eintrag zurueck
     * (`DAT_8c14d790 = 0` und `_DAT_8c245f68 = 0` in `FUN_8c08c47c`).
     * Ohne diese Zeile zeigte `g_map_active` nach einem Reset auf einen
     * Platz, den es nicht mehr gibt -- `map_hud_set_active()` prueft nur
     * beim SETZEN gegen `g_map_count`, nicht danach. */
    g_map_active = -1;
    for (int i = 0; i < 5; i++) g_marker[i] = -1;
}

int map_hud_visit_region(int index, int cell)
{
    AOBModel *m = map_model(index);
    if (!m || cell <= 0) return -1;
    /* FUN_8c08cc18: "Map0%d" below ten, "Map%d" from ten on; the compare
     * is FUN_8c0dd3a4, case-insensitive (GASSTATION_MAP's nodes are
     * lower-case `map01`). */
    char name[32];
    snprintf(name, sizeof(name), cell < 10 ? "Map0%d" : "Map%d", cell);
    int si = aob_find_surface_by_name(m, name);
    if (si < 0) return -1;
    map_hud_set_icon_state(index, si);
    return si;
}

int map_hud_region_tick(const float pos[3])
{
    static int last_cell = 0;          /* DAT_8c14d794 */
    static int last_map  = -1;
    int idx = g_map_active;
    if (idx < 0) { last_cell = 0; last_map = -1; return 0; }
    if (idx != last_map) { last_cell = 0; last_map = idx; }

    int cell = asb_trigger_grid_classify(idx, pos);
    if (cell < 0) cell = 0;            /* no grid loaded for this map */
    if (cell != last_cell) {
        asb_dispatch_level_event(0x23, (uint32_t)cell, 0);
        int si = map_hud_visit_region(idx, cell);
        g_region_si = -2;
        static int shown = 0;
        if (shown < 12) {
            shown++;
            fprintf(stderr, "[map] region %d of map %d '%s' entered: event 0x23, surface %s\n",
                    cell, idx, map_hud_name(idx) ? map_hud_name(idx) : "?",
                    si >= 0 ? "revealed" : "none named for it");
        }
    }
    else if (cell > 0 && !getenv("HH_MAP_REVEAL_ONCE")) {
        /* (1780) 0x8c04ed3e..0x8c04ed5a: only the event hangs on the change;
         * the surface of the cell is revealed every frame.  After Continue
         * the flag bank is that of the checkpoint while the cell is still the
         * same, so the part of the plan the hero stood on stayed hidden. */
        if (g_region_si == -2) {
            char name[32];
            AOBModel *m = map_model(idx);
            snprintf(name, sizeof(name), cell < 10 ? "Map0%d" : "Map%d", cell);
            g_region_si = m ? aob_find_surface_by_name(m, name) : -1;
        }
        if (g_region_si >= 0 && !asb_cond_flag_query(g_maps[idx].bank, g_region_si)) map_hud_set_icon_state(idx, g_region_si);
    }
    last_cell = cell;
    return cell;
}

int map_hud_count(void) { return g_map_count; }

int map_hud_object(int index)
{
    if (index < 0 || index >= g_map_count) return -1;
    return g_maps[index].handle;
}

const char *map_hud_name(int index)
{
    return (index >= 0 && index < g_map_count) ? g_maps[index].name : "";
}

const char *map_hud_label(int index)
{
    return (index >= 0 && index < g_map_count) ? g_maps[index].label : "";
}

int map_hud_revealed_surfaces(int index)
{
    AOBModel *m = map_model(index);
    if (!m) return -1;
    int n = 0;
    for (int si = 0; si < m->surface_count && si < AOB_MAX_SURFACES; si++)
        if (m->surf_visible[si]) n++;
    return n;
}

void map_hud_selftest(void)
{
    static int done = 0;
    if (done) return;
    const char *env = getenv("HH_MAP_TEST");
    if (!env || env[0] != '1') { done = 1; return; }
    if (g_map_count == 0) return;              /* wait for a level to register one */
    done = 1;

    for (int i = 0; i < g_map_count; i++) {
        AOBModel *m = map_model(i);
        fprintf(stderr, "[map-test] [%d] '%s' label='%s' bank=%d tag=%d obj=%d "
                        "surfaces=%d revealed=%d placed=%d\n",
                i, g_maps[i].name, g_maps[i].label, g_maps[i].bank, g_maps[i].tag,
                g_maps[i].handle, m ? m->surface_count : -1,
                map_hud_revealed_surfaces(i), g_maps[i].placed);
    }

    /* Reveal proof: flip one bank bit and show the count follow it. Without
     * this the reveal path is only asserted, not observed -- an all-hidden map
     * and a broken flag lookup look identical from the outside. */
    int probe = -1;
    for (int i = 0; i < g_map_count; i++) if (map_model(i)) { probe = i; break; }
    AOBModel *m0 = probe >= 0 ? map_model(probe) : NULL;
    if (m0 && m0->surface_count > 0) {
        int before = map_hud_revealed_surfaces(probe);
        for (int si = 0; si < m0->surface_count; si++)
            asb_cond_flag_write(g_maps[probe].bank, si, 1);
        map_hud_refresh();
        int after = map_hud_revealed_surfaces(probe);
        for (int si = 0; si < m0->surface_count; si++)
            asb_cond_flag_write(g_maps[probe].bank, si, 0);
        map_hud_refresh();
        int restored = map_hud_revealed_surfaces(probe);
        fprintf(stderr, "[map-test] reveal sweep on [%d]: %d -> %d -> %d of %d\n",
                probe, before, after, restored, m0->surface_count);

        /* (622) The whole-map bit: set ONE bit (surface_count) and every
         * surface must follow; clear it and they must all go again. Then the
         * API[294] mirror: one surface set, then cleared through the clear
         * path, must read 1 -> 0. Printed as values, not as a verdict. */
        map_hud_reveal_all(probe);
        int whole = map_hud_revealed_surfaces(probe);
        asb_cond_flag_write(g_maps[probe].bank, m0->surface_count, 0);
        map_hud_refresh();
        int whole_off = map_hud_revealed_surfaces(probe);
        map_hud_set_icon_state(probe, 0);
        int one_on = map_hud_revealed_surfaces(probe);
        map_hud_clear_icon_state(probe, 0);
        int one_off = map_hud_revealed_surfaces(probe);
        fprintf(stderr, "[map-test] whole-map bit %d on [%d]: %d -> %d; icon 0 set/clear: %d -> %d\n",
                m0->surface_count, probe, whole, whole_off, one_on, one_off);
    }

    /* Are map meshes modelled in WORLD coordinates? API[305] places icons with
     * world-scale floats, so if the mesh spans the same range the two share a
     * space and one fit transform serves both. Measured rather than assumed. */
    for (int i = 0; i < g_map_count; i++) {
        AOBModel *m = map_model(i);
        if (!m || m->vertex_count <= 0) continue;
        float lo[3] = { m->vertices[0].x, m->vertices[0].y, m->vertices[0].z };
        float hi[3] = { lo[0], lo[1], lo[2] };
        for (int v = 1; v < m->vertex_count; v++) {
            const float c[3] = { m->vertices[v].x, m->vertices[v].y, m->vertices[v].z };
            for (int a = 0; a < 3; a++) {
                if (c[a] < lo[a]) lo[a] = c[a];
                if (c[a] > hi[a]) hi[a] = c[a];
            }
        }
        fprintf(stderr, "[map-test] [%d] bounds x[%.0f,%.0f] y[%.0f,%.0f] z[%.0f,%.0f] verts=%d\n",
                i, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], m->vertex_count);
    }

    for (int i = 0; i < MAP_ICON_MAX; i++)
        if (g_icons[i].used)
            fprintf(stderr, "[map-test] icon[%d] (%.1f, %.1f) kind=%d marker=%d "
                            "arg3=%d arg5=%d\n",
                    i, g_icons[i].x, g_icons[i].y, g_icons[i].kind,
                    g_icons[i].marker, g_icons[i].arg3, g_icons[i].arg5);

    int markers = 0;
    for (int i = 0; i < 5; i++) if (g_marker[i] >= 0) markers++;
    fprintf(stderr, "[map-test] %d instance(s), %d icon(s), %d/5 marker object(s)\n",
            g_map_count, map_hud_icon_count(), markers);

}


/* ------------------------------------------------------------------ */
/* Drawing the map                                                      */
/*                                                                      */
/* MEASURED, and it is what makes this tractable: map meshes are flat   */
/* top-down floor plans modelled in WORLD coordinates. S31_FA's four    */
/* maps span x[-54829,50515] z[-119186,25667] and friends, with y       */
/* constant (0, or a single fixed storey height) -- the same tens-of-   */
/* thousands range API[305] places its icons in. So mesh and icons      */
/* share one space and a single fit transform serves both; no separate  */
/* world->map projection has to be recovered.                            */
/*                                                                      */
/* This is NOT the DC's own renderer. The DC draws these objects through */
/* its menu pass with the placement API[297] supplies (three field       */
/* groups, each scaled by a constant that sits in paired-single FPU      */
/* code). Here the mesh is fitted to a panel by its own bounds, which is */
/* self-consistent and readable but is a substitute, not a transcription.*/
/*                                                                       */
/* VERIFIED 2026-08-20, after two independent defects were fixed. The     */
/* first pass drew nothing and the cause looked like one problem; it was  */
/* two, each hiding the other:                                            */
/*                                                                        */
/*   1. the screenshot path read the back buffer AFTER the swap, so it    */
/*      never captured overlay output at all (fixed in kamui2.c by        */
/*      deferring the capture to just before the swap);                   */
/*   2. this function had no projection of its own and inherited          */
/*      render_contexts()'s 3D one.                                       */
/*                                                                        */
/* Fixing either alone still showed a black frame. The magenta control    */
/* quad is what separated them: with (1) fixed it stayed invisible, which */
/* ruled out the capture and pointed at the draw.                         */
/*                                                                        */
/* Measured on S31_FA with HH_MAP_SHOW=1 HH_MAP_REVEAL=1: the panel fills */
/* its box (19881/19881 samples) and 9% of it is floor-plan geometry.     */
/* HH_MAP_REVEAL exists because an unexplored map is correctly blank --   */
/* without it "the reveal gate works" and "the mesh does not draw" look   */
/* identical.                                                             */
/*                                                                        */
/* Retracted from the previous version of this comment: "every overlay in */
/* this port has the same blind spot, the radar included". Half wrong.    */
/* The capture bug was real and did hide every overlay, but hud_radar.c   */
/* already sets up its own ortho (its glOrtho is further down its draw    */
/* function than the first screenful) -- it was never missing one. Only   */
/* this file was, and reading the first 40 lines of a function is not     */
/* reading the function.                                                  */
/* ------------------------------------------------------------------ */

static int   g_map_visible = 0;

void map_hud_set_visible(int on)   { g_map_visible = !!on; }
int  map_hud_visible(void)         { return g_map_visible; }
void map_hud_set_active(int index)
{
    g_map_active = (index >= 0 && index < g_map_count) ? index : -1;
}

/* (1332) FUN_8c08d180, the first block of FUN_8c04ec14 (once per frame, the
 * possessed object's position _DAT_8c25abac + 8):
 *     if (count > 1 && player) {
 *         sel = 0; prev = tag[0];
 *         for (k = 1; k < count; k++) {
 *             if (pos.y > (float)tag[k] && tag[k] > prev) sel = k;
 *             prev = tag[k];
 *         }
 *         FUN_8c08c4d0(sel);                          // = API[296]
 *         if (strlen(label[sel]) < 3) FUN_8c0b3786(label[sel]);   // radar floor text
 *     }
 * `tag` (0x8c245718, API[292]'s third operand) is therefore a FLOOR HEIGHT,
 * not a type/colour: the corpus passes 50000 (never reached), -50000 and
 * -5000 (B2_MAP, SHIP_B3_MAP).  `label` (0x8c245768 + 0x40 * k) is the
 * string API[297] copies (0x8c08cfb4).  Note `prev` follows every entry, not
 * just the chosen one.  HH_MAP_FLOOR=0 = control arm (no automatic choice). */
static int model_bounds_xz(const AOBModel *m, float lo[2], float hi[2]);
void map_hud_floor_tick(const float pos[3])
{
    static int on = -1, last = -2;
    if (on < 0) { const char *e = getenv("HH_MAP_FLOOR"); on = !(e && e[0] == '0'); }
    if (!on || g_map_count <= 1 || !pos) return;
    int sel = 0, prev = g_maps[0].tag;
    for (int k = 1; k < g_map_count; k++) {
        if (pos[1] > (float)g_maps[k].tag && g_maps[k].tag > prev) sel = k;
        prev = g_maps[k].tag;
    }
    map_hud_set_active(sel);
    if (strlen(g_maps[sel].label) < 3) hud_radar_set_floor_label(g_maps[sel].label);
    if (sel != last && getenv("HH_MAP_TRACE")) {
        const AOBModel *bm = map_model(sel);
        float lo[2], hi[2];
        if (bm && model_bounds_xz(bm, lo, hi))
            fprintf(stderr, "[map] Karte %d Grenzen x %.0f..%.0f z %.0f..%.0f (Lage %.0f %.0f %.0f Massstab %.2f)\n",
                    sel, lo[0], hi[0], lo[1], hi[1], g_maps[sel].place[0], g_maps[sel].place[1], g_maps[sel].place[2], g_maps[sel].place[3]);
    }
    if (sel != last && getenv("HH_MAP_TRACE"))
        fprintf(stderr, "[map] Stockwerk: Karte %d '%s' (Hoehe %d, Held y %.0f, Beschriftung '%s')\n",
                sel, g_maps[sel].name, g_maps[sel].tag, pos[1], g_maps[sel].label);
    { static int n = 0; if (getenv("HH_MAP_FLOOR_POS") && (n++ % 30) == 0)
        fprintf(stderr, "[map] Stockwerkstakt %d: Held y %.0f -> Karte %d\n", n, pos[1], sel); }
    last = sel;
}

/* (1334) The pause menu's MAP tab, FUN_8c08bc4c -> FUN_8c08b85c ->
 * FUN_8c0c5d5a, read raw (todo (1333)/(1334)):
 *   FUN_8c08ca08(shown, 254): sub-object i draws when bank bit i or the
 *     whole-plan bit (bank bit count) is set -- switch byte (int)254 * f,
 *     f = 1.0 for the shown map, 0.75 otherwise;
 *   the corners, tipped once into the screen plane (x, z), go through
 *     FUN_8c0c5d5a(sub, pos, k, 0) at pos = (-jx * k + panX, jz * k + panY)
 *     with k = scale[m] * zoom / 100 (scale = 0x8c245678[m], API[297]'s
 *     third float... see map_hud_scale()) -- the 2D transform of (1175)
 *     with angle 0: screen = pos + k * (x, -z), y down.
 * So Jack (jx, jz) sits on the window origin and north is up.  The window
 * origin itself is the port's reading (the MAP_frame centre); the DC's
 * pos is relative to a centre this pass did not resolve.  Corner colours
 * as in the radar (1176). */
void map_hud_draw_plan(int index, float ox, float oy, float k, float jx, float jz)
{
    const AOBModel *m = map_model(index);
    if (!m || m->vertex_count <= 0) return;
    int bank = g_maps[index].bank;
    int all = asb_cond_flag_query(bank, m->surface_count);
    { const char *e = getenv("HH_MAP_REVEAL"); if (e && e[0] == '1') all = 1; }   /* the same probe apply_reveal() honours */
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int si = 0; si < m->surface_count && si < AOB_MAX_SURFACES; si++) {
        if (!all && !asb_cond_flag_query(bank, si)) continue;
        uint32_t argb = m->surf_argb[si];
        int c = m->surf_idx_start[si], end = c + m->surf_idx_count[si];
        for (int s2 = 0; s2 < m->surf_strip_count[si]; s2++) {
            int len = m->surf_strip_lens[si][s2];
            if (len < 3 || c + len > end) break;
            glBegin(GL_TRIANGLE_STRIP);
            for (int q = 0; q < len; q++, c++) {
                int vi = m->indices[c];
                if (vi < 0 || vi >= m->vertex_count) continue;
                uint32_t ca = aob_corner_argb(m, c, vi);
                if (!ca) ca = argb;
                float a = (float)((ca >> 24) & 0xff) / 255.0f;
                if (a <= 0.0f) a = 200.0f / 255.0f;
                glColor4f((float)((ca >> 16) & 0xff) / 255.0f, (float)((ca >> 8) & 0xff) / 255.0f,
                          (float)(ca & 0xff) / 255.0f, a);
                glVertex2f(ox + k * (m->vertices[vi].x - jx), oy - k * (m->vertices[vi].z - jz));
            }
            glEnd();
        }
    }
}

/* (1679) Nur das HAUPTZIEL pulsiert: FUN_8c08b014 laeuft ueber die Slots
 * (r14); Slot 0 (Jack) geht ueber 0x8c08b1d4 ohne FUN_8c113f14, Slots > 0
 * rufen ihn nur, wenn Slot+0x18 - 1 == 0 (0x8c08b47a) -- und +0x18 = 1
 * setzt allein FUN_8c08ad90 fuer Slot 1 (G_8c245ca0).  Im Original live
 * bestaetigt (Video 2026-12-14: Jacks Pfeil 899 Bilder unveraendert, das
 * Ziel pulsiert).  HH_MAP_COLA_ALL=1 = alt (jede Bank pulsiert). */
static int map_cola_all(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_MAP_COLA_ALL"); v = (e && e[0] == '1'); }
    return v;
}

static void draw_marker_mesh(const AOBModel *m, int sub, float px, float py, float size, float th, int cola)
{
    if (map_cola_all()) cola = 1;
    float c = cosf(th), sn = sinf(th);
    for (int si = 0; si < m->surface_count; si++) {
        if (sub >= 0 && si != sub) continue;
        uint32_t vram = aob_surf_vram_now(m, si);
        if (vram) { glEnable(GL_TEXTURE_2D); kmyBindTextureVRAM(vram); hud_sprite_bind_filter(m->surf_filter[si]); } else glDisable(GL_TEXTURE_2D);
        uint32_t argb = m->surf_argb[si];
        if (cola) {   /* (1358) Ein Unterobjekt mit COLA-Bank (MapTargetPrimary/-Jack:
             * eine Farbe, zwei Zustaende, Schleife -- das Pulsieren) traegt
             * die LAUFENDE Farbe in seinem ARGB-Bereich; FUN_8c08b014 ruft
             * FUN_8c113f14 dafuer selbst.  Der Port taktet die Bank in
             * asw_cola_tick(); hier wird sie nur gelesen. */
            int on = m->surf_obj_node[si];
            int nd = (on >= 0 && on < AOB_MAX_BONES) ? on + 1 : 0;
            for (int k = 0; k < m->cola_count; k++)
                if (m->colas[k].nd == nd && m->node_argb_count[nd] > 0 &&
                    m->node_argb_base[nd] < m->argb_count) {
                    argb = m->argb_table[m->node_argb_base[nd]];
                    break;
                }
        }
        glColor4f((float)((argb >> 16) & 0xff) / 255.0f, (float)((argb >> 8) & 0xff) / 255.0f,
                  (float)(argb & 0xff) / 255.0f, (float)((argb >> 24) & 0xff) / 255.0f);
        int cc = m->surf_idx_start[si], end = cc + m->surf_idx_count[si];
        for (int s2 = 0; s2 < m->surf_strip_count[si]; s2++) {
            int len = m->surf_strip_lens[si][s2];
            if (len < 3 || cc + len > end) break;
            glBegin(GL_TRIANGLE_STRIP);
            for (int q = 0; q < len; q++, cc++) {
                int vi = m->indices[cc];
                int ui = (cc < m->index_count) ? (int)m->uv_indices[cc] : -1;
                if (vi < 0 || vi >= m->vertex_count) continue;
                if (ui >= 0 && ui < m->uv_count) glTexCoord2f(m->uvs[ui].u, m->uvs[ui].v);
                float x = m->vertices[vi].x, z = m->vertices[vi].z;
                glVertex2f(px + size * (x * c + z * sn), py + size * (x * sn - z * c));
            }
            glEnd();
        }
    }
    glDisable(GL_TEXTURE_2D);
}

/* (1336) FUN_8c08b014, the MAP tab's icon pass (from FUN_8c08b85c after the
 * plan), raw: for every slot of the 16-slot table 0x8c245c68 that is used
 * (+0) and belongs to the shown map (+4 == 0x8c14d798):
 *   pos = (-jx * k + panX + x * k, jz * k + panY - z * k, 1000) -- the same
 *     mapping as the plan (k = scale * zoom / 100);
 *   every sub-object of the marker hidden (obj+0x1a4 = 0), the one numbered
 *     by slot +0x1c shown (0xff) when 0 < n < count, else sub-object 0;
 *   slots > 0: angle = pi (0x8c08b3c4), size = zoom * 0x8c2456c8[map] / 100 (API[297]'s fifth
 *     float), FUN_8c0c5d5a(sub, pos, size, angle).
 * FUN_8c0c5d5a's 2D transform (1175): screen = pos + size * (x cos + z sin,
 * x sin - z cos), y down.  Slot 0 (Jack) and 1 (primary target, set on open
 * from FUN_8c030af6) are not drawn here. */
void map_hud_draw_icons(int index, float ox, float oy, float k, float zoom, float sc, float jx, float jz)
{
    if (index < 0 || index >= g_map_count) return;
    float size = zoom * g_maps[index].place[4] / 100.0f * sc;
    float th = 3.14159265f;
    ObjectManager *mgr = objman_get_global();
    static int said = 0;
    int drawn = 0;
    for (int i = MAP_ICON_FIRST; i < MAP_ICON_MAX; i++) {
        const MapIcon *ic = &g_icons[i];
        if (!ic->used || ic->arg3 != index || ic->marker < 0) continue;
        int h = g_marker[ic->marker];
        if (h < 0 || !mgr || h >= mgr->count || !mgr->slots[h]) continue;
        const AOBModel *m = mgr->slots[h]->aob_model;
        if (!m) continue;
        float px = ox + k * (ic->x - jx), py = oy - k * (ic->y - jz);
        int sub = (ic->arg5 > 0 && ic->arg5 < m->surface_count) ? ic->arg5 : 0;
        draw_marker_mesh(m, sub, px, py, size, th, 0);
        drawn++;
        if (said < 8 && getenv("HH_MAP_TRACE")) { said++;
            fprintf(stderr, "[map] Symbol %d: Art %d Markierung %d Teil %d bei (%.0f, %.0f) -> Bild (%.0f, %.0f)\n",
                    i, ic->kind, ic->marker, sub, ic->x, ic->y, px, py); }
    }
    glDisable(GL_TEXTURE_2D);
    (void)drawn;
}

/* (1336) Slot 0, MapTargetJack (0x8c245fc8, placed by FUN_8c08ad90 at the
 * player), at the same size as the other icons.  (1900) CORRECTED: `tst
 * r14,r14; bt 0x8c08b1d4` sends slot 0 to the branch with 0x8c245f58 + pi and
 * the others to the fixed pi (0x8c08b3c4), not the other way round.  0x8c245f58
 * is ctx+0x88, Jack's yaw, taken when the menu opens (0x8c08a4b6; on the bike
 * the bike's), so the arrow points where he looks.  HH_MAP_JACK_OLD=1 = alt.  Returns 0 when the mesh is missing (the caller then keeps
 * its own mark). */
int map_hud_draw_jack(int index, float px, float py, float zoom, float sc, float yaw)
{
    if (index < 0 || index >= g_map_count) return 0;
    ensure_markers();
    ObjectManager *mgr = objman_get_global();
    int h = g_marker[3];
    if (h < 0 || !mgr || h >= mgr->count || !mgr->slots[h] || !mgr->slots[h]->aob_model) return 0;
    draw_marker_mesh(mgr->slots[h]->aob_model, -1, px, py, zoom * g_maps[index].place[4] / 100.0f * sc,
                     3.14159265f + (getenv("HH_MAP_JACK_OLD") ? 0.0f : yaw), 0);
    return 1;
}

/* (1337) Slot 1, the primary target: FUN_8c08ad90 (0x8c08ae16..0x8c08ae5c)
 * fills it on open while FUN_8c030adc (bomb record +1) says armed --
 * FUN_8c08d114(1, FUN_8c030af6() = record+0x24, *0x8c245fd4 = MapTargetPrimary,
 * shown map, sub-object 0), then slot+0x18 = 1.  Nothing clears it but the
 * memset of FUN_8c08c52c (a map being created) -- and (1356) API[300]'s
 * FUN_8c08d164(1) -- so it stays after the run
 * is disarmed.  FUN_8c08b014 draws it with the other slots > 0: angle
 * pi, sub-object 0 alone, the same size. */
void map_hud_set_primary(int map, const float pos[3])
{
    MapIcon *ic = &g_icons[1];
    ic->used = 1; ic->arg3 = map; ic->x = pos[0]; ic->y = pos[2];
    ic->marker = 1; ic->kind = 1; ic->arg5 = 0;
}

/* (1356) FUN_8c08d164(i): `*(u32 *)(0x8c245c68 + i*0x20) = 0` -- the slot's
 * used word.  Its only caller is FUN_8c08cfe0 (API[300]), for slots 0 and 1;
 * so the (1337) note above ("nothing clears it but the memset") missed this
 * one release. */
void map_hud_release_icon(int slot)
{
    if (slot >= 0 && slot < MAP_ICON_MAX) g_icons[slot].used = 0;
}

int map_hud_draw_primary(int index, float ox, float oy, float k, float zoom, float sc, float jx, float jz)
{
    const MapIcon *ic = &g_icons[1];
    if (index < 0 || index >= g_map_count || !ic->used || ic->arg3 != index) return 0;
    ensure_markers();
    ObjectManager *mgr = objman_get_global();
    int h = g_marker[1];
    if (h < 0 || !mgr || h >= mgr->count || !mgr->slots[h] || !mgr->slots[h]->aob_model) return 0;
    float px = ox + k * (ic->x - jx), py = oy - k * (ic->y - jz);
    draw_marker_mesh(mgr->slots[h]->aob_model, 0, px, py, zoom * g_maps[index].place[4] / 100.0f * sc, 3.14159265f, 1);
    static int said = 0;
    if (!said && getenv("HH_MAP_TRACE")) { said = 1;
        fprintf(stderr, "[map] Hauptziel (%.0f, %.0f) -> Bild (%.0f, %.0f), Held (%.0f, %.0f) -> (%.0f, %.0f)\n",
                ic->x, ic->y, px, py, jx, jz, ox, oy); }
    return 1;
}

/* 0x8c245678[k]: written by FUN_8c08cd08 (API[297]) at 0x8c08ce88 from the
 * call's own float -- the mall passes (2843, 0, 20999, 2.8, 2.8); the port
 * keeps them in place[], the scale is place[3]. */
float map_hud_scale(int index)
{
    if (index < 0 || index >= g_map_count || !g_maps[index].placed) return 0.0f;
    return g_maps[index].place[3];
}

/* First instance that actually has a mesh -- levels register assetless slots
 * (see map_hud_create) and those cannot be drawn. */
static int active_index(void)
{
    if (g_map_active >= 0 && map_model(g_map_active)) return g_map_active;
    for (int i = 0; i < g_map_count; i++) if (map_model(i)) return i;
    return -1;
}

static int model_bounds_xz(const AOBModel *m, float lo[2], float hi[2])
{
    if (!m || m->vertex_count <= 0) return 0;
    lo[0] = hi[0] = m->vertices[0].x;
    lo[1] = hi[1] = m->vertices[0].z;
    for (int v = 1; v < m->vertex_count; v++) {
        float x = m->vertices[v].x, z = m->vertices[v].z;
        if (x < lo[0]) lo[0] = x;  if (x > hi[0]) hi[0] = x;
        if (z < lo[1]) lo[1] = z;  if (z > hi[1]) hi[1] = z;
    }
    return (hi[0] > lo[0] && hi[1] > lo[1]);
}

static void map_hud_draw(void)
{
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    if (!g_map_visible) return;
    int idx = active_index();
    if (idx < 0) return;
    const AOBModel *m = map_model(idx);
    float lo[2], hi[2];
    if (!model_bounds_xz(m, lo, hi)) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float side = (vw < vh ? vw : vh) * 0.78f;
    float px = (vw - side) * 0.5f, py = (vh - side) * 0.5f;

    /* Uniform fit, so a long corridor does not come out square. */
    float span = (hi[0] - lo[0] > hi[1] - lo[1]) ? (hi[0] - lo[0]) : (hi[1] - lo[1]);
    float sc   = side / span;
    float ox   = px + (side - (hi[0] - lo[0]) * sc) * 0.5f;
    float oy   = py + (side - (hi[1] - lo[1]) * sc) * 0.5f;
    #define MAP_SX(wx) (ox + ((wx) - lo[0]) * sc)
    #define MAP_SY(wz) (oy + ((wz) - lo[1]) * sc)

    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    /* Our own pixel-space ortho, push/pop -- the same thing kamui2.c's debug
     * text drawer and hud_radar.c both do, and the reason this file's first
     * version drew nothing at all. An overlay hook inherits whatever matrices
     * render_contexts() left behind, which is a 3D projection, so correct
     * pixel coordinates land nowhere. Not optional, and not inherited. */
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);   /* a 2D panel, drawn last, over everything */
    glEnable(GL_BLEND);

    glColor4f(0.02f, 0.05f, 0.08f, 0.88f);
    glBegin(GL_QUADS);
        glVertex2f(px,        py);
        glVertex2f(px + side, py);
        glVertex2f(px + side, py + side);
        glVertex2f(px,        py + side);
    glEnd();

    /* One triangle strip run per surface, skipping the ones the reveal pass
     * turned off -- that is the whole point of the flag bank: an unexplored
     * wing of the floor plan is simply not drawn. */
    for (int si = 0; si < m->surface_count; si++) {
        if (!m->surf_visible[si]) continue;

        uint32_t argb = m->surf_argb[si];
        glColor4f((float)((argb >> 16) & 0xff) / 255.0f,
                  (float)((argb >>  8) & 0xff) / 255.0f,
                  (float)( argb        & 0xff) / 255.0f,
                  0.9f);

        int c = m->surf_idx_start[si];
        int end = c + m->surf_idx_count[si];
        for (int k = 0; k < m->surf_strip_count[si]; k++) {
            int len = m->surf_strip_lens[si][k];
            if (len < 3 || c + len > end) break;
            glBegin(GL_TRIANGLE_STRIP);
            for (int i = 0; i < len; i++, c++) {
                int vi = m->indices[c];
                if (vi < 0 || vi >= m->vertex_count) continue;
                glVertex2f(MAP_SX(m->vertices[vi].x), MAP_SY(m->vertices[vi].z));
            }
            glEnd();
        }
    }

    /* API[305]'s target icons. Drawn as plain marks rather than through their
     * marker meshes: the meshes are loaded (five of them, spawned hidden) but
     * only kinds 0..4 resolve to one at all, and the corpus mostly passes 8
     * and 10 -- so a mesh-based draw would show a minority of the icons and
     * silently drop the rest. A mark per icon shows all of them and does not
     * pretend to know which art each kind wants. */
    static const uint32_t ICON_RGB[5] = {
        0xff4040u, 0x40ff40u, 0x4080ffu, 0xffff40u, 0xff40ffu
    };
    for (int i = 0; i < MAP_ICON_MAX; i++) {
        if (!g_icons[i].used) continue;
        float sx_ = MAP_SX(g_icons[i].x), sy_ = MAP_SY(g_icons[i].y);
        if (sx_ < px || sx_ > px + side || sy_ < py || sy_ > py + side) continue;
        uint32_t rgb = ICON_RGB[(unsigned)g_icons[i].kind % 5u];
        glColor4f((float)((rgb >> 16) & 0xff) / 255.0f,
                  (float)((rgb >>  8) & 0xff) / 255.0f,
                  (float)( rgb        & 0xff) / 255.0f, 1.0f);
        float r = 4.0f;
        glBegin(GL_QUADS);
            glVertex2f(sx_ - r, sy_ - r); glVertex2f(sx_ + r, sy_ - r);
            glVertex2f(sx_ + r, sy_ + r); glVertex2f(sx_ - r, sy_ + r);
        glEnd();
    }

    /* The player, from the same world coordinates -- the DC has its own
     * MapOriginJack/MapTargetJack meshes for this; a mark is enough to show
     * that the shared coordinate space really is shared. */
    ObjectManager *mgr = objman_get_global();
    int ps = mgr ? asb_get_player_slot() : -1;
    if (ps >= 0 && ps < mgr->count && mgr->slots[ps]) {
        const GameObject *pl = mgr->slots[ps];
        float sx_ = MAP_SX(pl->pos[0]), sy_ = MAP_SY(pl->pos[2]);
        if (sx_ >= px && sx_ <= px + side && sy_ >= py && sy_ <= py + side) {
            glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
            float r = 5.0f;
            glBegin(GL_TRIANGLES);
                glVertex2f(sx_,     sy_ - r);
                glVertex2f(sx_ - r, sy_ + r);
                glVertex2f(sx_ + r, sy_ + r);
            glEnd();
        }
    }

    glEnable(GL_TEXTURE_2D);
    glEnable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    #undef MAP_SX
    #undef MAP_SY
}

void map_hud_init(void)
{
    static int hooked = 0;
    if (!hooked) { kmyAddOverlayHook(map_hud_draw); hooked = 1; }
    const char *env = getenv("HH_MAP_SHOW");
    if (env && env[0] == '1') g_map_visible = 1;
}

/* `HH_MAPRESET_TEST=1` -- prueft `API[291]` (`map_hud_reset`) eigenstaendig.
 *
 * Warum getrennt von `map_hud_selftest()`: der laeuft erst, wenn ein Skript
 * eine Karte registriert hat (`g_map_count > 0`). Beim Kaltstart laeuft in
 * keinem Archiv ein Skript, also feuerte er nie -- eine Vorbedingung, die
 * nicht eintritt, ist kein Test. Dieser Arm legt sich seine Eintraege
 * selbst an.
 *
 * Geprueft wird an dem, was `FUN_8c08c47c` nullt: Anzahl, AKTIVER Eintrag,
 * Symbole. Der aktive Eintrag ist der wichtige -- genau die Zeile fehlte
 * im Port, und ein Test, der nur die Anzahl ansieht, haette das
 * durchgelassen. */
void map_hud_reset_selftest(void)
{
    int fail = 0, n_before, act_before, icons_before;
    if (!getenv("HH_MAPRESET_TEST")) return;

    map_hud_reset();
    map_hud_create("SELFTEST_MAP_A", 3, 1);
    map_hud_create("SELFTEST_MAP_B", 4, 2);
    map_hud_place_icon(100.0f, 200.0f, 2, 0, 0);
    map_hud_set_active(1);

    n_before     = map_hud_count();
    act_before   = map_hud_active();
    icons_before = map_hud_icon_count();
    fprintf(stderr, "[mapreset-test] vorher: %d Eintraege, aktiv %d, %d Symbole\n",
            n_before, act_before, icons_before);
    if (n_before != 2)   { fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: zwei Eintraege erwartet\n"); }
    if (act_before != 1) { fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: aktiv 1 erwartet\n"); }
    if (icons_before < 1){ fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: mindestens ein Symbol erwartet\n"); }

    map_hud_reset();
    fprintf(stderr, "[mapreset-test] nachher: %d Eintraege, aktiv %d, %d Symbole\n",
            map_hud_count(), map_hud_active(), map_hud_icon_count());
    if (map_hud_count()  != 0)  { fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: Anzahl nicht zurueckgesetzt\n"); }
    if (map_hud_active() != -1) { fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: aktiver Eintrag nicht zurueckgesetzt\n"); }
    if (map_hud_icon_count() != 0) { fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: Symbole nicht zurueckgesetzt\n"); }

    /* Kontrolle: ein Reset auf den bereits leeren Pool darf nichts kaputt
     * machen und nicht knallen. */
    map_hud_reset();
    if (map_hud_count() != 0 || map_hud_active() != -1) {
        fail++; fprintf(stderr, "[mapreset-test] ABWEICHUNG: zweiter Reset veraendert etwas\n");
    }
    fprintf(stderr, "[mapreset-test] Kontrolle: zweiter Reset auf leeren Pool -> %d/%d\n",
            map_hud_count(), map_hud_active());

    fprintf(stderr, "[mapreset-test] %s (%d Abweichungen)\n",
            fail ? "FEHLER" : "in Ordnung", fail);
}

/* (1159) for the radar: the active map's model, NULL when there is none */
const AOBModel *map_hud_active_model(void)
{
    return map_model(g_map_active);
}

/* (1162) FUN_8c0b253c's three cases for one sub-object of the active map:
 * 2 = revealed (bank bit i), 1 = only the "whole plan" bit (bank bit
 * count) is set, 0 = neither. */
int map_hud_active_region_state(int si)
{
    const AOBModel *m = map_model(g_map_active);
    if (!m || si < 0 || si >= m->surface_count) return 0;
    int bank = g_maps[g_map_active].bank;
    if (asb_cond_flag_query(bank, si)) return 2;
    if (asb_cond_flag_query(bank, m->surface_count)) return 1;
    return 0;
}
