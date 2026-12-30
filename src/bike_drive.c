/* (908) Laengsdynamik des Motorrads -- siehe bike_drive.h fuer die ROM-Grundlage. */
#include "skillpoint_hud.h"
#include "bike.h"
#include "race_gate.h"
#include "bike_drive.h"
#include "bike_drive_math.h"
#include "video_mode.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* (1967) FUN_8c0f2ff4 runs once a game tick: 30 a second at 60 Hz, 25 at 50 Hz
 * with dt = G_8c147b44 = 1.2.  Read live at 50 Hz (S14_AP_OUT, 2026-12-28):
 * ratio[0] 9.757, 1518 = 644.65, 1540 = 0.9, 1544 = 1.1111, 1548 = 8.6544.
 * HH_BIKE_HZ30=1 = alt. */
float bike_tick_hz(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BIKE_HZ30"); old = e && e[0] == '1'; }
    return old ? 30.0f : (float)video_tick_rate();
}
float bike_dt(void)  { return 30.0f / bike_tick_hz(); }              /* G_8c147b44 */
float bike_kph(void) { return 1.08f / bike_dt(); }                    /* 0x8c2e1540: km/h je Einheit/Takt */
#define HZ_HALF bike_tick_hz()                /* (Hz/2) */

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
float bike_drive_t_drive1(void) { return t_drive1(); }
static float t_brake(void)  { return (50.0f * 50.0f - 400.0f) * 3.141593f / 4.0f / 3.0f / 0.2726f; } /* 0x8c2e151c */
static float t_air(void)    { return t_drive1() * 0.4f / (T_VMAX * T_VMAX); }  /* 0x8c2e1524 */
#define T_GRADE  0.1f                                             /* 0x8c2e1528 */
static float t_v2rpm(void)  { return HZ_HALF * ((1.0f / bike_kph()) / 192.5796f) * 60.0f; } /* 0x8c2e1548 */

#define RPM_MIN   800.0f          /* 0x8c0f4568 */
#define RPM_MAX 13000.0f          /* 0x8c1520b4 */
#define RPM_STEP  500.0f          /* 0x8c1520b8 */

/* FUN_8c0f2cb0: bike_torque_curve in src/bike_drive_math.h (1212) */
float bike_drive_torque(float rpm) { return bike_torque_curve(rpm); }

/* FUN_8c0f2748 / FUN_8c0f2860 / FUN_8c0f27f4: src/bike_drive_math.h (1212) */

void bike_drive_reset(BikeDrive *d)
{
    memset(d, 0, sizeof *d);
    d->rpm = RPM_MIN;
    /* FUN_8c0f9654 (0x8c0f9a5e..0x8c0f9ab6): Gang 0, +0x3c = Uebersetzung[0],
     * +0x40 = +0x44 = 800, Kupplung 0 (eingekuppelt), Schwelle 0. */
    d->ratio = ratio_of(0);
    d->rpm_vel = RPM_MIN;
    d->ground = 1.0f;                                                   /* FUN_8c0f9654: +0x144 = 1 */
    d->grip = 1.0f;                                                     /* FUN_8c0f9654: +0x128 = 1, +0x12c = 0 */
}

/* 0x8c15203c: Lenkzusatz je 10 km/h */
static const float k_steer_tab[30] = { 4, 3, 2, 1, 0.5f, 0.25f, 0.125f, 0, -0.1f, -0.15f, -0.2f, -0.15f, -0.1f, -0.05f,
                                       0, 0, 0, 0, 0, 0, 0.04f, 0.08f, 0.12f, 0.16f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f, 0.2f };

static float steer_tick(BikeDrive *d, float ax, float s140)
{
    float s3 = s140 * s140 * s140, s4 = s3 * s140;
    float lock = 0.03490658f + s4 * (0.6108652f - 0.03490658f);         /* 0x8c0f396e */
    d->lock = lock;
    if ((d->stick > 0.0f && ax > 0.1f) || (d->stick < 0.0f && ax < -0.1f))   /* 0x8c0f3b02.. */
        d->stick += 0.05f * (ax - d->stick);
    else d->stick += 0.25f * (ax - d->stick);
    int vi = (int)d->v, i = vi / 10;                                    /* FUN_8c123b38/8c123c94 */
    if (i < 0) i = 0;
    if (i > 28) i = 28;
    float f = (float)(vi % 10) * 0.1f;
    float k = (k_steer_tab[i] * (1.0f - f) + k_steer_tab[i + 1] * f + 1.0f) * s140;
    if (k < 0.1f) k = 0.1f;
    d->steer_want = d->stick * 0.25f * k;                               /* 0x8c0f3c30 */
    if (d->kick > 0) {
        /* (1300) the wall's handlebar kick, 0x8c0f3c3a..0x8c0f3d04: the
         * front wheel is thrown to the lock at 0.8 per tick, the latch
         * clears at 99 %, and the command/smoothing below are skipped
         * (both jump to 0x8c0f3e50, before the clamp) */
        d->steer += 0.8f * (lock - d->steer);
        if (d->steer > lock * 0.99f) { d->kick = 0; if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Lenkerschlag am Anschlag %.3f\n", d->steer); }
    } else if (d->kick < 0) {
        d->steer -= (lock + d->steer) * 0.8f;
        if (-(lock * 0.99f) > d->steer) { d->kick = 0; if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Lenkerschlag am Anschlag %.3f\n", d->steer); }
    } else {
    float step = 0.75f * lock;                                          /* 0x8c0f3d18.. */
    if (d->steer_want > d->steer_cmd) { d->steer_cmd += step; if (d->steer_cmd > d->steer_want) d->steer_cmd = d->steer_want; }
    else                              { d->steer_cmd -= step; if (d->steer_want > d->steer_cmd) d->steer_cmd = d->steer_want; }
    d->steer += 0.3f * (d->steer_cmd - d->steer);                       /* 0x8c0f3e4e */
    }
    d->steer = clampf(d->steer, -lock, lock);                           /* FUN_8c0f2778 */
    float maxroll = 0.5235988f * (1.0f - s3);                           /* Stapel 0x130 */
    d->roll += 0.2f * (d->steer * (maxroll / lock) - d->roll);          /* 0x8c0f7e8a */
    d->lean += 0.25f * (d->steer - d->lean);                            /* 0x8c0f72ac */
    return fabsf(d->steer / lock);                                      /* Stapel 0x154 */
}

/* Zweipunktmodell: Hinterrad im Ursprung, Kurs entlang +x, Vorderrad bei
 * (L, 0). Strecke s je Takt. Liefert die Kursaenderung. */
static float yaw_step(float s, float delta)
{
    const float L = BIKE_WHEELBASE;
    float fx = L + s * cosf(delta), fz = s * sinf(delta);   /* Vorderrad nach dem Takt */
    float phi = atan2f(fz, fx);                             /* Hinterrad zielt darauf */
    float rx = s * cosf(phi), rz = s * sinf(phi);
    return atan2f(fz - rz, fx - rx);
}

static void tick(BikeDrive *d, float ax0, float ax1, float ax2, float axs)
{
    float v = d->v;
    float thr = ax0, brk = ax1;                                         /* 0x8c0f312c/313a */
    float s140 = 1.0f - v / T_VMAX; if (s140 < 0.0f) s140 = 0.0f;       /* 0x8c0f38a8 */
    float g18 = t_drive1();
    float lean = steer_tick(d, axs, s140);

    /* Gas schwaecher in Schraeglage und beim Bremsen (0x8c0f3f34..0x8c0f3f7c) */
    thr *= 1.0f - (1.0f - s140) * lean * 0.3f;
    float sdc = (v - bike_kph() * 15.0f) / T_VMAX; if (sdc < 0.0f) sdc = 0.0f;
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
    spring(&d->rpm, &d->rpm_vel, idle, (1.0f - e) * trq * 12.0f * bike_dt(), 0.15f * bike_dt());
    spring(&d->rpm, &d->rpm_vel, eng, trq * e * 12.0f * bike_dt(), e * bike_dt());
    if (d->rpm > RPM_MAX) { d->rpm = RPM_MAX; d->limiter = 1; }
    else if (d->rpm < RPM_MIN) d->rpm = RPM_MIN;

    /* Schaltschwelle 0x8c0f44d4..0x8c0f45a0 */
    if (thr > d->shift) d->shift = thr;
    if (brk > d->shift) d->shift = brk;
    ramp(&d->shift, thr > brk ? thr : brk, bike_dt() / (HZ_HALF * 10.0f));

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
    float brake = brk * s140 * (t_brake() - t_brake() * 0.2f) * (0.75f + 0.5f * s28) * d->grip;   /* 0x8c0f499c */
    brake += 0.15f * (d->soft * s140 * (t_brake() - t_brake() * 0.2f));                          /* 0x8c0f49c6: Rollwiderstand */
    drive = drive * thr - (1.0f - ax0) * drive * 0.1f;
    {   /* (1377) 0x8c0f48e4..0x8c0f48ec -> 0x8c0f4a40: Hinterrad in der Luft
         * (satz+0x170) -> Stapel 0x17c (Antrieb) = 0x178 (Bremse) = 0.
         * (1380) an, seit die Federung die Ein-Takt-Huepfer beseitigt (C1: 1
         * Abhebung statt 20); HH_BIKE_AIR_DRIVE_ROM=0 = alt. */
        static int rom = -1;
        if (rom < 0) { const char *e = getenv("HH_BIKE_AIR_DRIVE_ROM"); rom = !(e && e[0] == '0'); }
        if (d->rear_air && rom) { drive = 0.0f; brake = 0.0f; }
    }
    float air = t_air() * v * v;
    float pitch = clampf(d->pitch, -0.25f, 0.25f);                      /* satz+0x110 ueber FUN_8c0f2748(-0,25, 0,25), 0x8c0f4a80 */
    float carry = 1.0f - pitch * 0.6366197f;
    float grade = g18 * T_GRADE * pitch * 3.819718f;

    /* Schlupf 0x8c0f4ab6..0x8c0f4d46 */
    float grip;
    if (d->slip > 0.05f) grip = v < 10.0f ? 100.0f + (g18 - 100.0f) * (v / 10.0f) : 0.6f * d->grip * g18;
    else grip = d->grip * g18;
    float net = drive - (air + grade) / carry + brake;
    float s248 = 0.0f;
    if (drive > 0.0f && net > grip && (v < 10.0f || d->slip > 0.0f)) {
        s248 = (30.0f - 0.8f * v) / 20.0f * (net - grip) / ((g18 - drive - grip) + net);
        s248 = clampf(s248, 0.0f, 1.0f);
        if (s248 < 0.05f) { s248 = 0.0f; d->slip = 0.0f; }
    }
    d->slip += (s248 > d->slip ? 0.2f : 0.4f) * (s248 - d->slip);
    if (d->slip < 0.01f) d->slip = 0.0f;

    /* (912) Fussstuetzen 0x8c0f4ecc..0x8c0f507c */
    {
        float aL = fabsf(d->lean / 0.6108652f);
        if (v < 4.0f) { d->foot_r += 0.15f * (1.0f - d->foot_r); d->foot_l += 0.15f * (1.0f - d->foot_l); }
        else if ((d->slip > 0.1f && (aL + 0.5f) * 32.0f > v && v * d->slip > bike_kph()) ||
                 (0.1f > d->slip && 8.0f > v)) {
            if (d->steer < 0.0f) { d->foot_r *= 0.85f; d->foot_l += 0.15f * (1.0f - d->foot_l); }
            else                 { d->foot_r += 0.15f * (1.0f - d->foot_r); d->foot_l *= 0.85f; }
        } else { d->foot_r *= 0.85f; d->foot_l *= 0.85f; }
    }
    /* (912) Vorbeugen satz+0x6c, 0x8c0f63c0..0x8c0f65ac */
    {
        float vv = v > T_VMAX ? T_VMAX : v;                             /* Stapel 0x164 */
        float s = (thr - brk) * (1.0f - d->clutch) * (1.0f - s248 * 1.428571f);
        s += clampf((v - 100.0f) / 50.0f, 0.0f, 1.0f) * (1.0f - s);
        s = 0.2f + 0.8f * clampf(s, 0.0f, 1.0f);
        float dv = vv - d->v_prev, a;
        if (dv >= 0.0f) { a = dv * 1.398742f; if (a > 1.0f) a = 1.0f; a *= (1.0f - s) * thr; }
        else            { a = dv * 1.398742f; if (a < -1.0f) a = -1.0f; a *= (1.0f - s) * brk; }
        s -= a * 0.2f;
        d->pose_fwd = clampf(d->pose_fwd + 0.05f * (s - d->pose_fwd), 0.0f, 1.0f);
        /* (1299) the skill-point award FUN_8c049978, 0x8c0f829e..0x8c0f836a:
         * above 150 km/h t = (vv - 150)/(vmax - 150), x = (1 + 4 t^4) / (Hz/2 * 3)
         * each tick (the fmuls square t twice: t^4, not the lifter's t^3) */
        if (vv > 150.0f && bike_score_rom()) {
            float t = (vv - 150.0f) / (T_VMAX - 150.0f);
            t = t * t; t = t * t;
            skillpoint_hud_award((1.0f + 4.0f * t) / (HZ_HALF * 3.0f));
        }
        {   /* (1379) Lastverlagerung 0x8c0f65b0..0x8c0f66b6 (vor 0x8c0f8378):
             * a = 2 (vv - satz+0x134); G_8c2e1538 = G_8c2e153c = 10 */
            float acc = (vv - d->v_prev) * 2.0f;
            if (!(0.0f > acc)) {
                d->load_f = d->load_f - (d->load_f + 0.3f * acc * 10.0f) * 0.1f;
                d->load_r = d->load_r + 0.1f * (acc * 10.0f * 1.5f - d->load_r);
            } else {
                d->load_f = d->load_f - (d->load_f + acc * 10.0f) * 0.1f;
                d->load_r = d->load_r + 0.1f * (acc * 10.0f * 0.3f - d->load_r);
            }
        }
        d->v_prev = vv;                                                 /* 0x8c0f8378 */
    }
    /* (912) Bodengewicht satz+0x144, 0x8c0f37c4..0x8c0f3836 */
    if (d->airborne) d->ground *= 0.9f;
    else d->ground += 0.2f * (1.0f - d->ground);
    drive *= 1.0f - s248 * 0.25f;                                       /* 0x8c0f4d5e */
    drive -= brake * (1.0f - d->slip * 1.3f);                           /* 0x8c0f4d82 */
    d->drive = drive;   /* (1376) Stapel 0x17c, letzter Schreiber 0x8c0f4d82 -> satz+0x138 (0x8c0f7a9c) */

    /* Rueckwaerts kriechen 0x8c0f4d94..0x8c0f4e78 */
    if (ax0 == 0.0f && ax1 == 0.0f) {
        if (ax2 != 0.0f) {
            if (!(v > 1.0f)) { if (d->creep > -3.0f) d->creep -= 0.25f; v = d->creep; }
        } else if (d->creep < 0.0f) { d->creep += 0.25f; v = d->creep; }
    } else d->creep = 0.0f;

    /* Tempo 0x8c0f7a74..0x8c0f7ac2 */
    /* Kurs aus den zwei Radpunkten, mit dem Tempo dieses Takts
     * (0x8c0f5d72: Strecke = satz+0x18 * 1544) */
    float dyaw = yaw_step(d->v / bike_kph(), d->steer);
    {   /* (1427) 0x8c0f5c92: Vorderrad in der Luft (satz+0x16c) -> der Zweig
         * 0x8c0f5e5c nimmt die Fahrtrichtung OHNE die Lenkdrehung
         * (FUN_8c09ad5c mit satz+0x24 nur im Bodenzweig, 0x8c0f5cc0): im
         * Wheelie lenkt das Motorrad nicht.  HH_BIKE_AIRSTEER_OLD=1 = alt. */
        static int aso = -1;
        if (aso < 0) { const char *e = getenv("HH_BIKE_AIRSTEER_OLD"); aso = (e && e[0] == '1'); }
        if (!aso && d->front_air) dyaw = 0.0f;
    }
    dyaw *= 1.0f + 1.5f * d->slip;                                      /* 0x8c0f8fb4 */
    d->yaw_acc += dyaw; d->yaw_tick = dyaw;

    v += (drive * carry - air - grade) / T_MASS * bike_dt();   /* 0x8c0f7a6c */
    if (v > T_VMAX) v = T_VMAX;
    if (v < 0.0f && d->creep == 0.0f) v = 0.0f;
    if (race_clock_held()) v = 0.0f;                           /* (2039) 0x8c0f7ace: satz+0x1b8 */
    d->v = v;
}

float bike_drive_frame(BikeDrive *d, float gas, float bremse, float rueck, float lenk, float dt)
{
    /* (1969) between two ticks the turn goes on: the frame gets the ticks'
     * turns plus the change of the part already shown */
    d->yaw_acc = bike_step_old() ? 0.0f : -d->yaw_tick * d->acc;
    d->acc += dt * HZ_HALF;
    if (d->acc > 4.0f) d->acc = 4.0f;
    while (d->acc >= 1.0f) { tick(d, gas, bremse, rueck, clampf(lenk, -1.0f, 1.0f)); d->acc -= 1.0f; }
    if (!bike_step_old()) d->yaw_acc += d->yaw_tick * d->acc;
    return d->yaw_acc;
}

int bike_drive_set_surface(BikeDrive *d, int surface)
{
    /* Bodenart 1..12: (Haftung +0x128, Rollwiderstand +0x12c, Klangflagge) */
    static const float k[12][3] = {
        { 1.0f, 0.0f, 1 }, { 1.0f, 0.0f, 1 }, { 0.5f, 0.5f, 0 }, { 0.5f, 1.0f, 0 },
        { 0.5f, 1.0f, 0 }, { 0.7f, 0.0f, 1 }, { 0.7f, 0.0f, 1 }, { 0.7f, 0.0f, 0 },
        { 0.7f, 0.0f, 1 }, { 0.2f, 0.2f, 0 }, { 0.4f, 0.3f, 0 }, { 0.2f, 0.0f, 0 },
    };
    if (surface < 1 || surface > 12) { d->grip = 1.0f; d->soft = 0.0f; return 0; }   /* 0x8c0f5bd2 */
    d->grip = k[surface - 1][0];
    d->soft = k[surface - 1][1];
    return (int)k[surface - 1][2];
}

float bike_drive_pose_L(const BikeDrive *d) { return d->lean / 0.6108652f; }

float bike_drive_pose_K(const BikeDrive *d)                             /* 0x8c0f3e84..0x8c0f3f12 */
{
    float k = d->v / (T_VMAX - bike_kph() * 40.0f); if (k > 1.0f) k = 1.0f;
    k *= d->lock > 0.0f ? fabsf(d->steer / d->lock) : 0.0f;
    return d->steer < 0.0f ? -k : k;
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
        if (t100 < 0.0f && d.v >= 100.0f) t100 = (i + 1) / HZ_HALF;
        if (i % 30 == 29 && i < 30 * 12)
            fprintf(stderr, "[bike_drive] t=%4.1f s  v=%6.1f km/h  Gang %d  U/min %5.0f  Kupplung %.2f  Schlupf %.2f\n",
                    (i + 1) / HZ_HALF, d.v, d.gear + 1, bike_drive_rpm_display(&d), d.clutch, d.slip);
    }
    float vtop = d.v;
    /* Wendekreis bei Vollausschlag je Tempo */
    static const float tv[] = { 10, 30, 60, 100, 150, 200, 270 };
    for (unsigned j = 0; j < sizeof tv / sizeof tv[0]; j++) {
        BikeDrive c; bike_drive_reset(&c); c.v = tv[j];
        for (int i = 0; i < 60; i++) steer_tick(&c, 1.0f, 1.0f - c.v / T_VMAX);
        float dy = yaw_step(c.v / bike_kph(), c.steer);
        fprintf(stderr, "[bike_drive] %3.0f km/h: Anschlag %.1f Grad, Lenkwinkel %.1f Grad, Rolle %.1f Grad, %.1f Grad/s, Radius %.0f cm\n",
                c.v, c.lock * 57.29578f, c.steer * 57.29578f, c.roll * 57.29578f, dy * HZ_HALF * 57.29578f, (c.v / bike_kph()) / (dy > 1e-6f ? dy : 1e-6f));
    }
    int stop = 0;
    for (; stop < 30 * 20 && d.v > 0.0f; stop++) tick(&d, 0.0f, 1.0f, 0.0f, 0.0f);
    fprintf(stderr, "[bike_drive] 0-100 in %.2f s, Endtempo nach 40 s %.1f km/h, Vollbremsung bis 0 in %.2f s\n",
            t100, vtop, stop / HZ_HALF);
    return 0;
}
