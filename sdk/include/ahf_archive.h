#ifndef HH_AHF_ARCHIVE_H
#define HH_AHF_ARCHIVE_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    char     *path;
    uint32_t  offset;
    uint32_t  stored_size;
    uint32_t  original_size;
    uint8_t  *data;
    int       loaded;
} ahf_entry_t;

typedef struct {
    char        *filepath;
    int          entry_count;
    ahf_entry_t *entries;
    uint8_t     *raw_data;
} ahf_archive_t;

ahf_archive_t *ahf_open(const char *filepath);
ahf_entry_t   *ahf_find(ahf_archive_t *a, const char *path);
int            ahf_entry_count(ahf_archive_t *a);
ahf_entry_t   *ahf_entry_by_index(ahf_archive_t *a, int idx);
void           ahf_close(ahf_archive_t *a);

// Global cache of loaded AHF archives (supports the game's single-active-archive pattern)
ahf_archive_t *ahf_load(const char *filepath);
ahf_entry_t   *ahf_find_entry(const char *path);

#endif
