/* screen_fade.c -- the full-screen colour fade behind ASB API[4]/API[5].
 * See screen_fade.h for the ground truth and for the one assumption made. */

#include <string.h>
#include <GL/gl.h>
#include <SDL2/SDL.h>
#include "screen_fade.h"
#include "kamui2.h"

static struct {
    int      active;
    int      style;
    uint8_t  r, g, b;
    float    a_from, a_to;   /* 0..255 */
    float    elapsed;        /* frames */
    float    duration;       /* frames; 0 = snap */
    float    a_now;
} g_fade;

void screen_fade_start(uint32_t argb, int duration_frames, int style)
{
    uint8_t a = (uint8_t)((argb >> 24) & 0xff);
    if (a == 0) a = 0xff;                    /* FUN_8c070114's own default */

    g_fade.r = (uint8_t)((argb >> 16) & 0xff);
    g_fade.g = (uint8_t)((argb >>  8) & 0xff);
    g_fade.b = (uint8_t)( argb        & 0xff);
    g_fade.style = style;

    /* The DC's ramp is `duration - 3` frames long; at or below that the
     * transition has no room and the target is taken immediately. */
    float dur = (float)duration_frames - 3.0f;
    g_fade.duration = dur > 0.0f ? dur : 0.0f;
    g_fade.elapsed  = 0.0f;

    if (style) { g_fade.a_from = (float)a; g_fade.a_to = 0.0f; }
    else       { g_fade.a_from = 0.0f;     g_fade.a_to = (float)a; }

    g_fade.a_now  = g_fade.duration > 0.0f ? g_fade.a_from : g_fade.a_to;
    g_fade.active = 1;
}

void screen_fade_update(float dt)
{
    if (!g_fade.active) return;
    if (g_fade.duration <= 0.0f) {
        g_fade.a_now = g_fade.a_to;
        /* A held colour stays on screen (a fade-to-black that never gets a
         * fade-back would otherwise blink off after one frame); only a fade
         * that has reached zero retires itself. */
        if (g_fade.a_now <= 0.0f) g_fade.active = 0;
        return;
    }
    /* dt is seconds; the DC counts frames at 30. */
    g_fade.elapsed += dt * 30.0f;
    float t = g_fade.elapsed / g_fade.duration;
    if (t >= 1.0f) {
        t = 1.0f;
        g_fade.duration = 0.0f;
    }
    g_fade.a_now = g_fade.a_from + (g_fade.a_to - g_fade.a_from) * t;
    if (g_fade.duration == 0.0f && g_fade.a_now <= 0.0f) g_fade.active = 0;
}

int screen_fade_alpha(void)
{
    if (!g_fade.active) return 0;
    int a = (int)(g_fade.a_now + 0.5f);
    return a < 0 ? 0 : (a > 255 ? 255 : a);
}

/* The overlay hook runs once per presented frame, which is the only per-frame
 * callback this module can reach without a hand in the scene code -- so it
 * advances its own clock here, the same way ui_text.c times its subtitle
 * track. That keeps the fade self-contained: no caller has to remember to
 * tick it. */
static void screen_fade_overlay(void)
{
    static uint32_t last_ms = 0;
    uint32_t now = SDL_GetTicks();
    if (last_ms == 0) last_ms = now;
    float dt = (float)(now - last_ms) / 1000.0f;
    last_ms = now;
    if (dt > 0.25f) dt = 0.25f;          /* a long stall must not jump the ramp */
    screen_fade_update(dt);

    int a = screen_fade_alpha();
    if (a <= 0) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glColor4ub(g_fade.r, g_fade.g, g_fade.b, (GLubyte)a);
    glBegin(GL_QUADS);
        glVertex2f(0.0f,          0.0f);
        glVertex2f((float)vp[2],  0.0f);
        glVertex2f((float)vp[2], (float)vp[3]);
        glVertex2f(0.0f,         (float)vp[3]);
    glEnd();

    glColor4ub(255, 255, 255, 255);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void screen_fade_init(void)
{
    /* Idempotent on purpose: the caller (asb_ensure_ui_text) runs this on
     * every archive check, which can be every frame.  Clearing g_fade here
     * unconditionally would wipe a fade the moment after a script started
     * it -- the state is zero-initialised at load time and does not need
     * resetting again. */
    static int done = 0;
    if (done) return;
    done = 1;
    memset(&g_fade, 0, sizeof(g_fade));
    kmyAddOverlayHook(screen_fade_overlay);
}
