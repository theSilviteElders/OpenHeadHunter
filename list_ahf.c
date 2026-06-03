#include "ahf_archive.h"
#include <stdio.h>

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : "AHFDATA/HEADHUNTER.AHF";

    ahf_archive_t *a = ahf_open(path);
    if (!a) {
        fprintf(stderr, "Failed to open %s\n", path);
        return 1;
    }

    int count = ahf_entry_count(a);
    printf("Total entries: %d\n\n", count);

    for (int i = 0; i < count; i++) {
        ahf_entry_t *e = ahf_entry_by_index(a, i);
        if (!e) continue;
        printf("[%4d] %-60s  stored=%8u  uncompressed=%8u  offset=0x%08X\n",
               i, e->path, e->stored_size, e->original_size, e->offset);
    }

    ahf_close(a);
    return 0;
}
