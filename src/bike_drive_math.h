/* bike_drive_math.h -- small pure helpers of the bike drivetrain, in a header
 * so recomp/bench can run them against the recompiled ROM (1212). */
#ifndef BIKE_DRIVE_MATH_H
#define BIKE_DRIVE_MATH_H
/* FUN_8c0f2748 (in place in the ROM): lower bound first, then upper -- with
 * lo > hi the upper wins, as on the DC (recomp/bench, 1212) */
static inline float clampf(float v, float lo, float hi) { if (lo > v) v = lo; if (v > hi) v = hi; return v; }

/* FUN_8c0f2860(val, vel, ziel, rate, k), dt = 1. */
static inline void spring(float *val, float *vel, float target, float rate, float k)
{
    k = clampf(k, 0.0f, 1.0f);
    if (target > *vel) { *vel += rate; if (*vel > target) *vel = target; }
    else               { *vel -= rate; if (target > *vel) *vel = target; }
    *val += k * (*vel - *val);
}

/* FUN_8c0f27f4(val, ziel, rate), dt = 1. */
static inline void ramp(float *val, float target, float rate)
{
    if (target > *val) { *val += rate; if (*val > target) *val = target; }
    else               { *val -= rate; if (target > *val) *val = target; }
}
/* FUN_8c0f2cb0: (Drehzahl, Moment) ab 0x8c151ef4, 5 Paare (0x8c151fc8). */
static const float k_torque[5][2] = { {100,20}, {3500,56}, {4500,72}, {8500,81}, {13000,55} };

static inline float bike_torque_curve(float rpm)
{
    for (int i = 0; i < 4; i++)
        if (!(rpm > k_torque[i + 1][0]))
            return k_torque[i][1] + (rpm - k_torque[i][0]) / (k_torque[i + 1][0] - k_torque[i][0])
                                    * (k_torque[i + 1][1] - k_torque[i][1]);
    return 0.0f;
}
#endif
