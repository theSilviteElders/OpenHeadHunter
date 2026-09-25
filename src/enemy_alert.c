/* enemy_alert.c -- siehe enemy_alert.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "enemy_alert.h"

static float g_global[3];
static int   g_valid;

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

    if (had) enemy_alert_global_set((const float[3]){ saved[0], saved[1] - ENEMY_ALERT_EYE, saved[2] });
    else     enemy_alert_reset();
}
