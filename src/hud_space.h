/* hud_space.h -- (1174) where the DC's 640x480 HUD space sits in the window.
 *
 * The 3D view keeps the DC's vertical field of view, so in a wider window the
 * original 4:3 picture is the centred 4:3 core and the rest is extra side
 * view. The HUD belongs to that core: one uniform scale (no stretching, a
 * round radar stays round) and a margin left/right (or top/bottom for a
 * taller window). Elements then sit relative to the scene exactly as in the
 * original. HH_HUD_STRETCH=1 = the old per-axis stretch over the window.
 *
 * Use: float s, ox, oy; hud_space(vw, vh, &s, &ox, &oy);  screen = (ox + x*s, oy + y*s)
 * or, after setting up the pixel ortho, glTranslatef(ox, oy, 0) and scale by s. */
#ifndef HUD_SPACE_H
#define HUD_SPACE_H
#include <stdlib.h>

static inline int hud_space_stretch(void)
{
    static int st = -1;
    if (st < 0) { const char *e = getenv("HH_HUD_STRETCH"); st = (e && e[0] == '1'); }
    return st;
}

/* uniform scale s and the margins; with HH_HUD_STRETCH=1 sx/sy differ */
static inline void hud_space2(int vw, int vh, float *sx, float *sy, float *ox, float *oy)
{
    float ax = (float)vw / 640.0f, ay = (float)vh / 480.0f;
    if (hud_space_stretch()) { *sx = ax; *sy = ay; *ox = 0.0f; *oy = 0.0f; return; }
    float s = ax < ay ? ax : ay;
    *sx = *sy = s;
    *ox = ((float)vw - 640.0f * s) * 0.5f;
    *oy = ((float)vh - 480.0f * s) * 0.5f;
}

static inline void hud_space(int vw, int vh, float *s, float *ox, float *oy)
{
    float sy;
    hud_space2(vw, vh, s, &sy, ox, oy);
}
#endif
