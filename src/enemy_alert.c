/* enemy_alert.c -- siehe enemy_alert.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "enemy_alert.h"

static float g_global[3];
static int   g_valid;
static float g_window;   /* (812) DAT_8c14b0dc, see below */
static float enemy_alert_window_peek(void) { return g_window; }

int enemy_alert_tracing(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_ENEMY_ALERT_TRACE") ? 1 : 0;
    return tr;
}

void enemy_alert_reset(void)
{
    memset(g_global, 0, sizeof g_global);
    g_valid = 0;
}

void enemy_alert_global_set(const float hero_pos[3])
{
    static int n = 0;
    if (!hero_pos) return;
    g_global[0] = hero_pos[0];
    g_global[1] = hero_pos[1] + ENEMY_ALERT_EYE;   /* 0x8c23558c += 80.0 */
    g_global[2] = hero_pos[2];
    g_valid = 1;
    /* Der Erzeuger laeuft je Bild; ohne eine Zeile daraus waere "das Global
     * wird gefuehrt" nur eine Behauptung. Erstes Bild und dann jedes 300. */
    if (enemy_alert_tracing() && (n++ % 300) == 0)
        fprintf(stderr, "[alarm] Global <- Held (%.0f, %.0f, %.0f), Y+%.0f\n",
                (double)g_global[0], (double)g_global[1], (double)g_global[2],
                (double)ENEMY_ALERT_EYE);
}

int enemy_alert_global(float out[3])
{
    if (!g_valid) return 0;
    if (out) memcpy(out, g_global, sizeof g_global);
    return 1;
}

int enemy_alert_deliver(float out[3])
{
    if (!g_valid) return 0;
    if (out) {
        memcpy(out, g_global, sizeof g_global);
        /* Die zweite 80: FUN_8c06e948 und FUN_8c06e9b0 rechnen sie beide
         * nach dem Kopieren auf gegner+0x4bb4. */
        out[1] += ENEMY_ALERT_EYE;
    }
    if (enemy_alert_tracing() && out)
        fprintf(stderr, "[alarm] Ziel (%.0f, %.0f, %.0f) -- Held +%.0f +%.0f\n",
                (double)out[0], (double)out[1], (double)out[2],
                (double)ENEMY_ALERT_EYE, (double)ENEMY_ALERT_EYE);
    return 1;
}

/* HH_ENEMY_ALERT_TEST=1: die Kette ohne Spielzustand nachrechnen. Die zwei
 * Anhebungen sind das Einzige, was an ihr schiefgehen kann, und (662) hat
 * genau daran eine verloren -- also wird genau das geprueft und der Wert
 * gedruckt, nicht nur "ok". */
void enemy_alert_selftest(void)
{
    static int done = 0;
    const char *e = getenv("HH_ENEMY_ALERT_TEST");
    if (done || !e || e[0] == '0') return;
    done = 1;
    const float hero[3] = { 100.0f, 500.0f, -250.0f };
    float saved[3]; int had = enemy_alert_global(saved);

    enemy_alert_global_set(hero);
    float g[3] = {0,0,0}, d[3] = {0,0,0};
    enemy_alert_global(g);
    enemy_alert_deliver(d);
    fprintf(stderr, "[alarm-test] Held Y=%.0f -> Global Y=%.0f (erwartet %.0f) "
                    "-> Gegner Y=%.0f (erwartet %.0f) -- %s\n",
            (double)hero[1], (double)g[1], (double)(hero[1] + ENEMY_ALERT_EYE),
            (double)d[1], (double)(hero[1] + 2.0f * ENEMY_ALERT_EYE),
            (g[1] == hero[1] + ENEMY_ALERT_EYE &&
             d[1] == hero[1] + 2.0f * ENEMY_ALERT_EYE) ? "ok" : "FALSCH");
    fprintf(stderr, "[alarm-test] X und Z unveraendert: %.0f/%.0f gegen %.0f/%.0f -- %s\n",
            (double)d[0], (double)d[2], (double)hero[0], (double)hero[2],
            (d[0] == hero[0] && d[2] == hero[2]) ? "ok" : "FALSCH");

    /* (812) das Fenster: gesehen bei X=100, 1,9 s spaeter folgt es noch
     * (X=200), weitere 0,2 s spaeter nicht mehr (X bleibt 200) */
    float w0 = enemy_alert_window_peek();
    enemy_alert_seen(hero);
    enemy_alert_tick(1.9f);
    enemy_alert_follow((const float[3]){ 200.0f, 500.0f, -250.0f });
    float a1[3]; enemy_alert_global(a1);
    enemy_alert_tick(0.2f);
    enemy_alert_follow((const float[3]){ 300.0f, 500.0f, -250.0f });
    float a2[3]; enemy_alert_global(a2);
    fprintf(stderr, "[alarm-test] Fenster: nach 1,9 s X=%.0f (erwartet 200), nach 2,1 s X=%.0f "
                    "(erwartet 200), Rest %.2f s -- %s\n", (double)a1[0], (double)a2[0],
            (double)enemy_alert_window(),
            (a1[0] == 200.0f && a2[0] == 200.0f && enemy_alert_window() == 0.0f) ? "ok" : "FALSCH");
    g_window = w0;

    if (had) enemy_alert_global_set((const float[3]){ saved[0], saved[1] - ENEMY_ALERT_EYE, saved[2] });
    else     enemy_alert_reset();
}

/* (812) DAT_8c14b0dc, in Sekunden: (fps/2)*2 Takte bei fps/2 Takten je
 * Sekunde sind 2 s bei 50 wie bei 60 Hz. */

void enemy_alert_seen(const float hero_pos[3])
{
    if (enemy_alert_tracing() && g_window <= 0.0f)
        fprintf(stderr, "[alarm] gesichtet: Alarmposition folgt dem Helden 2 s\n");
    g_window = 2.0f;
    enemy_alert_global_set(hero_pos);
}

void enemy_alert_tick(float dt)
{
    if (g_window <= 0.0f) return;
    g_window -= dt;
    if (g_window <= 0.0f) {
        g_window = 0.0f;
        if (enemy_alert_tracing())
            fprintf(stderr, "[alarm] Fenster zu: zuletzt bekannter Ort (%.0f, %.0f, %.0f)\n",
                    (double)g_global[0], (double)g_global[1], (double)g_global[2]);
    }
}

void enemy_alert_follow(const float hero_pos[3])
{
    if (g_window > 0.0f) enemy_alert_global_set(hero_pos);
}

float enemy_alert_window(void) { return g_window; }
void  enemy_alert_window_reset(void) { g_window = 0.0f; }
