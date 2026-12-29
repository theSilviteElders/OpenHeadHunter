#ifndef HH_AUDIO64_H
#define HH_AUDIO64_H

#include <stdint.h>

// --- File system ---
int  a64FileInit(void);
int  a64FileOpen(const char *name, int mode);
int  a64FileRead(int fd, void *buf, int size);

// --- CD audio ---
void acCdSetPan(int pan);
/* (1163) The DC library call FUN_8c02e0c8 makes for the options page's AUDIO
 * row: 0 = stereo, 1 = mono.  Mono folds L and R together at the end of the
 * mix (audio64, FMV); hh_audio_mono() reports it for the other outputs. */
void acSystemSetStereoOrMono(int mono);
int  hh_audio_mono(void);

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
int16_t *audio64_decode_adp(const char *ahf_path, int *out_samples, int *out_rate);   /* (2010) */

/* (449) Dieselbe Dekodierung aus einer DATEI statt aus dem Archiv, samt
 * Abtastrate aus dem Kopf. Die Cutscene-Tonrufe liegen lose unter
 * `STREAMS/` (44100 Hz), die Archivklaenge bei 22050. */
int16_t *audio64_decode_adp_file(const char *fs_path, int *out_samples, int *out_rate,
                                 int *out_channels);

/* --- Musikquelle (Porterweiterung) ---
 *
 * Die Musik kommt nicht aus einem der 16 Klangkanaele: sie ist stereo, sie
 * laeuft ueber Minuten, und sie wird stroemend dekodiert statt am Stueck
 * geladen (siehe adx.h -- ein Titel waere sonst bis zu 51 MB PCM). Darum ein
 * eigener Abgriff: der Mischer ruft `pull` einmal je Rueckruf und addiert das
 * Ergebnis. `pull` liefert verschraenkte Stereorahmen und gibt zurueck, wie
 * viele es wirklich waren.
 *
 * WICHTIG: `pull` laeuft im SDL-Audiofaden. Wer den Titel wechselt, muss
 * `a64SetMusicSource` benutzen -- das sperrt das Geraet. */
typedef long (*A64MusicPull)(int16_t *out, long frames);
void a64SetMusicSource(A64MusicPull pull);
/* (1764) second stream, mixed at its own level (the alert music: its slots
 * have levels of their own and must not follow the level music's fade). */
void a64SetAlertSource(A64MusicPull pull);
void a64SetMusicVolume(int vol255);
int  a64GetMusicVolume(void);
/* Wie viele Rahmen der Mischer seit dem Start aus der Musikquelle gezogen
 * hat -- der einzige Messwert, der "verdrahtet" von "laeuft wirklich"
 * unterscheidet. */
unsigned long a64MusicFramesPulled(void);
/* Die Rate, mit der das Geraet wirklich geoeffnet wurde. Das Geraet wird mit
 * SDL_AUDIO_ALLOW_ANY_CHANGE geoeffnet, kann also von den gewuenschten 44100
 * abweichen -- und dieser Port rechnet nicht um. */
int  a64GetDeviceRate(void);

#endif
