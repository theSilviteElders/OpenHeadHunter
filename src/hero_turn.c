/* hero_turn.c -- (718) the hero's body turn and his steer value.
 * See hero_turn.h for the ROM addresses and the decoded rules. */
#include "hero_crouch.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include "hero_turn.h"
#include "hero_input.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 0x8c107304 */
#define TURN_GAIN   0.16f
/* 0x8c107310: 15 degrees per 30-Hz frame */
#define TURN_CAP    0.2617994f
/* 0x8c107308: the lock-on multiplier */
#define LOCK_MUL    4.0f
/* 0x8c1073e8: 6 degrees -- the rate the steer value is measured against */
#define STEER_UNIT  0.10471976f
/* 0x8c1073f4 */
#define STEER_RATE  0.5f

static float s_target = 0.0f;
static int   s_have_target = 0;
static float s_steer = 0.0f;
static float s_lean, s_lean_mid;         /* ctx+0x90 and its middle value */
static float s_fwd_cap = 1.0f;

/* FUN_8c0fee98: fold an angle into [-pi, pi] */
static float wrap_pi(float a)
{
    while (a >  (float)M_PI) a -= 2.0f * (float)M_PI;
    while (a < -(float)M_PI) a += 2.0f * (float)M_PI;
    return a;
}

void hero_turn_reset(void)
{
    s_have_target = 0;
    s_steer = 0.0f; s_lean = s_lean_mid = 0.0f;
    s_fwd_cap = 1.0f;
}

float hero_turn_tick(float cur_yaw, int have_dir, float want_dir,
                     int locked, float lock_yaw, float run, float g)
{
    if (!s_have_target) { s_target = cur_yaw; s_have_target = 1; }
    if (g <= 0.0f) return cur_yaw;

    /* (1872) FUN_8c111428, called when ctx+0xfc passes 0.9 on its way up
     * (0x8c1067de..0x8c1067f2): with a target ctx+0x37c = 1, and until the rest
     * is under 0.1 he turns 0.32 of it a tick, at most 30 degrees, INSTEAD of
     * the turn below (0x8c106130..0x8c106224, skipped at 0x8c106ef2); the steer value goes 0.2 of the
     * way to that rest.  And from ctx+0xfc = 0.1 on the stick turns him no more
     * while the trigger is held (0x8c10711e..0x8c107136).
     * HH_AIM_TURN_OLD=1 = alt. */
    static int at_old = -1, fast = 0; static float prev_f = 0.0f;
    if (at_old < 0) { const char *e = getenv("HH_AIM_TURN_OLD"); at_old = e && e[0] == '1'; }
    float fc = hero_run_factor();
    if (!at_old) {
        if (!locked || fc < 0.9f) fast = 0;
        else if (prev_f < 0.9f) fast = 1;
        prev_f = fc;
        if (fast) {
            float e = wrap_pi(lock_yaw - cur_yaw), st = 0.32f * e * g, cap = 0.5235988f * g;
            if (st >  cap) st =  cap;
            if (st < -cap) st = -cap;
            if (fabsf(e) < 0.1f) fast = 0;
            cur_yaw = wrap_pi(cur_yaw + st);
            if (e >  1.0f) e =  1.0f;
            if (e < -1.0f) e = -1.0f;
            s_steer += 0.2f * g * (e - s_steer);
            if (fast) { s_target = lock_yaw; return cur_yaw; }
        }
        if (fc > 0.1f && hero_aim_trigger()) have_dir = 0;
    }

    /* 0x8c1070fe: the stick sets the target; released, it snaps to the
     * current yaw unless he is running, where the old one is kept. */
    if (have_dir)              s_target = want_dir;
    else if (at_old ? run <= 0.1f : !hero_aim_trigger()) s_target = cur_yaw;
    /* 0x8c10719c: a lock-on target wins over both */
    if (locked)                s_target = lock_yaw;

    float err = wrap_pi(s_target - cur_yaw);

    /* 0x8c1071e0: the forward cap -- 1 inside 90 degrees, falling to 0
     * at 180, so a reversal is a pivot on the spot and not a circle. */
    {
        float t = 1.0f - fabsf(err) / (float)M_PI;
        s_fwd_cap = (t > 0.5f) ? 1.0f : 2.0f * t;
        if (s_fwd_cap < 0.0f) s_fwd_cap = 0.0f;
    }

    /* 0x8c10728c: the step, capped at 15 degrees per 30-Hz frame */
    float step = TURN_GAIN * g * err;
    if (locked) step *= LOCK_MUL;
    if (hero_crouch_active()) step *= 0.5f;   /* (1006) 0x8c1072da: ctx+0x1fc */
    {
        float cap = TURN_CAP * g;
        if (step >  cap) step =  cap;
        if (step < -cap) step = -cap;
    }
    float yaw = wrap_pi(cur_yaw + step);

    /* 0x8c10732a: the steer value is what the turn ACHIEVED, measured
     * against 6 degrees a frame, low-passed with 0.5 * G. */
    {
        float d = wrap_pi(yaw - cur_yaw) / (STEER_UNIT * g);
        if (d >  1.0f) d =  1.0f;
        if (d < -1.0f) d = -1.0f;
        float k = STEER_RATE * g;
        if (k > 1.0f) k = 1.0f;
        s_steer += (d - s_steer) * k;
        if (fabsf(s_steer) < 0.001f) s_steer = 0.0f;   /* as ctx+0xe0 at 0x8c1045f4 */
    }

    {
        static int tr = -1;
        static int n = 0;
        if (tr < 0) tr = getenv("HH_HERO_TURN_TRACE") ? 1 : 0;
        if (tr && (n++ % 10) == 0 && (have_dir || fabsf(s_steer) > 0.0f))
            fprintf(stderr, "[hero_turn] yaw %6.1f target %6.1f err %6.1f step %5.1f "
                            "steer %+.2f fwd %.2f\n",
                    cur_yaw * 57.2958f, s_target * 57.2958f, err * 57.2958f,
                    step * 57.2958f, s_steer, s_fwd_cap);
    }
    return yaw;
}



float hero_turn_tank_tick(float cur_yaw, float side, float g)
{
    float t = fabsf(side), k = 0.6f * g;
    t = t < 0.1f ? 0.0f : (t - 0.1f) / 0.9f;
    if (t > 1.0f) t = 1.0f;
    t *= t;
    if (side < 0.0f) t = -t;                 /* right = the yaw RISES: his left is (cos y, -sin y), (1011) */
    if (k > 1.0f) k = 1.0f;
    s_steer += (t - s_steer) * k;
    if (fabsf(s_steer) < 0.001f) s_steer = 0.0f;
    float yaw = wrap_pi(cur_yaw + s_steer * (hero_crouch_active() ? 0.06981317f : STEER_UNIT) * g);
    s_target = yaw; s_have_target = 1; s_fwd_cap = 1.0f;
    return yaw;
}

int hero_turn_action_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_ROLL_TURN_OLD"); on = !(e && e[0] == '1'); }
    return on;
}

float hero_turn_action_tick(float cur_yaw, int locked, float lock_yaw, float g)
{
    if (locked) { s_target = lock_yaw; s_have_target = 1; }
    if (!s_have_target || g <= 0.0f) return cur_yaw;
    float d = remainderf(s_target - cur_yaw, 2.0f * (float)M_PI);
    float st = d * (0.32f * g > 1.0f ? 1.0f : 0.32f * g), cap = TURN_CAP * g;
    st = st > cap ? cap : st < -cap ? -cap : st;
    if (getenv("HH_HERO_TURN_TRACE") && fabsf(d) > 0.02f)
        fprintf(stderr, "[turn] Aktion: noch %.0f Grad, Schritt %.1f\n", d * 57.2958f, st * 57.2958f);
    s_steer += (0.0f - s_steer) * (STEER_RATE * g > 1.0f ? 1.0f : STEER_RATE * g);
    return remainderf(cur_yaw + st, 2.0f * (float)M_PI);
}

float hero_turn_lean_tick(float fwd, float run, float action, float g)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_LEAN"); on = !(e && e[0] == '0'); }
    if (!on) return 0.0f;
    float t = 0.0f;
    if (fwd > 0.7f) t = s_steer * 0.08726646f * (fwd - 0.7f) / 0.3f * (1.0f + 1.5f * run) * (1.0f - action);
    float d = t - s_lean_mid, cap = 0.01745329f * g, k = 0.4f * g;
    s_lean_mid = fabsf(d) > cap ? s_lean_mid + (d > 0.0f ? cap : -cap) : t;
    s_lean += (s_lean_mid - s_lean) * (k > 1.0f ? 1.0f : k);
    if (getenv("HH_HERO_LEAN_TRACE")) {
        static int n = 0;
        if (fabsf(s_lean) > 0.004f && (n++ % 6) == 0)
            fprintf(stderr, "[lean] Lenkung %+.2f vor %.2f rennen %.2f: %.1f Grad\n", s_steer, fwd, run, s_lean * 57.2958f);
    }
    return s_lean;
}

float hero_turn_steer(void)       { return s_steer; }
float hero_turn_forward_cap(void) { return s_fwd_cap; }
