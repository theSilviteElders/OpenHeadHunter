#include "ahf_archive.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static ahf_archive_t *g_active_ahf = NULL;

ahf_archive_t *ahf_open(const char *filepath)
{
    FILE *f = fopen(filepath, "rb");
    if (!f) {
        fprintf(stderr, "[ahf] Cannot open %s\n", filepath);
        return NULL;
    }

    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    fseek(f, 0, SEEK_SET);

    uint8_t *raw = malloc(file_size);
    if (!raw) { fclose(f); return NULL; }
    fread(raw, 1, file_size, f);
    fclose(f);

    // Validate magic
    if (raw[0] != 'A' || raw[1] != 'H' || raw[2] != 'F' || raw[3] != 'F') {
        fprintf(stderr, "[ahf] Bad magic in %s\n", filepath);
        free(raw);
        return NULL;
    }

    uint32_t version, entry_count, names_size;
    memcpy(&version, raw + 4, 4);
    memcpy(&entry_count, raw + 8, 4);
    memcpy(&names_size, raw + 12, 4);

    // Name table starts at offset 16
    // Each entry: data_offset(4) + stored_size(4) + padding(4, always 0) + path(null-terminated, padded to 4)
    ahf_entry_t *entries = calloc(entry_count, sizeof(ahf_entry_t));
    if (!entries) { free(raw); return NULL; }

    uint32_t off = 16;
    for (uint32_t i = 0; i < entry_count; i++) {
        if (off + 12 > file_size) break;

        memcpy(&entries[i].offset, raw + off, 4);
        memcpy(&entries[i].stored_size, raw + off + 4, 4);
        entries[i].original_size = 0; // +8 is padding, always 0 on disk

        // Path always starts at off+12 (after 12-byte entry header)
        uint32_t path_start = off + 12;
        uint32_t path_end = path_start;
        while (path_end < file_size && raw[path_end] != 0)
            path_end++;

        int path_len = path_end - path_start;
        entries[i].path = malloc(path_len + 1);
        memcpy(entries[i].path, raw + path_start, path_len);
        entries[i].path[path_len] = '\0';

        // Verify data validity
        if (entries[i].offset + entries[i].stored_size <= file_size) {
            entries[i].data = raw + entries[i].offset;
            entries[i].loaded = 1;
        }

        // Calculate entry size (padded to 4-byte boundary)
        int entry_len = (path_end + 1 - off + 3) & ~3;
        off += entry_len;
    }

    ahf_archive_t *a = malloc(sizeof(ahf_archive_t));
    a->filepath = strdup(filepath);
    a->entry_count = entry_count;
    a->entries = entries;
    a->raw_data = raw;
    return a;
}

int ahf_entry_count(ahf_archive_t *a)
{
    return a ? a->entry_count : 0;
}

ahf_entry_t *ahf_entry_by_index(ahf_archive_t *a, int idx)
{
    if (!a || idx < 0 || idx >= a->entry_count)
        return NULL;
    return &a->entries[idx];
}

ahf_entry_t *ahf_find(ahf_archive_t *a, const char *path)
{
    if (!a || !path) return NULL;

    // Try exact match first
    for (int i = 0; i < a->entry_count; i++) {
        if (strcmp(a->entries[i].path, path) == 0)
            return &a->entries[i];
    }

    // Try case-insensitive match
    for (int i = 0; i < a->entry_count; i++) {
        // Compare path suffixes (ignore HEADHUNTER\ prefix)
        const char *apath = a->entries[i].path;
        const char *bslash = strrchr(apath, '\\');
        if (bslash) apath = bslash + 1;

        const char *pslash = strrchr(path, '\\');
        if (pslash) path = pslash + 1;

        if (strcasecmp(apath, path) == 0)
            return &a->entries[i];
    }

    return NULL;
}

void ahf_close(ahf_archive_t *a)
{
    if (!a) return;
    for (int i = 0; i < a->entry_count; i++)
        free(a->entries[i].path);
    free(a->entries);
    free(a->filepath);
    free(a->raw_data);
    free(a);
}

ahf_archive_t *ahf_load(const char *filepath)
{
    if (g_active_ahf) {
        ahf_close(g_active_ahf);
        g_active_ahf = NULL;
    }
    g_active_ahf = ahf_open(filepath);
    return g_active_ahf;
}

ahf_entry_t *ahf_find_entry(const char *path)
{
    if (!g_active_ahf) return NULL;
    return ahf_find(g_active_ahf, path);
}
