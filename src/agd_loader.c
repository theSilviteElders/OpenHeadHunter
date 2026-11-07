// .AGD — GameData container loader. See agd_loader.h and docs/formats.md's
// "AGD" section for the confirmed byte layout and discovery/verification
// writeup.

#include "level_flags.h"
#include "hull_world.h"
#include "agd_loader.h"
#include "head_look.h"
#include "hero_turn.h"
#include "hero_crouch.h"
#include "hero_roll.h"
#include "hero_wall.h"
#include "hero_stealth.h"
#include "enemy_head.h"
#include "hero_hit.h"
#include "aad_loader.h"
#include "anim_state.h"
#include "camera_script.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "aob_loader.h"
#include "asb_fire.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "camera.h"
#include "object.h"
#include "ahf_manager.h"
#include "loat_marker.h"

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
        camera_script_register(c);                       /* (708) the whole record */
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

/* (975) Der Platz des gespawnten Objekts im Verwalter.  Bisher galt
 * `mgr->count - 1` -- falsch, sobald das Typskript beim Anlegen selbst ein
 * Objekt erzeugt: DSO_Woodbox legt sein FX (API[14]) sofort an, und der
 * DYNO-Satz zeigte auf das FX statt auf die Kiste.  API[28](kennung) gab
 * dann -1 (Namenspruefung), und API[466]/[467] fanden ihre Gruppe nie.
 * HH_AGD_COUNT_HANDLE=1 = Kontrollarm. */
static int agd_obj_index(ObjectManager *mgr, const GameObject *obj)
{
    if (!getenv("HH_AGD_COUNT_HANDLE"))
        for (int i = 0; mgr && i < mgr->count; i++)
            if (mgr->slots[i] == obj) {
                if (i != mgr->count - 1 && getenv("HH_AGD_HANDLE_DIFF"))
                    fprintf(stderr, "[agd] Griff %d statt %d ('%s' -> '%s')\n", i, mgr->count - 1,
                            obj->name, mgr->slots[mgr->count - 1]->name);
                return i;
            }
    return mgr ? mgr->count - 1 : -1;
}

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

/* FUN_8c056798 -- (743) der DYNO-Gegenpart zu FUN_8c090010: das Skript an
 * JEDEN Satz haengen, dessen Flaggenbyte Bit 1 (Wert 2) traegt.
 *
 *     for (p = DAT_8c14b0ac; p < _DAT_8c23556c; p += 0xc)
 *         if (p[+2] & 2) {
 *             obj->skript[obj->anzahl++] = param_1;
 *             obj->[0x1ea] = 0x35;
 *         }
 *
 * agd_loader.h fuehrt dieses Bit seit der Flaggenanalyse als "die
 * interaktiven Saetze" (Dummy\ActionObject, LEILA\Checkpoint, Manhole_lid,
 * Dispenser, DISMOUNT_*) und sagte dazu: NICHT umgesetzt, weil offen war,
 * WELCHES Skript die DC dort anhaengt. Das ist jetzt beantwortet -- es ist
 * dasselbe wie bei den Gegenstaenden, das Levelskript: die DC ruft beide
 * aus FUN_8c095274 heraus, dem Eintritt in Modus 5. Und es ist die
 * Voraussetzung dafuer, dass obj_use.c ueberhaupt etwas findet: benutzbar
 * ist ein Objekt nur, wenn eines seiner Skripte einen Ereignis-6-Handler
 * hat, und den traegt hier das Levelskript.
 *
 * Wie beim Gegenstuek idempotent -- dieser Port hat keine ebenso scharfe
 * Kante "Spiel beginnt" wie die DC. */
int agd_dyno_link_script(int script_slot)
{
    if (script_slot < 0) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    int linked = 0;

    for (int i = 0; i < g_dyno_count; i++) {
        AgdDynoRecord *rec = &g_dyno_records[i];
        if (!(rec->flags & 2)) continue;
        if (!dyno_handle_still_valid(rec)) continue;
        GameObject *obj = mgr->slots[rec->handle];

        int already = 0;
        for (int k = 0; k < obj->linked_script_count; k++)
            if (obj->linked_scripts[k] == script_slot) { already = 1; break; }
        if (already) continue;

        if (obj->linked_script_count >= 5) continue;
        obj->linked_scripts[obj->linked_script_count++] = script_slot;
        obj->state_machine = 0x35;
        linked++;
    }
    return linked;
}

int agd_dyno_object_from_id(int id)
{
    for (int i = 0; i < g_dyno_count; i++) {
        if (g_dyno_records[i].id != (uint16_t)id) continue;
        int ok = dyno_handle_still_valid(&g_dyno_records[i]);
        if (!ok && getenv("HH_DYNO_TRACE"))
            fprintf(stderr, "[agd] DYNO-Kennung %d: Satz %d '%s' Griff %d -- nicht mehr gueltig\n", id, i,
                    g_dyno_records[i].name, g_dyno_records[i].handle);
        return ok ? g_dyno_records[i].handle : -1;
    }
    if (getenv("HH_DYNO_TRACE")) {
        fprintf(stderr, "[agd] DYNO-Kennung %d nicht unter %d Saetzen:", id, g_dyno_count);
        for (int i = 0; i < g_dyno_count && i < 60; i++) fprintf(stderr, " %u", (unsigned)g_dyno_records[i].id);
        fprintf(stderr, "\n");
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

/* (604) Die Zustandsclips eines Objekts aus seinem MANIFEST anhaengen.
 *
 * Ohne diesen Schritt bekommt ein Objekt nur den GLEICHNAMIGEN `<mesh>.AOA`
 * -- und den gibt es fuer Tore, Spender und aehnliche Zustandsobjekte gar
 * nicht. `GATEBOM_BA` hat `GATEBOM_BA_OPEN.AOA` und `GATEBOM_BA_DOWN.AOA`,
 * und diese Namen stehen NUR in `GATEBOM_BA.AAD`.
 *
 * Das ist die Reihenfolge der DC: `FUN_8c0c0d4c`s Spawnschleifen rufen ERST
 * `FUN_8c0209a8` -- den manifestgetriebenen Lader, der
 * `Object\<dir><name>.aad` liest und fuer jeden genannten Clip
 * `FUN_8c0bcf24(objekt, index, dir, clipname)` aufruft -- und fallen nur
 * dann auf den einzelnen `.aoa` zurueck, wenn das fehlschlaegt
 * (`if (obj+0x18 != 0 && local_88 == 0)`).
 *
 * GESUCHT UND NICHT GEFUNDEN, bevor das hier stand: eine Stelle, die
 * `_OPEN` an einen Namen anhaengt. Die Zeichenkette `_OPEN` kommt im ganzen
 * ROM NULL mal vor, kein Skript im Korpus nennt `GATEBOM`, und die
 * Tuer-APIs [338]/[339]/[345] bekommen ausschliesslich Zahlen. Die Namen
 * kommen aus der Datei, nicht aus dem Code -- das war die Frage, die
 * todo.md (603) offen gelassen hatte.
 *
 * NICHT ABGESPIELT: ein `_OPEN` sofort laufen zu lassen hiesse, das Tor
 * stuende von Anfang an offen. Die Aufrufer setzen `anim_playing = 0`
 * gleich danach, wie die DC-Schleife auch.
 *
 * Der Pfad kommt aus dem AUFGELOESTEN Modellpfad, nicht aus einer neuen
 * Vermutung: `agd_resolve_object_model()` hat gerade erst entschieden, in
 * welchem Verzeichnis das Modell liegt.
 *
 * Gibt 1 zurueck, wenn danach Clips am Objekt haengen. */
static int agd_attach_manifest_clips(GameObject *obj, const char *model_path)
{
    char aad_path[300], dir[300];
    AadManifest man;
    const uint8_t *ad;
    char *slash;
    size_t pl;
    int alen, ci;

    if (!obj || !model_path) return 0;
    pl = strlen(model_path);
    snprintf(aad_path, sizeof(aad_path), "%s", model_path);
    if (pl > 4 && !strcasecmp(aad_path + pl - 4, ".AOB"))
        memcpy(aad_path + pl - 4, ".AAD", 4);
    else
        return 0;

    if (!game_ahf_find_entry(aad_path)) return 0;
    ad   = (const uint8_t *)game_ahf_entry_data();
    alen = game_ahf_entry_size();
    memset(&man, 0, sizeof(man));
    if (!ad || alen <= 0 || !aad_parse(&man, ad, (size_t)alen)) return 0;
    /* (704) the STAT graph stays reachable after the world archive is
     * unmounted again (S14_FA's booms out of FACTORYAREA.AHF) */
    anim_state_register_path(aad_path, &man);

    snprintf(dir, sizeof(dir), "%s", model_path);
    slash = strrchr(dir, '\\');
    if (slash) slash[1] = '\0'; else dir[0] = '\0';

    for (ci = 0; ci < man.clip_count; ci++) {
        char cp[400];
        snprintf(cp, sizeof(cp), "%s%s.AOA", dir, man.clip_names[ci]);
        if (!obj->anim) obj_play_anim(obj, cp, 0);
        else            obj_append_anim_clip(obj, cp);
    }
    return obj->anim != NULL;
}


/* The object TYPE's own script list (the .AOB's ASLF tag) -- this is how
 * the game's prop scripts actually start.
 *
 * Ground truth (todo.md (264)): the generic spawner FUN_8c09934a reads the
 * type descriptor's name array at +0x58 with the count at obj+0x1e0,
 * instantiates each name via FUN_8c0ceab8, and stores the result in
 * obj+0x18c -- byte-for-byte what link_script writes, but without any
 * script having to call it. That is why DSO_GRENADE.ASB and its 66
 * siblings run on the DC while nothing here ever loaded them.
 *
 * FUN_8c09934a is the constructor behind BOTH spawn paths -- the AGD DYNO
 * loop and API[14]/spawn_object -- so this is shared by both ((636); until
 * then only the DYNO loop did it, and S22_GS's eight script-spawned
 * DSO_X-mustCan objects had no DSO_XMUSTCAN instance).
 *
 * Every instance is its own copy: asb_load_script_instance() parses the
 * file again per call (the comment that used to say instances share one
 * loaded script predates that function).  Returns the number of scripts
 * attached; *missing counts names the archive does not have. */
int agd_attach_type_scripts(struct GameObject *obj, const char *label, int *missing)
{
    int linked = 0;
    if (!obj || !obj->aob_model) return 0;
    ObjectManager *mgr = objman_get_global();
    for (int si = 0; si < obj->aob_model->script_count; si++) {
        const char *sname = obj->aob_model->script_names[si];
        if (!sname[0]) continue;
        int slot = asb_load_script_instance(sname);
        if (slot < 0) {
            if (missing) {
                if (*missing < 4)
                    fprintf(stderr, "[agd] '%s': script '%s' not in archive\n",
                            label ? label : "?", sname);
                (*missing)++;
            }
            continue;
        }
        if (obj->linked_script_count >= 5) continue;
        obj->linked_scripts[obj->linked_script_count++] = slot;
        obj->state_machine = 0x35;   /* what link_script stamps */
        linked++;

        /* And immediately hand the script its own object, which is how a
         * prop script learns what it is attached to.  Ground truth,
         * disassembled at 0x8c099d60..0x8c099d78 -- the four instructions
         * right after the load:
         *
         *     mov.l r0,@r8          ; instance -> linked_scripts[i]
         *     mov #1,r5             ; event  = 1
         *     mov.l @(32,r15),r6    ; arg0   = the object
         *     jsr FUN_8c0dc278      ; dispatch(script, ev, a0, a1)
         *
         * DSO_BARREL.ASB's first three instructions are `EVENT_ARG 0;
         * ADDR_A 32; STORE` -- it stores exactly this arg0 and passes it to
         * API[330] later. Without the dispatch every record landed on
         * object 0, which is Jack's slot (todo.md (265)).
         *
         * arg1 is the type descriptor on the DC (@(20,r15), the same pointer
         * the name array came from). This port has no type descriptor, so 0
         * is passed and no shipped script has been seen reading EVENT_ARG 1
         * here. */
        int obj_slot = -1;
        for (int k = 0; mgr && k < mgr->count; k++)
            if (mgr->slots[k] == obj) { obj_slot = k; break; }
        asb_manager_t *am = asb_get_manager();
        if (obj_slot >= 0 && am && slot < am->count && am->scripts[slot]) {
            if (asb_event_deferred()) asb_script_dispatch(am->scripts[slot], 1, (uint32_t)obj_slot, 0);
            else                      asb_script_fire(am->scripts[slot], 1, (uint32_t)obj_slot, 0);
        }
    }
    return linked;
}

int agd_dyno_spawn_all(const AgdFile *file)
{
    int aad_dyno = 0, nospace = 0;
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
            /* (605) siehe die DOOR-Schleife: NULL heisst hier "kein
             * Objektplatz", nicht "Modell fehlt". */
            fprintf(stderr, "[agd] DYNO: kein Objektplatz mehr fuer %s\n",
                    d->object_name);
            nospace++;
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
        /* (1196) the record's position is the DC origin (the figure's root):
         * AngelasPlace\AngelaAtBar sits at y 638.4 and her model's root node
         * carries the same absolute 638.4 -- added twice she floated 638 units
         * above the bar. */
        obj->flags |= OBJ_FLAG_ORIGIN_IS_ROOT;

        linked += agd_attach_type_scripts(obj, d->object_name, &linked_missing);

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
         * at weight 1.0, through the same FUN_8c0c69dc that API[24] uses.
         *
         * STALE COMMENT CORRECTED 2026-08-20: this used to say API[24] was a
         * no-op here "for want of a named-light system, so there is nothing to
         * bind to". API[24] has been implemented since (asb_bind_object_to_
         * named_light, backed by lighting.c's per-object SUN intensities), and
         * the door spawn loop below does make the call. Left unbound for DYNO
         * only because nothing has checked what it changes for props; that is a
         * measurement to take, not a missing subsystem. */
        if (agd_attach_manifest_clips(obj, path)) {
            aad_dyno++;
            obj->anim_playing = 0;
            obj->anim_time    = 0.0f;
        }

        if (!(d->field1 & 1)) obj->flags &= ~OBJ_FLAG_VISIBLE;

        /* FUN_8c0c0d4c's own tail: `if (type->+0x44 == 0) obj[+0x1e5] = 0`.
         * The per-type descriptor table that condition reads is not modeled
         * here, but 0 is the value it writes whenever it fires and is also
         * this port's default, so setting it explicitly costs nothing and
         * documents the DC's intent. */
        obj->dc_draw_mode = 0;

        rec->handle = agd_obj_index(mgr, obj);   /* (975) nicht count-1 */
        spawned++;
    }

    g_dyno_count = file->dyno_count;
    /* "unresolved", not "not found": this line fires once per room in the normal
     * case, and tools/regression_sweep.py counts any line matching /not found/
     * as an error. The genuinely bad cases log their own lines above. */
    if (linked || linked_missing)
        fprintf(stderr, "[agd] DYNO: %d type script(s) linked, %d missing\n",
                linked, linked_missing);
    if (aad_dyno)
        fprintf(stderr, "[agd] DYNO: %d Objekt(e) haben ihre Zustandsclips aus "
                "einer .AAD bekommen\n", aad_dyno);
    if (nospace)
        fprintf(stderr, "[agd] DYNO: %d Datensatz/Datensaetze ohne Objektplatz "
                "-- MAX_OBJECTS erreicht, kein fehlendes Modell\n", nospace);
    fprintf(stderr, "[agd] DYNO: %d record(s), %d spawned, %d unresolved\n",
            g_dyno_count, spawned, missing);
    return g_dyno_count;
}

/* ===========================================================================
 * DOOR + ITEM runtime tables -- FUN_8c0c0d4c's first and second spawn loops.
 * Record layouts and their ground truth are documented in agd_loader.h.
 * =========================================================================== */

typedef struct {
    uint16_t id;            /* DC +0x00 */
    uint8_t  klass;         /* DC +0x02 -- 0 = SWING, 1 = sliding ((1048), FUN_8c055630) */
    uint8_t  busy;          /* DC +0x03 -- motion in progress */
    /* Signed on the DC -- FUN_8c0552c0 reads all three through `*(short *)`,
     * and the shipped data uses that: the first door of E2_HQ_3 slides from 0
     * to -100, which as a u16 reads back as 65436 and sends the door the wrong
     * way by 655x the distance. The file parser reads them with agd_u16(), so
     * the reinterpretation happens here. */
    int16_t  slide[2];      /* DC +0x06 / +0x08 */
    int16_t  angle;         /* DC +0x0a */
    int      handle;        /* DC +0x0c, as an objman slot (-1 = none) */
    float    pos[3];        /* DC +0x10, before the motion floats overwrite it */
    float    rate;          /* DC +0x10 */
    float    value;         /* DC +0x14 */
    int16_t  duration;      /* DC +0x1c */
    uint16_t flags;         /* DC +0x1e */
    char     name[64];      /* not a DC field -- see dyno_handle_still_valid() */
} AgdDoorRecord;

typedef struct {
    uint16_t id;            /* DC +0x00 */
    uint16_t field2;        /* DC +0x04 */
    uint8_t  field1;        /* DC +0x06 */
    uint8_t  placement;     /* DC +0x07 */
    int      handle;        /* DC +0x08, as an objman slot (-1 = none) */
    float    pos[3];        /* the DC's parallel position array */
    char     name[64];
} AgdItemRecord;

static AgdDoorRecord *g_door_records = NULL;
static int            g_door_count   = 0;
static AgdItemRecord *g_item_records = NULL;
static int            g_item_count   = 0;

/* Same staleness guard as dyno_handle_still_valid(), and for the same reason:
 * these tables are rebuilt by API[225] and not every level script calls it, so
 * a handle can outlive the room whose object it named. */
static int door_handle_still_valid(const AgdDoorRecord *rec)
{
    if (rec->handle < 0) return 0;
    ObjectManager *mgr = objman_get_global();
    if (rec->handle >= mgr->count) return 0;
    const GameObject *obj = mgr->slots[rec->handle];
    return obj && strcmp(obj->name, rec->name) == 0;
}

static int item_handle_still_valid(const AgdItemRecord *rec)
{
    if (rec->handle < 0) return 0;
    ObjectManager *mgr = objman_get_global();
    if (rec->handle >= mgr->count) return 0;
    const GameObject *obj = mgr->slots[rec->handle];
    return obj && strcmp(obj->name, rec->name) == 0;
}

void agd_door_reset(void)
{
    free(g_door_records);
    g_door_records = NULL;
    g_door_count   = 0;
}

void agd_item_reset(void)
{
    free(g_item_records);
    g_item_records = NULL;
    g_item_count   = 0;
}

int agd_door_record_count(void) { return g_door_count; }
int agd_item_record_count(void) { return g_item_count; }

/* 0x8c0a742a..0x8c0a7458: rec = *(DAT_8c150dec) + index*0xc;
 * add_item(rec->id, (s16)rec->field2). */
int agd_item_record_type_id(int index, int *out_qty)
{
    if (index < 0 || index >= g_item_count) { if (out_qty) *out_qty = 0; return 0; }
    if (out_qty) *out_qty = (int)(int16_t)g_item_records[index].field2;
    return (int)g_item_records[index].id;
}

/* Both spawn loops build "Object\" + <prefix> + <name> + ".AOB", the same
 * shape dyno_resolve_model() already handles for DYNO -- only the prefix
 * differs ("Doors\" at 0x8c13dff8, "Items\" at 0x8c13e000). */
int agd_resolve_object_model(const char *prefix, const char *name,
                             char *out, size_t out_size)
{
    if (!name || !name[0]) return 0;
    char joined[256];
    snprintf(joined, sizeof(joined), "%s%s", prefix, name);
    return dyno_resolve_model(joined, out, out_size);
}

/* FUN_8c055084 -- the per-door init, from the spawn loop and again from
 * the Continue restore (FUN_8c0dcc50, (687)) once the flag banks are back. */
static void door_post_init(AgdDoorRecord *rec, GameObject *obj)
{
    asb_bind_object_to_named_light(rec->handle, "SunLight", 1.0f);
    obj->state_machine = 0x37;

    int key = level_flag_door((int)rec->id);   /* (1181) FUN_8c094d98 at 0x8c055090 */
    uint16_t f = rec->flags;
    if (f & 2) f |= 1;
    if (!asb_cond_flag_query(0x20, key)) {
        asb_cond_flag_write(0x00, key, (f & 1) != 0);
        asb_cond_flag_write(0x10, key, (f & 2) != 0);
        asb_cond_flag_write(0x20, key, 1);
    } else if (!asb_cond_flag_query(0x00, key)) {
        f = 0;
    }

    rec->busy = 0;
    if ((f & 1) == 1) {
        if (rec->klass != 1) {
            asb_cond_flag_write(0x00, key, 0);
            agd_door_move_reverse((int)rec->id, 0);
        }
    } else {
        asb_cond_flag_write(0x00, key, 1);
        agd_door_move_forward((int)rec->id, 0);
    }
}

/* (687) FUN_8c0dcc50's two table walks after the checkpoint memcpy:
 * every door back on its placement (FUN_8c055294: rotating doors, matrix
 * translation = record +0x20) and through FUN_8c055084 again -- with the
 * restored banks 0/0x10/0x20 that reproduces the checkpoint's door state;
 * every spawned item's byte +3 = 1, i.e. visible again (the inventory came
 * back from the same block, so what was picked up after the checkpoint
 * lies there once more). */
int agd_door_reinit_all(void)
{
    ObjectManager *mgr = objman_get_global();
    int n = 0;
    for (int i = 0; mgr && i < g_door_count; i++) {
        AgdDoorRecord *rec = &g_door_records[i];
        if (!door_handle_still_valid(rec)) continue;
        GameObject *obj = mgr->slots[rec->handle];
        if (rec->klass == 1) obj_set_pos(obj, rec->pos[0], rec->pos[1], rec->pos[2]);
        rec->value = 0.0f; rec->rate = 0.0f; rec->duration = 0;
        door_post_init(rec, obj);
        n++;
    }
    return n;
}

int agd_item_revive_all(void)
{
    ObjectManager *mgr = objman_get_global();
    int n = 0;
    for (int i = 0; mgr && i < g_item_count; i++) {
        AgdItemRecord *rec = &g_item_records[i];
        int h = rec->handle;
        if (h < 0 || h >= mgr->count || !mgr->slots[h]) continue;
        if (!(mgr->slots[h]->flags & OBJ_FLAG_VISIBLE)) n++;
        mgr->slots[h]->flags |= OBJ_FLAG_VISIBLE;
    }
    return n;
}

int agd_door_spawn_all(const AgdFile *file)
{
    int aad_doors = 0, nospace = 0;
    agd_door_reset();
    if (!file || file->door_count <= 0) return 0;

    g_door_records = calloc((size_t)file->door_count, sizeof(AgdDoorRecord));
    if (!g_door_records) return 0;
    /* Live before the loop body runs: FUN_8c055084's tail arms an instant move
     * through agd_door_move_*(), which resolves the door by id -- with the count
     * still 0 every one of those lookups would miss and no door would get its
     * initial state. */
    g_door_count = file->door_count;

    ObjectManager *mgr = objman_get_global();
    int spawned = 0, missing = 0;

    for (int i = 0; i < file->door_count; i++) {
        const AgdDoorInstance *d = &file->doors[i];
        AgdDoorRecord *rec = &g_door_records[i];

        rec->id       = d->field0;
        rec->klass    = d->field2;
        rec->slide[0] = d->has_extra ? (int16_t)d->extra[0] : 0;
        rec->slide[1] = d->has_extra ? (int16_t)d->extra[1] : 0;
        rec->angle    = (int16_t)d->field_a;
        rec->flags    = d->fieldX;
        rec->handle   = -1;
        rec->pos[0]   = d->pos[0];
        rec->pos[1]   = d->pos[1];
        rec->pos[2]   = d->pos[2];

        char path[300];
        if (!agd_resolve_object_model("Doors\\", d->mesh_name, path, sizeof(path))) {
            /* Worded to trip tools/regression_sweep.py's error filter, like the
             * DYNO loop's equivalent line: if the shipped data resolves, this
             * firing at all is a real finding. */
            fprintf(stderr, "[agd] DOOR model not found: %s\n", d->mesh_name);
            missing++;
            continue;
        }

        GameObject *obj = objman_create_from_aob(mgr, path,
                                                 d->pos[0], d->pos[1], d->pos[2], 1.0f);
        if (!obj) {
            /* (605) GETRENNT gezaehlt: `objman_create_from_aob()` gibt nur
             * dann NULL, wenn kein Objektplatz mehr frei ist -- das Modell
             * ist an dieser Stelle schon aufgeloest. Vorher lief beides in
             * denselben Zaehler und wurde als "unresolved" gemeldet; das
             * las sich wie ein fehlendes Asset und schickte die Suche in
             * die falsche Richtung. */
            fprintf(stderr, "[agd] DOOR: kein Objektplatz mehr fuer %s\n",
                    d->mesh_name);
            nospace++;
            continue;
        }

        if (agd_attach_manifest_clips(obj, path)) aad_doors++;

        /* Same reasoning as the DYNO loop: a door's clip is its opening
         * animation, i.e. its reaction, and the DC's spawn loop starts no
         * animation at all. */
        obj->anim_playing = 0;
        obj->anim_time    = 0.0f;
        obj->dc_draw_mode = 0;

        snprintf(obj->name, sizeof(obj->name), "%s", d->mesh_name);
        snprintf(rec->name, sizeof(rec->name), "%s", d->mesh_name);
        rec->handle = agd_obj_index(mgr, obj);   /* (975) nicht count-1 */
        spawned++;

        /* FUN_8c055084, the DC's per-door post-spawn init, in the parts this
         * port can express:
         *
         *   FUN_8c0c69dc(1.0f, obj, "SunLight");   -- the API[24] binding
         *   obj[+0x1ea] = 0x37;                    -- state-machine stamp
         *   door[+3] = 0;                          -- clear the group marker
         *   if (flags & 2) flags |= 1;
         *   if (!flag(0x20, key)) { flag(0,key)=flags&1; flag(0x10,key)=flags&2;
         *                           flag(0x20,key)=1; }
         *   else if (!flag(0, key)) flags = 0;
         *   then one instant move: flags&1 -> reverse, else -> forward.
         *
         * Bank 0x20 is the "this door has been initialised once" marker, so a
         * re-entered room keeps whatever state the player left the door in
         * rather than snapping it back to the file's initial flags. That is
         * persistence, not decoration, and it is why this is worth porting
         * even before the motion can be drawn.
         *
         * Not ported: the AABB double loop that fills +0x04. It reads the
         * model's own vertex array to decide which of two axes the door
         * spans, and the value is only consumed by FUN_8c055630, the transform
         * applier this port does not have (see agd_door_tick()). */
        door_post_init(rec, obj);
    }

    if (aad_doors)
        fprintf(stderr, "[agd] DOOR: %d Tuer(en) haben ihre Zustandsclips aus "
                "einer .AAD bekommen\n", aad_doors);
    if (nospace)
        fprintf(stderr, "[agd] DOOR: %d Datensatz/Datensaetze ohne Objektplatz "
                "-- MAX_OBJECTS erreicht, kein fehlendes Modell\n", nospace);
    fprintf(stderr, "[agd] DOOR: %d record(s), %d spawned, %d unresolved\n",
            g_door_count, spawned, missing);
    return g_door_count;
}

int agd_item_spawn_all(const AgdFile *file)
{
    agd_item_reset();
    if (!file || file->item_count <= 0) return 0;

    g_item_records = calloc((size_t)file->item_count, sizeof(AgdItemRecord));
    if (!g_item_records) return 0;
    g_item_count = file->item_count;

    ObjectManager *mgr = objman_get_global();
    int spawned = 0, missing = 0, gated = 0;

    /* FUN_8c0c19d0's placement-class pass, which the DC runs while *reading*
     * the section rather than while spawning. Per name group:
     *
     *   flag = cond_flag(0x50, FUN_8c094db6(global_index))
     *   if (!flag)  class = (first clear one in this group) ? 7 : 4
     *   else if (last instance of the group && none was clear) class = 3
     *   else class = 0
     *
     * and the spawn loop then reads the class as three independent bits:
     * 1 = pop the group's name, 2 = load the model, 4 = spawn an object.
     * So 7 = "first live instance: name + model + object", 4 = "another live
     * instance, model already resident", 3 = "all instances collected, keep the
     * model resident but place nothing", 0 = nothing.
     *
     * Bank 0x50 is the already-collected/licence bank API[322]/[323] expose to
     * scripts, so a picked-up item stays picked up across a room re-entry. This
     * parser has flattened the file's groups, so group boundaries are recovered
     * by name comparison -- the same trick, and the same caveat, as the DYNO
     * loop's first_of_group. */
    const char *prev_name = NULL;
    int group_start = 0;
    for (int i = 0; i < file->item_count; i++) {
        const char *nm = file->items[i].item_name ? file->items[i].item_name : "";
        if (!prev_name || strcmp(prev_name, nm) != 0) group_start = i;
        prev_name = nm;

        int group_end = i;
        while (group_end + 1 < file->item_count &&
               file->items[group_end + 1].item_name &&
               strcmp(file->items[group_end + 1].item_name, nm) == 0)
            group_end++;

        int any_clear_before = 0;
        for (int k = group_start; k < i; k++)
            if (!asb_cond_flag_query(0x50, level_flag_item(k))) { any_clear_before = 1; break; }   /* (1181) FUN_8c094db6 */

        uint8_t cls;
        if (!asb_cond_flag_query(0x50, level_flag_item(i))) cls = any_clear_before ? 4 : 7;
        else if (i == group_end && !any_clear_before) cls = 3;
        else cls = 0;

        g_item_records[i].placement = cls;
    }

    for (int i = 0; i < file->item_count; i++) {
        const AgdItemInstance *it = &file->items[i];
        AgdItemRecord *rec = &g_item_records[i];

        rec->id     = it->item_type_id;
        rec->field1 = it->field1;
        rec->field2 = it->field2;
        rec->handle = -1;
        rec->pos[0] = it->pos[0];
        rec->pos[1] = it->pos[1];
        rec->pos[2] = it->pos[2];

        if (!(rec->placement & 4)) { gated++; continue; }

        char path[300];
        if (!agd_resolve_object_model("Items\\", it->item_name, path, sizeof(path))) {
            fprintf(stderr, "[agd] ITEM model not found: %s\n",
                    it->item_name ? it->item_name : "(null)");
            missing++;
            continue;
        }

        GameObject *obj = objman_create_from_aob(mgr, path,
                                                 it->pos[0], it->pos[1], it->pos[2], 1.0f);
        if (!obj) {
            fprintf(stderr, "[agd] ITEM spawn failed: %s\n", it->item_name);
            missing++;
            continue;
        }

        obj->anim_playing = 0;
        obj->anim_time    = 0.0f;
        obj->dc_draw_mode = 0;         /* FUN_8c0c0d4c: `if (type->+0x44 == 0) obj[+0x1e5] = 0` */
        obj->state_machine = 0x36;     /* FUN_8c0c0d4c: `obj[+0x1ea] = 0x36` */

        snprintf(obj->name, sizeof(obj->name), "%s", it->item_name ? it->item_name : "");
        snprintf(rec->name, sizeof(rec->name), "%s", obj->name);
        rec->handle = agd_obj_index(mgr, obj);   /* (975) nicht count-1 */
        spawned++;
    }

    fprintf(stderr, "[agd] ITEM: %d record(s), %d spawned, %d already collected, %d unresolved\n",
            g_item_count, spawned, gated, missing);
    return g_item_count;
}

/* ------------------------------------------------------------------ */
/* LOAT -- the "look-at" point runtime table                            */
/* ------------------------------------------------------------------ */
/* GROUND-TRUTHED 2026-08-21. This closes the blocker recorded on API[269]:
 * the producer of the runtime coordinate table at DC 0x8C242200 had not been
 * found, so `verify_item_table_position` could not be implemented without
 * inventing its input.
 *
 * It is `FUN_8c0c1864`, the AGD container's LOAT section parser -- confirmed
 * by its own error string, "ERROR: Version mismatch of lookat format!", and
 * by its single caller being `FUN_8c0c0d4c`, the AGD loader this file already
 * implements the DOOR/ITEM/DYNO halves of. The load-time half is:
 *
 *     count = read_u16();                       // -> _DAT_8c2421fc
 *     for (i = 0; i < count; i++) {
 *         radius = read_u16(); state = read_u8(); read_vec3(pos);
 *         if (!cond_flag(0x40, resolve(i))) {   // one-shot init guard
 *             cond_flag_set(0x40, resolve(i), 1);
 *             cond_flag_set(0x30, resolve(i), state);
 *         }
 *         radius_sq = (float)radius * (float)radius;
 *         FUN_8c07b9e8(i, pos);                 // store into the table
 *     }
 *
 * So bank 0x40 bit i is "this point has been initialised once" (survives a
 * re-load of the same room, which is what makes the state persistent), and
 * bank 0x30 bit i is the point's live enabled flag. The in-memory record is
 * 0x14 bytes: 3 floats of world position, the squared radius, and one runtime
 * float that `FUN_8c082e68` drives per frame -- it walks the same table,
 * tests bank 0x30 for each point, and writes 1.0f into +0x10 for every point
 * whose flag is clear, doing 3D work for the rest.
 *
 * The file-side parser (parse_loat above) has existed for a while; what was
 * missing was this runtime half and its consumer. `docs/formats.md` already
 * observed that several LOAT points sit at exactly the same world position as
 * specific DYNO/ITEM entries in the same file -- API[269] is what that
 * observation is FOR: it is an exact-equality position poll that clears a
 * look-at point once the item standing there is gone. */

typedef struct {
    float pos[3];       /* DC +0x00 */
    float radius_sq;    /* DC +0x0c -- the file's u16 radius, squared */
    float runtime;      /* DC +0x10 -- per-frame, written by FUN_8c082e68 */
} AgdLoatRecord;

static AgdLoatRecord *g_loat_records = NULL;
static int            g_loat_count   = 0;

void agd_loat_reset(void)
{
    free(g_loat_records);
    g_loat_records = NULL;
    g_loat_count   = 0;
}

int agd_loat_count(void) { return g_loat_count; }

const float *agd_loat_pos(int i)
{
    if (i < 0 || i >= g_loat_count) return NULL;
    return g_loat_records[i].pos;
}

float agd_loat_radius_sq(int i)
{
    if (i < 0 || i >= g_loat_count) return 0.0f;
    return g_loat_records[i].radius_sq;
}

int agd_loat_enabled(int i)
{
    if (i < 0 || i >= g_loat_count) return 0;
    return asb_cond_flag_query(0x30, level_flag_loat(i)) ? 1 : 0;   /* (1181) FUN_8c094de2 */
}

void agd_loat_set_enabled(int i, int on)
{
    if (i < 0 || i >= g_loat_count) return;
    asb_cond_flag_write(0x30, level_flag_loat(i), on ? 1 : 0);
}

float agd_loat_runtime(int i)
{
    if (i < 0 || i >= g_loat_count) return 1.0f;
    return g_loat_records[i].runtime;
}

void agd_loat_set_runtime(int i, float v)
{
    if (i < 0 || i >= g_loat_count) return;
    g_loat_records[i].runtime = v;
}

int agd_loat_register_all(const AgdFile *file)
{
    agd_loat_reset();
    head_look_reset();          /* (717) a new table: the head's parked point must not outlive it */
    hero_turn_reset();          /* (718) and the body turn starts over with the new level */
    hero_crouch_reset();        /* (1006) he stands up with the new level */
    hero_roll_reset();          /* (1007) */
    hero_wall_reset();          /* (727) the wall guide's side and weight too */
    hero_stealth_reset();       /* (728) and the takedown's remembered target */
    enemy_head_reset();         /* (719) same for the enemies' heads: the slots are new */
    hero_hit_reset();           /* (722) and the damage total the heavy reaction hangs on */
    if (!file || file->loat_count <= 0 || !file->loat_points) return 0;

    g_loat_records = calloc((size_t)file->loat_count, sizeof(AgdLoatRecord));
    if (!g_loat_records) return 0;
    g_loat_count = file->loat_count;

    int inited = 0, enabled = 0;
    for (int i = 0; i < g_loat_count; i++) {
        const AgdLoatPoint *p = &file->loat_points[i];
        AgdLoatRecord *rec = &g_loat_records[i];
        rec->pos[0] = p->pos[0];
        rec->pos[1] = p->pos[1];
        rec->pos[2] = p->pos[2];
        /* The DC squares the u16 at load time and keeps only the square --
         * every consumer compares squared distances, so the root is never
         * taken. Kept identical rather than "cleaned up" to a radius. */
        rec->radius_sq = (float)p->radius_or_id * (float)p->radius_or_id;
        rec->runtime   = 1.0f;

        /* Bank 0x40 is the one-shot init guard: a room re-entered keeps the
         * enabled state it was left in, instead of resetting to the file's. */
        int lb = level_flag_loat(i);   /* (1181) FUN_8c0c1864: 0x8c0c193c/52/6c */
        if (!asb_cond_flag_query(0x40, lb)) {
            asb_cond_flag_write(0x40, lb, 1);
            asb_cond_flag_write(0x30, lb, p->flag ? 1 : 0);
            inited++;
        }
        if (asb_cond_flag_query(0x30, lb)) enabled++;
    }

    fprintf(stderr, "[agd] LOAT: %d point(s), %d newly initialised, %d enabled\n",
            g_loat_count, inited, enabled);
    /* The draw side (FUN_8c082e68) has no separate init on the DC -- it is
     * simply part of the frame once the table is non-empty. Installing it
     * here keeps that coupling. */
    loat_marker_init();
    return g_loat_count;
}

/* FUN_8c025e34 -- API[269]. "Clear look-at point `idx` unless some live item
 * still stands exactly at its coordinates."
 *
 * The DC's comparison is an EXACT float equality against the live object's
 * position, not a radius test -- which is why the LOAT point and the ITEM it
 * guards share a byte-identical coordinate in the file. Reproduced exactly;
 * the radius in the record is for the draw side, not for this.
 *
 * Returns 1 if the point was cleared (the item is gone), 0 if it still
 * stands. */
int agd_loat_verify_taken(int idx)
{
    if (idx < 0 || idx >= g_loat_count) return 0;
    const float *want = g_loat_records[idx].pos;

    ObjectManager *mgr = objman_get_global();
    for (int i = 0; i < g_item_count; i++) {
        AgdItemRecord *rec = &g_item_records[i];
        if (!item_handle_still_valid(rec)) continue;
        const GameObject *obj = mgr->slots[rec->handle];
        if (obj->pos[0] == want[0] && obj->pos[1] == want[1] && obj->pos[2] == want[2])
            return 0;                    /* still there -- leave the flag alone */
    }

    asb_cond_flag_write(0x30, level_flag_loat(idx), 0);   /* (1181) FUN_8c07ba44 */
    return 1;
}

int agd_door_id_from_object(int handle)
{
    if (handle < 0) return -1;
    for (int i = 0; i < g_door_count; i++) {
        if (g_door_records[i].handle != handle) continue;
        if (!door_handle_still_valid(&g_door_records[i])) continue;
        return (int)g_door_records[i].id;
    }
    return -1;
}

int agd_door_object_from_id(int id)
{
    for (int i = 0; i < g_door_count; i++) {
        if (g_door_records[i].id != (uint16_t)id) continue;
        return door_handle_still_valid(&g_door_records[i]) ? g_door_records[i].handle : -1;
    }
    return -1;
}

/* (1042) FUN_8c055084, 0x8c0550de..0x8c05518c: the record's +0x04, from
 * the door model's own points -- the largest |dx| and |dz| over every pair
 * (= the extents), model space, unrotated; 1 when the door is wider in x
 * than in z.  The DC walks its first mesh (+0x50 points, +0x3c count);
 * the port's model is merged, so all of its points.  -1 = no door/model. */
int agd_door_axis(int id)
{
    for (int i = 0; i < g_door_count; i++) {
        if (g_door_records[i].id != (uint16_t)id) continue;
        if (!door_handle_still_valid(&g_door_records[i])) return -1;
        const GameObject *obj = objman_get_global()->slots[g_door_records[i].handle];
        const AOBModel *m = obj->aob_model;
        if (!m || m->vertex_count <= 0) return -1;
        float x0 = m->vertices[0].x, x1 = x0, z0 = m->vertices[0].z, z1 = z0;
        for (int k = 1; k < m->vertex_count; k++) {
            const AOBVertex *v = &m->vertices[k];
            if (v->x < x0) x0 = v->x;
            if (v->x > x1) x1 = v->x;
            if (v->z < z0) z0 = v->z;
            if (v->z > z1) z1 = v->z;
        }
        return (x1 - x0) > (z1 - z0) ? 1 : 0;
    }
    return -1;
}

int agd_item_index_from_object(int handle)
{
    if (handle < 0) return -1;
    for (int i = 0; i < g_item_count; i++) {
        if (g_item_records[i].handle != handle) continue;
        if (!item_handle_still_valid(&g_item_records[i])) continue;
        return i;
    }
    return -1;
}

static AgdDoorRecord *door_by_id(int id)
{
    for (int i = 0; i < g_door_count; i++)
        if (g_door_records[i].id == (uint16_t)id) return &g_door_records[i];
    return NULL;
}

float agd_door_value(int id)
{
    const AgdDoorRecord *rec = door_by_id(id);
    return rec ? rec->value : 0.0f;
}

/* FUN_8c0552c0 (forward) and FUN_8c0553e4 (reverse), which are identical apart
 * from the direction of the flag test, the direction of the flag write, and
 * the sign of the slide interpolation:
 *
 *   forward: requires bank-0 flag SET,   clears it, slide[0] -> slide[1]
 *   reverse: requires bank-0 flag CLEAR, sets   it, slide[1] -> slide[0]
 *
 * For the rotating class (klass 1) both arm `angle / duration` with the same
 * sign in the decompiled C. That is very likely a decompiler artefact of the
 * SH-4 paired-single FPU rather than the truth -- a rotating door that opens
 * and closes the same way is not a door -- but it is not visible in the C, so
 * it is transcribed as found rather than "fixed" by guesswork. */
/* (1048) FUN_8c055630, the door's own frame step, read whole (todo (1048)):
 *   class 0 = a SWING door: p = axis byte 1 ? (-a, 0, 0) : (0, 0, a), a =
 *     rec+0xa; the translation gets p x rotY(value) - p x R_old added (y
 *     kept, 0x8c0557dc) and the rotation is SET to rotY(value)
 *     (FUN_8c01113e adds, FUN_8c01118a sets) -- summed up: place = T0 +
 *     p x rotY(value) - p, i.e. a turn about the fixed hinge T0 - p.
 *   class 1 = a SLIDING door: the rate is added to the world x (axis byte
 *     1) or z each step (0x8c055858 / 0x8c055876).
 * (The port's old comment "0 = sliding, 1 = rotating" had them swapped.)
 * Only stepped while the door runs and once for an instant arm, as on the
 * DC.  HH_DOOR_MOVE=0 = alt (no transform); HH_DOOR_MOVE_TRACE=1. */
static void door_step(AgdDoorRecord *rec)
{
    static int on = -1, tr = -1;
    if (on < 0) { const char *e = getenv("HH_DOOR_MOVE"); on = !(e && e[0] == '0'); }
    if (tr < 0) tr = getenv("HH_DOOR_MOVE_TRACE") ? 1 : 0;
    if (!on || !door_handle_still_valid(rec)) return;
    GameObject *obj = objman_get_global()->slots[rec->handle];
    int axis = agd_door_axis((int)rec->id);
    if (axis < 0) axis = 0;
    if (rec->klass == 0) {
        float a = (float)rec->angle;
        float px = axis == 1 ? -a : 0.0f, pz = axis == 1 ? 0.0f : a;
        float th = rec->value * 0.017453292f, c = cosf(th), sn = sinf(th);
        /* row vector x rotY: row0 = (c, 0, -s), row2 = (s, 0, c) */
        float rx = px * c + pz * sn, rz = -px * sn + pz * c;
        obj->pos[0] = rec->pos[0] + rx - px;
        obj->pos[2] = rec->pos[2] + rz - pz;
        obj->rot[0] = 0.0f; obj->rot[1] = th; obj->rot[2] = 0.0f;
    } else if (rec->klass == 1) {
        obj->pos[axis == 1 ? 0 : 2] += rec->rate;
    }
    if (tr)
        fprintf(stderr, "[agd] Tuer %u Klasse %u Achse %d: Wert %.1f -> (%.0f, %.0f, %.0f) Gier %.0f%s\n",
                rec->id, rec->klass, axis, rec->value, obj->pos[0], obj->pos[1], obj->pos[2],
                obj->rot[1] * 57.29578f, rec->busy ? "" : " (Ende)");
}

static int door_arm(int id, int duration, int reverse)
{
    AgdDoorRecord *rec = door_by_id(id);
    if (!rec) return 0;
    if (rec->busy) return 0;                     /* DC: `if (rec[+3] != 0) return;` */

    int key = level_flag_door((int)rec->id);     /* (1181) */
    int flag = asb_cond_flag_query(0x00, key);
    if (reverse) { if (flag == 1) return 0; asb_cond_flag_write(0x00, key, 1); }
    else         { if (flag == 0) return 0; asb_cond_flag_write(0x00, key, 0); }

    int16_t dur = (int16_t)(duration < 1 ? 1 : duration);
    rec->duration = dur;
    rec->busy     = 1;

    if (rec->klass == 0) {
        float a = (float)(reverse ? rec->slide[1] : rec->slide[0]);
        float b = (float)(reverse ? rec->slide[0] : rec->slide[1]);
        rec->rate  = (b - a) / (float)dur;
        rec->value = a;
    } else if (rec->klass == 1) {
        /* (1048) reverse negates it (0x8c0554e6) -- the port did not */
        rec->rate = (reverse ? -1.0f : 1.0f) * (float)rec->angle / (float)dur;
    }

    if (duration == 0) {
        /* DC: `FUN_8c055630(rec)` -- apply the whole move at once. */
        rec->value += rec->rate * (float)dur;
        rec->busy   = 0;
        door_step(rec);
    }

    ObjectManager *mgr = objman_get_global();
    if (rec->handle >= 0 && rec->handle < mgr->count && mgr->slots[rec->handle])
        /* (1046) forward FUN_8c0552c0: `obj[+0x1ea] = 0` (0x8c0553d6), reverse
         * FUN_8c0553e4: `= 0x37` (0x8c0554fc) -- the reversed door is usable
         * again.  The port used to write 0 for both.  HH_DOOR_VERB_ZERO=1 = alt. */
        mgr->slots[rec->handle]->state_machine =
            (reverse && !getenv("HH_DOOR_VERB_ZERO")) ? 0x37 : 0;
    return 1;
}

int agd_door_move_forward(int id, int duration) { return door_arm(id, duration, 0); }
int agd_door_move_reverse(int id, int duration) { return door_arm(id, duration, 1); }

void agd_door_tick(void)
{
    /* The value advances exactly as the DC's arming code implies: `value` moves
     * by `rate` once per frame for `duration` frames, then the door stops and
     * clears its busy byte.
     *
     * What this deliberately does NOT do is turn `value` into a transform.
     *
     * (607) DIESE ABSAGE IST NACHGEPRUEFT UND ZU ZWEI DRITTELN VERALTET.
     * Sie sagte: der Diskriminator komme aus `obj+0x1a8`, "a per-object
     * pointer this port does not model", und die Achszuordnung sei "buried
     * in paired-single FPU code that Ghidra renders as CONCAT44 noise".
     *
     *   1. Die Achszuordnung steht offen da. `FUN_8c055630` hat drei
     *      Zweige, die je einen Einheitsvektor auf den Stapel legen, und
     *      der Vektor ist (uStack_18, uStack_14, uStack_10) = (x, y, z):
     *
     *          disc == 0  ->  (0, 0, 1)      Z
     *          disc == 1  ->  (0, 1, 0)      Y
     *          disc == 2  ->  (1, 0, 0)      X
     *
     *      Kein CONCAT44-Rauschen -- das steckt im spaeteren Teil, nicht
     *      in der Achswahl.
     *
     *   2. Der Diskriminator ist kein unbekannter Zeiger. `asb_api.c`
     *      beschreibt `obj+0x1a8` seit todo.md (564) genau: ein
     *      Zustandssatz JE OBERFLAECHE, `{anzahl, zeiger[n], u16[n] bei
     *      +8, u16[n] bei +0xc}`, angelegt von `FUN_8c09934a`. `[+8]`
     *      wird aus `texturssatz+0x14` gefuellt (`FUN_8c061e7c`) und ist
     *      derselbe Wert, den `indicator.c` als **TEXA-Bildwaehler**
     *      benennt. Die Achse einer Tuer haengt also am Texturssatz ihrer
     *      ersten qualifizierenden Oberflaeche.
     *
     *   3. WAS WIRKLICH FEHLT -- BERICHTIGT IN (608). Der Punkt stand hier
     *      falsch: "ob Verschiebung ENTLANG oder Drehung UM die Achse,
     *      entscheidet der Verteilereintrag". `FUN_8c123e20` entscheidet
     *      gar nichts -- es KOPIERT FELDER (die letzten 17-K von 16 festen
     *      Paaren, todo.md (409)). Im Maschinencode von `FUN_8c055a68`:
     *
     *          r1 = index * 124 + 0x8c234018     Ziel: der Tuersatz
     *          r2 = param_2                      Quelle: der Achsvektor
     *          r0 = 12                           Waehler
     *          jsr FUN_8c123e20
     *
     *      Die Achse wird also nur in einen 124-Byte-Satz GESCHRIEBEN.
     *      (Auch die Tabellenadresse stand falsch: `0x8c233eb8`, nicht
     *      `0x8c2338b8` -- `-0x73dcc148` unsigned gelesen.)
     *
     *      Wer den Satz LIEST, ist `FUN_8c055c38`, der Bildtakt des
     *      Tuermoduls: er laeuft ueber `DAT_8c14b0a8` Eintraege, holt das
     *      Objekt aus `0x8c233eb8 + i*8` und den Satz aus
     *      `0x8c234018 + i*0x7c`. UND GENAU DORT sitzt das
     *      CONCAT44-Rauschen, das die urspruengliche Absage meinte -- nur
     *      hatte sie es der Achswahl zugeschrieben statt dem Anwender.
     *
     *      (609) BEANTWORTET, per Opcode-Scan. `FUN_8c055c38` rechnet:
     *
     *          drei Punktprodukte   fmul + 2x fmac je Zeile (6 fmac)
     *              -> Achsvektor mit der 3x3-Matrix des Objekts gedreht
     *          drei Additionen      rec[0x10..0x18] = ergebnis
     *                                               + rec[0x64..0x6c]
     *
     *      Also: **Ort = Grundstellung + M * Achsvektor**. Eine
     *      VERSCHIEBUNG entlang der ins Weltsystem gedrehten Achse -- kein
     *      Drehen des Fluegels. Keine Trigonometrie, keine Quaternion,
     *      keine Matrixschreibung im ganzen Rumpf. Die Tuer SCHIEBT.
     *
     *      (610) UND DIESES HINDERNIS GIBT ES NICHT. Der Waehler `[+8]`
     *      wird vom Spawner `FUN_8c09934a` auf **0** gesetzt, und von den
     *      zehn Funktionen, die ihn ueberhaupt beschreiben, gehoert KEINE
     *      zum Tuermodul (`FUN_8c055xxx` liest ihn nur, in
     *      `FUN_8c055630`) -- es sind HUD-, Indikator- und Gegnercode.
     *      Fuer eine Tuer bleibt er also 0, und 0 heisst Z. Der Port
     *      braucht `texturssatz+0x14` gar nicht.
     *
     *      Der ganze Ablauf, zusammengetragen aus (607)-(610):
     *
     *          rec[+0x20]        Achse, Einheitsvektor (FUN_8c055a68)
     *          rec[+0x58]        der bewegte Versatz (Achse * wert)
     *          M                 3x4-Matrix des Objekts, 48 Byte, per
     *                            Feldkopie auf den Stapel geholt
     *          rec[+0x64..0x6c]  Grundstellung
     *          rec[+0x10..0x18]  = Grundstellung + (Versatz x M)
     *
     *      Die drei Punktprodukte lesen `stapel[16]`, `[32]`, `[48]` --
     *      16 Byte auseinander, also eine SPALTE einer Matrix mit vier
     *      Floats je Zeile. Das ist die Zeilenvektor-Konvention, die
     *      AGENTS.md fuer dieses Projekt festhaelt (`v' = v x M`).
     *
     *      Damit ist die Tuerbewegung keine Forschungsfrage mehr, sondern
     *      eine Portierungsaufgabe: es fehlt die Objektmatrix an dieser
     *      Stelle und die Nachpruefung, in welchem Feld der Port den
     *      skalierten Versatz haelt. GEBAUT WIRD SIE HIER NICHT, solange
     *      die Groesse des Versatzes nicht nachgemessen ist -- eine Tuer,
     *      die um den falschen Betrag schiebt, sieht im Bild so richtig
     *      aus wie eine, die stillsteht.
     *
     * Zwei von drei Bausteinen liegen also da, und die Absage gilt nur
     * noch fuer den dritten -- und der ist seit (608) genau benannt. Der Zustand laeuft weiter, die Geometrie
     * steht weiter still -- aber die naechste Sitzung weiss, wo sie
     * ansetzt. `agd_door_value()` liefert die Zahl.
     *
     * NEBENBEI, seit (604): Tore wie `GATEBOM_BA` tragen inzwischen ihre
     * `_OPEN`/`_DOWN`-Clips. Fuer sie ist die Bewegung vielleicht gar
     * keine Transformation, sondern die Animation -- auch das entscheidet
     * erst der Verteilereintrag. */
    for (int i = 0; i < g_door_count; i++) {
        AgdDoorRecord *rec = &g_door_records[i];
        if (!rec->busy) continue;
        rec->value += rec->rate;
        door_step(rec);                          /* (1048) FUN_8c055630's transform */
        if (--rec->duration <= 0) {
            rec->busy     = 0;
            rec->duration = 0;
        }
    }
}


/* Round-trip check for the two lookup directions, gated on HH_AGD_TEST=1 like
 * the projectile/rigid-body/mine self-tests. It is the only way to see the
 * lookups exercised on real data: the shipped scripts call API[344]/[320] with
 * handles that are usually not doors or items (a correct -1), so a passing
 * corpus run proves the not-found path and nothing else. */
void agd_registry_selftest(void)
{
    static int done = 0;
    if (done) return;
    const char *env = getenv("HH_AGD_TEST");
    if (!env || env[0] != '1') { done = 1; return; }
    if (g_door_count == 0 && g_item_count == 0 && g_loat_count == 0) return;  /* wait for a room */
    done = 1;

    int dok = 0, dbad = 0;
    for (int i = 0; i < g_door_count; i++) {
        const AgdDoorRecord *r = &g_door_records[i];
        if (r->handle < 0) continue;
        int id = agd_door_id_from_object(r->handle);
        int h  = agd_door_object_from_id((int)r->id);
        if (id == (int)r->id && h == r->handle) dok++;
        else {
            dbad++;
            fprintf(stderr, "[agd-test] door %d '%s': id_from_object=%d (want %d), "
                            "object_from_id=%d (want %d)\n",
                    i, r->name, id, (int)r->id, h, r->handle);
        }
    }

    int iok = 0, ibad = 0;
    for (int i = 0; i < g_item_count; i++) {
        const AgdItemRecord *r = &g_item_records[i];
        if (r->handle < 0) continue;
        int idx = agd_item_index_from_object(r->handle);
        if (idx == i) iok++;
        else {
            ibad++;
            fprintf(stderr, "[agd-test] item %d '%s': index_from_object=%d (want %d)\n",
                    i, r->name, idx, i);
        }
    }

    /* One armed motion, so the state machine is exercised rather than assumed. */
    int moved = 0;
    if (g_door_count > 0) {
        int id = (int)g_door_records[0].id;
        float before = agd_door_value(id);
        /* Whichever direction the door is not currently in will take. */
        if (!agd_door_move_forward(id, 4)) agd_door_move_reverse(id, 4);
        for (int f = 0; f < 4; f++) agd_door_tick();
        moved = (agd_door_value(id) != before);
        fprintf(stderr, "[agd-test] door %d motion: %.3f -> %.3f over 4 frames, busy=%d\n",
                id, before, agd_door_value(id), g_door_records[0].busy);
    }

    /* LOAT: print the actual coordinates and the actual verdict, not a
     * pass/fail. The point of this test is to show whether any LOAT point
     * coincides with a live item at all -- if none does, API[269] would clear
     * every point it is ever called with, and a bare "ok" would hide that. */
    int coincide = 0;
    for (int i = 0; i < g_loat_count; i++) {
        const float *lp = g_loat_records[i].pos;
        int match = -1;
        ObjectManager *mgr = objman_get_global();
        for (int k = 0; k < g_item_count; k++) {
            if (!item_handle_still_valid(&g_item_records[k])) continue;
            const GameObject *o = mgr->slots[g_item_records[k].handle];
            if (o->pos[0] == lp[0] && o->pos[1] == lp[1] && o->pos[2] == lp[2]) { match = k; break; }
        }
        if (match >= 0) coincide++;
        if (i < 6 || match >= 0)
            fprintf(stderr, "[agd-test] loat %d: pos=(%.1f %.1f %.1f) r2=%.0f enabled=%d "
                            "item_at_this_spot=%s\n",
                    i, lp[0], lp[1], lp[2], g_loat_records[i].radius_sq,
                    agd_loat_enabled(i),
                    match >= 0 ? g_item_records[match].name : "-");
    }

    /* Exercise API[269]'s own path on point 0 and print what it decided. */
    if (g_loat_count > 0) {
        int was = agd_loat_enabled(0);
        int cleared = agd_loat_verify_taken(0);
        fprintf(stderr, "[agd-test] loat verify_taken(0): enabled %d -> %d, cleared=%d\n",
                was, agd_loat_enabled(0), cleared);
    }

    fprintf(stderr, "[agd-test] doors %d/%d round-trip, items %d/%d round-trip, motion=%s, "
                    "loat %d point(s), %d coincide with a live item\n",
            dok, dok + dbad, iok, iok + ibad, moved ? "yes" : "no",
            g_loat_count, coincide);
}

/* index -> spawned object (objman slot), or -1.  FUN_8c08ff98, which is a
 * plain `*(u32 *)(index * 0xc + DAT_8c150dec + 8)` -- the forward direction of
 * agd_item_index_from_object() above.  This is API[321]. */
int agd_item_object_handle(int index)
{
    if (index < 0 || index >= g_item_count) return -1;
    return item_handle_still_valid(&g_item_records[index]) ? g_item_records[index].handle : -1;
}

/* FUN_8c090010 -- append one script instance to every live item's own linked-
 * script array:
 *
 *     for (p = DAT_8c150dec; p < DAT_8c150df0; p += 0xc)
 *         if (p[+8]) obj->linked_scripts[obj->linked_script_count++] = script;
 *
 * The DC runs this from the mode-5 gameplay-entry sequence (FUN_8c095274),
 * after the level's own top-level script has self-registered through API[163].
 * Every placed item in a level therefore shares one interaction script -- the
 * level's own -- rather than each having its own; that was established in the
 * 2026-07-17 pickup investigation, which then could not build this because
 * items did not spawn at all. They do now.
 *
 * Returns the number of items linked. */
/* (1046) FUN_8c0558a0 -- append the level script to every door's linked-
 * script list (obj+0x18c[obj+0x1e0++] = script), called from FUN_8c095274
 * at 0x8c0953b8 with G_8c151dec, next to the item and DYNO linkers.  It
 * stamps no state machine: FUN_8c055084 already set the door's 0x37.  Only
 * with it does the use gesture (obj+0x1e0 != 0, 0x8c09deb6) see a door. */
/* HH_DOOR_SWEEP_TEST=1: every swing door is set to its slide END once
 * with +value and once with -value, and the edges of its COLS hull are
 * tested against the static collision.  The right sign should leave the
 * leaf free; a hinge next to a cross wall decides it.  Restored after. */
static void door_sweep_test(void)
{
    ObjectManager *mgr = objman_get_global();
    int tot[2] = { 0, 0 };
    for (int i = 0; i < g_door_count; i++) {
        AgdDoorRecord *rec = &g_door_records[i];
        if (rec->klass != 0 || !door_handle_still_valid(rec)) continue;
        GameObject *obj = mgr->slots[rec->handle];
        const AOBModel *md = obj->aob_model;
        if (!md || md->hull_nverts < 2) continue;
        float keep_pos[3], keep_rot[3], keep_val = rec->value;
        memcpy(keep_pos, obj->pos, sizeof keep_pos); memcpy(keep_rot, obj->rot, sizeof keep_rot);
        int hits[3];   /* +end, -end, closed (the frame noise) */
        for (int sgn = 0; sgn < 3; sgn++) {
            rec->value = sgn == 2 ? (float)rec->slide[0] : (sgn ? -1.0f : 1.0f) * (float)rec->slide[1];
            door_step(rec);
            hits[sgn] = 0;
            /* all edges at the hull's mid height: floor and lintel do not count */
            float ylo = 1e9f, yhi = -1e9f;
            for (int v = 0; v < md->hull_nverts; v++) {
                float w[3]; obj_local_to_world(obj, md->hull_verts[v], w);
                if (w[1] < ylo) ylo = w[1];
                if (w[1] > yhi) yhi = w[1];
            }
            float ymid = 0.5f * (ylo + yhi);
            if (getenv("HH_DOOR_SWEEP_BOX")) {
                float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
                for (int v = 0; v < md->hull_nverts; v++) {
                    float w[3]; obj_local_to_world(obj, md->hull_verts[v], w);
                    for (int j = 0; j < 3; j++) { if (w[j] < lo[j]) lo[j] = w[j]; if (w[j] > hi[j]) hi[j] = w[j]; }
                }
                fprintf(stderr, "[agd]   Tuer %u Wert %.0f (a %d): Huelle x %.0f..%.0f z %.0f..%.0f, Objekt (%.0f, %.0f) T0 (%.0f, %.0f)\n",
                        rec->id, rec->value, rec->angle, lo[0], hi[0], lo[2], hi[2], obj->pos[0], obj->pos[2], rec->pos[0], rec->pos[2]);
            }
            for (int h = 0; h < md->hull_count; h++)
                for (int k = 0; k < md->hulls[h].ntri; k++) {
                    const uint16_t *tr = md->hull_tris[md->hulls[h].tri0 + k];
                    for (int e = 0; e < 3; e++) {
                        int va = tr[e], vb = tr[(e + 1) % 3];
                        if (va >= md->hulls[h].nvert || vb >= md->hulls[h].nvert) continue;
                        float wa[3], wb[3];
                        obj_hull_point_world(obj, h, md->hull_verts[md->hulls[h].vert0 + va], wa);   /* (1111) */
                        obj_hull_point_world(obj, h, md->hull_verts[md->hulls[h].vert0 + vb], wb);
                        /* shrink 10 % at both ends: the hinge edge touches its frame */
                        float a[3], b[3];
                        for (int j = 0; j < 3; j++) { a[j] = wa[j] + 0.1f * (wb[j] - wa[j]);
                                                      b[j] = wb[j] - 0.1f * (wb[j] - wa[j]); }
                        a[1] = b[1] = ymid;
                        ActHit ah;
                        if (asb_collision_query_segment(a, b, &ah)) hits[sgn]++;
                    }
                }
        }
        rec->value = keep_val;
        memcpy(obj->pos, keep_pos, sizeof keep_pos); memcpy(obj->rot, keep_rot, sizeof keep_rot);
        tot[0] += hits[0]; tot[1] += hits[1];
        fprintf(stderr, "[agd] Schwenktest Tuer %u '%s' Achse %d a %d Gier0 %.0f, %d..%d Grad: zu %d Kanten in Waenden, Port %d, gespiegelt %d\n",
                rec->id, rec->name, agd_door_axis((int)rec->id), rec->angle, keep_rot[1] * 57.29578f,
                rec->slide[0], rec->slide[1], hits[2], hits[0], hits[1]);
    }
    fprintf(stderr, "[agd] Schwenktest Summe: Port %d, gespiegelt %d\n", tot[0], tot[1]);
}

int agd_door_link_script(int script_slot)
{
    {   static int done_for = -1;
        if (getenv("HH_DOOR_SWEEP_TEST") && done_for != g_door_count) { done_for = g_door_count; door_sweep_test(); } }
    if (script_slot < 0) return 0;
    ObjectManager *mgr = objman_get_global();
    int linked = 0;
    for (int i = 0; i < g_door_count; i++) {
        AgdDoorRecord *rec = &g_door_records[i];
        if (getenv("HH_DOOR_LINK_TRACE"))
            fprintf(stderr, "[agd] Tuer %u Slot %d '%s' gueltig %d Klasse %u Schub %d..%d Winkel %d Wert %.1f\n",
                    rec->id, rec->handle, rec->name, door_handle_still_valid(rec), rec->klass,
                    rec->slide[0], rec->slide[1], rec->angle, rec->value);
        if (!door_handle_still_valid(rec)) continue;
        GameObject *obj = mgr->slots[rec->handle];
        int already = 0;
        for (int k = 0; k < obj->linked_script_count; k++)
            if (obj->linked_scripts[k] == script_slot) { already = 1; break; }
        if (already || obj->linked_script_count >= 5) continue;
        obj->linked_scripts[obj->linked_script_count++] = script_slot;
        linked++;
    }
    return linked;
}

int agd_item_link_script(int script_slot)
{
    if (script_slot < 0) return 0;
    ObjectManager *mgr = objman_get_global();
    int linked = 0;

    for (int i = 0; i < g_item_count; i++) {
        AgdItemRecord *rec = &g_item_records[i];
        if (!item_handle_still_valid(rec)) continue;
        GameObject *obj = mgr->slots[rec->handle];

        /* Idempotent: the DC calls this once per gameplay entry, this port has
         * no equally sharp "entered gameplay" edge, so the caller may retry. */
        int already = 0;
        for (int k = 0; k < obj->linked_script_count; k++)
            if (obj->linked_scripts[k] == script_slot) { already = 1; break; }
        if (already) continue;

        if (obj->linked_script_count >= 5) continue;
        obj->linked_scripts[obj->linked_script_count++] = script_slot;
        obj->state_machine = 0x35;      /* what link_script stamps, as in the DYNO loop */
        linked++;
    }
    return linked;
}
