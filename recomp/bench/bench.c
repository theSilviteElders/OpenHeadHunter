/* bench.c -- run port functions against the recompiled ROM functions (1210).
 *
 * Every test feeds the same random inputs to the ROM function (through
 * recomp/sh4rec.py's C) and to the port's implementation, and prints the
 * largest deviation together with one example, so a pass is a number, not
 * a word.  Build and run: make -C recomp bench && recomp/build/bench <rom>
 */
#include <stdio.h>
#include <string.h>
#include <glob.h>
#include <setjmp.h>
#include <ctype.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <fenv.h>
#include "../sh4rt.h"
#include "../../src/traffic_geom.h"
#include "../../src/dc_rng.h"
#include "../../src/bike_drive_math.h"
#include "../../src/bike_profile.h"
/* object.h pulls the whole port in; its yaw helper is one line, restated here
 * by NAME so a change there breaks this file (checked: grep below in Makefile) */
static inline float obj_yaw_for_direction(float dx, float dz) { return atan2f(-dx, -dz); }

#define SCR 0x8ce00000u   /* argument scratch area, well below the stack */

static SH4 C;
static uint32_t s_rng = 12345;
static float urand(float lo, float hi)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return lo + (hi - lo) * (float)((s_rng >> 8) & 0xffffff) / 16777216.0f;
}

/* call a ROM function with int args r4..r7 and float args fr4..fr11 */
static void rom_call(uint32_t fn, const uint32_t *ia, int ni, const float *fa, int nf)
{
    uint32_t sp = C.r[15];
    for (int i = 0; i < ni; i++) C.r[4 + i] = ia[i];
    for (int i = 0; i < nf; i++) C.fr[4 + i] = sh4_b(fa[i]);
    C.pr = 0xdeadbeefu;
    sh4_call(&C, fn);
    if (C.r[15] != sp) { fprintf(stderr, "Stapel nach %08x verschoben: %08x -> %08x\n", fn, sp, C.r[15]); exit(1); }
    fesetround(FE_TONEAREST);   /* the port side runs as the game does, not in the ROM's round-to-zero */
}

/* control arm: BENCH_BREAK=1 perturbs every port result by 1e-3 (relative),
 * so a bench that cannot tell them apart shows itself */
static float brk(float v)
{
    static int b = -1;
    if (b < 0) { const char *e = getenv("BENCH_BREAK"); b = e && e[0] == '1'; }
    return b ? v * 1.001f + 0.01f : v;
}
static float fr0(void) { return sh4_f(C.fr[0]); }

static void put3(uint32_t a, const float v[3]) { for (int i = 0; i < 3; i++) sh4_wf(a + 4 * i, v[i]); }
static void put2(uint32_t a, const float v[2]) { sh4_wf(a, v[0]); sh4_wf(a + 4, v[1]); }

static int report(const char *name, double maxerr, double tol, const char *ex)
{
    int ok = maxerr <= tol;
    printf("%-34s %s  groesste Abweichung %.3g (Grenze %.3g)%s%s\n", name, ok ? "GLEICH " : "ANDERS ",
           maxerr, tol, ex[0] ? "  z.B. " : "", ex);
    return ok;
}

static int t_dist(void)
{
    double mx = 0; char ex[160] = "";
    for (int k = 0; k < 20000; k++) {
        float a[3] = { urand(-2e4f, 2e4f), urand(-500, 500), urand(-2e4f, 2e4f) };
        float b[3] = { urand(-2e4f, 2e4f), urand(-500, 500), urand(-2e4f, 2e4f) };
        float a2[2] = { a[0], a[2] }, b2[2] = { b[0], b[2] };
        put2(SCR, a2); put2(SCR + 0x10, b2);
        uint32_t ia[2] = { SCR, SCR + 0x10 };
        rom_call(0x8c0a8198u, ia, 2, 0, 0);
        float r = fr0(), p = brk(hh_dist2d(a, b));
        double e = fabs(r - p) / fmax(1.0, fabs(r));
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "ROM %.6g Port %.6g", r, p); }
    }
    return report("FUN_8c0a8198 Bodenabstand", mx, 1e-6, ex);
}

static int t_seg(void)
{
    double mx = 0; char ex[160] = "";
    for (int k = 0; k < 20000; k++) {
        float A[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) }, B[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) };
        float P[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) };
        put3(SCR, A); put3(SCR + 0x10, B); put3(SCR + 0x20, P);
        uint32_t ia[3] = { SCR, SCR + 0x10, SCR + 0x20 };
        rom_call(0x8c097a9au, ia, 3, 0, 0);
        int ok; float r = fr0(), p = brk(hh_seg_t(A, B, P, &ok));
        if (!ok) continue;
        double e = fabs(r - p) / fmax(1.0, fabs(r));
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "ROM %.6g Port %.6g", r, p); }
    }
    return report("FUN_8c097a9a Projektion auf A->B", mx, 1e-5, ex);
}

static int t_bez(void)
{
    double mx = 0; char ex[160] = "";
    for (int k = 0; k < 20000; k++) {
        float bz[3][2];
        for (int i = 0; i < 3; i++) { bz[i][0] = urand(-3e4f, 3e4f); bz[i][1] = urand(-3e4f, 3e4f); }
        float u = urand(0, 1);
        put2(SCR + 0x10, bz[0]); put2(SCR + 0x20, bz[1]); put2(SCR + 0x30, bz[2]);
        uint32_t ia[4] = { SCR, SCR + 0x10, SCR + 0x20, SCR + 0x30 };
        rom_call(0x8c03a1d0u, ia, 4, &u, 1);
        float r[2] = { sh4_rf(SCR), sh4_rf(SCR + 4) }, p[2];
        bez_eval(bz, u, p); p[0] = brk(p[0]);
        double e = fmax(fabs(r[0] - p[0]), fabs(r[1] - p[1])) / 3e4;
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "ROM (%.6g,%.6g) Port (%.6g,%.6g)", r[0], r[1], p[0], p[1]); }
    }
    return report("FUN_8c03a1d0 Bezier (de Casteljau)", mx, 1e-6, ex);
}

static int t_isect(void)
{
    double mx = 0; char ex[200] = ""; int disagree = 0, n = 0;
    for (int k = 0; k < 20000; k++) {
        float A0[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) }, A1[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) };
        float B0[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) }, B1[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) };
        put3(SCR, A0); put3(SCR + 0x10, A1); put3(SCR + 0x20, B0); put3(SCR + 0x30, B1);
        uint32_t ia[4] = { SCR, SCR + 0x10, SCR + 0x20, SCR + 0x30 };
        rom_call(0x8c0963deu, ia, 4, 0, 0);
        int rok = (int)C.r[0];
        float r[2] = { sh4_rf(SCR), sh4_rf(SCR + 8) };
        float a0[2] = { A0[0], A0[2] }, a1[2] = { A1[0], A1[2] }, b0[2] = { B0[0], B0[2] }, b1[2] = { B1[0], B1[2] }, p[2];
        int pok = hh_line_isect(a0, a1, b0, b1, p); p[0] = brk(p[0]);
        n++;
        if ((rok != 0) != pok) {
            if (!disagree) snprintf(ex, sizeof ex, "Rueckgabe ROM %d Port %d", rok, pok);
            disagree++; continue;
        }
        if (!pok) continue;
        double e = fmax(fabs(r[0] - p[0]), fabs(r[1] - p[1])) / fmax(1e4, fmax(fabs(p[0]), fabs(p[1])));
        if (e > mx && !disagree) { mx = e; snprintf(ex, sizeof ex, "ROM (%.6g,%.6g) Port (%.6g,%.6g)", r[0], r[1], p[0], p[1]); }
    }
    printf("   Linienschnitt: Rueckgabe verschieden in %d von %d Faellen\n", disagree, n);
    return report("FUN_8c0963de Linienschnitt", disagree ? 1.0 : mx, 1e-4, ex);
}

/* API[79]/[80]: FUN_8c124170 (acos) / FUN_8c124210 (asin) against the
 * port's acosf/asinf (asb_api.c api_079/api_080) */
static int t_trig(uint32_t fn, const char *name, float (*port)(float))
{
    double mx = 0; char ex[160] = "";
    for (int k = 0; k <= 20000; k++) {
        float x = -1.0f + 2.0f * (float)k / 20000.0f;
        rom_call(fn, 0, 0, &x, 1);
        float r = fr0(), p = brk(port(x));
        double e = fabs(r - p);
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "x %.6f: ROM %.9g Port %.9g", x, r, p); }
    }
    return report(name, mx, 2e-6, ex);
}

static int t_rng(void)
{
    /* FUN_8c0b6cc4(lo, hi) -- compare the RANGE with the port's dc_rand
     * (rat_pool.c: lo + rand() % (hi - lo)) */
    static const int cases[][2] = { { 0, 10 }, { -5, 5 }, { -30, 30 }, { 0, 1 } };
    int ok_all = 1;
    WR32(&C, 0x8c25c208u, 1);
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        int lo = cases[k][0], hi = cases[k][1], mn = 1 << 30, mxv = -(1 << 30);
        for (int i = 0; i < 50000; i++) {
            uint32_t ia[2] = { (uint32_t)lo, (uint32_t)hi };
            rom_call(0x8c0b6cc4u, ia, 2, 0, 0);
            int v = (int32_t)C.r[0];
            if (v < mn) mn = v; if (v > mxv) mxv = v;
        }
        int pmn = 1 << 30, pmx = -(1 << 30);   /* (1211) port: dc_rand_range */
        dc_srand(1);
        for (int i = 0; i < 50000; i++) { int v = dc_rand_range(lo, hi); if (v < pmn) pmn = v; if (v > pmx) pmx = v; }
        int same = (mn == pmn && mxv == pmx);
        ok_all &= same;
        printf("FUN_8c0b6cc4(%d, %d)                %s  ROM-Bereich [%d, %d], Port dc_rand_range [%d, %d]\n",
               lo, hi, same ? "GLEICH " : "ANDERS ", mn, mxv, pmn, pmx);
    }
    float fmn = 1e9f, fmx = -1e9f;
    for (int i = 0; i < 50000; i++) { rom_call(0x8c0b6d16u, 0, 0, 0, 0); float f = fr0(); if (f < fmn) fmn = f; if (f > fmx) fmx = f; }
    printf("FUN_8c0b6d16 frand()                     ROM-Bereich [%.6f, %.6f]\n", fmn, fmx);
    uint32_t seed = 1; WR32(&C, 0x8c25c208u, seed);
    printf("   LCG-Folge ab Saat 1 (Speicher 0x8c25c208):");
    for (int i = 0; i < 6; i++) { uint32_t ia[2] = { 0, 1000000 }; rom_call(0x8c0b6cc4u, ia, 2, 0, 0); printf(" %u", RD32(&C, 0x8c25c208u)); }
    printf("\n");
    return ok_all;
}

/* (1211) src/dc_rng.c against the ROM generator: bit-exact sequences */
static int t_dcrng(void)
{
    static const uint32_t seeds[] = { 1, 12345, 0x7ffffffeu, 987654321, 42 };
    long diff = 0, n = 0; char ex[200] = "";
    for (unsigned k = 0; k < sizeof seeds / sizeof seeds[0]; k++) {
        WR32(&C, 0x8c25c208u, seeds[k]); dc_srand(seeds[k]);
        for (int i = 0; i < 200000; i++, n++) {
            int lo = (i % 7) - 3, hi = lo + (i % 50);
            uint32_t ia[2] = { (uint32_t)lo, (uint32_t)hi };
            rom_call(0x8c0b6cc4u, ia, 2, 0, 0);
            int r = (int32_t)C.r[0], p = dc_rand_range(lo, hi);
            if (r != p || RD32(&C, 0x8c25c208u) != dc_rng_state()) {
                if (!diff) snprintf(ex, sizeof ex, "Saat %u Schritt %d (%d,%d): ROM %d Port %d", seeds[k], i, lo, hi, r, p);
                diff++;
            }
        }
    }
    report("dc_rand_range gegen FUN_8c0b6cc4", diff, 0, ex);
    printf("   %ld Ziehungen, %ld verschieden\n", n, diff);
    double mx = 0; ex[0] = 0;
    WR32(&C, 0x8c25c208u, 777); dc_srand(777);
    for (int i = 0; i < 200000; i++) {
        rom_call(0x8c0b6d16u, 0, 0, 0, 0);
        float r = fr0(), p = dc_frand();
        double e = fabs(r - p);
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "ROM %.9g Port %.9g", r, p); }
    }
    report("dc_frand gegen FUN_8c0b6d16", mx, 1.2e-7, ex);
    return diff == 0 && mx <= 1.2e-7;
}

/* (1212) bike drivetrain helpers: src/bike_drive_math.h + bike_drive_torque */
static int t_bike(void)
{
    int ok = 1; double mx; char ex[200];
    mx = 0; ex[0] = 0;
    for (int k = 0; k <= 30000; k++) {
        float rpm = -500.0f + 14500.0f * (float)k / 30000.0f;
        rom_call(0x8c0f2cb0u, 0, 0, &rpm, 1);
        float r = fr0(), p = brk(bike_torque_curve(rpm));
        double e = fabs(r - p);
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "rpm %.1f: ROM %.7g Port %.7g", rpm, r, p); }
    }
    ok &= report("FUN_8c0f2cb0 Drehmomentkurve", mx, 1e-4, ex);
    mx = 0; ex[0] = 0;
    for (int k = 0; k < 20000; k++) {
        float v = urand(-3, 3), lo = urand(-2, 1), hi = urand(-1, 2), fa[2] = { lo, hi };
        sh4_wf(SCR, v); uint32_t ia[1] = { SCR };
        rom_call(0x8c0f2748u, ia, 1, fa, 2);
        float r = sh4_rf(SCR), p = brk(clampf(v, lo, hi));
        double e = fabs(r - p);
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "v %.4g lo %.4g hi %.4g: ROM %.4g Port %.4g", v, lo, hi, r, p); }
    }
    ok &= report("FUN_8c0f2748 Klemmen (in-place)", mx, 0, ex);
    mx = 0; ex[0] = 0;
    for (int k = 0; k < 20000; k++) {
        float v = urand(-100, 100), tg = urand(-100, 100), rate = urand(0, 20), fa[2] = { tg, rate };
        sh4_wf(SCR, v); uint32_t ia[1] = { SCR };
        rom_call(0x8c0f27f4u, ia, 1, fa, 2);
        float r = sh4_rf(SCR), p = v; ramp(&p, tg, rate); p = brk(p);
        double e = fabs(r - p);
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "v %.4g Ziel %.4g Rate %.4g: ROM %.6g Port %.6g", v, tg, rate, r, p); }
    }
    ok &= report("FUN_8c0f27f4 Rampe", mx, 1e-5, ex);
    mx = 0; ex[0] = 0;
    for (int k = 0; k < 20000; k++) {
        float val = urand(-100, 100), vel = urand(-100, 100), tg = urand(-100, 100), rate = urand(0, 20), kk = urand(-0.5f, 1.5f);
        float fa[3] = { tg, rate, kk };
        sh4_wf(SCR, val); sh4_wf(SCR + 4, vel); uint32_t ia[2] = { SCR, SCR + 4 };
        rom_call(0x8c0f2860u, ia, 2, fa, 3);
        float r0v = sh4_rf(SCR), r1v = sh4_rf(SCR + 4), p0 = val, p1 = vel;
        spring(&p0, &p1, tg, rate, kk); p0 = brk(p0);
        double e = fmax(fabs(r0v - p0), fabs(r1v - p1));
        if (e > mx) { mx = e; snprintf(ex, sizeof ex, "ROM (%.6g,%.6g) Port (%.6g,%.6g)", r0v, r1v, p0, p1); }
    }
    ok &= report("FUN_8c0f2860 Feder", mx, 1e-4, ex);
    return ok;
}

/* (1213) FUN_8c098d44(out, from, to): out = (0, atan2(dx, dz), 0), +-pi/2 for
 * dz == 0.  The port's obj_yaw_for_direction is atan2(-dx, -dz): the SAME
 * direction in the port's rotation convention, which is the ROM's + pi (the
 * cars drive forward on screen, todo 1213).  Checked: ROM == port + pi. */
static int t_yaw(void)
{
    double mx = 0; char ex[200] = "";
    for (int k = 0; k < 20000; k++) {
        float a[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) }, b[3] = { urand(-1e4f, 1e4f), 0, urand(-1e4f, 1e4f) };
        if (k % 50 == 0) b[2] = a[2];   /* the dz == 0 branch */
        put3(SCR + 0x10, a); put3(SCR + 0x20, b);
        uint32_t ia[3] = { SCR, SCR + 0x10, SCR + 0x20 };
        rom_call(0x8c098d44u, ia, 3, 0, 0);
        float r = sh4_rf(SCR + 4);
        double p = brk(obj_yaw_for_direction(b[0] - a[0], b[2] - a[2])) + 3.14159265358979;
        double d = fmod(fabs(r - p), 6.283185307179586); if (d > 3.14159265358979) d = 6.283185307179586 - d;
        if (d > mx) { mx = d; snprintf(ex, sizeof ex, "d=(%.1f,%.1f): ROM %.6f Port+pi %.6f", b[0] - a[0], b[2] - a[2], r, p); }
    }
    return report("FUN_8c098d44 Gier = Port + pi", mx, 2e-6, ex);
}

/* ---- (1215) file-reading hooks: run the ROM's own format readers ----------
 * FUN_8c0a2388(dst, elem_size, count, handle) = the game's fread: served from
 * a host buffer; FUN_8c09bf34(pool, size) = its allocator: a bump allocator
 * in RAM.  With these two, ROM loaders run on real files. */
static const uint8_t *g_rd; static long g_rd_len, g_rd_pos;
static void tag_account(const uint8_t *b, long n);
static uint32_t g_heap = 0x8c900000u;
static void hk_fread(SH4 *c)
{
    uint32_t dst = c->r[4], sz = c->r[5], n = c->r[6];
    long want = (long)sz * n;
    if (g_rd_pos + want > g_rd_len) want = g_rd_len - g_rd_pos;
    if (want < 0) want = 0;
    for (long k = 0; k < want; k++) WR8(c, dst + (uint32_t)k, g_rd[g_rd_pos + k]);
    tag_account(g_rd + g_rd_pos, want);
    g_rd_pos += want;
    c->r[0] = sz ? (uint32_t)(want / sz) : 0;
}
static void hk_alloc(SH4 *c)
{
    uint32_t sz = (c->r[5] + 31) & ~31u;
    if (g_heap + sz > 0x8ccf0000u) { fprintf(stderr, "[bench] Zuteiler voll (%08x + %u)\n", g_heap, sz); exit(3); }
    c->r[0] = sz ? g_heap : 0;
    g_heap += sz;
}
static uint8_t *slurp(const char *path, long *len)
{
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(*len); if (fread(b, 1, *len, f) != (size_t)*len) { fclose(f); free(b); return NULL; }
    fclose(f); return b;
}

/* (1215) TL2W/TL3W/TL4W: ROM FUN_8c0ba718 -> FUN_8c0ba5b8 against the port's
 * asw_loader.c (HH_TL_DUMP output of the game) */
/* "HEADHUNTER\\OBJECT\\X\\X.ASW" -> "<assets>/X/OBJECT/X/X.ASW" */
static uint8_t *asw_bytes(const char *assets, const char *arch, long *len, char *name, size_t nn)
{
    const char *b = strrchr(arch, '\\'); b = b ? b + 1 : arch;
    char base[128]; snprintf(base, sizeof base, "%s", b);
    char *dot = strrchr(base, '.'); if (dot) *dot = 0;
    char path[512]; snprintf(path, sizeof path, "%s/%s/OBJECT/%s/%s.ASW", assets, base, base, base);
    snprintf(name, nn, "%s", base);
    return slurp(path, len);
}

static int t_tl(const char *assets, const char *dump)
{
    long len = 0; uint8_t *buf = NULL; char cur[160] = "", nm[128];
    FILE *df = fopen(dump, "r");
    if (!df) { printf("TL-Leser                           UEBERSPRUNGEN (%s fehlt; HH_TL_DUMP im Spiel erzeugen)\n", dump); return 1; }
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc);
    static const uint32_t base[3] = { 0x8c2dfd84u, 0x8c2dfdacu, 0x8c2dfde8u };
    char line[4096]; int groups = 0, lists = 0, diff = 0; char ex[300] = "";
    while (fgets(line, sizeof line, df)) {
        long off; int g, nd;
        char *q = strstr(line, " off ");
        if (!q || sscanf(q, " off %ld gruppe %d richtungen %d", &off, &g, &nd) != 3) continue;
        *q = 0;
        if (strcmp(cur, line)) {
            free(buf); buf = asw_bytes(assets, line, &len, nm, sizeof nm);
            snprintf(cur, sizeof cur, "%s", line);
            if (!buf) { printf("   %s: Datei fehlt unter %s\n", nm, assets); continue; }
            printf("   Datei %s\n", nm);
        }
        if (!buf) continue;
        g_rd = buf; g_rd_len = len;
        g_rd_pos = off + (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1' ? 4 : 0);
        uint32_t ia[2] = { (uint32_t)g, 1 };
        rom_call(0x8c0ba718u, ia, 2, 0, 0);
        groups++;
        for (int d = 0; d < nd; d++) {
            if (!fgets(line, sizeof line, df)) break;
            uint32_t rec = base[g] + 20u * (uint32_t)d;
            int rn = RD16(&C, rec + 2);
            char *p = line; int pn; sscanf(p, " r%*d n %d", &pn);
            if (rn != pn) { diff++; if (!ex[0]) snprintf(ex, sizeof ex, "Gruppe %d Richtung %d: n ROM %d Port %d", g, d, rn, pn); }
            p = strchr(p, '|');
            for (int col = 0; col < 3 && p; col++) {
                uint32_t lst = RD32(&C, rec + 8 + 4u * (uint32_t)col);
                p++;
                for (int k = 0; k < pn; k++) {
                    unsigned v; int used; if (sscanf(p, " %u%n", &v, &used) != 1) break; p += used;
                    unsigned r = RD16(&C, lst + 2u * (uint32_t)k);
                    lists++;
                    if (r != v) { diff++; if (!ex[0]) snprintf(ex, sizeof ex, "Gruppe %d Richtung %d Farbe %d [%d]: ROM %u Port %u", g, d, col, k, r, v); }
                }
                p = strchr(p, '|');
            }
        }
    }
    fclose(df); free(buf);
    printf("   TL-Leser: %d Gruppen, %d Lampeneintraege verglichen, %d verschieden\n", groups, lists, diff);
    return report("FUN_8c0ba5b8 TL-Lampenlisten", diff, 0, ex);
}

/* FUN_8c04ca44(msg): the game's error report (it then calls a print hook
 * that is not set here).  The bench prints the ROM's message and leaves the
 * reader by longjmp; the caller counts it as a difference. */
static jmp_buf g_rom_err; static int g_rom_err_armed; static char g_rom_err_msg[160];
static void hk_error(SH4 *c)
{
    int k = 0; for (; k < 159; k++) { g_rom_err_msg[k] = (char)RD8(c, c->r[4] + (uint32_t)k); if (!g_rom_err_msg[k]) break; }
    g_rom_err_msg[k] = 0;
    if (getenv("BENCH_ERR_POS") && g_rd && g_rd_pos >= 8) {   /* (1246) where in the file */
        char t[64]; snprintf(t, sizeof t, " [@%ld, davor '%.4s' %02x%02x%02x%02x]", g_rd_pos, (const char *)g_rd + g_rd_pos - 8,
                             g_rd[g_rd_pos - 4], g_rd[g_rd_pos - 3], g_rd[g_rd_pos - 2], g_rd[g_rd_pos - 1]);
        strncat(g_rom_err_msg, t, sizeof g_rom_err_msg - strlen(g_rom_err_msg) - 1);
    }
    if (g_rom_err_armed) longjmp(g_rom_err, 1);
    fprintf(stderr, "[bench] ROM-Fehlermeldung ausserhalb eines Lesers: %s\n", g_rom_err_msg);
    exit(2);
}

/* "HEADHUNTER\\OBJECT\\DIR\\FILE.ASW" -> <assets>/STAR/OBJECT/DIR/FILE.ASW (glob) */
static uint8_t *asw_bytes_glob(const char *assets, const char *arch, long *len)
{
    char tmp[256]; snprintf(tmp, sizeof tmp, "%s", arch);
    for (char *q = tmp; *q; q++) if (*q == '\\') *q = '/';
    const char *obj = strstr(tmp, "OBJECT/"); if (!obj) return NULL;
    char pat[512]; snprintf(pat, sizeof pat, "%s/*/%s", assets, obj);
    glob_t g; uint8_t *b = NULL;
    if (glob(pat, 0, NULL, &g) == 0 && g.gl_pathc > 0) b = slurp(g.gl_pathv[0], len);
    globfree(&g);
    return b;
}

/* (1216) LGTS: ROM FUN_8c0b9df8 (124-byte record) against the port's
 * lgts_parse_block (HH_LGTS_DUMP).  The record offsets of most fields are
 * not known in advance: each non-zero port value is searched in the ROM
 * record; a field is MAPPED when every light finds it at the same offset. */
static int t_lgts(const char *assets, const char *dump)
{
    FILE *df = fopen(dump, "r");
    if (!df) { printf("LGTS-Leser                         UEBERSPRUNGEN (%s fehlt; HH_LGTS_DUMP im Spiel erzeugen)\n", dump); return 1; }
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    static const char *fn[] = { "colA", "colB", "P", "D", "HOTS", "FALL", "INTE", "CONT", "FASR", "FAER", "NAER" };
    static const int nv[]   = { 3, 3, 3, 3, 1, 1, 1, 1, 1, 1, 1 };
    enum { NF = 11 };
    int hist[NF][3][32]; memset(hist, 0, sizeof hist);
    int miss[NF][3]; memset(miss, 0, sizeof miss);
    int nz[NF][3]; memset(nz, 0, sizeof nz);
    /* strict pass: the offsets found above (CONT +0x44, colB[2] +0x34 assumed by position) */
    static const int strict_off[NF][3] = { {0x20,0x24,0x28}, {0x2c,0x30,0x34}, {0x10,0x14,0x18}, {0x04,0x08,0x0c},
        {0x38}, {0x3c}, {0x40}, {0x44}, {0x48}, {0x4c}, {0x50} };
    int strict_bad = 0; char sex[300] = ""; int typ_ok = 0, name_ok = 0, anim_ok = 0;
    unsigned long nonzero_unmapped[31]; memset(nonzero_unmapped, 0, sizeof nonzero_unmapped);
    float unmapped_ex[31]; memset(unmapped_ex, 0, sizeof unmapped_ex);
    int lights = 0, typediff = 0, flagdiff = 0; char ex[300] = "", cur[300] = ""; uint8_t *buf = NULL; long len = 0;
    char line[2048];
    const uint32_t REC = 0x8c26edc8u;
    while (fgets(line, sizeof line, df)) {
        char *q = strstr(line, " off "); if (!q) continue;
        long off; int typ; unsigned f1d, f1e;
        if (sscanf(q, " off %ld typ %d f1d %u f1e %u", &off, &typ, &f1d, &f1e) != 4) continue;
        char arch[300]; snprintf(arch, sizeof arch, "%.*s", (int)(q - line), line);
        if (strcmp(arch, cur)) { free(buf); buf = asw_bytes_glob(assets, arch, &len); snprintf(cur, sizeof cur, "%s", arch);
                                 if (!buf) printf("   Datei fehlt: %s\n", arch); }
        if (!buf) continue;
        g_rd = buf; g_rd_len = len; g_rd_pos = off + (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1' ? 4 : 0);
        for (int k = 0; k < 124; k++) WR8(&C, REC + (uint32_t)k, 0);
        uint32_t ia[4] = { 0, 1, REC, 1 };
        lights++;
        uint32_t sp_save = C.r[15];
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) {
            g_rom_err_armed = 0; C.r[15] = sp_save;
            strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "ROM-Leser meldet Fehler: %s (%s +%ld)", g_rom_err_msg, arch, off);
            continue;
        }
        rom_call(0x8c0b9df8u, ia, 4, 0, 0);
        g_rom_err_armed = 0;
        if (RD8(&C, REC + 0x1d) != f1d || RD8(&C, REC + 0x1e) != f1e) { flagdiff++; if (!ex[0]) snprintf(ex, sizeof ex, "Flaggen ROM %u/%u Port %u/%u", RD8(&C, REC + 0x1d), RD8(&C, REC + 0x1e), f1d, f1e); }
        for (int fi = 0; fi < NF; fi++) {
            char key[16]; snprintf(key, sizeof key, " %s ", fn[fi]);
            char *v = strstr(line, key); if (!v) continue; v += strlen(key);
            for (int c = 0; c < nv[fi]; c++) {
                float x; int used; if (sscanf(v, "%f%n", &x, &used) != 1) break; v += used;
                {   float r = sh4_rf(REC + (uint32_t)strict_off[fi][c]);
                    if (r != x) { strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "%s[%d] +0x%02x: ROM %.6g Port %.6g (%s +%ld)", fn[fi], c, strict_off[fi][c], r, x, arch, off); } }
                if (x == 0.0f) continue;
                int found = 0;
                for (int o = 0; o + 4 <= 124; o += 4) if (sh4_rf(REC + (uint32_t)o) == x) { hist[fi][c][o / 4]++; found = 1; }
                nz[fi][c]++;
                if (!found) { miss[fi][c]++; if (!ex[0]) snprintf(ex, sizeof ex, "%s[%d] = %.6g nicht im ROM-Satz (%s +%ld)", fn[fi], c, x, arch, off); }
            }
        }
        {   /* +0x00 type, +0x70 NAME text, +0x74 LGAN block vs the port */
            int rtyp = (int)RD8(&C, REC + 0x1c);   /* +0x00 = the caller's r7 (1) */
            if (RD32(&C, REC) != 1) { strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "+0x00 = %u, erwartet r7 = 1", RD32(&C, REC)); }
            char rname[96] = ""; uint32_t np = RD32(&C, REC + 0x70);
            for (int k = 0; np && k < 95; k++) { rname[k] = (char)RD8(&C, np + (uint32_t)k); if (!rname[k]) break; }
            char *nq = strstr(line, " name "); char pname[96] = "";
            if (nq) { sscanf(nq + 6, "%95s", pname); if (!strcmp(pname, "-")) pname[0] = 0; }
            int anim = 0; char *aq = strstr(line, " anim "); if (aq) sscanf(aq + 6, "%d", &anim);
            int ranim = RD32(&C, REC + 0x74) != 0;
            if (rtyp != typ) { strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "Typ ROM %d Port %d (%s)", rtyp, typ, pname); }
            if (strcasecmp(rname, pname)) { strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "Name ROM '%s' Port '%s'", rname, pname); }
            if (ranim != anim) { strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "LGAN ROM %d Port %d (%s)", ranim, anim, pname); }
            if (getenv("BENCH_LGTS_VEC") && RD32(&C, REC + 0x58)) {
                printf("   %-14s Typ %d  +04 (%.4g %.4g %.4g) +10 (%.6g %.6g %.6g) +58 (%.4g %.4g %.4g) +64 (%.6g %.6g %.6g)\n", pname, rtyp,
                    sh4_rf(REC+4), sh4_rf(REC+8), sh4_rf(REC+12), sh4_rf(REC+16), sh4_rf(REC+20), sh4_rf(REC+24),
                    sh4_rf(REC+0x58), sh4_rf(REC+0x5c), sh4_rf(REC+0x60), sh4_rf(REC+0x64), sh4_rf(REC+0x68), sh4_rf(REC+0x6c));
            }
            if (RD32(&C, REC + 0x58) || RD32(&C, REC + 0x64))   /* NOPO keeps a copy of dir/pos (base values) */
                for (int k = 0; k < 12; k += 4)
                    if (RD32(&C, REC + 0x58 + k) != RD32(&C, REC + 0x04 + k) || RD32(&C, REC + 0x64 + k) != RD32(&C, REC + 0x10 + k)) {
                        strict_bad++; if (!sex[0]) snprintf(sex, sizeof sex, "Kopie +0x58/+0x64 weicht von +0x04/+0x10 ab (%s)", pname); break; }
            typ_ok += rtyp == typ; name_ok += !strcasecmp(rname, pname); anim_ok += ranim == anim;
        }
        for (int o = 0; o < 31; o++) {
            int mapped = (o * 4 <= 0x50) || o == 7 || (o * 4 >= 0x58 && o * 4 <= 0x74);   /* 0x58..0x6c = copies, checked below */   /* 0x04..0x50 fields, 0x1c..0x1f bytes */
            uint32_t w = RD32(&C, REC + 4u * (uint32_t)o);
            if (!mapped && w) { nonzero_unmapped[o]++; unmapped_ex[o] = sh4_f(w); }
        }
    }
    fclose(df); free(buf);
    int bad = flagdiff;
    printf("   LGTS: %d Lichter; Feld -> Satzversatz (Anzahl), fehlend:\n", lights);
    for (int fi = 0; fi < NF; fi++) for (int c = 0; c < nv[fi]; c++) {
        if (!nz[fi][c]) continue;
        int best = -1, bn = 0;
        for (int o = 0; o < 31; o++) if (hist[fi][c][o] > bn) { bn = hist[fi][c][o]; best = o; }
        /* the field's offset is the one EVERY light with a non-zero value hits */
        int off_ok = (bn == nz[fi][c]);
        printf("     %-5s[%d]  +0x%02x  %d/%d Lichter%s\n", fn[fi], c, best * 4, bn, nz[fi][c], off_ok ? "" : "  <- nicht alle an derselben Stelle");
        bad += nz[fi][c] - bn;
    }
    printf("   Typ +0x1c gleich %d/%d, NAME (+0x70) gleich %d/%d, LGAN (+0x74) gleich %d/%d\n", typ_ok, lights, name_ok, lights, anim_ok, lights);
    printf("   streng (alle Lichter, auch Nullen, an diesen Versaetzen): %d verschieden%s%s\n", strict_bad, sex[0] ? "  z.B. " : "", sex);
    for (int o = 0; o < 31; o++) if (nonzero_unmapped[o])
        printf("   ROM-Satz +0x%02x ist in %lu Lichtern != 0 (z.B. Wort %08x / %.6g), kein Port-Feld\n", o * 4, nonzero_unmapped[o], sh4_b(unmapped_ex[o]), unmapped_ex[o]);
    bad += strict_bad;
    return report("FUN_8c0b9df8 LGTS-Lichter", bad, 0, ex[0] ? ex : sex);
}

/* (1217) GBSP: ROM FUN_8c0bc3c0 (tree via FUN_8c0bc294, then the ground list
 * at *0x8c2402ec) against the port (HH_GBSP_DUMP).  Three checks per block:
 * the ROM reader ends where the port continues (the tree walk consumed the
 * same bytes), the counts, and every ground triangle field. */
static int t_gbsp(const char *assets, const char *dump)
{
    FILE *df = fopen(dump, "r");
    if (!df) { printf("GBSP-Leser                         UEBERSPRUNGEN (%s fehlt; HH_GBSP_DUMP im Spiel erzeugen)\n", dump); return 1; }
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    char line[512], cur[300] = ""; uint8_t *buf = NULL; long len = 0;
    int blocks = 0, bad = 0; long tris = 0, tri_diff = 0; char ex[300] = "";
    while (fgets(line, sizeof line, df)) {
        char *q = strstr(line, " off "); if (!q) continue;
        long off, end; unsigned knoten; int n;
        if (sscanf(q, " off %ld ende %ld knoten %u dreiecke %d", &off, &end, &knoten, &n) != 4) continue;
        char arch[300]; snprintf(arch, sizeof arch, "%.*s", (int)(q - line), line);
        if (strcmp(arch, cur)) { free(buf); buf = asw_bytes_glob(assets, arch, &len); snprintf(cur, sizeof cur, "%s", arch); }
        if (!buf) { printf("   Datei fehlt: %s\n", arch); for (int k = 0; k < n; k++) if (!fgets(line, sizeof line, df)) break; continue; }
        g_rd = buf; g_rd_len = len; g_rd_pos = off + (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1' ? 2 : 0);
        g_heap = 0x8c900000u;
        blocks++;
        uint32_t sp_save = C.r[15]; int failed = 0;
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; failed = 1;
            bad++; if (!ex[0]) snprintf(ex, sizeof ex, "ROM-Leser meldet Fehler: %s", g_rom_err_msg); }
        if (!failed) {
            uint32_t ia[1] = { 1 };
            rom_call(0x8c0bc3c0u, ia, 1, 0, 0);
            g_rom_err_armed = 0;
        }
        unsigned rk = RD16(&C, 0x8c2402d8u); int rn = RD16(&C, 0x8c2402e8u);
        const char *nm = strrchr(arch, '\\'); nm = nm ? nm + 1 : arch;
        printf("   %-28s Knoten ROM %u Port %u; Dreiecke ROM %d Port %d; Ende ROM %ld Port %ld\n", nm, rk, knoten, rn, n, g_rd_pos, end);
        if (failed || rk != knoten || rn != n || g_rd_pos != end) { bad++; if (!ex[0]) snprintf(ex, sizeof ex, "%s: Kopf/Ende verschieden", nm); }
        uint32_t lst = RD32(&C, 0x8c2402ecu);
        for (int k = 0; k < n; k++) {
            if (!fgets(line, sizeof line, df)) break;
            unsigned v[5]; if (sscanf(line, " %u %u %u %u %u", &v[0], &v[1], &v[2], &v[3], &v[4]) != 5) continue;
            tris++;
            if (failed || k >= rn) { tri_diff++; continue; }
            for (int f = 0; f < 5; f++) {
                unsigned r = RD16(&C, lst + 10u * (uint32_t)k + 2u * (uint32_t)f);
                if (r != v[f]) { tri_diff++; if (!ex[0]) snprintf(ex, sizeof ex, "%s Dreieck %d Feld %d: ROM %u Port %u", nm, k, f, r, v[f]); break; }
            }
        }
    }
    fclose(df); free(buf);
    printf("   GBSP: %d Bloecke, %ld Bodendreiecke verglichen, %ld verschieden\n", blocks, tris, tri_diff);
    return report("FUN_8c0bc3c0 GBSP-Baum + Bodenliste", bad + tri_diff, 0, ex);
}

/* (1218) BSPG: ROM FUN_8c0bbaa0 (36-byte polygon records at *0x8c152514,
 * count 0x8c2e3510; +0x04 sub-polygon count, +0x0c pointer array, each
 * pointing at a u32 vertex count followed by the vertices) against the
 * port's bspg_parse (HH_BSPG_DUMP): end offset, counts and an FNV-1a hash
 * over the raw vertex bits per polygon. */
static int t_bspg(const char *assets, const char *dump)
{
    FILE *df = fopen(dump, "r");
    if (!df) { printf("BSPG-Leser                         UEBERSPRUNGEN (%s fehlt; HH_BSPG_DUMP im Spiel erzeugen)\n", dump); return 1; }
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    char line[512], cur[300] = ""; uint8_t *buf = NULL; long len = 0;
    int blocks = 0, bad = 0; long polys = 0, pdiff = 0, verts = 0; char ex[300] = "";
    while (fgets(line, sizeof line, df)) {
        char *q = strstr(line, " off "); if (!q) continue;
        long off, end; int n;
        if (sscanf(q, " off %ld ende %ld polygone %d", &off, &end, &n) != 3) continue;
        char arch[300]; snprintf(arch, sizeof arch, "%.*s", (int)(q - line), line);
        if (strcmp(arch, cur)) { free(buf); buf = asw_bytes_glob(assets, arch, &len); snprintf(cur, sizeof cur, "%s", arch); }
        if (!buf) { for (int k = 0; k < n; k++) if (!fgets(line, sizeof line, df)) break; continue; }
        g_rd = buf; g_rd_len = len; g_rd_pos = off + (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1' ? 2 : 0);
        g_heap = 0x8c900000u; blocks++;
        uint32_t sp_save = C.r[15]; int failed = 0;
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; failed = 1; bad++;
            if (!ex[0]) snprintf(ex, sizeof ex, "ROM-Leser meldet Fehler: %s", g_rom_err_msg); }
        if (!failed) { uint32_t ia[1] = { 1 }; rom_call(0x8c0bbaa0u, ia, 1, 0, 0); g_rom_err_armed = 0; }
        int rn = RD16(&C, 0x8c2e3510u);
        uint32_t base = RD32(&C, 0x8c152514u);
        const char *nm = strrchr(arch, '\\'); nm = nm ? nm + 1 : arch;
        printf("   %-28s Polygone ROM %d Port %d; Ende ROM %ld Port %ld\n", nm, rn, n, g_rd_pos, end);
        if (failed || rn != n || g_rd_pos != end) { bad++; if (!ex[0]) snprintf(ex, sizeof ex, "%s: Kopf/Ende verschieden", nm); }
        for (int k = 0; k < n; k++) {
            if (!fgets(line, sizeof line, df)) break;
            int pns; long pnv; unsigned ph;
            if (sscanf(line, " %d %ld %x", &pns, &pnv, &ph) != 3) continue;
            polys++;
            if (failed || k >= rn) { pdiff++; continue; }
            uint32_t P = base + 36u * (uint32_t)k;   /* ((k<<3)+k)<<2 */
            if (k == 0 && getenv("BENCH_BSPG_RAW")) {
                printf("   Satz 0 von %s:", nm); for (int w = 0; w < 11; w++) printf(" %08x", RD32(&C, P + 4u * (uint32_t)w)); printf("\n");
                uint32_t a0 = RD32(&C, P + 0xc); printf("   *(+0x0c):"); for (int w = 0; w < 4; w++) printf(" %08x", RD32(&C, a0 + 4u * (uint32_t)w)); printf("\n");
                uint32_t v0 = RD32(&C, a0); printf("   *(*(+0x0c)) -8..: "); for (int w = -2; w < 4; w++) printf(" %08x", RD32(&C, v0 + 4u * (uint32_t)w)); printf("  Port: Teile %d Ecken %ld\n", pns, pnv);
            }
            int ns = RD16(&C, P + 4); uint32_t arr = RD32(&C, P + 0xc);
            uint32_t h = 2166136261u; long nv = 0;
            for (int sp = 0; sp < ns; sp++) {
                uint32_t vp = RD32(&C, arr + 4u * (uint32_t)sp);
                long cnt = (long)RD32(&C, vp); vp += 4;   /* the array points AT the u32 count */
                if (cnt < 0 || cnt > 4096) { nv = -1; break; }
                nv += cnt;
                for (long w = 0; w < cnt * 3; w++) { uint32_t b = RD32(&C, vp + 4u * (uint32_t)w);
                    for (int y = 0; y < 4; y++) { h ^= (b >> (8 * y)) & 0xffu; h *= 16777619u; } }
            }
            verts += nv;
            if (ns != pns || nv != pnv || h != ph) { pdiff++;
                if (!ex[0]) snprintf(ex, sizeof ex, "%s Polygon %d: Teile ROM %d Port %d, Ecken ROM %ld Port %ld, Hash %08x/%08x", nm, k, ns, pns, nv, pnv, h, ph); }
        }
    }
    fclose(df); free(buf);
    printf("   BSPG: %d Bloecke, %ld Polygone (%ld Ecken) verglichen, %ld verschieden\n", blocks, polys, verts, pdiff);
    return report("FUN_8c0bbaa0 BSPG-Kollisionspolygone", bad + pdiff, 0, ex);
}

/* (1219) ROAS: ROM FUN_8c0ba8d8(record, handle) against the port's
 * roas_parse_node (HH_ROAS_DUMP).  Record (108 bytes): +0x00 u16 point
 * count, +0x04 points, +0x08..+0x14 2BOX; header bytes in file order go to
 * +0x24 (u8), +0x26..+0x2e (5 x u16), +0x30..+0x32 (u8), then the 5 x 3
 * lane-category bytes to 92 + 3*lane + (2 - c).  The ROM then sets the
 * category flags +0x33+k from record byte 92+3l+(2-k) = FILE byte k, and
 * +0x36 = how many -- checked against the port's reading in (1204):
 * category c = file byte c of each lane. */
static int t_roas(const char *assets, const char *dump)
{
    FILE *df = fopen(dump, "r");
    if (!df) { printf("ROAS-Leser                         UEBERSPRUNGEN (%s fehlt; HH_ROAS_DUMP im Spiel erzeugen)\n", dump); return 1; }
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    static const int hoff[29] = { 0x24, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x32,
        94, 93, 92, 97, 96, 95, 100, 99, 98, 103, 102, 101, 106, 105, 104 };
    const uint32_t REC = 0x8c270000u;
    char line[1024], cur[300] = ""; uint8_t *buf = NULL; long len = 0;
    int nodes = 0, d_end = 0, d_head = 0, d_pts = 0, d_box = 0, d_cat = 0; char ex[300] = "";
    while (fgets(line, sizeof line, df)) {
        char *q = strstr(line, " off "); if (!q) continue;
        long off, end; int np, hb; unsigned ph; float bb[4];
        if (sscanf(q, " off %ld ende %ld punkte %d hash %x box %d %f %f %f %f", &off, &end, &np, &ph, &hb, &bb[0], &bb[1], &bb[2], &bb[3]) != 9) continue;
        unsigned hd[29]; char *k = strstr(q, " kopf"); if (!k) continue; k += 5;
        int ok = 1; for (int i = 0; i < 29; i++) { int used; if (sscanf(k, " %u%n", &hd[i], &used) != 1) { ok = 0; break; } k += used; }
        if (!ok) continue;
        char arch[300]; snprintf(arch, sizeof arch, "%.*s", (int)(q - line), line);
        if (strcmp(arch, cur)) { free(buf); buf = asw_bytes_glob(assets, arch, &len); snprintf(cur, sizeof cur, "%s", arch); }
        if (!buf) continue;
        g_rd = buf; g_rd_len = len; g_rd_pos = off + (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1' ? 2 : 0);
        g_heap = 0x8c900000u;
        for (int i = 0; i < 108; i++) WR8(&C, REC + (uint32_t)i, 0);
        nodes++;
        uint32_t sp_save = C.r[15];
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; d_end++;
            if (!ex[0]) snprintf(ex, sizeof ex, "ROM-Leser meldet Fehler: %s", g_rom_err_msg); continue; }
        uint32_t ia[2] = { REC, 1 }; rom_call(0x8c0ba8d8u, ia, 2, 0, 0); g_rom_err_armed = 0;
        if (g_rd_pos != end) { d_end++; if (!ex[0]) snprintf(ex, sizeof ex, "Ende ROM %ld Port %ld", g_rd_pos, end); }
        for (int i = 0; i < 29; i++) if (RD8(&C, REC + (uint32_t)hoff[i]) != hd[i]) {
            d_head++; if (!ex[0]) snprintf(ex, sizeof ex, "Kopfbyte %d (+0x%02x): ROM %u Port %u", i, hoff[i], RD8(&C, REC + (uint32_t)hoff[i]), hd[i]); break; }
        int rnp = RD16(&C, REC); uint32_t pp = RD32(&C, REC + 4), h = 2166136261u;
        for (int w = 0; w < rnp * 3; w++) { uint32_t b = RD32(&C, pp + 4u * (uint32_t)w); for (int y = 0; y < 4; y++) { h ^= (b >> (8 * y)) & 0xffu; h *= 16777619u; } }
        if (rnp != np || (np && h != ph)) { d_pts++; if (!ex[0]) snprintf(ex, sizeof ex, "Punkte ROM %d Port %d", rnp, np); }
        if (hb) for (int i = 0; i < 4; i++) if (sh4_rf(REC + 8 + 4u * (uint32_t)i) != bb[i]) { d_box++; if (!ex[0]) snprintf(ex, sizeof ex, "2BOX[%d] ROM %g Port %g", i, sh4_rf(REC + 8 + 4u * (uint32_t)i), bb[i]); break; }
        /* the port's reading (1204): category c present when file byte 14+3l+c != 0 for some lane l < nl */
        int nl = (int)hd[0], pc[3] = { 0, 0, 0 }, npres = 0;
        for (int l = 0; l < nl && l < 5; l++) for (int c = 0; c < 3; c++) if (hd[14 + 3 * l + c]) pc[c] = 1;
        for (int c = 0; c < 3; c++) npres += pc[c];
        for (int c = 0; c < 3; c++) if ((RD8(&C, REC + 0x33u + (uint32_t)c) != 0) != pc[c]) {
            d_cat++; if (!ex[0]) snprintf(ex, sizeof ex, "Kategorie %d: ROM-Flagge %u, Port-Lesart %d", c, RD8(&C, REC + 0x33u + (uint32_t)c), pc[c]); break; }
        if (RD8(&C, REC + 0x36) != npres) { d_cat++; if (!ex[0]) snprintf(ex, sizeof ex, "Kategoriezahl ROM %u Port %d", RD8(&C, REC + 0x36), npres); }
    }
    fclose(df); free(buf);
    printf("   ROAS: %d Knoten; verschieden: Ende %d, Kopf %d, Punkte %d, 2BOX %d, Kategorien %d\n", nodes, d_end, d_head, d_pts, d_box, d_cat);
    return report("FUN_8c0ba8d8 ROAS-Strassenknoten", d_end + d_head + d_pts + d_box + d_cat, 0, ex);
}

/* ---- (1220) .AOB: run the ROM model loader FUN_8c0bfd46(dir, name, type)
 * on a real file and record, per tag, how many bytes the ROM reads.  Hooks:
 * FUN_8c0a1ff8 (open: path from RAM -> a file found by its NAME under
 * assets/), FUN_8c0a22ec (close).  The fread hook attributes bytes to the
 * last 4-byte read that looked like a tag. */
static char g_aob_dir[512];
static int  g_trace_on;
static char g_tag_cur[5];
#define MAXTAGS 128
static struct { char tag[5]; long bytes, hits; } g_tagstat[MAXTAGS]; static int g_ntag;
/* (1221) per-file sums of the data the ROM reads for POIN/UVVE/ARGB/NVER
 * (the 2-byte count after each tag skipped), same form as HH_AOB_SUM */
static const char *g_sum_tags[5] = { "POIN", "UVVE", "ARGB", "NVER", "3DTM" };
static long g_sum_n[6]; static uint32_t g_sum_h[6]; static int g_in_psys;   /* [5] = 3DTM inside PSYS..PSYE */ static int g_sum_cur = -1, g_sum_skip;
static void sum_reset(void) { g_in_psys = 0; for (int i = 0; i < 6; i++) { g_sum_n[i] = 0; g_sum_h[i] = 2166136261u; } g_sum_cur = -1; }
/* (1222) SIND corners resolved the ROM way: each corner's (vertex, uv)
 * index is local to its OWN object (OBJS..OBJE, as the ROM loader reads it).
 * Collected per object from the bytes the ROM reads, hashed per corner in
 * file order: position (12 bytes) + uv (8 bytes), 0xEE-marker if outside. */
static uint8_t *g_ob_poin, *g_ob_uv, *g_ob_sind, *g_ob_argb; static long g_ob_np, g_ob_nu, g_ob_ns, g_ob_na, g_ob_cap;
static uint32_t g_col_h; static long g_col_bad;
static uint8_t g_first_uv[8]; static int g_have_first_uv;
static int g_ob_tag = -1, g_ob_skip; static uint32_t g_crn_h; static long g_crn_n, g_crn_vbad, g_crn_ubad;
static void ob_push(uint8_t **buf, long *len, const uint8_t *b, long n)
{
    if (!*buf) { g_ob_cap = 1 << 22; g_ob_poin = malloc(g_ob_cap); g_ob_uv = malloc(g_ob_cap); g_ob_sind = malloc(g_ob_cap); g_ob_argb = malloc(g_ob_cap); }
    if (*len + n <= g_ob_cap) { memcpy(*buf + *len, b, n); *len += n; }
}
static void crn_byte(uint8_t v) { g_crn_h ^= v; g_crn_h *= 16777619u; }
static void ob_flush(void)
{
    if (getenv("BENCH_OBJ_TRACE") && (g_ob_np || g_ob_ns)) {   /* (1227) per object */
        static int on = 0; uint32_t hp = 2166136261u, hs = 2166136261u;
        for (long k = 0; k < g_ob_np; k++) { hp ^= g_ob_poin[k]; hp *= 16777619u; }
        for (long k = 0; k < g_ob_ns; k++) { hs ^= g_ob_sind[k]; hs *= 16777619u; }
        printf("OBJ %d POIN %ld %08x ECKEN %ld\n", on++, g_ob_np / 12, hp, g_ob_ns / 6);
    }
    for (long k = 0; k + 6 <= g_ob_ns; k += 6) {
        uint16_t v, u; memcpy(&v, g_ob_sind + k, 2); memcpy(&u, g_ob_sind + k + 2, 2);
        if ((long)v * 12 + 12 <= g_ob_np) for (int y = 0; y < 12; y++) crn_byte(g_ob_poin[v * 12 + y]);
        else { crn_byte(0xEE); g_crn_vbad++; }
        if ((long)u * 8 + 8 <= g_ob_nu) for (int y = 0; y < 8; y++) crn_byte(g_ob_uv[u * 8 + y]);
        else { for (int y = 0; y < 8; y++) crn_byte(g_first_uv[y]); g_crn_ubad++; }   /* the port's clamp to uv 0 */
        { uint16_t ci; memcpy(&ci, g_ob_sind + k + 4, 2);   /* (1224) colour, local to the own object's ARGB */
          if ((long)ci * 4 + 4 <= g_ob_na) for (int y = 0; y < 4; y++) { g_col_h ^= g_ob_argb[ci * 4 + y]; g_col_h *= 16777619u; }
          else { g_col_h ^= 0xEE; g_col_h *= 16777619u; g_col_bad++; } }
        g_crn_n++;
    }
    g_ob_np = g_ob_nu = g_ob_ns = g_ob_na = 0;
}
static void crn_reset(void) { memset(g_first_uv, 0, 8); g_have_first_uv = 0; g_col_h = 2166136261u; g_col_bad = 0; g_ob_na = 0; g_ob_np = g_ob_nu = g_ob_ns = 0; g_ob_tag = -1; g_crn_h = 2166136261u; g_crn_n = g_crn_vbad = g_crn_ubad = 0; }
static void ob_account(const uint8_t *b, long n, int is_tag)
{
    if (is_tag) {
        if (!memcmp(b, "OBJS", 4) || !memcmp(b, "OBJE", 4)) { ob_flush(); g_ob_tag = -1; return; }
        g_ob_tag = !memcmp(b, "POIN", 4) ? 0 : !memcmp(b, "UVVE", 4) ? 1 : !memcmp(b, "SIND", 4) ? 2 : !memcmp(b, "ARGB", 4) ? 3 : -1;
        g_ob_skip = 2; return;
    }
    if (g_ob_tag < 0) return;
    long k = 0; while (g_ob_skip && k < n) { g_ob_skip--; k++; }
    if (k >= n) return;
    if (g_ob_tag == 0) ob_push(&g_ob_poin, &g_ob_np, b + k, n - k);
    else if (g_ob_tag == 1) { ob_push(&g_ob_uv, &g_ob_nu, b + k, n - k);
        if (!g_have_first_uv && g_ob_nu >= 8) { memcpy(g_first_uv, g_ob_uv, 8); g_have_first_uv = 1; } }
    else if (g_ob_tag == 3) ob_push(&g_ob_argb, &g_ob_na, b + k, n - k);
    else ob_push(&g_ob_sind, &g_ob_ns, b + k, n - k);
}
static void tag_account(const uint8_t *b, long n)
{
    if (!g_trace_on) return;
    { int ist = (n == 4); if (ist) for (int k = 0; k < 4; k++) { uint8_t ch = b[k]; if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) ist = 0; }
      ob_account(b, n, ist); }
    if (g_sum_cur >= 0 && !(n == 4 && b[0] >= '0' && b[0] <= 'Z' && b[1] >= '0' && b[1] <= 'Z' && b[2] >= '0' && b[2] <= 'Z' && b[3] >= '0' && b[3] <= 'Z')) {
        for (long k = 0; k < n; k++) { if (g_sum_skip) { g_sum_skip--; continue; }
            g_sum_h[g_sum_cur] ^= b[k]; g_sum_h[g_sum_cur] *= 16777619u; g_sum_n[g_sum_cur]++; }
    }
    if (n == 4) { g_sum_cur = -1; for (int i = 0; i < 5; i++) if (!memcmp(b, g_sum_tags[i], 4)) { g_sum_cur = (i == 4 && g_in_psys) ? 5 : i; g_sum_skip = i == 4 ? 0 : 2; }
        if (!memcmp(b, "PSYS", 4)) g_in_psys = 1; else if (!memcmp(b, "PSYE", 4)) g_in_psys = 0; }
    if (n == 4) {
        int ok = 1; for (int k = 0; k < 4; k++) { uint8_t ch = b[k]; if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) ok = 0; }
        if (ok) { memcpy(g_tag_cur, b, 4); g_tag_cur[4] = 0;
            if (getenv("BENCH_TAG_TRACE")) fprintf(stderr, "[tag] %s @%ld\n", g_tag_cur, g_rd_pos);
            int i = 0; for (; i < g_ntag; i++) if (!strcmp(g_tagstat[i].tag, g_tag_cur)) break;
            if (i == g_ntag && g_ntag < MAXTAGS) { snprintf(g_tagstat[i].tag, 5, "%s", g_tag_cur); g_ntag++; }
            if (i < g_ntag) g_tagstat[i].hits++;
            return; }
    }
    for (int i = 0; i < g_ntag; i++) if (!strcmp(g_tagstat[i].tag, g_tag_cur)) { g_tagstat[i].bytes += n; return; }
}
static uint8_t *g_open_buf;
static void hk_fopen(SH4 *c)
{
    char path[256]; int k = 0;
    for (; k < 255; k++) { path[k] = (char)RD8(c, c->r[4] + (uint32_t)k); if (!path[k]) break; }
    path[k] = 0;
    const char *b = strrchr(path, '\\'); b = b ? b + 1 : path;
    char ub[256]; int ui = 0; for (; b[ui] && ui < 255; ui++) ub[ui] = (char)toupper((unsigned char)b[ui]); ub[ui] = 0;
    char pat[700]; snprintf(pat, sizeof pat, "%s/%s", g_aob_dir, ub);
    long len = 0; free(g_open_buf); g_open_buf = slurp(pat, &len);
    if (getenv("BENCH_OPEN_TRACE")) fprintf(stderr, "[bench] Oeffnen '%s' -> %s %s\n", path, pat, g_open_buf ? "gefunden" : "FEHLT");
    if (!g_open_buf) { c->r[0] = 0; return; }
    g_rd = g_open_buf; g_rd_len = len; g_rd_pos = 0; c->r[0] = 1;
}
static void hk_fclose(SH4 *c) { c->r[0] = 0; }
static void hk_ret0(SH4 *c) { c->r[0] = 0; }   /* (1230) FUN_8c0203cc: clip cache lookup -> "not loaded" */
/* (1227) FUN_8c0a25e4(handle, offset, whence): fseek -- the .ASW static
 * object reader skips BBOX (24 bytes) with it.  0 = SET, 1 = CUR, 2 = END. */
static void hk_fseek(SH4 *c)
{
    long off = (long)(int32_t)c->r[5];
    if (c->r[6] == 0) g_rd_pos = off; else if (c->r[6] == 1) g_rd_pos += off; else g_rd_pos = g_rd_len + off;
    if (g_rd_pos < 0) g_rd_pos = 0;
    if (g_rd_pos > g_rd_len) g_rd_pos = g_rd_len;
    c->r[0] = 0;
}
/* the game's string builder (FUN_8c0dd362 clear, FUN_8c0dd2f2 append,
 * FUN_8c0dd390 c-string): one host-side buffer mirrored into RAM */
#define SB_RAM 0x8ce80000u
static char g_sb[1024];
static void sb_sync(SH4 *c) { size_t n = strlen(g_sb); for (size_t k = 0; k <= n; k++) WR8(c, SB_RAM + (uint32_t)k, (uint8_t)g_sb[k]); }
static void hk_sb_clear(SH4 *c)  { g_sb[0] = 0; sb_sync(c); c->r[0] = SB_RAM; }
static void hk_sb_append(SH4 *c)
{
    size_t n = strlen(g_sb);
    for (int k = 0; n + 1 < sizeof g_sb; k++) { char ch = (char)RD8(c, c->r[5] + (uint32_t)k); if (!ch) break; g_sb[n++] = ch; }
    g_sb[n] = 0; sb_sync(c); c->r[0] = SB_RAM;
}
static void hk_sb_str(SH4 *c)    { sb_sync(c); c->r[0] = SB_RAM; }
/* FUN_8c0a1ec0(size): malloc wrapper (counts at 0x8c151870, then the library
 * malloc through an unset pointer) -> the bump allocator */
static void hk_free(SH4 *c) { (void)c; }   /* FUN_8c0a1ef4: free wrapper */
static void hk_malloc(SH4 *c) { uint32_t sz = (c->r[4] + 31) & ~31u; if (g_heap + sz > 0x8ccf0000u) { fprintf(stderr, "[bench] Zuteiler voll\n"); exit(3); } c->r[0] = sz ? g_heap : 0; g_heap += sz; }

static uint32_t g_load_entry = 0x8c0bfd46u;   /* (1227) BENCH_ASW: FUN_8c0bc854 */
static int t_aob(const char *file)
{
    char dir[512]; snprintf(dir, sizeof dir, "%s", file);
    char *sl = strrchr(dir, '/'); if (!sl) return 1; *sl = 0;
    snprintf(g_aob_dir, sizeof g_aob_dir, "%s", dir);
    char name[128]; snprintf(name, sizeof name, "%s", sl + 1);
    char *dot = strrchr(name, '.'); if (dot) *dot = 0;
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a25e4u, hk_fseek); sh4_hook(0x8c0203ccu, hk_ret0);
    sh4_hook(0x8c0dd362u, hk_sb_clear); sh4_hook(0x8c0dd2f2u, hk_sb_append); sh4_hook(0x8c0dd390u, hk_sb_str);
    sh4_hook(0x8c0a1ec0u, hk_malloc); sh4_hook(0x8c0a1ef4u, hk_free);
    sh4_hook(0x8c09bfa0u, hk_alloc); sh4_hook(0x8c09c008u, hk_alloc); sh4_hook(0x8c09c074u, hk_alloc);   /* sibling pool allocators */
    WR8(&C, SCR, 0);                                   /* empty directory */
    for (int k = 0; name[k] || !k; k++) { WR8(&C, SCR + 0x40 + (uint32_t)k, (uint8_t)name[k]); if (!name[k]) break; }
    WR8(&C, SCR + 0x40 + (uint32_t)strlen(name), 0);
    /* (1229) whole worlds need ~10 MB: start above the ROM's highest global
     * (0x8c311020) instead of 0x8c900000, which ran into SCR on FACTORYAREA */
    g_heap = 0x8c320000u; g_trace_on = 1; g_tag_cur[0] = 0; sum_reset(); crn_reset();
    /* (1229) the texture-animation registry FUN_8c0eab48 appends to
     * (capacity 0x8c2dfb40, count 0x8c2dfb44, array 0x8c2dfb48) -- the game
     * sets it up at start; without it FACTORYAREA stops at byte 598 407. */
    WR32(&C, 0x8c2dfb40u, 8192); WR32(&C, 0x8c2dfb44u, 0); WR32(&C, 0x8c2dfb48u, 0x8cd00000u);
    uint32_t sp_save = C.r[15];
    g_rom_err_armed = 1;
    if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; g_trace_on = 0;
        for (char *q = g_rom_err_msg; *q; q++) if (*q == '\n') *q = ' ';
        printf("   %s: ROM-Fehlermeldung: %s (bei Byte %ld von %ld)\n", name, g_rom_err_msg, g_rd_pos, g_rd_len);
        ob_flush();
        printf("ROMSUM %s.%s POIN %ld %08x UVVE %ld %08x ARGB %ld %08x NVER %ld %08x ECKE %ld %08x 3DTM %ld %08x E3DT %ld %08x FARB %ld %08x\n", name, g_load_entry == 0x8c0bfd46u ? "AOB" : g_load_entry == 0x8c0bcf24u ? "AOA" : "ASW",
               g_sum_n[0], g_sum_h[0], g_sum_n[1], g_sum_h[1], g_sum_n[2], g_sum_h[2], g_sum_n[3], g_sum_h[3], g_crn_n, g_crn_h, g_sum_n[4], g_sum_h[4], g_sum_n[5], g_sum_h[5], g_crn_n, g_col_h);
        if (g_crn_vbad || g_crn_ubad || g_col_bad) printf("   %s: Ecken ausserhalb des eigenen Objekts: Position %ld, UV %ld, Farbe %ld\n", name, g_crn_vbad, g_crn_ubad, g_col_bad);
        return g_rd_pos >= g_rd_len - 64; }
    uint32_t ia[4] = { SCR, SCR + 0x40, 0, 0 };
    if (g_load_entry == 0x8c0bcf24u) {   /* (1230) .AOA: (record, dir, name, 0) */
        for (uint32_t k = 0; k < 0x400; k += 4) WR32(&C, 0x8ccf8000u + k, 0);
        ia[0] = 0x8ccf8000u; ia[1] = SCR; ia[2] = SCR + 0x40; ia[3] = 0;
        /* the parent object's node count (record+4, u16) must equal NUM_'s
         * second u16 (0x8c0bd2c4..d2d2) -- take it from the file itself */
        long fl = 0; uint8_t *fb = slurp(file, &fl);
        for (long k = 0; fb && k + 8 <= fl; k++) if (!memcmp(fb + k, "NUM_", 4)) { uint16_t nn; memcpy(&nn, fb + k + 6, 2); WR16(&C, 0x8ccf8004u, nn); break; }
        free(fb);
    }
    rom_call(g_load_entry, ia, g_load_entry == 0x8c0bfd46u ? 3 : g_load_entry == 0x8c0bcf24u ? 4 : 2, 0, 0);
    g_rom_err_armed = 0; g_trace_on = 0;
    printf("   %s: ROM las %ld von %ld Bytes (Nullzeiger-Aufrufe mit 0 beantwortet: %lu)\n", name, g_rd_pos, g_rd_len, sh4_null_calls);
    ob_flush();
    printf("ROMSUM %s.%s POIN %ld %08x UVVE %ld %08x ARGB %ld %08x NVER %ld %08x ECKE %ld %08x 3DTM %ld %08x E3DT %ld %08x FARB %ld %08x\n", name, g_load_entry == 0x8c0bfd46u ? "AOB" : g_load_entry == 0x8c0bcf24u ? "AOA" : "ASW",
           g_sum_n[0], g_sum_h[0], g_sum_n[1], g_sum_h[1], g_sum_n[2], g_sum_h[2], g_sum_n[3], g_sum_h[3], g_crn_n, g_crn_h, g_sum_n[4], g_sum_h[4], g_sum_n[5], g_sum_h[5], g_crn_n, g_col_h);
    if (g_crn_vbad || g_crn_ubad || g_col_bad) printf("   %s: Ecken ausserhalb des eigenen Objekts: Position %ld, UV %ld, Farbe %ld\n", name, g_crn_vbad, g_crn_ubad, g_col_bad);
    return g_rd_pos == g_rd_len;
}

/* (1223) FUN_8c011236(out, a, b): the matrix product the particle emitter
 * uses for "emitter 3DTM x node world matrix" (FUN_8c0cae12 0x8c0caeba).
 * Checked against the port's row-vector 3x4 product (particle_fx.c
 * mul_3x4_local, aob_loader.c/object.c mul_3x4): out = a (x) b. */
static void port_mul34(float o[12], const float a[12], const float b[12])
{
    o[0]  = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];   o[1]  = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];   o[2]  = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    o[4]  = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];   o[5]  = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];   o[6]  = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    o[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];  o[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];  o[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    o[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    o[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    o[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
}
static int t_mat(void)
{
    const uint32_t A = SCR + 0x100, B = SCR + 0x140, O = SCR + 0x180;
    double worst = 0; char ex[200] = "";
    dc_srand(777);
    for (int t = 0; t < 2000; t++) {
        float a[12], b[12], o[12], r[12];
        for (int i = 0; i < 12; i++) { a[i] = (float)(dc_frand() * 4 - 2); b[i] = (float)(dc_frand() * 4 - 2); }
        if (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1') { float tq[12]; memcpy(tq, a, sizeof tq); memcpy(a, b, sizeof tq); memcpy(b, tq, sizeof tq); }
        for (int i = 0; i < 12; i++) { sh4_wf(A + 4u * i, a[i]); sh4_wf(B + 4u * i, b[i]); sh4_wf(O + 4u * i, 0); }
        if (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1') { float tq[12]; memcpy(tq, a, sizeof tq); memcpy(a, b, sizeof tq); memcpy(b, tq, sizeof tq); }
        uint32_t ia[3] = { O, A, B }; rom_call(0x8c011236u, ia, 3, 0, 0);
        for (int i = 0; i < 12; i++) r[i] = sh4_rf(O + 4u * i);
        port_mul34(o, a, b);
        for (int i = 0; i < 12; i++) { double d = fabs((double)r[i] - o[i]); if (d > worst) { worst = d; snprintf(ex, sizeof ex, "Element %d: ROM %g Port %g", i, r[i], o[i]); } }
    }
    return report("FUN_8c011236 Matrixprodukt a(x)b", worst, 1e-5, ex);
}

/* (1314) FUN_8c09a69c(m, x, y, z): the Euler 3x3 the bike's wheel and
 * handlebar nodes get (object.c bike_pose_nodes / bk_euler, (1312)),
 * the same terms as the object root 0x8c011434.  The translation
 * m[3]/m[7]/m[11] must stay untouched.  BENCH_BREAK=1 swaps x and z on the
 * port side (the control). */
static void port_euler(float m[12], float a, float b, float c)
{
    float sa = sinf(a), ca = cosf(a), sb = sinf(b), cb = cosf(b), sc = sinf(c), cc = cosf(c);
    m[0] = cb * cc;                m[1] = cb * sc;                m[2] = -sb;
    m[4] = sa * sb * cc - ca * sc; m[5] = sa * sb * sc + ca * cc; m[6] = sa * cb;
    m[8] = ca * sb * cc + sa * sc; m[9] = ca * sb * sc - sa * cc; m[10] = ca * cb;
}
static int t_euler(void)
{
    const uint32_t O = SCR + 0x200;
    double worst = 0; char ex[200] = ""; int tbad = 0;
    int swp = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
    dc_srand(4242);
    for (int t = 0; t < 3000; t++) {
        float ang[3], r[12], o[12];
        for (int i = 0; i < 3; i++) ang[i] = (float)(dc_frand() * 6.2831853 - 3.1415927);
        for (int i = 0; i < 12; i++) sh4_wf(O + 4u * i, 1000.0f + i);
        uint32_t ia[1] = { O };
        rom_call(0x8c09a69cu, ia, 1, ang, 3);
        for (int i = 0; i < 12; i++) r[i] = sh4_rf(O + 4u * i);
        if (r[3] != 1003.0f || r[7] != 1007.0f || r[11] != 1011.0f) tbad++;
        if (swp) port_euler(o, ang[2], ang[1], ang[0]); else port_euler(o, ang[0], ang[1], ang[2]);
        static const int k[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };
        for (int j = 0; j < 9; j++) { double d = fabs((double)r[k[j]] - o[k[j]]);
            if (d > worst) { worst = d; snprintf(ex, sizeof ex, "Element %d bei (%.3f %.3f %.3f): ROM %g Port %g", k[j], ang[0], ang[1], ang[2], r[k[j]], o[k[j]]); } }
    }
    if (tbad) printf("   FUN_8c09a69c: Translation in %d von 3000 Faellen veraendert\n", tbad);
    return report("FUN_8c09a69c Euler-Drehung", tbad ? 1e9 : worst, 1e-5, ex);
}

/* (1326) FUN_8c09a1a0(matrix, {pos[3], rot[3]}): the object constructor
 * FUN_8c09934a builds obj+8 with THIS, not FUN_8c09a69c; its argument is
 * {rot[3], pos[3]} (measured: the second triple lands in the translation).  Compared against the port's Euler terms;
 * BENCH_SPAWNMAT=1, also prints the S52 bomb case's (0, -pi/2, 0.724). */
static int t_spawnmat(void)
{
    const uint32_t O = SCR + 0x200, P = SCR + 0x300;
    double worst = 0, worst_t = 0; char ex[200] = "";
    dc_srand(777);
    for (int t = 0; t < 2001; t++) {
        float in[6], r[12], o[12];
        for (int i = 0; i < 3; i++) in[i] = (float)(dc_frand() * 2000.0 - 1000.0);
        for (int i = 3; i < 6; i++) in[i] = (float)(dc_frand() * 6.2831853 - 3.1415927);
        if (t == 2000) { in[3] = 0.0f; in[4] = -1.5707964f; in[5] = 0.724f; }
        for (int i = 0; i < 3; i++) { sh4_wf(P + 4u * i, in[3 + i]); sh4_wf(P + 12u + 4u * i, in[i]); }   /* {rot, pos} */
        for (int i = 0; i < 12; i++) sh4_wf(O + 4u * i, 0.0f);
        uint32_t ia[2] = { O, P };
        rom_call(0x8c09a1a0u, ia, 2, NULL, 0);
        for (int i = 0; i < 12; i++) r[i] = sh4_rf(O + 4u * i);
        {   /* (884): FUN_8c09a1a0(a, b, c) = Ez(c) * Ex(a) * Ey(b), with
             * E as the DC's row-vector elementals */
            float a = in[3], b = in[4], c = in[5];
            float X[9] = { 1, 0, 0, 0, cosf(a), sinf(a), 0, -sinf(a), cosf(a) };
            float Y[9] = { cosf(b), 0, -sinf(b), 0, 1, 0, sinf(b), 0, cosf(b) };
            float Z[9] = { cosf(c), sinf(c), 0, -sinf(c), cosf(c), 0, 0, 0, 1 };
            float ZX[9], M[9];
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
                ZX[i*3+j] = 0; for (int k2 = 0; k2 < 3; k2++) ZX[i*3+j] += Z[i*3+k2] * X[k2*3+j]; }
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) {
                M[i*3+j] = 0; for (int k2 = 0; k2 < 3; k2++) M[i*3+j] += ZX[i*3+k2] * Y[k2*3+j]; }
            for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) o[i*4+j] = M[i*3+j];
        }
        static const int k[9] = { 0, 1, 2, 4, 5, 6, 8, 9, 10 };
        for (int j = 0; j < 9; j++) { double d = fabs((double)r[k[j]] - o[k[j]]);
            if (d > worst) { worst = d; snprintf(ex, sizeof ex, "Element %d bei (%.3f %.3f %.3f): ROM %g Port %g", k[j], in[3], in[4], in[5], r[k[j]], o[k[j]]); } }
        double dt = fabs(r[3] - in[0]) + fabs(r[7] - in[1]) + fabs(r[11] - in[2]);
        if (dt > worst_t) worst_t = dt;
        if (t < 4 && getenv("BENCH_SPAWNMAT_DUMP"))
            printf("   PROBE %.6f %.6f %.6f : %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f %.6f\n", in[3], in[4], in[5],
                   r[0], r[1], r[2], r[4], r[5], r[6], r[8], r[9], r[10]);
        if (t == 2000) {
            printf("   Bombenkoffer (0, -pi/2, 0.724), ROM gegen Ez*Ex*Ey:\n");
            for (int i = 0; i < 3; i++)
                printf("     ROM  %8.4f %8.4f %8.4f | %8.2f   Port %8.4f %8.4f %8.4f\n",
                       r[4*i], r[4*i+1], r[4*i+2], r[4*i+3], o[4*i], o[4*i+1], o[4*i+2]);
        }
    }
    printf("   Translation: groesste Abweichung %g\n", worst_t);
    return report("FUN_8c09a1a0 Spawnmatrix = Ez*Ex*Ey", worst, 1e-5, ex);
}

/* (1333) FUN_8c08ad90, the pause menu's map open: where does camera slot 2
 * go?  Hooks FUN_8c033104 (eye) and FUN_8c0336c4 (target).  BENCH_MAPOPEN=1;
 * BENCH_MAPOPEN_SCALE / _POS="x:y:z" vary the input. */
static void hk_cam_eye(SH4 *c)
{
    printf("   FUN_8c033104(Platz %u, Auge %.3f %.3f %.3f)\n", c->r[4], sh4_f(c->fr[4]), sh4_f(c->fr[5]), sh4_f(c->fr[6]));
}
static void hk_cam_tgt(SH4 *c)
{
    uint32_t a = c->r[5];
    printf("   FUN_8c0336c4(Platz %u, Ziel %.3f %.3f %.3f)\n", c->r[4], sh4_rf(a), sh4_rf(a + 4), sh4_rf(a + 8));
}


static int t_mapopen(void)
{
    float scale = getenv("BENCH_MAPOPEN_SCALE") ? (float)atof(getenv("BENCH_MAPOPEN_SCALE")) : 1.0f;
    float pos[3] = { 1000.0f, 200.0f, -500.0f };
    if (getenv("BENCH_MAPOPEN_POS")) sscanf(getenv("BENCH_MAPOPEN_POS"), "%f:%f:%f", &pos[0], &pos[1], &pos[2]);
    const uint32_t OBJ = SCR + 0x400;
    for (int i = 0; i < 3; i++) sh4_wf(OBJ + 8u + 12u + 16u * i, pos[i]);   /* matrix translation, FUN_8c09aeb2 */
    WR32(0, 0x8c25abacu, OBJ);
    WR32(0, 0x8c14d78cu, 1);           /* one map */
    WR32(0, 0x8c14d790u, 0);           /* active 0 */
    sh4_wf(0x8c245678u, scale);
    sh4_hook(0x8c033104u, hk_cam_eye);
    sh4_hook(0x8c0336c4u, hk_cam_tgt);
    sh4_hook(0x8c08d114u, hk_ret0);
    sh4_hook(0x8c030adcu, hk_ret0);
    printf("FUN_8c08ad90 Held (%.1f %.1f %.1f) Massstab %.3f:\n", pos[0], pos[1], pos[2], scale);
    rom_call(0x8c08ad90u, NULL, 0, NULL, 0);
    printf("   Mitte 0x8c245e68 = %.3f %.3f %.3f, Zoom %.3f, 0x8c14d79c %.3f\n",
           sh4_rf(0x8c245e68u), sh4_rf(0x8c245e6cu), sh4_rf(0x8c245e70u), sh4_rf(0x8c14d7a0u), sh4_rf(0x8c14d79cu));
    return 1;
}

/* (1320) FUN_8c07c19c(xy, colour, angle, size): the lock-on reticle shape.
 * Its lines go through FUN_8c017850(a, b, col_a, col_b, width fr4, flag on
 * the stack); hooked here to print them.  BENCH_RETICLE="angle:size". */
static void hk_line(SH4 *c)
{
    uint32_t a = c->r[4], b = c->r[5];
    printf("   Linie (%.3f, %.3f, %.3f) -> (%.3f, %.3f, %.3f)  Farbe %08x/%08x  Breite %.2f\n",
           sh4_rf(a), sh4_rf(a + 4), sh4_rf(a + 8), sh4_rf(b), sh4_rf(b + 4), sh4_rf(b + 8),
           c->r[6], c->r[7], sh4_f(c->fr[4]));
}
static int t_reticle(const char *spec)
{
    float ang = 0.0f, size = 40.0f;
    sscanf(spec, "%f:%f", &ang, &size);
    float xy[4] = { 320.0f, 240.0f, 1.0f, 0.0f };
    for (int i = 0; i < 4; i++) sh4_wf(SCR + 4u * i, xy[i]);
    sh4_hook(0x8c017850u, hk_line);
    uint32_t ia[2] = { SCR, 0x80ff0000u };
    float fa[2] = { ang, size };
    printf("FUN_8c07c19c Winkel %.3f Groesse %.1f:\n", ang, size);
    rom_call(0x8c07c19cu, ia, 2, fa, 2);
    return 1;
}

/* ---- (1231) .AOA channel values: ROM sampler FUN_8c020158(segs, frame)
 * on the clip FUN_8c0bcf24 built, against the port's aoa_parse() (src/
 * aoa_loader.c, linked in; the three AHF calls are served from disk). */
#include "../src/aoa_loader.h"
static uint8_t *g_disk_buf; static long g_disk_len;
int game_ahf_find_entry(const char *path)
{
    free(g_disk_buf); g_disk_buf = slurp(path, &g_disk_len);
    return g_disk_buf != NULL;
}
int game_ahf_entry_size(void) { return (int)g_disk_len; }
void *game_ahf_entry_data(void) { return g_disk_buf; }
int video_60hz(void) { return !(getenv("BENCH_PAL") && getenv("BENCH_PAL")[0] == '1'); }   /* (1232) aoa_parse picks the take */
static uint32_t g_first36;
static void hk_alloc_track(SH4 *c)
{
    uint32_t want = c->r[5];
    hk_alloc(c);
    if (want == 36 && !g_first36) g_first36 = c->r[0];
}
static int t_aoa_values(const char *list)
{
    static char lst[1 << 20]; snprintf(lst, sizeof lst, "%s", list);
    long files = 0, vals = 0, bad = 0, skipped = 0; double worst = 0; char ex[300] = "";
    long pvals = 0, pmiss = 0; double pworst = 0; char pex[300] = "";
    for (char *file = strtok(lst, ":"); file; file = strtok(NULL, ":")) {
        AoaAnim pa; memset(&pa, 0, sizeof pa);
        if (aoa_parse(file, &pa) < 0 || pa.clip_count < 1) { skipped++; if (getenv("BENCH_AOA_TRACE")) printf("   %s: Port-Leser lieferte keinen Clip\n", file); aoa_anim_free(&pa); continue; }
        const AoaClip *pc = &pa.clips[0];
        /* ROM side */
        char dir[512]; snprintf(dir, sizeof dir, "%s", file);
        char *sl = strrchr(dir, '/'); if (!sl) { aoa_anim_free(&pa); continue; } *sl = 0;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%s", dir);
        char name[128]; snprintf(name, sizeof name, "%s", sl + 1); char *dot = strrchr(name, '.'); if (dot) *dot = 0;
        sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc_track); sh4_hook(0x8c04ca44u, hk_error);
        sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a25e4u, hk_fseek); sh4_hook(0x8c0203ccu, hk_ret0);
        sh4_hook(0x8c0dd362u, hk_sb_clear); sh4_hook(0x8c0dd2f2u, hk_sb_append); sh4_hook(0x8c0dd390u, hk_sb_str);
        sh4_hook(0x8c0a1ec0u, hk_malloc); sh4_hook(0x8c0a1ef4u, hk_free);
        WR8(&C, SCR, 0);
        for (int k = 0; ; k++) { WR8(&C, SCR + 0x40 + (uint32_t)k, (uint8_t)name[k]); if (!name[k]) break; }
        for (uint32_t k = 0; k < 0x400; k += 4) WR32(&C, 0x8ccf8000u + k, 0);
        long fl = 0; uint8_t *fb = slurp(file, &fl);
        for (long k = 0; fb && k + 8 <= fl; k++) if (!memcmp(fb + k, "NUM_", 4)) { uint16_t nn; memcpy(&nn, fb + k + 6, 2); WR16(&C, 0x8ccf8004u, nn); break; }
        free(fb);
        g_heap = 0x8c320000u; g_first36 = 0; g_trace_on = 0;
        WR32(&C, 0x8c149f5cu, (uint32_t)video_60hz());   /* (1232) DAT_8c149f5c: 0 = 50 Hz -> second ANIM block */
        uint32_t sp_save = C.r[15]; g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; skipped++; if (getenv("BENCH_AOA_TRACE")) printf("   %s: ROM-Fehler %s\n", name, g_rom_err_msg); aoa_anim_free(&pa); continue; }
        uint32_t ia[4] = { 0x8ccf8000u, SCR, SCR + 0x40, 0 };
        rom_call(0x8c0bcf24u, ia, 4, 0, 0); g_rom_err_armed = 0;
        uint32_t clip = g_first36;
        if (!clip) { skipped++; aoa_anim_free(&pa); continue; }
        int rb = RD16(&C, clip + 8), rf = RD16(&C, clip + 0xa);   /* +8 Knochen, +0xa Bilder */
        static int aoff = -1;
        if (aoff < 0) { const char *e = getenv("BENCH_AOA_ANGL_OFF"); aoff = e ? (int)strtol(e, NULL, 0) : 0x18; }   /* +0x18 ANGL, +0x10 POSI/POS2, +0xc HGT_ */
        uint32_t angl = RD32(&C, clip + (uint32_t)aoff);
        if (getenv("BENCH_AOA_TRACE")) { printf("   Satz:"); for (int k = 0; k < 36; k += 4) printf(" +%02x=%08x", k, RD32(&C, clip + (uint32_t)k)); printf("\n"); }
        if (getenv("BENCH_AOA_TRACE")) printf("   %s: ROM Bilder %d Knochen %d / Port %d %d\n", name, rf, rb, pc->frame_count, pc->bone_count);
        if (rf != pc->frame_count || rb != pc->bone_count || !angl || !pc->keyframes) {
            bad++; if (!ex[0]) snprintf(ex, sizeof ex, "%s: Kopf ROM %d/%d Port %d/%d", name, rf, rb, pc->frame_count, pc->bone_count);
            aoa_anim_free(&pa); continue; }
        files++;
        int swp = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
        for (int bn = 0; bn < rb; bn++) for (int ch = 0; ch < 4; ch++) {
            uint32_t segs = RD32(&C, angl + (uint32_t)bn * 32u + (uint32_t)ch * 8u + 4u);
            if (!segs) continue;
            for (int f = 0; f < rf; f++) {
                uint32_t ja[2] = { segs, (uint32_t)(brk && f + 1 < rf ? f + 1 : f) };
                rom_call(0x8c020158u, ja, 2, 0, 0);
                float r = sh4_f(C.fr[0]);
                const AoaBoneKeyframe *k = &pc->keyframes[(size_t)bn * pc->frame_count + f];
                float p = ch == 0 ? k->qx : ch == 1 ? k->qy : ch == 2 ? k->qz : k->qw;
                double d = fabs((double)r - p); vals++;
                if (d > 1e-5 && getenv("BENCH_AOA_TRACE")) {
                    uint32_t cnt = RD32(&C, angl + (uint32_t)bn * 32u + (uint32_t)ch * 8u);
                    uint16_t lastend = cnt ? RD16(&C, segs + (cnt - 1) * 8 + 2) : 0;
                    printf("   ABW %s K%d C%d B%d ROM %.6g Port %.6g Segmente %u letztes Ende %u\n", name, bn, ch, f, r, p, cnt, lastend);
                }
                if (d > worst) { worst = d; snprintf(ex, sizeof ex, "%s Knochen %d Kanal %d Bild %d: ROM %.7g Port %.7g", name, bn, ch, f, r, p); }
            }
        }
        /* root motion (+0x10, slot stride 32, channel stride 8) and height (+0xc) */
        uint32_t posp = RD32(&C, clip + 0x10), hgtp = RD32(&C, clip + 0xc);   /* 0x8c0bd3da: +0x10 = POSI/POS2 (Plaetze = Byte 0, 3 Achsen); 0x8c0bd404: +0xc = HGT_ */
        int rslots = RD8(&C, clip + 0);   /* 0x8c0bd3da: slot count = record byte 0 */
        if (posp && rslots != pc->pos_slot_count) { pmiss++; if (getenv("BENCH_AOA_TRACE")) printf("   PLAETZE %s ROM %d Port %d\n", name, rslots, pc->pos_slot_count);
            if (!pex[0]) snprintf(pex, sizeof pex, "%s: Wurzelplaetze ROM %d Port %d", name, rslots, pc->pos_slot_count); }
        if (posp && pc->pos_tracks && pc->pos_slot_count > 0) for (int sl = 0; sl < pc->pos_slot_count && sl < rslots; sl++) for (int ch = 0; ch < 3; ch++) {
            uint32_t segs = RD32(&C, posp + (uint32_t)sl * 32u + (uint32_t)ch * 8u + 4u); if (!segs) continue;
            for (int f = 0; f < rf; f++) { uint32_t ja[2] = { segs, (uint32_t)f }; rom_call(0x8c020158u, ja, 2, 0, 0);
                float r = sh4_f(C.fr[0]), p = pc->pos_tracks[((size_t)sl * 3 + ch) * pc->frame_count + f];
                double d = fabs((double)r - p); pvals++;
                if (d > 1e-3 && getenv("BENCH_AOA_TRACE")) { uint32_t cnt = RD32(&C, posp + (uint32_t)sl * 32u + (uint32_t)ch * 8u);
                    printf("   PABW %s P%d A%d B%d/%d ROM %.6g Port %.6g Segmente %u letztes Ende %u\n", name, sl, ch, f, rf, r, p, cnt, cnt ? RD16(&C, segs + (cnt - 1) * 8 + 2) : 0); }
                if (d > pworst) { pworst = d; snprintf(pex, sizeof pex, "%s POS Platz %d Achse %d Bild %d: ROM %.7g Port %.7g", name, sl, ch, f, r, p); } } }
        else if (posp || (pc->pos_tracks && pc->pos_slot_count)) { pmiss++; if (!pex[0]) snprintf(pex, sizeof pex, "%s: POS nur auf einer Seite (ROM %08x, Port %d Plaetze)", name, posp, pc->pos_slot_count); }
        if (hgtp && pc->height_track) { uint32_t segs = RD32(&C, hgtp + 4u);
            for (int f = 0; segs && f < rf; f++) { uint32_t ja[2] = { segs, (uint32_t)f }; rom_call(0x8c020158u, ja, 2, 0, 0);
                float r = sh4_f(C.fr[0]), p = pc->height_track[f];
                double d = fabs((double)r - p); pvals++; if (d > pworst) { pworst = d; snprintf(pex, sizeof pex, "%s HGT Bild %d: ROM %.7g Port %.7g", name, f, r, p); } } }
        else if (hgtp || pc->height_track) { pmiss++; if (!pex[0]) snprintf(pex, sizeof pex, "%s: HGT_ nur auf einer Seite", name); }
        aoa_anim_free(&pa);
    }
    printf("   Wurzel/Hoehe: %ld Werte, %ld nur einseitig\n", pvals, pmiss);
    report("FUN_8c020158 Wurzelbewegung + Hoehenspur", pworst + (pmiss ? 1e9 : 0), 1e-3, pex);
    printf("   AOA-Kanaele: %ld Dateien, %ld Werte, %ld mit anderem Kopf, %ld uebersprungen\n", files, vals, bad, skipped);
    return report("FUN_8c020158 Animationskanaele vs aoa_parse", worst + (bad ? 1e9 : 0), 1e-5, ex);
}

/* (1233) FUN_8c0117b8(dst, quat): the pose builder's quaternion -> matrix
 * (FUN_8c0ca488 0x8c0ca520), against object.c's kf_to_matrix (row-major 3x4,
 * rotation in m[0..2], m[4..6], m[8..10]).  Reports which of "same" and
 * "transposed" the ROM's 4x4 rows match. */
static void port_kf_to_matrix(float *m, float x, float y, float z, float w)
{
    float xx = x*x, yy = y*y, zz = z*z, xy = x*y, xz = x*z, yz = y*z, wx = w*x, wy = w*y, wz = w*z;
    m[0] = 1 - 2*(yy + zz); m[1] = 2*(xy - wz);     m[2] = 2*(xz + wy);
    m[4] = 2*(xy + wz);     m[5] = 1 - 2*(xx + zz); m[6] = 2*(yz - wx);
    m[8] = 2*(xz - wy);     m[9] = 2*(yz + wx);     m[10] = 1 - 2*(xx + yy);
}
static int t_quat(void)
{
    const uint32_t Q = SCR + 0x200, M = SCR + 0x240;
    double wsame = 0, wtr = 0; char ex[200] = "";
    dc_srand(4242);
    for (int t = 0; t < 2000; t++) {
        float q[4], n = 0;
        for (int i = 0; i < 4; i++) { q[i] = (float)(dc_frand() * 2 - 1); n += q[i] * q[i]; }
        n = sqrtf(n); for (int i = 0; i < 4; i++) q[i] /= n;
        for (int i = 0; i < 4; i++) sh4_wf(Q + 4u * (uint32_t)i, q[i]);
        for (int i = 0; i < 16; i++) sh4_wf(M + 4u * (uint32_t)i, 0);
        uint32_t ia[2] = { M, Q }; rom_call(0x8c0117b8u, ia, 2, 0, 0);
        float r[16]; for (int i = 0; i < 16; i++) r[i] = sh4_rf(M + 4u * (uint32_t)i);
        float p[12]; port_kf_to_matrix(p, q[0], q[1], q[2], q[3]);
        for (int row = 0; row < 3; row++) for (int col = 0; col < 3; col++) {
            double ds = fabs((double)r[row * 4 + col] - p[row * 4 + col]);
            double dt = fabs((double)r[row * 4 + col] - p[col * 4 + row]);
            if (ds > wsame) { wsame = ds; if (t < 1) snprintf(ex, sizeof ex, "ROM-Zeilen: (%.3f %.3f %.3f %.3f)(%.3f %.3f %.3f %.3f)", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]); }
            if (dt > wtr) wtr = dt;
        }
    }
    printf("   Quaternion->Matrix: groesste Abweichung gleich %.3g, transponiert %.3g\n", wsame, wtr);
    return report("FUN_8c0117b8 Quaternion->Matrix vs kf_to_matrix", wsame, 1e-5, ex);
}

/* (1239) .AGD: the ROM's own tag readers (FUN_8c0c0d4c dispatches GADA/PATH/
 * CAMS/DOOR/ITEM/LOAT/DYNO/EOF_) on every shipped .AGD, against the port's
 * agd_parse().  The tag loop is restated here (it only matches the 4 bytes
 * and calls the reader); CAMS is skipped by size because its reader builds
 * live camera instances.  Captured through hooks: group names appended to
 * the DOOR/ITEM/DYNO lists (FUN_8c070b68), path nodes (FUN_8c0a1c48),
 * search points (FUN_8c0cf10e).  Records: DOOR 44 B at G_8c14b0a0, ITEM
 * 12 B at G_8c150dec + positions in the returned buffer, LOAT 20 B at
 * 0x8c242200, DYNO 12 B at G_8c14b0ac + pos/rot (24 B) in the returned
 * buffer.  Level-flag queries (FUN_8c07100c) answer 0. */
#include "../../src/agd_loader.h"
#define AGD_MAXN 4096
static char g_agd_names[4][AGD_MAXN][96]; static int g_agd_nn[4];
static uint32_t g_agd_list[4];
static uint32_t g_agd_nodes[256]; static int g_agd_nnode;
static float g_agd_sp[AGD_MAXN][3]; static int g_agd_nsp;
static void rd_cstr(SH4 *c, uint32_t a, char *out, int n) { int k = 0; for (; k < n - 1; k++) { out[k] = (char)RD8(c, a + (uint32_t)k); if (!out[k]) break; } out[k] = 0; }
static void hk_list_init(SH4 *c) { (void)c; }
static void hk_list_add(SH4 *c)
{
    for (int l = 0; l < 4; l++) if (g_agd_list[l] == c->r[4]) { if (g_agd_nn[l] < AGD_MAXN) rd_cstr(c, c->r[5], g_agd_names[l][g_agd_nn[l]++], 96); break; }
    c->r[0] = 0;
}
static void hk_path_node(SH4 *c) { if (g_agd_nnode < 256) g_agd_nodes[g_agd_nnode++] = c->r[5]; c->r[0] = 0; }
static void hk_search_pt(SH4 *c) { if (g_agd_nsp < AGD_MAXN) for (int k = 0; k < 3; k++) g_agd_sp[g_agd_nsp][k] = sh4_rf(c->r[5] + 4u * (uint32_t)k); g_agd_nsp++; c->r[0] = 0; }
static void hk_ret_arg(SH4 *c) { c->r[0] = c->r[4]; }
static void hk_nop(SH4 *c) { c->r[0] = 0; }

static int t_agd(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a25e4u, hk_fseek); sh4_hook(0x8c0a1ec0u, hk_malloc); sh4_hook(0x8c0a1ef4u, hk_free);
    sh4_hook(0x8c0dd362u, hk_sb_clear); sh4_hook(0x8c0dd2f2u, hk_sb_append); sh4_hook(0x8c0dd390u, hk_sb_str);
    sh4_hook(0x8c070b18u, hk_list_init); sh4_hook(0x8c070b68u, hk_list_add);
    sh4_hook(0x8c0a1c48u, hk_path_node); sh4_hook(0x8c0cf10eu, hk_search_pt);
    sh4_hook(0x8c094de2u, hk_ret_arg); sh4_hook(0x8c094db6u, hk_ret_arg);
    sh4_hook(0x8c07100cu, hk_nop); sh4_hook(0x8c070f98u, hk_nop);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*GAMEDATA*' -iname '*.AGD' | sort", assets);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("AGD-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, rom_fail = 0;
    long n_path = 0, n_pt = 0, n_sp = 0, n_door = 0, n_item = 0, n_loat = 0, n_dyno = 0, diff = 0;
#define AGD_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        AgdFile pf; if (!agd_parse(&pf, buf, (size_t)len)) { AGD_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        files++;
        {   const char *bk = getenv("BENCH_AGD_BREAK");
            if (bk) {
                if (!strcmp(bk, "door") && pf.door_count) pf.doors[pf.door_count - 1].pos[1] += 1.0f;
                if (!strcmp(bk, "item") && pf.item_count) pf.items[0].item_type_id ^= 1;
                if (!strcmp(bk, "loat") && pf.loat_count) pf.loat_points[0].radius_or_id++;
                if (!strcmp(bk, "dyno") && pf.dyno_count) pf.dyno_instances[pf.dyno_count - 1].rot[1] += 0.001f;
                if (!strcmp(bk, "dynoname") && pf.dyno_count) pf.dyno_instances[0].object_name[0] ^= 0x20;
                if (!strcmp(bk, "path")) for (int i = 0; i < pf.path_count; i++) if (!pf.paths[i].is_search_points && pf.paths[i].point_count) { pf.paths[i].points[0].pos[2] += 0.5f; break; }
                if (!strcmp(bk, "sp")) for (int i = 0; i < pf.path_count; i++) if (pf.paths[i].is_search_points && pf.paths[i].point_count) { pf.paths[i].search_pos[0][0] += 0.5f; break; }
                if (!strcmp(bk, "link")) for (int i = 0; i < pf.path_count; i++) if (!pf.paths[i].is_search_points && pf.paths[i].point_count && pf.paths[i].points[0].link_count) { pf.paths[i].points[0].links[0]++; break; }
            }
        }
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        memset(g_agd_nn, 0, sizeof g_agd_nn); g_agd_nnode = 0; g_agd_nsp = 0;
        for (int l = 0; l < 4; l++) { g_agd_list[l] = SCR + 0x100u + 16u * (uint32_t)l; for (int k = 0; k < 16; k++) WR8(&C, g_agd_list[l] + (uint32_t)k, 0); }
        uint32_t item_pos = 0, dyno_pos = 0, door_base = 0, item_base = 0, dyno_base = 0; int loat_n = 0;
        g_rd = buf; g_rd_len = len; g_rd_pos = 4;
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; AGD_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); agd_free(&pf); free(buf); g_heap = heap0; continue; }
        for (int guard = 0; guard < 64 && g_rd_pos + 4 <= g_rd_len; guard++) {
            char tag[5]; memcpy(tag, buf + g_rd_pos, 4); tag[4] = 0; g_rd_pos += 4;
            uint32_t ia[2] = { 1, 0 };
            if (!strcmp(tag, "EOF_")) break;
            else if (!strcmp(tag, "PATH")) rom_call(0x8c0c25a8u, ia, 1, 0, 0);
            else if (!strcmp(tag, "CAMS")) { g_rd_pos += 8; int n = buf[g_rd_pos] | buf[g_rd_pos + 1] << 8; g_rd_pos += 2 + 120L * n; }
            else if (!strcmp(tag, "DOOR")) { ia[1] = g_agd_list[0]; rom_call(0x8c0c1c10u, ia, 2, 0, 0); door_base = RD32(&C, 0x8c14b0a0u); }
            else if (!strcmp(tag, "ITEM")) { ia[1] = g_agd_list[1]; rom_call(0x8c0c19d0u, ia, 2, 0, 0); item_pos = C.r[0]; item_base = RD32(&C, 0x8c150decu); }
            else if (!strcmp(tag, "LOAT")) { rom_call(0x8c0c1864u, ia, 1, 0, 0); loat_n = (int)RD16(&C, 0x8c2421fcu); }
            else if (!strcmp(tag, "DYNO")) { ia[1] = g_agd_list[2]; rom_call(0x8c0c1de8u, ia, 2, 0, 0); dyno_pos = C.r[0]; dyno_base = RD32(&C, 0x8c14b0acu); }
            else { AGD_BAD("unbekanntes Tag '%s' in %s @%ld", tag, bn, g_rd_pos - 4); break; }
        }
        g_rom_err_armed = 0;
        /* DOOR */
        if (pf.door_count && !door_base) AGD_BAD("%s: DOOR im Port, nicht im ROM", bn);
        for (int i = 0; door_base && i < pf.door_count; i++, n_door++) {
            const AgdDoorInstance *d = &pf.doors[i]; uint32_t r = door_base + 44u * (uint32_t)i;
            if (RD16(&C, r) != d->field0 || RD8(&C, r + 2) != d->field2 || RD8(&C, r + 0x1e) != d->fieldX || RD16(&C, r + 10) != d->field_a)
                AGD_BAD("%s DOOR %d: Felder ROM %u/%u/%u/%u Port %u/%u/%u/%u", bn, i, RD16(&C, r), RD8(&C, r + 2), RD8(&C, r + 0x1e), RD16(&C, r + 10), d->field0, d->field2, d->fieldX, d->field_a);
            if (d->has_extra && (RD16(&C, r + 6) != d->extra[0] || RD16(&C, r + 8) != d->extra[1])) AGD_BAD("%s DOOR %d: extra", bn, i);
            for (int k = 0; k < 3; k++) if (sh4_rf(r + 16u + 4u * (uint32_t)k) != d->pos[k]) { AGD_BAD("%s DOOR %d pos[%d] ROM %g Port %g", bn, i, k, sh4_rf(r + 16u + 4u * (uint32_t)k), d->pos[k]); break; }
        }
        /* group names: the port copies the group's name into each instance; the ROM lists it once per group */
        {   const char *pn[3][AGD_MAXN]; int pc[3] = { 0, 0, 0 };
            for (int i = 0; i < pf.door_count; i++) if (!i || strcmp(pf.doors[i].mesh_name, pf.doors[i - 1].mesh_name) || RD8(&C, door_base + 44u * (uint32_t)i + 3)) if (!door_base || RD8(&C, door_base + 44u * (uint32_t)i + 3)) pn[0][pc[0]++] = pf.doors[i].mesh_name;
            for (int i = 0; i < pf.dyno_count; i++) if (!dyno_base || RD8(&C, dyno_base + 12u * (uint32_t)i + 8)) pn[2][pc[2]++] = pf.dyno_instances[i].object_name;
            for (int l = 0; l < 3; l += 2) {
                if (pc[l] != g_agd_nn[l]) AGD_BAD("%s %s: Gruppen ROM %d Port %d", bn, l ? "DYNO" : "DOOR", g_agd_nn[l], pc[l]);
                for (int g = 0; g < pc[l] && g < g_agd_nn[l]; g++) if (strcmp(pn[l][g], g_agd_names[l][g])) { AGD_BAD("%s Gruppenname ROM '%s' Port '%s'", bn, g_agd_names[l][g], pn[l][g]); break; }
            }
            /* ITEM groups: each name in the ROM list must be the item_name of the instances in order */
            int gi = 0; for (int i = 0; i < pf.item_count; i++) if (!i || strcmp(pf.items[i].item_name, pf.items[i - 1].item_name)) gi++;
            if (pf.item_count && g_agd_nn[1] < 1) AGD_BAD("%s ITEM: keine Gruppen im ROM", bn);
            int k = 0; for (int i = 0; i < pf.item_count && k < g_agd_nn[1]; i++) {
                if (strcmp(pf.items[i].item_name, g_agd_names[1][k]) && k + 1 < g_agd_nn[1] && !strcmp(pf.items[i].item_name, g_agd_names[1][k + 1])) k++;
                if (strcmp(pf.items[i].item_name, g_agd_names[1][k])) { AGD_BAD("%s ITEM %d Name ROM '%s' Port '%s'", bn, i, g_agd_names[1][k], pf.items[i].item_name); break; }
            }
            (void)gi;
        }
        /* ITEM */
        for (int i = 0; item_base && i < pf.item_count; i++, n_item++) {
            const AgdItemInstance *it = &pf.items[i]; uint32_t r = item_base + 12u * (uint32_t)i;
            if (RD16(&C, r) != it->item_type_id || RD16(&C, r + 4) != it->field2 || RD8(&C, r + 6) != it->field1)
                AGD_BAD("%s ITEM %d: ROM %u/%u/%u Port %u/%u/%u", bn, i, RD16(&C, r), RD16(&C, r + 4), RD8(&C, r + 6), it->item_type_id, it->field2, it->field1);
            for (int k = 0; k < 3; k++) if (sh4_rf(item_pos + 12u * (uint32_t)i + 4u * (uint32_t)k) != it->pos[k]) { AGD_BAD("%s ITEM %d pos[%d]", bn, i, k); break; }
        }
        if (pf.item_count && !item_base) AGD_BAD("%s: ITEM nur im Port", bn);
        /* LOAT */
        if (loat_n != pf.loat_count) AGD_BAD("%s LOAT: ROM %d Port %d", bn, loat_n, pf.loat_count);
        for (int i = 0; i < pf.loat_count && i < loat_n; i++, n_loat++) {
            const AgdLoatPoint *lp = &pf.loat_points[i]; uint32_t r = 0x8c242200u + 20u * (uint32_t)i;
            for (int k = 0; k < 3; k++) if (sh4_rf(r + 4u * (uint32_t)k) != lp->pos[k]) { AGD_BAD("%s LOAT %d pos[%d] ROM %g Port %g", bn, i, k, sh4_rf(r + 4u * (uint32_t)k), lp->pos[k]); break; }
            if (sh4_rf(r + 12) != (float)lp->radius_or_id * (float)lp->radius_or_id) AGD_BAD("%s LOAT %d: Radius^2 ROM %g Port %u", bn, i, sh4_rf(r + 12), lp->radius_or_id);
            if (getenv("BENCH_AGD_TRACE") && i == 0) printf("   %s LOAT[0] +0x10 = %08x (Port flag %u)\n", bn, RD32(&C, r + 16), lp->flag);
        }
        /* DYNO */
        for (int i = 0; dyno_base && i < pf.dyno_count; i++, n_dyno++) {
            const AgdDynoInstance *dy = &pf.dyno_instances[i]; uint32_t r = dyno_base + 12u * (uint32_t)i, q = dyno_pos + 24u * (uint32_t)i;
            if (RD16(&C, r) != dy->id || RD8(&C, r + 2) != dy->field1) AGD_BAD("%s DYNO %d: id/Flaggen ROM %u/%u Port %u/%u", bn, i, RD16(&C, r), RD8(&C, r + 2), dy->id, dy->field1);
            for (int k = 0; k < 3; k++) {
                if (sh4_rf(q + 4u * (uint32_t)k) != dy->pos[k]) { AGD_BAD("%s DYNO %d pos[%d]", bn, i, k); break; }
                float rd = sh4_rf(q + 12u + 4u * (uint32_t)k), pd = dy->rot[k] * 57.29578f;
                if (fabsf(rd - pd) > 1e-5f * (1.0f + fabsf(pd))) { AGD_BAD("%s DYNO %d rot[%d] ROM %g Grad Port %g rad", bn, i, k, rd, dy->rot[k]); break; }
            }
        }
        if (pf.dyno_count && !dyno_base) AGD_BAD("%s: DYNO nur im Port", bn);
        /* PATH: normal paths in order, then the search points */
        int pn_norm = 0, sp_port = 0;
        for (int i = 0; i < pf.path_count; i++) {
            const AgdPath *pa = &pf.paths[i]; n_path++;
            if (pa->is_search_points) {
                for (int k = 0; k < pa->point_count; k++, sp_port++, n_sp++) {
                    if (sp_port >= g_agd_nsp) { AGD_BAD("%s Suchpunkte: ROM nur %d", bn, g_agd_nsp); break; }
                    for (int c2 = 0; c2 < 3; c2++) if (g_agd_sp[sp_port][c2] != pa->search_pos[k][c2]) { AGD_BAD("%s Suchpunkt %d[%d]", bn, k, c2); break; }
                }
                continue;
            }
            if (pn_norm >= g_agd_nnode) { AGD_BAD("%s PATH %s: im ROM kein Knoten", bn, pa->name); continue; }
            uint32_t nd = g_agd_nodes[pn_norm++];
            char rn[96]; rd_cstr(&C, RD32(&C, nd), rn, 96);
            if (strcmp(rn, pa->name)) AGD_BAD("%s PATH-Name ROM '%s' Port '%s'", bn, rn, pa->name);
            int rcount = RD16(&C, nd + 4);
            if (rcount != pa->point_count) { AGD_BAD("%s PATH %s: Punkte ROM %d Port %d", bn, pa->name, rcount, pa->point_count); continue; }
            uint32_t pts = RD32(&C, nd + 8);
            for (int k = 0; k < rcount; k++, n_pt++) {
                const AgdPathPoint *pp = &pa->points[k]; uint32_t e = pts + 24u * (uint32_t)k;
                int bad = 0;
                for (int c2 = 0; c2 < 3; c2++) if (sh4_rf(e + 4u * (uint32_t)c2) != pp->pos[c2]) bad = 1;
                if (RD32(&C, e + 12) != pp->field || RD16(&C, e + 16) != pp->link_count) bad = 1;
                uint32_t lk = RD32(&C, e + 20);
                for (int c2 = 0; !bad && c2 < pp->link_count; c2++) if (RD16(&C, lk + 2u * (uint32_t)c2) != pp->links[c2]) bad = 1;
                if (bad) { AGD_BAD("%s PATH %s Punkt %d", bn, pa->name, k); break; }
            }
        }
        if (pn_norm != g_agd_nnode) AGD_BAD("%s PATH: ROM %d Knoten, Port %d", bn, g_agd_nnode, pn_norm);
        if (sp_port != g_agd_nsp) AGD_BAD("%s Suchpunkte ROM %d Port %d", bn, g_agd_nsp, sp_port);
        if (getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1' && pf.door_count) AGD_BAD("Kontrollarm %s", bn);
        agd_free(&pf); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   AGD: %d Dateien; PATH %ld (Punkte %ld, Suchpunkte %ld), DOOR %ld, ITEM %ld, LOAT %ld, DYNO %ld; ROM-Fehler %d\n",
           files, n_path, n_pt, n_sp, n_door, n_item, n_loat, n_dyno, rom_fail);
    return report("FUN_8c0c0d4c AGD-Tagleser", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1241) .ACT (BSP collision/trigger trees): ROM FUN_8c043124's body --
 * header (COLL VERS 0002, node count), FUN_8c0433bc (recursive node reader,
 * 32-byte nodes at root+0xc), FUN_8c043330 (points: root+0 count, +4 data),
 * FUN_8c04366c/FUN_8c04370c (polygon normal + plane d) -- on every shipped
 * .ACT, against the port's act_load().  ROM node: internal +0..+0xc plane,
 * +0x14/+0x16 children; leaf (+0x1b & 4) +0x10 polys (24 B: normal, d,
 * +0x10 index ptr, +0x14 count), +0x18 surface word, +0x1a poly count,
 * +0x1b bits 2/1 = the two flag bytes, +0x1c zone. */
#include "../../src/act_loader.h"
static int t_act(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.ACT' | sort", assets);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("ACT-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = "", nex[400] = ""; int files = 0, rom_fail = 0;
    long n_node = 0, n_leaf = 0, n_poly = 0, n_pt = 0, diff = 0, ndiff = 0, degen_rom = 0, degen_port = 0;
    double nmax = 0, dmax = 0; long n_same_sign = 0, n_rom_down = 0, n_rom_up = 0;
    const char *bk = getenv("BENCH_ACT_BREAK");
#define ACT_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len)) { ACT_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        if (bk && pt.node_count) {
            if (!strcmp(bk, "plane")) pt.nodes[0].plane[3] += 1.0f;
            if (!strcmp(bk, "point") && pt.point_count) pt.points[pt.point_count - 1][1] += 0.5f;
            if (!strcmp(bk, "index") && pt.poly_count) pt.polys[pt.poly_count - 1].indices[0]++;
            if (!strcmp(bk, "zone")) for (int i = 0; i < pt.node_count; i++) if (pt.nodes[i].is_leaf) { pt.nodes[i].zone_id ^= 1; break; }
            if (!strcmp(bk, "normal") && pt.poly_count) pt.polys[0].normal[0] += 0.01f;
        }
        files++;
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        g_rd = buf; g_rd_len = len; g_rd_pos = 12;
        uint32_t cnt = buf[12] | buf[13] << 8 | buf[14] << 16 | (uint32_t)buf[15] << 24; g_rd_pos = 16;
        uint32_t root = g_heap; g_heap += 32; for (int k = 0; k < 16; k++) WR8(&C, root + (uint32_t)k, 0);
        uint32_t nodes = g_heap; g_heap += (32u * cnt + 31) & ~31u; WR32(&C, root + 12, nodes);
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; ACT_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); act_free(&pt); free(buf); g_heap = heap0; continue; }
        { uint32_t ia[3] = { root, 1, 0 }; rom_call(0x8c0433bcu, ia, 3, 0, 0); }
        { uint32_t ia[2] = { root, 1 }; rom_call(0x8c043330u, ia, 2, 0, 0); }
        if (cnt) { uint32_t ia[2] = { root, nodes }; rom_call(0x8c04366cu, ia, 2, 0, 0); }
        g_rom_err_armed = 0;
        if ((int)RD32(&C, root + 8) != pt.node_count) ACT_BAD("%s Knoten ROM %u Port %d", bn, RD32(&C, root + 8), pt.node_count);
        if ((int)RD32(&C, root) != pt.point_count) ACT_BAD("%s Punkte ROM %u Port %d", bn, RD32(&C, root), pt.point_count);
        uint32_t pts = RD32(&C, root + 4);
        for (int i = 0; i < pt.point_count && i < (int)RD32(&C, root); i++, n_pt++)
            for (int k = 0; k < 3; k++) if (sh4_rf(pts + 12u * (uint32_t)i + 4u * (uint32_t)k) != pt.points[i][k]) { ACT_BAD("%s Punkt %d[%d]", bn, i, k); i = pt.point_count; break; }
        for (int i = 0; i < pt.node_count && i < (int)cnt; i++, n_node++) {
            const ActNode *nd = &pt.nodes[i]; uint32_t r = nodes + 32u * (uint32_t)i;
            int rleaf = (RD8(&C, r + 0x1b) & 4) != 0;
            if (rleaf != nd->is_leaf) { ACT_BAD("%s Knoten %d Blatt ROM %d Port %d", bn, i, rleaf, nd->is_leaf); continue; }
            if (!rleaf) {
                if ((int16_t)RD16(&C, r + 0x14) != nd->left_child || (int16_t)RD16(&C, r + 0x16) != nd->right_child) ACT_BAD("%s Knoten %d Kinder", bn, i);
                for (int k = 0; k < 4; k++) if (sh4_rf(r + 4u * (uint32_t)k) != nd->plane[k]) { ACT_BAD("%s Knoten %d Ebene[%d] ROM %g Port %g", bn, i, k, sh4_rf(r + 4u * (uint32_t)k), nd->plane[k]); break; }
                continue;
            }
            n_leaf++;
            uint8_t fl = RD8(&C, r + 0x1b);
            if (RD16(&C, r + 0x18) != nd->surface_mask || RD8(&C, r + 0x1c) != nd->zone_id || ((fl & 2) != 0) != (nd->flag_a != 0) || ((fl & 1) != 0) != (nd->flag_b != 0))
                ACT_BAD("%s Blatt %d: Wort %04x/%04x Zone %u/%u Flaggen %x/%u,%u", bn, i, RD16(&C, r + 0x18), nd->surface_mask, RD8(&C, r + 0x1c), nd->zone_id, fl, nd->flag_a, nd->flag_b);
            int rpc = RD8(&C, r + 0x1a);
            if (rpc != nd->poly_count) { ACT_BAD("%s Blatt %d Polygone ROM %d Port %d", bn, i, rpc, nd->poly_count); continue; }
            uint32_t pp = RD32(&C, r + 0x10);
            for (int q = 0; q < rpc; q++, n_poly++) {
                const ActPolygon *po = &pt.polys[nd->poly_start + q]; uint32_t e = pp + 24u * (uint32_t)q;
                int vc = RD8(&C, e + 0x14); uint32_t ix = RD32(&C, e + 0x10);
                if (vc != po->vert_count) { ACT_BAD("%s Polygon: Ecken ROM %d Port %d", bn, vc, po->vert_count); continue; }
                for (int v = 0; v < vc; v++) if (RD16(&C, ix + 2u * (uint32_t)v) != po->indices[v]) { ACT_BAD("%s Polygon-Index", bn); break; }
                float rn[3] = { sh4_rf(e), sh4_rf(e + 4), sh4_rf(e + 8) }, rd = sh4_rf(e + 12);
                int rdeg = rn[0] == 0 && rn[1] == -1.0f && rn[2] == 0, pdeg = (po->normal[0] == 0 && po->normal[1] == 0 && po->normal[2] == 0) || (rdeg && po->normal[0] == 0 && po->normal[1] == 1.0f && po->normal[2] == 0);
                degen_port += pdeg;
                if (pdeg) { if (rdeg) degen_rom++; else { ndiff++; if (!nex[0]) snprintf(nex, sizeof nex, "%s: Port entartet, ROM (%g %g %g)", bn, rn[0], rn[1], rn[2]); } continue; }
                /* (1241) the ROM's normal is the NEGATED port normal (measured: 951 793 of
                 * 951 866); compare against -n / -d and count how floors face */
                double dn = 0; for (int k = 0; k < 3; k++) dn = fmax(dn, fabs(rn[k] + po->normal[k]));
                double dd = fabs(rd + po->plane_d) / (1.0 + fabs(po->plane_d));
                { double dsame = 0; for (int k = 0; k < 3; k++) dsame = fmax(dsame, fabs(rn[k] - po->normal[k])); if (dsame < 1e-3) n_same_sign++; }
                if (fabs(rn[1]) > 0.9) { if (rn[1] < 0) n_rom_down++; else n_rom_up++; }
                if (dn > nmax) nmax = dn; if (dd > dmax) dmax = dd;
                if ((dn > 1e-3 || dd > 1e-3) && getenv("BENCH_ACT_TRACE") && ndiff < 3) {
                    printf("   %s Polygon %d Ecken, ROM n (%.7g %.7g %.7g) d %.7g, Port n (%.7g %.7g %.7g) d %.7g\n", bn, vc, rn[0], rn[1], rn[2], rd, po->normal[0], po->normal[1], po->normal[2], po->plane_d);
                    for (int v = 0; v < vc; v++) { int q2 = po->indices[v]; printf("      v%d [%d] %.9g %.9g %.9g\n", v, q2, pt.points[q2][0], pt.points[q2][1], pt.points[q2][2]); }
                }
                if (dn > 1e-3 || dd > 1e-3) { ndiff++; if (!nex[0]) snprintf(nex, sizeof nex, "%s: ROM (%g %g %g | %g) Port (%g %g %g | %g), %d Ecken", bn, rn[0], rn[1], rn[2], rd, po->normal[0], po->normal[1], po->normal[2], po->plane_d, vc); }
            }
        }
        act_free(&pt); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   ACT: %d Dateien; %ld Knoten (%ld Blaetter), %ld Polygone, %ld Punkte; ROM-Fehler %d\n", files, n_node, n_leaf, n_poly, n_pt, rom_fail);
    printf("   Normalen: groesste Abweichung %.3g, Ebenenabstand rel. %.3g; Port entartet %ld (ROM dort (0,-1,0): %ld); ueber 1e-3: %ld%s%s\n",
           nmax, dmax, degen_port, degen_rom, ndiff, nex[0] ? "  z.B. " : "", nex);
    printf("   Vorzeichen: ROM = -Port bei allen ausser %ld gleichgerichteten; waagerechte Flaechen (|ny|>0.9) im ROM: %ld nach -y, %ld nach +y\n", n_same_sign, n_rom_down, n_rom_up);
    report("FUN_8c04370c ACT-Normalen (= -Port)", (double)ndiff, 0, nex);
    return report("FUN_8c0433bc ACT-Baum, Polygone, Punkte", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1242) .PPF enemy profiles: ROM FUN_8c06c05c (opens HeadHunter\EnemyProfiles\
 * <name>.ppf, tokenises, dispatches tags) on every shipped .PPF, against the
 * port's ppf_load().  Profile: +0 name, +0x18 health (float), +0x1c cover
 * bias, +0x20 u16 tag 3, +0x28/+0x2a/+0x2e/+0x30/+0x2c u16 ranges (tags
 * 11/12/13/14/15), +0x34 reaction frames, +0x38..+0x4c the three pairs,
 * +0x50 tag 20, +0x5c block count, blocks at +0x60 + 0x330*i, +0x8640 tag 9.
 * Block: +0 cond mask, +4 BitArray {data ptr, byte count} of goal ids, +0x10
 * all-goals flag, +0x14 name, +0x34 priority, +0x3c rows, +0x40 loop row,
 * rows at +0x44 + 0x2c*k = {kind 0/1/2 for tags 7/8/22, 10 values}.
 * New Game Plus counter _DAT_8c238738 = 0. */
#include "../../src/ppf_loader.h"
static void hk_warn(SH4 *c) { (void)c; }
static int t_ppf(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a1ec0u, hk_malloc); sh4_hook(0x8c0a1ef4u, hk_free);
    sh4_hook(0x8c04c9f8u, hk_warn);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.PPF' | sort", assets);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("PPF-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, rom_fail = 0; long n_blk = 0, n_row = 0, diff = 0;
    const char *bk = getenv("BENCH_PPF_BREAK");
#define PPF_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); if (getenv("BENCH_PPF_TRACE") && diff < 40) { printf("   "); printf(__VA_ARGS__); printf("\n"); } } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        PpfProfile pp; memset(&pp, 0, sizeof pp);
        if (!ppf_load(&pp, buf, (size_t)len)) { PPF_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        free(buf);
        if (bk) {
            if (!strcmp(bk, "range")) pp.sight_range++;
            if (!strcmp(bk, "row") && pp.block_count && pp.blocks[0].row_count) pp.blocks[0].rows[0].values[0]++;
            if (!strcmp(bk, "goal") && pp.block_count) pp.blocks[pp.block_count - 1].goal_bits ^= 4;
            if (!strcmp(bk, "prio") && pp.block_count) pp.blocks[0].priority++;
        }
        files++;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        uint32_t prof = g_heap; g_heap += 0x8700;
        for (uint32_t k = 0; k < 0x8700; k += 4) WR32(&C, prof + k, 0);
        int ngp = getenv("BENCH_PPF_NG") ? atoi(getenv("BENCH_PPF_NG")) : 0;
        WR32(&C, 0x8c238738u, (uint32_t)ngp);
        if (ngp && files <= 100) {   /* (1243) the port applies NG+ in asb_api.c (WIP): tag 4 += 0.15 N, tag 10 -= 5 N */
            if (PPF_HAS(&pp, 4)) pp.cover_bias += 0.15f * (float)ngp;
            if (PPF_HAS(&pp, 10)) pp.reaction_frames -= 5 * ngp;
            if (PPF_HAS(&pp, 2) && !getenv("BENCH_PPF_NG_OLD")) pp.max_health += 15.0f * (float)ngp;   /* (1243) */
        }
        if (PPF_HAS(&pp, 10) && pp.reaction_frames == 0 && !getenv("BENCH_PPF_NG_OLD")) pp.reaction_frames = 1;   /* (1243) ROM: 0 -> 1 */
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; PPF_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); ppf_free(&pp); g_heap = heap0; continue; }
        { uint32_t ia[2] = { prof, SCR + 0x400u }; rom_call(0x8c06c05cu, ia, 2, 0, 0); }
        g_rom_err_armed = 0;
        char rn[40]; rd_cstr(&C, prof, rn, 32);
        if (PPF_HAS(&pp, 1) && strcmp(rn, pp.name)) PPF_BAD("%s Name ROM '%s' Port '%s'", bn, rn, pp.name);
        if (PPF_HAS(&pp, 2) && sh4_rf(prof + 0x18) != pp.max_health) PPF_BAD("%s Lebenspunkte ROM %g Port %g", bn, sh4_rf(prof + 0x18), pp.max_health);
        if (PPF_HAS(&pp, 4) && fabsf(sh4_rf(prof + 0x1c) - pp.cover_bias) > 1e-6f) PPF_BAD("%s Deckung ROM %g Port %g", bn, sh4_rf(prof + 0x1c), pp.cover_bias);
        if (PPF_HAS(&pp, 3) && (int16_t)RD16(&C, prof + 0x20) != (int16_t)pp.unread_tag3) PPF_BAD("%s Tag 3 ROM %d Port %d", bn, (int16_t)RD16(&C, prof + 0x20), pp.unread_tag3);
        {   static const int tg[5] = { 11, 12, 13, 14, 15 }; static const uint32_t of[5] = { 0x28, 0x2a, 0x2e, 0x30, 0x2c };
            int pv[5] = { pp.sight_range, pp.sight_range_alert, pp.charge_range, pp.attack_range, pp.notice_range };
            for (int k = 0; k < 5; k++) if (PPF_HAS(&pp, tg[k]) && (int16_t)RD16(&C, prof + of[k]) != (int16_t)pv[k]) PPF_BAD("%s Tag %d ROM %d Port %d", bn, tg[k], (int16_t)RD16(&C, prof + of[k]), pv[k]); }
        if (PPF_HAS(&pp, 10) && (int32_t)RD32(&C, prof + 0x34) != pp.reaction_frames) PPF_BAD("%s Reaktion ROM %d Port %d", bn, (int32_t)RD32(&C, prof + 0x34), pp.reaction_frames);
        if (PPF_HAS(&pp, 9) && (int32_t)RD32(&C, prof + 0x8640) != pp.hits_before_react) PPF_BAD("%s Tag 9 ROM %d Port %d", bn, (int32_t)RD32(&C, prof + 0x8640), pp.hits_before_react);
        for (int k = 0; k < 3; k++) if (PPF_HAS(&pp, 16 + k))
            for (int c2 = 0; c2 < 2; c2++) { float r = sh4_rf(prof + 0x38u + 8u * (uint32_t)k + 4u * (uint32_t)c2);
                if (fabsf(r - pp.pair[k][c2]) > 1e-5f * (1.0f + fabsf(r))) { PPF_BAD("%s Paar %d[%d] ROM %g Port %g", bn, 16 + k, c2, r, pp.pair[k][c2]); break; } }
        if (((int32_t)RD32(&C, prof + 0x50) != 0) != (pp.uses_action_points != 0)) PPF_BAD("%s Tag 20 ROM %d Port %d", bn, (int32_t)RD32(&C, prof + 0x50), pp.uses_action_points);
        int rb = (int)RD32(&C, prof + 0x5c);
        if (rb != pp.block_count) PPF_BAD("%s Bloecke ROM %d Port %d", bn, rb, pp.block_count);
        for (int b = 0; b < rb && b < pp.block_count; b++, n_blk++) {
            const PpfBlock *pb = &pp.blocks[b]; uint32_t B0 = prof + 0x60u + 0x330u * (uint32_t)b;
            if (RD32(&C, B0) != pb->cond_mask) PPF_BAD("%s Block %d Maske ROM %08x Port %08x", bn, b, RD32(&C, B0), pb->cond_mask);
            uint64_t gb = 0; uint32_t bd = RD32(&C, B0 + 4); int nb = (int)RD32(&C, B0 + 8);
            for (int k = 0; k < nb && k < 8; k++) gb |= (uint64_t)RD8(&C, bd + (uint32_t)k) << (8 * k);
            if (nb > 0 && nb < 8 && gb != (pb->goal_bits & ((1ull << (8 * nb)) - 1))) PPF_BAD("%s Block %d Ziele ROM %llx Port %llx", bn, b, (unsigned long long)gb, (unsigned long long)pb->goal_bits);
            if ((RD32(&C, B0 + 0x10) != 0) != (pb->all_goals != 0)) PPF_BAD("%s Block %d alle Ziele ROM %u Port %d", bn, b, RD32(&C, B0 + 0x10), pb->all_goals);
            char bnm[40]; rd_cstr(&C, B0 + 0x14, bnm, 32); if (strcmp(bnm, pb->name)) PPF_BAD("%s Block %d Name ROM '%s' Port '%s'", bn, b, bnm, pb->name);
            if ((int32_t)RD32(&C, B0 + 0x34) != pb->priority) PPF_BAD("%s Block %d Prioritaet ROM %d Port %d", bn, b, (int32_t)RD32(&C, B0 + 0x34), pb->priority);
            int rr = (int)RD32(&C, B0 + 0x3c);
            /* the port keeps tag 19 (loop mark) as an empty pseudo row that its
             * directive runner steps over instantly; the ROM only records the
             * row index -- compare the real rows */
            PpfBlockRow realrows[64]; int nreal = 0, loop_real = -1;
            for (int r = 0; r < pb->row_count && nreal < 64; r++) {
                if (r == pb->loop_index && loop_real < 0) loop_real = nreal;
                if (pb->rows[r].tag != 19) realrows[nreal++] = pb->rows[r];
            }
            if (loop_real < 0) loop_real = pb->loop_index == pb->row_count ? nreal : pb->loop_index;
            PpfBlock pbr = *pb; pbr.rows = realrows; pbr.row_count = nreal; pbr.loop_index = loop_real; pb = &pbr;
            if (rr != pb->row_count) { PPF_BAD("%s Block %d Zeilen ROM %d Port %d", bn, b, rr, pb->row_count);
                if (getenv("BENCH_PPF_TRACE") && diff < 4) {
                    for (int r = 0; r < rr; r++) { uint32_t R = B0 + 0x44u + 0x2cu * (uint32_t)r; printf("      ROM  Art %d:", (int)RD32(&C, R)); for (int v = 0; v < 10; v++) printf(" %d", (int32_t)RD32(&C, R + 4u + 4u * (uint32_t)v)); printf("\n"); }
                    for (int r = 0; r < pb->row_count; r++) { printf("      Port Tag %d:", pb->rows[r].tag); for (int v = 0; v < pb->rows[r].count; v++) printf(" %d", pb->rows[r].values[v]); printf("\n"); }
                    printf("      Schleife ROM %d Port %d\n", (int)RD32(&C, B0 + 0x40), pb->loop_index);
                }
                continue; }
            if ((int)RD32(&C, B0 + 0x40) != pb->loop_index) PPF_BAD("%s Block %d Schleife ROM %d Port %d", bn, b, (int)RD32(&C, B0 + 0x40), pb->loop_index);
            for (int r = 0; r < rr; r++, n_row++) {
                const PpfBlockRow *pr = &pb->rows[r]; uint32_t R = B0 + 0x44u + 0x2cu * (uint32_t)r;
                int kind = pr->tag == 7 ? 0 : pr->tag == 8 ? 1 : 2;
                if ((int)RD32(&C, R) != kind) { PPF_BAD("%s Block %d Zeile %d Art ROM %d Port %d", bn, b, r, (int)RD32(&C, R), kind); continue; }
                for (int v = 0; v < 10; v++) { int32_t pv = v < pr->count ? pr->values[v] : 0;
                    if ((int32_t)RD32(&C, R + 4u + 4u * (uint32_t)v) != pv) { PPF_BAD("%s Block %d Zeile %d Wert %d ROM %d Port %d", bn, b, r, v, (int32_t)RD32(&C, R + 4u + 4u * (uint32_t)v), pv); break; } }
            }
        }
        ppf_free(&pp); g_heap = heap0;
    }
    pclose(pl);
    printf("   PPF: %d Profile, %ld Bloecke, %ld Zeilen; ROM-Fehler %d\n", files, n_blk, n_row, rom_fail);
    return report("FUN_8c06c05c PPF-Gegnerprofile", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1244) .AAD clip manifests: ROM FUN_8c0209a8(type, dir, name, lod 0, 0)
 * on every shipped .AAD against the port's aad_parse().  Tags ASEQ/NUMA/
 * STAT/EVNT/END_.  NUMA names go through the game's list into
 * FUN_8c0bcf24(type, index, dir, name) -- hooked here: it records the name
 * and hands back a dummy clip whose frame count (+0xa) is 1000 + index, so
 * the ROM's post pass "marker frame < 0 -> clip frames - 1" becomes visible
 * as 999 + index.  STAT: 16 B per node at *(type+0x44)[0] {flags, n_a, n_b,
 * pad, a*, b*}; EVNT: *(type+0x44)[1] = per-clip lists of {id, frame}
 * ending in id 0xffff. */
#include "../../src/aad_loader.h"
static char g_aad_names[512][64]; static int g_aad_nn;
static uint32_t g_aad_type;
static void hk_aad_clip(SH4 *c)
{
    int idx = (int)c->r[5];
    if (g_aad_nn < 512) rd_cstr(c, c->r[7], g_aad_names[g_aad_nn++], 64);
    uint32_t rec = RD32(c, g_aad_type + 0x18), tab = RD32(c, rec + 8);
    uint32_t clip = g_heap; g_heap += 64; for (int k = 0; k < 64; k += 4) WR32(c, clip + (uint32_t)k, 0);
    WR16(c, clip + 0xa, (uint16_t)(1000 + idx));
    WR32(c, tab + 4u * (uint32_t)idx, clip);
    c->r[0] = 1;
}
static int t_aad(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a1ec0u, hk_malloc); sh4_hook(0x8c0a1ef4u, hk_free);
    sh4_hook(0x8c0dd362u, hk_sb_clear); sh4_hook(0x8c0dd2f2u, hk_sb_append); sh4_hook(0x8c0dd390u, hk_sb_str);
    sh4_hook(0x8c04c9f8u, hk_error);
    sh4_hook(0x8c070b18u, NULL); sh4_hook(0x8c070b68u, NULL);   /* the real list (t_agd hooks them) */
    sh4_hook(0x8c0bcf24u, hk_aad_clip);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.AAD' | sort", assets);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("AAD-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, rom_fail = 0; long n_clip = 0, n_node = 0, n_mark = 0, n_last = 0, diff = 0;
    const char *bk = getenv("BENCH_AAD_BREAK");
#define AAD_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        static AadManifest am; if (!aad_parse(&am, buf, (size_t)len)) { AAD_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        free(buf);
        if (bk) {
            if (!strcmp(bk, "name") && am.clip_count) am.clip_names[0][0] ^= 0x20;
            if (!strcmp(bk, "stat") && am.stat_count && am.stat[0].n_a) am.stat[0].a[0]++;
            if (!strcmp(bk, "evnt") && am.event_count && am.events[0].n_markers) am.events[0].markers[0].marker_id++;
        }
        files++;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        WR8(&C, SCR + 0x480u, 0);
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        g_aad_type = g_heap; g_heap += 0x100; for (int k = 0; k < 0x100; k += 4) WR32(&C, g_aad_type + (uint32_t)k, 0);
        WR32(&C, SCR + 0x500u, g_aad_type); WR32(&C, 0x8c24dab8u, SCR + 0x500u);
        g_aad_nn = 0;
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; AAD_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); g_heap = heap0; continue; }
        { uint32_t ia[4] = { 0, SCR + 0x480u, SCR + 0x400u, 0 }; rom_call(0x8c0209a8u, ia, 4, 0, 0); }
        g_rom_err_armed = 0;
        if (C.r[0] != 1) AAD_BAD("%s: ROM-Lader gab %u zurueck", bn, C.r[0]);
        if (g_aad_nn != am.clip_count) AAD_BAD("%s Clips ROM %d Port %d", bn, g_aad_nn, am.clip_count);
        for (int i = 0; i < g_aad_nn && i < am.clip_count; i++, n_clip++) if (strcmp(g_aad_names[i], am.clip_names[i])) { AAD_BAD("%s Clip %d ROM '%s' Port '%s'", bn, i, g_aad_names[i], am.clip_names[i]); break; }
        uint32_t blk = RD32(&C, g_aad_type + 0x44);
        uint32_t st = blk ? RD32(&C, blk) : 0, ev = blk ? RD32(&C, blk + 4) : 0;
        for (int i = 0; i < am.stat_count; i++, n_node++) {
            if (!st) { AAD_BAD("%s STAT fehlt im ROM", bn); break; }
            const AadStatNode *nd = &am.stat[i]; uint32_t r = st + 16u * (uint32_t)i;
            int bad = RD16(&C, r) != nd->flags || (int16_t)RD16(&C, r + 4) != nd->n_a || (int16_t)RD16(&C, r + 6) != nd->n_b;
            for (int k = 0; !bad && k < nd->n_a; k++) if (RD16(&C, RD32(&C, r + 8) + 2u * (uint32_t)k) != nd->a[k]) bad = 1;
            for (int k = 0; !bad && k < nd->n_b; k++) if (RD16(&C, RD32(&C, r + 12) + 2u * (uint32_t)k) != nd->b[k]) bad = 1;
            if (bad) { AAD_BAD("%s STAT %d", bn, i); break; }
        }
        for (int e = 0; e < am.event_count; e++) {
            const AadEventList *el = &am.events[e];
            uint32_t lst = ev ? RD32(&C, ev + 4u * (uint32_t)el->clip) : 0;
            if (!lst) { AAD_BAD("%s EVNT Clip %d fehlt im ROM", bn, el->clip); continue; }
            for (int k = 0; k <= el->n_markers; k++) {
                int16_t id = (int16_t)RD16(&C, lst + 4u * (uint32_t)k), fr = (int16_t)RD16(&C, lst + 4u * (uint32_t)k + 2);
                if (k == el->n_markers) { if (id >= 0) AAD_BAD("%s EVNT Clip %d: ROM hat mehr Marken", bn, el->clip); break; }
                n_mark++;
                int16_t pf = el->markers[k].frame < 0 ? (int16_t)(999 + el->clip) : el->markers[k].frame;
                n_last += el->markers[k].frame < 0;
                if (id != el->markers[k].marker_id || fr != pf) { AAD_BAD("%s EVNT Clip %d Marke %d: ROM (%d,%d) Port (%d,%d)", bn, el->clip, k, id, fr, el->markers[k].marker_id, el->markers[k].frame); break; }
            }
        }
        g_heap = heap0;
    }
    pclose(pl);
    sh4_hook(0x8c0bcf24u, NULL);
    printf("   AAD: %d Manifeste, %ld Clipnamen, %ld STAT-Knoten, %ld Marken (davon %ld \"letztes Bild\"); ROM-Fehler %d\n", files, n_clip, n_node, n_mark, n_last, rom_fail);
    return report("FUN_8c0209a8 AAD-Manifeste", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1245) Camera paths (.AOA with CANI): ROM FUN_8c037828(name) on all 41
 * cd1 files (extracted from the AHFs into .claude/work/ahfx) against the
 * port's cani_parse_memory().  Record at 0x8c205618 + 16*i: {key count,
 * positions (12 B per key), rotations (12 B per key)}; with the 60 Hz flag
 * DAT_8c149f5c = 1 the ROM keeps the first block, with 0 it seeks past it
 * -> compare against the port's blocks[0] / blocks[1]. */
#include "../../src/cani_loader.h"
/* cani_loader.c's playback half talks to the engine camera; the parse
 * never calls these -- link-only stand-ins with the real signatures */
Camera *camera_get_active(void) { return NULL; }
int   camera_set_type(Camera *cam, int type) { (void)cam; (void)type; return 0; }
void  camera_look_at(Camera *cam, const float pos[3], const float target[3], const float up[3]) { (void)cam; (void)pos; (void)target; (void)up; }
void  camera_set_path_hook(CameraPathHook hook) { (void)hook; }
static int t_cani(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a25e4u, hk_fseek);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*CAMERAANIMATION*' -iname '*.AOA' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("CANI-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, rom_fail = 0, two = 0; long keys = 0, diff = 0;
    const char *bk = getenv("BENCH_CANI_BREAK");
#define CANI_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        static CaniPath cp; memset(&cp, 0, sizeof cp);
        if (cani_parse_memory(buf, (int)len, bn, &cp) != 0) { CANI_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        free(buf); files++; two += cp.block_count > 1;
        if (bk && cp.block_count && cp.blocks[0].key_count) cp.blocks[cp.block_count - 1].keys[0].raw_rot[1] += 0.001f;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        for (int hz = 1; hz >= 0; hz--) {
            int blk = hz ? 0 : (cp.block_count > 1 ? 1 : 0);
            uint32_t heap0 = g_heap, sp_save = C.r[15];
            WR32(&C, 0x8c1488ccu, 0); WR32(&C, 0x8c149f5cu, (uint32_t)hz);
            g_rom_err_armed = 1;
            if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; CANI_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); g_heap = heap0; continue; }
            { uint32_t ia[1] = { SCR + 0x400u }; rom_call(0x8c037828u, ia, 1, 0, 0); }
            g_rom_err_armed = 0;
            uint32_t rec = 0x8c205618u;
            int n = (int)RD32(&C, rec);
            const CaniBlock *pb = &cp.blocks[blk];
            if (n != pb->key_count) { CANI_BAD("%s (%d Hz) Schluessel ROM %d Port %d", bn, hz ? 60 : 50, n, pb->key_count); g_heap = heap0; continue; }
            uint32_t P = RD32(&C, rec + 4), R = RD32(&C, rec + 8);
            for (int k = 0; k < n; k++, keys++) {
                int bad = 0;
                for (int c2 = 0; c2 < 3; c2++) {
                    if (sh4_rf(P + 12u * (uint32_t)k + 4u * (uint32_t)c2) != pb->keys[k].raw_pos[c2]) bad = 1;
                    if (sh4_rf(R + 12u * (uint32_t)k + 4u * (uint32_t)c2) != pb->keys[k].raw_rot[c2]) bad = 2;
                }
                if (bad) { CANI_BAD("%s (%d Hz) Schluessel %d: %s", bn, hz ? 60 : 50, k, bad == 1 ? "Lage" : "Drehung"); break; }
            }
            g_heap = heap0;
        }
    }
    pclose(pl);
    printf("   CANI: %d Kamerafahrten (%d mit zweitem Block), %ld Schluessel in 60 und 50 Hz verglichen; ROM-Fehler %d\n", files, two, keys, rom_fail);
    return report("FUN_8c037828 Kamerafahrten (CANI)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1246) Cutscenes (.ACM): ROM FUN_8c049c4c(dir, name) -- 17-tag table at
 * 0x8c133e1c (AMCT CTCH CHCK CHEN CTEN CTCA CAEN CACK CTST STCK CTFX FXFK
 * FXEN STEN RTEN RTRK CTRT) -- on every cd1 .ACM against the port's
 * acm_parse().  Scene (0x30): +0x14 frames, +0x18 fps, +0x1c/+0x20 room dir/
 * name, +0x24 track count, +0x28/+0x2c extras, +8 track pointers; the ROM
 * advances the track index on the END tags.  Track word 0 = type (0 CTCH,
 * 2 CTCA, 4 CTST, 6 CTFX, 8 CTRT), +4 = linked keys (1 CHCK, 3 CACK, 5 STCK,
 * 7 FXFK).  Strings are allocated C strings (FUN_8c049b74). */
#include "../../src/acm_loader.h"
static int acm_str_eq(uint32_t p, const char *port)
{
    char b[300]; if (!p) b[0] = 0; else rd_cstr(&C, p, b, sizeof b);
    return !strcmp(b, port ? port : "");
}
static int t_acm(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a1ec0u, hk_malloc); sh4_hook(0x8c0a1ef4u, hk_free);
    sh4_hook(0x8c0dd362u, hk_sb_clear); sh4_hook(0x8c0dd2f2u, hk_sb_append); sh4_hook(0x8c0dd390u, hk_sb_str);
    sh4_hook(0x8c04c9f8u, hk_error); sh4_hook(0x8c0a25e4u, hk_fseek);   /* FUN_8c049bdc skips labels by fseek */
    sh4_hook(0x8c070b18u, NULL); sh4_hook(0x8c070b68u, NULL);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.ACM' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("ACM-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, rom_fail = 0, port_fail = 0; long n_tr = 0, n_key = 0, diff = 0;
    const char *bk = getenv("BENCH_ACM_BREAK");
#define ACM_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); if (getenv("BENCH_ACM_TRACE") && diff < 30) { printf("   "); printf(__VA_ARGS__); printf("\n"); } } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        static AcmScene sc;
        if (acm_parse(buf, (int)len, bn, &sc) != 0) { port_fail++; ACM_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        free(buf); files++;
        if (bk) {
            if (!strcmp(bk, "frames")) sc.length_frames++;
            if (!strcmp(bk, "key")) for (int t = 0; t < sc.track_count; t++) if (sc.tracks[t].key_count) { sc.tracks[t].keys[0].f[0]++; break; }
            if (!strcmp(bk, "str")) for (int t = 0; t < sc.track_count; t++) if (sc.tracks[t].kind == ACM_CTCH && sc.tracks[t].name && sc.tracks[t].name[0]) { sc.tracks[t].name[0] ^= 0x20; break; }
        }
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        WR8(&C, SCR + 0x480u, 0);
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        WR32(&C, 0x8c20cc64u, 0); WR32(&C, 0x8c20c48cu, 0);
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; ACM_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); acm_free(&sc); g_heap = heap0; continue; }
        { uint32_t ia[2] = { SCR + 0x480u, SCR + 0x400u }; rom_call(0x8c049c4cu, ia, 2, 0, 0); }
        g_rom_err_armed = 0;
        uint32_t S = C.r[0];
        if (!S) { ACM_BAD("%s: ROM lieferte keine Szene", bn); acm_free(&sc); g_heap = heap0; continue; }
        if (RD32(&C, S + 0x14) != sc.length_frames || RD32(&C, S + 0x18) != sc.authored_fps || (int)RD32(&C, S + 0x24) != sc.track_count
            || RD32(&C, S + 0x28) != sc.extra1 || RD32(&C, S + 0x2c) != sc.extra2)
            ACM_BAD("%s Kopf ROM %u/%u/%u/%u/%u Port %u/%u/%d/%u/%u", bn, RD32(&C, S + 0x14), RD32(&C, S + 0x18), RD32(&C, S + 0x24), RD32(&C, S + 0x28), RD32(&C, S + 0x2c),
                    sc.length_frames, sc.authored_fps, sc.track_count, sc.extra1, sc.extra2);
        if (!acm_str_eq(RD32(&C, S + 0x1c), sc.room_dir) || !acm_str_eq(RD32(&C, S + 0x20), sc.room_name)) ACM_BAD("%s Raumnamen", bn);
        uint32_t TA = RD32(&C, S + 8);
        for (int t = 0; t < sc.track_count; t++, n_tr++) {
            const AcmTrack *pt = &sc.tracks[t]; uint32_t T = RD32(&C, TA + 4u * (uint32_t)t);
            if (!T) { ACM_BAD("%s Spur %d fehlt im ROM", bn, t); continue; }
            static const int tk[] = { [ACM_CTCH] = 0, [ACM_CTCA] = 2, [ACM_CTST] = 4, [ACM_CTFX] = 6, [ACM_CTRT] = 8 };
            int rt = (int)RD32(&C, T);
            if (rt != tk[pt->kind]) { ACM_BAD("%s Spur %d Art ROM %d Port %d", bn, t, rt, tk[pt->kind]); continue; }
            if (pt->kind == ACM_CTCH) {
                if (!acm_str_eq(RD32(&C, T + 8), pt->label) || RD32(&C, T + 0xc) != pt->f[0] || RD32(&C, T + 0x10) != pt->f[1] || RD32(&C, T + 0x14) != pt->f[2]
                    || RD32(&C, T + 0x18) != pt->f[3] || RD32(&C, T + 0x1c) != pt->f[4] || !acm_str_eq(RD32(&C, T + 0x20), pt->cat) || !acm_str_eq(RD32(&C, T + 0x24), pt->name)
                    || RD32(&C, T + 0x28) != pt->f[5]) ACM_BAD("%s Spur %d CTCH-Felder", bn, t);
            } else if (pt->kind == ACM_CTST) {
                if (RD32(&C, T + 8) != pt->f[0] || RD32(&C, T + 0xc) != pt->f[1] || (pt->f[0] && !acm_str_eq(RD32(&C, T + 0x10), pt->cat)) || (pt->f[1] && RD32(&C, T + 0x14) != pt->f[2]))
                    ACM_BAD("%s Spur %d CTST-Felder", bn, t);
            }
            uint32_t K = RD32(&C, T + 4); int k = 0;
            for (; K && k < pt->key_count; K = RD32(&C, K + 4), k++, n_key++) {
                const AcmKey *pk = &pt->keys[k]; int bad = 0;
                switch (pt->kind) {
                case ACM_CTCH:
                    for (int q = 0; q < 5; q++) if (RD32(&C, K + 8u + 4u * (uint32_t)q) != pk->f[q]) bad = 1;
                    if (pk->has_pos) for (int q = 0; q < 3; q++) if (sh4_rf(K + 0x1cu + 4u * (uint32_t)q) != pk->pos[q]) bad = 2;
                    if ((pk->f[1] || pk->f[4]) && (!acm_str_eq(RD32(&C, K + 0x28), pk->s[0]) || !acm_str_eq(RD32(&C, K + 0x2c), pk->s[1]))) bad = 3;
                    if (pk->f[4] && RD32(&C, K + 0x30) != pk->f[5]) bad = 4;
                    if (pk->sub_version >= 2 && (RD32(&C, K + 0x34) != pk->f[6] || !acm_str_eq(RD32(&C, K + 0x38), pk->s[2]) || !acm_str_eq(RD32(&C, K + 0x3c), pk->s[3]))) bad = 5;
                    if ((int)RD32(&C, K) != 1) bad = 6;
                    break;
                case ACM_CTCA:
                    for (int q = 0; q < 4; q++) if (RD32(&C, K + 8u + 4u * (uint32_t)q) != pk->f[q]) bad = 1;
                    if (pk->f[1] && RD32(&C, K + 0x18) != pk->f[4]) bad = 2;
                    if (pk->n_s && !acm_str_eq(RD32(&C, K + 0x1c), pk->s[0])) bad = 3;
                    if (pk->sub_version >= 2 && RD32(&C, K + 0x20) != pk->f[5]) bad = 4;
                    if ((int)RD32(&C, K) != 3) bad = 6;
                    break;
                case ACM_CTST:
                    if (RD32(&C, K + 8) != pk->f[0] || RD32(&C, K + 0xc) != pk->f[1] || (int)RD32(&C, K) != 5) bad = 1;
                    break;
                case ACM_CTFX:
                    if (RD32(&C, K + 8) != pk->f[0] || RD32(&C, K + 0xc) != pk->f[1] || (int)RD32(&C, K) != 7) bad = 1;
                    for (int q = 0; q < 3; q++) if (!acm_str_eq(RD32(&C, K + 0x10u + 4u * (uint32_t)q), pk->s[q])) bad = 3;
                    break;
                default: bad = 9;
                }
                if (bad) { ACM_BAD("%s Spur %d Schluessel %d: Fehlerart %d", bn, t, k, bad); break; }
            }
            if (k == pt->key_count && K) ACM_BAD("%s Spur %d: ROM hat mehr Schluessel", bn, t);
            if (k < pt->key_count && !K) ACM_BAD("%s Spur %d: ROM %d Schluessel, Port %d", bn, t, k, pt->key_count);
        }
        acm_free(&sc); g_heap = heap0;
    }
    pclose(pl);
    printf("   ACM: %d Cutscenes, %ld Spuren, %ld Schluessel; Port lehnte %d ab, ROM-Fehler %d\n", files, n_tr, n_key, port_fail, rom_fail);
    return report("FUN_8c049c4c Cutscenes (ACM)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1247) Subtitles (Locale\<lang>\SubTitle\<name>.txt): ROM FUN_8c0e3d6c ->
 * FUN_8c0e38a4 on every cd1 subtitle file (4 languages) against the port's
 * txt_subtitle_parse().  Node (24 B, FUN_8c0e37bc): +0 text, +4 font,
 * +8 ARGB, +0xc next, +0x10 time (minutes*60 + seconds), +0x14 line break.
 * The ROM reads at most 0x2000 bytes and always leaves a trailing empty
 * node. */
#include "../../src/txt_loader.h"
static int t_sub(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*SUBTITLE*' -iname '*.TXT' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("Untertitel", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, big = 0, empty = 0; long n_cue = 0, diff = 0, n_cr = 0;
    const char *bk = getenv("BENCH_SUB_BREAK");
#define SUB_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); if (getenv("BENCH_SUB_TRACE") && diff < 30) { printf("   "); printf(__VA_ARGS__); printf("\n"); } } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        char rel[200]; { const char *q = strstr(path, "LOCALE/"); snprintf(rel, sizeof rel, "%s", q ? q + 7 : bn); }
        if (len > 0x2000) big++;
        static TxtSubtitleTrack tt; memset(&tt, 0, sizeof tt);
        if (!txt_subtitle_parse(&tt, (const char *)buf, (size_t)len)) {
            /* (1670) Leere Datei (SCENELEILA_X.TXT, 0 Byte; die alte Extraktion
             * liess sie weg): Der Port hat dann keine Untertitel.  Nicht hier
             * abbrechen, sondern das ROM dieselbe Datei lesen lassen -- die
             * Knotenpruefung unten meldet, falls es mehr als den leeren
             * Abschlussknoten baut. */
            if (len > 0) { SUB_BAD("Port-Leser lehnt %s ab", rel); free(buf); continue; }
            memset(&tt, 0, sizeof tt); empty++;
        }
        free(buf); files++;
        if (bk && tt.count) { if (!strcmp(bk, "time")) tt.cues[tt.count - 1].time++; if (!strcmp(bk, "text") && tt.cues[0].text[0]) tt.cues[0].text[0] ^= 0x20; if (!strcmp(bk, "argb")) tt.cues[0].argb ^= 1; }
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; SUB_BAD("ROM-Fehler %s in %s", g_rom_err_msg, rel); txt_subtitle_free(&tt); g_heap = heap0; continue; }
        { uint32_t ia[1] = { SCR + 0x400u }; rom_call(0x8c0e3d6cu, ia, 1, 0, 0); }
        g_rom_err_armed = 0;
        uint32_t N = C.r[0]; int i = 0;
        for (; N && i < tt.count; N = RD32(&C, N + 0xc), i++, n_cue++) {
            const TxtCue *q = &tt.cues[i];
            char rt[512] = "", rf[64] = "";
            if (RD32(&C, N)) rd_cstr(&C, RD32(&C, N), rt, sizeof rt);
            if (RD32(&C, N + 4)) rd_cstr(&C, RD32(&C, N + 4), rf, sizeof rf);
            { size_t L = strlen(rt); if (L && rt[L - 1] == '\r') { rt[--L] = 0; n_cr++; } }   /* TXT_SUBTITLE_KEEPS_CR: the port drops it on purpose */
            if (strcmp(rt, q->text ? q->text : "") || strcmp(rf, q->font ? q->font : "") || RD32(&C, N + 8) != q->argb
                || (int32_t)RD32(&C, N + 0x10) != q->time || (int32_t)RD32(&C, N + 0x14) != q->line_break) {
                if (getenv("BENCH_SUB_TRACE") && diff < 2) { printf("   ROM  [%zu] ", strlen(rt)); for (char *c2 = rt; *c2; c2++) printf((unsigned char)*c2 < 32 ? "\\x%02x" : "%c", (unsigned char)*c2); printf("\n   Port [%zu] ", strlen(q->text)); for (const char *c2 = q->text; *c2; c2++) printf((unsigned char)*c2 < 32 ? "\\x%02x" : "%c", (unsigned char)*c2); printf("\n"); }
                SUB_BAD("%s Knoten %d: ROM '%.30s' Schrift '%s' %08x t %d z %d / Port '%.30s' Schrift '%s' %08x t %d z %d", rel, i, rt, rf, RD32(&C, N + 8),
                        (int32_t)RD32(&C, N + 0x10), (int32_t)RD32(&C, N + 0x14), q->text ? q->text : "", q->font ? q->font : "", q->argb, q->time, q->line_break);
                break;
            }
        }
        /* the ROM's trailing empty node: count how many nodes remain */
        int rest = 0; for (uint32_t M = N; M; M = RD32(&C, M + 0xc)) { if (RD32(&C, M)) rest += 100; rest++; }
        if (i == tt.count && rest > 1) SUB_BAD("%s: ROM hat %d Knoten mehr (Port %d)", rel, rest, tt.count);
        if (i < tt.count && !N) SUB_BAD("%s: ROM endet nach %d Knoten, Port %d", rel, i, tt.count);
        txt_subtitle_free(&tt); g_heap = heap0;
    }
    pclose(pl);
    printf("   Untertitel: %d Dateien (%d ueber 0x2000 Byte, %d leer), %ld Knoten verglichen, davon %ld mit abschliessendem CR im ROM (Port entfernt es, TXT_SUBTITLE_KEEPS_CR)\n", files, big, empty, n_cue, n_cr);
    return report("FUN_8c0e38a4 Untertitel (.TXT)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1248) Leila hints (Locale\<lang>\LEILA_HELP\<name>): ROM FUN_8c094454(rec,
 * name) against txt_hints_parse(): rec[0] = first line, rec[1] = second
 * line (each with its line end), rec[2] = the rest. */
static void strip_crlf(char *s) { size_t n = strlen(s); while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0; }
static int t_hint(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*LEILA_HELP*' -iname '*.TXT' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("Leila-Hinweise", 1, 0, "find fehlgeschlagen");
    char path[600], ex[600] = ""; int files = 0; long diff = 0;
    const char *bk = getenv("BENCH_HINT_BREAK");
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        char rel[200]; { const char *q = strstr(path, "LOCALE/"); snprintf(rel, sizeof rel, "%s", q ? q + 7 : bn); }
        TxtHint th; memset(&th, 0, sizeof th);
        if (!txt_hints_parse(&th, (const char *)buf, (size_t)len)) { diff++; if (!ex[0]) snprintf(ex, sizeof ex, "Port-Leser lehnt %s ab", rel); free(buf); continue; }
        free(buf); files++;
        if (bk && th.slot[1] && th.slot[1][0]) th.slot[1][0] ^= 0x20;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        for (int k = 0; k <= (int)strlen(bn); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)bn[k]);
        uint32_t heap0 = g_heap, rec = SCR + 0x600u; for (int k = 0; k < 12; k += 4) WR32(&C, rec + (uint32_t)k, 0);
        g_rom_err_armed = 1; uint32_t sp_save = C.r[15];
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; diff++; if (!ex[0]) snprintf(ex, sizeof ex, "ROM-Fehler %s in %s", g_rom_err_msg, rel); txt_hints_free(&th); g_heap = heap0; continue; }
        { uint32_t ia[2] = { rec, SCR + 0x400u }; rom_call(0x8c094454u, ia, 2, 0, 0); }
        g_rom_err_armed = 0;
        for (int k = 0; k < 3; k++) {
            char r[2100] = ""; if (RD32(&C, rec + 4u * (uint32_t)k)) rd_cstr(&C, RD32(&C, rec + 4u * (uint32_t)k), r, sizeof r);
            char p2[2100]; snprintf(p2, sizeof p2, "%s", th.slot[k] ? th.slot[k] : "");
            strip_crlf(r); strip_crlf(p2);
            if (strcmp(r, p2)) { diff++; if (!ex[0]) snprintf(ex, sizeof ex, "%s Slot %d: ROM '%.60s' Port '%.60s'", rel, k, r, p2); break; }
        }
        txt_hints_free(&th); g_heap = heap0;
    }
    pclose(pl);
    printf("   Leila-Hinweise: %d Dateien\n", files);
    return report("FUN_8c094454 Leila-Hinweise (.TXT)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1249) .AMA weight tracks: ROM FUN_8c0bd5f8(type, name, dir, file) on all
 * cd1 .AMA (from .claude/work/ahfx), 60 and 50 Hz, against ama_parse().
 * Record (0x14): +0 LOOP, +4 COMP, +8 node slots (type+6), +0xa NUMT,
 * +0xc NUMF, +0x10 node array -> per node an array of tracks: COMP = an
 * 8-byte RLE channel per track (FUN_8c0bcdd0), evaluated here with the ROM's
 * own FUN_8c020158(segs, frame) against ama_track_values().  FUN_8c09e6a0
 * (registration in the type's list) is hooked to capture the record. */
#include "../../src/ama_loader.h"
int game_ahf_entry_count(void) { return 0; }
const char *game_ahf_entry_path(int i) { (void)i; return NULL; }
const char *paths_asset_root(int i) { (void)i; return NULL; }
int paths_asset_root_count(void) { return 0; }
static uint32_t g_ama_rec;
static void hk_ama_reg(SH4 *c) { g_ama_rec = c->r[5]; c->r[0] = 0; }
static int t_ama(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c0a25e4u, hk_fseek);
    sh4_hook(0x8c0dd362u, hk_sb_clear); sh4_hook(0x8c0dd2f2u, hk_sb_append); sh4_hook(0x8c0dd390u, hk_sb_str);
    sh4_hook(0x8c09e6a0u, hk_ama_reg);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.AMA' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("AMA-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0, rom_fail = 0; long nvals = 0, diff = 0; double worst = 0;
    const char *bk = getenv("BENCH_AMA_BREAK");
#define AMA_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        WR8(&C, SCR + 0x480u, 0);
        files++;
        for (int hz = 1; hz >= 0; hz--) {
            static AmaClip ac; memset(&ac, 0, sizeof ac);
            if (ama_parse(buf, (int)len, hz, &ac) <= 0 && ac.node_count == 0) { AMA_BAD("Port-Leser lehnt %s (%d Hz) ab", bn, hz ? 60 : 50); continue; }
            uint32_t heap0 = g_heap, sp_save = C.r[15];
            uint32_t type = g_heap; g_heap += 0x40; for (int k = 0; k < 0x40; k += 4) WR32(&C, type + (uint32_t)k, 0);
            WR16(&C, type + 6, 64); WR32(&C, SCR + 0x500u, type); WR32(&C, 0x8c24dab8u, SCR + 0x500u);
            WR32(&C, 0x8c149f5cu, (uint32_t)hz); g_ama_rec = 0;
            g_rom_err_armed = 1;
            if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; rom_fail++; AMA_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); ama_free(&ac); g_heap = heap0; continue; }
            { uint32_t ia[4] = { 0, SCR + 0x400u, SCR + 0x480u, SCR + 0x400u }; rom_call(0x8c0bd5f8u, ia, 4, 0, 0); }
            g_rom_err_armed = 0;
            uint32_t R = g_ama_rec;
            if (!R) { AMA_BAD("%s (%d Hz): kein MIXS im ROM", bn, hz ? 60 : 50); ama_free(&ac); g_heap = heap0; continue; }
            if ((int)RD32(&C, R) != ac.loop || (int)RD32(&C, R + 4) != ac.comp) AMA_BAD("%s Flaggen ROM %u/%u Port %d/%d", bn, RD32(&C, R), RD32(&C, R + 4), ac.loop, ac.comp);
            for (int n = 0; n < ac.node_count; n++) {
                const AmaNodeTracks *nt = &ac.nodes[n];
                uint32_t TR = RD32(&C, RD32(&C, R + 0x10) + 4u * (uint32_t)nt->node);
                if (!TR) { AMA_BAD("%s Knoten %d fehlt im ROM", bn, nt->node); continue; }
                if (n == ac.node_count - 1 && ((int16_t)RD16(&C, R + 0xa) != nt->track_count || (int16_t)RD16(&C, R + 0xc) != nt->frame_count))
                    AMA_BAD("%s Spuren/Bilder ROM %d/%d Port %d/%d", bn, (int16_t)RD16(&C, R + 0xa), (int16_t)RD16(&C, R + 0xc), nt->track_count, nt->frame_count);
                float *pv = malloc(sizeof(float) * (size_t)(nt->frame_count + 1));
                for (int t = 0; t < nt->track_count; t++) {
                    ama_track_values(nt, t, pv, nt->frame_count);
                    if (bk && t == 0) pv[nt->frame_count - 1] += 1.0f;
                    uint32_t ch = RD32(&C, TR + 4u * (uint32_t)t);
                    for (int f = 0; f < nt->frame_count; f++, nvals++) {
                        float r;
                        if (ac.comp) { uint32_t ja[2] = { RD32(&C, ch + 4), (uint32_t)f }; rom_call(0x8c020158u, ja, 2, 0, 0); r = sh4_f(C.fr[0]); }
                        else r = (float)RD16(&C, ch + 2u * (uint32_t)f);
                        double d = fabs((double)r - pv[f]); if (d > worst) worst = d;
                        if (d > 1e-3 * (1.0 + fabs(pv[f]))) { AMA_BAD("%s (%d Hz) Knoten %d Spur %d Bild %d: ROM %g Port %g", bn, hz ? 60 : 50, nt->node, t, f, r, pv[f]); f = nt->frame_count; t = nt->track_count; }
                    }
                }
                free(pv);
            }
            ama_free(&ac); g_heap = heap0;
        }
        free(buf);
    }
    pclose(pl);
    printf("   AMA: %d Dateien (60 und 50 Hz), %ld Werte verglichen, groesste Abweichung %.3g; ROM-Fehler %d\n", files, nvals, worst, rom_fail);
    return report("FUN_8c0bd5f8 Gewichtsspuren (.AMA)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1250) Shadow volumes (.AVT): ROM FUN_8c0cf654(name) against avt_parse().
 * Record at _DAT_8c296130 (0x18): [0] planes (20 B each), [1] groups (8 B:
 * +0 u16 count, +2/+3 s8 a/b NEGATED at load, +4 sub-planes). */
#include "../../src/avt_loader.h"
static int avt_plane_eq(uint32_t a, const AvtPlane *p)
{
    for (int k = 0; k < 3; k++) if (sh4_rf(a + 4u * (uint32_t)k) != p->normal[k]) return 0;
    return sh4_rf(a + 12) == p->d && RD32(&C, a + 16) == p->tail;
}
static int t_avt(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.AVT' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("AVT-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0; long planes = 0, diff = 0;
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        static AvtFile af; memset(&af, 0, sizeof af);
        if (!avt_parse(buf, (int)len, &af)) { diff++; snprintf(ex, sizeof ex, "Port-Leser lehnt %s ab", bn); free(buf); continue; }
        free(buf); files++;
        if (getenv("BENCH_AVT_BREAK") && af.group_count) af.groups[0].a++;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[96]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k <= (int)strlen(base); k++) WR8(&C, SCR + 0x400u + (uint32_t)k, (uint8_t)base[k]);
        uint32_t heap0 = g_heap, sp_save = C.r[15];
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; diff++; if (!ex[0]) snprintf(ex, sizeof ex, "ROM-Fehler %s in %s", g_rom_err_msg, bn); g_heap = heap0; continue; }
        { uint32_t ia[1] = { SCR + 0x400u }; rom_call(0x8c0cf654u, ia, 1, 0, 0); }
        g_rom_err_armed = 0;
        uint32_t R = RD32(&C, 0x8c296130u), P = RD32(&C, R), G = RD32(&C, R + 4);
        for (int i = 0; i < af.plane_count; i++, planes++) if (!avt_plane_eq(P + 20u * (uint32_t)i, &af.planes[i])) { diff++; if (!ex[0]) snprintf(ex, sizeof ex, "%s Ebene %d", bn, i); break; }
        for (int g = 0; g < af.group_count; g++) {
            uint32_t E = G + 8u * (uint32_t)g; const AvtGroup *pg = &af.groups[g];
            if ((int16_t)RD16(&C, E) != pg->count || (int8_t)RD8(&C, E + 2) != pg->a || (int8_t)RD8(&C, E + 3) != pg->b) {
                diff++; if (!ex[0]) snprintf(ex, sizeof ex, "%s Gruppe %d: ROM %d/%d/%d Port %d/%d/%d", bn, g, (int16_t)RD16(&C, E), (int8_t)RD8(&C, E + 2), (int8_t)RD8(&C, E + 3), pg->count, pg->a, pg->b); continue; }
            for (int i = 0; i < pg->count; i++, planes++) if (!avt_plane_eq(RD32(&C, E + 4) + 20u * (uint32_t)i, &pg->planes[i])) { diff++; if (!ex[0]) snprintf(ex, sizeof ex, "%s Gruppe %d Ebene %d", bn, g, i); break; }
        }
        avt_free(&af); g_heap = heap0;
    }
    pclose(pl);
    printf("   AVT: %d Dateien, %ld Ebenen verglichen\n", files, planes);
    return report("FUN_8c0cf654 Schattenvolumen (.AVT)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1251) Sound sequences (.SEQ): ROM FUN_8c0d4c90(i) -- name slot 0x8c2cd768
 * + 64*i, file HeadHunter\Samples\<name>.seq -- against seq_parse().  Head
 * at 0x8c2cd128 + 12*i: +0 count, +2 loop flag (restart > 0), +4 restart,
 * +8 steps (12 B: +0 sample id from FUN_8c02c58e(name), +2 duration, +4
 * sample loop, +6 pitch, +8 volume).  FUN_8c02c58e is hooked: it records the
 * name (".wav" already cut by the ROM) and returns its index. */
#include "../../src/seq_loader.h"
void pos_audio_emitter_attach(void) {}   /* playback half of seq_loader.c: link-only */
void pos_audio_emitter_free(void) {}
void pos_audio_emitter_set_pitch(void) {}
void pos_audio_emitter_start(void) {}
void pos_audio_set_volume(void) {}
void pos_audio_emitter_set_layer(void) {}
static char g_seq_names[128][64]; static int g_seq_nn;
static void hk_seq_sample(SH4 *c) { if (g_seq_nn < 128) rd_cstr(c, c->r[4], g_seq_names[g_seq_nn], 64); c->r[0] = (uint32_t)g_seq_nn++; }
static int t_seq(const char *root)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ff8u, hk_fopen); sh4_hook(0x8c0a22ecu, hk_fclose); sh4_hook(0x8c04c9f8u, hk_error);
    sh4_hook(0x8c02c58eu, hk_seq_sample);
    char cmd[600]; snprintf(cmd, sizeof cmd, "find '%s' -iname '*.SEQ' | sort", root);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("SEQ-Leser", 1, 0, "find fehlgeschlagen");
    char path[600], ex[400] = ""; int files = 0; long steps = 0, diff = 0;
#define SEQ_BAD(...) do { diff++; if (!ex[0]) snprintf(ex, sizeof ex, __VA_ARGS__); } while (0)
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        static SeqSound sq; memset(&sq, 0, sizeof sq);
        if (seq_parse(buf, (int)len, &sq) < 0) { SEQ_BAD("Port-Leser lehnt %s ab", bn); free(buf); continue; }
        free(buf); files++;
        if (getenv("BENCH_SEQ_BREAK") && sq.entry_count) sq.entries[0].duration++;
        snprintf(g_aob_dir, sizeof g_aob_dir, "%.*s", (int)(bn - path - 1), path);
        char base[64]; snprintf(base, sizeof base, "%s", bn); char *dot = strrchr(base, '.'); if (dot) *dot = 0;
        for (int k = 0; k < 64; k++) WR8(&C, 0x8c2cd768u + (uint32_t)k, k < (int)strlen(base) ? (uint8_t)base[k] : 0);
        for (int k = 0; k < 12; k += 4) WR32(&C, 0x8c2cd128u + (uint32_t)k, 0);
        uint32_t heap0 = g_heap, sp_save = C.r[15]; g_seq_nn = 0;
        g_rom_err_armed = 1;
        if (setjmp(g_rom_err)) { g_rom_err_armed = 0; C.r[15] = sp_save; SEQ_BAD("ROM-Fehler %s in %s", g_rom_err_msg, bn); g_heap = heap0; continue; }
        { uint32_t ia[1] = { 0 }; rom_call(0x8c0d4c90u, ia, 1, 0, 0); }
        g_rom_err_armed = 0;
        uint32_t H = 0x8c2cd128u, E = RD32(&C, H + 8);
        if ((int)RD16(&C, H) != sq.entry_count || RD16(&C, H + 4) != (sq.loop_restart > 0 ? sq.loop_restart : 0) || RD16(&C, H + 2) != (sq.loop_restart > 0))
            SEQ_BAD("%s Kopf ROM %u/%u/%u Port %d/%u", bn, RD16(&C, H), RD16(&C, H + 2), RD16(&C, H + 4), sq.entry_count, sq.loop_restart);
        for (int i = 0; i < sq.entry_count; i++, steps++) {
            const SeqEntry *e = &sq.entries[i]; uint32_t S = E + 12u * (uint32_t)i;
            int id = RD16(&C, S);
            if (id >= g_seq_nn || strcasecmp(g_seq_names[id], e->sample) || RD16(&C, S + 2) != e->duration || RD16(&C, S + 4) != e->sample_loop
                || RD16(&C, S + 6) != e->pitch || sh4_rf(S + 8) != e->volume) {
                SEQ_BAD("%s Schritt %d: ROM '%s' %u %u %u %g / Port '%s' %u %u %u %g", bn, i, id < g_seq_nn ? g_seq_names[id] : "?", RD16(&C, S + 2), RD16(&C, S + 4), RD16(&C, S + 6), sh4_rf(S + 8),
                        e->sample, e->duration, e->sample_loop, e->pitch, e->volume); break; }
        }
        g_heap = heap0;
    }
    pclose(pl);
    printf("   SEQ: %d Dateien, %ld Schritte verglichen\n", files, steps);
    return report("FUN_8c0d4c90 Klangsequenzen (.SEQ)", (double)diff + (files ? 0 : 1), 0, ex);
}

/* (1252) The .ACT segment query: ROM FUN_8c045f7c(rec, start, end, tree,
 * [stack] node) -- clip at the split planes, at each leaf accept a clipped
 * endpoint within 0.1 of a polygon plane and inside it (FUN_8c0a06f4), FIRST
 * hit -- against the port's act_query_segment_masked() (Moller-Trumbore,
 * nearest).  Segments: through random polygons along their normal, and free
 * random ones in the tree's bounding box.  Counts agreement; reports where
 * the two disagree. */
static uint32_t rom_act_tree(const uint8_t *buf, long len)
{
    g_rd = buf; g_rd_len = len;
    uint32_t cnt = buf[12] | buf[13] << 8 | buf[14] << 16 | (uint32_t)buf[15] << 24; g_rd_pos = 16;
    uint32_t root = g_heap; g_heap += 32; for (int k = 0; k < 16; k++) WR8(&C, root + (uint32_t)k, 0);
    uint32_t nodes = g_heap; g_heap += (32u * cnt + 31) & ~31u; WR32(&C, root + 12, nodes);
    { uint32_t ia[3] = { root, 1, 0 }; rom_call(0x8c0433bcu, ia, 3, 0, 0); }
    { uint32_t ia[2] = { root, 1 }; rom_call(0x8c043330u, ia, 2, 0, 0); }
    if (cnt) { uint32_t ia[2] = { root, nodes }; rom_call(0x8c04366cu, ia, 2, 0, 0); }
    return root;
}
static int g_actq_mode = 1;
static int rom_act_query(uint32_t root, const float a[3], const float b[3], float hit[3], unsigned *mask)
{
    uint32_t rec = SCR + 0x700u; for (int k = 0; k < 0x2c; k += 4) WR32(&C, rec + (uint32_t)k, 0);
    WR16(&C, rec + 0x28, 0xffff);
    put3(SCR + 0x740u, a); put3(SCR + 0x750u, b);
    uint32_t sp = C.r[15]; C.r[15] -= 16;
    if (g_actq_mode == 1 || g_actq_mode == 0) {   /* FUN_8c045f7c / (mode 0) FUN_8c045900 (rec, start, end, tree, [node]) */
        WR32(&C, C.r[15], RD32(&C, root + 12));
        uint32_t ia[4] = { rec, SCR + 0x740u, SCR + 0x750u, root };
        for (int i = 0; i < 4; i++) C.r[4 + i] = ia[i];
        C.pr = 0xdeadbeefu; sh4_call(&C, g_actq_mode ? 0x8c045f7cu : 0x8c045900u);
    } else {                  /* FUN_8c046664(rec, origin, start, end, [tree, node]) */
        WR32(&C, C.r[15], root); WR32(&C, C.r[15] + 4, RD32(&C, root + 12));
        uint32_t ia[4] = { rec, SCR + 0x740u, SCR + 0x740u, SCR + 0x750u };
        for (int i = 0; i < 4; i++) C.r[4 + i] = ia[i];
        C.pr = 0xdeadbeefu; sh4_call(&C, 0x8c046664u);
    }
    fesetround(FE_TONEAREST);
    C.r[15] = sp;
    int h = (int)C.r[0];
    for (int k = 0; k < 3; k++) hit[k] = sh4_rf(rec + 4u * (uint32_t)k);
    *mask = RD16(&C, rec + 0x2a);
    return h;
}
static int t_actq(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    const char *files_env = getenv("BENCH_ACTQ_FILES");
    char cmd[700]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*COLLISIONS*' -iname '*_COL.ACT' | sort | awk 'NR%%%d==1'", assets, files_env ? atoi(files_env) : 8);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("ACT-Abfrage", 1, 0, "find fehlgeschlagen");
    char path[600], ex[500] = ""; int files = 0;
    long n = 0, both = 0, none = 0, rom_only = 0, port_only = 0, far = 0; double dmax = 0;
    int per = getenv("BENCH_ACTQ_N") ? atoi(getenv("BENCH_ACTQ_N")) : 2000;
    g_actq_mode = getenv("BENCH_ACTQ_MODE") ? atoi(getenv("BENCH_ACTQ_MODE")) : 1;
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len) || pt.poly_count == 0) { free(buf); continue; }
        uint32_t heap0 = g_heap; uint32_t root = rom_act_tree(buf, len); files++;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < pt.point_count; i++) for (int k = 0; k < 3; k++) { if (pt.points[i][k] < lo[k]) lo[k] = pt.points[i][k]; if (pt.points[i][k] > hi[k]) hi[k] = pt.points[i][k]; }
        for (int q = 0; q < per; q++, n++) {
            float a[3], b[3];
            if (q % 4 != 3) {   /* through a random polygon along its normal */
                const ActPolygon *po = &pt.polys[(int)urand(0, (float)pt.poly_count - 0.01f)];
                if (po->vert_count < 3) { q--; continue; }
                float c[3] = { 0, 0, 0 }; for (int v = 0; v < po->vert_count; v++) for (int k = 0; k < 3; k++) c[k] += pt.points[po->indices[v]][k] / po->vert_count;
                float L = urand(5.0f, 400.0f), sk = urand(-0.3f, 0.3f);
                for (int k = 0; k < 3; k++) { a[k] = c[k] + po->normal[k] * L + urand(-20, 20) * sk; b[k] = c[k] - po->normal[k] * L * urand(0.2f, 1.5f); }
            } else for (int k = 0; k < 3; k++) { a[k] = urand(lo[k], hi[k]); b[k] = urand(lo[k], hi[k]); }
            float rh[3]; unsigned rm = 0; int r = rom_act_query(root, a, b, rh, &rm);
            ActHit ph; int p = (getenv("BENCH_ACTQ_OLD") && getenv("BENCH_ACTQ_OLD")[0] == '1') ? act_query_segment_masked(&pt, a, b, 0xffff, &ph)
                                                        : act_query_segment_rom(&pt, a, b, 0xffff, g_actq_mode ? g_actq_mode : 1, &ph);
            if (r && p) { both++; double d = sqrt((rh[0]-ph.point[0])*(rh[0]-ph.point[0]) + (rh[1]-ph.point[1])*(rh[1]-ph.point[1]) + (rh[2]-ph.point[2])*(rh[2]-ph.point[2]));
                if (d > dmax) dmax = d; if (d > 1.0) { far++; if (!ex[0]) snprintf(ex, sizeof ex, "%s: beide treffen, %.1f auseinander (ROM %.1f %.1f %.1f, Port %.1f %.1f %.1f)", bn, d, rh[0], rh[1], rh[2], ph.point[0], ph.point[1], ph.point[2]); } }
            else if (!r && !p) none++;
            else if (r) { rom_only++; if (getenv("BENCH_ACTQ_TRACE") && rom_only < 4) printf("   nur ROM: %s (%.1f %.1f %.1f)->(%.1f %.1f %.1f) Treffer %.1f %.1f %.1f\n", bn, a[0], a[1], a[2], b[0], b[1], b[2], rh[0], rh[1], rh[2]); }
            else { port_only++; if (getenv("BENCH_ACTQ_TRACE") && port_only < 4) printf("   nur Port: %s (%.1f %.1f %.1f)->(%.1f %.1f %.1f) Treffer %.1f %.1f %.1f\n", bn, a[0], a[1], a[2], b[0], b[1], b[2], ph.point[0], ph.point[1], ph.point[2]); }
        }
        act_free(&pt); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   ACT-Abfrage: %d Baeume, %ld Strecken: beide %ld, keiner %ld, NUR ROM %ld, NUR PORT %ld; beide aber > 1 auseinander %ld (max %.1f)\n",
           files, n, both, none, rom_only, port_only, far, dmax);
    return report("FUN_8c045f7c Strecke gegen .ACT", (double)(rom_only + port_only + far), 0, ex);
}

/* (1256) The SPHERE query: ROM FUN_8c0440b0(tree, node, centre, mask, r)
 * against act_query_sphere_rom.  Spheres near random polygons (offset along
 * the normal by up to 1.5 r, sideways jitter) and free ones in the box;
 * radius 10..80; mask 0x100 (the hero's) or 0xffff. */
/* (1279) FUN_8c0a1ec0(size): the second allocator (size in r4) */
static void hk_alloc_r4(SH4 *c)
{
    uint32_t sz = (c->r[4] + 31) & ~31u;
    if (g_heap + sz > 0x8ccf0000u) { fprintf(stderr, "[bench] Zuteiler voll (%08x + %u)\n", g_heap, sz); exit(3); }
    c->r[0] = sz ? g_heap : 0;
    g_heap += sz;
}
static uint32_t g_ct_poly[64]; static int g_ct_n;
static void hk_contact(SH4 *c) { if (g_ct_n < 64) g_ct_poly[g_ct_n] = c->r[5]; g_ct_n++; c->r[0] = 0; }
static int t_acts(const char *assets)
{
    int contacts = getenv("BENCH_ACTS_CONTACTS") != NULL;
    if (contacts) sh4_hook(0x8c03e0d8u, hk_contact);
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    const char *files_env = getenv("BENCH_ACTQ_FILES");
    char cmd[700]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*COLLISIONS*' -iname '*_COL.ACT' | sort | awk 'NR%%%d==1'", assets, files_env ? atoi(files_env) : 8);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("ACT-Kugel", 1, 0, "find fehlgeschlagen");
    char path[600], ex[500] = ""; int files = 0;
    long n = 0, both = 0, none = 0, rom_only = 0, port_only = 0;
    int per = getenv("BENCH_ACTQ_N") ? atoi(getenv("BENCH_ACTQ_N")) : 2000;
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len) || pt.poly_count == 0) { free(buf); continue; }
        uint32_t heap0 = g_heap; uint32_t root = rom_act_tree(buf, len); files++;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < pt.point_count; i++) for (int k = 0; k < 3; k++) { if (pt.points[i][k] < lo[k]) lo[k] = pt.points[i][k]; if (pt.points[i][k] > hi[k]) hi[k] = pt.points[i][k]; }
        for (int q = 0; q < per; q++, n++) {
            float c[3], r = urand(10.0f, 80.0f); unsigned mask = (q & 1) ? 0x100u : 0xffffu;
            if (q % 4 != 3) {
                const ActPolygon *po = &pt.polys[(int)urand(0, (float)pt.poly_count - 0.01f)];
                if (po->vert_count < 3) { q--; continue; }
                int v = (int)urand(0, (float)po->vert_count - 0.01f);
                float m[3] = { 0, 0, 0 }; for (int w = 0; w < po->vert_count; w++) for (int k = 0; k < 3; k++) m[k] += pt.points[po->indices[w]][k] / po->vert_count;
                float f = urand(0.0f, 1.3f), off = urand(-1.5f, 1.5f) * r;   /* between centroid and a corner, past it */
                for (int k = 0; k < 3; k++) c[k] = m[k] + (pt.points[po->indices[v]][k] - m[k]) * f + po->normal[k] * off;
            } else for (int k = 0; k < 3; k++) c[k] = urand(lo[k], hi[k]);
            put3(SCR + 0x740u, c);
            uint32_t ia[4] = { root, RD32(&C, root + 12), SCR + 0x740u, mask };
            int rr, p;
            if (contacts) {   /* FUN_8c043e70: how many polygons, and which */
                WR32(&C, 0x8c148d30u, 0); g_ct_n = 0;
                rom_call(0x8c043e70u, ia, 4, &r, 1);
                int idx[256]; int pn = act_sphere_contacts(&pt, c, r, mask, idx, 256);
                rr = g_ct_n; p = pn;
                if (rr == p) {   /* same set? ROM poly address -> index via the tree's poly array */
                    uint32_t pbase = 0; (void)pbase;
                }
                if (rr != p) {
                    static int shown = 0;
                    if (getenv("BENCH_ACTQ_TRACE") && shown++ < 6) {
                        printf("   Kontakte ROM %d Port %d bei (%.1f %.1f %.1f) r %.1f m %#x:", rr, p, c[0], c[1], c[2], r, mask);
                        for (int k = 0; k < p && k < 8; k++) printf(" P%d", idx[k]);
                        printf(" | ROM-Polyadr:");
                        uint32_t pbase = RD32(&C, RD32(&C, root + 12) ? root + 16 : root + 16);
                        (void)pbase;
                        for (int k = 0; k < rr && k < 8; k++) printf(" %08x", g_ct_poly[k]);
                        printf("\n");
                    }
                    rr = 1; p = 0;
                } else { rr = p = (rr > 0); }
            } else {
                rom_call(0x8c0440b0u, ia, 4, &r, 1);
                rr = C.r[0] != 0; p = act_query_sphere_rom(&pt, c, r, mask);
            }
            if (rr && p) both++; else if (!rr && !p) none++;
            else { if (rr) rom_only++; else port_only++;
                   if (!ex[0]) snprintf(ex, sizeof ex, "%s: Kugel (%.1f %.1f %.1f) r %.1f Maske %#x: ROM %d Port %d", bn, c[0], c[1], c[2], r, mask, rr, p);
                   if (getenv("BENCH_ACTQ_TRACE") && rom_only + port_only < 6) printf("   %s (%.2f %.2f %.2f) r %.2f m %#x ROM %d Port %d\n", bn, c[0], c[1], c[2], r, mask, rr, p); }
        }
        act_free(&pt); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   ACT-Kugel: %d Baeume, %ld Kugeln: beide %ld, keiner %ld, NUR ROM %ld, NUR PORT %ld\n", files, n, both, none, rom_only, port_only);
    return report("FUN_8c0440b0 Kugel gegen .ACT", (double)(rom_only + port_only), 0, ex);
}

/* (1278) BENCH_SLIDE="<file.ACT>:fx:fy:fz:tx:ty:tz" -- the hero's swept body
 * FUN_8c0444e2(out, tree, obj, from, r = 40; stack: to, mask 0x100), as
 * FUN_8c044e1c calls it, at one given step.  The hulls (FUN_8c03fef8) are
 * hooked off.  Prints the ROM's result: does it slide at a convex corner
 * where two contacts have the same normal? */
static void hk_nohull(SH4 *c) { c->r[0] = 0; }
static int t_slide(const char *spec)
{
    char file[600]; float f[3], t[3];
    const char *col = strchr(spec, ':'); if (!col) return 0;
    snprintf(file, sizeof file, "%.*s", (int)(col - spec), spec);
    if (sscanf(col + 1, "%f:%f:%f:%f:%f:%f", &f[0], &f[1], &f[2], &t[0], &t[1], &t[2]) != 6) return 0;
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c03fef8u, hk_nohull);
    sh4_hook(0x8c0a1ec0u, hk_alloc_r4);   /* (1279) FUN_8c0a0364's allocator: the contact records' corner lists */
    long len; uint8_t *buf = slurp(file, &len); if (!buf) { printf("   %s fehlt\n", file); return 0; }
    uint32_t root = rom_act_tree(buf, len);
    uint32_t obj = SCR + 0x1000u; for (int k = 0; k < 0x400; k += 4) WR32(&C, obj + (uint32_t)k, 0);
    WR8(&C, obj + 0x1e3u, 1);
    put3(SCR + 0x740u, f); put3(SCR + 0x750u, t);
    float o[3] = { 0, 0, 0 }; put3(SCR + 0x760u, o);
    uint32_t sp = C.r[15]; C.r[15] -= 8;
    WR32(&C, C.r[15], SCR + 0x750u); WR32(&C, C.r[15] + 4, 0x100u);
    uint32_t ia[4] = { SCR + 0x760u, root, obj, SCR + 0x740u }; float r = 40.0f;
    rom_call(0x8c0444e0u, ia, 4, &r, 1);
    C.r[15] = sp;
    float res[3] = { sh4_rf(SCR + 0x760u), sh4_rf(SCR + 0x764u), sh4_rf(SCR + 0x768u) };
    printf("   ROM FUN_8c0444e2: von %.9g %.9g %.9g nach %.9g %.9g %.9g -> %.9g %.9g %.9g (Weg %.4f, Kontakte %u)\n",
           f[0], f[1], f[2], t[0], t[1], t[2], res[0], res[1], res[2],
           sqrtf((res[0]-f[0])*(res[0]-f[0]) + (res[2]-f[2])*(res[2]-f[2])), RD32(&C, 0x8c148d30u));
    free(buf);
    return 1;
}

/* (1279) BENCH_SLIDES=1: the port's act_sweep_slide (act_sweep.c, the code
 * the game runs) against the ROM's FUN_8c0444e2 on random steps: `from`
 * 30..70 off a random polygon (along its normal, sideways jitter), a step
 * of 2..40 in a random horizontal direction, r 40 / mask 0x100 (hero) or
 * r 40 / 0x200 (enemy) or r 15 / 0x400 (spider).  Only steps whose start
 * is clear of the tree count (FUN_8c044380 stays put otherwise -- tested
 * separately as "touching start").  The world is the tree only (hulls
 * hooked off on the ROM side). */
#include "../src/act_sweep.h"
typedef struct { const ActTree *t; float r; unsigned mask; } SlW;
static int slw_touches(void *u, const float c[3]) { SlW *w = u; return act_query_sphere_rom(w->t, c, w->r, w->mask); }
static int slw_contacts(void *u, const float c[3], ActSweepPoly *out, int max)
{
    SlW *w = u; int idx[ACT_SWEEP_MAXC];
    int k = act_sphere_contacts(w->t, c, w->r, w->mask, idx, max), n = 0;
    for (int i = 0; i < k; i++) {
        const ActPolygon *po = &w->t->polys[idx[i]];
        int m = po->vert_count > 32 ? 32 : po->vert_count;
        for (int j = 0; j < m; j++) memcpy(out[n].v[j], w->t->points[po->indices[j]], sizeof out[n].v[j]);
        out[n].n = m; n++;
    }
    return n;
}
static int t_slides(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c03fef8u, hk_nohull);
    sh4_hook(0x8c0a1ec0u, hk_alloc_r4);   /* (1279) FUN_8c0a0364's allocator: the contact records' corner lists */
    const char *files_env = getenv("BENCH_ACTQ_FILES");
    char cmd[700]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*COLLISIONS*' -iname '*_COL.ACT' | sort | awk 'NR%%%d==1'", assets, files_env ? atoi(files_env) : 8);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("Gleitzug", 1, 0, "find fehlgeschlagen");
    char path[600], ex[500] = ""; int files = 0;
    long n = 0, same = 0, far = 0, slid_rom = 0, blocked = 0, stuck_both = 0; double dmax = 0;
    int per = getenv("BENCH_ACTQ_N") ? atoi(getenv("BENCH_ACTQ_N")) : 1000;
    int brk_on = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
    uint32_t obj = SCR + 0x1000u;
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len) || pt.poly_count == 0) { free(buf); continue; }
        uint32_t heap0 = g_heap; uint32_t root = rom_act_tree(buf, len); files++;
        for (int q = 0; q < per; q++) {
            int kind = q % 3;
            float r = kind == 2 ? 15.0f : 40.0f; unsigned mask = kind == 0 ? 0x100u : (kind == 1 ? 0x200u : 0x400u);
            const ActPolygon *po = &pt.polys[(int)urand(0, (float)pt.poly_count - 0.01f)];
            if (po->vert_count < 3) continue;
            int v = (int)urand(0, (float)po->vert_count - 0.01f);
            float m[3] = { 0, 0, 0 }; for (int w = 0; w < po->vert_count; w++) for (int k = 0; k < 3; k++) m[k] += pt.points[po->indices[w]][k] / po->vert_count;
            float fc = urand(0.0f, 1.2f), off = urand(r * 1.02f, r * 1.8f);
            float f[3], t[3];
            for (int k = 0; k < 3; k++) f[k] = m[k] + (pt.points[po->indices[v]][k] - m[k]) * fc + po->normal[k] * off;
            SlW sw = { &pt, r, mask };
            if (act_query_sphere_rom(&pt, f, r, mask)) continue;          /* start must be clear */
            float a = urand(0.0f, 6.2831853f), stp = urand(2.0f, 40.0f);
            t[0] = f[0] + cosf(a) * stp; t[1] = f[1]; t[2] = f[2] + sinf(a) * stp;
            if (!act_query_sphere_rom(&pt, t, r, mask)) continue;         /* only blocked steps are interesting */
            n++;
            /* ROM */
            WR8(&C, obj + 0x1e3u, 1);
            put3(SCR + 0x740u, f); put3(SCR + 0x750u, t);
            float z3[3] = { 0, 0, 0 }; put3(SCR + 0x760u, z3);
            uint32_t sp = C.r[15]; C.r[15] -= 8;
            WR32(&C, C.r[15], SCR + 0x750u); WR32(&C, C.r[15] + 4, mask);
            uint32_t ia[4] = { SCR + 0x760u, root, obj, SCR + 0x740u };
            rom_call(0x8c0444e0u, ia, 4, &r, 1);
            C.r[15] = sp;
            float rr[3] = { sh4_rf(SCR + 0x760u), sh4_rf(SCR + 0x764u), sh4_rf(SCR + 0x768u) };
            /* port */
            ActSweepWorld w = { slw_touches, slw_contacts, &sw };
            float pr[3]; int slid = 0;
            act_sweep_slide(&w, f, t, pr, &slid);
            if (brk_on) pr[0] = brk(pr[0]);
            float d = sqrtf((rr[0]-pr[0])*(rr[0]-pr[0]) + (rr[1]-pr[1])*(rr[1]-pr[1]) + (rr[2]-pr[2])*(rr[2]-pr[2]));
            float rw = sqrtf((rr[0]-f[0])*(rr[0]-f[0]) + (rr[2]-f[2])*(rr[2]-f[2]));
            float pw = sqrtf((pr[0]-f[0])*(pr[0]-f[0]) + (pr[2]-f[2])*(pr[2]-f[2]));
            if (rw < 0.05f) blocked++;
            if (rw < 0.05f && pw < 0.05f) stuck_both++;
            if (slid) slid_rom++;
            if (d > dmax) dmax = d;
            static float tol = -1.0f;
            if (tol < 0.0f) { const char *te = getenv("BENCH_SLIDE_TOL"); tol = te ? (float)atof(te) : 0.5f; }
            if (d <= tol) same++;
            else {
                far++;
                if (!ex[0]) snprintf(ex, sizeof ex, "%s r %.0f m %#x: von (%.3f %.3f %.3f) nach (%.3f %.3f %.3f): ROM (%.3f %.3f %.3f) Port (%.3f %.3f %.3f)",
                                     bn, r, mask, f[0], f[1], f[2], t[0], t[1], t[2], rr[0], rr[1], rr[2], pr[0], pr[1], pr[2]);
                if (getenv("BENCH_ACTQ_TRACE") && far <= 6) {
                    float bo[3]; ActSweepPoly cc[ACT_SWEEP_MAXC]; int nc2 = 0;
                    act_sweep_move(&w, f, t, bo, cc, &nc2);
                    printf("   Kontakte ROM %u Port %d, Halbierung Port (%.4f %.4f %.4f)\n", RD32(&C, 0x8c148d30u), nc2, bo[0], bo[1], bo[2]);
                    {   /* the ROM's frame, still in RAM: r15 = entry sp - 0x1d8 */
                        uint32_t fr = (sp - 8u) - 0x1d8u;
                        printf("      ROM: Zahl %u, out (%.4f %.4f %.4f), dir (%.4f %.4f %.4f), P (%.4f %.4f %.4f), N0 (%.4f %.4f %.4f), i %u j %u\n",
                               RD32(&C, fr + 0x1b4u), sh4_rf(fr + 0x1a8u), sh4_rf(fr + 0x1acu), sh4_rf(fr + 0x1b0u),
                               sh4_rf(fr), sh4_rf(fr + 4), sh4_rf(fr + 8), sh4_rf(fr + 12), sh4_rf(fr + 16), sh4_rf(fr + 20),
                               sh4_rf(fr + 28), sh4_rf(fr + 32), sh4_rf(fr + 36), RD32(&C, fr + 0x1b8u), RD32(&C, fr + 24));
                    }
                    for (int k = 0; k < nc2 && k < 6; k++) {
                        float q[3]; act_polygon_nearest((const float (*)[3])cc[k].v, cc[k].n, bo, q);
                        printf("      Port-Kontakt %d: %d Ecken, naechster Punkt (%.3f %.3f %.3f)\n", k, cc[k].n, q[0], q[1], q[2]);
                    }
                }
                if (getenv("BENCH_ACTQ_TRACE") && far <= 6)
                    printf("   %s r %.0f m %#x: von %.4f %.4f %.4f nach %.4f %.4f %.4f ROM %.4f %.4f %.4f Port %.4f %.4f %.4f (d %.3f)\n",
                           bn, r, mask, f[0], f[1], f[2], t[0], t[1], t[2], rr[0], rr[1], rr[2], pr[0], pr[1], pr[2], d);
            }
        }
        act_free(&pt); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   Gleitzug: %d Baeume, %ld blockierte Schritte: gleich (<= Grenze) %ld, anders %ld (max %.3f); Port glitt %ld, ROM stand %ld, beide standen %ld\n",
           files, n, same, far, dmax, slid_rom, blocked, stuck_both);
    return report("FUN_8c0444e2 Gleitzug", (double)far, 0, ex);
}

/* (1279) BENCH_NEAREST=1: FUN_8c03e646(out, contact record, point) -- the
 * nearest point of a contact polygon, used for the slide normals of
 * FUN_8c0444e2 -- against act_polygon_nearest.  Records come from the ROM's
 * own FUN_8c043e70 (0x8c208404, 20 bytes each, count 0x8c148d30), the port
 * polygons from act_sphere_contacts; pairs in collection order. */
static int t_nearest(const char *assets)
{
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ec0u, hk_alloc_r4);
    const char *files_env = getenv("BENCH_ACTQ_FILES");
    char cmd[700]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*COLLISIONS*' -iname '*_COL.ACT' | sort | awk 'NR%%%d==1'", assets, files_env ? atoi(files_env) : 8);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("Naechster Punkt", 1, 0, "find fehlgeschlagen");
    char path[600], ex[600] = ""; long n = 0, far = 0, cnt_diff = 0; double dmax = 0; int shown = 0;
    int per = getenv("BENCH_ACTQ_N") ? atoi(getenv("BENCH_ACTQ_N")) : 1000;
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len) || pt.poly_count == 0) { free(buf); continue; }
        uint32_t heap0 = g_heap; uint32_t root = rom_act_tree(buf, len);
        for (int q = 0; q < per; q++) {
            float c[3], r = 40.0f; unsigned mask = 0xffffu;
            const ActPolygon *po = &pt.polys[(int)urand(0, (float)pt.poly_count - 0.01f)];
            if (po->vert_count < 3) continue;
            int v = (int)urand(0, (float)po->vert_count - 0.01f);
            float m[3] = { 0, 0, 0 }; for (int w = 0; w < po->vert_count; w++) for (int k = 0; k < 3; k++) m[k] += pt.points[po->indices[w]][k] / po->vert_count;
            float fc = urand(0.0f, 1.4f), off = urand(-1.0f, 1.0f) * r;
            for (int k = 0; k < 3; k++) c[k] = m[k] + (pt.points[po->indices[v]][k] - m[k]) * fc + po->normal[k] * off;
            put3(SCR + 0x740u, c);
            WR32(&C, 0x8c148d30u, 0);
            uint32_t ia[4] = { root, RD32(&C, root + 12), SCR + 0x740u, mask };
            rom_call(0x8c043e70u, ia, 4, &r, 1);
            int rn = (int)RD32(&C, 0x8c148d30u);
            int idx[256]; int pn = act_sphere_contacts(&pt, c, r, mask, idx, 256);
            if (rn != pn) { cnt_diff++; continue; }
            for (int k = 0; k < pn; k++) {
                uint32_t rec = 0x8c208404u + 20u * (uint32_t)k;
                uint32_t ib[3] = { SCR + 0x780u, rec, SCR + 0x740u };
                rom_call(0x8c03e646u, ib, 3, 0, 0);
                float rq[3] = { sh4_rf(SCR + 0x780u), sh4_rf(SCR + 0x784u), sh4_rf(SCR + 0x788u) };
                const ActPolygon *pp = &pt.polys[idx[k]];
                float vv[32][3]; int nv = pp->vert_count > 32 ? 32 : pp->vert_count;
                for (int j = 0; j < nv; j++) memcpy(vv[j], pt.points[pp->indices[j]], sizeof vv[j]);
                float pq[3];
                if (getenv("BENCH_NEAREST_RZ")) fesetround(FE_TOWARDZERO);   /* (1280) the ROM's rounding */
                act_polygon_nearest((const float (*)[3])vv, nv, c, pq);
                fesetround(FE_TONEAREST);
                float d = sqrtf((rq[0]-pq[0])*(rq[0]-pq[0]) + (rq[1]-pq[1])*(rq[1]-pq[1]) + (rq[2]-pq[2])*(rq[2]-pq[2]));
                n++; if (d > dmax) dmax = d;
                if (d > 0.01f) {
                    far++;
                    {   /* (1280) a tie? both points' distance to the centre */
                        static double gmax = 0; double dr = 0, dp = 0;
                        for (int k2 = 0; k2 < 3; k2++) { dr += (rq[k2]-c[k2])*(rq[k2]-c[k2]); dp += (pq[k2]-c[k2])*(pq[k2]-c[k2]); }
                        double g = fabs(sqrt(dr) - sqrt(dp)); if (g > gmax) gmax = g;
                        if (getenv("BENCH_NEAREST_GAP")) printf("   Abstand ROM %.5f Port %.5f (Luecke %.6f, max %.6f)\n", sqrt(dr), sqrt(dp), g, gmax);
                    }
                    if (!ex[0]) snprintf(ex, sizeof ex, "%s Punkt (%.3f %.3f %.3f) Poly %d (%d Ecken): ROM (%.3f %.3f %.3f) Port (%.3f %.3f %.3f)",
                                         bn, c[0], c[1], c[2], idx[k], nv, rq[0], rq[1], rq[2], pq[0], pq[1], pq[2]);
                    if (getenv("BENCH_ACTQ_TRACE") && shown++ < 4) {
                        printf("   %s Punkt (%.3f %.3f %.3f) Poly %d: ROM (%.3f %.3f %.3f) Port (%.3f %.3f %.3f); Satz N (%.4f %.4f %.4f) D %.3f; Port-N (%.4f %.4f %.4f) D %.3f\n",
                               bn, c[0], c[1], c[2], idx[k], rq[0], rq[1], rq[2], pq[0], pq[1], pq[2],
                               sh4_rf(rec), sh4_rf(rec + 4), sh4_rf(rec + 8), sh4_rf(rec + 12),
                               pp->normal[0], pp->normal[1], pp->normal[2], pp->plane_d);
                        uint32_t vl = RD32(&C, rec + 16), vc = RD32(&C, vl), vp = RD32(&C, vl + 4);
                        printf("      ROM-Ecken %u:", vc);
                        for (uint32_t j = 0; j < vc && j < 8; j++) printf(" (%.2f %.2f %.2f)", sh4_rf(vp + 12*j), sh4_rf(vp + 12*j + 4), sh4_rf(vp + 12*j + 8));
                        printf("\n      Port-Ecken %d:", nv);
                        for (int j = 0; j < nv; j++) printf(" (%.2f %.2f %.2f)", vv[j][0], vv[j][1], vv[j][2]);
                        printf("\n");
                    }
                }
            }
        }
        act_free(&pt); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   Naechster Punkt: %ld Kontaktpaare, %ld > 0,01 auseinander (max %.3f); Kontaktzahl verschieden: %ld Kugeln\n", n, far, dmax, cnt_diff);
    return report("FUN_8c03e646 naechster Punkt", (double)far, 0, ex);
}

/* (1293) BENCH_PCLIP=1: the polygon library of the vehicle collision --
 * FUN_8c0a0544 (classify) and FUN_8c0a08ec (clip to the front) against
 * act_poly_clip.c.  Random convex 3..9-gons in random planes, cut by random
 * planes through or near them; every 8th plane is the polygon's own. */
#include "../src/act_poly_clip.h"
static int t_pclip(void)
{
    sh4_hook(0x8c0a1ec0u, hk_alloc_r4); sh4_hook(0x8c09bf34u, hk_alloc);
    long n = 0, cls_bad = 0, cnt_bad = 0, pt_bad = 0; double dmax = 0; char ex[400] = "";
    int brk_on = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
    int N = getenv("BENCH_PCLIP_N") ? atoi(getenv("BENCH_PCLIP_N")) : 20000;
    for (int q = 0; q < N; q++, n++) {
        ActPoly P; P.n = 3 + (int)urand(0, 6.99f);
        float c[3] = { urand(-3e4f, 3e4f), urand(-2e3f, 2e3f), urand(-3e4f, 3e4f) };
        float nn[3] = { urand(-1, 1), urand(-1, 1), urand(-1, 1) };
        float l = sqrtf(nn[0]*nn[0] + nn[1]*nn[1] + nn[2]*nn[2]); if (l < 1e-3f) { q--; continue; }
        for (int k = 0; k < 3; k++) nn[k] /= l;
        float u[3] = { nn[1], -nn[0], 0 }; if (fabsf(nn[2]) > 0.9f) { u[0] = 0; u[1] = nn[2]; u[2] = -nn[1]; }
        l = sqrtf(u[0]*u[0] + u[1]*u[1] + u[2]*u[2]); for (int k = 0; k < 3; k++) u[k] /= l;
        float v[3] = { nn[1]*u[2] - nn[2]*u[1], nn[2]*u[0] - nn[0]*u[2], nn[0]*u[1] - nn[1]*u[0] };
        float r = urand(20.0f, 200.0f);
        for (int i = 0; i < P.n; i++) {
            float a = 6.2831853f * ((float)i + urand(0.1f, 0.9f)) / (float)P.n;
            for (int k = 0; k < 3; k++) P.p[i][k] = c[k] + (u[k] * cosf(a) + v[k] * sinf(a)) * r;
        }
        float pl[4];
        if (q % 8 == 7) { pl[0] = nn[0]; pl[1] = nn[1]; pl[2] = nn[2]; pl[3] = -(nn[0]*c[0] + nn[1]*c[1] + nn[2]*c[2]); }
        else {
            float m[3] = { urand(-1, 1), urand(-1, 1), urand(-1, 1) };
            l = sqrtf(m[0]*m[0] + m[1]*m[1] + m[2]*m[2]); if (l < 1e-3f) { q--; continue; }
            for (int k = 0; k < 3; k++) pl[k] = m[k] / l;
            float off = urand(-1.3f, 1.3f) * r;
            pl[3] = -(pl[0]*c[0] + pl[1]*c[1] + pl[2]*c[2]) + off;
        }
        /* ROM polygon: {count, ptr} at SCR+0x2000, points at SCR+0x2100 */
        uint32_t PA = SCR + 0x2000u, PP = SCR + 0x2100u;
        WR32(&C, PA, (uint32_t)P.n); WR32(&C, PA + 4, PP);
        for (int i = 0; i < P.n; i++) put3(PP + 12u * (uint32_t)i, P.p[i]);
        uint32_t ia[1] = { PA };
        rom_call(0x8c0a0544u, ia, 1, pl, 4);
        int rc = (int)C.r[0];
        int pc = actp_classify(&P, pl);
        if (rc != pc) { cls_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "Klasse ROM %d Port %d (n %d)", rc, pc, P.n); }
        rom_call(0x8c0a08ecu, ia, 1, pl, 4);
        int rn = (int)RD32(&C, PA); uint32_t rp = RD32(&C, PA + 4);
        ActPoly Q = P; actp_clip_front(&Q, pl);
        if (brk_on && Q.n > 0) Q.p[0][0] += 1.0f;
        if (rn != Q.n) {
            cnt_bad++;
            if (!ex[0]) snprintf(ex, sizeof ex, "Ecken ROM %d Port %d (vorher %d, Klasse %d)", rn, Q.n, P.n, rc);
            if (getenv("BENCH_PCLIP_TRACE") && cnt_bad <= 5) {
                printf("   Ecken ROM %d Port %d, vorher %d, Klasse %d; Abstaende:", rn, Q.n, P.n, rc);
                for (int i = 0; i < P.n; i++) printf(" %.4f", pl[0]*P.p[i][0] + pl[1]*P.p[i][1] + pl[2]*P.p[i][2] + pl[3]);
                printf("\n");
            }
            continue;
        }
        for (int i = 0; i < rn; i++) {
            double d = 0; for (int k = 0; k < 3; k++) { double e = sh4_rf(rp + 12u * (uint32_t)i + 4u * (uint32_t)k) - Q.p[i][k]; d += e * e; }
            d = sqrt(d); if (d > dmax) dmax = d;
            if (d > 0.01) { pt_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "Ecke %d um %.3f anders (n %d)", i, d, rn); break; }
        }
    }
    printf("   Polygonschnitt: %ld Faelle, Klasse anders %ld, Eckenzahl anders %ld, Ecken anders %ld (max %.4f)\n", n, cls_bad, cnt_bad, pt_bad, dmax);
    return report("FUN_8c0a0544/08ec Polygonschnitt", (double)(cls_bad + cnt_bad + pt_bad), 0, ex);
}

/* (1294) BENCH_PCONT=1: FUN_8c045092/045288 -- the vehicle outline (the 9
 * points of (1290), y 50) placed at random on and around polygons of the
 * _col trees, random yaw and height, against actp_tree_contacts.  Compared:
 * the contact count and the sorted plane d of the contacts (ROM d = -port). */
static int cmp_f(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }
static int t_pcont(const char *assets)
{
    static const float hull[9][3] = { {-38,50,103},{0,50,110},{21,50,94},{27,50,62},{28,50,-67},{7,50,-100},{0,50,-105},{-7,50,-100},{-28,50,-67} };
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ec0u, hk_alloc_r4); sh4_hook(0x8c0a1ef4u, hk_free);
    const char *files_env = getenv("BENCH_ACTQ_FILES");
    char cmd[700]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*COLLISIONS*' -iname '*_COL.ACT' | sort | awk 'NR%%%d==1'", assets, files_env ? atoi(files_env) : 8);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("Polygon-Kontakte", 1, 0, "find fehlgeschlagen");
    char path[600], ex[500] = ""; int files = 0;
    long n = 0, same = 0, cnt_bad = 0, set_bad = 0, nonzero = 0;
    int per = getenv("BENCH_ACTQ_N") ? atoi(getenv("BENCH_ACTQ_N")) : 600;
    int brk_on = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len) || pt.poly_count == 0) { free(buf); continue; }
        uint32_t heap0 = g_heap; uint32_t root = rom_act_tree(buf, len); files++;
        for (int q = 0; q < per; q++) {
            const ActPolygon *po = &pt.polys[(int)urand(0, (float)pt.poly_count - 0.01f)];
            if (po->vert_count < 3) continue;
            float m[3] = { 0, 0, 0 };
            for (int w = 0; w < po->vert_count; w++) for (int k = 0; k < 3; k++) m[k] += pt.points[po->indices[w]][k] / po->vert_count;
            float yaw = urand(0, 6.2831853f), cy = cosf(yaw), sy = sinf(yaw);
            float base[3] = { m[0] + urand(-120, 120), m[1] + urand(-80, 30), m[2] + urand(-120, 120) };
            ActPoly P; P.n = 9;
            for (int i = 0; i < 9; i++) {
                P.p[i][0] = base[0] + hull[i][0] * cy + hull[i][2] * sy;
                P.p[i][1] = base[1] + hull[i][1];
                P.p[i][2] = base[2] - hull[i][0] * sy + hull[i][2] * cy;
            }
            uint32_t PA = SCR + 0x2000u, PP = SCR + 0x2100u;
            WR32(&C, PA, 9u); WR32(&C, PA + 4, PP);
            for (int i = 0; i < 9; i++) put3(PP + 12u * (uint32_t)i, P.p[i]);
            WR32(&C, 0x8c148d28u, 0); WR8(&C, 0x8c208400u, 0);
            uint32_t ia[3] = { root, PA, RD32(&C, root + 12) };
            rom_call(0x8c045092u, ia, 3, 0, 0);
            int rn = (int)RD32(&C, 0x8c148d28u);
            int idx[256];
            if (getenv("BENCH_PCONT_RZ")) fesetround(FE_TOWARDZERO);   /* the ROM's rounding, for the port side too */
            int pn = actp_tree_contacts(&pt, 0, &P, idx, 256);
            fesetround(FE_TONEAREST);
            if (brk_on && pn > 0) pn--;
            n++; if (rn) nonzero++;
            if (rn != pn && getenv("BENCH_PCONT_TRACE") && cnt_bad < 3) {
                printf("   %s ROM %d:", bn, rn);
                for (int k = 0; k < rn && k < 16; k++) { uint32_t pp = RD32(&C, 0x8c208268u + 4u * (uint32_t)k); printf(" (%.4f %.4f %.4f %.3f)", sh4_rf(pp), sh4_rf(pp + 4), sh4_rf(pp + 8), sh4_rf(pp + 12)); }
                printf("\n   Port %d:", pn);
                for (int k = 0; k < pn && k < 16; k++) { const ActPolygon *q2 = &pt.polys[idx[k]]; printf(" (%.4f %.4f %.4f %.3f)", -q2->normal[0], -q2->normal[1], -q2->normal[2], -q2->plane_d); }
                printf("\n");
            }
            if (rn != pn) {
                cnt_bad++;
                if (!ex[0]) snprintf(ex, sizeof ex, "%s: Kontakte ROM %d Port %d bei (%.1f %.1f %.1f) Gier %.3f", bn, rn, pn, base[0], base[1], base[2], yaw);
                continue;
            }
            float rd[256], pd[256];
            for (int k = 0; k < rn && k < 100; k++) rd[k] = sh4_rf(RD32(&C, 0x8c208268u + 4u * (uint32_t)k) + 12u);
            for (int k = 0; k < pn && k < 100; k++) pd[k] = -pt.polys[idx[k]].plane_d;
            int m2 = rn < 100 ? rn : 100;
            qsort(rd, (size_t)m2, sizeof(float), cmp_f); qsort(pd, (size_t)m2, sizeof(float), cmp_f);
            int ok = 1; for (int k = 0; k < m2; k++) if (fabsf(rd[k] - pd[k]) > 1e-2f) { ok = 0; break; }
            if (ok) same++; else { set_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "%s: gleiche Zahl %d, andere Polygone", bn, rn); }
        }
        act_free(&pt); free(buf); g_heap = heap0;
    }
    pclose(pl);
    printf("   Polygon-Kontakte: %d Baeume, %ld Lagen (%ld mit Kontakt): gleich %ld, Zahl anders %ld, Menge anders %ld\n",
           files, n, nonzero, same, cnt_bad, set_bad);
    return report("FUN_8c045092 Polygon gegen Baum", (double)(cnt_bad + set_bad), 0, ex);
}

/* (1297) BENCH_VRES=1: the vehicle resolver pieces of act_vehicle.c
 * against the ROM -- FUN_8c03e054 (record from the hull), FUN_8c03e308
 * (record-record test, the contact filter) and FUN_8c041114 (resolver),
 * fed with the SAME port records so each piece is judged alone. */
#include "../src/act_vehicle.h"
static void put_rec(uint32_t ra, uint32_t ph, uint32_t pp, const ActRec *r)
{
    put3(ra, r->n); sh4_wf(ra + 12, r->d); WR32(&C, ra + 16, ph);
    WR32(&C, ph, (uint32_t)r->v.n); WR32(&C, ph + 4, pp);
    for (int i = 0; i < r->v.n; i++) put3(pp + 12u * (uint32_t)i, r->v.p[i]);
}

/* (1306) Bodenprofil: ROM FUN_8c0798b0(A, B) gegen bprof_build.  Der GBSP-
 * Block kommt wie in t_gbsp durch FUN_8c0bc3c0 ins ROM-Gedaechtnis; die
 * Weltecken der Registerobjekte (HH_GVERT_DUMP) liegen als Objekte mit +0x24
 * hinter *0x8c2d3030.  Die Port-Seite liest denselben Baum aus dem ROM-
 * Gedaechtnis (der Leser ist durch t_gbsp belegt) und prueft den ALGORITHMUS.
 * Strecken: 71,3 lang (2 * (30,65 + 5), wie FUN_8c0f9058), Mitte nahe einem
 * Bodendreieck, Starthoehe Boden -20..+60. */
typedef struct { int n; float *v; } ProfReg;
static ProfReg *g_preg; static int g_npreg;
static uint32_t g_plist;
static int prof_tri(int tri, float v[3][3], int *surface, void *ctx)
{
    (void)ctx;
    uint32_t e = g_plist + 10u * (uint32_t)tri;
    int obj = RD16(&C, e);
    if (obj < 0 || obj >= g_npreg) return 0;
    for (int k = 0; k < 3; k++) {
        int vi = RD16(&C, e + 2u + 2u * (uint32_t)k);
        if (vi >= g_preg[obj].n) return 0;
        memcpy(v[k], g_preg[obj].v + 3 * vi, sizeof(float) * 3);
    }
    *surface = RD16(&C, e + 8u);
    return 1;
}
/* (1933) FUN_8c0f939c against bprof_bends: random polylines of 0..8 points with
 * steps, ramps and crests, both wheels, -40..274 km/h. */
static int t_bend(void)
{
    long bad = 0, airs = 0, cuts = 0, stops = 0, nt = 200000; char ex[200] = "";
    uint32_t rec = SCR + 0x3000u, fl = SCR + 0x3100u, vv = SCR + 0x3110u;
    sh4_wf(0x8c2e1500u, 274.0f);
    for (long t = 0; t < nt; t++) {
        int n = (int)urand(0, 8.99f); float s[8], y[8], cs = 0, cy = urand(-50, 50);
        for (int i = 0; i < n; i++) {
            s[i] = cs; y[i] = cy; float w = urand(0, 1);
            if (w < 0.3f) cy += urand(-90, 90);                                /* a step */
            else if (w < 0.6f) { cs += urand(1, 40); cy += urand(-4, 4); }
            else { cs += urand(1, 40); cy += urand(-40, 40); }
        }
        for (int i = 0; i < n; i++) { sh4_wf(0x8c240308u + 8u * (uint32_t)i, s[i]); sh4_wf(0x8c24030cu + 8u * (uint32_t)i, y[i]); }
        WR32(&C, 0x8c240304u, (uint32_t)n);
        float r = (t & 1) ? 27.26f : 30.65f, v = urand(-40, 274); int air = 0;
        sh4_wf(rec + 0x18u, v); WR32(&C, fl, 0);
        uint32_t ia[3] = { rec, vv, fl }; float fa[1] = { r }; 
        rom_call(0x8c0f939cu, ia, 3, fa, 1);
        float rv = sh4_rf(rec + 0x18u); int ra = (int)RD32(&C, fl);
        float pv = bprof_bends(n, s, y, r, v, 274.0f, &air);
        if (ra) airs++; if (rv != v) cuts++; if (rv == 0.0f) stops++;
        if (ra != air || fabsf(rv - pv) > 1e-3f * (1.0f + fabsf(v))) {
            bad++; if (!ex[0]) snprintf(ex, sizeof ex, "n %d v %.2f: ROM %.4f/%d Port %.4f/%d", n, v, rv, ra, pv, air);
        }
    }
    printf("   [knick] %ld Profile: %ld heben ab, %ld bremsen, %ld auf 0; verschieden %ld\n", nt, airs, cuts, stops, bad);
    return report("FUN_8c0f939c Knicke im Boden", (double)bad, 0, ex);
}
static long g_nground, g_gbad; static double g_gmax;
static int t_prof(const char *assets, const char *gdump, const char *vdump)
{
    FILE *df = fopen(gdump, "r"), *vf = fopen(vdump, "r");
    if (!df || !vf) { printf("Bodenprofil                        UEBERSPRUNGEN (%s / %s fehlt)\n", gdump, vdump); if (df) fclose(df); if (vf) fclose(vf); return 1; }
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    char line[600]; long off = -1; char arch[300] = "";
    while (fgets(line, sizeof line, df)) {
        char *q = strstr(line, " off "); if (!q) continue;
        long end; unsigned kn; int n;
        if (sscanf(q, " off %ld ende %ld knoten %u dreiecke %d", &off, &end, &kn, &n) == 4) { snprintf(arch, sizeof arch, "%.*s", (int)(q - line), line); break; }
    }
    fclose(df);
    long len; uint8_t *buf = arch[0] ? asw_bytes_glob(assets, arch, &len) : NULL;
    if (!buf) { fclose(vf); return report("Bodenprofil FUN_8c0798b0", 1, 0, "ASW fehlt"); }
    g_rd = buf; g_rd_len = len; g_rd_pos = off; g_heap = 0x8c900000u;
    { uint32_t ia[1] = { 1 }; rom_call(0x8c0bc3c0u, ia, 1, 0, 0); }
    free(buf);
    WR32(&C, 0x8c2402d4u, 1u);
    /* the registry: table, one 0x28-byte object each, +0x24 -> world vertices */
    g_npreg = 0; g_preg = NULL; int cap = 0;
    while (fgets(line, sizeof line, vf)) {
        int r, n; if (sscanf(line, "reg %d n %d", &r, &n) != 2) continue;
        if (r >= cap) { cap = r + 1024; g_preg = realloc(g_preg, sizeof(ProfReg) * (size_t)cap); }
        while (g_npreg <= r) { g_preg[g_npreg].n = 0; g_preg[g_npreg].v = NULL; g_npreg++; }
        g_preg[r].n = n; g_preg[r].v = malloc(sizeof(float) * 3 * (size_t)(n ? n : 1));
        for (int k = 0; k < n && fgets(line, sizeof line, vf); k++) {
            uint32_t b[3]; sscanf(line, "%x %x %x", &b[0], &b[1], &b[2]);
            for (int c = 0; c < 3; c++) memcpy(&g_preg[r].v[3 * k + c], &b[c], 4);
        }
    }
    fclose(vf);
    uint32_t tab = g_heap; g_heap += 4u * (uint32_t)g_npreg;
    for (int r = 0; r < g_npreg; r++) {
        uint32_t o = g_heap; g_heap += 0x28u; uint32_t va = g_heap; g_heap += 12u * (uint32_t)g_preg[r].n;
        if (g_heap > 0x8ccf0000u) { printf("   [prof] Zuteiler voll\n"); return report("Bodenprofil FUN_8c0798b0", 1, 0, "Speicher"); }
        WR32(&C, tab + 4u * (uint32_t)r, o); WR32(&C, o + 0x24u, va);
        for (int k = 0; k < 3 * g_preg[r].n; k++) sh4_wf(va + 4u * (uint32_t)k, g_preg[r].v[k]);
    }
    WR32(&C, 0x8c2d3030u, tab);
    /* the port's view of the same tree */
    uint32_t root = RD32(&C, 0x8c2402dcu); int nn = RD16(&C, 0x8c2402d8u);
    g_plist = RD32(&C, 0x8c2402ecu); int ntri = RD16(&C, 0x8c2402e8u);
    BpNode *nodes = calloc((size_t)nn, sizeof(BpNode));
    for (int i = 0; i < nn; i++) {
        uint32_t a = root + 24u * (uint32_t)i;
        for (int k = 0; k < 3; k++) nodes[i].p[k] = sh4_rf(a + 4u * (uint32_t)k);
        nodes[i].count = (int16_t)RD16(&C, a + 0xcu);
        nodes[i].left = RD16(&C, a + 0x14u); nodes[i].right = RD16(&C, a + 0x16u);
        if (nodes[i].count > 0) {
            uint16_t *l = malloc(sizeof(uint16_t) * (size_t)nodes[i].count); uint32_t lp = RD32(&C, a + 0x10u);
            for (int k = 0; k < nodes[i].count; k++) l[k] = RD16(&C, lp + 2u * (uint32_t)k);
            nodes[i].tris = l;
        }
    }
    printf("   [prof] %s: %d Knoten, %d Bodendreiecke, %d Registerobjekte\n", arch, nn, ntri, g_npreg);
    int N = getenv("BENCH_PROF_N") ? atoi(getenv("BENCH_PROF_N")) : 2000, tr = getenv("BENCH_PROF_TRACE") ? atoi(getenv("BENCH_PROF_TRACE")) : 0;
    int brk_on = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
    long cnt_bad = 0, pt_bad = 0, srf_bad = 0, runs = 0, wh_bad = 0; double emax = 0, wmax = 0; char ex[600] = "";
    uint32_t heap0 = g_heap;
    for (int q = 0; q < N; q++) {
        int t = (int)urand(0, (float)ntri - 0.01f);
        float v[3][3]; int sf; if (!prof_tri(t, v, &sf, 0)) continue;
        float c[3]; for (int k = 0; k < 3; k++) c[k] = (v[0][k] + v[1][k] + v[2][k]) / 3.0f;
        float ang = urand(0, 6.2831853f), h = 35.65f;
        c[0] += urand(-60, 60); c[2] += urand(-60, 60); c[1] += urand(-20, 60);
        float A[3] = { c[0] + cosf(ang) * h, c[1], c[2] + sinf(ang) * h }, B[3] = { c[0] - cosf(ang) * h, c[1], c[2] - sinf(ang) * h };
        put3(SCR, A); put3(SCR + 16, B);
        g_heap = heap0;
        { uint32_t ia[2] = { SCR, SCR + 16 }; rom_call(0x8c0798b0u, ia, 2, 0, 0); }
        int rn = (int)RD32(&C, 0x8c240304u), rs = RD16(&C, 0x8c240300u);
        BpProfile P; bprof_build(nodes, nn, prof_tri, 0, A, B, &P);
        if (brk_on && P.n > 1) P.y[1] += 1.0f;
        runs++;
        if (rn != P.n) { cnt_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "Lauf %d: Punkte ROM %d Port %d", q, rn, P.n); }
        if (rs != P.surface) srf_bad++;
        int m = rn < P.n ? rn : P.n, bad1 = 0; float e1 = 0;
        for (int i = 0; i < m; i++) {
            float es = fabsf(sh4_rf(0x8c240308u + 8u * (uint32_t)i) - P.s[i]), ey = fabsf(sh4_rf(0x8c24030cu + 8u * (uint32_t)i) - P.y[i]);
            float e = es > ey ? es : ey; if (e > 1e6f) e = 0;
            if (e > emax) emax = e;
            if (e > e1) e1 = e;
            if (e > 0.01f) bad1 = 1;
        }
        if (bad1) { pt_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "Lauf %d: Punkte weichen ab", q); }
        /* the wheel term on BOTH profiles (port circle code on the ROM points) */
        BpProfile R; R.n = rn > BP_MAX_POINTS ? BP_MAX_POINTS : rn;
        for (int i = 0; i < R.n; i++) { R.s[i] = sh4_rf(0x8c240308u + 8u * (uint32_t)i); R.y[i] = sh4_rf(0x8c24030cu + 8u * (uint32_t)i); }
        float sc = bprof_s(A, B, c), w1 = bprof_wheel(&R, sc, 30.65f), w2 = bprof_wheel(&P, sc, 30.65f);
        if (w1 > -1e6f || w2 > -1e6f) { float e = fabsf(w1 - w2); if (e > wmax) wmax = e; if (e > 0.01f) wh_bad++; }
        {   /* FUN_8c0f9058 itself: a matrix whose third row is the segment
             * direction tilted by a random pitch, P = the centre */
            float pit = urand(-0.4f, 0.4f), ax[3] = { cosf(ang) * cosf(pit), sinf(pit), sinf(ang) * cosf(pit) };
            uint32_t M = SCR + 0x100u;
            for (int k = 0; k < 12; k++) sh4_wf(M + 4u * (uint32_t)k, 0.0f);
            sh4_wf(M + 32u, ax[0]); sh4_wf(M + 36u, ax[1]); sh4_wf(M + 40u, ax[2]);
            float rr = (q & 1) ? 30.65f : 27.26f;
            uint32_t sp = C.r[15]; C.r[15] -= 12u; put3(C.r[15], c);
            { uint32_t ia[1] = { M }; rom_call(0x8c0f9058u, ia, 1, &rr, 1); }
            C.r[15] = sp;
            float gr = fr0(), gp = bprof_ground(nodes, nn, prof_tri, 0, ax, c, rr, 0);
            if (brk_on) gp += 0.5f;
            g_nground++;
            float e = fabsf(gr - gp); if (gr < -1e6f && gp < -1e6f) e = 0;
            if (e > g_gmax) g_gmax = e;
            if (e > 0.01f) { g_gbad++; if (getenv("BENCH_PROF_RAD")) printf("   [prof] Rad %d: ROM %.3f Port %.3f\n", q, gr, gp); }
        }
        if ((tr > 0 && q < tr) || (tr == -2 && (rn != P.n || e1 > 5.0f)) || (tr < 0 && tr != -2 && (rn != P.n || bad1))) {
            printf("   [prof] Lauf %d: ROM %d Punkte (Boden %d), Port %d (Boden %d)\n", q, rn, rs, P.n, P.surface);
            for (int i = 0; i < rn || i < P.n; i++)
                printf("      %2d ROM %9.2f %9.2f   Port %9.2f %9.2f\n", i, i < rn ? sh4_rf(0x8c240308u + 8u * (uint32_t)i) : 0.f, i < rn ? sh4_rf(0x8c24030cu + 8u * (uint32_t)i) : 0.f,
                       i < P.n ? P.s[i] : 0.f, i < P.n ? P.y[i] : 0.f);
            if (tr < 0 && tr != -2 && --tr < -6) tr = 0;
        }
    }
    printf("   [prof] %ld Laeufe: Punktzahl verschieden %ld, Punkte verschieden %ld (groesste %.3g), Bodenart verschieden %ld, Radhoehe verschieden %ld (groesste %.3g)\n",
           runs, cnt_bad, pt_bad, emax, srf_bad, wh_bad, wmax);
    printf("   [prof] FUN_8c0f9058: %ld Raeder, %ld verschieden (groesste %.3g)\n", g_nground, g_gbad, g_gmax);
    report("FUN_8c0f9058 Rad auf dem Profil", (double)g_gbad, 0, "");
    return report("FUN_8c0798b0 Bodenprofil", (double)(cnt_bad + pt_bad + srf_bad + wh_bad), 0, ex);
}

static int t_vres(const char *assets)
{
    static const float hull[9][3] = { {-38,50,103},{0,50,110},{21,50,94},{27,50,62},{28,50,-67},{7,50,-100},{0,50,-105},{-7,50,-100},{-28,50,-67} };
    sh4_hook(0x8c0a2388u, hk_fread); sh4_hook(0x8c09bf34u, hk_alloc); sh4_hook(0x8c04ca44u, hk_error);
    sh4_hook(0x8c0a1ec0u, hk_alloc_r4); sh4_hook(0x8c0a1ef4u, hk_free);
    char cmd[700]; snprintf(cmd, sizeof cmd, "find '%s' -ipath '*COLLISIONS*' -iname '*_COL.ACT' | sort | awk 'NR%%8==1'", assets);
    FILE *pl = popen(cmd, "r"); if (!pl) return report("Fahrzeugloeser", 1, 0, "find");
    char path[600], ex[600] = "";
    long x_true = 0, nrec = 0, rec_bad = 0, nx = 0, x_bad = 0, nres = 0, res_bad = 0, res_zero_r = 0, res_zero_p = 0; double rmax = 0;
    int per = getenv("BENCH_ACTQ_N") ? atoi(getenv("BENCH_ACTQ_N")) : 300;
    int brk_on = getenv("BENCH_BREAK") && getenv("BENCH_BREAK")[0] == '1';
    int tr = getenv("BENCH_VRES_TRACE") ? atoi(getenv("BENCH_VRES_TRACE")) : 0;
    static ActRec recs[64];
    while (fgets(path, sizeof path, pl)) {
        path[strcspn(path, "\n")] = 0;
        long len; uint8_t *buf = slurp(path, &len); if (!buf) continue;
        ActTree pt; if (!act_load(&pt, buf, (size_t)len) || pt.poly_count == 0) { free(buf); continue; }
        const char *bn = strrchr(path, '/'); bn = bn ? bn + 1 : path;
        for (int q = 0; q < per; q++) {
            uint32_t heap0 = g_heap;
            const ActPolygon *po = &pt.polys[(int)urand(0, (float)pt.poly_count - 0.01f)];
            if (po->vert_count < 3) continue;
            float m[3] = { 0, 0, 0 };
            for (int w = 0; w < po->vert_count; w++) for (int k = 0; k < 3; k++) m[k] += pt.points[po->indices[w]][k] / po->vert_count;
            float yaw = urand(0, 6.2831853f), cy = cosf(yaw), sy = sinf(yaw);
            float base[3] = { m[0] + urand(-120, 120), m[1] + urand(-80, 30), m[2] + urand(-120, 120) };
            ActPoly P; P.n = 9;
            for (int i = 0; i < 9; i++) {
                P.p[i][0] = base[0] + hull[i][0] * cy + hull[i][2] * sy;
                P.p[i][1] = base[1] + hull[i][1];
                P.p[i][2] = base[2] - hull[i][0] * sy + hull[i][2] * cy;
            }
            uint32_t PA = SCR + 0x2000u, PP = SCR + 0x2100u;
            WR32(&C, PA, 9u); WR32(&C, PA + 4, PP);
            for (int i = 0; i < 9; i++) put3(PP + 12u * (uint32_t)i, P.p[i]);
            /* 1. record of the hull */
            ActRec hr; actv_rec_from_poly(&hr, &P);
            { uint32_t ia[2] = { SCR + 0x1100u, PA }; rom_call(0x8c03e054u, ia, 2, 0, 0); }
            nrec++;
            { float e = 0; for (int k = 0; k < 3; k++) e = fmaxf(e, fabsf(sh4_rf(SCR + 0x1100u + 4u * (uint32_t)k) - hr.n[k]));
              e = fmaxf(e, fabsf(sh4_rf(SCR + 0x110cu) - hr.d) * 1e-3f);
              if (e > 1e-4f) { rec_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "Huellsatz: ROM n (%.4f %.4f %.4f) d %.2f, Port (%.4f %.4f %.4f) d %.2f",
                  sh4_rf(SCR + 0x1100u), sh4_rf(SCR + 0x1104u), sh4_rf(SCR + 0x1108u), sh4_rf(SCR + 0x110cu), hr.n[0], hr.n[1], hr.n[2], hr.d); } }
            /* 2. the filter on every raw contact */
            int idx[256]; int k = actp_tree_contacts(&pt, 0, &P, idx, 256); if (k > 256) k = 256;
            put_rec(SCR + 0x1200u, PA, PP, &hr);
            for (int i = 0; i < k; i++) {
                const ActPolygon *cp = &pt.polys[idx[i]];
                ActRec r; r.v.n = cp->vert_count > ACTP_MAX ? ACTP_MAX : cp->vert_count;
                if (r.v.n < 3) continue;
                for (int j = 0; j < r.v.n; j++) memcpy(r.v.p[j], pt.points[cp->indices[j]], sizeof r.v.p[j]);
                ActPoly tmp = r.v; actv_rec_from_poly(&r, &tmp);
                for (int qq = 0; qq < 3; qq++) r.n[qq] = -r.n[qq]; r.d = -r.d;
                put_rec(SCR + 0x1300u, SCR + 0x1320u, SCR + 0x1400u, &r);
                uint32_t ia[2] = { SCR + 0x1200u, SCR + 0x1300u }; rom_call(0x8c03e308u, ia, 2, 0, 0);
                int rx = C.r[0] != 0, px = actv_recs_cross(&hr, &r);
                nx++; if (rx) x_true++;
                if (rx != px) { x_bad++; if (!ex[0]) snprintf(ex, sizeof ex, "%s: Satztest ROM %d Port %d", bn, rx, px); }
            }
            /* 3. the resolver with the port's filtered records */
            int n = actv_contacts(&pt, &P, recs, 64);
            if (n > 0) {
                for (int i = 0; i < n; i++) put_rec(SCR + 0x4000u + 20u * (uint32_t)i, SCR + 0x5000u + 16u * (uint32_t)i, SCR + 0x8000u + 0x300u * (uint32_t)i, &recs[i]);
                put3(SCR + 0x1010u, base);
                uint32_t sp = C.r[15]; C.r[15] -= 4; WR32(&C, C.r[15], (uint32_t)n);
                uint32_t ia[4] = { SCR + 0x1000u, SCR + 0x1010u, PA, SCR + 0x4000u };
                rom_call(0x8c041114u, ia, 4, 0, 0);
                C.r[15] = sp;
                float ro[3] = { sh4_rf(SCR + 0x1000u), sh4_rf(SCR + 0x1004u), sh4_rf(SCR + 0x1008u) };
                float po3[3]; int pok = actv_resolve(&P, base, recs, n, po3);
                if (brk_on && pok) po3[0] += 1.0f;
                int rok = !(ro[0] == 0 && ro[1] == 0 && ro[2] == 0);
                nres++; if (!rok) res_zero_r++; if (!pok) res_zero_p++;
                double d = 0; if (rok && pok) for (int kk = 0; kk < 3; kk++) d = fmax(d, fabs(ro[kk] - po3[kk]));
                if (d > rmax) rmax = d;
                if (rok != pok || d > 0.05) {
                    res_bad++;
                    if (tr && res_bad <= tr) printf("   %s n %d: ROM %d (%.3f %.3f %.3f) Port %d (%.3f %.3f %.3f) Ziel (%.1f %.1f %.1f)\n", bn, n, rok, ro[0], ro[1], ro[2], pok, po3[0], po3[1], po3[2], base[0], base[1], base[2]);
                    if (!ex[0]) snprintf(ex, sizeof ex, "%s: Aufloeser ROM %d Port %d, Abstand %.3f", bn, rok, pok, d);
                }
            }
            g_heap = heap0;
        }
        act_free(&pt); free(buf);
    }
    pclose(pl);
    printf("   Huellsatz %ld (anders %ld), Satztest %ld (anders %ld, Treffer %ld), Aufloeser %ld (anders %ld, max %.4f; Null ROM %ld Port %ld)\n",
           nrec, rec_bad, nx, x_bad, x_true, nres, res_bad, rmax, res_zero_r, res_zero_p);
    return report("Fahrzeugloeser FUN_8c03e054/03e308/041114", (double)(rec_bad + x_bad + res_bad), 0, ex);
}

/* (1670) Datenquellen: das Installationsverzeichnis (pc_port/install, von
 * recomp/ aus ../install), sonst die alten Orte.  assets_view baut
 * tools/hh_data.py (die Makefile-Regel `bench` ruft es vorher auf). */
#include <sys/stat.h>
static int bench_isdir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static const char *bench_rom(void)
{
    struct stat st;
    return stat("../install/disc1/1ST_READ.BIN", &st) == 0 ? "../install/disc1/1ST_READ.BIN"
                                                           : "../../dump_v2/cd1/1ST_READ.BIN";
}
static const char *bench_assets(void)
{
    return bench_isdir("../install/assets_view") ? "../install/assets_view" : "../assets";
}
static const char *bench_ahfx(void)
{
    return bench_isdir("../install/data") ? "../install/data" : "../.claude/work/ahfx";
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : bench_rom();
    if (sh4_init(rom)) { fprintf(stderr, "ROM %s nicht lesbar\n", rom); return 1; }
    sh4_reset_cpu(&C);
    if (getenv("BENCH_AOA_VALUES")) return !t_aoa_values(getenv("BENCH_AOA_VALUES"));
    if (getenv("BENCH_AGD")) return !t_agd(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_ACT")) return !t_act(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_PPF")) return !t_ppf(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_AAD")) return !t_aad(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_ACTQ")) return !t_actq(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_VRES")) return !t_vres(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_PCONT")) return !t_pcont(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_PCLIP")) return !t_pclip();
    if (getenv("BENCH_NEAREST")) return !t_nearest(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_SLIDES")) return !t_slides(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_SLIDE")) return !t_slide(getenv("BENCH_SLIDE"));
    if (getenv("BENCH_ACTS")) return !t_acts(argc > 2 ? argv[2] : bench_assets());
    if (getenv("BENCH_SEQ")) return !t_seq(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_AVT")) return !t_avt(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_AMA")) return !t_ama(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_HINT")) return !t_hint(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_SUB")) return !t_sub(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_ACM")) return !t_acm(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_CANI")) return !t_cani(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    if (getenv("BENCH_EULER")) return !t_euler();
    if (getenv("BENCH_SPAWNMAT")) return !t_spawnmat();
    if (getenv("BENCH_RETICLE")) return !t_reticle(getenv("BENCH_RETICLE"));
    if (getenv("BENCH_MAPOPEN")) return !t_mapopen();
    if (getenv("BENCH_BEND")) return !t_bend();
    if (getenv("BENCH_PROF")) return !t_prof(argc > 2 ? argv[2] : bench_assets(), "../.claude/work/gbsp52.txt", "../.claude/work/gvert52.txt");
    if (getenv("BENCH_X96")) {   /* (1297) FUN_8c096814(a, b, c, out) with known points */
        float A[3] = { 0, 0, 0 }, B[3] = { 1, 0, 0 }, Cc[3] = { 0, 0, 1 }, D[3] = { 0, 2, 0 };
        put3(SCR, A); put3(SCR + 16, B); put3(SCR + 32, Cc); put3(SCR + 64, D);
        { uint32_t ia[4] = { SCR, SCR + 16, SCR + 32, SCR + 48 }; rom_call(0x8c096814u, ia, 4, 0, 0); }
        printf("FUN_8c096814(0, x, z) = %g %g %g\n", sh4_rf(SCR + 48), sh4_rf(SCR + 52), sh4_rf(SCR + 56));
        { uint32_t ia[4] = { SCR + 16, SCR + 32, SCR + 64, SCR + 48 }; rom_call(0x8c096814u, ia, 4, 0, 0); }
        printf("FUN_8c096814(x, z, 2y) = %g %g %g\n", sh4_rf(SCR + 48), sh4_rf(SCR + 52), sh4_rf(SCR + 56));
        return 0;
    }
    if (getenv("BENCH_VEC")) {   /* (1241) cross / normalize / sub with known vectors */
        float A[3] = { 1, 0, 0 }, B[3] = { 0, 1, 0 }, V[3] = { 3, 0, 4 };
        put3(SCR, A); put3(SCR + 16, B); put3(SCR + 48, V);
        { uint32_t ia[3] = { SCR + 32, SCR, SCR + 16 }; rom_call(0x8c0a7a78u, ia, 3, 0, 0); }
        printf("FUN_8c0a7a78(out, x, y) = %g %g %g\n", sh4_rf(SCR + 32), sh4_rf(SCR + 36), sh4_rf(SCR + 40));
        { uint32_t ia[1] = { SCR + 48 }; rom_call(0x8c011508u, ia, 1, 0, 0); }
        printf("FUN_8c011508((3,0,4)) = %g %g %g\n", sh4_rf(SCR + 48), sh4_rf(SCR + 52), sh4_rf(SCR + 56));
        { uint32_t ia[3] = { SCR + 64, SCR, SCR + 16 }; rom_call(0x8c0a7968u, ia, 3, 0, 0); }
        printf("FUN_8c0a7968(out, x, y) = %g %g %g\n", sh4_rf(SCR + 64), sh4_rf(SCR + 68), sh4_rf(SCR + 72));
        return 0;
    }
    if (getenv("BENCH_AOA") && !getenv("BENCH_AOB")) { g_load_entry = 0x8c0bcf24u; setenv("BENCH_AOB", getenv("BENCH_AOA"), 1); }
    if (getenv("BENCH_ASW") && !getenv("BENCH_AOB")) { g_load_entry = 0x8c0bc854u; setenv("BENCH_AOB", getenv("BENCH_ASW"), 1); }
    if (getenv("BENCH_AOB")) {   /* (1220) BENCH_AOB=<file.AOB>[:<file2>...]: ROM tag trace only */
        static char lst[1 << 20]; snprintf(lst, sizeof lst, "%s", getenv("BENCH_AOB"));
        for (char *t = strtok(lst, ":"); t; t = strtok(NULL, ":")) t_aob(t);
        printf("   Tag            Treffer      Bytes\n");
        for (int i = 0; i < g_ntag; i++) printf("   %-6s %14ld %10ld\n", g_tagstat[i].tag, g_tagstat[i].hits, g_tagstat[i].bytes);
        return 0;
    }
    int bad = 0;
    bad += !t_dist();
    bad += !t_seg();
    bad += !t_bez();
    bad += !t_isect();
    bad += !t_trig(0x8c124170u, "FUN_8c124170 acos (API[79])", acosf);
    bad += !t_trig(0x8c124210u, "FUN_8c124210 asin (API[80])", asinf);
    bad += !t_rng();
    bad += !t_dcrng();
    bad += !t_bike();
    bad += !t_yaw();
    bad += !t_lgts(argc > 2 ? argv[2] : bench_assets(), argc > 4 ? argv[4] : "../.claude/work/lgts_dump.txt");
    bad += !t_bend();
    bad += !t_gbsp(argc > 2 ? argv[2] : bench_assets(), argc > 5 ? argv[5] : "../.claude/work/gbsp_dump.txt");
    bad += !t_bspg(argc > 2 ? argv[2] : bench_assets(), argc > 6 ? argv[6] : "../.claude/work/bspg_dump.txt");
    bad += !t_mat();
    bad += !t_euler();
    bad += !t_spawnmat();
    bad += !t_quat();
    bad += !t_roas(argc > 2 ? argv[2] : bench_assets(), argc > 7 ? argv[7] : "../.claude/work/roas_dump.txt");
    bad += !t_tl(argc > 2 ? argv[2] : bench_assets(), argc > 3 ? argv[3] : "../.claude/work/tl_dump.txt");
    bad += !t_agd(argc > 2 ? argv[2] : bench_assets());
    bad += !t_act(argc > 2 ? argv[2] : bench_assets());
    bad += !t_ppf(argc > 2 ? argv[2] : bench_assets());
    bad += !t_aad(argc > 2 ? argv[2] : bench_assets());
    bad += !t_cani(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    bad += !t_acm(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    bad += !t_sub(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    bad += !t_hint(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    bad += !t_ama(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    bad += !t_avt(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    bad += !t_seq(getenv("BENCH_AHFX") ? getenv("BENCH_AHFX") : bench_ahfx());
    printf("%d Pruefung(en) mit Abweichung\n", bad);
    return 0;
}
