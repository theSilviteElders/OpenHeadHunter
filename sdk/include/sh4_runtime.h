#ifndef HH_SH4_RUNTIME_H
#define HH_SH4_RUNTIME_H

#include <stdint.h>

// --- Memory ---
void *_memcpy(void *dst, const void *src, int n);
void *_memmove(void *dst, const void *src, int n);
int   _memcmp(const void *a, const void *b, int n);
int   _setjmp(void *env);

// --- String ---
char *_strncpy(char *dst, const char *src, int n);
int   _strncmp(const char *a, const char *b, int n);
char *_strncat(char *dst, const char *src, int n);
int   _quick_strcmp1(const char *a, const char *b);

// --- SH-4 float/int conversions ---
int   _calcint(double v);
int   _calcnpw(double v);
int   _duchek(double v);
double _in_coss(double a);
double _in_sins(double a);
int   _its(int v);
int   _lsft(int v, int n);
int   _lsfts(int v, int n);
int   _rsft(int v, int n);
int   _rsfts(int v, int n);
int   _mult(int a, int b);
int64_t _mult64(int a, int b);
double _packf(int a, int b);
double _pow10(int exp);
double _sub(double a, double b);
double _stx(double v);
double _unpack(uint64_t v);

// --- Misc ---
void ____new__array__dynamic__FUlT1PcPFPv_v(void);

#endif
