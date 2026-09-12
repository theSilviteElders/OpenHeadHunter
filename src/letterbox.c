/* letterbox.c -- see letterbox.h. */

#include <stdio.h>
#include <GL/gl.h>
#include "letterbox.h"
#include "kamui2.h"

static int g_on = 0;

void letterbox_set(int on)
{
    if ((on != 0) == g_on) return;
    g_on = on != 0;
    fprintf(stderr, "[letterbox] %s (API[580])\n", g_on ? "on" : "off");
}

int letterbox_on(void) { return g_on; }

/* FUN_8c04b9f8: two quads, (0,0)-(640,100) and (0,376)-(640,480), alpha 0xfe.
 * Drawn after everything else in the overlay pass, like the DC's frame hook
 * order (the bars cover the world and the HUD alike). */
static void letterbox_overlay(void)
{
    if (!g_on) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float ry = (float)vh / 480.0f;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glColor4f(0.0f, 0.0f, 0.0f, 254.0f / 255.0f);
    glBegin(GL_QUADS);
        glVertex2f(0, 0);           glVertex2f((float)vw, 0);
        glVertex2f((float)vw, 100.0f * ry); glVertex2f(0, 100.0f * ry);
        glVertex2f(0, 376.0f * ry); glVertex2f((float)vw, 376.0f * ry);
        glVertex2f((float)vw, (float)vh);   glVertex2f(0, (float)vh);
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void letterbox_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(letterbox_overlay);
}
