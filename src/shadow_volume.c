/* shadow_volume.c -- siehe shadow_volume.h fuer die Grundwahrheit. */

#include "shadow_volume.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Die sechs Koepfe aus `FUN_8c03f256`, in ROM-Reihenfolge. */
const ShadowStripHead shadow_strip_heads[SHADOW_STRIP_HEADS] = {
    { 0x8c2071c0u, SHADOW_LIST_OPAQUE_MOD, 0                     },
    { 0x8c207200u, SHADOW_LIST_OPAQUE_MOD, 0                     },
    { 0x8c207240u, SHADOW_LIST_OPAQUE_MOD, SHADOW_VOL_INSTR_LAST },
    { 0x8c207280u, SHADOW_LIST_TRANS_MOD,  0                     },
    { 0x8c2072c0u, SHADOW_LIST_TRANS_MOD,  0                     },
    { 0x8c207300u, SHADOW_LIST_TRANS_MOD,  SHADOW_VOL_INSTR_LAST },
};

/* _DAT_8c3208cc / _DAT_8c3208c8, gesetzt von `_kmSetCheapShadowMode`. */
static int g_cheap_value   = SHADOW_CHEAP_INIT;
static int g_cheap_enabled = 1;

/* Die Nebentabelle fuer `obj+0x1b8`. */
static struct { int obj; int live; ShadowDesc d; } g_desc[SHADOW_DESC_SLOTS];

void shadow_desc_clear_all(void)
{
    memset(g_desc, 0, sizeof(g_desc));
}

int shadow_desc_used(void)
{
    int i, n = 0;
    for (i = 0; i < SHADOW_DESC_SLOTS; i++) if (g_desc[i].live) n++;
    return n;
}

const ShadowDesc *shadow_desc_peek(int obj_handle)
{
    int i;
    for (i = 0; i < SHADOW_DESC_SLOTS; i++)
        if (g_desc[i].live && g_desc[i].obj == obj_handle) return &g_desc[i].d;
    return NULL;
}

ShadowDesc *shadow_desc_for(int obj_handle)
{
    int i, free_slot = -1;
    for (i = 0; i < SHADOW_DESC_SLOTS; i++) {
        if (g_desc[i].live && g_desc[i].obj == obj_handle) return &g_desc[i].d;
        if (!g_desc[i].live && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) {
        fprintf(stderr, "[shadow] Nebentabelle voll (%d) -- Objekt %d ohne Satz\n",
                SHADOW_DESC_SLOTS, obj_handle);
        return NULL;
    }
    memset(&g_desc[free_slot], 0, sizeof(g_desc[free_slot]));
    g_desc[free_slot].obj  = obj_handle;
    g_desc[free_slot].live = 1;
    return &g_desc[free_slot].d;
}

void shadow_desc_reset(ShadowDesc *d)
{
    if (d) memset(d, 0, sizeof(*d));
}

/* `FUN_8c023be4`: `*(u16*)(rec + 0xe) = wert`. */
void shadow_desc_set_length(ShadowDesc *d, int v)
{
    if (d) d->length = (int)(unsigned short)v;
}

/* `FUN_8c023c1c`: `*(u8*)(rec + 0xc) = wert`; gelesen wird das Feld als
 * `mov.b` = VORZEICHENBEHAFTET. */
void shadow_desc_set_slices(ShadowDesc *d, int v)
{
    if (d) d->slices = (int)(signed char)(unsigned char)v;
}

/* `FUN_8c023bb0` -> `_kmSetCheapShadowMode((int)(prozent * 2.55f))`. */
void shadow_set_cheap_percent(float percent)
{
    int v = (int)(percent * SHADOW_CHEAP_SCALE);   /* ftrc: gegen 0 */

    g_cheap_value   = (v < 0x100) ? v : SHADOW_CHEAP_MAX;
    g_cheap_enabled = (v >= 0);
}

int shadow_cheap_intensity(void) { return g_cheap_value; }
int shadow_cheap_enabled(void)   { return g_cheap_enabled; }

int shadow_volume_step(const ShadowDesc *d, int mesh_type,
                       const float pos_cam[3], float out_step[3])
{
    float len, a, b, n;
    int   slices;

    if (!d || !out_step) return 0;

    /* Netztyp 1: der Richtungsvektor IST der Schritt. Kein Tor, keine
     * Nahgrenze, keine Normalisierung -- `FUN_8c0c4ce0` springt vor
     * allem anderen ab. */
    if (mesh_type == SHADOW_MESH_TYPE_DIRECT) {
        out_step[0] = d->dir[0];
        out_step[1] = d->dir[1];
        out_step[2] = d->dir[2];
        return d->slices;
    }

    len = (float)d->length;             /* API[154] */
    if (len == 0.0f) return 0;          /* 0 heisst: kein Schatten */

    if (!pos_cam) return 0;
    if (!(pos_cam[2] > SHADOW_NEAR_Z)) return 0;

    if (SHADOW_DIR_Z_EPS > d->dir[2]) {
        a = d->dir[2] * len;                    /* < 0 */
        b = pos_cam[2] + a - SHADOW_NEAR_Z;     /* z der Spitze - 70 */
        if (0.0f > b) len *= 1.0f - b / a;      /* Spitze exakt auf 70 */
        if (0.0f > len) return 0;               /* unerreichbar, s. .h */
    }

    slices = d->slices;                 /* API[155] */
    /* Der DC teilt hier ungeprueft. Dieser Port meldet den Fall und
     * zeichnet nichts -- benannte Abweichung, kein Nachbau eines
     * Absturzes. */
    if (slices == 0) {
        fprintf(stderr, "[shadow] Scheibenzahl 0 -- DC teilt hier durch null\n");
        return 0;
    }

    len /= (float)slices;

    /* `FUN_8c0114e0(v, len)`: v = normalize(v) * len, und bei |v| == 0
     * bleibt v unveraendert. Der DC nimmt `fsrra` (Naeherung), hier die
     * exakte Wurzel -- benannte Abweichung. */
    out_step[0] = d->dir[0];
    out_step[1] = d->dir[1];
    out_step[2] = d->dir[2];
    n = d->dir[0]*d->dir[0] + d->dir[1]*d->dir[1] + d->dir[2]*d->dir[2];
    if (n != 0.0f) {
        float s = len / sqrtf(n);
        out_step[0] *= s;
        out_step[1] *= s;
        out_step[2] *= s;
    }
    return slices;
}

void shadow_volume_offset(const float step[3], int slice, float out[3])
{
    if (!step || !out) return;
    out[0] = step[0] * (float)slice;
    out[1] = step[1] * (float)slice;
    out[2] = step[2] * (float)slice;
}

/* ------------------------------------------------------------------ */

static int g_shadow_fail;

static void chk(int ok, const char *what)
{
    if (!ok) { g_shadow_fail++; fprintf(stderr, "[shadow-test] ABWEICHUNG: %s\n", what); }
}

static int near_eq(float a, float b) { return fabsf(a - b) < 1e-3f; }

void shadow_volume_selftest(void)
{
    ShadowDesc d;
    float step[3], off[3], pos[3];
    int n, i;

    if (!getenv("HH_SHADOW_TEST")) return;
    g_shadow_fail = 0;

    /* 1 -- Torwert: 0 zeichnet nichts, 300 (der Korpuswert) zeichnet. */
    shadow_desc_reset(&d);
    d.dir[1] = -1.0f; d.slices = 6;
    pos[0] = 0.0f; pos[1] = 0.0f; pos[2] = 500.0f;
    shadow_desc_set_length(&d, 0);
    n = shadow_volume_step(&d, 0, pos, step);
    shadow_desc_set_length(&d, 300);
    i = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Tor: Laenge 0 -> %d Scheiben, Laenge 300 -> %d\n", n, i);
    chk(n == 0 && i == 6, "Torwert +0xe");

    /* 2 -- Nahgrenze 70.0: strikt groesser. */
    pos[2] = SHADOW_NEAR_Z;
    n = shadow_volume_step(&d, 0, pos, step);
    pos[2] = SHADOW_NEAR_Z + 0.1f;
    i = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Nahgrenze: z=70.0 -> %d, z=70.1 -> %d\n", n, i);
    chk(n == 0 && i == 6, "Nahgrenze 70.0");

    /* 3 -- Schritt ohne Klemmung: 300 / 6 = 50, Richtung -y. */
    pos[2] = 500.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Schritt: n=%d step=(%.3f, %.3f, %.3f)\n",
            n, step[0], step[1], step[2]);
    chk(n == 6 && near_eq(step[0], 0.0f) && near_eq(step[1], -50.0f)
              && near_eq(step[2], 0.0f), "Schritt = normalize(dir) * len/N");

    /* 4 -- Die Laenge des Eingangsvektors ist gleichgueltig. */
    d.dir[1] = -3.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Normalisierung: dir=(0,-3,0) -> (%.3f, %.3f, %.3f)\n",
            step[0], step[1], step[2]);
    chk(n == 6 && near_eq(step[1], -50.0f), "Normalisierung");
    d.dir[1] = 0.0f;

    /* 5 -- Klemmung: Spitze landet exakt auf z = 70. */
    shadow_desc_reset(&d);
    d.dir[2] = -1.0f; d.slices = 5;
    shadow_desc_set_length(&d, 300);
    pos[2] = 200.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    {
        float tip = pos[2] + step[2] * (float)n;
        fprintf(stderr, "[shadow-test] Klemmung: n=%d step.z=%.4f Spitze z=%.4f\n",
                n, step[2], tip);
        chk(n == 5 && near_eq(step[2], -26.0f) && near_eq(tip, SHADOW_NEAR_Z),
            "Klemmung auf z = 70");
    }

    /* 6 -- Kontrollfall zu 5: dir.z ueber -0.01 klemmt NICHT, obwohl
     *      dieselbe Spitze weit vor der Nahgrenze laege. */
    d.dir[2] = 0.0f; d.dir[0] = -1.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Kein Klemmen bei dir.z=0: step=(%.3f, %.3f, %.3f)\n",
            step[0], step[1], step[2]);
    chk(n == 5 && near_eq(step[0], -60.0f), "Klemmung nur bei dir.z < -0.01");

    /* 7 -- Die Laengenwaechter-Zeile `if (0 > len) return` ist im ROM
     *      unerreichbar. Gemessen statt behauptet: der Faktor 1 - b/a
     *      liegt ueber dem ganzen erreichbaren Feld in (0, 1]. */
    {
        float worst = 2.0f, best = -1.0f;
        float z, L, dz;
        int   clamped = 0;
        for (z = 70.5f; z < 3000.0f; z += 37.0f)
            for (L = 1.0f; L < 3000.0f; L += 41.0f)
                for (dz = -1.0f; dz < SHADOW_DIR_Z_EPS; dz += 0.031f) {
                    float aa = dz * L;
                    float bb = z + aa - SHADOW_NEAR_Z;
                    float f;
                    if (!(0.0f > bb)) continue;
                    f = 1.0f - bb / aa;
                    clamped++;
                    if (f < worst) worst = f;
                    if (f > best)  best  = f;
                }
        fprintf(stderr, "[shadow-test] Faktor ueber %d geklemmte Faelle: "
                        "min=%.6f max=%.6f\n", clamped, worst, best);
        chk(clamped > 0 && worst > 0.0f && best <= 1.0f,
            "Faktor immer in (0,1] -- der len<0-Waechter ist tot");
    }

    /* 8 -- Netztyp 1: roher Vektor, kein Tor, keine Nahgrenze. */
    shadow_desc_reset(&d);
    d.dir[0] = 7.0f; d.dir[1] = -8.0f; d.dir[2] = 9.0f; d.slices = 3;
    shadow_desc_set_length(&d, 0);
    pos[2] = 0.0f;
    n = shadow_volume_step(&d, SHADOW_MESH_TYPE_DIRECT, pos, step);
    fprintf(stderr, "[shadow-test] Netztyp 1: n=%d step=(%.1f, %.1f, %.1f)\n",
            n, step[0], step[1], step[2]);
    chk(n == 3 && near_eq(step[0], 7.0f) && near_eq(step[1], -8.0f)
              && near_eq(step[2], 9.0f), "Netztyp 1 umgeht alles");
    /* Kontrollfall: derselbe Satz als Typ 0 zeichnet nichts. */
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Netztyp 0, gleicher Satz: %d\n", n);
    chk(n == 0, "Kontrollfall zu Netztyp 1");

    /* 9 -- Feldbreiten: +0xe ist u16, +0xc ist s8. */
    shadow_desc_reset(&d);
    shadow_desc_set_length(&d, 0x10000 + 300);
    shadow_desc_set_slices(&d, 200);
    fprintf(stderr, "[shadow-test] Feldbreiten: Laenge 65836 -> %d, "
                    "Scheiben 200 -> %d\n", d.length, d.slices);
    chk(d.length == 300 && d.slices == -56, "u16 / s8");

    /* 10 -- API[153]: Prozent * 2.55, und der Startwert des ROMs. */
    shadow_set_cheap_percent(100.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 100%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(shadow_cheap_intensity() == 255 && shadow_cheap_enabled(), "100 %% -> 255");
    shadow_set_cheap_percent(60.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 60%% -> %d, ROM-Startwert %d\n",
            shadow_cheap_intensity(), SHADOW_CHEAP_INIT);
    chk(shadow_cheap_intensity() == SHADOW_CHEAP_INIT, "60 %% == 0x99");

    /* 11 -- Klemmung nach oben und das Aus-Signal. */
    shadow_set_cheap_percent(200.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 200%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(shadow_cheap_intensity() == 255 && shadow_cheap_enabled(), "Klemmung 255");
    shadow_set_cheap_percent(-1.0f);
    fprintf(stderr, "[shadow-test] Intensitaet -1%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(!shadow_cheap_enabled(), "negativ schaltet ab");
    shadow_set_cheap_percent(0.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 0%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(shadow_cheap_intensity() == 0 && shadow_cheap_enabled(), "0 %% bleibt AN");
    shadow_set_cheap_percent(SHADOW_CHEAP_INIT / SHADOW_CHEAP_SCALE);

    /* 12 -- Die Strip-Kopf-Tabelle: drei opake, drei durchscheinende,
     *       je das dritte mit der Volumen-Schlussinstruktion. */
    {
        int op = 0, tr = 0, last = 0;
        for (i = 0; i < SHADOW_STRIP_HEADS; i++) {
            if (shadow_strip_heads[i].list == SHADOW_LIST_OPAQUE_MOD) op++;
            if (shadow_strip_heads[i].list == SHADOW_LIST_TRANS_MOD)  tr++;
            if (shadow_strip_heads[i].instr == SHADOW_VOL_INSTR_LAST) last++;
        }
        fprintf(stderr, "[shadow-test] Koepfe: %d opak, %d durchscheinend, "
                        "%d mit Schlussinstruktion (0x%08x/0x%08x sind benutzt)\n",
                op, tr, last, shadow_strip_heads[0].addr, shadow_strip_heads[2].addr);
        chk(op == 3 && tr == 3 && last == 2, "Kopftabelle");
        chk(shadow_strip_heads[2].instr == SHADOW_VOL_INSTR_LAST
            && shadow_strip_heads[1].instr == 0, "Schlussdreieck ist das dritte");
    }

    /* 13 -- Versatz: die erste Scheibe liegt bei 0. */
    step[0] = 0.0f; step[1] = -50.0f; step[2] = 0.0f;
    shadow_volume_offset(step, 0, off);
    chk(near_eq(off[1], 0.0f), "Scheibe 0 bei Versatz 0");
    shadow_volume_offset(step, 3, off);
    fprintf(stderr, "[shadow-test] Versatz: Scheibe 0 -> %.1f, Scheibe 3 -> %.1f\n",
            0.0f, off[1]);
    chk(near_eq(off[1], -150.0f), "Scheibe 3 bei 3 * step");

    /* 14 -- Die Nebentabelle: derselbe Griff liefert denselben Satz,
     *        ein anderer einen eigenen, und Ueberlauf meldet sich. */
    {
        ShadowDesc *a, *b, *c;
        int used_before;
        shadow_desc_clear_all();
        a = shadow_desc_for(17);
        shadow_desc_set_length(a, 300);
        b = shadow_desc_for(17);
        c = shadow_desc_for(18);
        used_before = shadow_desc_used();
        fprintf(stderr, "[shadow-test] Nebentabelle: 17==17 %d, 17!=18 %d, "
                        "Laenge ueber den zweiten Griff %d, belegt %d\n",
                a == b, a != c, b ? b->length : -1, used_before);
        chk(a == b && a != c && b && b->length == 300 && used_before == 2,
            "Nebentabelle nach Objektgriff");
        for (i = 0; i < SHADOW_DESC_SLOTS; i++) (void)shadow_desc_for(1000 + i);
        fprintf(stderr, "[shadow-test] Nebentabelle nach Ueberlauf: belegt %d von %d, "
                        "voller Griff -> %p\n",
                shadow_desc_used(), SHADOW_DESC_SLOTS, (void *)shadow_desc_for(9999));
        chk(shadow_desc_used() == SHADOW_DESC_SLOTS
            && shadow_desc_for(9999) == NULL, "Ueberlauf meldet sich");
        chk(shadow_desc_peek(4242) == NULL, "peek legt nicht an");
        shadow_desc_clear_all();
    }

    fprintf(stderr, "[shadow-test] %s (%d Abweichungen)\n",
            g_shadow_fail ? "FEHLER" : "in Ordnung", g_shadow_fail);
}
