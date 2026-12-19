/* letterbox.c -- see letterbox.h. */

#include <stdio.h>
#include <GL/gl.h>
#include "letterbox.h"
#include "kamui2.h"
#include "acm_play.h"
#include "hud_space.h"

static int g_on = 0;

void letterbox_set(int on)
{
    if ((on != 0) == g_on) return;
    g_on = on != 0;
    fprintf(stderr, "[letterbox] %s (API[580])\n", g_on ? "on" : "off");
}

int letterbox_on(void) { return g_on; }

/* FUN_8c04b9f8: two quads, (0,0)-(640,100) and (0,376)-(640,480), alpha 0xfe.
 * (1699) Order: the bars are the last thing of the 2D pass FUN_8c04dc12, the
 * screen text comes after them (FUN_8c04ddb4) -- subtitles stand ON the lower
 * bar.  As an overlay hook of their own they covered them.  The lines are
 * those of the centred 4:3 area the text uses (1174), extended outwards. */
void letterbox_draw(void)
{
    if (!g_on && !acm_play_letterbox()) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy, ox, oy;
    hud_space2(vw, vh, &sx, &sy, &ox, &oy);
    float top = oy + 100.0f * sy, bottom = oy + 376.0f * sy;

    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glColor4f(0.0f, 0.0f, 0.0f, 254.0f / 255.0f);
    glBegin(GL_QUADS);
        glVertex2f(0, 0);      glVertex2f((float)vw, 0);
        glVertex2f((float)vw, top); glVertex2f(0, top);
        glVertex2f(0, bottom); glVertex2f((float)vw, bottom);
        glVertex2f((float)vw, (float)vh); glVertex2f(0, (float)vh);
    glEnd();

    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopAttrib();
}
