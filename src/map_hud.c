/* map_hud.c -- see map_hud.h for the ground truth and the scope note. */

#include "map_hud.h"
#include "agd_loader.h"
#include "asb_level.h"
#include "object.h"
#include "aob_loader.h"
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
    int bank = g_maps[index].bank;
    for (int si = 0; si < m->surface_count && si < AOB_MAX_SURFACES; si++)
        m->surf_visible[si] = (uint8_t)(asb_cond_flag_query(bank, si) ? 1 : 0);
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

    ensure_markers();
    mi->handle = spawn_hidden("Maps\\", name);
    apply_reveal(idx);
    return idx;
}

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

void map_hud_refresh(void)
{
    for (int i = 0; i < g_map_count; i++) apply_reveal(i);
}

void map_hud_reset(void)
{
    memset(g_maps, 0, sizeof(g_maps));
    g_map_count = 0;
    for (int i = 0; i < 5; i++) g_marker[i] = -1;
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
    }

    int markers = 0;
    for (int i = 0; i < 5; i++) if (g_marker[i] >= 0) markers++;
    fprintf(stderr, "[map-test] %d instance(s), %d/5 marker object(s)\n",
            g_map_count, markers);
}
