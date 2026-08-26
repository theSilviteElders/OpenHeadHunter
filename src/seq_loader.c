/* seq_loader.c -- siehe seq_loader.h fuer das Byteformat und seine Herkunft. */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "seq_loader.h"
#include "ahf_manager.h"

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static float rd32f(const uint8_t *p)
{
    uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8)
               | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

int seq_parse(const uint8_t *data, int size, SeqSound *out)
{
    if (!data || !out || size < 4) return -1;
    memset(out, 0, sizeof(*out));

    int n = rd16(data);
    out->loop_restart = rd16(data + 2);
    int off = 4;

    if (n < 0 || n > SEQ_MAX_ENTRIES) return -1;
    out->entry_count = n;

    for (int i = 0; i < n; i++) {
        if (off + 1 > size) return -1;
        int len = data[off++];                 /* EINSCHLIESSLICH Nullbyte */
        if (len < 1 || off + len > size) return -1;

        int copy = len - 1;                    /* das Nullbyte nicht mitnehmen */
        if (copy > SEQ_MAX_NAME - 1) copy = SEQ_MAX_NAME - 1;
        memcpy(out->entries[i].sample, data + off, (size_t)copy);
        out->entries[i].sample[copy] = 0;
        off += len;

        /* ".wav" abschneiden, falls vorhanden -- der DC-Lader TRUNKIERT hier,
         * er haengt nichts an (docs/formats.md, Nachtrag 2026-07-23). */
        int sl = (int)strlen(out->entries[i].sample);
        if (sl > 4 && strcasecmp(out->entries[i].sample + sl - 4, ".wav") == 0)
            out->entries[i].sample[sl - 4] = 0;

        if (off + 10 > size) return -1;
        out->entries[i].duration    = rd16(data + off);      off += 2;
        out->entries[i].volume      = rd32f(data + off);     off += 4;
        out->entries[i].sample_loop = rd16(data + off);      off += 2;
        out->entries[i].pitch       = rd16(data + off);      off += 2;
    }
    return off;
}

int seq_load(const char *path, SeqSound *out)
{
    if (!path || !out) return 0;
    if (!game_ahf_find_entry(path)) return 0;
    int size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || size <= 0) return 0;
    return seq_parse(data, size, out) > 0;
}

float seq_total_seconds(const SeqSound *s)
{
    if (!s) return 0.0f;
    int t = 0;
    for (int i = 0; i < s->entry_count; i++) t += s->entries[i].duration;
    return (float)t / 10.0f;      /* duration ist in Zehntelsekunden */
}
