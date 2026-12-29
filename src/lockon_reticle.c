/* lockon_reticle.c -- (1320) the lock-on reticle: four red corner brackets
 * round the locked target, sliding to a new target with a quarter turn,
 * pulsing, trailing three echoes.  Read raw off the SH-4:
 *
 * FUN_8c07bea0 (the motion, level simulation FUN_8c04d830, modes 5/14/7
 * with the hero object):
 *   hidden when the target list ctx+0x280 is empty, or the gun is coming
 *   down (ctx+0x100 > ctx+0xfc) away from a wall end (ctx+0x340 == 0), or
 *   button 4 (X) is down away from a wall end:  t += 0.1 (clamp 1; at 1 the
 *   echoes go out, the remembered target 0x8c243664 = 0, the turn = 0).
 *   else, rec = the list head:
 *     B = rec obj position + (0, rec+0x14, 0), pulled 100 toward the eye
 *     new target: if none before, P = the target point itself; A = P;
 *       from = angle; u = 0; to = +-pi/2 when the screen x of A and B
 *       differ by more than 10 (+ when A is right of B), else 0
 *     u += 1 / (int)(0.5 + 7 * G_8c147b38), clamp 0..1; e = ease(u)
 *     P = A + (B - A) * e (FUN_8c08f004); angle = from + (to - from) * e;
 *     unless -pi/2 < angle < pi/2: from = to = angle = 0
 *     t -= 0.1, clamp 0..1
 *   ease(x) = 0.5 - 0.5 cos(pi x) (FUN_8c07bd0c)
 *
 * FUN_8c07c896 (the draw, from FUN_8c04dc12 next to the LOAT markers):
 *   phase 0x8c14b700 -= 0.2 * G_8c147b44, below -1: += 2
 *   ring R = { 1, P, t, angle, s = ctx+0x114 (the aim steadiness), phase }
 *   draw R; the echoes 0x8c243604[3]: alpha -= 0.25 (clamp 0..1), drawn
 *   while > 0; then shifted, echo 0 = R, whose alpha is 0 when u == 1 and
 *   t == 0 (settled).
 * FUN_8c07c7b0 (one ring): size = 10 + 20 (1 - s^2), then toward 60 by
 *   ease(t); colour 0xff0000 with alpha byte R.a * (76 + 148 ease(|phase|))
 *   * (1 - t); FUN_8c07c19c(screen, colour, angle, size).
 * FUN_8c07c19c, measured on the bench (BENCH_RETICLE): the square of half
 *   side h = size/2 as eight 2-pixel lines (FUN_8c017850), per side from
 *   the corner (1 beyond it) to h/3 short of the middle and from h/3 past
 *   the middle to 1 short of the next corner; turned by
 *   x' = x cos a + y sin a, y' = -x sin a + y cos a.
 *
 * The port runs the motion and the echo shift on 30-Hz ticks (the LOAT
 * markers' rate) and draws every frame.  HH_RETICLE=0 = none,
 * HH_RETICLE_NEXT=0 = without the white one (1704). */
#include "video_mode.h"
#include "lockon_reticle.h"
#include "hero_target.h"
#include "hero_input.h"
#include "hero_wall.h"
#include "player_fire.h"
#include "loat_marker.h"
#include "game_mode.h"
#include "object.h"
#include "aob_loader.h"
#include "camera.h"
#include "kamui2.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float a, pos[3], t, ang, s, phase; } Ring;

static struct {
    int   prev;                  /* 0x8c243664, an objman slot; -1 none */
    float P[3], A[3], B[3];      /* 0x8c243668 / 0x8c243674 / 0x8c243680 */
    float from, to, angle;       /* 0x8c243690 / 0x8c243694 / 0x8c24368c */
    float u, t;                  /* 0x8c243698 / 0x8c24369c */
    float phase;                 /* 0x8c14b700 */
    float aim_prev;              /* ctx+0x100 */
    Ring  echo[3];               /* 0x8c243604 */
    float acc;
    float nphase;                /* (1704) 0x8c14b6fc, the white bracket */
} g = { -1, {0}, {0}, {0}, 0, 0, 0, 0, 1.0f, 0, 0, {{0}}, 0 };

static int on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_RETICLE"); v = !(e && e[0] == '0'); }
    return v;
}

static float ease(float x) { return 0.5f - 0.5f * cosf(3.1415927f * x); }
static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

void lockon_reticle_reset(void)
{
    memset(&g, 0, sizeof g);
    g.prev = -1; g.t = 1.0f;
}

static int mode_ok(void)
{
    int m = game_mode_get();
    return m == 5 || m == 14 || m == 7;
}

/* the target point and the same pulled 100 toward the eye */
static void target_point(const GameObject *o, int cls, float h, float tp[3], float B[3])
{
    float base = hero_target_base_y(o, cls);
    tp[0] = o->pos[0]; tp[1] = base + h; tp[2] = o->pos[2];
    Camera *cam = camera_get_active();
    memcpy(B, tp, 3 * sizeof(float));
    if (cam) {
        float c[3] = { cam->pos[0] - tp[0], cam->pos[1] - tp[1], cam->pos[2] - tp[2] };
        float l = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
        if (l > 1e-4f) for (int k = 0; k < 3; k++) B[k] += c[k] * 100.0f / l;
    }
}

static void motion_tick(void)                     /* FUN_8c07bea0 */
{
    int tgt = hero_target_locked();
    float aim = hero_run_factor();
    int wall = hero_target_wall();                 /* (1704) ctx+0x340 */
    GameObject *o = NULL;
    if (tgt >= 0) o = objman_get(objman_get_global(), tgt);
    int hide = !o || (g.aim_prev > aim && !wall) || (hero_target_x_held() && !wall);
    g.aim_prev = aim;
    if (hide) {
        g.t += 0.1f;
        if (g.t > 1.0f) {
            g.t = 1.0f;
            for (int i = 0; i < 3; i++) g.echo[i].a = 0.0f;
            g.prev = -1; g.to = 0.0f;
        }
        return;
    }
    /* obj+8's translation is the DC's origin: the HIP for a figure (1129),
     * where the port keeps the feet -- the root node's world height is the
     * hip; for a prop the object position */
    float tp[3];
    target_point(o, hero_target_locked_class(), hero_target_aim_height(), tp, g.B);
    if (tgt != g.prev) {
        if (g.prev < 0) memcpy(g.P, tp, sizeof g.P);
        g.prev = tgt;
        memcpy(g.A, g.P, sizeof g.A);
        g.from = g.angle; g.u = 0.0f;
        float ax, ay, bx, by;
        int pa = loat_project_dc(g.A, &ax, &ay), pb = loat_project_dc(g.B, &bx, &by);
        if (pa && pb && fabsf(ax - bx) > 10.0f) g.to = ax > bx ? 1.5707964f : -1.5707964f;
        else g.to = 0.0f;
    }
    g.u = clamp01(g.u + 1.0f / (float)(int)(0.5f + 7.0f * video_step_rate() / 30.0f));   /* 0x8c07c07a: 7 * G */
    float e = ease(g.u);
    for (int k = 0; k < 3; k++) g.P[k] = g.A[k] + (g.B[k] - g.A[k]) * e;
    g.angle = g.from + (g.to - g.from) * e;
    if (!(g.angle > -1.5707964f && g.angle < 1.5707964f)) g.from = g.to = g.angle = 0.0f;
    g.t = clamp01(g.t - 0.1f);
}

static void ring_now(Ring *r)
{
    r->a = 1.0f;
    memcpy(r->pos, g.P, sizeof r->pos);
    r->t = g.t; r->ang = g.angle; r->s = player_fire_steadiness(); r->phase = g.phase;
}

static void draw_tick(void)                        /* FUN_8c07c896, the state part */
{
    g.phase -= 0.2f * 30.0f / video_step_rate();   /* 0x8c07c8aa: * dt */
    if (-1.0f > g.phase) g.phase += 2.0f;
    if (hero_target_next(NULL, NULL) >= 0) { g.nphase -= 0.1f * 30.0f / video_step_rate(); if (-1.0f > g.nphase) g.nphase += 2.0f; }
    for (int i = 0; i < 3; i++) g.echo[i].a = clamp01(g.echo[i].a - 0.25f);
    g.echo[2] = g.echo[1]; g.echo[1] = g.echo[0];
    ring_now(&g.echo[0]);
    if (g.u == 1.0f && g.t == 0.0f) g.echo[0].a = 0.0f;
}

void lockon_reticle_tick(float dt)
{
    if (!on() || !mode_ok()) return;
    g.acc += dt * video_step_rate();                /* (1984) */
    if (g.acc > 4.0f) g.acc = 4.0f;
    while (g.acc >= 1.0f) { motion_tick(); draw_tick(); g.acc -= 1.0f; }
}

static void square_draw(const float pos[3], float size, float ang, float cr, float cg, float cb, int a8, float sxs, float sys);
static void ring_draw(const Ring *r, float sxs, float sys)   /* FUN_8c07c7b0 + FUN_8c07c19c */
{
    float sq = r->s * r->s;
    float size = 10.0f + 20.0f * (1.0f - sq);
    size += (60.0f - size) * ease(r->t);
    int a8 = (int)(r->a * (76.0f + 148.0f * ease(fabsf(r->phase))) * (1.0f - r->t)) & 0xff;
    if (a8 <= 0) return;
    square_draw(r->pos, size, r->ang, 1.0f, 0.0f, 0.0f, a8, sxs, sys);
}

static void square_draw(const float pos[3], float size, float ang, float cr, float cg, float cb, int a8, float sxs, float sys)
{
    float cx, cy;
    if (!loat_project_dc(pos, &cx, &cy)) return;
    float h = size * 0.5f, c = cosf(ang), s = sinf(ang);
    /* (1865) square on the DC's 4:3 screen, so one scale for both sides here
     * (the picture's, height / 480); width / 640 stretched it in any other
     * window.  HH_RETICLE_STRETCH=1 = alt. */
    static int st = -1;
    if (st < 0) { const char *e = getenv("HH_RETICLE_STRETCH"); st = e && e[0] == '1'; }
    float sq = st ? sxs : sys;
    static const float corner[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    glColor4f(cr, cg, cb, (float)a8 / 255.0f);
    glBegin(GL_LINES);
    for (int k = 0; k < 4; k++) {
        float x0 = corner[k][0] * h, y0 = corner[k][1] * h;
        float x1 = corner[(k + 1) & 3][0] * h, y1 = corner[(k + 1) & 3][1] * h;
        float dx = (x1 - x0) / (2.0f * h), dy = (y1 - y0) / (2.0f * h);
        float mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
        float seg[4][2] = { { x0 - dx, y0 - dy }, { mx - dx * h / 3.0f, my - dy * h / 3.0f },
                            { mx + dx * h / 3.0f, my + dy * h / 3.0f }, { x1 - dx, y1 - dy } };
        for (int j = 0; j < 4; j++) {
            float lx = seg[j][0] * c + seg[j][1] * s, ly = -seg[j][0] * s + seg[j][1] * c;
            glVertex2f(cx * sxs + lx * sq, cy * sys + ly * sys);
        }
    }
    glEnd();
}

static void overlay(void)
{
    if (!on() || !mode_ok() || kmyOverlaySuppressed()) return;
    int ncls = -1; float nh = 0.0f;
    int ns = hero_target_next(&ncls, &nh);
    static int white = -1;
    if (white < 0) { const char *e = getenv("HH_RETICLE_NEXT"); white = !(e && e[0] == '0'); }
    GameObject *no = (white && ns >= 0) ? objman_get(objman_get_global(), ns) : NULL;
    if (!no && g.t >= 1.0f && g.echo[0].a <= 0.0f && g.echo[1].a <= 0.0f && g.echo[2].a <= 0.0f) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glPushAttrib(GL_ENABLE_BIT | GL_LINE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(2.0f * (float)vh / 480.0f);
    float sxs = (float)vw / 640.0f, sys = (float)vh / 480.0f;
    Ring r; ring_now(&r);
    ring_draw(&r, sxs, sys);
    for (int i = 0; i < 3; i++) if (g.echo[i].a > 0.0f) ring_draw(&g.echo[i], sxs, sys);
    if (no) {   /* (1704) FUN_8c07c680: the NEXT target ctx+0x298, white, size 17.2, no turn,
                 * alpha 38 + 64 ease(|phase|), phase -0.1 a tick */
        float tp[3], B[3];
        target_point(no, ncls, nh, tp, B);
        square_draw(B, 17.2f, 0.0f, 1.0f, 1.0f, 1.0f, (int)(38.0f + 64.0f * ease(fabsf(g.nphase))), sxs, sys);
    }
    glPopAttrib();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    static int tr = -1, n = 0;
    if (tr < 0) tr = getenv("HH_RETICLE_TRACE") ? 1 : 0;
    if (tr && (n++ % 30) == 0)
        fprintf(stderr, "[reticle] Ziel %d t %.2f u %.2f Winkel %.2f Ruhe %.2f bei (%.0f, %.0f, %.0f)\n",
                g.prev, g.t, g.u, g.angle, r.s, g.P[0], g.P[1], g.P[2]);
}

void lockon_reticle_init(void)
{
    static int hooked = 0;
    if (!hooked) { hooked = 1; kmyAddOverlayHook(overlay); }
}
