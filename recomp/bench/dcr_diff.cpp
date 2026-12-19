/* dcr_diff.cpp -- second opinion on recomp/ (1792).
 *
 * Runs the same ROM functions from the same random state through two
 * independent SH-4 implementations and compares every register and all 16 MB
 * of RAM afterwards:
 *   A  our static translation (sh4rec.py + sh4rt.c)
 *   B  the interpreter of DreamcastRecompiled (github.com/Duw0ng/
 *      DreamcastRecompiled, MIT) -- linked from a local clone, no line of it
 *      is copied here.
 * One child process per function: a wild pointer or an endless loop on random
 * data ends that function only.  Build: make -C recomp dcrdiff DCR=<clone>
 *   dcr_diff <rom> [trials] [hex address ...]
 * DIFF_JOBS=n processes (8), DIFF_ALL=1 lists functions without a usable trial.
 * DIFF_BREAK=1 = control arm: flips one bit of A's result, all must differ.
 */
#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <fenv.h>
#include <immintrin.h>
#include "dc_runtime.hpp"
#include "dc_sh4_interp.hpp"
extern "C" {
#include "../sh4rt.h"
}
using namespace dcrecomp_generated;

static const uint32_t SCRATCH = 0x8ce00000u, STACK = 0x8cf00000u, RET = 0x8cfffff0u;
static uint32_t rng;
static uint32_t rnd() { rng = rng * 1664525u + 1013904223u; return (rng >> 13) ^ (rng << 11); }
static uint32_t word()
{
    switch (rnd() % 8) {
    case 0: case 1: return SCRATCH + (rnd() % 0x4000) * 4;                  /* pointer */
    case 2: return rnd() % 8;
    case 3: return 0;
    default: return sh4_b(((int)(rnd() % 2000001) - 1000000) / 4096.0f);    /* float */
    }
}

struct Result { int done, same, differ, other, thrown, approx; char what[160]; };

/* a float register/word that only differs in the last bits */
static bool near_float(uint32_t a, uint32_t b)
{
    float x = sh4_f(a), y = sh4_f(b);
    if (x != x && y != y) return true;
    return std::fabs(x - y) <= 4e-6f * std::max(1.0f, std::max(std::fabs(x), std::fabs(y)));
}

static void run(uint32_t fn, int trials, Result *res, const std::vector<uint8_t> &image)
{
    auto rt = std::make_unique<DCRuntime>();
    static SH4 c;
    const bool brk = getenv("DIFF_BREAK") != nullptr, nodaz = getenv("DIFF_NODAZ") != nullptr;
    if (rt->main_ram.size() != SH4_RAM_SIZE) { snprintf(res->what, sizeof res->what, "RAM size"); return; }
    dc_sh4_interp_reset(*rt);
    dc_sh4_interp_configure(*rt, true, "", false);
    for (int t = 0; t < trials; t++) {
        rng = fn * 2654435761u + (uint32_t)t * 40503u + 1u;
        memcpy(sh4_ram, image.data(), SH4_RAM_SIZE);
        for (uint32_t a = 0; a < 0x12000; a += 4) WR32(0, SCRATCH + a, word());
        memcpy(rt->main_ram.data(), sh4_ram, SH4_RAM_SIZE);

        sh4_reset_cpu(&c);
        SH4Context x{};
        for (int i = 0; i < 16; i++) { c.r[i] = word(); c.fr[i] = sh4_b(((int)(rnd() % 200001) - 100000) / 64.0f); }
        for (int i = 4; i < 8; i++) if (rnd() % 4) c.r[i] = SCRATCH + (rnd() % 0x1000) * 4;
        c.r[15] = STACK; c.pr = RET; c.t = 0;
        for (int i = 0; i < 16; i++) { x.r[i] = c.r[i]; x.fr_bits[i] = c.fr[i]; x.xf_bits[i] = c.xf[i]; }
        x.pr = RET; x.sr = 0x400000F0u; x.gbr = c.gbr; x.vbr = c.vbr; x.mach = c.mach; x.macl = c.macl; x.fpul = c.fpul;

        const unsigned long o0 = sh4_other_reads + sh4_other_writes;
        alarm(3);
        const uint32_t fpscr = c.fpscr;
        sh4_call(&c, fn);
        if (sh4_other_reads + sh4_other_writes != o0) { res->other++; res->done++; alarm(0); continue; }
        if (brk) c.r[0] ^= 0x10000u;
        dc_write_fpscr(x, fpscr);
        /* FPSCR.DN also treats denormal INPUTS as 0 (SH-4 manual); B sets only
         * flush-to-zero for results.  DIFF_NODAZ=1 shows B as it is. */
        if (!nodaz) _mm_setcsr(_mm_getcsr() | 0x40u);
        try {
            rt->sh4_async_redirect = false;
            call_recompiled(x, *rt, fn);
        } catch (const std::exception &e) {
            if (!res->thrown++) snprintf(res->what, sizeof res->what, "B: %.140s", e.what());
            res->done++; alarm(0); continue;
        }
        alarm(0);
        _mm_setcsr(_mm_getcsr() & ~0x40u);
        fesetround(FE_TONEAREST);
        std::string w; bool bits = true; char b[96];
        auto cmp = [&](const char *n, int i, uint32_t p, uint32_t q) {
            if (p == q) return;
            bits = false;
            if (near_float(p, q) && (n[0] == 'f' || n[0] == 'x' || n[0] == 'm')) return;
            if (w.empty()) { snprintf(b, sizeof b, "%s%x A=%08x B=%08x", n, i, p, q); w = b; }
        };
        /* A swaps the banks on FPSCR.FR, B selects them */
        const bool fr = (x.fpscr & 0x200000u) != 0;
        const auto &fb = fr ? x.xf_bits : x.fr_bits, &xb = fr ? x.fr_bits : x.xf_bits;
        for (int i = 0; i < 16; i++) cmp("r", i, c.r[i], x.r[i]);
        for (int i = 0; i < 16; i++) cmp("fr", i, c.fr[i], fb[i]);
        for (int i = 0; i < 16; i++) cmp("xf", i, c.xf[i], xb[i]);
        cmp("MACH", 0, c.mach, x.mach); cmp("MACL", 0, c.macl, x.macl);
        cmp("GBR", 0, c.gbr, x.gbr); cmp("T", 0, c.t, x.sr & 1u); cmp("FPSCR", 0, c.fpscr, x.fpscr & 0x003fffffu);   /* upper bits read as 0 on the chip */
        if (memcmp(sh4_ram, rt->main_ram.data(), SH4_RAM_SIZE))
            for (uint32_t a = 0; a < SH4_RAM_SIZE; a += 4) {
                uint32_t p, q; memcpy(&p, sh4_ram + a, 4); memcpy(&q, rt->main_ram.data() + a, 4);
                cmp("mem ", (int)(0x8c000000u + a), p, q);
            }
        if (!w.empty()) { if (!res->differ++) snprintf(res->what, sizeof res->what, "%s (Versuch %d)", w.c_str(), t); }
        else if (bits) res->same++;
        else res->approx++;
        res->done++;
    }
}

int main(int argc, char **argv)
{
    if (argc < 2 || sh4_init(argv[1])) { fprintf(stderr, "dcr_diff <rom> [trials] [address ...]\n"); return 2; }
    const int trials = argc > 2 ? atoi(argv[2]) : 8;
    std::vector<uint32_t> fns;
    for (int i = 3; i < argc; i++) fns.push_back((uint32_t)strtoul(argv[i], nullptr, 16));
    if (fns.empty()) for (int i = 0; i < sh4_nfuncs; i++) fns.push_back(sh4_funcs[i].addr);
    const std::vector<uint8_t> image(sh4_ram, sh4_ram + SH4_RAM_SIZE);
    Result *res = (Result *)mmap(nullptr, fns.size() * sizeof(Result), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    const char *je = getenv("DIFF_JOBS");
    size_t jobs = je ? (size_t)atoi(je) : 8, live = 0, next = 0;
    while (next < fns.size() || live) {
        while (live < jobs && next < fns.size()) {
            if (fork() == 0) {
                int nul = open("/dev/null", O_WRONLY); dup2(nul, 1); dup2(nul, 2);
                run(fns[next], trials, &res[next], image);
                _exit(0);
            }
            next++; live++;
        }
        if (wait(nullptr) > 0) live--;
    }
    int full = 0, approx = 0, differ = 0, none = 0, part = 0; long st = 0, at = 0;
    for (size_t i = 0; i < fns.size(); i++) {
        const Result &r = res[i];
        st += r.same; at += r.approx;
        if (r.differ) { differ++; printf("ANDERS %08x  %d von %d  %s\n", fns[i], r.differ, r.done, r.what); }
        else if (r.same + r.approx == 0) { none++; if (getenv("DIFF_ALL")) printf("ohne   %08x  hw %d, B-Fehler %d %s\n", fns[i], r.other, r.thrown, r.what); }
        else { (r.approx ? approx : full)++; if (r.done < trials) part++; }
    }
    printf("%zu Funktionen: %d bitgleich, %d gleich bis auf letzte Bits, %d ANDERS, %d ohne verwertbaren Versuch"
           " (%d davon unten vorzeitig beendet, aber gleich); Versuche bitgleich %ld, fast gleich %ld\n",
           fns.size(), full, approx, differ, none, part, st, at);
    return differ != 0;
}
