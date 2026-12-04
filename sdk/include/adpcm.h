#ifndef HH_ADPCM_H
#define HH_ADPCM_H

#include <stdint.h>

// Dreamcast AICA ADPCM decoder
// Input: 4-bit signed ADPCM samples packed 2-per-byte (lower nibble first)
// Output: 16-bit signed PCM

// Decode AICA ADPCM data to 16-bit PCM.
// Returns number of PCM samples written, or <0 on error.
// Each input byte produces up to 2 output samples.
int adpcm_decode(const uint8_t *adpcm_data, int adpcm_size,
                 int16_t *pcm_out, int max_samples);

/* (464) Zweikanalig: ein Byte je Kanal, abwechselnd, zwei Praediktoren.
 * Die Koernung ist gemessen, nicht geraten -- Begruendung in adpcm.c.
 * Liefert verschraenkte Rahmen (L,R,L,R ...); `max_samples` zaehlt
 * Einzelwerte. */
int adpcm_decode_stereo(const uint8_t *adpcm_data, int adpcm_size,
                        int16_t *pcm_out, int max_samples);

#endif
