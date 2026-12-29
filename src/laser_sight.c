/* (903) Laservisiere der Gegner -- siehe laser_sight.h fuer die ROM-Grundlage. */
#include "video_mode.h"
#include "laser_sight.h"
#include "kamui2.h"
#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float val, vel; int lock; } LaserDetect;   /* +0xb0 / +0xac / API[190]s +0x320 */

static int         g_slot[LASER_SIGHT_MAX];         /* 0x8c2475f8 */
static int         g_count;                         /* DAT_8c150e0c */
static int         g_pulse, g_pulse_up;             /* DAT_8c150e10 / e14 */
static float       g_pulse_acc;
static int         g_drawn;
static LaserDetect g_det[LASER_SIGHT_MAX_ENEMIES];

static int laser_tracing(void)
{
    static int t = -1;
    if (t < 0) t = getenv("HH_LASER_TRACE") ? 1 : 0;
    return t;
}

void laser_sight_reset(void)
{
    g_count = 0; g_pulse = 0; g_pulse_up = 0; g_pulse_acc = 0.0f; g_drawn = 0;
    memset(g_det, 0, sizeof(g_det));
}

int laser_sight_add(int enemy)
{
    if (g_count >= LASER_SIGHT_MAX) {
        fprintf(stderr, "[laser] Too many laser sights\n");     /* FUN_8c092ce8 */
        return -1;
    }
    g_slot[g_count] = enemy;
    if (laser_tracing()) fprintf(stderr, "[laser] Platz %d: Gegner %d\n", g_count, enemy);
    return g_count++;
}

int laser_sight_count(void) { return g_count; }
int laser_sight_drawn(void) { return g_drawn; }

/* FUN_8c0fa5dc: *v auf [lo, hi] klemmen. */
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* FUN_8c0fa6f4(val, vel, ziel, a, k) mit dt = 1 (ein 30-Hz-Takt). */
static void laser_spring(LaserDetect *d, float target, float a, float k)
{
    k = clampf(k * video_enemy_dt(), 0.0f, 1.0f); a *= video_enemy_dt();   /* (1985) dt = 1.2 at 50 Hz */
    if (target > d->vel) { d->vel += a; if (d->vel > target) d->vel = target; }
    else                 { d->vel -= a; if (d->vel < target) d->vel = target; }
    d->val += k * (d->vel - d->val);
}

void laser_detect_tick(int enemy, int targeting)
{
    if (enemy < 0 || enemy >= LASER_SIGHT_MAX_ENEMIES) return;
    LaserDetect *d = &g_det[enemy];
    float before = d->val;
    if (targeting || d->lock) {                                      /* +0xb8 */
        d->vel = clampf(d->vel, 0.0f, 1.0f);              /* FUN_8c0fa5dc(&ac, 0, 1) */
        laser_spring(d, 1.0f, 0.4f, d->val < 0.4f ? 0.4f : d->val);
        if (d->val > 0.99f) d->val = 1.0f;
    } else {
        laser_spring(d, 0.0f, 0.2f, 0.2f);
        if (d->vel == 0.0f && d->val < 0.001f) d->val = 0.0f;
    }
    if (laser_tracing() && (before < 0.1f) != (d->val < 0.1f))
        fprintf(stderr, "[laser] Gegner %d Pegel %.3f -> %.3f (%s)\n",
                enemy, (double)before, (double)d->val, targeting ? "erfasst" : "frei");
}

void laser_detect_set(int enemy, float v)
{
    if (enemy < 0 || enemy >= LASER_SIGHT_MAX_ENEMIES) return;
    g_det[enemy].val  = v;
    g_det[enemy].lock = v != 0.0f;      /* +0x320 = Wert, bleibt stehen */
}

float laser_detect_level(int enemy)
{
    return (enemy >= 0 && enemy < LASER_SIGHT_MAX_ENEMIES) ? g_det[enemy].val : 0.0f;
}

static void laser_pulse_step(void)                         /* 0x8c092d3c..0x8c092d82 */
{
    if (g_pulse_up) {
        if (g_pulse == 90) { g_pulse -= 5; g_pulse_up = 0; } else g_pulse += 5;
    } else {
        if (g_pulse == 0)  { g_pulse += 5; g_pulse_up = 1; } else g_pulse -= 5;
    }
}

void laser_sight_draw(LaserMuzzleFn muzzle, LaserTrimFn trim)
{
    g_drawn = 0;
    if (!g_count || !muzzle) return;
    if (getenv("HH_LASER") && getenv("HH_LASER")[0] == '0') return;   /* Kontrollarm */

    /* Der DC ruft den Zeichner je Bild seines 30-Hz-Takts. */
    g_pulse_acc += kmyGetDeltaTime() * video_step_rate();   /* (1984) */
    if (g_pulse_acc > 4.0f) g_pulse_acc = 4.0f;
    while (g_pulse_acc >= 1.0f) { laser_pulse_step(); g_pulse_acc -= 1.0f; }

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float a0 = (float)g_pulse / 255.0f, a1 = (float)(90 - g_pulse) / 255.0f;

    glPushAttrib(GL_ENABLE_BIT | GL_LINE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glLineWidth(3.0f * (float)vh / 480.0f);               /* fr4 = 3.0 in DC-Pixeln */
    glBegin(GL_LINES);
    for (int i = 0; i < g_count; i++) {
        int en = g_slot[i];
        if (laser_detect_level(en) < 0.1f) continue;      /* 0x8c092db8 */
        float s[3], dir[3];
        if (!muzzle(en, s, dir)) continue;
        float e[3] = { s[0] + dir[0] * 3000.0f, s[1] + dir[1] * 3000.0f, s[2] + dir[2] * 3000.0f };
        float hit[3];
        if (trim && trim(s, e, 0x1400u, hit)) memcpy(e, hit, sizeof(e));
        glColor4f(1.0f, 0.0f, 0.0f, a0); glVertex3fv(s);
        glColor4f(1.0f, 0.0f, 0.0f, a1); glVertex3fv(e);
        g_drawn++;
    }
    glEnd();
    glPopAttrib();
}
