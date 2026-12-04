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

/* (464) Zweikanalige AICA-ADPCM-Stroeme.
 *
 * Verschraenkung: **ein Byte je Kanal, abwechselnd** -- Byte 0 traegt zwei
 * Abtastwerte fuer links, Byte 1 zwei fuer rechts, Byte 2 wieder links.
 * Jeder Kanal fuehrt seinen eigenen Praediktor.
 *
 * Nicht geraten, sondern gemessen. Die vier denkbaren Koernungen wurden auf
 * `STREAMS/SCENE32_RL.ADP` gegeneinander gehalten und die Kanaele nach dem
 * Entschraenken korreliert -- Sprache ist nahezu monaural, also muessen die
 * beiden Kanaele der richtigen Aufteilung stark korrelieren:
 *
 *     je Nibble    +0,100      je 2 Byte   +0,016
 *     je Byte      +0,999      je 4 Byte   -0,029
 *
 * Gegenprobe an `SCENE104_RL.ADP`: +0,981 fuer dieselbe Koernung, alle
 * anderen um null. Und die Laenge stimmt danach: 2 932 928 Abtastwerte je
 * Kanal = 66,5 s bei 44100 Hz, gegen 66 s Untertitelspur und ein Dauerfeld
 * von 67 (siehe todo (462)/(463)).
 *
 * Die kurzen Oberflaechenklaenge (`ENCRIPTIONCODE*`) entscheiden nichts --
 * ihre Kanaele korrelieren unter KEINER Koernung, weil sie echt verschiedenen
 * Inhalt tragen. Ihre Kanalpegel sind unter dieser Aufteilung aber
 * ausgewogen (RMS 1504 gegen 1808), also passt sie auch dort.
 *
 * `pcm_out` bekommt verschraenkte Rahmen (L,R,L,R ...), wie OpenAL sie will.
 * `max_samples` zaehlt EINZELWERTE, nicht Rahmen. */
int adpcm_decode_stereo(const uint8_t *adpcm_data, int adpcm_size,
                        int16_t *pcm_out, int max_samples)
{
    if (!adpcm_data || adpcm_size < 2 || !pcm_out) return -1;

    int16_t history[2] = { 0, 0 };
    int16_t step_size[2] = { 127, 127 };
    int written = 0, byte_idx = 0;

    while (byte_idx + 1 < adpcm_size && written + 4 <= max_samples) {
        int16_t frame[2][2];
        for (int c = 0; c < 2; c++) {
            uint8_t byte = adpcm_data[byte_idx++];
            for (int k = 0; k < 2; k++) {
                uint8_t step_val = (k == 0) ? (byte & 0x0F) : ((byte >> 4) & 0x0F);
                history[c] = (int16_t)((int32_t)history[c] * 254 / 256);
                frame[c][k] = aica_step(step_val, &history[c], &step_size[c]);
            }
        }
        for (int k = 0; k < 2; k++) {            /* L,R je Abtastwert */
            pcm_out[written++] = frame[0][k];
            pcm_out[written++] = frame[1][k];
        }
    }
    return written;
}
