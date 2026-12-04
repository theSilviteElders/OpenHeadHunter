#include "sg_mwa.h"
#include <stdio.h>

int  mwlAcAlloc(int sz) { (void)sz; return 0; }
int  mwlAcCalcNumTrans(int sz) { (void)sz; return 0; }
void mwlAcCopySndToWrk(void *d, void *s) { (void)d; (void)s; }
int  mwlAcTrnsDat(int h, void *d, int sz) { (void)h; (void)d; (void)sz; return 0; }
void mwAcSetPan(int ch, int p) { (void)ch; (void)p; }
void mwAcStop(int ch) { (void)ch; }

int  mwRnaAdjustBuf(int h) { (void)h; return 0; }
int  mwRnaCreate(int ch, int m) { (void)ch; (void)m; return 1; }
int  mwRnaExecServer(int h) { (void)h; return 0; }
void mwRnaFlush(int h) { (void)h; }
int  mwRnaGetAutoSw(int h) { (void)h; return 0; }
int  mwRnaGetDrctLvl(int h) { (void)h; return 0; }
int  mwRnaGetFx(int h) { (void)h; return 0; }
int  mwRnaGetNumRoom(int h) { (void)h; return 0; }
int  mwRnaGetOutVol(int h) { (void)h; return 255; }
int  mwRnaGetPitch(int h) { (void)h; return 44100; }
int  mwRnaGetPlaySw(int h) { (void)h; return 0; }
int  mwRnaGetStat(int h) { (void)h; return 0; }
int  mwRnaGetTime(int h) { (void)h; return 0; }
int  mwRnaGetTransSw(int h) { (void)h; return 0; }
int  mwRnaIsPause(int h) { (void)h; return 0; }
void mwRnaSetBitPerSmpl(int h, int b) { (void)h; (void)b; }
void mwRnaSetNumChan(int h, int c) { (void)h; (void)c; }
void mwRnaSetOutPan(int h, int p) { (void)h; (void)p; }
void mwRnaSetPlaySw(int h, int on) { (void)h; (void)on; }
void mwRnaSetSfreq(int h, int f) { (void)h; (void)f; }
void mwRnaSetStartSmpl(int h, int s) { (void)h; (void)s; }
void mwRnaStop(int h) { (void)h; }
void mwlRnaAddRdPos(int h, int p) { (void)h; (void)p; }
void mwlRnaAddWrPos(int h, int p) { (void)h; (void)p; }
void mwlRnaInsrtSlntDat(int h, int a) { (void)h; (void)a; }
int  mwlRnaIsCopyEnd(int h) { (void)h; return 1; }
void mwlRnaSetInitMember(int h) { (void)h; }
int  mwlRnaWaitTransEnd(int h) { (void)h; return 0; }

int  mwSndResCreate(int t, int sz) { (void)t; (void)sz; return 0; }
int  mwSndResInit(int h) { (void)h; return 0; }
int  SJMEM_Init(void) { fprintf(stderr, "[sg_mwa] SJMEM_Init\n"); return 0; }
int  SJRBF_Create(int sz, void *b) { (void)sz; (void)b; return 0; }
int  SJRBF_Init(void) { return 0; }
int  SJUNI_Init(void) { return 0; }
