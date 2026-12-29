/* aica_reverb.c -- (1990) see aica_reverb.h.
 *
 * FUN_8c02e2a4("Reverb\HHrev") loads two banks at audio init: .FPB is a
 * verbatim image of the AICA's DSP registers (COEF 0x000, MADRS 0x200, MPRO
 * 0x400), .FOB sixteen (send level, pan) pairs for the DSP's outputs.  The
 * chip runs the 128 steps once per 44.1-kHz sample.  The program uses neither
 * FRC nor Y_REG nor ADREB, so it is linear and time invariant: its answer to
 * one impulse is the whole effect, and a convolution with it IS the reverb.
 * Only the 16-bit float packing of the delay line is left out (noise floor).
 * Registers compared with seven savestates of the original: identical. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "aica_reverb.h"
#include "vfs.h"

#define RATE 44100

static unsigned u16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }

int aica_reverb_impulse(const unsigned char *prog, const unsigned char *mix, int rbl, float *out, int max_frames)
{
    int len = 8192 << (rbl & 3);                     /* delay line in 16-bit words */
    float *ram = calloc((size_t)len, sizeof *ram);
    if (!ram) return 0;
    static struct { int tra, twt, twa, xsel, ysel, ira, iwt, iwa, table, mwt, mrd, ewt, ewa, shift, negb, zero, bsel, addr; float coef; } st[128];
    for (int s = 0; s < 128; s++) {
        const unsigned char *w = prog + 0x400 + s * 16;
        unsigned a = u16(w), b = u16(w + 4), c = u16(w + 8), d = u16(w + 12);
        st[s].tra = a >> 9 & 127;  st[s].twt = a >> 8 & 1;  st[s].twa = a >> 1 & 127;
        st[s].xsel = b >> 15 & 1;  st[s].ysel = b >> 13 & 3; st[s].ira = b >> 7 & 63;
        st[s].iwt = b >> 6 & 1;    st[s].iwa = b >> 1 & 31;
        st[s].table = c >> 15 & 1; st[s].mwt = c >> 14 & 1; st[s].mrd = c >> 13 & 1;
        st[s].ewt = c >> 12 & 1;   st[s].ewa = c >> 8 & 15;
        st[s].shift = c >> 4 & 3;  st[s].negb = c >> 2 & 1; st[s].zero = c >> 1 & 1; st[s].bsel = c & 1;
        st[s].addr = (int)u16(prog + 0x200 + 4 * (d >> 9 & 63)) + (int)(d >> 7 & 1);
        st[s].coef = (float)(((int)(short)u16(prog + 4 * s)) >> 3) / 4096.0f;    /* 13 bit, 1.12 */
    }
    float temp[128] = { 0 }, mems[32] = { 0 }, memval[4] = { 0 };
    float gl[16], gr[16];
    for (int k = 0; k < 16; k++) {                   /* EFSDL 3 dB a step, EFPAN bit 4 = towards left */
        int v = mix[2 * k] & 15, p = mix[2 * k + 1] & 31, q = 15 - (p & 15);
        float g = v ? powf(10.0f, -3.0f * (float)(15 - v) / 20.0f) : 0.0f;
        float o = q ? g * powf(10.0f, -3.0f * (float)(15 - q) / 20.0f) : 0.0f;
        gl[k] = p & 16 ? g : o; gr[k] = p & 16 ? o : g;
    }
    float acc = 0.0f; unsigned dec = 0;
    for (int n = 0; n < max_frames; n++, dec--) {
        float in = n == 0 ? 1.0f : 0.0f, l = 0.0f, r = 0.0f;
        for (int s = 0; s < 128; s++) {
            float x = 0.0f, input = 0.0f, t = temp[(st[s].tra + dec) & 127];
            if (st[s].iwt) mems[st[s].iwa] = memval[s & 3];         /* the read of two steps ago */
            if (st[s].ira < 32) input = mems[st[s].ira];
            else if (st[s].ira == 32) input = in;                   /* MIXS 0, the only bus the game feeds */
            float b = st[s].zero ? 0.0f : st[s].bsel ? acc : t;
            if (st[s].negb) b = -b;
            x = st[s].xsel ? input : t;
            float shifted = st[s].shift == 1 || st[s].shift == 2 ? acc * 2.0f : acc;
            acc = (st[s].ysel == 1 ? x * st[s].coef : 0.0f) + b;
            if (st[s].twt) temp[(st[s].twa + dec) & 127] = shifted;
            if (s & 1) {
                unsigned a = ((unsigned)st[s].addr + (st[s].table ? 0u : dec)) & (unsigned)(len - 1);
                if (st[s].mrd) memval[(s + 2) & 3] = ram[a];
                if (st[s].mwt) ram[a] = shifted;
            }
            if (st[s].ewt) { l += shifted * gl[st[s].ewa]; r += shifted * gr[st[s].ewa]; }
        }
        out[2 * n] = l; out[2 * n + 1] = r;
    }
    free(ram);
    double total = 0.0, tail = 0.0;
    for (int n = 0; n < 2 * max_frames; n++) total += (double)out[n] * out[n];
    int end = max_frames;
    while (end > 1) {
        tail += (double)out[2 * end - 1] * out[2 * end - 1] + (double)out[2 * end - 2] * out[2 * end - 2];
        if (tail > total * 1e-6) break;
        end--;
    }
    return total > 0.0 ? end : 0;
}

/* the mod/installation path of one bank -> its bytes */
static unsigned char *bank(const char *name, long want)
{
    const char *root = vfs_install_dir();
    char path[1024];
    if (!root) return NULL;
    snprintf(path, sizeof path, "%s/data/REVERB/%s", root, name);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char *b = calloc(1, (size_t)want);
    size_t n = b ? fread(b, 1, (size_t)want, f) : 0;
    fclose(f);
    if ((long)n < want) { free(b); return NULL; }
    return b;
}

float *aica_reverb_load(int *frames)
{
    unsigned char *p = bank("HHREV.FPB", 0xc54), *m = bank("HHREV.FOB", 0x38);
    float *ir = NULL;
    *frames = 0;
    /* 0x00003500 / 0x000036b8: magic, first entry at the u32 at +0x10 */
    if (p && m && !memcmp(p, "SFPB", 4) && !memcmp(m, "SFOB", 4) && u16(p + 16) == 0x14 && u16(m + 16) == 0x18) {
        ir = malloc((size_t)(RATE * 3) * 2 * sizeof *ir);
        if (ir) *frames = aica_reverb_impulse(p + 0x54, m + 0x18, p[0x34], ir, RATE * 3);
        if (!*frames) { free(ir); ir = NULL; }
    }
    free(p); free(m);
    return ir;
}
