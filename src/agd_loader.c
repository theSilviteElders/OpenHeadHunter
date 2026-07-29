// .AGD — GameData container loader. See agd_loader.h and docs/formats.md's
// "AGD" section for the confirmed byte layout and discovery/verification
// writeup.

#include "agd_loader.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "camera.h"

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

        if (strcmp(p->name, SEARCH_POINTS_NAME) == 0) {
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
