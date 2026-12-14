// .APT — ActionPoint resource loader. See apt_loader.h and
// docs/formats.md's "APT" section for the confirmed byte layout.

#include "apt_loader.h"
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static int read_i32(const uint8_t *data, int *offset, int total, int32_t *out)
{
    if (*offset + 4 > total) return 0;
    int32_t v;
    memcpy(&v, data + *offset, 4);
    *offset += 4;
    *out = v;
    return 1;
}

void apt_free(AptFile *file)
{
    if (!file) return;
    free(file->entries);
    if (file->zones) {
        for (int i = 0; i < file->zone_count; i++) free(file->zones[i].indices);
        free(file->zones);
    }
    memset(file, 0, sizeof(*file));
}

int apt_load(AptFile *file, const uint8_t *data, size_t size)
{
    memset(file, 0, sizeof(*file));
    if (size > (size_t)0x7fffffff) return 0;
    int total = (int)size;
    int offset = 0;
    int32_t v;

    if (!read_i32(data, &offset, total, &v) || v != 0x29a) return 0;
    if (!read_i32(data, &offset, total, &v)) return 0;
    file->reserved_count = v;
    int32_t entry_count;
    if (!read_i32(data, &offset, total, &entry_count) || entry_count < 0) return 0;

    file->entries = entry_count ? calloc((size_t)entry_count, sizeof(AptEntry)) : NULL;
    if (entry_count && !file->entries) { apt_free(file); return 0; }
    file->entry_count = entry_count;

    for (int i = 0; i < entry_count; i++) {
        int32_t raw[6];
        for (int j = 0; j < 6; j++) {
            if (!read_i32(data, &offset, total, &raw[j])) { apt_free(file); return 0; }
        }
        int32_t type_id;
        if (!read_i32(data, &offset, total, &type_id)) { apt_free(file); return 0; }
        AptEntry *e = &file->entries[i];
        e->pos[0] = (float)raw[0]; e->pos[1] = (float)raw[1]; e->pos[2] = (float)raw[2];
        e->dir[0] = (float)raw[3]; e->dir[1] = (float)raw[4]; e->dir[2] = (float)raw[5];
        e->type_id = type_id;
    }

    if (!read_i32(data, &offset, total, &v)) { apt_free(file); return 0; } /* reserved_count2, unused */
    int32_t zone_count;
    if (!read_i32(data, &offset, total, &zone_count) || zone_count < 0) { apt_free(file); return 0; }

    file->zones = zone_count ? calloc((size_t)zone_count, sizeof(AptZoneList)) : NULL;
    if (zone_count && !file->zones) { apt_free(file); return 0; }
    file->zone_count = zone_count;

    for (int i = 0; i < zone_count; i++) {
        int32_t n;
        if (!read_i32(data, &offset, total, &n) || n < 0) { apt_free(file); return 0; }
        AptZoneList *z = &file->zones[i];
        z->indices = n ? calloc((size_t)n, sizeof(int)) : NULL;
        if (n && !z->indices) { apt_free(file); return 0; }
        z->count = n;
        for (int j = 0; j < n; j++) {
            int32_t idx;
            if (!read_i32(data, &offset, total, &idx)) { apt_free(file); return 0; }
            z->indices[j] = idx;
        }
    }

    return 1;
}

int apt_load_file(AptFile *file, const char *path)
{
    FILE *f = hh_fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0) { fclose(f); return 0; }

    uint8_t *buf = malloc((size_t)size);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);

    int ok = (got == (size_t)size) && apt_load(file, buf, got);
    free(buf);
    return ok;
}
