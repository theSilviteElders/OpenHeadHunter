/* sh4rt.c -- runtime for recomp/sh4rec.py output (1210).  See sh4rt.h. */
#include "sh4rt.h"
#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

uint8_t *sh4_ram;
unsigned long sh4_other_reads, sh4_other_writes, sh4_null_calls;

/* 64-bit FPU memory order.  0: FR(n) at the lower address (pair order),
 * 1: FR(n) at the higher address (the upper half of a little-endian double).
 * (1792) 0 is right: KallistiOS' mat_load reads plain float matrices with
 * fmov @r4+,xd0, and DreamcastRecompiled's interpreter agrees.  It was 1,
 * unnoticed because no function of the bench uses fschg.  SH4_DPAIR overrides. */
static int g_dpair_swap = 0;
static int g_fmac_old;      /* SH4_FMAC_OLD=1: two roundings */

int sh4_init(const char *rom_path)
{
    const char *e = getenv("SH4_DPAIR");
    if (e) g_dpair_swap = atoi(e);
    g_fmac_old = getenv("SH4_FMAC_OLD") != NULL;
    if (!sh4_ram) sh4_ram = calloc(1, SH4_RAM_SIZE);
    else memset(sh4_ram, 0, SH4_RAM_SIZE);
    if (!sh4_ram) return -1;
    FILE *f = fopen(rom_path, "rb");
    if (!f) return -1;
    size_t n = fread(sh4_ram + 0x010000, 1, SH4_RAM_SIZE - 0x010000, f);
    fclose(f);
    return n > 0 ? 0 : -1;
}

void sh4_reset_cpu(SH4 *c)
{
    memset(c, 0, sizeof *c);
    c->r[15] = 0x8d000000u;   /* top of the 16 MB, like the boot stack */
    c->sr_rest = 0x400000f0u;
    sh4_set_fpscr(c, 0x00040001u);
}

/* ---- hooks and dispatch ------------------------------------------------ */
#define MAX_HOOKS 256
static struct { uint32_t a; void (*fn)(SH4 *); } g_hooks[MAX_HOOKS];
static int g_nhooks;

static uint32_t fold(uint32_t a) { return (a & 0x1fffffffu) | 0x80000000u; }

void sh4_hook(uint32_t addr, void (*fn)(SH4 *))
{
    addr = fold(addr);
    for (int i = 0; i < g_nhooks; i++) if (g_hooks[i].a == addr) { g_hooks[i].fn = fn; return; }
    if (g_nhooks < MAX_HOOKS) { g_hooks[g_nhooks].a = addr; g_hooks[g_nhooks].fn = fn; g_nhooks++; }
}

void sh4_call(SH4 *c, uint32_t addr)
{
    addr = fold(addr);
    if (++c->steps > 200000000ull) { fprintf(stderr, "[sh4rt] zu viele Aufrufe -- Endlosschleife?\n"); exit(3); }
    for (int i = 0; i < g_nhooks; i++) if (g_hooks[i].a == addr && g_hooks[i].fn) { g_hooks[i].fn(c); return; }   /* fn NULL = unhooked (1244) */
    int lo = 0, hi = sh4_nfuncs - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (sh4_funcs[mid].addr == addr) { sh4_funcs[mid].fn(c); return; }
        if (sh4_funcs[mid].addr < addr) lo = mid + 1; else hi = mid - 1;
    }
    if (addr == 0x80000000u) {   /* a call through an unset function pointer */
        static int allow = -1;
        if (allow < 0) { const char *e = getenv("SH4_NULL_CALL_RET"); allow = e && e[0] == '1'; }
        if (allow) { sh4_null_calls++; c->r[0] = 0; return; }
    }
    fprintf(stderr, "[sh4rt] Aufruf von 0x%08x: weder uebersetzt noch Haken (PR %08x)\n", addr, c->pr);
    exit(2);
}

void sh4_unimpl(SH4 *c, uint32_t addr, uint32_t op)
{
    fprintf(stderr, "[sh4rt] nicht umgesetzter Befehl %04x bei 0x%08x\n", op, addr);
    (void)c;
    exit(2);
}

uint32_t sh4_other_read(uint32_t a, int size)  { (void)a; (void)size; sh4_other_reads++; return 0; }
void     sh4_other_write(uint32_t a, uint32_t v, int size) { (void)a; (void)v; (void)size; sh4_other_writes++; }
void     sh4_pref(SH4 *c, uint32_t a) { (void)c; (void)a; }

/* ---- SR / integer helpers --------------------------------------------- */
uint32_t sh4_get_sr(SH4 *c)
{
    return (c->sr_rest & ~0x00000303u) | c->t | (c->s << 1) | (c->q << 8) | (c->m << 9);
}
void sh4_set_sr(SH4 *c, uint32_t v)
{
    c->t = v & 1; c->s = (v >> 1) & 1; c->q = (v >> 8) & 1; c->m = (v >> 9) & 1;
    c->sr_rest = v & ~0x00000303u;
}

uint32_t sh4_cmpstr(uint32_t a, uint32_t b)
{
    uint32_t x = a ^ b;
    return !(x & 0xff) || !(x & 0xff00) || !(x & 0xff0000) || !(x & 0xff000000u);
}

uint32_t sh4_shad(uint32_t n, uint32_t m)
{
    int32_t s = (int32_t)m;
    if (s >= 0) return n << (s & 31);
    if ((s & 31) == 0) return ((int32_t)n < 0) ? 0xffffffffu : 0;
    return (uint32_t)((int32_t)n >> ((~s & 31) + 1));
}
uint32_t sh4_shld(uint32_t n, uint32_t m)
{
    int32_t s = (int32_t)m;
    if (s >= 0) return n << (s & 31);
    if ((s & 31) == 0) return 0;
    return n >> ((~s & 31) + 1);
}

/* one non-restoring division step (manual: DIV1).  Rn's top bit goes to Q,
 * T shifts in; Rm is added or subtracted by old Q == M; Q is corrected by
 * the carry/borrow; T = (Q == M). */
void sh4_div1(SH4 *c, int n, int m)
{
    uint32_t old_q = c->q, rn = c->r[n], rm = c->r[m];
    c->q = rn >> 31;
    rn = (rn << 1) | c->t;
    uint32_t before = rn, carry;
    if (old_q == c->m) { rn -= rm; carry = rn > before; }   /* borrow */
    else               { rn += rm; carry = rn < before; }   /* carry  */
    /* the manual's case table (old Q x M x new Q) collapses to one line */
    c->q = (c->q ^ carry) ^ c->m;
    c->r[n] = rn;
    c->t = (c->q == c->m);
}

void sh4_macw(SH4 *c, int n, int m)
{
    int32_t a = (int16_t)RD16(c, c->r[n]); c->r[n] += 2;
    int32_t b = (int16_t)RD16(c, c->r[m]); c->r[m] += 2;
    int64_t p = (int64_t)a * b;
    if (c->s) {
        int64_t s = (int64_t)(int32_t)c->macl + p;
        if (s > 0x7fffffffll) { s = 0x7fffffffll; c->mach |= 1; }
        if (s < -0x80000000ll) { s = -0x80000000ll; c->mach |= 1; }
        c->macl = (uint32_t)s;
    } else {
        int64_t mac = (int64_t)(((uint64_t)c->mach << 32) | c->macl) + p;
        c->mach = (uint32_t)((uint64_t)mac >> 32); c->macl = (uint32_t)mac;
    }
}
void sh4_macl(SH4 *c, int n, int m)
{
    int32_t a = (int32_t)RD32(c, c->r[n]); c->r[n] += 4;
    int32_t b = (int32_t)RD32(c, c->r[m]); c->r[m] += 4;
    int64_t mac = (int64_t)(((uint64_t)c->mach << 32) | c->macl) + (int64_t)a * b;
    if (c->s) {
        const int64_t mx = 0x00007fffffffffffll, mn = -0x0000800000000000ll;
        if (mac > mx) mac = mx; if (mac < mn) mac = mn;
    }
    c->mach = (uint32_t)((uint64_t)mac >> 32); c->macl = (uint32_t)mac;
}

/* ---- FPU ---------------------------------------------------------------- */
#define PR(c) (((c)->fpscr >> 19) & 1)
#define DN(c) (((c)->fpscr >> 18) & 1)

void sh4_set_fpscr(SH4 *c, uint32_t v)
{
    if ((v ^ c->fpscr) & 0x00200000u) {   /* FR: swap banks */
        uint32_t tmp[16];
        memcpy(tmp, c->fr, sizeof tmp); memcpy(c->fr, c->xf, sizeof tmp); memcpy(c->xf, tmp, sizeof tmp);
    }
    c->fpscr = v & 0x003fffffu;
    fesetround((v & 3) == 1 ? FE_TOWARDZERO : FE_TONEAREST);
}

static float  F(SH4 *c, int n) { float f; memcpy(&f, &c->fr[n], 4); return f; }
static void   SF(SH4 *c, int n, float f) { memcpy(&c->fr[n], &f, 4); }
static double D(SH4 *c, int n) { uint64_t b = ((uint64_t)c->fr[n & 14] << 32) | c->fr[(n & 14) + 1]; double d; memcpy(&d, &b, 8); return d; }
static void   SD(SH4 *c, int n, double d) { uint64_t b; memcpy(&b, &d, 8); c->fr[n & 14] = (uint32_t)(b >> 32); c->fr[(n & 14) + 1] = (uint32_t)b; }

static float  dzf(SH4 *c, float f)  { return (DN(c) && fpclassify(f) == FP_SUBNORMAL) ? copysignf(0.0f, f) : f; }
static double dzd(SH4 *c, double d) { return (DN(c) && fpclassify(d) == FP_SUBNORMAL) ? copysign(0.0, d) : d; }

void sh4_float(SH4 *c, int n)
{
    if (PR(c)) SD(c, n, (double)(int32_t)c->fpul);
    else       SF(c, n, (float)(int32_t)c->fpul);
}
static uint32_t trc(double v)
{
    if (v != v) return 0x80000000u;
    if (v >= 2147483647.0) return 0x7fffffffu;
    if (v <= -2147483648.0) return 0x80000000u;
    return (uint32_t)(int32_t)v;
}
void sh4_ftrc(SH4 *c, int m) { c->fpul = PR(c) ? trc(D(c, m)) : trc(F(c, m)); }
void sh4_fneg(SH4 *c, int n) { c->fr[PR(c) ? (n & 14) : n] ^= 0x80000000u; }
void sh4_fabs(SH4 *c, int n) { c->fr[PR(c) ? (n & 14) : n] &= 0x7fffffffu; }
void sh4_fsqrt(SH4 *c, int n)
{
    if (PR(c)) SD(c, n, dzd(c, sqrt(dzd(c, D(c, n)))));
    else       SF(c, n, dzf(c, sqrtf(dzf(c, F(c, n)))));
}
void sh4_fsrra(SH4 *c, int n) { SF(c, n, (float)(1.0 / sqrt((double)dzf(c, F(c, n))))); }

void sh4_farith(SH4 *c, int op, int n, int m)
{
    if (PR(c)) {
        double a = dzd(c, D(c, n)), b = dzd(c, D(c, m)), r;
        switch (op) { case 0: r = a + b; break; case 1: r = a - b; break; case 2: r = a * b; break; default: r = a / b; }
        SD(c, n, dzd(c, r));
    } else {
        float a = dzf(c, F(c, n)), b = dzf(c, F(c, m)), r;
        switch (op) { case 0: r = a + b; break; case 1: r = a - b; break; case 2: r = a * b; break; default: r = a / b; }
        SF(c, n, dzf(c, r));
    }
}
void sh4_fcmp(SH4 *c, int op, int n, int m)
{
    /* (1792) DN: a denormal operand compares as 0, as in the arithmetic */
    if (PR(c)) { double a = dzd(c, D(c, n)), b = dzd(c, D(c, m)); c->t = op ? (a > b) : (a == b); }
    else       { float a = dzf(c, F(c, n)), b = dzf(c, F(c, m));  c->t = op ? (a > b) : (a == b); }
}
void sh4_fmac(SH4 *c, int n, int m)   /* FRn = FR0 * FRm + FRn, single only */
{
    if (!g_fmac_old) {                /* (1792) fused: rounded once */
        SF(c, n, dzf(c, fmaf(dzf(c, F(c, 0)), dzf(c, F(c, m)), dzf(c, F(c, n)))));
        return;
    }
    float r = dzf(c, F(c, 0)) * dzf(c, F(c, m));
    SF(c, n, dzf(c, r + dzf(c, F(c, n))));
}

/* SZ=1: register index bit 0 selects the XD bank pair */
static uint32_t *pair(SH4 *c, int r) { return (r & 1) ? &c->xf[r & 14] : &c->fr[r & 14]; }

void sh4_fmov_rr(SH4 *c, int n, int m)
{
    if (c->fpscr & 0x00100000u) { uint32_t *d = pair(c, n), *s = pair(c, m); d[0] = s[0]; d[1] = s[1]; }
    else c->fr[n] = c->fr[m];
}
void sh4_fmov_load(SH4 *c, int n, uint32_t a)
{
    if (c->fpscr & 0x00100000u) {
        uint32_t *d = pair(c, n);
        if (g_dpair_swap) { d[1] = RD32(c, a); d[0] = RD32(c, a + 4); }
        else              { d[0] = RD32(c, a); d[1] = RD32(c, a + 4); }
    } else c->fr[n] = RD32(c, a);
}
void sh4_fmov_store(SH4 *c, uint32_t a, int m)
{
    if (c->fpscr & 0x00100000u) {
        uint32_t *s = pair(c, m);
        if (g_dpair_swap) { WR32(c, a, s[1]); WR32(c, a + 4, s[0]); }
        else              { WR32(c, a, s[0]); WR32(c, a + 4, s[1]); }
    } else WR32(c, a, c->fr[m]);
}

void sh4_fsca(SH4 *c, int n)
{
    double ang = (double)(c->fpul & 0xffffu) * (6.283185307179586 / 65536.0);
    SF(c, n, (float)sin(ang)); SF(c, n + 1, (float)cos(ang));
}
void sh4_fcnvds(SH4 *c, int m) { float f = (float)D(c, m); memcpy(&c->fpul, &f, 4); }
void sh4_fcnvsd(SH4 *c, int n) { float f; memcpy(&f, &c->fpul, 4); SD(c, n, (double)f); }
void sh4_fipr(SH4 *c, int n, int m)
{
    double s = 0; for (int i = 0; i < 4; i++) s += (double)F(c, m + i) * F(c, n + i);
    SF(c, n + 3, (float)s);
}
void sh4_ftrv(SH4 *c, int n)
{
    float v[4], r[4];
    for (int i = 0; i < 4; i++) v[i] = F(c, n + i);
    for (int i = 0; i < 4; i++) {
        double s = 0;
        for (int j = 0; j < 4; j++) { float x; memcpy(&x, &c->xf[i + 4 * j], 4); s += (double)x * v[j]; }
        r[i] = (float)s;
    }
    for (int i = 0; i < 4; i++) SF(c, n + i, r[i]);
}
