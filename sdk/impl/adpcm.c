#include "adpcm.h"
#include <stdint.h>

#define CLAMP(x, lo, hi) (((x) > (hi)) ? (hi) : (((x) < (lo)) ? (lo) : (x)))

static const int16_t step_table[8] = {
    230, 230, 230, 230, 307, 409, 512, 614
};

static inline int16_t aica_step(uint8_t step_val, int16_t *history, int16_t *step_size)
{
    int sign = step_val & 8;
    int delta = step_val & 7;
    int diff = ((1 + (delta << 1)) * *step_size) >> 3;
    diff = CLAMP(diff, 0, 32767);
    int newval = *history;
    if (sign)
        newval -= diff;
    else
        newval += diff;
    int nstep = (step_table[delta] * *step_size) >> 8;
    *step_size = CLAMP(nstep, 127, 24576);
    *history = CLAMP(newval, -32768, 32767);
    return *history;
}

int adpcm_decode(const uint8_t *adpcm_data, int adpcm_size,
                 int16_t *pcm_out, int max_samples)
{
    if (!adpcm_data || adpcm_size < 1 || !pcm_out) return -1;

    int written = 0;
    int16_t history = 0;
    int16_t step_size = 127;
    int byte_idx = 0;
    int nibble = 0;

    while (written < max_samples && byte_idx < adpcm_size) {
        uint8_t byte = adpcm_data[byte_idx];
        uint8_t step_val;

        if (nibble == 0) {
            step_val = byte & 0x0F;
        } else {
            step_val = (byte >> 4) & 0x0F;
            byte_idx++;
        }
        nibble ^= 1;

        history = (int16_t)((int32_t)history * 254 / 256);
        pcm_out[written++] = aica_step(step_val, &history, &step_size);
    }

    return written;
}
