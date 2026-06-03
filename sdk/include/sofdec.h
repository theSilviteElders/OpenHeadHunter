#ifndef HH_SOFDEC_H
#define HH_SOFDEC_H

#include <stdint.h>

// --- ADX decoder ---
void *ADXB_Create(void);
void  ADXAMP_Destroy(void *b);
int   ADXB_DecodeHeaderAdx(void *b, const uint8_t *data, int size);
int   ADXB_DecodeHeaderSpsd(void *b, const uint8_t *data, int size);
int   ADXB_EntryData(void *b, const uint8_t *data, int size);
int   ADXB_ExecHndl(void *b, int16_t *out, int samples);
int   ADXB_ExecOneAuUlaw(void *b, int16_t *out);
int   ADXB_EndDecode(void *b);
int   ADXB_GetOutBps(void *b);
int   ADXB_CheckAiff(const uint8_t *hdr);
int   ADXB_CheckAu(const uint8_t *hdr);
int   ADXB_CheckWav(const uint8_t *hdr);
void  ADXB_Reset(void *b);

void  ADXCRS_Lock(void);
int   ADX_GetCoefficient(int idx);
int   ADX_ScanInfoCode(const uint8_t *data);
int   ADX_DecodeFooter(const uint8_t *data, int size);

// --- ADXPD ---
void *ADXPD_Create(void);
int   ADXPD_ExecHndl(void *pd, int16_t *out, int samples);

// --- ADXF (file system) ---
void  ADXF_Init(void);
void  ADXF_InitCache_P2_(void);
int   ADXF_GetNumReqSct(void);
int   adxf_ChkPrmGfr(int cmd);
int   adxf_ChkPrmPt(int cmd);
void  adxf_CloseSjStm(void);
void  adxf_purge_all(void);

// --- ADXSJD ---
void  ADXSJD_Destroy(void *sj);
void  adxsjd_clear(void);
void  ADXSJD_ExecServer(void);

// --- ADXSTM (stream) ---
void  ADXSTM_Close(int ch);
void  ADXSTM_ExecServer(void);
int   ADXSTM_GetCurOfst(int ch);
void  ADXSTM_SetEos(int ch);
int   ADXSTM_Start(int ch, int mode);
void  ADXSTM_Stop(int ch);
int   ADXSTMF_Create(const char *path);

// --- ADXT (track) ---
void  ADXT_ExecServer(void);
int   ADXT_GetTime(int track);
int   ADXT_GetTimeReal(int track);
void  ADXT_Init(void);
void  adxt_set_outpan(int pan);
int   adxt_start_stm(int track, int ch);
int   adxt_stat_decend(int track);
int   adxt_stat_playing(int track);
int   adxt_stat_prep(int track);

#endif
