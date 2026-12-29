/* video_mode.c -- siehe video_mode.h. */

#include "video_mode.h"
#include "config.h"   /* (1542) g_config.video_hz */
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
    g_config.video_hz = now ? 60 : 50;   /* (1542) remembered like the other options */
    fprintf(stderr, "[video] %d Hz (Tickrate %d)\n",
            g_60hz ? 60 : 50, video_tick_rate());
}

/* DAT_8c14a220 -- der Bildzaehler, aus dem FUN_8c016df8 die Uhr rechnet. */
static int g_frames;

static int g_driven;
void  video_clock_advance(void) { g_frames++; g_driven = 1; }
unsigned video_frames(void)     { return (unsigned)g_frames; }
int   video_frames_driven(void) { return g_driven; }
void  video_clock_reset(void)   { g_frames = 0; }
void  video_clock_set(unsigned f) { g_frames = (int)f; }   /* (1358) FUN_8c08a948 */
float video_clock(void)         { return (float)g_frames / (float)video_tick_rate(); }
int   video_clock_seconds(void) { return g_frames / video_tick_rate(); }

void video_mode_selftest(void)
{
    if (!getenv("HH_VIDEO_TEST")) return;
    int saved = g_60hz, savedf = g_frames;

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

    /* Die Uhr haengt an derselben Rate: 30 Bilder sind bei 60 Hz eine
     * Sekunde, bei 50 Hz 1.2. Der zweite Punkt ist der Kontrollfall --
     * mit nur einem waere „1.0 nach 30 Bildern" auch mit einer fest
     * verdrahteten 30 vereinbar. */
    video_clock_reset();
    video_set_60hz(1);
    for (int i = 0; i < 30; i++) video_clock_advance();
    float c60 = video_clock(); int i60 = video_clock_seconds();
    video_set_60hz(0);
    float c50 = video_clock(); int i50 = video_clock_seconds();
    fprintf(stderr, "[video-test] Uhr nach 30 Bildern: 60Hz -> %.2f s (%d), "
                    "50Hz -> %.2f s (%d)  %s\n", c60, i60, c50, i50,
            (c60 > 0.99f && c60 < 1.01f && i60 == 1 &&
             c50 > 1.19f && c50 < 1.21f && i50 == 1)
                ? "Bildzaehler / video_tick_rate(), wie FUN_8c016df8"
                : "ABWEICHUNG");

    g_60hz = saved; g_frames = savedf;
}

static int marks_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HERO_MARKS30"); old = e && e[0] == '1'; }
    return old;
}
float video_enemy_dt(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ENEMY_DT_OLD"); old = e && e[0] == '1'; }
    return old ? 1.0f : 30.0f / (float)video_tick_rate();
}
float video_step_rate(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_STEP30_OLD"); old = e && e[0] == '1'; }
    return old ? 30.0f : (float)video_tick_rate();
}
float video_mark_rate(void) { return marks_old() ? 30.0f : (float)video_tick_rate(); }
int   video_mark(int n)     { return marks_old() ? n : video_ticks((float)n); }
