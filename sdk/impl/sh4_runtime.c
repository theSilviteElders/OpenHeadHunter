#include "sh4_runtime.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

void *_memcpy(void *d, const void *s, int n) { return memcpy(d, s, n); }
void *_memmove(void *d, const void *s, int n) { return memmove(d, s, n); }
int   _memcmp(const void *a, const void *b, int n) { return memcmp(a, b, n); }
int   _setjmp(void *e) { (void)e; return 0; }

char *_strncpy(char *d, const char *s, int n) { return strncpy(d, s, n); }
int   _strncmp(const char *a, const char *b, int n) { return strncmp(a, b, n); }
char *_strncat(char *d, const char *s, int n) { return strncat(d, s, n); }

int   _calcint(double v) { return (int)v; }
int   _calcnpw(double v) { return (int)v; }
int   _duchek(double v) { return (int)v; }
double _in_coss(double a) { return cos(a); }
double _in_sins(double a) { return sin(a); }
int   _its(int v) { return v; }
int   _lsft(int v, int n) { return v << n; }
int   _lsfts(int v, int n) { return (short)(v << n); }
int   _rsft(int v, int n) { return v >> n; }
int   _rsfts(int v, int n) { return (short)(v >> n); }
int   _mult(int a, int b) { return a * b; }
int64_t _mult64(int a, int b) { return (int64_t)a * b; }
double _packf(int a, int b) { return 0.0; }
double _pow10(int e) { return pow(10.0, e); }
double _sub(double a, double b) { return a - b; }
double _stx(double v) { return v; }
double _unpack(uint64_t v) { double d; memcpy(&d, &v, 8); return d; }
int   _quick_strcmp1(const char *a, const char *b) { return strcmp(a, b); }
void ____new__array__dynamic__FUlT1PcPFPv_v(void) {}
