#include "ahf_archive.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <strings.h>

#define TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

static void dump_hex(const uint8_t *data, int len)
{
    for (int i = 0; i < len; i++)
        printf("%02x", data[i]);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <path.ahf>\n", argv[0]);
        return 1;
    }

    ahf_archive_t *a = ahf_open(argv[1]);
    if (!a) return 1;

    const char *target = "HEADHUNTER\\OBJECT\\JACK\\JACK.AOB";
    ahf_entry_t *e = ahf_find(a, target);
    if (!e) {
        e = ahf_find(a, "JACK.AOB");
    }
    if (!e) {
        fprintf(stderr, "JACK.AOB not found in archive\n");
        ahf_close(a);
        return 1;
    }

    printf("Found: %s  (stored=%u  uncompressed=%u  offset=0x%X)\n",
           e->path, e->stored_size, e->original_size, e->offset);

    const uint8_t *data = e->data;
    int file_size = e->stored_size;
    int offset = 0;
    int surf_count = 0;
    int bone_count = 0;
    int link_count = 0;
    int text_following = 0; // flag: next TEXT belongs to current SURF

    while (offset + 4 <= file_size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG('V','E','R','S'): {
            uint32_t ver;
            memcpy(&ver, data + offset, 4);
            printf("VERS: %u\n", ver);
            offset += 4;
            break;
        }

        case TAG('N','A','M','E'): {
            uint16_t len;
            memcpy(&len, data + offset, 2);
            offset += 2;
            printf("NAME: %.*s\n", len, data + offset);
            offset += len;
            break;
        }

        case TAG('R','A','D','I'): {
            float r;
            memcpy(&r, data + offset, 4);
            printf("RADI: %.4f\n", r);
            offset += 4;
            break;
        }

        case TAG('3','D','T','M'): {
            float m[12];
            memcpy(m, data + offset, 48);
            printf("3DTM (3x4 column-major):\n");
            printf("  [%12.6f %12.6f %12.6f]  trans=(%12.6f, %12.6f, %12.6f)\n",
                   m[0], m[4], m[8],  m[3], m[7], m[11]);
            printf("  [%12.6f %12.6f %12.6f]\n",
                   m[1], m[5], m[9]);
            printf("  [%12.6f %12.6f %12.6f]\n",
                   m[2], m[6], m[10]);
            offset += 48;
            break;
        }

        case TAG('S','U','R','F'): {
            uint16_t cnt;
            memcpy(&cnt, data + offset, 2);
            offset += 2;
            surf_count += cnt;
            printf("SURF: count=%d\n", cnt);
            for (int i = 0; i < cnt && offset + 12 <= file_size; i++) {
                printf("  [%d] ", i);
                dump_hex(data + offset, 12);
                printf("\n");
                offset += 12;
            }
            text_following = 1;
            break;
        }

        case TAG('T','E','X','T'): {
            uint16_t len;
            memcpy(&len, data + offset, 2);
            offset += 2;
            if (offset + len <= file_size) {
                printf("TEXT (cntxt=%d): %.*s\n", text_following, len, data + offset);
            }
            offset += len;
            text_following = 0;
            break;
        }

        case TAG('B','O','N','E'):
            bone_count++;
            break;

        case TAG('L','I','N','K'): {
            uint16_t cnt;
            memcpy(&cnt, data + offset, 2);
            offset += 2;
            link_count++;
            printf("LINK: count=%d\n", cnt);
            offset += cnt * 4;
            break;
        }

        case TAG('E','E','O','F'):
        case TAG('D','A','T','A'):
            goto done;

        default:
            // Skip unknown: scan forward for next known tag
            break;
        }
    }

done:
    printf("\nSummary:\n");
    printf("  SURF descriptors total: %d\n", surf_count);
    printf("  BONE tags: %d\n", bone_count);
    printf("  LINK tags: %d\n", link_count);

    ahf_close(a);
    return 0;
}
