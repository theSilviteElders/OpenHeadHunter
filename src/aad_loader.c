/* aad_loader.c -- .AAD "Animation Sequence" manifest parser.
 * See aad_loader.h for the on-disk shape and its ground truth. */

#include <stdio.h>
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "aad_loader.h"

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Every tag is a bare 4CC with no length field, so the parser has to know each
 * body's own shape to find the next tag -- exactly like FUN_8c0209a8's own
 * 5-case dispatch. A tag it does not know is fatal there ("Unknown label in
 * 'Animati...'") and fatal here, rather than being skipped: silently walking
 * past an unknown tag would desynchronise the whole stream. */
static int tag_is(const uint8_t *p, size_t left, const char *t)
{
    return left >= 4 && memcmp(p, t, 4) == 0;
}

int aad_parse(AadManifest *m, const uint8_t *data, size_t size)
{
    if (!m || !data || size < 8) return 0;
    memset(m, 0, sizeof(*m));
    m->bytes_total = (int)size;

    size_t o = 0;
    if (!tag_is(data, size, "ASEQ")) {
        fprintf(stderr, "[aad] not an 'Animation Sequence' (bad magic)\n");
        return 0;
    }
    o += 4;

    while (o + 4 <= size) {
        if (tag_is(data + o, size - o, "END_")) { o += 4; break; }

        if (tag_is(data + o, size - o, "NUMA")) {
            o += 4;
            if (o + 2 > size) return 0;
            int n = rd16(data + o); o += 2;
            for (int i = 0; i < n; i++) {
                if (o + 2 > size) return 0;
                int len = rd16(data + o); o += 2;
                if (o + (size_t)len > size) return 0;
                if (i < AAD_MAX_CLIPS) {
                    int c = len < (int)sizeof(m->clip_names[0]) - 1
                          ? len : (int)sizeof(m->clip_names[0]) - 1;
                    memcpy(m->clip_names[i], data + o, (size_t)c);
                    m->clip_names[i][c] = 0;
                }
                o += (size_t)len;
            }
            m->clip_count = n < AAD_MAX_CLIPS ? n : AAD_MAX_CLIPS;

        } else if (tag_is(data + o, size - o, "STAT")) {
            o += 4;
            if (o + 2 > size) return 0;
            int n = rd16(data + o); o += 2;
            for (int i = 0; i < n; i++) {
                AadStatNode tmp;
                AadStatNode *nd = (i < AAD_MAX_CLIPS) ? &m->stat[i] : &tmp;
                memset(nd, 0, sizeof(*nd));
                if (o + 2 > size) return 0;
                nd->flags = rd16(data + o); o += 2;
                for (int half = 0; half < 2; half++) {
                    if (o + 2 > size) return 0;
                    int len = rd16(data + o); o += 2;
                    if (o + (size_t)len * 2 > size) return 0;
                    int keep = len < AAD_MAX_EDGES ? len : AAD_MAX_EDGES;
                    uint16_t *dst = half ? nd->b : nd->a;
                    for (int k = 0; k < keep; k++) dst[k] = rd16(data + o + (size_t)k * 2);
                    if (half) nd->n_b = keep; else nd->n_a = keep;
                    o += (size_t)len * 2;
                }
            }
            m->stat_count = n < AAD_MAX_CLIPS ? n : AAD_MAX_CLIPS;

        } else if (tag_is(data + o, size - o, "EVNT")) {
            o += 4;
            if (o + 2 > size) return 0;
            int n = rd16(data + o); o += 2;
            for (int i = 0; i < n; i++) {
                AadEventList tmp;
                AadEventList *ev = (i < AAD_MAX_CLIPS) ? &m->events[i] : &tmp;
                memset(ev, 0, sizeof(*ev));
                if (o + 4 > size) return 0;
                ev->clip = rd16(data + o); o += 2;
                int pairs = rd16(data + o); o += 2;
                if (o + (size_t)pairs * 4 > size) return 0;
                int keep = pairs < AAD_MAX_MARKERS ? pairs : AAD_MAX_MARKERS;
                for (int k = 0; k < keep; k++) {
                    ev->markers[k].marker_id = (int16_t)rd16(data + o + (size_t)k * 4);
                    ev->markers[k].frame     = (int16_t)rd16(data + o + (size_t)k * 4 + 2);
                }
                ev->n_markers = keep;
                o += (size_t)pairs * 4;
            }
            m->event_count = n < AAD_MAX_CLIPS ? n : AAD_MAX_CLIPS;

        } else {
            char t[5] = {0};
            memcpy(t, data + o, 4);
            fprintf(stderr, "[aad] unknown label '%s' at +0x%zx\n", t, o);
            return 0;
        }
    }

    m->bytes_consumed = (int)o;
    return 1;
}

int aad_parse_file(AadManifest *m, const char *path)
{
    FILE *f = hh_fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    int ok = aad_parse(m, buf, got);
    free(buf);
    return ok;
}

int aad_find_clip(const AadManifest *m, const char *name)
{
    if (!m || !name) return -1;
    for (int i = 0; i < m->clip_count; i++)
        if (strcasecmp(m->clip_names[i], name) == 0) return i;
    return -1;
}
