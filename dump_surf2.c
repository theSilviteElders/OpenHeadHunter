#include "ahf_archive.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

int main(int argc, char **argv)
{
    if (argc < 2) return 1;
    ahf_archive_t *a = ahf_open(argv[1]);
    if (!a) return 1;
    ahf_entry_t *e = ahf_find(a, argc > 2 ? argv[2] : "HEADHUNTER\\OBJECT\\JACK\\JACK.AOB");
    if (!e) { ahf_close(a); return 1; }

    const uint8_t *d = e->data;
    int sz = e->stored_size;

    // Scan byte-by-byte for SURF tag to avoid misaligned tag interpretation
    for (int off = 0; off < sz - 8; off++) {
        uint32_t tag;
        memcpy(&tag, d + off, 4);
        if (tag != TAG('S','U','R','F')) continue;
        off += 4;
        uint16_t cnt;
        memcpy(&cnt, d + off, 2); off += 2;
        printf("SURF cnt=%d at offset=%d (0x%x)\n", cnt, off-6, off-6);
        printf("  12-byte descriptors:\n");
        for (int i = 0; i < cnt && off + 12 <= sz; i++) {
            printf("  [%d] ", i);
            for (int b = 0; b < 12; b++) printf("%02x", d[off+b]);
            printf("  |");
            for (int b = 0; b < 12; b++) printf("%c", d[off+b]>=32&&d[off+b]<127?d[off+b]:'.');
            printf("|\n");
            uint32_t w0, w1, w2;
            memcpy(&w0, d+off, 4); memcpy(&w1, d+off+4, 4); memcpy(&w2, d+off+8, 4);
            printf("         u32[0]=0x%08x [1]=0x%08x [2]=0x%08x\n", w0, w1, w2);
            off += 12;
        }
        // Bytes immediately following SURF descriptors
        printf("  Next 100 bytes after SURF descriptors:\n   ");
        for (int b = 0; b < 100 && off + b < sz; b++) {
            if (b % 20 == 0) printf("\n   ");
            printf("%02x ", d[off+b]);
        }
        printf("\n");
        printf("  As text:\n   ");
        for (int b = 0; b < 100 && off + b < sz; b++)
            printf("%c", d[off+b]>=32&&d[off+b]<127?d[off+b]:'.');
        printf("\n");

        // Find all 4-char tags in the raw data stream after SURF
        printf("  Tags found in raw stream:\n");
        for (int scan = off; scan < sz - 4 && scan < off + 200; scan++) {
            uint32_t t;
            memcpy(&t, d + scan, 4);
            if (t == TAG('S','U','R','S') || t == TAG('S','L','E','N') ||
                t == TAG('T','E','X','T') || t == TAG('F','I','L','T') ||
                t == TAG('B','I','L','I') || t == TAG('S','U','R','E') ||
                t == TAG('E','E','O','F') || t == TAG('3','D','T','M') ||
                t == TAG('N','A','M','E') || t == TAG('P','O','I','N') ||
                t == TAG('S','I','N','D') || t == TAG('U','V','V','E') ||
                t == TAG('4','O','B','J') || t == TAG('A','R','G','B') ||
                t == TAG('C','H','L','D') || t == TAG('B','O','N','E') ||
                t == TAG('L','I','N','K') || t == TAG('T','R','E','E') ||
                t == TAG('2','D','N','D') || t == TAG('3','D','N','D') ||
                t == TAG('D','Y','N','A')) {
                char ts[5] = {(char)(t&0xff),(char)((t>>8)&0xff),
                             (char)((t>>16)&0xff),(char)((t>>24)&0xff),0};
                printf("    offset=%d: '%.4s'\n", scan, ts);
                scan += 3; // scan continues at scan+4 (loop does scan++) so +3 is enough
            }
        }
        break;
    }
    ahf_close(a);
    return 0;
}
