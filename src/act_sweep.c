/* act_sweep.c -- see act_sweep.h.  (1273) built in hero_body.c, (1279)
 * moved here unchanged so the bench can run it against the ROM. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "act_sweep.h"
#include "act_loader.h"

void act_sweep_move(const ActSweepWorld *w, const float from[3], const float to[3], float out[3],
                    ActSweepPoly *contacts, int *nc)
{
    if (nc) *nc = 0;
    /* 0x8c0443a0: the TARGET first -- clear means take it, no bisection
     * (the lifter dropped this call; read from the raw opcodes) */
    if (!w->touches(w->u, to)) { memcpy(out, to, sizeof(float) * 3); return; }
    if (w->touches(w->u, from)) { memcpy(out, from, sizeof(float) * 3); return; }   /* 0x8c0443ca */
    float A[3], B[3];
    memcpy(A, from, sizeof A); memcpy(B, to, sizeof B);
    for (int it = 0; it < 40; it++) {
        float dx = A[0]-B[0], dy = A[1]-B[1], dz = A[2]-B[2];
        if (!(dx*dx + dy*dy + dz*dz > 0.01f)) break;
        float M[3] = { (A[0]+B[0])*0.5f, (A[1]+B[1])*0.5f, (A[2]+B[2])*0.5f };
        if (w->touches(w->u, M)) memcpy(B, M, sizeof B); else memcpy(A, M, sizeof A);
    }
    if (contacts && nc) *nc = w->contacts(w->u, B, contacts, ACT_SWEEP_MAXC);
    memcpy(out, A, sizeof A);
}

void act_sweep_slide(const ActSweepWorld *w, const float from[3], const float to[3], float out[3], int *slid)
{
    static ActSweepPoly con[ACT_SWEEP_MAXC];
    int nc = 0;
    *slid = 0;
    act_sweep_move(w, from, to, out, con, &nc);
    static int why = -1;
    if (why < 0) why = getenv("HH_SLIDE_WHY") ? 1 : 0;
    if (why)
        fprintf(stderr, "[slide] von %.9g %.9g %.9g nach %.9g %.9g %.9g -> %.9g %.9g %.9g Kontakte %d\n",
                from[0], from[1], from[2], to[0], to[1], to[2], out[0], out[1], out[2], nc);
    float dx = out[0]-to[0], dy = out[1]-to[1], dz = out[2]-to[2];
    if (!(dx*dx + dy*dy + dz*dz > 0.01f) || nc <= 0) return;
    float N[ACT_SWEEP_MAXC][3];
    for (int i = 0; i < nc; i++) {
        float q[3]; act_polygon_nearest((const float (*)[3])con[i].v, con[i].n, out, q);
        float l = 0.0f;
        for (int k = 0; k < 3; k++) { N[i][k] = q[k] - out[k]; l += N[i][k] * N[i][k]; }
        l = sqrtf(l);
        for (int k = 0; k < 3; k++) N[i][k] = l > 0.0f ? N[i][k] / l : 0.0f;
    }
    for (int i = 0; i < nc; i++) {
        /* 0x8c0446a6..0x8c0446e4: s = -(N.to) + N.out + (-0.1) (literal
         * 0x8c044750 = 0xbdcccccd), P = to + N*s -- the slide plane lies
         * 0.1 off the contact, on the hero's side.  (1273) had s without
         * the -0.1; HH_SLIDE_GAP=0 = alt. */
        static int gap_on = -1;
        if (gap_on < 0) { const char *ge = getenv("HH_SLIDE_GAP"); gap_on = !(ge && ge[0] == '0'); }
        float sc = -(N[i][0]*to[0] + N[i][1]*to[1] + N[i][2]*to[2]);
        sc += N[i][0]*out[0] + N[i][1]*out[1] + N[i][2]*out[2];
        if (gap_on) sc += -0.1f;
        float P[3] = { to[0] + N[i][0]*sc, to[1] + N[i][1]*sc, to[2] + N[i][2]*sc };
        float dir[3] = { P[0]-out[0], P[1]-out[1], P[2]-out[2] };
        float l = sqrtf(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
        if (l > 0.0f) for (int k = 0; k < 3; k++) dir[k] /= l;
        /* 0x8c044712..0x8c04473a: the test reads N[S[0x1b8]] -- the OUTER
         * index i -- for every j != i, not N[j]: contact i is refused when
         * any other contact exists and its OWN normal has dir . N_i > 0
         * (with the 0.1 gap that is < 0, so the first contact slides).
         * (1273) tested N[j]; HH_SLIDE_NJ=1 = alt. */
        static int nj = -1;
        if (nj < 0) { const char *ne = getenv("HH_SLIDE_NJ"); nj = (ne && ne[0] == '1'); }
        int j;
        for (j = 0; j < nc; j++) {
            if (j == i) continue;
            const float *Nt = nj ? N[j] : N[i];
            if (Nt[0]*dir[0] + Nt[1]*dir[1] + Nt[2]*dir[2] > 0.0f) break;
        }
        if (why) {   /* (1278) why no slide: contact i blocked by j */
            fprintf(stderr, "[slide] i %d/%d N (%.4f %.4f %.4f) dir (%.4f %.4f %.4f)", i, nc, N[i][0], N[i][1], N[i][2], dir[0], dir[1], dir[2]);
            if (j < nc) fprintf(stderr, " blockiert von %d N (%.4f %.4f %.4f) dot %.6f", j, N[j][0], N[j][1], N[j][2],
                                N[j][0]*dir[0] + N[j][1]*dir[1] + N[j][2]*dir[2]);
            fprintf(stderr, "\n");
        }
        if (j < nc) continue;
        float cur[3]; memcpy(cur, out, sizeof cur);
        act_sweep_move(w, cur, P, out, NULL, NULL);
        *slid = 1;
        return;
    }
}
