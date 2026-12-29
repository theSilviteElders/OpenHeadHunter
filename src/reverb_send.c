/* reverb_send.c -- (1990) see reverb_send.h.
 *
 * On the DC every voice has a dry level (DISDL, always 15 = full) and a send
 * level into the DSP (IMXL = 0x8c14882c = int(11 * the script's value));
 * both come after the voice's volume (TL).  Here: one auxiliary slot with
 * the program's impulse response, one send filter that carries the level. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <AL/al.h>
#include <AL/alc.h>
#include <AL/efx.h>
#include "reverb_send.h"

#ifndef AL_EFFECT_CONVOLUTION_SOFT
#define AL_EFFECT_CONVOLUTION_SOFT 0xA000      /* AL_SOFTX_convolution_effect */
#endif
#ifndef AL_FORMAT_STEREO_FLOAT32
#define AL_FORMAT_STEREO_FLOAT32 0x10011
#endif

static ALuint s_slot, s_effect, s_filter, s_ir;
static int s_level;

#define EFX(ret, name) static ret (AL_APIENTRY *p_##name)
EFX(void, alGenEffects)(ALsizei, ALuint *);
EFX(void, alDeleteEffects)(ALsizei, const ALuint *);
EFX(void, alEffecti)(ALuint, ALenum, ALint);
EFX(void, alGenFilters)(ALsizei, ALuint *);
EFX(void, alDeleteFilters)(ALsizei, const ALuint *);
EFX(void, alFilteri)(ALuint, ALenum, ALint);
EFX(void, alFilterf)(ALuint, ALenum, ALfloat);
EFX(void, alGenAuxiliaryEffectSlots)(ALsizei, ALuint *);
EFX(void, alDeleteAuxiliaryEffectSlots)(ALsizei, const ALuint *);
EFX(void, alAuxiliaryEffectSloti)(ALuint, ALenum, ALint);
EFX(void, alAuxiliaryEffectSlotf)(ALuint, ALenum, ALfloat);

int reverb_ready(void) { return s_slot != 0; }
int reverb_level(void) { return s_level; }

void reverb_init(const float *ir, int frames)
{
    if (s_slot || !ir || frames <= 0) return;
    ALCdevice *dev = alcGetContextsDevice(alcGetCurrentContext());
    if (!dev || !alcIsExtensionPresent(dev, "ALC_EXT_EFX") || !alIsExtensionPresent("AL_SOFTX_convolution_effect") ||
        !alIsExtensionPresent("AL_EXT_FLOAT32")) {
        fprintf(stderr, "[reverb] diese OpenAL-Fassung kann keine Faltung -- kein Hall\n");
        return;
    }
    int ok = 1;
#define GET(name) do { *(void **)&p_##name = alGetProcAddress(#name); ok &= p_##name != NULL; } while (0)
    GET(alGenEffects); GET(alDeleteEffects); GET(alEffecti); GET(alGenFilters); GET(alDeleteFilters); GET(alFilteri);
    GET(alFilterf); GET(alGenAuxiliaryEffectSlots); GET(alDeleteAuxiliaryEffectSlots); GET(alAuxiliaryEffectSloti); GET(alAuxiliaryEffectSlotf);
    if (!ok) return;
    alGetError();
    alGenBuffers(1, &s_ir);
    alBufferData(s_ir, AL_FORMAT_STEREO_FLOAT32, ir, frames * 8, 44100);
    p_alGenEffects(1, &s_effect);
    p_alEffecti(s_effect, AL_EFFECT_TYPE, AL_EFFECT_CONVOLUTION_SOFT);
    p_alGenFilters(1, &s_filter);
    p_alFilteri(s_filter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
    p_alGenAuxiliaryEffectSlots(1, &s_slot);
    p_alAuxiliaryEffectSloti(s_slot, AL_BUFFER, (ALint)s_ir);
    p_alAuxiliaryEffectSloti(s_slot, AL_EFFECTSLOT_EFFECT, (ALint)s_effect);
    p_alAuxiliaryEffectSloti(s_slot, AL_EFFECTSLOT_AUXILIARY_SEND_AUTO, AL_FALSE);
    ALenum e = alGetError();
    if (e != AL_NO_ERROR) {
        fprintf(stderr, "[reverb] Einrichtung fehlgeschlagen (0x%x) -- kein Hall\n", e);
        reverb_shutdown();
        return;
    }
    /* OpenAL plays a centred source at 0.6 a side and a lateral one at 1.0; the
     * AICA both at 1.0.  0.7 keeps wet : dry within 1.4 dB (centre) and 3 dB
     * (side) of the original.  A compromise, not a ROM value. */
    p_alAuxiliaryEffectSlotf(s_slot, AL_EFFECTSLOT_GAIN, 0.7f);
    int l = s_level; s_level = -1; reverb_set_level(l);
    fprintf(stderr, "[reverb] Hall des DSP-Programms: %.2f s\n", frames / 44100.0);
}

void reverb_shutdown(void)
{
    if (s_slot)   p_alDeleteAuxiliaryEffectSlots(1, &s_slot);
    if (s_effect) p_alDeleteEffects(1, &s_effect);
    if (s_filter) p_alDeleteFilters(1, &s_filter);
    if (s_ir)     alDeleteBuffers(1, &s_ir);
    s_slot = s_effect = s_filter = s_ir = 0;
}

int reverb_set_level(int level)
{
    if (level < 0) level = 0;
    if (level > 15) level = 15;
    if (level == s_level) return 0;
    s_level = level;
    if (s_filter) p_alFilterf(s_filter, AL_LOWPASS_GAIN, level ? powf(10.0f, -3.0f * (float)(15 - level) / 20.0f) : 0.0f);
    return 1;
}

void reverb_attach(unsigned src, int on)
{
    if (!s_slot) return;
    alSourcef(src, AL_ROOM_ROLLOFF_FACTOR, 1.0f);     /* the bus falls off with the distance as the voice does (TL) */
    /* the filter's values are copied at this call: again after every change */
    if (on && s_level > 0) alSource3i(src, AL_AUXILIARY_SEND_FILTER, (ALint)s_slot, 0, (ALint)s_filter);
    else                   alSource3i(src, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
}
