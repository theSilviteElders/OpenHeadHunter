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
    int node_depth = 0;

    // Scan byte-by-byte for SURF, NAME, TREE, 3DTM tags to see ordering
    printf("Parsing tags in JACK.AOB:\n\n");
    for (int off = 0; off < sz - 8; off++) {
        uint32_t tag;
        memcpy(&tag, d + off, 4);
        char name[5] = {(char)(tag&0xff),(char)((tag>>8)&0xff),
                        (char)((tag>>16)&0xff),(char)((tag>>24)&0xff),0};

        if (tag == TAG('S','U','R','F')) {
            uint16_t cnt;
            memcpy(&cnt, d + off + 4, 2);
            printf("  SURF cnt=%d at off=0x%x\n", cnt, off);
        } else if (tag == TAG('N','A','M','E')) {
            uint16_t len;
            memcpy(&len, d + off + 4, 2);
            char buf[64] = {0};
            int cplen = len < 63 ? len : 63;
            memcpy(buf, d + off + 6, cplen);
            printf("  NAME '%s' at off=0x%x", buf, off);
            printf("  (after SURF? %s)\n", off > 0 ? "yes" : "no");
        } else if (tag == TAG('T','R','E','E')) {
            printf("  TREE (depth++→%d) at off=0x%x\n", node_depth + 1, off);
            node_depth++;
            off += 8 - 1; // skip data
        } else if (tag == TAG('3','D','T','M')) {
            off += 48 - 1; // skip data
        } else if (tag == TAG('3','D','N','D')) {
            printf("  3DND (depth--→%d) at off=0x%x\n", node_depth - 1, off);
            node_depth--;
        } else if (tag == TAG('2','D','N','D')) {
            printf("  2DND (pop) at off=0x%x\n", off);
        } else if (tag == TAG('E','E','O','F') || tag == TAG('D','A','T','A')) {
            break;
        }
    }

    ahf_close(a);
    return 0;
}
