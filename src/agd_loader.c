// .AGD — GameData container loader. See agd_loader.h and docs/formats.md's
// "AGD" section for the confirmed byte layout and discovery/verification
// writeup.

#include "agd_loader.h"
#include "asb_level.h"
#include "asb_vm.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "camera.h"
#include "object.h"
#include "ahf_manager.h"

typedef struct {
    const uint8_t *data;
    int total;
    int offset;
} AgdReader;

static int agd_tag(AgdReader *r, char out[4])
{
    if (r->offset + 4 > r->total) return 0;
    memcpy(out, r->data + r->offset, 4);
    r->offset += 4;
    return 1;
}

static int agd_tag_is(AgdReader *r, const char *expect)
{
    char tag[4];
    if (!agd_tag(r, tag)) return 0;
    return memcmp(tag, expect, 4) == 0;
}

static int agd_u8(AgdReader *r, uint8_t *out)
{
    if (r->offset + 1 > r->total) return 0;
    *out = r->data[r->offset];
    r->offset += 1;
    return 1;
}

static int agd_u16(AgdReader *r, uint16_t *out)
{
    if (r->offset + 2 > r->total) return 0;
    uint16_t v;
    memcpy(&v, r->data + r->offset, 2);
    r->offset += 2;
    *out = v;
    return 1;
}

static int agd_u32(AgdReader *r, uint32_t *out)
{
    if (r->offset + 4 > r->total) return 0;
    uint32_t v;
    memcpy(&v, r->data + r->offset, 4);
    r->offset += 4;
    *out = v;
    return 1;
}

static int agd_float(AgdReader *r, float *out)
{
    if (r->offset + 4 > r->total) return 0;
    float v;
    memcpy(&v, r->data + r->offset, 4);
    r->offset += 4;
    *out = v;
    return 1;
}

static int agd_vec3(AgdReader *r, float out[3])
{
    return agd_float(r, &out[0]) && agd_float(r, &out[1]) && agd_float(r, &out[2]);
}

static int agd_skip(AgdReader *r, int n)
{
    if (r->offset + n > r->total || n < 0) return 0;
    r->offset += n;
    return 1;
}

// Reads a uint16 length-prefixed byte string and returns a malloc'd,
// NUL-terminated copy (the on-disk data is already NUL-terminated in every
// real sample seen, but this doesn't rely on that).
static char *agd_name(AgdReader *r)
{
    uint16_t len;
    if (!agd_u16(r, &len)) return NULL;
    if (r->offset + len > r->total) return NULL;
    char *s = malloc((size_t)len + 1);
    if (!s) return NULL;
    memcpy(s, r->data + r->offset, len);
    s[len] = '\0';
    r->offset += len;
    return s;
}

static const char SEARCH_POINTS_NAME[] = "Path_SearchPoints";

/* The DC compares this name with FUN_8c0dd3a4, which is a CASE-INSENSITIVE
 * strcmp: it length-checks first, then folds 'A'-'Z' by +0x20 on both sides
 * before every character compare. docs/formats.md called it an "exact match",
 * and this loader took that literally with strcmp().
 *
 * The corpus depends on the difference. Seven of the 66 distinct .AGD files in
 * assets/ author the group as "Path_Searchpoints" (lowercase p), 102 search
 * points in total: E2_HQ_2 (14), E3_HQ_2 (20), E3_MALL_BASEMENT (8),
 * E3_MALL_GARAGE (18), E3_MALL_MAINFLOOR (7), E3_MALL_SECONDFLOOR (8),
 * E3_MALL_SHOPPINGAREA (27) -- i.e. the whole HQ/MALL block, plausibly one
 * level author's habit. Under strcmp() each was misclassified twice over: the
 * level's AI search-point pool came out empty, and a bogus entry appeared in
 * the named-path registry that the DC never puts there. Both layouts parse
 * identically (pos + field + u16 count + count u16s), so nothing crashed --
 * those levels just quietly had nowhere to search. Folding only 'A'-'Z'
 * instead of calling tolower() keeps this locale-independent, exactly as the
 * ROM's own loop is. */
static int agd_name_eq_ci(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) return 0;
    for (size_t i = 0; i < la; i++) {
        int ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca += 0x20;
        if (cb >= 'A' && cb <= 'Z') cb += 0x20;
        if (ca != cb) return 0;
    }
    return 1;
}

static void free_paths(AgdPath *paths, int count)
{
    if (!paths) return;
    for (int i = 0; i < count; i++) {
        free(paths[i].name);
        if (paths[i].is_search_points) {
            free(paths[i].search_pos);
        } else {
            for (int j = 0; j < paths[i].point_count; j++) free(paths[i].points[j].links);
            free(paths[i].points);
        }
    }
    free(paths);
}

static int parse_path(AgdReader *r, AgdFile *file, int *ok)
{
    if (!agd_tag_is(r, "VERS")) { *ok = 0; return 0; }
    if (!agd_skip(r, 4)) { *ok = 0; return 0; } /* version string, not hard-checked */

    uint16_t entry_count;
    if (!agd_u16(r, &entry_count)) { *ok = 0; return 0; }

    AgdPath *paths = entry_count ? calloc(entry_count, sizeof(AgdPath)) : NULL;
    if (entry_count && !paths) { *ok = 0; return 0; }

    for (int i = 0; i < entry_count; i++) {
        AgdPath *p = &paths[i];
        p->name = agd_name(r);
        if (!p->name) { free_paths(paths, i); *ok = 0; return 0; }

        if (agd_name_eq_ci(p->name, SEARCH_POINTS_NAME)) {
            p->is_search_points = 1;
            uint16_t point_count;
            if (!agd_u16(r, &point_count)) { free_paths(paths, i + 1); *ok = 0; return 0; }
            p->point_count = point_count;
            p->search_pos = point_count ? calloc(point_count, sizeof(*p->search_pos)) : NULL;
            if (point_count && !p->search_pos) { free_paths(paths, i + 1); *ok = 0; return 0; }
            for (int j = 0; j < point_count; j++) {
                uint32_t field; uint16_t skip_count;
                if (!agd_vec3(r, p->search_pos[j]) || !agd_u32(r, &field) ||
                    !agd_u16(r, &skip_count) || !agd_skip(r, skip_count * 2)) {
                    free_paths(paths, i + 1); *ok = 0; return 0;
                }
            }
        } else {
            uint16_t point_count;
            if (!agd_u16(r, &point_count)) { free_paths(paths, i + 1); *ok = 0; return 0; }
            p->point_count = point_count;
            p->points = point_count ? calloc(point_count, sizeof(AgdPathPoint)) : NULL;
            if (point_count && !p->points) { free_paths(paths, i + 1); *ok = 0; return 0; }
            for (int j = 0; j < point_count; j++) {
                AgdPathPoint *pt = &p->points[j];
                uint16_t link_count;
                if (!agd_vec3(r, pt->pos) || !agd_u32(r, &pt->field) || !agd_u16(r, &link_count)) {
                    free_paths(paths, i + 1); *ok = 0; return 0;
                }
                pt->link_count = link_count;
                pt->links = link_count ? malloc(link_count * sizeof(uint16_t)) : NULL;
                if (link_count && !pt->links) { free_paths(paths, i + 1); *ok = 0; return 0; }
                for (int k = 0; k < link_count; k++) {
                    if (!agd_u16(r, &pt->links[k])) { free_paths(paths, i + 1); *ok = 0; return 0; }
                }
            }
        }
    }

    file->paths = paths;
    file->path_count = entry_count;
    return 1;
}

static int parse_door(AgdReader *r, AgdFile *file, int *ok)
{
    if (!agd_tag_is(r, "VERS") || !agd_skip(r, 4)) { *ok = 0; return 0; }

    uint16_t total;
    if (!agd_u16(r, &total)) { *ok = 0; return 0; }

    AgdDoorInstance *doors = total ? calloc(total, sizeof(AgdDoorInstance)) : NULL;
    if (total && !doors) { *ok = 0; return 0; }
    int filled = 0;

    while (filled < total) {
        char *name = agd_name(r);
        if (!name) { free(doors); *ok = 0; return 0; }
        uint16_t instance_count;
        if (!agd_u16(r, &instance_count)) { free(name); free(doors); *ok = 0; return 0; }

        for (int i = 0; i < instance_count && filled < total; i++, filled++) {
            AgdDoorInstance *d = &doors[filled];
            d->mesh_name = strdup(name);
            if (!d->mesh_name) { free(name); free(doors); *ok = 0; return 0; }
            int good = agd_u8(r, &d->field2) && agd_u16(r, &d->field0) && agd_u8(r, &d->fieldX);
            if (good) {
                d->has_extra = (d->field2 != 1);
                if (d->has_extra) good = agd_u16(r, &d->extra[0]) && agd_u16(r, &d->extra[1]);
            }
            if (good) good = agd_u16(r, &d->field_a) && agd_vec3(r, d->pos);
            if (!good) { free(name); free(doors); *ok = 0; return 0; }
        }
        free(name);
    }

    file->doors = doors;
    file->door_count = total;
    return 1;
}

static int parse_item(AgdReader *r, AgdFile *file, int *ok)
{
    if (!agd_tag_is(r, "VERS") || !agd_skip(r, 4)) { *ok = 0; return 0; }

    uint16_t total;
    if (!agd_u16(r, &total)) { *ok = 0; return 0; }

    AgdItemInstance *items = total ? calloc(total, sizeof(AgdItemInstance)) : NULL;
    if (total && !items) { *ok = 0; return 0; }
    int filled = 0;

    while (filled < total) {
        char *name = agd_name(r);
        if (!name) { free(items); *ok = 0; return 0; }
        uint16_t instance_count;
        if (!agd_u16(r, &instance_count)) { free(name); free(items); *ok = 0; return 0; }

        for (int i = 0; i < instance_count && filled < total; i++, filled++) {
            AgdItemInstance *it = &items[filled];
            it->item_name = strdup(name);
            if (!it->item_name) { free(name); free(items); *ok = 0; return 0; }
            if (!agd_u16(r, &it->item_type_id) || !agd_u8(r, &it->field1) ||
                !agd_u16(r, &it->field2) || !agd_vec3(r, it->pos)) {
                free(name); free(items); *ok = 0; return 0;
            }
        }
        free(name);
    }

    file->items = items;
    file->item_count = total;
    return 1;
}

static int parse_loat(AgdReader *r, AgdFile *file, int *ok)
{
    if (!agd_tag_is(r, "VERS") || !agd_skip(r, 4)) { *ok = 0; return 0; }

    uint16_t point_count;
    if (!agd_u16(r, &point_count)) { *ok = 0; return 0; }

    AgdLoatPoint *points = point_count ? calloc(point_count, sizeof(AgdLoatPoint)) : NULL;
    if (point_count && !points) { *ok = 0; return 0; }

    for (int i = 0; i < point_count; i++) {
        AgdLoatPoint *p = &points[i];
        if (!agd_u16(r, &p->radius_or_id) || !agd_u8(r, &p->flag) || !agd_vec3(r, p->pos)) {
            free(points); *ok = 0; return 0;
        }
    }

    file->loat_points = points;
    file->loat_count = point_count;
    return 1;
}

static int parse_dyno(AgdReader *r, AgdFile *file, int *ok)
{
    if (!agd_tag_is(r, "VERS") || !agd_skip(r, 4)) { *ok = 0; return 0; }

    uint16_t total;
    if (!agd_u16(r, &total)) { *ok = 0; return 0; }

    AgdDynoInstance *insts = total ? calloc(total, sizeof(AgdDynoInstance)) : NULL;
    if (total && !insts) { *ok = 0; return 0; }
    int filled = 0;

    while (filled < total) {
        char *name = agd_name(r);
        if (!name) { free(insts); *ok = 0; return 0; }
        uint16_t instance_count;
        if (!agd_u16(r, &instance_count)) { free(name); free(insts); *ok = 0; return 0; }

        for (int i = 0; i < instance_count && filled < total; i++, filled++) {
            AgdDynoInstance *d = &insts[filled];
            d->object_name = strdup(name);
            if (!d->object_name) { free(name); free(insts); *ok = 0; return 0; }
            if (!agd_u16(r, &d->id) || !agd_u8(r, &d->field1) ||
                !agd_vec3(r, d->pos) || !agd_vec3(r, d->rot)) {
                free(name); free(insts); *ok = 0; return 0;
            }
        }
        free(name);
    }

    file->dyno_instances = insts;
    file->dyno_count = total;
    return 1;
}

// CAMS -- scripted camera placement. Ported field-for-field from FUN_8c0c2006,
// which reads exactly 30 four-byte fields per record; that is where the
// confirmed 120-byte stride comes from, and reading the loader rather than the
// bytes is what finally fixed the field boundaries. See agd_loader.h's
// AgdCamera for what each field is known to feed.
static int parse_cams(AgdReader *r, AgdFile *file, int *ok)
{
    if (!agd_tag_is(r, "VERS") || !agd_skip(r, 4)) { *ok = 0; return 0; }
    uint16_t count;
    if (!agd_u16(r, &count)) { *ok = 0; return 0; }
    if (count == 0) return 1;

    AgdCamera *cams = (AgdCamera *)calloc(count, sizeof(AgdCamera));
    if (!cams) { *ok = 0; return 0; }

    for (int i = 0; i < count; i++) {
        AgdCamera *c = &cams[i];
        uint32_t slot_bits, type_bits;
        int good =
            agd_vec3(r, c->target) &&
            agd_vec3(r, c->vec_b) &&
            agd_u32(r, &slot_bits) &&
            agd_u32(r, &type_bits) &&
            agd_vec3(r, c->vec_c) &&
            agd_float(r, &c->f11) && agd_float(r, &c->f12) &&
            agd_float(r, &c->f13) && agd_float(r, &c->f14) &&
            agd_float(r, &c->f15) && agd_float(r, &c->f16) &&
            agd_float(r, &c->f17) && agd_float(r, &c->f18) &&
            agd_vec3(r, c->vec_e) &&
            agd_float(r, &c->f22) && agd_float(r, &c->f23) &&
            agd_float(r, &c->f24) && agd_float(r, &c->f25) &&
            agd_vec3(r, c->vec_f) &&
            agd_float(r, &c->f29);
        if (!good) { free(cams); *ok = 0; return 0; }
        c->slot     = (int32_t)slot_bits;
        c->type_raw = (int32_t)type_bits;
    }

    file->cameras = cams;
    file->camera_count = count;
    return 1;
}

/* Publish the parsed CAMS records into the camera-slot table, so the slot
 * index scripts select through API[143] actually resolves to something.
 *
 * Only the look-at target is published. That field is identified (it reaches
 * instance +0x148, which the activation path feeds into the same call as the
 * ground-truthed +0x9c target — see agd_loader.h's AgdCamera), and it is
 * exactly what camera_slot_set_active() checks for before agreeing to switch.
 *
 * The record's camera TYPE is deliberately not mapped onto this port's own
 * Camera type enum. The DC's 0..0xe types index a different set with different
 * semantics, and inventing a correspondence is the mistake that produced the
 * fabricated handlers todo.md entries (8)-(10) had to remove.
 *
 * Called from agd_load() rather than from the caller in game_main.c, which
 * carries unrelated uncommitted work — the same reason camera.c's own FOV
 * replay lives where it does. */
static void agd_publish_cameras(const AgdFile *file)
{
    for (int i = 0; i < file->camera_count; i++) {
        const AgdCamera *c = &file->cameras[i];
        if (c->slot < 0 || c->slot >= CAMERA_SLOT_COUNT) continue;
        camera_slot_set_target(c->slot, c->target[0], c->target[1], c->target[2]);
    }
    if (file->camera_count)
        fprintf(stderr, "[agd] %d scripted camera(s) published to slots\n",
                file->camera_count);
}

void agd_free(AgdFile *file)
{
    if (!file) return;
    free_paths(file->paths, file->path_count);
    if (file->doors) { for (int i = 0; i < file->door_count; i++) free(file->doors[i].mesh_name); free(file->doors); }
    if (file->items) { for (int i = 0; i < file->item_count; i++) free(file->items[i].item_name); free(file->items); }
    free(file->loat_points);
    if (file->dyno_instances) { for (int i = 0; i < file->dyno_count; i++) free(file->dyno_instances[i].object_name); free(file->dyno_instances); }
    free(file->cameras);
    memset(file, 0, sizeof(*file));
}

int agd_load(AgdFile *file, const uint8_t *data, size_t size)
{
    memset(file, 0, sizeof(*file));
    if (size > (size_t)0x7fffffff) return 0;

    AgdReader r = { data, (int)size, 0 };
    if (!agd_tag_is(&r, "GADA")) return 0;

    int ok = 1;
    for (;;) {
        char tag[4];
        if (!agd_tag(&r, tag)) { ok = 0; break; }
        if (memcmp(tag, "EOF_", 4) == 0) break;
        else if (memcmp(tag, "PATH", 4) == 0) { if (!parse_path(&r, file, &ok)) break; }
        else if (memcmp(tag, "DOOR", 4) == 0) { if (!parse_door(&r, file, &ok)) break; }
        else if (memcmp(tag, "ITEM", 4) == 0) { if (!parse_item(&r, file, &ok)) break; }
        else if (memcmp(tag, "LOAT", 4) == 0) { if (!parse_loat(&r, file, &ok)) break; }
        else if (memcmp(tag, "DYNO", 4) == 0) { if (!parse_dyno(&r, file, &ok)) break; }
        else if (memcmp(tag, "CAMS", 4) == 0) { if (!parse_cams(&r, file, &ok)) break; }
        else { ok = 0; break; } /* unknown sub-tag */
    }

    if (!ok) { agd_free(file); return 0; }
    agd_publish_cameras(file);
    return 1;
}

int agd_load_file(AgdFile *file, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0) { fclose(f); return 0; }

    uint8_t *buf = malloc((size_t)size);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);

    int ok = (got == (size_t)size) && agd_load(file, buf, got);
    free(buf);
    return ok;
}

/* ------------------------------------------------------------------ */
/* DYNO runtime registry -- FUN_8c0c0d4c's third spawn loop and the    */
/* three lookups over the table it fills. See agd_loader.h.            */
/* ------------------------------------------------------------------ */

typedef struct {
    uint16_t id;              /* DC record +0x00 */
    uint8_t  flags;           /* DC record +0x02 */
    int      handle;          /* DC record +0x04, as an objman slot (-1 = none) */
    uint8_t  first_of_group;  /* DC record +0x08 */
    char     name[64];        /* not a DC field -- see dyno_handle_still_valid() */
} AgdDynoRecord;

static AgdDynoRecord *g_dyno_records = NULL;
static int            g_dyno_count   = 0;

/* The DC drops this table from level init (FUN_8c094e6c, which zeroes both
 * bounds), so a lookup can never see the previous room's objects. Here the
 * table is rebuilt by API[225], and not every level script calls it --
 * FACTORYAREA is one that does not -- so a stale table can outlive its room
 * and hand back a slot index that now belongs to something else entirely.
 *
 * Rather than reach into the level-teardown path (which lives in a file
 * carrying unrelated uncommitted work), each record remembers the name of the
 * object it spawned and a lookup only trusts a handle whose slot still holds
 * that same object. A rebuilt level fails the check and reads as "no object",
 * which is what the DC's freshly-zeroed table would report too. */
static int dyno_handle_still_valid(const AgdDynoRecord *rec)
{
    if (rec->handle < 0) return 0;
    ObjectManager *mgr = objman_get_global();
    if (rec->handle >= mgr->count) return 0;
    const GameObject *obj = mgr->slots[rec->handle];
    return obj && strcmp(obj->name, rec->name) == 0;
}

void agd_dyno_reset(void)
{
    free(g_dyno_records);
    g_dyno_records = NULL;
    g_dyno_count   = 0;
}

int agd_dyno_record_count(void) { return g_dyno_count; }

int agd_dyno_object_from_id(int id)
{
    for (int i = 0; i < g_dyno_count; i++) {
        if (g_dyno_records[i].id != (uint16_t)id) continue;
        return dyno_handle_still_valid(&g_dyno_records[i]) ? g_dyno_records[i].handle : -1;
    }
    return -1;
}

int agd_dyno_id_from_object(int handle)
{
    if (handle < 0) return -1;
    for (int i = 0; i < g_dyno_count; i++) {
        if (g_dyno_records[i].handle != handle) continue;
        if (!dyno_handle_still_valid(&g_dyno_records[i])) continue;
        return (int)g_dyno_records[i].id;
    }
    return -1;
}

/* Locate this instance's model inside the currently-mounted archive.
 *
 * The DC builds "Object\" + <Dir> + "\" + <Base> and hands that to the
 * generic resource opener (FUN_8c0a1914/FUN_8c0a1ff8 in FUN_8c0c0d4c), which
 * appends the extension. The archives store exactly that path with an .AOB
 * extension -- e.g. name "Mall\DSO_Stain01" -> OBJECT\MALL\DSO_STAIN01.AOB.
 *
 * That path is exact for the whole shipped data set, measured rather than
 * assumed: checking every DYNO name against its own level's asset tree,
 * **all 610 instances across all 54 .AGD files** hit the full path. So the
 * basename-only second attempt below is a safety net that never currently
 * fires, not a routine fallback. */
static int dyno_resolve_model(const char *object_name, char *out, size_t out_size)
{
    if (!object_name || !object_name[0]) return 0;

    snprintf(out, out_size, "OBJECT\\%s.AOB", object_name);
    for (char *p = out; *p; p++) if (*p == '/') *p = '\\';
    if (game_ahf_find_entry(out)) return 1;

    const char *base = strrchr(object_name, '\\');
    base = base ? base + 1 : object_name;
    snprintf(out, out_size, "%s.AOB", base);
    return game_ahf_find_entry(out);
}

int agd_dyno_spawn_all(const AgdFile *file)
{
    int linked = 0, linked_missing = 0;   /* ASLF script wiring, reported below */
    agd_dyno_reset();
    if (!file || file->dyno_count <= 0) return 0;

    g_dyno_records = calloc((size_t)file->dyno_count, sizeof(AgdDynoRecord));
    if (!g_dyno_records) return 0;

    ObjectManager *mgr = objman_get_global();
    const char *prev_name = NULL;
    int spawned = 0, missing = 0;

    for (int i = 0; i < file->dyno_count; i++) {
        const AgdDynoInstance *d = &file->dyno_instances[i];
        AgdDynoRecord *rec = &g_dyno_records[i];

        rec->id     = d->id;
        rec->flags  = d->field1;
        rec->handle = -1;
        /* The DC derives this from the file's group structure (it only pops the
         * next name off the parsed list when the flag is set); this parser has
         * already flattened the groups, so recover it by comparing names. Exact
         * for all shipped data: re-read the raw DYNO sections of all 52 .AGD
         * files that have one -- 610 records in 357 groups, and **no two
         * adjacent groups share a name**, so a name change is a group boundary
         * and vice versa. */
        rec->first_of_group = (uint8_t)(!prev_name || strcmp(prev_name, d->object_name) != 0);
        prev_name = d->object_name;

        char path[300];
        if (!dyno_resolve_model(d->object_name, path, sizeof(path))) {
            /* Deliberately worded to trip tools/regression_sweep.py's error
             * filter, unlike the summary line below: all 610 shipped instances
             * resolve, so this firing at all is a real finding. */
            fprintf(stderr, "[agd] DYNO model not found: %s\n", d->object_name);
            missing++;
            continue;
        }

        GameObject *obj = objman_create_from_aob(mgr, path,
                                                 d->pos[0], d->pos[1], d->pos[2], 1.0f);
        if (!obj) {
            fprintf(stderr, "[agd] DYNO spawn failed: %s\n", d->object_name);
            missing++;
            continue;
        }

        obj_set_rot(obj, d->rot[0], d->rot[1], d->rot[2]);
        snprintf(obj->name, sizeof(obj->name), "%s", d->object_name);
        snprintf(rec->name, sizeof(rec->name), "%s", d->object_name);

        /* objman_create_from_aob() auto-plays clip 0 of any same-named .AOA it
         * finds. That is right for a character and wrong here: a DYNO prop's
         * clip is its *reaction* (GATEBOM_BA_OPEN, a barrel bursting), and the
         * DC's spawn loop starts no animation at all -- it only clears the draw
         * mode. Keep the clip loaded so a script can play it later, but do not
         * run it on spawn. */
        obj->anim_playing = 0;
        obj->anim_time    = 0.0f;

        /* The object TYPE's own script list (the .AOB's ASLF tag) -- this is
         * how the game's prop scripts actually start.
         *
         * Ground truth (todo.md (264)): the generic spawner FUN_8c09934a
         * reads the type descriptor's name array at +0x58 with the count at
         * obj+0x1e0, instantiates each name via FUN_8c0ceab8, and stores the
         * result in obj+0x18c -- byte-for-byte what link_script writes, but
         * without any script having to call it. That is why DSO_GRENADE.ASB
         * and its 66 siblings run on the DC while nothing here ever loaded
         * them.
         *
         * Deliberately NOT the DC's exact mechanism: it keeps one parsed
         * "template" per script and instances share it (32 templates, 128
         * instances). This pool has no template/instance split, so a second
         * prop of the same type reuses the single loaded script rather than
         * getting its own copy. That is a real behavioural difference the
         * moment a script keeps per-instance state -- flagged here rather
         * than discovered later. */
        if (obj->aob_model) {
            for (int si = 0; si < obj->aob_model->script_count; si++) {
                const char *sname = obj->aob_model->script_names[si];
                if (!sname[0]) continue;
                int slot = asb_load_script_instance(sname);
                if (slot < 0) {
                    if (linked_missing < 4)
                        fprintf(stderr, "[agd] DYNO '%s': script '%s' not in archive\n",
                                d->object_name, sname);
                    linked_missing++;
                    continue;
                }
                if (obj->linked_script_count < 5) {
                    obj->linked_scripts[obj->linked_script_count++] = slot;
                    obj->state_machine = 0x35;   /* what link_script stamps */
                    linked++;

                    /* And immediately hand the script its own object, which is
                     * how a prop script learns what it is attached to.
                     * Ground truth, disassembled at 0x8c099d60..0x8c099d78 --
                     * the four instructions right after the load:
                     *
                     *     mov.l r0,@r8          ; instance -> linked_scripts[i]
                     *     mov #1,r5             ; event  = 1
                     *     mov.l @(32,r15),r6    ; arg0   = the object
                     *     jsr FUN_8c0dc278      ; dispatch(script, ev, a0, a1)
                     *
                     * DSO_BARREL.ASB's first three instructions are
                     * `EVENT_ARG 0; ADDR_A 32; STORE` -- it stores exactly
                     * this arg0 and passes it to API[330] later. Without the
                     * dispatch every record landed on object 0, which is
                     * Jack's slot (todo.md (265)).
                     *
                     * arg1 is the type descriptor on the DC (@(20,r15), the
                     * same pointer the name array came from). This port has no
                     * type descriptor, so 0 is passed and no shipped script has
                     * been seen reading EVENT_ARG 1 here. */
                    int obj_slot = -1;
                    for (int k = 0; k < mgr->count; k++)
                        if (mgr->slots[k] == obj) { obj_slot = k; break; }
                    asb_manager_t *am = asb_get_manager();
                    if (obj_slot >= 0 && am && slot < am->count && am->scripts[slot])
                        asb_script_dispatch(am->scripts[slot], 1, (uint32_t)obj_slot, 0);
                }
            }
        }

        /* FUN_8c056770, called on every record right after the spawn, decides
         * the object's *initial visibility* from flags bit 0:
         *
         *     *(byte *)(record->object + 3) = record->flags & 1;
         *     FUN_8c0c69dc(1.0f, record->object, "SunLight");
         *
         * `obj+3` is the already-ground-truthed visibility byte -- the exact
         * field API[21]/hide_object clears and API[22]/show_object sets, which
         * this port models as OBJ_FLAG_VISIBLE. FUN_8c09934a leaves it at 1, so
         * this line only ever *hides* things, and the data agrees: the bit-0-clear
         * records are the markers (`AngelasPlace\Dummy` x14, `Factoryarea\Dummy`
         * x4, `Dummy\ActionObject` x6) while every DSO_* prop, PALM and
         * GATEBOM_BA has it set. Together with bit 1 (link the level script,
         * FUN_8c056798) that accounts for all four observed values of the byte.
         *
         * The second line binds every DYNO object to the named light "SunLight"
         * at weight 1.0, through the same FUN_8c0c69dc that API[24] uses. Not
         * modeled: API[24] is a documented no-op here for want of a named-light
         * system, so there is nothing to bind to. */
        if (!(d->field1 & 1)) obj->flags &= ~OBJ_FLAG_VISIBLE;

        /* FUN_8c0c0d4c's own tail: `if (type->+0x44 == 0) obj[+0x1e5] = 0`.
         * The per-type descriptor table that condition reads is not modeled
         * here, but 0 is the value it writes whenever it fires and is also
         * this port's default, so setting it explicitly costs nothing and
         * documents the DC's intent. */
        obj->dc_draw_mode = 0;

        rec->handle = mgr->count - 1;
        spawned++;
    }

    g_dyno_count = file->dyno_count;
    /* "unresolved", not "not found": this line fires once per room in the normal
     * case, and tools/regression_sweep.py counts any line matching /not found/
     * as an error. The genuinely bad cases log their own lines above. */
    if (linked || linked_missing)
        fprintf(stderr, "[agd] DYNO: %d type script(s) linked, %d missing\n",
                linked, linked_missing);
    fprintf(stderr, "[agd] DYNO: %d record(s), %d spawned, %d unresolved\n",
            g_dyno_count, spawned, missing);
    return g_dyno_count;
}
