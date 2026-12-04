/* vr_status.c -- siehe vr_status.h fuer die Grundwahrheit. */

#include "vr_status.h"
#include "glow_pool.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* _DAT_8c150e44: ein Zeiger auf 16 Byte, oder NULL. Hier ein Feld plus
 * eine Flagge, weil dieser Port keine Arena hat, in der ein Zeiger
 * dasselbe aussagen wuerde. */
static int g_icons[VR_ICON_COUNT];
static int g_ready;

void vr_status_reset(void)
{
    memset(g_icons, 0, sizeof(g_icons));
    g_ready = 0;
}

int vr_status_setup(int game_mode)
{
    if (game_mode == VR_STATUS_BLOCKED_MODE) {
        fprintf(stderr, "[vr] Modus 4: Spielmodus 6 (MOTORBIKE) -- nichts angelegt\n");
        return 0;
    }
    if (g_ready) {
        fprintf(stderr, "[vr] Modus 4: Satz steht schon (%d, %d, %d, %d)\n",
                g_icons[0], g_icons[1], g_icons[2], g_icons[3]);
        return 0;
    }

    /* Reihenfolge aus dem ROM: Gruen, GELB, Rot -- und der vierte Platz
     * ist eine Kopie des dritten. */
    g_icons[VR_ICON_GREEN]  = glow_lightmap_load(VR_STATUS_GREEN);
    g_icons[VR_ICON_YELLOW] = glow_lightmap_load(VR_STATUS_YELLOW);
    g_icons[VR_ICON_RED]    = glow_lightmap_load(VR_STATUS_RED);
    g_icons[VR_ICON_SPARE]  = g_icons[VR_ICON_RED];
    g_ready = 1;

    fprintf(stderr, "[vr] Modus 4: Statusleuchten angelegt -- gruen=%d gelb=%d "
                    "rot=%d ersatz=%d\n",
            g_icons[0], g_icons[1], g_icons[2], g_icons[3]);
    return 1;
}

const int *vr_status_icons(void) { return g_ready ? g_icons : NULL; }
int        vr_status_ready(void) { return g_ready; }

/* ------------------------------------------------------------------ */
static int g_vr_tex_calls;
static int vr_test_tex(const char *p)
{ g_vr_tex_calls++; return (p && strstr(p, "VR_")) ? 7 : 0; }

void vr_status_selftest(void)
{
    if (!getenv("HH_VR_TEST")) return;

    int saved[VR_ICON_COUNT]; memcpy(saved, g_icons, sizeof(saved));
    int saved_ready = g_ready;
    glow_set_texture_fn(vr_test_tex);

    /* 1. Spielmodus 6 sperrt. Der Kontrollarm ist derselbe Aufruf mit
     *    einem anderen Modus -- ohne ihn waere "0" auch mit einem
     *    kaputten Aufbau vereinbar. */
    vr_status_reset();
    int r_bike = vr_status_setup(VR_STATUS_BLOCKED_MODE);
    int ready_bike = vr_status_ready();
    int r_foot = vr_status_setup(5);
    fprintf(stderr, "[vr-test] Modus-6-Sperre: bei 6 -> %d (bereit %d), "
                    "bei 5 -> %d  %s\n", r_bike, ready_bike, r_foot,
            (r_bike == 0 && ready_bike == 0 && r_foot == 1)
                ? "MOTORBIKE legt nichts an" : "ABWEICHUNG");

    /* 2. Der zweite Aufruf tut nichts -- `if (_DAT_8c150e44) return`. */
    int r_again = vr_status_setup(5);
    fprintf(stderr, "[vr-test] Zweiter Aufruf: %d  %s\n", r_again,
            (r_again == 0 && vr_status_ready())
                ? "einmalig, der Satz bleibt" : "ABWEICHUNG");

    /* 3. Die Reihenfolge ist Gruen, GELB, Rot -- und der vierte Platz ist
     *    eine Kopie des dritten. Gemessen ueber die Registratur: die drei
     *    Ladeaufrufe belegen aufeinanderfolgende Plaetze, der vierte
     *    keinen. Vier Zahlen, weil erst die vierte die Kopie zeigt. */
    vr_status_reset();
    glow_pool_reset();               /* Registratur mit leeren */
    vr_status_setup(5);
    const int *ic = vr_status_icons();
    fprintf(stderr, "[vr-test] Reihenfolge: gruen=%d gelb=%d rot=%d ersatz=%d "
                    "(%d Lightmaps belegt)  %s\n",
            ic[0], ic[1], ic[2], ic[3], glow_lightmap_count(),
            (ic[0] == 0 && ic[1] == 1 && ic[2] == 2 && ic[3] == 2 &&
             glow_lightmap_count() == 3)
                ? "drei Ladevorgaenge, vier Plaetze -- rot doppelt"
                : "ABWEICHUNG");

    /* 4. Die Namen gehen wirklich durch den Lightmap-Lader. Drei
     *    Aufloesungsversuche, und alle drei finden ein Handle. */
    const GlowLightmap *m0 = glow_lightmap(ic[0]);
    const GlowLightmap *m1 = glow_lightmap(ic[1]);
    const GlowLightmap *m2 = glow_lightmap(ic[2]);
    fprintf(stderr, "[vr-test] Namen: '%s'/'%s'/'%s', Handles %d/%d/%d  %s\n",
            m0->name, m1->name, m2->name, m0->handle, m1->handle, m2->handle,
            (strcmp(m0->name, VR_STATUS_GREEN) == 0 &&
             strcmp(m1->name, VR_STATUS_YELLOW) == 0 &&
             strcmp(m2->name, VR_STATUS_RED) == 0 &&
             m0->handle == 7 && m1->handle == 7 && m2->handle == 7)
                ? "ueber FUN_8c095930, wie im ROM" : "ABWEICHUNG");

    glow_set_texture_fn(NULL);
    glow_pool_reset();
    memcpy(g_icons, saved, sizeof(saved));
    g_ready = saved_ready;
}
