/* aica_reverb.h -- (1990) the game's reverb: the AICA DSP program of
 * REVERB\HHREV.FPB as an impulse response. */
#ifndef HH_AICA_REVERB_H
#define HH_AICA_REVERB_H
/* Runs the program (0xc00 bytes DSP register image, 32 bytes output mixer)
 * on a unit impulse.  Returns the frames written to out[] (stereo, 44100 Hz),
 * cut 60 dB below the total energy. */
int aica_reverb_impulse(const unsigned char *prog, const unsigned char *mix, int rbl, float *out, int max_frames);
/* reads the two banks from the installation; NULL if they are missing.  free() it. */
float *aica_reverb_load(int *frames);
#endif
