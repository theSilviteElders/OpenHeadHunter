/* music_fade.c -- siehe music_fade.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include <stdlib.h>

#include "music_fade.h"

/* Je Kanal das Tripel aus 0x8c24d888 / 0x8c24d894. */
static struct { float cur, target, step; } g_ch[MUSIC_FADE_CHANNELS] = {
    { 1.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 0.0f }
};
static float g_base        = 1.0f / 3.0f;   /* 0x8c24d854, API[607]; (1798) FUN_8c09edbe: 1/3 (0x8c09eed0) */
static float g_master_base = 1.0f;   /* 0x8c24d850, kein belegter Schreiber */
static float g_duck[4];              /* (873) 0x8c1f5284, API[364] */

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MUSIC_FADE"); on = (e && e[0] == '0') ? 0 : 1; }
    return on;
}

static int tracing(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_MUSIC_FADE_TRACE") ? 1 : 0;
    return tr;
}

void music_fade_reset(void)
{
    for (int i = 0; i < MUSIC_FADE_CHANNELS; i++) {
        g_ch[i].cur = g_ch[i].target = 1.0f;
        g_ch[i].step = 0.0f;
    }
    /* (1798) FUN_8c09edbe (aus dem Level-Vollreset FUN_8c094e6c):
     * 0x8c24d850 = fldi1, 0x8c24d854 = 1/3 aus 0x8c09eed0 (0x3eaaaaab).
     * Gilt, bis ein Skript API[607] ruft -- in keinem der 19 Archive ohne
     * API[607] (Hauptmenue, VR-Menue, Filmlevel ...), also fuer die
     * Titelmusik.  HH_MUSIC_BASE_OLD=1 = 1,0 wie bisher. */
    const char *e = getenv("HH_MUSIC_BASE_OLD");
    g_master_base = 1.0f;
    g_base = (e && e[0] == '1') ? 1.0f : 1.0f / 3.0f;
}

void music_fade_set_base(float level)
{
    if (level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    g_base = level;
}

void music_fade_set_master_base(float level)
{
    if (level < 0.0f) level = 0.0f;
    if (level > 1.0f) level = 1.0f;
    g_master_base = level;
}

void music_fade_start(int channel, int frames)
{
    /* API[610]: FUN_8c09ff64 setzt `fldi0 fr4`, bevor es FUN_8c09fe68 ruft --
     * das Ziel ist fest 0,0, der zweite Wert der API ist die Dauer. */
    music_fade_to(channel, 0.0f, frames);
}

void music_fade_to(int channel, float target, int frames)
{
    if (channel < 0 || channel >= MUSIC_FADE_CHANNELS) return;
    /* FUN_8c09ecb8(0.0, 1.0, &pegel) -- dieselbe Klemme wie im ROM. */
    if (target < 0.0f) target = 0.0f;
    if (target > 1.0f) target = 1.0f;
    /* Den Ausgangswert VOR der Zuweisung festhalten -- die erste Fassung hat
     * ihn danach gedruckt und meldete deshalb "ab 0.00" fuer eine Blende,
     * die bei 1.00 anfing. */
    const float from = g_ch[channel].cur;
    if (frames <= 0) {
        g_ch[channel].cur = g_ch[channel].target = target;
        g_ch[channel].step = 0.0f;
    } else {
        g_ch[channel].target = target;
        g_ch[channel].step = (target - g_ch[channel].cur) / (float)frames;
    }
    if (tracing())
        fprintf(stderr, "[musik] Blende Kanal %d: %.2f -> %.2f in %d Bildern "
                        "(Schritt %.4f), Pegel jetzt %d/255\n",
                channel, (double)from, (double)target, frames,
                (double)g_ch[channel].step, music_fade_volume255());
}

int music_fade_tick(int steps)
{
    int moved = 0;
    if (steps <= 0) return 0;
    for (int i = 0; i < MUSIC_FADE_CHANNELS; i++) {
        if (g_ch[i].step == 0.0f) continue;
        moved = 1;
        for (int k = 0; k < steps && g_ch[i].step != 0.0f; k++) {
            g_ch[i].cur += g_ch[i].step;
            /* Der Schrittmacher haelt am Ziel an, statt darueber zu laufen --
             * das Vorzeichen des Schritts sagt, welche Seite "vorbei" ist. */
            int done = (g_ch[i].step < 0.0f) ? (g_ch[i].cur <= g_ch[i].target)
                                             : (g_ch[i].cur >= g_ch[i].target);
            if (done) {
                g_ch[i].cur = g_ch[i].target;
                g_ch[i].step = 0.0f;
                if (tracing())
                    fprintf(stderr, "[musik] Kanal %d am Ziel %.2f, "
                                    "Pegel %d/255\n",
                            i, (double)g_ch[i].target, music_fade_volume255());
            }
        }
    }
    return moved;
}

float music_fade_channel(int channel)
{
    if (channel < 0 || channel >= MUSIC_FADE_CHANNELS) return 0.0f;
    return g_ch[channel].cur;
}

void music_fade_set_duck(int slot, float amount)
{
    if (slot < 0 || slot >= 4) return;
    g_duck[slot] = amount;
}

float music_fade_duck(int slot)
{
    return (slot >= 0 && slot < 4) ? g_duck[slot] : 0.0f;
}

float music_fade_master(void) { return enabled() ? g_master_base * g_ch[0].cur : 1.0f; }

float music_fade_level(void)
{
    /* FUN_8c09ed38(1) * FUN_8c09ed38(0), die Form jedes Verbrauchers. */
    if (!enabled()) return g_base;
    float v = g_base * g_ch[1].cur * g_master_base * g_ch[0].cur;
    /* (873) FUN_8c02b804: * (1 - abzug[platz]); Musik = Platz 0 oder 1. */
    v *= 1.0f - (g_duck[0] > g_duck[1] ? g_duck[0] : g_duck[1]);
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return v;
}

int music_fade_volume255(void)
{
    return (int)(music_fade_level() * 255.0f + 0.5f);
}

void music_fade_duck_selftest(void)
{
    static int done = 0;
    float save[4];
    int k, v0, v2, v01, back, fail = 0;
    if (done || !getenv("HH_MUSIC_DUCK_TEST")) return;
    done = 1;
    for (k = 0; k < 4; k++) save[k] = g_duck[k];
    for (k = 0; k < 4; k++) g_duck[k] = 0.0f;
    v0 = music_fade_volume255();
    music_fade_set_duck(2, 0.5f);           /* Kontrolle: Alarmperkussion */
    v2 = music_fade_volume255();
    music_fade_set_duck(0, 0.5f);           /* LEILA_OFFICE_AS: 0, 1, 2 */
    music_fade_set_duck(1, 0.5f);
    v01 = music_fade_volume255();
    for (k = 0; k < 4; k++) music_fade_set_duck(k, 0.0f);
    back = music_fade_volume255();
    fprintf(stderr, "[duck-test] Pegel %d, nur Platz 2 -> %d, Plaetze 0-2 auf 0,5 -> %d, "
            "zurueck -> %d\n", v0, v2, v01, back);
    if (v2 != v0) { fail++; fprintf(stderr, "[duck-test] ABWEICHUNG: Platz 2 aendert die Musik\n"); }
    if (v01 != (int)((float)v0 * 0.5f + 0.5f)) { fail++; fprintf(stderr, "[duck-test] ABWEICHUNG: kein halber Pegel\n"); }
    if (back != v0) { fail++; fprintf(stderr, "[duck-test] ABWEICHUNG: nicht zurueck\n"); }
    for (k = 0; k < 4; k++) g_duck[k] = save[k];
    fprintf(stderr, "[duck-test] %s (%d Abweichungen)\n", fail ? "FEHLER" : "in Ordnung", fail);
}
