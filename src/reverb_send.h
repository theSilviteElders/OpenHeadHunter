/* reverb_send.h -- (1990) the reverb bus of the 3D sound (OpenAL EFX). */
#ifndef HH_REVERB_SEND_H
#define HH_REVERB_SEND_H
void  reverb_init(const float *ir, int frames);  /* current context; IR stereo 44100 Hz */
void  reverb_shutdown(void);
int   reverb_ready(void);
/* 0x8c14882c: AICA send level 0..15, 3 dB a step.  Returns 1 if it changed. */
int   reverb_set_level(int level);
int   reverb_level(void);
/* feed this source into the bus (1) or keep it dry (0); makeup = the part of its
 * AL_GAIN that only corrects OpenAL's pan law and must not reach the bus */
void  reverb_attach(unsigned src, int on, float makeup);
#endif
