#ifndef HH_AUDIO64_H
#define HH_AUDIO64_H

#include <stdint.h>

// --- File system ---
int  a64FileInit(void);
int  a64FileOpen(const char *name, int mode);
int  a64FileRead(int fd, void *buf, int size);

// --- CD audio ---
void acCdSetPan(int pan);

// --- Digital sound ---
int  acDigiClose(int ch);
void acDigiMultiSetMask(int mask);
int  acDigiRequestEvent(int ch, int event);
void acDigiSetLoopPoints(int ch, int start, int end);
void acDigiSetPan(int ch, int pan);

// --- MIDI ---
int  acMidiRequestEvent(int ch, int event);
void acMidiStop(int ch);

// --- DSP ---
void acDspInstallOutputMixer(void *mixer);
void acG2ClearDspRegisters(void);
int  acG2FifoCheck(void);
uint32_t acG2ReadLong(int offset);
void acG2WriteLong(int offset, uint32_t val);
void acG2SetHostCommand(uint32_t cmd);

// --- ARM interface ---
void acIntInstallArmInterruptHandler(void *hnd);
void acIntInstallCallbackHandler(void *cb);
void acIntSetMessagingMode(int mode);
void acIntShutdown(void);

// --- System ---
void acErrorSet(int err);
int  acSystemGetDriverRevision(void);
int  acSystemGetFirstFreeSoundMemory(void);
int  acSystemGetIntArray(int idx);
int  acSystemGetIntArrayLength(void);
int  acSystemGetIntArrayStartPtr(void);
void acSystemSetStereoOrMono(int mode);

// --- AM (sound management) ---
int  amBankAssetTypeIs(int bank, int type);
void amErrorSet(int err);
void amIntInstallCallbackHandler(void *cb);
int  amSoundGetCallback(int snd);
int  amSoundGetPan(int snd);
int  amSoundGetSampleRate(int snd);
int  amSoundGetVoiceChannel(int snd);
int  amSoundGetVolume(int snd);
int  amSoundIsPlaying(int snd);
int  amUtilAlignNumber(int n);
int  amUtilGetAicaVolume(void);
int  amUtilGetLengthInFrames(int samples);

// --- Cache ---
void acOCBI(void *ptr);
void acOCBWB(void *ptr);

// --- Transfer ---
void acSetTransferMode(int mode);

// --- Sound loading (port extension) ---
int      a64LoadSound(const char *ahf_path);

/* Decode an ADP file from the current AHF archive.
   Returns malloc'd mono int16_t PCM at 44100 Hz; caller must free().
   Returns NULL on failure. */
int16_t *audio64_decode_adp(const char *ahf_path, int *out_samples);

#endif
