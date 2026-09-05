/* video_mode.c -- siehe video_mode.h. */

#include "video_mode.h"
#include "spider_pool.h"

#include <stdio.h>
#include <stdlib.h>

/* DAT_8c149f5c. Vorgabe 1: dieser Port hat weder PDTRA noch
 * Landeskennung, und 60 Hz ist der Wert, den er ohnehin ueberall
 * angenommen hat. */
static int g_60hz = 1;

int video_60hz(void) { return g_60hz; }

void video_set_60hz(int on)
{
    int now = on ? 1 : 0;
    if (now == g_60hz) return;
    g_60hz = now;
    fprintf(stderr, "[video] %d Hz (Tickrate %d)\n",
            g_60hz ? 60 : 50, video_tick_rate());
}

void video_mode_selftest(void)
{
    if (!getenv("HH_VIDEO_TEST")) return;
    int saved = g_60hz;

    /* Die Rate MUSS bis in die Zeitgeber durchschlagen, sonst ist der
     * Umbau eine Umbenennung. `SPIDER_WAVE_TICKS` ist `(fps>>1)*5` und
     * damit der schaerfste Zeuge: 150 bei 60 Hz, 125 bei 50.
     * Drei Punkte, weil zwei auch zu einer Konstante passen wuerden. */
    video_set_60hz(1);
    int r60 = video_tick_rate(), w60 = SPIDER_WAVE_TICKS;
    video_set_60hz(0);
    int r50 = video_tick_rate(), w50 = SPIDER_WAVE_TICKS;
    video_set_60hz(1);
    int rback = video_tick_rate();

    fprintf(stderr, "[video-test] Tickrate: 60Hz -> %d (Welle %d), "
                    "50Hz -> %d (Welle %d), zurueck -> %d  %s\n",
            r60, w60, r50, w50, rback,
            (r60 == 30 && w60 == 150 && r50 == 25 && w50 == 125 && rback == 30)
                ? "die Flagge reicht bis in die Zeitgeber"
                : "ABWEICHUNG");

    g_60hz = saved;
}
