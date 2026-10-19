/* (908) Laengsdynamik des Motorrads -- siehe bike_drive.h fuer die ROM-Grundlage. */
#include "bike_drive.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HZ_HALF 30.0f                         /* (Hz/2), 60-Hz-Flagge 0x8c149f5c gesetzt */

/* Gangtabelle 0x8c151eac: Schaltband (u, o) und die Uebersetzung, die
 * FUN_8c0f9654 als K / ((Hz/2) * C) einsetzt (0x8c0f98f6..). */
static const int   k_band[6][2] = { {40,112}, {63,151}, {102,186}, {151,222}, {186,243}, {222,999} };
static const float k_ratio_kc[6][2] = { {7600.0f,31.15594f}, {8400.0f,43.618f}, {8700.0f,56.081f},
                                        {8800.0f,64.181f}, {8900.0f,72.593f}, {8500.0f,80.694f} };
static float ratio_of(int g) { return k_ratio_kc[g][0] / (HZ_HALF * k_ratio_kc[g][1]); }

/* Abstimmwerte aus FUN_8c0f9654 (0x8c0f9e40..0x8c0fa05c), mit dt = 1. */
#define T_VMAX   274.0f                                           /* 0x8c2e1500 */
#define T_MASS   200.0f                                           /* 0x8c2e1508 */
static float t_drive1(void) { return 81.0f / 0.3065f * ratio_of(0) * 0.25f; }   /* 0x8c2e1518 */
static float t_brake(void)  { return (50.0f * 50.0f - 400.0f) * 3.141593f / 4.0f / 3.0f / 0.2726f; } /* 0x8c2e151c */
static float t_air(void)    { return t_drive1() * 0.4f / (T_VMAX * T_VMAX); }  /* 0x8c2e1524 */
#define T_GRADE  0.1f                                             /* 0x8c2e1528 */
static float t_v2rpm(void)  { return HZ_HALF * ((1.0f / 1.08f) / 192.5796f) * 60.0f; } /* 0x8c2e1548 */

#define RPM_MIN   800.0f          /* 0x8c0f4568 */
#define RPM_MAX 13000.0f          /* 0x8c1520b4 */
#define RPM_STEP  500.0f          /* 0x8c1520b8 */

/* FUN_8c0f2cb0: (Drehzahl, Moment) ab 0x8c151ef4, 5 Paare (0x8c151fc8). */
static const float k_torque[5][2] = { {100,20}, {3500,56}, {4500,72}, {8500,81}, {13000,55} };

float bike_drive_torque(float rpm)
{
    for (int i = 0; i < 4; i++)
        if (!(rpm > k_torque[i + 1][0]))
            return k_torque[i][1] + (rpm - k_torque[i][0]) / (k_torque[i + 1][0] - k_torque[i][0])
                                    * (k_torque[i + 1][1] - k_torque[i][1]);
    return 0.0f;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }   /* FUN_8c0f2748 */

/* FUN_8c0f2860(val, vel, ziel, rate, k), dt = 1. */
static void spring(float *val, float *vel, float target, float rate, float k)
{
    k = clampf(k, 0.0f, 1.0f);
    if (target > *vel) { *vel += rate; if (*vel > target) *vel = target; }
    else               { *vel -= rate; if (target > *vel) *vel = target; }
    *val += k * (*vel - *val);
}

/* FUN_8c0f27f4(val, ziel, rate), dt = 1. */
static void ramp(float *val, float target, float rate)
{
    if (target > *val) { *val += rate; if (*val > target) *val = target; }
    else               { *val -= rate; if (target > *val) *val = target; }
}

void bike_drive_reset(BikeDrive *d)
{
    memset(d, 0, sizeof *d);
    d->rpm = RPM_MIN;
    /* FUN_8c0f9654 laesst +0x34..+0x58 auf 0 (BSS): eingekuppelt, Gang 1,
     * Uebersetzung 0 -- erst ein Leerlauftakt (Kupplung auf, Gang
     * einlegen) setzt +0x3c. Der Port setzt sie gleich, damit ein Start
     * mit Gas (oder API[519]s Tempo 100) nicht ohne Antrieb bleibt. */
    d->ratio = ratio_of(0);
}

static void tick(BikeDrive *d, float ax0, float ax1, float ax2, float lean)
{
    float v = d->v;
    float thr = ax0, brk = ax1;                                         /* 0x8c0f312c/313a */
    float s140 = 1.0f - v / T_VMAX; if (s140 < 0.0f) s140 = 0.0f;       /* 0x8c0f38a8 */
    float g18 = t_drive1();

    /* Gas schwaecher in Schraeglage und beim Bremsen (0x8c0f3f34..0x8c0f3f7c) */
    thr *= 1.0f - (1.0f - s140) * lean * 0.3f;
    float sdc = (v - 1.08f * 15.0f) / T_VMAX; if (sdc < 0.0f) sdc = 0.0f;
    thr *= 1.0f - brk * sdc * 0.5f;

    float trq = bike_drive_torque(d->rpm);                              /* 0x8c0f4164 */

    /* Solldrehzahl ausgekuppelt (S28) und eingekuppelt (S24), 0x8c0f41a0.. */
    float idle, eng = v * t_v2rpm() * d->ratio;
    if (d->clutch != 0.0f) {
        idle = (RPM_MIN + 3.0f * eng) * 0.25f;
        if (d->gear == d->gear_target && d->clutch_ramp < 0.5f) idle = RPM_MIN + 13200.0f * ax0;
        if (idle < RPM_MIN) idle = RPM_MIN;
    } else if (ax1 != 0.0f && ax0 == 0.0f) idle = eng;
    else idle = RPM_MIN + 13200.0f * ax0;
    if (v < 50.0f && d->gear == 0)                                      /* 0x8c0f42c8 */
        idle += (RPM_MIN + 13200.0f * ax0 - idle) * d->clutch;
    float ds = RPM_MAX * d->slip - d->slip_rpm;                         /* 0x8c0f4338 */
    d->slip_rpm += clampf(ds, -RPM_STEP, RPM_STEP);
    if (d->slip_rpm < 0.0f) d->slip_rpm = 0.0f;
    if (d->limiter) {                                                   /* 0x8c0f43b8 */
        if (d->rpm < 12000.0f) d->limiter = 0; else { eng = RPM_MIN; idle = RPM_MIN; }
    }
    float e = 1.0f - d->clutch; e *= e; e *= e; e = e * e * e;          /* (1-c)^12, 0x8c0f4400.. */
    spring(&d->rpm, &d->rpm_vel, idle, (1.0f - e) * trq * 12.0f, 0.15f);
    spring(&d->rpm, &d->rpm_vel, eng, trq * e * 12.0f, e);
    if (d->rpm > RPM_MAX) { d->rpm = RPM_MAX; d->limiter = 1; }
    else if (d->rpm < RPM_MIN) d->rpm = RPM_MIN;

    /* Schaltschwelle 0x8c0f44d4..0x8c0f45a0 */
    if (thr > d->shift) d->shift = thr;
    if (brk > d->shift) d->shift = brk;
    ramp(&d->shift, thr > brk ? thr : brk, 1.0f / (HZ_HALF * 10.0f));

    /* Zielgang 0x8c0f45b4..0x8c0f4660 */
    for (int g = 0; g < 6; g++) {
        float th = (float)k_band[g][0] + (float)(k_band[g][1] - k_band[g][0]) * d->shift;
        if (th > v) {
            if (g != d->gear) {
                if (g < d->gear) { if (th - thr * 20.0f > v) d->gear_target = g; }
                else d->gear_target = g;
            }
            break;
        }
    }
    /* Kupplung 0x8c0f4662..0x8c0f48de */
    if (d->gear == d->gear_target && (v >= 20.0f || ax0 != 0.0f)) {
        if (d->clutch_ramp > 0.0f) {
            if (v < 50.0f && d->gear == 0 && !(d->clutch_ramp > 0.21f))
                d->clutch_ramp -= d->clutch_ramp > 0.11f ? 0.03f : 0.004f;
            else d->clutch_ramp -= 0.2f;
            if (d->clutch_ramp < 0.0f) d->clutch_ramp = 0.0f;
            d->clutch = 1.0f - d->clutch_ramp; d->clutch = 1.0f - d->clutch * d->clutch;
        }
    } else if (d->clutch_ramp < 1.0f) {
        d->clutch_ramp += 0.2f; if (d->clutch_ramp > 1.0f) d->clutch_ramp = 1.0f;
        d->clutch = 1.0f - d->clutch_ramp; d->clutch = 1.0f - d->clutch * d->clutch;
        d->clutch_wait = 4;
    } else if (d->clutch_wait == 0) {
        if (d->gear_target == 0) d->gear = 0;
        else if (d->gear_target > d->gear) d->gear++;
        else if (d->gear_target < d->gear) d->gear--;
        if (d->gear < 0) d->gear = 0;
        d->ratio = ratio_of(d->gear);                                   /* 0x8c0f47ce */
        d->clutch_wait = 4;
    } else d->clutch_wait--;

    /* Kraefte 0x8c0f48f0..0x8c0f4aae */
    float drive = trq * d->ratio * (1.0f - d->clutch) * 0.8156607f;
    float s28 = drive / (g18 - 300.0f); if (s28 > 1.0f) s28 = 1.0f;
    float brake = brk * s140 * (t_brake() - t_brake() * 0.2f) * (0.75f + 0.5f * s28) * 1.0f; /* * satz+0x128 */
    drive = drive * thr - (1.0f - ax0) * drive * 0.1f;
    float air = t_air() * v * v;
    float pitch = 0.0f;                                                 /* satz+0x110, im Port 0 */
    float carry = 1.0f - pitch * 0.6366197f;
    float grade = g18 * T_GRADE * pitch * 3.819718f;

    /* Schlupf 0x8c0f4ab6..0x8c0f4d46 */
    float grip;
    if (d->slip > 0.05f) grip = v < 10.0f ? 100.0f + (g18 - 100.0f) * (v / 10.0f) : 0.6f * 1.0f * g18;
    else grip = 1.0f * g18;
    float net = drive - (air + grade) / carry + brake;
    float s248 = 0.0f;
    if (drive > 0.0f && net > grip && (v < 10.0f || d->slip > 0.0f)) {
        s248 = (30.0f - 0.8f * v) / 20.0f * (net - grip) / ((g18 - drive - grip) + net);
        s248 = clampf(s248, 0.0f, 1.0f);
        if (s248 < 0.05f) { s248 = 0.0f; d->slip = 0.0f; }
    }
    d->slip += (s248 > d->slip ? 0.2f : 0.4f) * (s248 - d->slip);
    if (d->slip < 0.01f) d->slip = 0.0f;
    drive *= 1.0f - s248 * 0.25f;                                       /* 0x8c0f4d5e */
    drive -= brake * (1.0f - d->slip * 1.3f);                           /* 0x8c0f4d82 */

    /* Rueckwaerts kriechen 0x8c0f4d94..0x8c0f4e78 */
    if (ax0 == 0.0f && ax1 == 0.0f) {
        if (ax2 != 0.0f) {
            if (!(v > 1.0f)) { if (d->creep > -3.0f) d->creep -= 0.25f; v = d->creep; }
        } else if (d->creep < 0.0f) { d->creep += 0.25f; v = d->creep; }
    } else d->creep = 0.0f;

    /* Tempo 0x8c0f7a74..0x8c0f7ac2 */
    v += (drive * carry - air - grade) / T_MASS;
    if (v > T_VMAX) v = T_VMAX;
    if (v < 0.0f && d->creep == 0.0f) v = 0.0f;
    d->v = v;
}

void bike_drive_frame(BikeDrive *d, float gas, float bremse, float rueck, float lean, float dt)
{
    d->acc += dt * 30.0f;
    if (d->acc > 4.0f) d->acc = 4.0f;
    while (d->acc >= 1.0f) { tick(d, gas, bremse, rueck, clampf(lean, 0.0f, 1.0f)); d->acc -= 1.0f; }
}

float bike_drive_rpm_display(const BikeDrive *d)
{
    float r = d->slip_rpm + d->rpm;
    return r > RPM_MAX ? RPM_MAX : r;
}

/* HH_BIKE_DRIVE_TEST=1: Vollgas aus dem Stand, dann Bremsen -- druckt Werte. */
int bike_drive_selftest(void)
{
    BikeDrive d; bike_drive_reset(&d);
    fprintf(stderr, "[bike_drive] Abstimmung: Antrieb1 %.1f Bremse %.1f Luft %.6f v->U %.3f Uebers. %.3f..%.3f\n",
            t_drive1(), t_brake(), t_air(), t_v2rpm(), ratio_of(0), ratio_of(5));
    float t100 = -1.0f;
    for (int i = 0; i < 30; i++) tick(&d, 0.0f, 0.0f, 0.0f, 0.0f);   /* eine Sekunde Leerlauf */
    fprintf(stderr, "[bike_drive] Leerlauf: U/min %.0f Kupplung %.2f Gang %d\n", d.rpm, d.clutch, d.gear + 1);
    for (int i = 0; i < 30 * 40; i++) {
        tick(&d, 1.0f, 0.0f, 0.0f, 0.0f);
        if (t100 < 0.0f && d.v >= 100.0f) t100 = (i + 1) / 30.0f;
        if (i % 30 == 29 && i < 30 * 12)
            fprintf(stderr, "[bike_drive] t=%4.1f s  v=%6.1f km/h  Gang %d  U/min %5.0f  Kupplung %.2f  Schlupf %.2f\n",
                    (i + 1) / 30.0f, d.v, d.gear + 1, bike_drive_rpm_display(&d), d.clutch, d.slip);
    }
    float vtop = d.v;
    int stop = 0;
    for (; stop < 30 * 20 && d.v > 0.0f; stop++) tick(&d, 0.0f, 1.0f, 0.0f, 0.0f);
    fprintf(stderr, "[bike_drive] 0-100 in %.2f s, Endtempo nach 40 s %.1f km/h, Vollbremsung bis 0 in %.2f s\n",
            t100, vtop, stop / 30.0f);
    return 0;
}
