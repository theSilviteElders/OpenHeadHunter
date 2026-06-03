#include "audio64.h"
#include <stdio.h>

int  a64FileInit(void) { fprintf(stderr, "[audio64] a64FileInit\n"); return 0; }
int  a64FileOpen(const char *n, int m) { (void)n; (void)m; return -1; }
int  a64FileRead(int fd, void *b, int s) { (void)fd; (void)b; (void)s; return 0; }
void acCdSetPan(int p) { (void)p; }
int  acDigiClose(int ch) { (void)ch; return 0; }
void acDigiMultiSetMask(int m) { (void)m; }
int  acDigiRequestEvent(int ch, int e) { (void)ch; (void)e; return 0; }
void acDigiSetLoopPoints(int ch, int s, int e) { (void)ch; (void)s; (void)e; }
void acDigiSetPan(int ch, int p) { (void)ch; (void)p; }
int  acMidiRequestEvent(int ch, int e) { (void)ch; (void)e; return 0; }
void acMidiStop(int ch) { (void)ch; }
void acDspInstallOutputMixer(void *m) { (void)m; }
void acG2ClearDspRegisters(void) {}
int  acG2FifoCheck(void) { return 0; }
uint32_t acG2ReadLong(int ofs) { (void)ofs; return 0; }
void acG2WriteLong(int ofs, uint32_t v) { (void)ofs; (void)v; }
void acG2SetHostCommand(uint32_t c) { (void)c; }
void acIntInstallArmInterruptHandler(void *h) { (void)h; }
void acIntInstallCallbackHandler(void *c) { (void)c; }
void acIntSetMessagingMode(int m) { (void)m; }
void acIntShutdown(void) {}
void acErrorSet(int e) { (void)e; }
int  acSystemGetDriverRevision(void) { return 0; }
int  acSystemGetFirstFreeSoundMemory(void) { return 0x80000; }
int  acSystemGetIntArray(int idx) { (void)idx; return 0; }
int  acSystemGetIntArrayLength(void) { return 0; }
int  acSystemGetIntArrayStartPtr(void) { return 0; }
void acSystemSetStereoOrMono(int m) { (void)m; }
int  amBankAssetTypeIs(int b, int t) { (void)b; (void)t; return 0; }
void amErrorSet(int e) { (void)e; }
void amIntInstallCallbackHandler(void *c) { (void)c; }
int  amSoundGetCallback(int s) { (void)s; return 0; }
int  amSoundGetPan(int s) { (void)s; return 64; }
int  amSoundGetSampleRate(int s) { (void)s; return 44100; }
int  amSoundGetVoiceChannel(int s) { (void)s; return 0; }
int  amSoundGetVolume(int s) { (void)s; return 255; }
int  amSoundIsPlaying(int s) { (void)s; return 0; }
int  amUtilAlignNumber(int n) { return n; }
int  amUtilGetAicaVolume(void) { return 255; }
int  amUtilGetLengthInFrames(int samples) { return samples / 512; }
void acOCBI(void *p) { (void)p; }
void acOCBWB(void *p) { (void)p; }
void acSetTransferMode(int m) { (void)m; }
