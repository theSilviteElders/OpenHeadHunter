/* screen_fade.c -- the full-screen colour fade behind ASB API[4]/API[5].
 * See screen_fade.h for the ground truth and for the one assumption made. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <SDL2/SDL.h>
#include "screen_fade.h"
#include "fmv_player.h"
#include "kamui2.h"
#include "video_mode.h"

static struct {
    uint8_t  r, g, b;
    float    a_now;          /* 0..255, PERSISTENT across calls (DC 0x8c23592c) */
    float    step;           /* per-frame delta                  (DC 0x8c235928) */
    int      frames_left;    /* ramp frames remaining            (DC 0x8c235930) */
    int      delay;          /* one-frame arming countdown       (DC 0x8c235938) */
    float    frame_acc;      /* seconds -> DC frames             (port-only)     */
} g_fade;

/* CORRECTED 2026-08-21 -- the previous model had the two styles BACKWARDS,
 * and that single sign error was the whole "text layer does not draw" defect
 * chased across four sessions.
 *
 * Ground truth is FUN_8c070114's SH-4, hand-decoded: Ghidra renders this
 * function as unreadable paired-single noise (CONCAT44/in_FPSCR_SZ), and the
 * old mapping was a guess taken from the API names, flagged as such in
 * screen_fade.h and never checked. The real code is:
 *
 *     a = colour >> 24;  if (a == 0) a = 0xff;
 *     d = duration - 3;  if (d <= 0) { d = 1; arm = 0; } else arm = 1;
 *     A = clamp(alpha, 0, 255);              // CURRENT alpha, kept between calls
 *     step = ((style == 1 ? (float)a : -1.5f) - A) / d;
 *
 * so style 0 ramps toward -1.5 (i.e. DOWN to transparent -- a fade IN, the
 * screen becoming visible) and style 1 ramps toward the colour's alpha (a
 * fade OUT). API[4] passes style 0, API[5] passes style 1. Confirmed by the
 * native helper FUN_8c070294, a hardcoded reveal: alpha = 255, step =
 * -255/20, ramplen = 20.
 *
 * The port had style 0 ramping 0 -> 255 and holding. A level script opens
 * with API[4](argb=0x00000000, dur=20) -- "fade in from black" -- so the port
 * ramped to fully opaque black instead and, since nothing ever fades back,
 * painted the whole framebuffer black every frame for the rest of the run.
 * Everything drawn before this hook was buried: the 3D world, the subtitle
 * layer, the message box. Only the two overlays registered AFTER it (radar,
 * map) survived, which is exactly what the screenshots showed.
 *
 * Per-frame updater, FUN_8c0701e0:
 *
 *     if (arm) { arm--; }
 *     else if (frames_left > 0) {
 *         alpha += step;  frames_left--;
 *         if (alpha > 255) { alpha = 255; step = 0; }
 *         else if (alpha < 0) { alpha = 0; step = 0; }
 *     }
 *     draw(colour_index, (int)alpha);
 *
 * Note there is no "active" flag: the alpha is plain persistent state and a
 * fade that has reached 0 simply draws nothing. `arm` is a one-frame delay,
 * not a boolean -- with duration <= 3 it is 0 and frames_left is 1, so the
 * ramp completes in a single frame, which is the DC's snap.
 *
 * One deliberate divergence, recorded rather than silently taken: the DC
 * DISCARDS the packed colour apart from its alpha byte -- FUN_8c070114 stores
 * 0 into the colour-index global (0x8c235934) and FUN_8c0701e0 passes that 0
 * to the draw call, so a DC fade is always to black. This port keeps the RGB
 * from the argb argument. For the corpus that is a distinction without a
 * difference (every observed call passes 0x00000000), and it costs nothing to
 * keep should a non-black fade turn up. */

void screen_fade_start(uint32_t argb, int duration_frames, int style)
{
    /* (633) The ramp only advances inside the overlay hook, and until now
     * the hook was installed lazily by asb_ensure_ui_text() -- i.e. only
     * once some script asked for text. A level whose scripts fade before
     * they ever show text (HQ_4: reveal, API[4], API[5], level change) left
     * the alpha parked at 255 with nothing stepping it, and the moment the
     * hook did arrive it painted that 255 for the rest of the run: thirty
     * seconds of black. A fade that starts must be able to run. */
    screen_fade_init();
    uint8_t a = (uint8_t)((argb >> 24) & 0xff);
    if (a == 0) a = 0xff;                    /* FUN_8c070114's own default */

    g_fade.r = (uint8_t)((argb >> 16) & 0xff);
    g_fade.g = (uint8_t)((argb >>  8) & 0xff);
    g_fade.b = (uint8_t)( argb        & 0xff);

    int d = duration_frames - 3;
    if (d > 0) { g_fade.delay = 1; }
    else       { d = 1; g_fade.delay = 0; }
    g_fade.frames_left = d;
    g_fade.frame_acc   = 0.0f;

    /* The ramp starts from wherever the screen currently is, NOT from a
     * nominal endpoint -- that is what lets a fade-out interrupted halfway
     * fade back in from its actual brightness. */
    if (g_fade.a_now > 255.0f) g_fade.a_now = 255.0f;
    if (g_fade.a_now <   0.0f) g_fade.a_now =   0.0f;

    float target = style ? (float)a : -1.5f;
    g_fade.step = (target - g_fade.a_now) / (float)d;
    fprintf(stderr, "[fade] %s over %d frames from alpha %.0f (colour %02x%02x%02x, API[%d])\n",
            style ? "out" : "in", d, g_fade.a_now, g_fade.r, g_fade.g, g_fade.b, style ? 5 : 4);
}

void screen_fade_reveal(void)
{
    /* FUN_8c070294, verbatim: colour black, alpha forced to 255 NOW,
     * ramp length 20, step -255/20, active -- no `duration - 3` delay,
     * no dependence on where the screen currently is. (624) */
    screen_fade_init();                      /* see screen_fade_start() (633) */
    g_fade.r = g_fade.g = g_fade.b = 0;
    g_fade.a_now       = 255.0f;
    g_fade.frames_left = 20;
    g_fade.frame_acc   = 0.0f;
    g_fade.delay       = 0;
    g_fade.step        = -255.0f / 20.0f;
    fprintf(stderr, "[fade] reveal from black over 20 frames (FUN_8c070294, API[230])\n");
}

/* One DC frame of the ramp. */
static void fade_step_one_frame(void)
{
    if (g_fade.delay > 0) { g_fade.delay--; return; }
    if (g_fade.frames_left <= 0) return;

    g_fade.a_now += g_fade.step;
    g_fade.frames_left--;

    if (g_fade.a_now > 255.0f) { g_fade.a_now = 255.0f; g_fade.step = 0.0f; }
    else if (g_fade.a_now < 0.0f) { g_fade.a_now = 0.0f; g_fade.step = 0.0f; }
}

void screen_fade_update(float dt)
{
    /* dt is seconds; the DC counts game frames -- 30 a second at 60 Hz, 25 at
     * 50 Hz (1960). Accumulate so a slow or fast host frame rate does not
     * change how long a fade takes.  HH_FADE_TICKS30=1 = alt. */
    static int t30 = -1;
    if (t30 < 0) { const char *e = getenv("HH_FADE_TICKS30"); t30 = e && e[0] == '1'; }
    g_fade.frame_acc += dt * (t30 ? 30.0f : (float)video_tick_rate());
    int steps = (int)g_fade.frame_acc;
    if (steps > 30) steps = 30;              /* a stall must not jump the ramp */
    g_fade.frame_acc -= (float)steps;
    while (steps-- > 0) fade_step_one_frame();
}

int screen_fade_alpha(void)
{
    int a = (int)(g_fade.a_now + 0.5f);
    return a < 0 ? 0 : (a > 255 ? 255 : a);
}

/* The overlay hook runs once per presented frame, which is the only per-frame
 * callback this module can reach without a hand in the scene code -- so it
 * advances its own clock here, the same way ui_text.c times its subtitle
 * track. That keeps the fade self-contained: no caller has to remember to
 * tick it. */
/* HH_FADE_TEST=<frames> starts a fade-OUT to opaque black that many frames
 * into the run (default 240), so the ordering above can be verified headlessly
 * -- with the fade last, the radar and the map must disappear behind it. Same
 * role as HH_RADAR_SHOW and HH_MAP_SHOW: without a way to make the thing
 * happen on demand, "it does not cover the HUD" and "no fade ran" look
 * identical in a screenshot. */
static void screen_fade_selftest(void)
{
    static int armed = -1, frame = 0, fired = 0;
    if (armed < 0) {
        const char *e = getenv("HH_FADE_TEST");
        armed = e ? (atoi(e) > 0 ? atoi(e) : 240) : 0;
    }
    if (!armed || fired) return;
    if (++frame < armed) return;
    fired = 1;
    screen_fade_start(0xff000000u, 20, 1);        /* style 1 = fade OUT */
    fprintf(stderr, "[fade] selftest: fade-out started at frame %d\n", frame);
}

/* (924) API[494], siehe screen_fade.h. */
static struct { int armed; uint32_t rgb; int frames, t; float a, b, c, acc; } g_flash;

void screen_flash_start(uint32_t rgb, int frames, float a, float b, float c)
{
    g_flash.armed = 1;                        /* 0x8c2371d8 */
    g_flash.rgb = rgb & 0xffffffu;            /* 0x8c2371dc, Alpha kommt aus der Kurve */
    g_flash.frames = frames;                  /* 0x8c2371e0 */
    g_flash.t = 0;                            /* 0x8c2371e4 */
    g_flash.a = a; g_flash.b = b; g_flash.c = c;   /* 0x8c2371e8/ec/f0 */
    g_flash.acc = 0.0f;
    fprintf(stderr, "[fade] Blitzflaeche: Farbe %06x, %d Bilder, Deckkraft %.2f t^2 + %.2f t + %.0f\n",
            (unsigned)g_flash.rgb, frames, a, b, c);
}

static void flash_quad(uint32_t rgb, int alpha)
{
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4ub((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff, (GLubyte)alpha);
    glBegin(GL_QUADS);
        glVertex2f(0.0f, 0.0f); glVertex2f((float)vp[2], 0.0f);
        glVertex2f((float)vp[2], (float)vp[3]); glVertex2f(0.0f, (float)vp[3]);
    glEnd();
    glColor4ub(255, 255, 255, 255);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* FUN_8c0711b4, je DC-Bild (30/s wie die Blende darunter). Sitzt im
 * Welt-Bilddurchgang FUN_8c04dc12 (0x8c04dcf2), vor dem 2D-Durchgang
 * FUN_8c04ddb4 -- also UNTER dem HUD und unter der Blende, die FUN_8c04ddb4
 * zuletzt zeichnet. Daher ein eigener Szenenhaken, nicht die Blendenschicht. */
static void screen_flash_draw(void)
{
    if (!g_flash.armed) return;
    float dt = kmyGetDeltaTime();
    if (dt > 0.25f) dt = 0.25f;
    float v = g_flash.a * (float)(g_flash.t * g_flash.t) + g_flash.b * (float)g_flash.t + g_flash.c;
    if (v < 0.0f)   v = 0.0f;
    if (v > 255.0f) v = 255.0f;
    if ((int)v != 0) flash_quad(g_flash.rgb, (int)v);         /* FUN_8c090d50: 0 -> nichts */
    if (g_flash.t == 0 && g_flash.acc == 0.0f)
        fprintf(stderr, "[fade] Blitzflaeche: erstes Bild %u, Deckkraft %d (Blende darueber %d)\n",
                (unsigned)kmyGetFrameCount(), (int)v, screen_fade_alpha());
    g_flash.acc += dt * video_step_rate();                    /* (1984) */
    while (g_flash.acc >= 1.0f && g_flash.armed) {
        g_flash.acc -= 1.0f;
        if (++g_flash.t >= g_flash.frames) g_flash.armed = 0;   /* 0x8c07122c */
    }
}

static void screen_fade_overlay(void)
{
    screen_fade_selftest();

    /* (815) the frame's dt, not the wall clock: the DC steps its fades per
     * FRAME ("in over 17 frames"), so under HH_FIXED_DT a fade must take
     * the same number of frames however fast they are drawn. */
    float dt = kmyGetDeltaTime();
    if (dt > 0.25f) dt = 0.25f;          /* a long stall must not jump the ramp */
    screen_fade_update(dt);

    int a = screen_fade_alpha();
    if (a <= 0) return;
    {   /* (1433) waehrend eines Films (.4XM) zeigt die DC nur den Film: die
         * Abblende vor SCENE18 (API[5], 27 Bilder auf Schwarz) lag als oberste
         * Schicht UEBER dem Film -- Ton ohne Bild.  HH_FADE_OVER_FMV=1 = alt. */
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_FADE_OVER_FMV"); old = (e && e[0] == '1'); }
        if (!old && fmv_player_playing()) return;
    }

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

    /* The LAST hook of the frame, not just another one in the list.
     * GROUND-TRUTHED 2026-08-21: FUN_8c04ddb4, the DC's 2D pass, draws the
     * radar (FUN_8c0b2758) and the rest of the HUD block, then FUN_8c0e9fe0,
     * and calls FUN_8c0701e0 -- the fade -- last of all. A DC fade-out covers
     * the HUD.
     *
     * Under kmyAddOverlayHook this module's position depended on which ASB
     * API a script happened to call first, since every HUD module registers
     * lazily: hud_radar_init from API[413]'s cluster, map_hud from its own
     * create path, screen_fade/player_hp from asb_ensure_ui_text. So the fade
     * sat above the radar in one level and below it in the next, with nothing
     * choosing. See kmySetTopOverlayHook. */
    kmySetTopOverlayHook(screen_fade_overlay);
    kmySetSceneOverlayHook(screen_flash_draw);   /* (924) */
}
