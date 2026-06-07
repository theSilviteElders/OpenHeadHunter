#include "ahf_archive.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <strings.h>

#define TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

static int has_suffix(const char *path, const char *suffix)
{
    int plen = strlen(path);
    int slen = strlen(suffix);
    if (plen < slen) return 0;
    return strcasecmp(path + plen - slen, suffix) == 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <path.ahf>\n", argv[0]);
        return 1;
    }

    ahf_archive_t *a = ahf_open(argv[1]);
    if (!a) return 1;

    int count = ahf_entry_count(a);
    printf("Total entries: %d\n\n", count);

    for (int i = 0; i < count; i++) {
        ahf_entry_t *e = ahf_entry_by_index(a, i);
        if (!e || !e->data) continue;

        if (!has_suffix(e->path, ".AOB")) {
            printf("[%4d] %-60s  (%.4s)  SKIP (not .AOB)\n",
                   i, e->path, (const char *)e->data);
            continue;
        }

        const uint8_t *data = e->data;
        int file_size = e->stored_size;
        int offset = 0;
        int surf_cnt = -1;
        uint8_t first_desc[16];
        int have_desc = 0;

        // Scan for VERS, SURF
        while (offset + 4 <= file_size) {
            uint32_t tag;
            memcpy(&tag, data + offset, 4);
            offset += 4;

            if (tag == TAG('V','E','R','S') && offset + 4 <= file_size) {
                uint32_t ver;
                memcpy(&ver, data + offset, 4);
                offset += 4;
                printf("[%4d] %-60s  VERS=%u", i, e->path, ver);
            } else if (tag == TAG('S','U','R','F') && offset + 2 <= file_size) {
                uint16_t cnt;
                memcpy(&cnt, data + offset, 2);
                offset += 2;
                surf_cnt = cnt;
                if (cnt > 0 && offset + 12 <= file_size) {
                    memcpy(first_desc, data + offset, 12);
                    have_desc = 1;
                }
                goto done_entry;
            } else if (tag == TAG('R','A','D','I')) {
                offset += 4;
            } else if (tag == TAG('N','A','M','E')) {
                if (offset + 2 > file_size) break;
                uint16_t len;
                memcpy(&len, data + offset, 2);
                offset += 2 + len;
            } else if (tag == TAG('2','D','O','B')) {
                offset += 4;
            } else if (tag == TAG('A','L','P','A')) {
                offset += 1;
            } else if (tag == TAG('T','R','E','E')) {
                offset += 8;
            } else if (tag == TAG('3','D','T','M')) {
                offset += 48;
            } else {
                // Unknown tag, advance by 1 to not get stuck
                break;
            }
        }

done_entry:
        if (!have_desc) {
            printf("[%4d] %-60s  no SURF found\n", i, e->path);
        } else {
            printf("  SURF count=%d  first_desc=", surf_cnt);
            for (int b = 0; b < 12; b++)
                printf("%02x", first_desc[b]);
            printf("\n");
        }
    }

    ahf_close(a);
    return 0;
}
