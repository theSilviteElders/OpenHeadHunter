/* adx.c -- CRI-ADX-Dekoder. Siehe adx.h fuer den Beleg und das Kopfformat. */

#include "adx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

int adx_open(AdxStream *st, const uint8_t *data, long size)
{
    if (!st || !data || size < 0x30) return 0;
    memset(st, 0, sizeof(*st));

    if (be16(data) != 0x8000) return 0;
    long off = (long)be16(data + 2) + 4;
    if (off < 0x14 || off > size) return 0;

    /* `(c)CRI` steht unmittelbar vor den Daten. Ohne diese Marke ist es
     * kein ADX, egal wie plausibel der Rest aussieht. */
    if (off >= 6 && memcmp(data + off - 6, "(c)CRI", 6) != 0) return 0;

    int enc = data[4];
    if (enc != 3) {
        fprintf(stderr, "[adx] Kodierung %d wird nicht unterstuetzt "
                        "(nur 3 = ADX-Standard)\n", enc);
        return 0;
    }

    st->data        = data;
    st->size        = size;
    st->data_offset = off;
    st->block_size  = data[5];
    st->channels    = data[7];
    st->rate        = (int)be32(data + 8);
    st->samples     = (long)be32(data + 12);
    st->highpass    = be16(data + 16);
    st->version     = data[18];
    st->encrypted   = data[19];

    if (st->block_size <= 2 || st->channels < 1 || st->channels > 2 ||
        st->rate <= 0 || st->samples <= 0) return 0;
    if (st->encrypted) {
        fprintf(stderr, "[adx] verschluesselt (Flags %d) -- abgelehnt statt "
                        "still falsch dekodiert\n", st->encrypted);
        return 0;
    }

    if (off >= 0x2c) {
        st->loop_enabled = (int)be32(data + 0x18);
        st->loop_start   = (long)be32(data + 0x1c);
        st->loop_end     = (long)be32(data + 0x24);
    }
    if (st->loop_end <= st->loop_start || st->loop_end > st->samples) {
        st->loop_start = 0;
        st->loop_end   = st->samples;
    }

    /* Die Vorhersagekoeffizienten aus Hochpass und Rate. */
    double z = cos(2.0 * M_PI * (double)st->highpass / (double)st->rate);
    double a = M_SQRT2 - z;
    double b = M_SQRT2 - 1.0;
    double c = (a - sqrt((a + b) * (a - b))) / b;
    st->coef1 = (int32_t)(c * 2.0 * 4096.0);
    st->coef2 = (int32_t)(-(c * c) * 4096.0);

    st->cursor = 0;
    st->hist1[0] = st->hist1[1] = 0;
    st->hist2[0] = st->hist2[1] = 0;
    return 1;
}

void adx_seek(AdxStream *st, long sample)
{
    if (!st) return;
    if (sample < 0) sample = 0;
    if (sample > st->samples) sample = st->samples;
    /* Auf den Blockanfang runden -- innerhalb eines Blocks laesst sich
     * ohne die Vorgeschichte nicht einsetzen. */
    long per_block = (long)(st->block_size - 2) * 2;
    st->cursor = (sample / per_block) * per_block;
    st->hist1[0] = st->hist1[1] = 0;
    st->hist2[0] = st->hist2[1] = 0;
}

static int16_t clamp16(int32_t v)
{
    if (v >  32767) return  32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

/* Ein Block je Kanal, `per_block` Abtastwerte. `skip` verwirft die ersten
 * Werte (fuer einen Einstieg mitten im Block). */
static int decode_block(AdxStream *st, long block_index, int16_t *out,
                        long frames_wanted, long skip)
{
    int per_block = (st->block_size - 2) * 2;
    long base = st->data_offset +
                block_index * (long)st->block_size * st->channels;
    if (base + (long)st->block_size * st->channels > st->size) return 0;

    int16_t tmp[2][64];
    for (int ch = 0; ch < st->channels; ch++) {
        const uint8_t *blk = st->data + base + (long)ch * st->block_size;
        int32_t scale = (int16_t)be16(blk);
        int32_t h1 = st->hist1[ch], h2 = st->hist2[ch];
        for (int i = 0; i < per_block; i++) {
            uint8_t byte = blk[2 + (i >> 1)];
            int32_t nib = (i & 1) ? (byte & 0x0f) : (byte >> 4);
            if (nib & 0x08) nib -= 16;          /* 4 Bit vorzeichenbehaftet */
            int32_t pred = (st->coef1 * h1 + st->coef2 * h2) >> 12;
            int32_t smp  = scale * nib + pred;
            int16_t v = clamp16(smp);
            tmp[ch][i] = v;
            h2 = h1; h1 = v;                    /* geklemmt zurueckgefuehrt */
        }
        st->hist1[ch] = h1;
        st->hist2[ch] = h2;
    }

    long n = per_block - skip;
    if (n > frames_wanted) n = frames_wanted;
    if (n < 0) n = 0;
    for (long i = 0; i < n; i++) {
        int16_t l = tmp[0][skip + i];
        int16_t r = (st->channels > 1) ? tmp[1][skip + i] : l;
        out[i * 2]     = l;
        out[i * 2 + 1] = r;
    }
    return (int)n;
}

long adx_decode(AdxStream *st, int16_t *out, long frames, int loop)
{
    if (!st || !out || frames <= 0 || !st->data) return 0;
    long per_block = (long)(st->block_size - 2) * 2;
    long done = 0;

    while (done < frames) {
        long limit = (loop && st->loop_enabled) ? st->loop_end : st->samples;
        if (st->cursor >= limit) {
            if (!loop || !st->loop_enabled) break;
            adx_seek(st, st->loop_start);
            if (st->cursor >= limit) break;     /* entartete Schleife */
        }

        long block = st->cursor / per_block;
        long skip  = st->cursor - block * per_block;
        long room  = frames - done;
        long avail = limit - st->cursor;
        if (room > avail) room = avail;

        int n = decode_block(st, block, out + done * 2, room, skip);
        if (n <= 0) {
            if (!loop || !st->loop_enabled) break;
            adx_seek(st, st->loop_start);
            continue;
        }
        st->cursor += n;
        done += n;
    }
    return done;
}
