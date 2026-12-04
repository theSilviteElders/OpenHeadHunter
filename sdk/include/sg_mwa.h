#ifndef HH_SG_MWA_H
#define HH_SG_MWA_H

#include <stdint.h>

// --- MW allocation / stream ---
int  mwlAcAlloc(int size);
int  mwlAcCalcNumTrans(int size);
void mwlAcCopySndToWrk(void *dst, void *src);
int  mwlAcTrnsDat(int hnd, void *data, int size);
void mwAcSetPan(int ch, int pan);
void mwAcStop(int ch);

// --- RNA (room/area audio) ---
int  mwRnaAdjustBuf(int hnd);
int  mwRnaCreate(int ch, int mode);
int  mwRnaExecServer(int hnd);
void mwRnaFlush(int hnd);
int  mwRnaGetAutoSw(int hnd);
int  mwRnaGetDrctLvl(int hnd);
int  mwRnaGetFx(int hnd);
int  mwRnaGetNumRoom(int hnd);
int  mwRnaGetOutVol(int hnd);
int  mwRnaGetPitch(int hnd);
int  mwRnaGetPlaySw(int hnd);
int  mwRnaGetStat(int hnd);
int  mwRnaGetTime(int hnd);
int  mwRnaGetTransSw(int hnd);
int  mwRnaIsPause(int hnd);
void mwRnaSetBitPerSmpl(int hnd, int bps);
void mwRnaSetNumChan(int hnd, int ch);
void mwRnaSetOutPan(int hnd, int pan);
void mwRnaSetPlaySw(int hnd, int on);
void mwRnaSetSfreq(int hnd, int freq);
void mwRnaSetStartSmpl(int hnd, int smpl);
void mwRnaStop(int hnd);
void mwlRnaAddRdPos(int hnd, int pos);
void mwlRnaAddWrPos(int hnd, int pos);
void mwlRnaInsrtSlntDat(int hnd, int amt);
int  mwlRnaIsCopyEnd(int hnd);
void mwlRnaSetInitMember(int hnd);
int  mwlRnaWaitTransEnd(int hnd);

// --- Sound resources ---
int  mwSndResCreate(int type, int size);
int  mwSndResInit(int hnd);
int  SJMEM_Init(void);
int  SJRBF_Create(int size, void *buf);
int  SJRBF_Init(void);
int  SJUNI_Init(void);

#endif
