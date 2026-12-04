#include "sofdec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *ADXB_Create(void) { return calloc(1, 1024); }
void  ADXAMP_Destroy(void *b) { free(b); }
int   ADXB_DecodeHeaderAdx(void *b, const uint8_t *d, int sz) { (void)b; (void)d; (void)sz; return 0; }
int   ADXB_DecodeHeaderSpsd(void *b, const uint8_t *d, int sz) { (void)b; (void)d; (void)sz; return 0; }
int   ADXB_EntryData(void *b, const uint8_t *d, int sz) { (void)b; (void)d; (void)sz; return sz; }
int   ADXB_ExecHndl(void *b, int16_t *out, int s) { (void)b; memset(out, 0, s*2); return s; }
int   ADXB_ExecOneAuUlaw(void *b, int16_t *out) { (void)b; *out = 0; return 1; }
int   ADXB_EndDecode(void *b) { (void)b; return 0; }
int   ADXB_GetOutBps(void *b) { (void)b; return 16; }
int   ADXB_CheckAiff(const uint8_t *h) { (void)h; return 0; }
int   ADXB_CheckAu(const uint8_t *h) { (void)h; return 0; }
int   ADXB_CheckWav(const uint8_t *h) { (void)h; return 0; }
void  ADXB_Reset(void *b) { (void)b; }
void  ADXCRS_Lock(void) {}
int   ADX_GetCoefficient(int idx) { (void)idx; return 0; }
int   ADX_ScanInfoCode(const uint8_t *d) { (void)d; return 0; }
int   ADX_DecodeFooter(const uint8_t *d, int sz) { (void)d; (void)sz; return 0; }

void *ADXPD_Create(void) { return calloc(1, 512); }
int   ADXPD_ExecHndl(void *p, int16_t *out, int s) { (void)p; memset(out, 0, s*2); return s; }

void  ADXF_Init(void) { fprintf(stderr, "[sofdec] ADXF_Init\n"); }
void  ADXF_InitCache_P2_(void) {}
int   ADXF_GetNumReqSct(void) { return 0; }
int   adxf_ChkPrmGfr(int c) { (void)c; return 0; }
int   adxf_ChkPrmPt(int c) { (void)c; return 0; }
void  adxf_CloseSjStm(void) {}
void  adxf_purge_all(void) {}

void  ADXSJD_Destroy(void *sj) { (void)sj; }
void  adxsjd_clear(void) {}
void  ADXSJD_ExecServer(void) {}

void  ADXSTM_Close(int ch) { (void)ch; }
void  ADXSTM_ExecServer(void) {}
int   ADXSTM_GetCurOfst(int ch) { (void)ch; return 0; }
void  ADXSTM_SetEos(int ch) { (void)ch; }
int   ADXSTM_Start(int ch, int m) { (void)ch; (void)m; return 0; }
void  ADXSTM_Stop(int ch) { (void)ch; }
int   ADXSTMF_Create(const char *p) { (void)p; return 0; }
void  ADXT_ExecServer(void) {}
int   ADXT_GetTime(int t) { (void)t; return 0; }
int   ADXT_GetTimeReal(int t) { (void)t; return 0; }
void  ADXT_Init(void) { fprintf(stderr, "[sofdec] ADXT_Init\n"); }
void  adxt_set_outpan(int p) { (void)p; }
int   adxt_start_stm(int t, int c) { (void)t; (void)c; return 0; }
int   adxt_stat_decend(int t) { (void)t; return 0; }
int   adxt_stat_playing(int t) { (void)t; return 0; }
int   adxt_stat_prep(int t) { (void)t; return 0; }
