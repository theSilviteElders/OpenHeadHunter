/* hero_input.c -- see hero_input.h. */
#include "hero_input.h"
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* FUN_8c08da70: normalise, magnitude, angle, octagon correction. */
static void octagon_correct(float *x, float *y, float *raw_x, float *raw_y,
                            float *mag, float *angle)
{
    float m2 = *x * *x + *y * *y;
    if (m2 > 1.0f) {
        float s = 1.0f / sqrtf(m2);          /* fsrra */
        *x *= s; *y *= s;
        *mag = 1.0f;
    } else {
        *mag = sqrtf(m2);
    }
    *raw_y = *y; *raw_x = *x;
    if (*x == 0.0f) *angle = (*y > 0.0f) ? (float)(M_PI / 2) : (float)(-M_PI / 2);
    else            *angle = atan2f(*y, *x);

    /* fold onto [0, pi/4]: the distance from the nearest axis */
    float w = *angle;
    if (w > (float)(M_PI / 2))       w -= (float)(M_PI / 2);
    else if (w < (float)(-M_PI / 2)) w += (float)M_PI;
    else if (w < 0.0f)               w += (float)(M_PI / 2);
    if (w > (float)(M_PI / 4))       w = fabsf(w - (float)(M_PI / 2));
    w *= 1.2732395f;                 /* 4/pi */
    float s = 1.0f + 0.41421357f * w;
    *x *= s; *y *= s;
    if (*x >  1.0f) *x =  1.0f;
    if (*x < -1.0f) *x = -1.0f;
    if (*y >  1.0f) *y =  1.0f;
    if (*y < -1.0f) *y = -1.0f;
}

void hero_stick_shape(float x, float y, HeroStick *out)
{
    /* FUN_8c04ceac, modes 5/7: the y dead zone of 1/6 with gain 1.2 */
    if (y < 0.0f) { y = 0.2f + 1.2f * y; if (y > 0.0f) y = 0.0f; }
    else          { y = -0.2f + 1.2f * y; if (y < 0.0f) y = 0.0f; }

    octagon_correct(&x, &y, &out->raw_x, &out->raw_y, &out->mag, &out->angle);

    /* a nearly full stick reads as full */
    if (y >  0.99f) y =  1.0f;
    if (y < -0.99f) y = -1.0f;
    if (x >  0.99f) x =  1.0f;
    if (x < -0.99f) x = -1.0f;
    out->x = x; out->y = y;

    /* 0x8c10367e: under 0.1 the magnitude is nothing; 0x8c1039a8: the
     * walk weight is the magnitude over 0.95, capped at 1 */
    if (out->mag < 0.1f) out->mag = 0.0f;
    out->tempo = out->mag * 1.0526316f;
    if (out->tempo > 1.0f) out->tempo = 1.0f;
}

/* ---- the run factor (ctx+0xfc / ctx+0xf8 / ctx+0x100) ---- */

static float s_run = 0.0f, s_aux = 0.0f, s_prev = 0.0f;

/* FUN_8c0fef54(val, aux, target, rate, blend) */
static void ramp(float *val, float *aux, float target, float rate, float blend, float g)
{
    float b = blend * g;
    if (b < 0.0f) b = 0.0f;
    if (b > 1.0f) b = 1.0f;
    if (target > *aux) { *aux += rate * g; if (*aux > target) *aux = target; }
    else               { *aux -= rate * g; if (*aux < target) *aux = target; }
    *val += (*aux - *val) * b;
}

float hero_run_factor_tick(int trigger_held, float g)
{
    /* 0x8c1065a0: the release path only when the factor is not still
     * climbing (a tap on the trigger completes the run-up) */
    if (!trigger_held && s_run <= s_prev) {
        s_prev = s_run;
        ramp(&s_run, &s_aux, 0.0f, 0.2f, 0.2f, g);
    } else {
        s_prev = s_run;
        if (s_run < 0.4f) ramp(&s_run, &s_aux, 1.0f, 0.4f, 0.4f, g);
        else              ramp(&s_run, &s_aux, 1.0f, 0.4f, s_run, g);
        if (s_run > 0.99f) s_run = 1.0f;
    }
    if (s_aux == 0.0f && s_run < 0.001f) s_run = 0.0f;
    {   /* HH_AIM_FACTOR_TRACE=1: every change of direction of ctx+0xfc */
        static int tr = -1, dir = 0; static unsigned n = 0;
        if (tr < 0) tr = getenv("HH_AIM_FACTOR_TRACE") != NULL;
        int d = s_run > s_prev ? 1 : s_run < s_prev ? -1 : 0;
        n++;
        if (tr && d != dir) fprintf(stderr, "[zielfaktor] Takt %u: %s bei %.2f, Taste %d\n", n, d > 0 ? "steigt" : d < 0 ? "faellt" : "steht", s_run, trigger_held);
        dir = d;
    }
    return s_run;
}

float hero_run_factor(void) { return s_run; }
static int s_trigger;
void hero_aim_trigger_note(int held) { s_trigger = held != 0; }
int  hero_aim_trigger(void) { return s_trigger; }
int hero_run_factor_running(void) { return s_run > 0.2f; }
void hero_run_factor_reset(void) { s_run = s_aux = s_prev = 0.0f; }

/* (1838), see hero_input.h */
static float s_cut_w, s_cut_yaw, s_cut_stick, s_cut_mag;   /* ctx+0x31c, +0xb4, +0xb8, +0xbc */
static int   s_cut_on, s_cut_known;                        /* ctx+0x320 */

static float cut_wrap(float a)
{
    while (a >  3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}
static float cut_unit(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

void hero_cut_reset(void) { s_cut_on = s_cut_known = 0; s_cut_w = 0.0f; }

void hero_cut_begin(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CUT_HEADING_OLD"); old = e && e[0] == '1'; }
    if (old || !s_cut_known) return;
    s_cut_w = 0.0f; s_cut_on = 1;
    if (getenv("HH_CUT_TRACE"))
        fprintf(stderr, "[cut] Kameraschnitt: Laufrichtung %.0f, Stick %.0f, Ausschlag %.2f\n",
                s_cut_yaw * 57.29578f, s_cut_stick * 57.29578f, s_cut_mag);
}

float hero_cut_heading(float want, float stick, float mag, float g)
{
    if (!s_cut_on) { s_cut_yaw = want; s_cut_stick = stick; s_cut_mag = mag; s_cut_known = 1; return want; }
    float jump = cut_wrap(want - s_cut_yaw);
    float D = cut_unit(fabsf(jump) / 1.57079637f);
    float A = 1.0f - cut_unit(fabsf(cut_wrap(stick - s_cut_stick)) / 1.57079637f);
    float M = 1.0f - cut_unit(mag - s_cut_mag);
    s_cut_w += (0.05f + 0.2f * (1.0f - (A < M ? A : M) * D)) * g;
    if (s_cut_w >= 1.0f) { s_cut_w = 0.0f; s_cut_on = 0; return want; }
    float out = cut_wrap(s_cut_yaw + jump * s_cut_w);
    if (getenv("HH_CUT_TRACE"))
        fprintf(stderr, "[cut] Gewicht %.2f: neu %.0f, gelaufen %.0f, Ausschlag %.2f\n", s_cut_w, want * 57.29578f, out * 57.29578f, mag);
    return out;
}
