/* bike.c -- see bike.h.  A stand-in, not a port. */
#include "bike_profile.h"
#include "rumble.h"
#include "bike.h"
#include "skidmark.h"
#include "game_mode.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "pause_menu.h"
#include "ui_text.h"
#include "kamui2.h"
#include "race_track.h"
#include "asw_loader.h"
#include "ahf_manager.h"
#include "race_gate.h"
#include "screen_fade.h"
#include "asb_level.h"
#include "positional_audio.h"
#include "aob_loader.h"
#include "camera_script.h"
#include "camera.h"
#include "bike_drive.h"
#include "hud_sprite.h"
#include "act_vehicle.h"
#include "hull_world.h"
#include "traffic.h"
#include "locale.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "hud_space.h"
#include "skillpoint_hud.h"

/* the objman slot behind a script handle */
static GameObject *bike_obj(int handle)
{
    ObjectManager *m = objman_get_global();
    return (m && handle >= 0 && handle < m->count) ? m->slots[handle] : NULL;
}

#define BK_MAX_SPEED   4200.0f   /* ~151 km/h */
#define BK_ACCEL       1600.0f   /* u/s^2 under throttle */
#define BK_BRAKE       3600.0f   /* u/s^2 under brake, then reverse to -800 */
#define BK_DRAG         350.0f   /* u/s^2 coasting */
#define BK_REVERSE     -800.0f
#define BK_YAW_RATE       1.7f   /* rad/s at full steer and speed */
#define BK_YAW_SPEED   1200.0f   /* speed at which the full yaw rate is reached */
#define BK_KMH_PER_UPS    0.036f /* 1 unit = 1 cm */

/* (731) Der Aufprall des DC, aus FUN_8c041a5c (der Bildaktualisierung des
 * Fahrzeugs, 0x8c041a5c..0x8c042294) gelesen. Er bemisst ihn nach dem
 * WINKEL, nicht nach der Geschwindigkeit allein:
 *
 *   0x8c041c08  a = acosf(|cos t|) / (pi/2)   -- 0 = frontal, 1 = streifend
 *               (`FUN_8c124210` = acosf, Teiler 1,5708 bei 0x8c041c88)
 *   0x8c041c2c  a < 0,7 (0x8c041c8c, also steiler als ~63 Grad) -> der harte
 *               Zweig; sonst 0x8c041e28, der streifende.
 *   0x8c041e8e  streifend: Daempfung = **0,95 + 0,5 * (a - 0,9)**
 *               (Literale 0x8c041f2c/f30/f34) -- bei a = 1 genau 1,0, bei
 *               a = 0,7 noch 0,85. Ein Schrammen kostet also zwischen
 *               nichts und 15 Prozent. Dieselbe Formel noch einmal bei
 *               0x8c042112.
 *   0x8c041c46  hart: sev = clamp01(0,7 * (dv - 10) / 190) (Literale
 *               0x8c041c90/c94/c8c), ueber 0,1 ein Klang; die Daempfung
 *               nimmt dort 0,5 / 0,85, und ab dv > 40 (0x8c041dfc) die
 *               Sturzbehandlung mit Ruettler `FUN_8c1154c0(9,5*x, 2)` und
 *               0,8.
 *   0x8c042236  alle Wege enden gleich: `speed *= faktor`, und derselbe
 *               Faktor skaliert 0x8c2e15f0 und 0x8c2e15f8.
 *
 * Der Port hatte stattdessen pauschal `speed *= 0,15` -- jedes Schrammen
 * beendete den Lauf. Gebaut sind jetzt die streifende Formel woertlich und
 * fuer den harten Zweig die 0,5; die Unterfaelle 0,85/0,8 und ihre
 * Schwellen sind benannt, aber nicht nachgebaut (der Port hat weder dv je
 * Teilschritt noch die zwei Nebengroessen). */
#define BK_HIT_GRAZE      0.7f    /* 0x8c041c8c */
#define BK_HIT_GRAZE_BASE 0.95f   /* 0x8c041f30 */
#define BK_HIT_GRAZE_SLOPE 0.5f   /* 0x8c041f34 */
#define BK_HIT_GRAZE_MID  0.9f    /* 0x8c041f2c */
#define BK_HIT_HARD       0.5f    /* 0x8c041d24 */

static struct {
    int   vehicle;               /* objman slot of the bike, -1 = none */
    int   hud;                   /* API[213] */
    float speed;                 /* signed, along the heading */
    float steer_vis;             /* smoothed steer for the pose */
    int   hooked;
    int   said;
} g = { -1, 0, 0.0f, 0.0f, 0, 0 };

/* (908) Die Laengsdynamik des DC (bike_drive.c); HH_BIKE_ROM=0 holt das
 * Arcade-Modell darunter zurueck (Kontrollarm). */
static BikeDrive g_drv;
static float g_rom_yaw;
/* (917) Fahrzeugziel 0x8c270d4c, Eingabesperre 0x8c151d18 und die zwei
 * Achsen, die FUN_8c0ca0d4 fortschreibt (0x8c23ecb0/b4 behalten ihren Wert,
 * wo der Ast sie nicht setzt). */
static struct { int lock, aim; float target[3]; float ax0, ax1; float still_t, still_at[3]; } g_veh;

void bike_vehicle_target(const float pos[3])
{
    g_veh.target[0] = pos[0]; g_veh.target[1] = pos[1]; g_veh.target[2] = pos[2];
    g_veh.ax0 = g_veh.ax1 = 0.0f;                            /* FUN_8c0ca04c: Achsen 0 */
    g_veh.lock = 1;                                          /* DAT_8c151d18 = 1 */
    g_veh.aim = 1;                                           /* Kurs aufs Ziel im naechsten Takt */
    g_veh.still_t = 0.0f; g_veh.still_at[0] = 1e30f;
    g_drv.v = 100.0f;                                        /* *0x8c2e1584 = 100 */
    g.speed = 100.0f / BK_KMH_PER_UPS;
    screen_fade_start(0, 10, 0);                             /* FUN_8c070114(0, 0, 10) */
    fprintf(stderr, "[bike] Fahrzeugziel (%.0f, %.0f, %.0f), Eingabe gesperrt\n", pos[0], pos[1], pos[2]);
}

void bike_input_unlock(void)
{
    if (g_veh.lock) fprintf(stderr, "[bike] Eingabesperre geloest (API[513])\n");
    g_veh.lock = 0;
}

int bike_input_locked(void) { return g_veh.lock; }

/* FUN_8c0ca0d4: je Bild statt des Pads, solange die Sperre steht. */
static void vehicle_autopilot(const GameObject *player, float *thr, float *brk, float *str)
{
    float dx = g_veh.target[0] - player->pos[0], dy = g_veh.target[1] - player->pos[1], dz = g_veh.target[2] - player->pos[2];
    float d = fabsf(sqrtf(dx * dx + dy * dy + dz * dz));     /* FUN_8c011526 */
    float v = g_drv.v;                                       /* *0x8c2e1584 */
    g_veh.ax0 = 1.0f;
    if (d > 15000.0f)     { g_veh.ax0 = 0.8f; g_veh.ax1 = 0.0f; }
    else if (d > 4000.0f) { if (v > 150.0f) g_veh.ax1 = 1.0f; g_veh.ax0 = 0.4f; }
    else if (d > 100.0f)  { g_veh.ax1 = 0.0f; if (v > 30.0f) g_veh.ax1 = 1.0f; g_veh.ax0 = 0.2f; }
    else                  { g_veh.ax0 = 0.0f; g_veh.ax1 = 0.6f; }
    *thr = g_veh.ax0; *brk = g_veh.ax1; *str = 0.0f;         /* der Lenkstick wird nicht gelesen */
}
static int   g_skid_flag, g_surface;   /* (916) Stapel 0x2c, 0x8c240300 */          /* (909) Kursaenderung des Bilds aus dem Zweipunktmodell */
static int bike_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_ROM"); on = !(e && e[0] == '0'); }
    return on;
}

/* (1297) the ROM's vehicle body against `_col` (FUN_8c044df4 ->
 * FUN_8c044854): the 9-point outline at y 50 (1290), the move split into
 * 10 sub-steps, each one cur + delta with the yaw interpolated, contacts
 * (actp_tree_contacts), filtered records and the resolver (act_vehicle.c,
 * bench t_vres equal); a rejected sub-step keeps the previous position.
 * HH_BIKE_COL_ROM=0 = the old ray + object.c's wall revert. */
static int bike_verdict_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_VERDICT_ROM"); on = !(e && e[0] == '0'); }
    return on;
}
int bike_col_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_COL_ROM"); on = !(e && e[0] == '0'); }
    return on;
}
/* (1298) FUN_8c041a5c's wall verdict, called by FUN_8c044854 after the
 * sub-steps when any had a contact, with dir = unit(final - intended) (XZ):
 *   dir . forward > 0                  -> no damping at all (0x8c041b8a)
 *   a = |asinf(perp(dir) . forward)| / (pi/2)   -- 0x8c124210 is __in_asins,
 *       NOT acos as (731) had it; perp(x, z) = (-z, x) (0x8c041bce)
 *   a < 0.7:  factor dv > 20 ? 0.5 : 0.85; dv > 40: speed = 0 (the push
 *             speed, 0 without one, 0x8c041de6) then 0.8, the crash rumble
 *             for (1 - a) dv / 274 > 0.1
 *   0.7..0.9: dv < 50 ? 0.95 + 0.5 (a - 0.9) : a - 0.4
 *   >= 0.9:   0.95 + 0.5 (a - 0.9)
 * dv in km/h (the push speed S[0x2c] is 0 here). Returns the factor. */
/* (1299) the skill-point penalty FUN_8c049a14 of both hard branches:
 *   a < 0.7,  dv > 50  (0x8c041cc8..0x8c041d08):
 *       x = 10 + 10 (1 - a)(dv - 50)/(vmax - 50)
 *   0.7..0.9, dv > 100 (0x8c042036..0x8c042074, only past the dv >= 50 split):
 *       x = 10 + 10 (1 - a)(dv - 100)/(vmax - 100)
 * vmax = G_8c2e1500 (274); dv is read BEFORE the stop zeroes the speed.
 * HH_BIKE_SCORE=0 is the control arm (also for the award in bike_drive.c). */
/* (1307) HH_BIKE_AIR_ROM=0: the rider's ground snap carries the bike (no jumps) */
int bike_air_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_AIR_ROM"); on = !(e && e[0] == '0'); }
    return on && bike_rom();
}

/* (1307) The bike's height, after the ROM's wheel velocity (satz+0x90, vy at
 * +0x94), with ONE contact point at the rider instead of two wheels:
 *   on the ground (0x8c0f6008..0x8c0f60bc): next = P + horizontal step;
 *     vy_ground = FUN_8c0f9058(next) - y;  vy = vy + (vy_ground - vy) / 3
 *   in the air (0x8c0f3594..0x8c0f3626): rise clamped to 20 degrees
 *     (asin(vy/|v|) > 0.349 -> vy = 0.3639702 * |v_h|), then vy -= G_8c2e1550
 *     = mass * 4.91 / 800 * 2 = 2.455 per tick
 *   y += vy; touching = the ground term within 0.1 (0x8c0f77ba) -> y = ground
 * at the rider's 30 ticks a second; step per tick = km/h / 1.08 (0x8c2e1544).
 * Not built: the per-wheel spring FUN_8c0f2de0 and the front/rear split. */
/* (1308) two wheels, each with its own height, vy and contact, like the
 * ROM's front (satz+0x84/+0x88, flag +0x16c, r 27.26, contact gap < 0.01,
 * 0x8c0f73d6) and rear (+0x90/+0x94, flag +0x170, r 30.65, gap < 0.1,
 * 0x8c0f77ba); the rider sits on the line between them and the pitch is
 * the line's angle -- the ROM builds the vehicle matrix from the two wheel
 * points (FUN_8c0f8d9c -> FUN_8c098b88).  Per wheel as in (1307). */
typedef struct { float off, r, tol, y, vy; int air; float k;   /* k = satz+0x64 / +0x68 (1379) */
                 float y0, k0, ry, rk; } BkWheel;                /* (1969) a tick ago; as drawn between two ticks */
/* (1379) the suspension, FUN_8c0f2ff4 read raw (todo (1309)/(1375)/(1378)/(1379)):
 *   h = y axis of the Handle node (bone 1, FUN_8c0f9588 mode 1, 0x8c0f66c6),
 *   u = the bike's up axis; front divisor Sf = h.y, rear Sr = (2(h.u)u - h).y;
 *   spring factors Sf' = -h.y (S[0x104]), Sr' = -(2(h.u)u - h).y (S[0xf8]); FUN_8c0a7a48 = negate
 *   per wheel: gap = ground - y;  travel = k (1 + S154) L  (L 38.72 / 39.02)
 *     need = Sdiv < -0.001 ? gap / Sdiv : 1000;  k *= 0.5
 *     contact = gap >= tol (0.01 / 0.1) || travel > need  -> y += gap
 *     s = clamp(load + 10 S' (vy - vy_old + gap + 2 G_8c2e1520), 0, 100) / 100
 *     k += 0.7 (s - k) when s > k;  G_8c2e1520 = 2.455/30 * 200/10
 *   load = BikeDrive.load_f / load_r (satz+0x13c / +0x140).
 * S154 = |steer / lock| (1390; the satz+0xc4 mix towards the lean never acts).
 * HH_BIKE_SUSP=0 = the old contact (within tol above the ground). (1380) */
/* (1387) HH_BIKE_SUSP_VIS=0: fender, rear flap and rear sparks stay off */
static int bike_susp_vis(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_SUSP_VIS"); on = !(e && e[0] == '0'); }
    return on;
}
static int bike_susp_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_SUSP"); on = !(e && e[0] == '0'); }
    return on;
}
static int g_susp_have;
static float g_susp_div[2], g_susp_fac[2];
static void bike_susp_axes(void)
{
    g_susp_have = 0;
    const GameObject *bo = bike_obj(g.vehicle);
    const AOBModel *m = bo ? bo->aob_model : NULL;
    int ni = m ? aob_anim_node_for_slot(m, 1) : -1;
    if (ni < 0 || ni >= m->node_count) return;
    const float *M = m->nodes[ni].world_matrix;
    float h[3] = { M[4], M[5], M[6] };                         /* (0,1,0) x M, row-vector */
    float u[3] = { 0.0f, 1.0f, 0.0f };
    if (bo->flags & OBJ_FLAG_USE_WORLD_MATRIX) { u[0] = bo->world_matrix[4]; u[1] = bo->world_matrix[5]; u[2] = bo->world_matrix[6]; }
    float ul = sqrtf(u[0]*u[0] + u[1]*u[1] + u[2]*u[2]); if (ul > 0) { u[0] /= ul; u[1] /= ul; u[2] /= ul; }
    float hl = sqrtf(h[0]*h[0] + h[1]*h[1] + h[2]*h[2]);
    if (!(hl > 0.0f)) return;
    float hu = h[0]*u[0] + h[1]*u[1] + h[2]*u[2];
    g_susp_div[0] = h[1];
    g_susp_div[1] = 2.0f * hu * u[1] - h[1];
    /* 0x8c0f6318: FUN_8c0a7a48 NEGATES (fneg x3), it does not normalise --
     * S[0x100] = -h, S[0xf4] = 2((-h).u)u - (-h) */
    g_susp_fac[0] = -h[1];
    g_susp_fac[1] = -(2.0f * hu * u[1] - h[1]);
    g_susp_have = 1;
    {   static int said = 0;
        if (!said && getenv("HH_BIKE_SUSP_TRACE")) { said = 1;
            fprintf(stderr, "[susp] Lenkachse h (%.3f %.3f %.3f) |h| %.3f, hoch u (%.3f %.3f %.3f): Teiler vorn %.3f hinten %.3f, Faktor %.3f / %.3f\n",
                    h[0], h[1], h[2], hl, u[0], u[1], u[2], g_susp_div[0], g_susp_div[1], g_susp_fac[0], g_susp_fac[1]); }
    }
}
/* (1376) the wheelie, FUN_8c0f2ff4 read raw (todo (1375)/(1376)):
 *   FUN_8c0f2de0(satz, x, *o): s = x * G_8c151fcc (1.3) / G_8c2e1518;
 *     s <= 0 -> o = 0, 0; o = clamp(pitch / 1.2217305, 0, 1) (pitch > 0);
 *     s > 1 -> s += o (1 - s);  return s * G_8c2e1550
 *   front in the air, rear down (0x8c0f365c..0x8c0f36a0), after gravity:
 *     vy += lift(satz+0x138 = last tick's drive); vy += (rear vy - vy) * o
 *   front down (0x8c0f74f8..0x8c0f7576), after the ground follow:
 *     net = lift(drive) - G - 10 slip - (vy - vy_old); net >= 0.0001 -> air
 * VORERST AUS (todo (1376)): HH_BIKE_WHEELIE=1 schaltet ihn ein -- der
 * Port-Wheelie dauert 2 s bis 114 km/h, das Original 0,5 s bis 51 km/h.
 * PORT-REGEL: sitzt das als Luft markierte Vorderrad auf, behaelt es keine
 * Fallgeschwindigkeit durch den Boden (vy = tatsaechlicher Weg); im ROM
 * haelt der Kugelzug FUN_8c0f939c das Rad, den der Port nicht hat. */
static int bike_wheelie_rom(void)
{
    static int on = -1;
    /* (1427) jetzt Vorgabe (Nutzer: der Wheelie fehlt); HH_BIKE_WHEELIE=0 = aus.
     * Bekannt: im Port ein Wheelie von ~3 s beim Anfahren, im Original
     * 0,3..1,4 s, meist 60..110 km/h -- Laenge weiter offen (1376)/(1381). */
    if (on < 0) { const char *e = getenv("HH_BIKE_WHEELIE"); on = !(e && e[0] == '0'); }
    return on;
}
static float bike_lift(float x, float pitch, float *o)
{
    float s = x * 1.3f / bike_drive_t_drive1();
    if (!(s > 0.0f)) { *o = 0.0f; return 0.0f; }
    float f = pitch > 0.0f ? pitch / 1.2217305f : 0.0f;
    if (f > 1.0f) f = 1.0f;
    *o = f;
    if (s > 1.0f) s = s + f * (1.0f - s);
    return s * 2.455f;
}
static BkWheel g_wh[2] = { { 75.5f, 27.26f, 0.01f, 0, 0, 0, 0 }, { -74.0f, 30.65f, 0.1f, 0, 0, 0, 0 } };
static float g_vacc;
static float g_drive_prev;   /* (1376) satz+0x138 */
static int   g_air, g_wh_init;
/* (1805) The bike's rescue, FUN_8c0f2e90 from the end of FUN_8c0f2ff4
 * (0x8c0f8dfc..): when _DAT_8c2e1a04 is set (a wheel's ground probe
 * FUN_8c0f9058 answered -9999999, nothing under it) or a wheel's air flag
 * flipped more than 9 times with less than 20 ticks between flips
 * (DAT_8c152030 front +0x16c/+0x174, DAT_8c152038 rear +0x170/+0x178,
 * 0x8c0f62a0..), all while satz+0x18 <= 4 km/h (faster zeroes the counters,
 * 0x8c0f62c8), the bike goes to the NEAREST road point (3D squared distance,
 * FUN_8c01155a, over every ROAS point of 0x8c270d3c), y = ground there
 * (FUN_8c077d9c), air flags 0, speed 0, wheel motion 0 (FUN_8c0a78d4 on
 * satz+0x84/+0x90), the heading stays.  The ROM also copies the bike's
 * matrix into the camera (0x8c148cf8); the port's chase camera follows by
 * itself.  Two more counters (DAT_8c15201c/152028, > 59 toggles of
 * 0x8c152014/..) are not read through and not built.
 * HH_BIKE_RESCUE_OLD=1 = none, HH_BIKE_RESCUE_AT=<tick> forces one. */
static int g_rs_cnt[2], g_rs_hold[2], g_rs_state[2];   /* (1805) DAT_8c15201c/018/014, 152028/024/020 */
static int bike_rescue_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_BIKE_RESCUE_OLD"); o = (e && e[0] == '1'); }
    return o;
}
static void bike_rescue(GameObject *player, const char *why)
{
    float best = 1e9f, p[3] = { 0, 0, 0 }; int have = 0;
    for (int r = 0; r < g_roas.node_count; r++) {
        const RoasNode *n = &g_roas.nodes[r];
        for (int i = 0; i < n->point_count; i++) {
            const float *q = &n->points[i * 3];
            float dx = player->pos[0] - q[0], dy = player->pos[1] - q[1], dz = player->pos[2] - q[2];
            float d = dx * dx + dy * dy + dz * dz;
            if (best > d) { best = d; p[0] = q[0]; p[1] = q[1]; p[2] = q[2]; have = 1; }
        }
    }
    if (!have) return;                                       /* 0x8c0f2f34: no roads, nothing */
    float gy; int surf = 0;
    if (asw_ground_probe(p[0], p[1], p[2], &gy, &surf)) p[1] = gy;
    fprintf(stderr, "[bike] rescue (%s): from (%.0f, %.0f, %.0f) to road point (%.0f, %.0f, %.0f) (FUN_8c0f2e90)\n",
            why, player->pos[0], player->pos[1], player->pos[2], p[0], p[1], p[2]);
    obj_set_pos(player, p[0], p[1], p[2]);
    for (int w = 0; w < 2; w++) { g_wh[w].y = g_wh[w].y0 = g_wh[w].ry = p[1]; g_wh[w].vy = 0.0f; g_wh[w].air = 0; }
    g_drv.front_air = g_drv.rear_air = 0;
    g_drv.v = 0.0f; g.speed = 0.0f;
}

/* (1933) FUN_8c0f939c: the ground's bends between the wheel's place and the next
 * (bprof_bends).  The port had none of it: kerbs cost no speed, sharp crests did
 * not lift a wheel.  HH_BIKE_BEND_OLD=1 = alt. */
static int bike_bends(const float A[3], const float B[3], float r, int w)
{
    static int old = -1, tr = 0;
    if (old < 0) { const char *e = getenv("HH_BIKE_BEND_OLD"); old = e && e[0] == '1'; tr = getenv("HH_BIKE_BEND_TRACE") != NULL; }
    if (old) return 0;
    float s[64], y[64]; int air = 0, n = asw_ground_profile(A, B, s, y, 64);
    float v = bprof_bends(n, s, y, r, g_drv.v, 274.0f, &air);
    if (tr && (air || fabsf(v) < 0.98f * fabsf(g_drv.v)))
        fprintf(stderr, "[knick] Rad %d: %.0f -> %.0f km/h%s (%.0f, %.0f, %.0f)\n", w, g_drv.v, v, air ? ", hebt ab" : "", B[0], B[1], B[2]);
    if (tr && (air || fabsf(v) < 0.98f * fabsf(g_drv.v))) {
        fprintf(stderr, "[knick]   von (%.1f, %.1f, %.1f):", A[0], A[1], A[2]);
        for (int i = 0; i < n; i++) fprintf(stderr, " %.1f/%.1f", s[i], y[i]);
        fprintf(stderr, "\n");
    }
    if (v != g_drv.v) { g_drv.v = v; g.speed = v / BK_KMH_PER_UPS; }
    return air;
}

int bike_step_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_BIKE_STEP_OLD"); o = e && e[0] == '1'; }
    return o;
}

static void bike_vertical(GameObject *player, float dt)
{
    float fx, fz; obj_forward_from_yaw(player->rot[1], &fx, &fz);
    float ax[3] = { fx, 0.0f, fz };
    const float t_rear = 74.0f / BIKE_WHEELBASE;              /* the rider between the wheels */
    if (!g_wh_init) {                                         /* first tick: both wheels at the rider */
        for (int w = 0; w < 2; w++) { g_wh[w].y = g_wh[w].y0 = g_wh[w].ry = player->pos[1]; g_wh[w].vy = 0.0f; g_wh[w].air = 1; }
        g_wh_init = 1;
    }
    /* a placement moved the rider: carry the wheels along */
    float ycur = g_wh[1].ry + (g_wh[0].ry - g_wh[1].ry) * t_rear;
    if (fabsf(ycur - player->pos[1]) > 0.5f) {
        float d = player->pos[1] - ycur;
        for (int w = 0; w < 2; w++) { g_wh[w].y += d; g_wh[w].y0 += d; g_wh[w].ry += d; }
        g_wh[0].vy = g_wh[1].vy = 0.0f; g_wh[0].air = g_wh[1].air = 1;
    }
    g_vacc += dt * bike_tick_hz();
    if (g_vacc > 4.0f) g_vacc = 4.0f;
    int was_air = g_air;
    while (g_vacc >= 1.0f) {
        g_vacc -= 1.0f;
        /* (1969) the tick lies g_vacc ticks BEFORE this frame: at 25 ticks and
         * 30 frames a second the wheels otherwise met the road at uneven steps
         * and the bike hopped.  HH_BIKE_STEP_OLD=1 = alt. */
        const float back = bike_step_old() ? 0.0f : g.speed * g_vacc / bike_tick_hz();
        for (int w = 0; w < 2; w++) { g_wh[w].y0 = g_wh[w].y; g_wh[w].k0 = g_wh[w].k; }
        float vh = g_drv.v / bike_kph();                                   /* units per tick */
        const int wheelie = bike_wheelie_rom();
        int susp = bike_susp_rom();
        if (susp) { bike_susp_axes(); susp = g_susp_have; }
        const float rear_vy_old = g_wh[1].vy;                         /* satz+0x94 */
        int no_ground = 0;                                            /* (1805) _DAT_8c2e1a04 = 0 */
        int air_was[2] = { g_wh[0].air, g_wh[1].air };                /* satz+0x174 / +0x178 */
        {   /* (1629) HH_GROUND_PROFILE="x:z0:z1:schritt:y" -- Bodenhoehe je Radkugel entlang z */
            static int done = 0; const char *gp = getenv("HH_GROUND_PROFILE"); float gx, z0, z1, st, gy;
            if (gp && !done && sscanf(gp, "%f:%f:%f:%f:%f", &gx, &z0, &z1, &st, &gy) == 5 && st != 0.0f) { done = 1;
                for (float z = z0; (st > 0 ? z <= z1 : z >= z1); z += st) {
                    int sf = -1; float P[3] = { gx, gy, z }; float g27 = asw_wheel_ground(ax, P, 27.26f, &sf);
                    float g0 = asw_wheel_ground(ax, P, 1.0f, NULL);
                    fprintf(stderr, "[boden] z %.0f  Rad27 %.2f  r1 %.2f  Flaeche %d\n", z, g27, g0, sf); }
                const char *gq = getenv("HH_GROUND_PROFILE_X");   /* "z:x0:x1:schritt:y" */
                if (gq && sscanf(gq, "%f:%f:%f:%f:%f", &gx, &z0, &z1, &st, &gy) == 5)
                    for (float x = z0; x <= z1; x += st) { float P[3] = { x, gy, gx }; int sf = -1; float P2[3] = { x, gy - 20.0f, gx };
                        fprintf(stderr, "[bodenx] x %.0f  r1 %.2f  r1(y-20) %.2f\n", x, asw_wheel_ground(ax, P, 1.0f, &sf), asw_wheel_ground(ax, P2, 1.0f, NULL)); } } }
        for (int w = 0; w < 2; w++) {
            BkWheel *k = &g_wh[w];
            float px = player->pos[0] + fx * (k->off - back), pz = player->pos[2] + fz * (k->off - back);
            float vy_old = k->vy;
            if (!k->air) {
                /* (1426) ROM 0x8c0f5dae..0x8c0f5e0e: Sollhoehe = Boden bei
                 * Radlage + Geschwindigkeit, ab der Lage VOR der Bewegung.  Der
                 * Port hat den Takt schon gefahren (px ist die neue Lage): der
                 * alte Vorausblick +vh sah ZWEI Takte voraus -- bergauf zu hoch
                 * (Rad "in der Luft", Huepfen), bergab zu tief (nie Luft).
                 * HH_BIKE_LOOKAHEAD_OLD=1 = alt. */
                static int la_old = -1;
                if (la_old < 0) { const char *e = getenv("HH_BIKE_LOOKAHEAD_OLD"); la_old = (e && e[0] == '1'); }
                float la = la_old ? vh : 0.0f;
                float nx[3] = { px + fx * la, k->y, pz + fz * la };
                float gn = asw_wheel_ground(ax, nx, k->r, NULL);
                if (gn > -1000000.0f) k->vy += ((gn - k->y) - k->vy) / 3.0f;
            } else {
                if (g_drv.v > bike_kph() * 0.01f && k->vy > 0.3639702f * vh) k->vy = 0.3639702f * vh;
                k->vy -= 2.455f;
                if (w == 0 && wheelie && !g_wh[1].air) {                  /* 0x8c0f365c: rear down */
                    float o, a = bike_lift(g_drive_prev, g_drv.pitch, &o);
                    k->vy += a;
                    k->vy += (rear_vy_old - k->vy) * o;
                }
            }
            float ny = k->y + k->vy;
            float P[3] = { px, ny, pz };
            int crest = 0;
            {   /* (1933) from where the wheel stood a tick ago */
                static float was[2][3]; static const GameObject *who[2]; static unsigned fr[2];
                unsigned now = (unsigned)kmyGetFrameCount();
                float mx = px - was[w][0], mz = pz - was[w][2], m = sqrtf(mx * mx + mz * mz);
                if (who[w] == player && now - fr[w] < 8 && m > 0.01f && m < 400.0f) {
                    float A[3] = { was[w][0], k->y, was[w][2] };
                    crest = bike_bends(A, P, k->r, w);
                }
                who[w] = player; fr[w] = now; was[w][0] = px; was[w][2] = pz;
            }
            float g = asw_wheel_ground(ax, P, k->r, NULL);
            if (g <= -1000000.0f && asw_gbsp_loaded()) no_ground = 1;   /* (1805) _DAT_8c2e1a04 */
            if (getenv("HH_BIKE_RESCUE_TRACE")) { static int n = 0; if ((n++ % 120) == 0)
                fprintf(stderr, "[rescue] wheel %d ground %.0f at (%.0f, %.0f, %.0f) gbsp %d\n", w, g, px, ny, pz, asw_gbsp_loaded()); }
            int touch = g > -1000000.0f && !(ny > g + k->tol);
            if (susp && g > -1000000.0f) {                            /* (1379) */
                float gap = g - ny;
                {   /* (1805) 0x8c0f73d6 (front) / rear: flips of "gap >= tol",
                     * each within 3 ticks of the last, counted; > 59 -> rescue */
                    int c = gap >= k->tol;
                    if (g_rs_hold[w]) g_rs_hold[w]--;
                    if (c != g_rs_state[w]) { g_rs_hold[w] = 3; g_rs_state[w] = c; g_rs_cnt[w]++; }
                    else if (!g_rs_hold[w]) g_rs_cnt[w] = 0;
                }
                float lock = g_drv.lock > 0.0f ? g_drv.lock : 1.0f;
                /* (1390) S[0x154] = |satz+0x24 / lock| (0x8c0f3e60..0x8c0f3e72), the
                 * STEER, then += (|satz+0x2c / lock| - S154) * satz+0xc4 (0x8c0f6780).
                 * satz+0xc4 starts at 0 (0x8c0f97d6/0x8c0fac64), only the dead drift
                 * branch (923) raises it, else *= 0.8: it stays 0, the mix never acts.
                 * HH_BIKE_S154_LEAN=1 = alt (the lean). */
                static int s154_lean = -1;
                if (s154_lean < 0) { const char *e = getenv("HH_BIKE_S154_LEAN"); s154_lean = (e && e[0] == '1'); }
                float s154 = fabsf((s154_lean ? g_drv.lean : g_drv.steer) / lock);
                float travel = k->k * (1.0f + s154) * (w == 0 ? 38.72f : 39.02f);
                float need = g_susp_div[w] < -0.001f ? gap / g_susp_div[w] : 1000.0f;
                k->k *= 0.5f;
                touch = (gap >= k->tol) || (travel > need);
                if (touch) {
                    float load = w == 0 ? g_drv.load_f : g_drv.load_r;
                    float sp = load + 10.0f * g_susp_fac[w] * ((k->vy - vy_old) + gap + 2.0f * 1.6366667f * bike_dt());   /* (1968) G_8c2e1520 = 2.455 / (Hz/2) * 20: 1.964 at 50 Hz */
                    if (sp < 0.0f) sp = 0.0f;
                    if (sp > 100.0f) sp = 100.0f;
                    sp /= 100.0f;
                    if (sp > k->k) k->k += 0.7f * (sp - k->k);
                }
            }
            if (crest) touch = 0;                                     /* 0x8c0f7714: "air" */
            if (touch) {
                ny = g; k->air = 0;
                if (w == 0 && wheelie) {                                   /* 0x8c0f74f8: lift-off */
                    float o, a = bike_lift(g_drv.drive, g_drv.pitch, &o);
                    float net = a - 2.455f - 10.0f * g_drv.slip - (k->vy - vy_old);
                    if (net >= 0.0001f) { k->air = 1; if (ny - k->y > k->vy) k->vy = ny - k->y; }
                }
            }
            else k->air = 1;
            k->y = ny;
        }
        g_drive_prev = g_drv.drive;                                   /* 0x8c0f7a9c */
        g_drv.rear_air = g_wh[1].air;                                 /* (1377) satz+0x170 */
        g_drv.front_air = g_wh[0].air;                                /* (1427) satz+0x16c */
        if (!bike_rescue_old()) {   /* (1805) the rescue's counters, once a tick */
            static int win[2], cnt[2]; static long tick = 0; static int force = -2;
            tick++;
            if (force == -2) { const char *e = getenv("HH_BIKE_RESCUE_AT"); force = e ? atoi(e) : -1; }
            for (int w = 0; w < 2; w++) {
                if (win[w]) win[w]--;
                if (g_wh[w].air == air_was[w]) { if (!win[w]) cnt[w] = 0; }
                else { win[w] = 20; cnt[w]++; }
            }
            /* PORT RULE (2039): on the grid with the throttle open the port's front
             * wheel flutters at speed 0; no rescue while the start hold stands */
            if (g_drv.v > 4.0f || race_clock_held()) cnt[0] = cnt[1] = g_rs_cnt[0] = g_rs_cnt[1] = 0;   /* 0x8c0f62c8 */
            const char *why = no_ground ? "no ground under a wheel" : cnt[0] > 9 ? "front wheel jitter"
                            : cnt[1] > 9 ? "rear wheel jitter" : g_rs_cnt[0] > 59 ? "front contact flicker"
                            : g_rs_cnt[1] > 59 ? "rear contact flicker" : (tick == force ? "forced (HH_BIKE_RESCUE_AT)" : NULL);
            if (why) {
                cnt[0] = cnt[1] = win[0] = win[1] = 0;
                g_rs_cnt[0] = g_rs_cnt[1] = g_rs_hold[0] = g_rs_hold[1] = 0;
                bike_rescue(player, why);
                break;
            }
        }
        /* (1387) "PS sparks rear" (satz+0x1e8 = FUN_8c0ca314(model, "PS sparks
         * rear"), 0x8c0f9ba2; the file names it "PS sparks Rear", the lookup
         * ignores case): FUN_8c0cace2 every tick the rear flap's angle term
         * S[0x158] = -0.13963 + 0.31416 * satz+0x68 (0x8c0f7bb0..0x8c0f7bc0)
         * exceeds 0.115 (0x8c0f5c62..0x8c0f5c84) -- a rear spring above 0.810,
         * a hard landing.  A running emitter is not restarted. */
        if (susp && bike_susp_vis()) {
            float s158 = -0.13962634f + 0.31415927f * g_wh[1].k;
            if (s158 > 0.115f) {
                int r = asb_emitter_start_named(bike_vehicle_handle(), "PS sparks rear");
                if (r == 1 && getenv("HH_BIKE_SUSP_TRACE"))
                    fprintf(stderr, "[susp] Funken hinten: k hinten %.3f (Schwelle 0,810)\n", g_wh[1].k);
            }
        }
        {   /* HH_BIKE_WHEELIE_TRACE=1: every tick with the front up, and each change */
            static int tr = -1, last = 0; static long tk = 0; tk++;
            if (tr < 0) { const char *e = getenv("HH_BIKE_WHEELIE_TRACE"); tr = (e && e[0] == '1'); }
            if (tr && (g_wh[0].air || last) && !g_wh[1].air) {
                float o, a = bike_lift(g_drv.drive, g_drv.pitch, &o);
                fprintf(stderr, "[wheelie] Takt %ld vorn %d hinten %d: %.0f km/h Gang %d Antrieb %.1f Auftrieb %.2f o %.2f Schlupf %.2f vy vorn %.2f hinten %.2f Nick %.1f\n",
                        tk, g_wh[0].air, g_wh[1].air, g_drv.v, g_drv.gear + 1, g_drv.drive, a, o, g_drv.slip,
                        g_wh[0].vy, g_wh[1].vy, atan2f(g_wh[0].y - g_wh[1].y, BIKE_WHEELBASE) * 57.29578f);
            }
            last = g_wh[0].air && !g_wh[1].air;
        }
    }
    g_air = g_wh[0].air && g_wh[1].air;
    for (int w = 0; w < 2; w++) {                                 /* (1969) */
        BkWheel *k = &g_wh[w]; const float f = bike_step_old() ? 0.0f : g_vacc;
        k->ry = k->y + (k->y - k->y0) * f;
        k->rk = bike_step_old() ? k->k : k->k0 + (k->k - k->k0) * f;
    }
    {   /* (1431) HH_BIKE_REC=<datei>: dieselben Spalten wie der Flycast-Rekorder
         * .claude/work/flycast_walk/bikerec_voll.py, je Bild */
        static FILE *rf = NULL; static int init = 0; static double t = 0.0;
        if (!init) { init = 1; const char *e = getenv("HH_BIKE_REC"); if (e && e[0]) { rf = fopen(e, "w");
            if (rf) fprintf(rf, "t kmh rpm gang kuppl schlupf antrieb nick luft_v luft_h vy_v vy_h lenk neig rolle vor | x y z\n"); } }
        t += dt;
        if (rf) fprintf(rf, "%.3f %.4f %.4f %d %.4f %.4f %.4f %.4f %d %d %.4f %.4f %.4f %.4f %.4f %.4f | %.0f %.0f %.0f\n",
                        t, g_drv.v, g_drv.rpm, g_drv.gear, g_drv.clutch, g_drv.slip, g_drv.drive, g_drv.pitch,
                        g_wh[0].air, g_wh[1].air, g_wh[0].vy, g_wh[1].vy, g_drv.steer, g_drv.lean, g_drv.roll, g_drv.pose_fwd,
                        player->pos[0], player->pos[1], player->pos[2]);
    }
    {   static int tr = -1, n = 0;   /* HH_BIKE_SUSP_TRACE=1: the springs once a second */
        if (tr < 0) tr = getenv("HH_BIKE_SUSP_TRACE") ? 1 : 0;
        if (tr && (n++ % 60) == 0)
            fprintf(stderr, "[susp] k vorn %.3f hinten %.3f, Luft %d/%d, Last %.1f/%.1f, %.0f km/h\n",
                    g_wh[0].k, g_wh[1].k, g_wh[0].air, g_wh[1].air, g_drv.load_f, g_drv.load_r, g_drv.v);
    }
    player->pos[1] = g_wh[1].ry + (g_wh[0].ry - g_wh[1].ry) * t_rear;
    float vy = g_wh[1].vy + (g_wh[0].vy - g_wh[1].vy) * t_rear;
    player->phys_vel_y = g_air ? -vy * bike_tick_hz() : 0.0f;
    if (getenv("HH_BIKE_AIR_TRACE") && (g_air || was_air))
        fprintf(stderr, "[bike] Luft %d (vorn %d hinten %d): y %.1f vy %.2f/Takt Nick %.1f %s\n", g_air, g_wh[0].air, g_wh[1].air,
                player->pos[1], vy, atan2f(g_wh[0].y - g_wh[1].y, BIKE_WHEELBASE) * 57.29578f,
                (!g_air && was_air) ? "(gelandet)" : (g_air && !was_air) ? "(abgehoben)" : "");
}

/* (1308) the wheels' own pitch while the air model runs */
int bike_axles(const GameObject *obj, float kf, float kr, float *yf, float *df, float *yr, float *dr);   /* object.c */
int bike_model_susp(const GameObject *obj, float *kf, float *kr);
static int bike_wheel_pitch(float *p)
{
    if (!bike_air_rom() || !g_wh_init) return 0;
    *p = atan2f(g_wh[0].ry - g_wh[1].ry, BIKE_WHEELBASE);
    return 1;
}

/* (1306) HH_BIKE_WHEEL_ROM=0: the old point probe under each wheel */
static int bike_wheel_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_WHEEL_ROM"); on = !(e && e[0] == '0'); }
    return on;
}

/* (1303) HH_BIKE_LAND_ROM=0: the old landing sound (fall > 250, gain 1) */
static int land_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_LAND_ROM"); on = !(e && e[0] == '0'); }
    return on;
}

/* (1300) HH_BIKE_KICK=0: no handlebar kick and no sparks */
static int bike_kick_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_KICK"); on = !(e && e[0] == '0'); }
    return on;
}

int bike_score_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_SCORE"); on = !(e && e[0] == '0'); }
    return on;
}

static void bike_impact_penalty(float a, float dv)
{
    if (!bike_score_rom()) return;
    float x;
    if (a < 0.7f) { if (!(dv > 50.0f)) return; x = 10.0f + 10.0f * ((1.0f - a) * ((dv - 50.0f) / (274.0f - 50.0f))); }
    else if (a < 0.9f) { if (!(dv > 100.0f)) return; x = 10.0f + 10.0f * ((1.0f - a) * ((dv - 100.0f) / (274.0f - 100.0f))); }
    else return;
    float before = skillpoint_hud_value();
    skillpoint_hud_penalty(x);
    if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Punkteabzug x %.2f: %.1f -> %.1f\n", x, before, skillpoint_hud_value());
}

/* (1300) the sounds of the verdict.
 *   crash (slot 12 on satz+0x1b0, one shot, FUN_8c0d5204 at 0x8c041cb4 /
 *   0x8c042022) when s = clamp((dv - 10)/190 * 0.7) > 0.1, with s clamped to
 *   [0,1] in the hard branch and [0,0.5] in the 0.7..0.9 / dv >= 50 branch:
 *   so a < 0.7 from 37.1 km/h, the other branch always (dv >= 50 -> s .147).
 *   scrape (slot 13 BIKE_SCRAPE_LOOP on satz+0x1b4, started at 0.7 and set to
 *   0 by the rider tick 0x8c0f34c4..0x8c0f34d6) gets its volume in both
 *   sliding branches (0x8c041ebe..0x8c041f56, 0x8c04213c..0x8c04218a):
 *       clamp01((dv - 10)/190 * clamp(1 - |vel . dir|, 0.7, 1) / 0.3)
 *   and nothing in the ROM sets it back -- the loop keeps the volume of the
 *   last slide until the next one. *scrape = -1 = not touched. */
/* (1302) Rauch, Staub und Spritzer je Bodenart, FUN_8c0f2ff4 0x8c0f5340..0x8c0f5c84.
 * Zufluss (0x8c0f5340..0x8c0f54d2), derselbe wie beim Rutschklang:
 *   Gas 0, Bremse 1, am Boden: Tempo < 50: (v < 20 ? v/30 : 1 - (v-30)/50) * 0,5,
 *                              > 150: (v - 150)/100, sonst 0;  alles andere: Schlupf satz+0x148
 *   in = min(1, x * 1,428571); satz+0x150 += in, auf [0, 80]
 * Bodenart G_8c240300 (Weiche 0x8c0f552a):
 *   1/2 Asphalt: Schlupf > 0,05 und Zaehler > 5 -> PS Asphalt Smoke
 *   3   Gras:    Zaehler > 20 -> PS Grass Smoke + PS Grass Debris (Rate (z-20)/60), PS Grass Stones
 *   4   Sand:    > 5 -> PS Sand Smoke + PS Sand Debris;  6 Holz: > 5 -> PS Wood Smoke
 *   5   Wasser:  Tempo > 10 -> Water_Splash_1 und _2 (Rate 1), jedes Bild
 *   sonst bei in <= 0,01: Zaehler -= 2 (G_8c1520e8..f4), nicht unter 0. 7..12 keine Teilchen.
 * Start nur, wenn die Wartezeit satz+0x154 auf 0 laeuft; danach neu (0x8c0f7d40..0x8c0f7e26):
 *   int(max(5 a, 7 (1 - min(1, |v|/23)))) + 1, a = max(0, (|Blick . Richtung| - 0,4) * 1,667).
 * Der Port setzt a = 0 (kein Kamerabezug) und |v| = Tempo je 1/60 s; die Rate +0x70 der
 * Emitter fuehrt er nicht. HH_BIKE_SURFACE_FX=0 = aus. */
static float g_fx_acc; static int g_fx_delay;
static float g_skid_in;                 /* (1321) sp+0x244, the inflow min(1, x * 1.428571) */
static void bike_surface_fx(float throttle, float brake)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_SURFACE_FX"); on = !(e && e[0] == '0'); }
    float v = g_drv.v, x;
    if (throttle == 0.0f && brake == 1.0f && !g_drv.airborne) {
        if (50.0f > v) {
            x = 20.0f > v ? v / 30.0f : 1.0f - (v - 30.0f) / 50.0f;
            x = (x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x) * 0.5f;
        } else if (v > 150.0f) {
            x = (v - 150.0f) / 100.0f; x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
        } else x = 0.0f;
    } else x = g_drv.slip;
    float in = x * 1.428571f; if (in > 1.0f) in = 1.0f;
    g_skid_in = in;
    if (!on) return;
    g_fx_acc += in;
    if (g_fx_acc > 80.0f) g_fx_acc = 80.0f;
    if (g_fx_acc < 0.0f) g_fx_acc = 0.0f;
    static const char *const k_names[7][3] = {
        { 0 }, { "PS Asphalt Smoke" }, { "PS Grass Smoke", "PS Grass Debris", "PS Grass Stones" },
        { "PS Sand Smoke", "PS Sand Debris" }, { "Water_Splash_1", "Water_Splash_2" }, { "PS Wood Smoke" }, { 0 } };
    int surf = g_surface, set = 0, fire = 0;
    if (surf == 1 || surf == 2) set = 1;
    else if (surf >= 3 && surf <= 6) set = surf - 1;
    if (set == 4) {                                           /* Wasser, 0x8c0f594a */
        fire = v > 10.0f;
    } else if (set) {
        float thr = set == 2 ? 20.0f : 5.0f;
        if (g_drv.slip > 0.05f && g_fx_acc > thr) {
            if (--g_fx_delay + 1 == 0) fire = 1;              /* `(n - 1) + 1 == 0` */
        } else if (!(in > 0.01f)) {
            g_fx_acc -= 2.0f; if (g_fx_acc < 0.0f) g_fx_acc = 0.0f;
        }
    }
    if (fire) {
        int h = bike_vehicle_handle();
        for (int i = 0; i < 3 && k_names[set][i]; i++) {
            int r = h >= 0 ? asb_emitter_start_named(h, k_names[set][i]) : -2;
            if (getenv("HH_BIKE_TEST") && r != 0) fprintf(stderr, "[bike] Bodenteilchen '%s' (Boden %d, Zaehler %.1f): %d\n", k_names[set][i], surf, g_fx_acc, r);
        }
        if (set != 4) {                                       /* S[0x180] = 1 -> Wartezeit neu */
            /* (1304) 0x8c0f7cba..0x8c0f7e26: P = FUN_8c0f9588(Motorrad, satz+0x240, 3),
             * a point on the bike; d = P - satz+0xec (P of the LAST puff);
             * k = min(1, |d|/23); a = max(0, (|unit(d) . camera axis| - 0.4) * 1.667),
             * the axis FUN_8c09ae84(*0x8c148848); satz+0xec = P. The port takes the
             * bike's position for P and eye -> bike (pos_audio_listener) for the axis. */
            static float last[3]; static int have_last = 0;
            const GameObject *bo = bike_obj(g.vehicle);
            const float *bp = bo ? bo->pos : NULL;
            float d[3] = { 0, 0, 0 }, dl = 0.0f;
            if (bp && have_last) { for (int i = 0; i < 3; i++) d[i] = bp[i] - last[i]; dl = sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]); }
            float a = 0.0f;
            const float *eye = pos_audio_listener();
            if (bp && eye && dl > 0.0f) {
                float ax[3] = { bp[0] - eye[0], bp[1] - eye[1], bp[2] - eye[2] };
                float al = sqrtf(ax[0]*ax[0] + ax[1]*ax[1] + ax[2]*ax[2]);
                if (al > 0.0f) {
                    float c = (d[0]*ax[0] + d[1]*ax[1] + d[2]*ax[2]) / (dl * al);
                    a = (fabsf(c) - 0.4f) * 1.666667f; if (a < 0.0f) a = 0.0f;
                }
            }
            if (bp) { last[0] = bp[0]; last[1] = bp[1]; last[2] = bp[2]; have_last = 1; }
            float k = dl > 23.0f ? 1.0f : dl / 23.0f;
            float a5 = a * 5.0f, b = (1.0f - k) * 7.0f;
            g_fx_delay = (int)(a5 > b ? a5 : b) + 1;
            if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Rauchpause %d (Weg %.0f, Blick %.2f)\n", g_fx_delay, dl, a);
        }
    }
}

static void bike_sparks(int right)
{
    /* FUN_8c0f9b9a/9bc2: satz+0x1e4 = FUN_8c0ca314(model, "PS sparks left"),
     * satz+0x1ec = "PS sparks right"; FUN_8c0cace2 on obj+0x188 + i*0xa4 */
    const char *nm = right ? "PS sparks right" : "PS sparks left";
    int h = bike_vehicle_handle(), r = h >= 0 ? asb_emitter_start_named(h, nm) : -2;
    if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Funken '%s' an Objekt %d: %d\n", nm, h, r);
}

/* (1311) FUN_8c0fa3e4, called every rider tick (0x8c0f8bf6): the halo
 * glow of the head and brake lights.  c = (the bike matrix's third row,
 * FUN_8c09ae84(obj+8) = the model's +z = the bike's REAR, the front wheel
 * sits at z -75.5) . (the active camera's axis, FUN_8c09ae84(*0x8c148848)),
 * FUN_8c0114ac.  Head lights (satz+0x20c/0x210, "Headlight Left/Right
 * Halo"): c < 0 -> 0, else a = c^2, a < 0.75 -> 0, else (a - 0.75) * 4.
 * Brake lights (satz+0x1fc/0x200): c > 0 -> 0, else a = c^2, a < 0.8 -> 0,
 * else (a - 0.8) * 5, halved while the brake axis 0x8c23ecb4 is 0.0.
 * Written as the byte a * 255 (ftrc) into obj+0x1a4[handle]; the handles
 * are FUN_8c0ca38c sub-object indices (0x8c0f9c66..0x8c0f9cdc).  The port
 * takes the rendered camera's eye -> target axis (camera_view_axis).
 * HH_BIKE_HALO=0: the halos stay as the file has them. */
static int bike_halo_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_HALO"); on = !(e && e[0] == '0'); }
    return on;
}

static void bike_halos(float brake)
{
    if (!bike_halo_rom()) return;
    GameObject *bo = bike_obj(g.vehicle);
    if (!bo || !bo->aob_model) return;
    float ax[3];
    if (!camera_view_axis(ax)) return;
    /* the rear: -forward(yaw), level -- the port's objects keep no matrix
     * of their own (world_matrix only under OBJ_FLAG_USE_WORLD_MATRIX); the
     * pitch (<= 20 degrees, (1307)) is left out */
    float fx, fz; obj_forward_from_yaw(bo->rot[1], &fx, &fz);
    float r[3] = { -fx, 0.0f, -fz };
    float al = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (!(al > 0.0f) || !(rl > 0.0f)) return;
    float c = (r[0] * ax[0] + r[2] * ax[2]) / (al * rl);
    float head = 0.0f, tail = 0.0f, c2 = c * c;
    if (!(0.0f > c)) head = c2 < 0.75f ? 0.0f : (c2 - 0.75f) * 4.0f;
    if (!(c > 0.0f)) { tail = c2 < 0.8f ? 0.0f : (c2 - 0.8f) * 5.0f; if (brake == 0.0f) tail *= 0.5f; }
    int ha = (int)(head * 255.0f), ta = (int)(tail * 255.0f), n = 0;
    AOBModel *mm = bo->aob_model;
    n += aob_set_surface_alpha_by_name(mm, "Headlight Left Halo", ha);
    n += aob_set_surface_alpha_by_name(mm, "Headlight Right Halo", ha);
    n += aob_set_surface_alpha_by_name(mm, "Breaklight Left Halo", ta);
    n += aob_set_surface_alpha_by_name(mm, "Breaklight Right Halo", ta);
    static int tr = -1, k = 0;
    if (tr < 0) tr = getenv("HH_BIKE_HALO_TRACE") ? 1 : 0;
    if (tr && (k++ % 30) == 0) {
        fprintf(stderr, "[bike] Halo: c %.3f Kopf %d Brems %d (Bremse %.2f, %d Flaechen; Blickachse (%.2f %.2f %.2f))\n",
                c, ha, ta, brake, n, ax[0], ax[1], ax[2]);
    }
}

/* (1312) The wheel spin, rider tick 0x8c0f7ee8..0x8c0f81f4 (G_8c151fd8 is
 * 0.0 on cd1, so the drift branch satz+0x9c never runs):
 *   d_f = |wheel_front point - its point of the last tick| (FUN_8c0f9588,
 *         FUN_8c0a792c, FUN_8c0114c2); creep satz+0x158 != 0 ? front -= d_f
 *         * 0.0366838 (1/27.26) : front += d_f * 0.0366838; satz+0x1bc +=
 *         d_f, the "Trip Meter" (FUN_8c0528b0, not ported).
 *   d_r the same for wheel_rear (y - 30.65); creep ? rear += 5 * slip -
 *         d_r * 0.0326264 (1/30.65) : rear += d_r * 0.0326264 + 5 * slip,
 *         slip = satz+0x148.
 *   both wrapped into [-pi, pi] by +-2 pi steps.
 * The port's wheel points: the bike position + forward(yaw) * offset, at
 * the wheel heights of (1308); the slip term counts per 30-Hz tick. */
static struct { float front, rear, pf[3], pr[3]; int have; } g_spin;

static int bike_spin_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_SPIN"); on = !(e && e[0] == '0'); }
    return on;
}

static float spin_wrap(float a)
{
    while (a < -3.1415927f) a += 6.2831855f;
    while (a > 3.1415927f) a -= 6.2831855f;
    return a;
}

static void bike_spin_tick(const GameObject *player, float dt)
{
    float fx, fz; obj_forward_from_yaw(player->rot[1], &fx, &fz);
    float pf[3] = { player->pos[0] + fx * 75.5f, player->pos[1], player->pos[2] + fz * 75.5f };
    float pr[3] = { player->pos[0] - fx * 74.0f, player->pos[1], player->pos[2] - fz * 74.0f };
    if (g_wh_init) { pf[1] = g_wh[0].ry; pr[1] = g_wh[1].ry; }
    if (g_spin.have) {
        float df = 0.0f, dr = 0.0f;
        for (int i = 0; i < 3; i++) { df += (pf[i] - g_spin.pf[i]) * (pf[i] - g_spin.pf[i]); dr += (pr[i] - g_spin.pr[i]) * (pr[i] - g_spin.pr[i]); }
        df = sqrtf(df); dr = sqrtf(dr);
        if (df > 500.0f || dr > 500.0f) df = dr = 0.0f;          /* a placement, not a ride */
        float spin = 5.0f * g_drv.slip * dt * bike_tick_hz();
        if (g_drv.creep != 0.0f) { g_spin.front -= df * 0.036683787f; g_spin.rear += spin - dr * 0.032626428f; }
        else                     { g_spin.front += df * 0.036683787f; g_spin.rear += dr * 0.032626428f + spin; }
        g_spin.front = spin_wrap(g_spin.front); g_spin.rear = spin_wrap(g_spin.rear);
    }
    memcpy(g_spin.pf, pf, sizeof pf); memcpy(g_spin.pr, pr, sizeof pr); g_spin.have = 1;
    static int tr = -1, k = 0;
    if (tr < 0) tr = getenv("HH_BIKE_POSE_TRACE") ? 1 : 0;
    if (tr && (k++ % 30) == 0)
        fprintf(stderr, "[bike] Raeder: vorn %.3f hinten %.3f rad, Lenker %.3f, Schlupf %.2f, %.0f km/h\n",
                g_spin.front, g_spin.rear, g_drv.lean, g_drv.slip, g_drv.v);
}

/* (1387) the springs satz+0x64 / +0x68 for the fender and the rear flap */
int bike_model_susp(const GameObject *obj, float *kf, float *kr)
{
    if (!bike_susp_rom() || !bike_susp_vis() || !bike_rom() || g.vehicle < 0 || obj != bike_obj(g.vehicle)) return 0;
    *kf = g_wh[0].rk; *kr = g_wh[1].rk;
    return 1;
}

int bike_model_angles(const GameObject *obj, float *front, float *rear, float *bar)
{
    if (!bike_spin_rom() || !bike_rom() || g.vehicle < 0 || obj != bike_obj(g.vehicle)) return 0;
    *front = g_spin.front; *rear = g_spin.rear; *bar = g_drv.lean;
    return 1;
}

/* sa = the SIGNED asin(perp(dir) . forward)/(pi/2) (S[0x3c]); vx/vz the
 * stand-in for the velocity 0x8c2e15f0/15f8; mx/mz the correction dir */
static float bike_impact_rom(float a, float sa, float dv, float vd, float vx, float vz, float mx, float mz,
                             int *stop, int *crash, float *scrape)
{
    *stop = 0; *crash = 0; *scrape = -1.0f;
    bike_impact_penalty(a, dv);
    if (a < 0.7f) {
        float s = (dv - 10.0f) / 190.0f * 0.7f;
        if (s > 1.0f) s = 1.0f;
        if (s > 0.1f) *crash = 1;
    } else if (a < 0.9f && !(50.0f > dv)) {
        /* (1300) 0x8c041f6c..0x8c041fce: the handlebar kick + sparks, once
         * per kick (the latch satz+0x30 clears when the bar hits the lock) */
        if (g_drv.kick == 0 && bike_kick_rom()) {
            if (0.0f > sa) { g_drv.kick = -1; bike_sparks(1); }
            else           { g_drv.kick =  1; bike_sparks(0); }
            if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Lenkerschlag %+d (Lenkwinkel %.3f, Anschlag %.3f)\n", g_drv.kick, g_drv.steer, g_drv.lock);
        }
        float s = (dv - 10.0f) / 190.0f * 0.7f;
        if (s > 0.5f) s = 0.5f;
        if (s > 0.1f) *crash = 1;
    } else {
        float k = 1.0f - fabsf(vd);
        if (k < 0.7f) k = 0.7f;
        if (k > 1.0f) k = 1.0f;
        float v = (dv - 10.0f) / 190.0f * (k / 0.3f);
        *scrape = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        /* (1300) 0x8c042198..0x8c042232: sparks only in the a >= 0.9 branch,
         * above 21 km/h, side = sign of dir.x * vel.z - dir.z * vel.x */
        if (!(a < 0.9f) && dv > 21.0f && bike_kick_rom())
            bike_sparks(0.0f > mx * vz - mz * vx);
    }
    if (a < 0.7f) {
        float f = dv > 20.0f ? 0.5f : 0.85f;
        if (dv > 40.0f) {
            float x = (1.0f - a) * dv / 274.0f;
            if (x > 0.1f) { if (x > 1.0f) x = 1.0f; rumble_request((int)(x * 9.5f), 2); }
            *stop = 1; f = 0.8f;
        }
        return f;
    }
    if (a < 0.9f && !(50.0f > dv)) return a - 0.4f;
    return 0.95f + 0.5f * (a - 0.9f);
}

/* (2021) the outline through the vehicle's matrix, v x Rz x Rx x Ry as it is
 * drawn (1623): roll, pitch, heading. */
static int g_wedged;           /* (2021) every sub-step of this frame rejected */
static int keep_yaw_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_LOCAL_WORLD_OLD"); v = e && e[0] == '1'; }
    return v;
}
static float g_hull_rx, g_hull_rz; static int g_hull_have;   /* pitch and roll of the last accepted place */
static void bike_hull_world(const float hull[9][3], const float at[3], float yaw, float rx, float rz, const GameObject *player, float (*o)[3])
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_LOCAL_WORLD_OLD"); old = e && e[0] == '1'; }
    static GameObject tmp;
    if (old) {
        tmp = *player; tmp.pos[0] = at[0]; tmp.pos[1] = at[1]; tmp.pos[2] = at[2]; tmp.rot[1] = yaw;
        for (int k = 0; k < 9; k++) obj_local_to_world(&tmp, hull[k], o[k]);
        return;
    }
    float sa = sinf(rx), ca = cosf(rx), sb = sinf(yaw), cb = cosf(yaw), sc = sinf(rz), cc = cosf(rz);
    for (int k = 0; k < 9; k++) {
        float x = hull[k][0], y = hull[k][1], z = hull[k][2];
        float x1 = x * cc - y * sc, y1 = x * sc + y * cc;            /* x Rz */
        float y2 = y1 * ca - z * sa, z2 = y1 * sa + z * ca;          /* x Rx */
        o[k][0] = at[0] + x1 * cb + z2 * sb;                         /* x Ry */
        o[k][1] = at[1] + y2;
        o[k][2] = at[2] - x1 * sb + z2 * cb;
    }
}

static int bike_col_sweep(GameObject *player, const float from[3], float yaw0)
{
    static const float hull[9][3] = { {-38,50,103},{0,50,110},{21,50,94},{27,50,62},{28,50,-67},{7,50,-100},{0,50,-105},{-7,50,-100},{-28,50,-67} };
    const ActTree *t = asb_collision_tree();
    if (!t) return 0;
    float to[3] = { player->pos[0], player->pos[1], player->pos[2] }, yaw1 = player->rot[1];
    float d[3] = { (to[0] - from[0]) / 10.0f, (to[1] - from[1]) / 10.0f, (to[2] - from[2]) / 10.0f };
    float cur[3] = { from[0], from[1], from[2] };
    int contact = 0, rejected = 0, moved = 0; float cur_yaw = yaw0;
    const GameObject *veh = bike_obj(g.vehicle);
    float rx1 = veh ? veh->rot[0] : 0.0f, rz1 = veh ? veh->rot[2] : 0.0f;
    float rx0 = g_hull_have ? g_hull_rx : rx1, rz0 = g_hull_have ? g_hull_rz : rz1, crx = rx0, crz = rz0;
    for (int i = 1; i <= 10; i++) {
        float tg[3] = { cur[0] + d[0], cur[1] + d[1], cur[2] + d[2] };
        ActPoly h; h.n = 9;
        float ty = yaw0 + (yaw1 - yaw0) * (float)i / 10.0f;
        bike_hull_world(hull, tg, ty, rx0 + (rx1 - rx0) * (float)i / 10.0f, rz0 + (rz1 - rz0) * (float)i / 10.0f, player, h.p);
        float out[3]; int had = 0;
        if (actv_substep(t, &h, tg, keep_yaw_old() ? NULL : d, out, &had)) { cur[0] = out[0]; cur[1] = out[1]; cur[2] = out[2]; cur_yaw = ty;
            crx = rx0 + (rx1 - rx0) * (float)i / 10.0f; crz = rz0 + (rz1 - rz0) * (float)i / 10.0f; if (had) moved++; }
        else rejected++;
        if (had) contact = 1;
    }
    player->pos[0] = cur[0]; player->pos[2] = cur[2];
    /* (2021) a rejected sub-step restores the WHOLE matrix (0x8c044cac), and
     * the heading is read back from the final one (FUN_8c09a570, 0x8c044d8c);
     * keeping the new heading turned him into the wall, where every later
     * sub-step is rejected. */
    if (contact && !keep_yaw_old()) player->rot[1] = cur_yaw;
    g_wedged = rejected == 10;
    g_hull_rx = crx; g_hull_rz = crz; g_hull_have = 1;
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_BIKE_COL_TRACE") ? 1 : 0;
    if (tr && contact)
        fprintf(stderr, "[bike_col] Kontakt: %d verworfen, %d herausgeschoben, Ziel (%.1f %.1f) -> (%.1f %.1f) Kurs %.2f -> %.2f Nick %.2f Rolle %.2f Tempo %.0f y %.0f\n",
                rejected, moved, to[0], to[2], cur[0], cur[2], yaw1, cur_yaw, rx1, rz1, g.speed, cur[1]);
    return contact;
}

/* (1617) FUN_8c0406c8 / FUN_8c040820 / FUN_8c0408ec / FUN_8c041860: the
 * steered vehicle against its NEIGHBOURS' COLS hulls, before the static
 * `_col` test (0x8c04d870: FUN_8c0406c8, then FUN_8c044df4).
 *   FUN_8c040820: every object with hulls (type+0x30 != 0) except itself,
 *       the bike and the hero, centre distance < both radii;
 *   FUN_8c0406c8: the frame's move from the start in n = |move|/50 + 1
 *       sub-steps (50.0 at 0x8c040770), each one against every neighbour,
 *       stop at the first hit;
 *   FUN_8c0408ec: per hull its triangles in world space as 20-byte records;
 *   FUN_8c041860: the outline (FUN_8c040638 -- only the steered vehicle
 *       has one) against them, crossing records (FUN_8c03e308), resolver
 *       FUN_8c041114, the object put there; the bike (state 6) then takes
 *       the wall verdict FUN_8c041a5c when the correction is > 0.1
 *       (0.01 squared at 0x8c041a4c).
 * Port: the static path's pieces (act_vehicle.c); record normals turned
 * away from the hull's centre (the resolver pushes along their sum).
 * FUN_8c04101e's plane-clip pre-test is stood in for by "any crossing
 * record".  The verdict uses the bike's own velocity; the ROM hands in the
 * other object's (pos - prev) as push speed.  HH_BIKE_CARS=0 = off. */
static int bike_cars_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_CARS"); on = !(e && e[0] == '0'); }
    return on;
}
static int bike_car_hit(GameObject *player, const GameObject *bike, const float tg[3], float yaw, float out[3])
{
    static const float hull[9][3] = { {-38,50,103},{0,50,110},{21,50,94},{27,50,62},{28,50,-67},{7,50,-100},{0,50,-105},{-7,50,-100},{-28,50,-67} };
    ActPoly h; h.n = 9;
    const GameObject *veh = bike_obj(g.vehicle);
    bike_hull_world(hull, tg, yaw, veh ? veh->rot[0] : 0.0f, veh ? veh->rot[2] : 0.0f, player, h.p);
    ActRec hr; actv_rec_from_poly(&hr, &h);
    ObjectManager *m = objman_get_global();
    static ActRec recs[128];
    {   /* HH_BIKE_COL_TRACE=2: Nachbarn mit Huellen in 1500 alle 60 Aufrufe */
        static long calls; const char *e = getenv("HH_BIKE_COL_TRACE");
        if (e && e[0] == '2' && (calls++ % 60) == 0) {
            int nh = 0, nv = 0, ntr = 0; float best = 1e9f;
            for (int i = 0; i < m->count; i++) {
                const GameObject *ob = m->slots[i];
                if (!ob || ob == player || ob == bike) continue;
                float dx = ob->pos[0] - tg[0], dz = ob->pos[2] - tg[2], dd = sqrtf(dx * dx + dz * dz);
                for (int t = 0; t < traffic_count(); t++) if (traffic_object(t) == ob) { ntr++; if (dd < best) best = dd;
                    if (calls < 2) fprintf(stderr, "[bike_car] Verkehr %d: Huellen %d, Radius %.0f, Flaggen %#x\n", t, ob->aob_model ? ob->aob_model->hull_count : -1, ob->aob_model ? ob->aob_model->radius : 0.0f, (unsigned)ob->flags); }
                if (dd > 1500.0f) continue;
                if (ob->aob_model && ob->aob_model->hull_count > 0) { nh++; if (ob->flags & OBJ_FLAG_VISIBLE) nv++; }
            }
            fprintf(stderr, "[bike_car] Nachbarn in 1500 mit Huelle %d (sichtbar %d); Verkehrsobjekte %d, naechstes %.0f\n", nh, nv, ntr, best);
            {   int geist = 0, echt = 0;   /* (1621) ganze Szene: Huellen-Objekte sichtbar, aber nicht aktiv */
                for (int i = 0; i < m->count; i++) { const GameObject *ob = m->slots[i];
                    if (!ob || !ob->aob_model || ob->aob_model->hull_count <= 0 || !(ob->flags & OBJ_FLAG_VISIBLE)) continue;
                    if (ob->flags & OBJ_FLAG_ACTIVE) echt++; else { geist++; static int pr; if (pr++ < 12) fprintf(stderr, "[bike_car]   Geist %d '%s' (%.0f %.0f %.0f)\n", i, ob->name, ob->pos[0], ob->pos[1], ob->pos[2]); } }
                fprintf(stderr, "[bike_car] Szene: %d Huellenobjekte aktiv+sichtbar, %d sichtbar aber NICHT aktiv (ungezeichnet)\n", echt, geist);
            }
        }
    }
    {   /* HH_CAR_HULL_DUMP=1: hull against drawn model, both in the object's own axes, every object with hulls once */
        static int done = -1; static int calls;
        if (done < 0) done = getenv("HH_CAR_HULL_DUMP") ? 0 : 1;
        if (!done && ++calls > 200) {
            done = 1;
            for (int i = 0; i < m->count; i++) {
                const GameObject *ob = m->slots[i];
                if (!ob || !(ob->flags & OBJ_FLAG_VISIBLE) || !(ob->flags & OBJ_FLAG_ACTIVE) || !ob->aob_model || ob->aob_model->hull_count <= 0) continue;
                const AOBModel *md = ob->aob_model;
                float ax[2][3]; const float ex[2][3] = { { 1, 0, 0 }, { 0, 0, 1 } }, o0[3] = { 0, 0, 0 }; float o[3];
                obj_slot_point_world(ob, 0, o0, o);
                for (int a = 0; a < 2; a++) { float q[3]; obj_slot_point_world(ob, 0, ex[a], q); for (int k = 0; k < 3; k++) ax[a][k] = q[k] - o[k]; }
                float b[2][2][2] = { { { 1e9f, -1e9f }, { 1e9f, -1e9f } }, { { 1e9f, -1e9f }, { 1e9f, -1e9f } } };
                #define CHD(which, w) for (int a = 0; a < 2; a++) { float t = 0; for (int k = 0; k < 3; k++) t += ax[a][k] * ((w)[k] - ob->pos[k]); if (t < b[which][a][0]) b[which][a][0] = t; if (t > b[which][a][1]) b[which][a][1] = t; }
                for (int si = 0; si < md->surface_count; si++)
                    for (int ix = md->surf_idx_start[si]; ix < md->surf_idx_start[si] + md->surf_idx_count[si] && ix < md->index_count; ix++) {
                        int q = md->indices[ix]; if (q < 0 || q >= md->vertex_count) continue;
                        float w[3], v0[3] = { md->vertices[q].x, md->vertices[q].y, md->vertices[q].z };
                        obj_slot_point_world(ob, md->vert_owner_bone[q] >= 0 ? md->vert_owner_bone[q] : md->surf_bone[si], v0, w); CHD(0, w)
                    }
                for (int h = 0; h < md->hull_count; h++) for (int v = 0; v < md->hulls[h].nvert; v++) {
                    float w[3]; obj_hull_point_world(ob, h, md->hull_verts[md->hulls[h].vert0 + v], w); CHD(1, w) }
                #undef CHD
                fprintf(stderr, "[carhull] %d '%s' hulls %d rm %d | Modell x %.0f..%.0f z %.0f..%.0f | Huelle x %.0f..%.0f z %.0f..%.0f\n", i, ob->name, md->hull_count, ob->render_mode,
                        b[0][0][0], b[0][0][1], b[0][1][0], b[0][1][1], b[1][0][0], b[1][0][1], b[1][1][0], b[1][1][1]);
            }
        }
    }
    for (int i = 0; i < m->count; i++) {
        const GameObject *ob = m->slots[i];
        /* FUN_8c040820 tests byte 3 (present).  (1621) In the port that is
         * ACTIVE as well: traffic.c parks despawned and type-swapped cars by
         * clearing ACTIVE only (VISIBLE stays), and obj_render skips them --
         * their hulls stayed on the road as invisible walls (the rider's
         * seven one-frame stops at 105..184 km/h).  HH_BIKE_CARS_ACTIVE=0 = alt. */
        static int need_act = -1;
        if (need_act < 0) { const char *e = getenv("HH_BIKE_CARS_ACTIVE"); need_act = !(e && e[0] == '0'); }
        if (!ob || ob == player || ob == bike || !(ob->flags & OBJ_FLAG_VISIBLE)) continue;
        if (need_act && !(ob->flags & OBJ_FLAG_ACTIVE)) continue;
        const AOBModel *md = ob->aob_model;
        if (!md || md->hull_count <= 0) continue;
        float dx = ob->pos[0] - tg[0], dy = ob->pos[1] - tg[1], dz = ob->pos[2] - tg[2];
        float reach = md->radius + 110.0f;   /* + the outline's reach */
        if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
        for (int hh = 0; hh < md->hull_count; hh++) {
            int n = 0; float c[3] = { 0, 0, 0 }; int nc = 0;
            for (int v = 0; v < md->hulls[hh].nvert; v++) {
                float w[3]; obj_hull_point_world(ob, hh, md->hull_verts[md->hulls[hh].vert0 + v], w);
                c[0] += w[0]; c[1] += w[1]; c[2] += w[2]; nc++;
            }
            if (nc) { c[0] /= nc; c[1] /= nc; c[2] /= nc; }
            for (int k = 0; k < md->hulls[hh].ntri && n < 128; k++) {
                const uint16_t *tr = md->hull_tris[md->hulls[hh].tri0 + k];
                if (tr[0] >= md->hulls[hh].nvert || tr[1] >= md->hulls[hh].nvert || tr[2] >= md->hulls[hh].nvert) continue;
                ActPoly tp; tp.n = 3;
                for (int j = 0; j < 3; j++) obj_hull_point_world(ob, hh, md->hull_verts[md->hulls[hh].vert0 + tr[j]], tp.p[j]);
                ActRec r; actv_rec_from_poly(&r, &tp);
                float tc[3] = { (tp.p[0][0] + tp.p[1][0] + tp.p[2][0]) / 3.0f - c[0], (tp.p[0][1] + tp.p[1][1] + tp.p[2][1]) / 3.0f - c[1], (tp.p[0][2] + tp.p[1][2] + tp.p[2][2]) / 3.0f - c[2] };
                if (r.n[0] * tc[0] + r.n[1] * tc[1] + r.n[2] * tc[2] < 0.0f) {
                    r.n[0] = -r.n[0]; r.n[1] = -r.n[1]; r.n[2] = -r.n[2]; r.d = -r.d;
                }
                if (actv_recs_cross(&hr, &r)) recs[n++] = r;
            }
            if (n <= 0) continue;
            float res[3];
            if (getenv("HH_BIKE_TEST")) {
                float cfx, cfz; obj_forward_from_yaw(ob->rot[1], &cfx, &cfz);
                fprintf(stderr, "[streif]   %s: %s, %d Dreiecke, Normalen", ob->name, fabsf(recs[0].n[0] * cfx + recs[0].n[2] * cfz) > 0.7f ? "FRONT/HECK" : "SEITE", n);
                for (int q = 0; q < n && q < 6; q++) fprintf(stderr, " (%.2f %.2f %.2f)", recs[q].n[0], recs[q].n[1], recs[q].n[2]);
                float rr[3]; fprintf(stderr, " -> %s\n", actv_resolve(&h, tg, recs, n, rr) ? "geloest" : "KEIN AUSWEG");
            }
            if (!actv_resolve(&h, tg, recs, n, res)) { out[0] = tg[0]; out[1] = tg[1]; out[2] = tg[2]; return 2; }   /* stuck: hold */
            out[0] = res[0]; out[1] = res[1]; out[2] = res[2];
            if (getenv("HH_BIKE_COL_TRACE"))
                {   static int once2; if (!once2++) {   /* (1621) teilen sich Verkehrsautos das Modell? */
                        const ObjectManager *mm = objman_get_global(); int same = 0;
                        for (int q = 0; q < mm->count; q++) if (mm->slots[q] && mm->slots[q] != ob && mm->slots[q]->aob_model == ob->aob_model) {
                            same++; fprintf(stderr, "[bike_car]   teilt Modell: %d '%s' pos (%.0f %.0f %.0f) Flaggen %#x\n", q, mm->slots[q]->name,
                                            mm->slots[q]->pos[0], mm->slots[q]->pos[1], mm->slots[q]->pos[2], (unsigned)mm->slots[q]->flags); }
                        fprintf(stderr, "[bike_car] %d weitere Objekte teilen das Modell; Knoten 0 Welt (%.0f %.0f %.0f)\n", same,
                                ob->aob_model->nodes[0].world_matrix[3], ob->aob_model->nodes[0].world_matrix[7], ob->aob_model->nodes[0].world_matrix[11]);
                    } }
                {   static int once; if (!once++ || getenv("HH_BIKE_COL_EXT")) {   /* (1628) HH_BIKE_COL_EXT: bei JEDEM Kontakt */
                        float lo[3] = {1e9f,1e9f,1e9f}, hi[3] = {-1e9f,-1e9f,-1e9f}, hl[3] = {1e9f,1e9f,1e9f}, hh2[3] = {-1e9f,-1e9f,-1e9f};
                        for (int si = 0; si < md->surface_count; si++)
                        for (int ix = md->surf_idx_start[si]; ix < md->surf_idx_start[si] + md->surf_idx_count[si] && ix < md->index_count; ix++) {
                            int q = md->indices[ix]; if (q < 0 || q >= md->vertex_count) continue;
                            float w[3]; float v0[3] = { md->vertices[q].x, md->vertices[q].y, md->vertices[q].z };
                            int sl = md->vert_owner_bone[q] >= 0 ? md->vert_owner_bone[q] : md->surf_bone[si];
                            obj_slot_point_world(ob, sl, v0, w); for (int a = 0; a < 3; a++) { if (w[a] < lo[a]) lo[a] = w[a]; if (w[a] > hi[a]) hi[a] = w[a]; } }
                        for (int v = 0; v < md->hulls[hh].nvert; v++) { float w[3]; obj_hull_point_world(ob, hh, md->hull_verts[md->hulls[hh].vert0 + v], w);
                            for (int a = 0; a < 3; a++) { if (w[a] < hl[a]) hl[a] = w[a]; if (w[a] > hh2[a]) hh2[a] = w[a]; } }
                        fprintf(stderr, "[bike_car] Modell (ueber Knotenkette) x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f | Huelle x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f | Knoten %d\n",
                                lo[0],hi[0],lo[1],hi[1],lo[2],hi[2], hl[0],hh2[0],hl[1],hh2[1],hl[2],hh2[2], md->node_count);
                    } }
                fprintf(stderr, "[bike_car] Objekt %d '%s' Huelle %d (Knoten %d): %d Dreiecke, (%.0f %.0f) -> (%.0f %.0f) Motorrad y %.0f; Auto pos (%.0f %.0f %.0f) gier %.2f, Huellmitte (%.0f %.0f %.0f), Flaggen %#x render_mode %d draw_type %d skala %.2f\n",
                        i, ob->name, hh, md->hulls[hh].node, n, tg[0], tg[2], res[0], res[2], tg[1], ob->pos[0], ob->pos[1], ob->pos[2], ob->rot[1], c[0], c[1], c[2], (unsigned)ob->flags, (int)ob->render_mode, (int)ob->draw_type, ob->scale);
            return 1;
        }
    }
    return 0;
}
/* returns 1 when a neighbour stopped the move; player->pos is then the
 * resolved place */
static int bike_cars_sweep(GameObject *player, const GameObject *bike, const float from[3], float yaw0, float at[3])
{
    float to[3] = { player->pos[0], player->pos[1], player->pos[2] };
    float d[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
    float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    int n = (int)(len / 50.0f) + 1;                           /* 0x8c040770 */
    float yaw1 = player->rot[1];
    float cur[3] = { from[0], from[1], from[2] };
    for (int i = 1; i <= n; i++) {
        float tg[3] = { from[0] + d[0] * i / n, from[1] + d[1] * i / n, from[2] + d[2] * i / n };
        float out[3];
        memcpy(at, tg, sizeof tg);   /* the sub-step's aim: what the verdict measures the correction from */
        int r = bike_car_hit(player, bike, tg, yaw0 + (yaw1 - yaw0) * (float)i / n, out);
        if (r == 2) { player->pos[0] = cur[0]; player->pos[2] = cur[2]; return 1; }
        if (r == 1) { player->pos[0] = out[0]; player->pos[2] = out[2]; return 1; }
        cur[0] = tg[0]; cur[1] = tg[1]; cur[2] = tg[2];
    }
    return 0;
}

static void hud_overlay(void);
static float g_expect[2]; static int g_expect_valid;   /* the wall test's memory */

/* (701) The engine: six loops, one per RPM step (Bike\BIKE_ENGINE_<rpm>_LOOP
 * in the level archive), the nearest one playing, pitched to the RPM in
 * between.  RPM here is the place inside the gear's speed band (a
 * stand-in like the rest; the DC keeps its RPM in 0x8c2e16b8/0x8c2e15ac
 * for the dial). */
static const int k_rpm_steps[6] = { 1000, 2000, 4000, 6000, 8000, 10000 };
static int   g_engine = -1, g_engine_step = -1;
static float g_rpm;

/* (915) Der Motorklang des DC: FUN_8c0fa104 legt die Quellen am Motorrad
 * an (FUN_8c0d5884, Reichweite 2000..10000), der Fahrertakt startet sie
 * einmal mit festen Lautstaerken (0x8c0f327e..0x8c0f34aa, Gruppe
 * 0x8c240124: 0..5 ENGINE, 6..10 THROTTLE), und FUN_8c0f2948 mischt sie
 * je Takt: Tonhoehe 1200*log2(satz+0x40 / Basis) Cent (FUN_8c0d6e94),
 * Lautstaerke (FUN_8c0d6eb4, Faktor 1) aus der Tabelle 0x8c151f1c. */
static const float k_mix[6][5] = {      /* Basis, a, b, c, e */
    { 1000,    0,  800,   800,  3000 }, { 2000,  500, 1500,  3000,  5000 },
    { 4000, 1000, 3000,  5000,  7000 }, { 6000, 3000, 5000,  7000,  9000 },
    { 8000, 5000, 7000,  9000, 11000 }, {10000, 7000, 9000, 13000, 14000 },
};
static const float k_gain_idle[6] = { 0.7f, 0.42f, 0.42f, 0.35f, 0.42f, 0.42f };
static const float k_gain_load[5] = { 0.42f, 0.42f, 0.35f, 0.42f, 0.42f };
static int g_eng_idle[6] = { -1, -1, -1, -1, -1, -1 }, g_eng_load[5] = { -1, -1, -1, -1, -1 };
static int g_eng_started;
static int g_eng_skid = -1;            /* (916) satz+0x1ac */
static int g_eng_scrape = -1;          /* (1300) satz+0x1b4, BIKE_SCRAPE_LOOP */

static float engine_mix_weight(int i, float rpm)                 /* 0x8c0f29da..0x8c0f2a72 */
{
    const float *t = k_mix[i];
    if (t[1] > rpm) return 0.0f;
    if (t[2] > rpm) return (rpm - t[1]) / (t[2] - t[1]);
    if (!(rpm > t[3])) return 1.0f;
    return 1.0f - (rpm - t[3]) / (t[4] - t[3]);
}

static void engine_stop(void)
{
    if (g_engine >= 0) pos_audio_emitter_free(g_engine);
    g_engine = -1; g_engine_step = -1;
    for (int i = 0; i < 6; i++) { if (g_eng_idle[i] >= 0) pos_audio_emitter_free(g_eng_idle[i]); g_eng_idle[i] = -1; }
    for (int i = 0; i < 5; i++) { if (g_eng_load[i] >= 0) pos_audio_emitter_free(g_eng_load[i]); g_eng_load[i] = -1; }
    if (g_eng_skid >= 0) pos_audio_emitter_free(g_eng_skid);
    g_eng_skid = -1;
    if (g_eng_scrape >= 0) pos_audio_emitter_free(g_eng_scrape);
    g_eng_scrape = -1;
    g_eng_started = 0;
}

static void engine_mix_tick(const GameObject *player, float ax0)
{
    if (!g_eng_started) {
        g_eng_started = 1;
        static const int step[6] = { 1000, 2000, 4000, 6000, 8000, 10000 };
        char name[64];
        for (int i = 0; i < 6; i++) {
            snprintf(name, sizeof name, "Bike\\BIKE_ENGINE_%d_LOOP", step[i]);
            g_eng_idle[i] = pos_audio_emitter_start(name, player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, k_gain_idle[i], 1, 1);
            if (i) {
                snprintf(name, sizeof name, "Bike\\BIKE_THROTTLE_%d_LOOP", step[i]);
                g_eng_load[i - 1] = pos_audio_emitter_start(name, player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, k_gain_load[i - 1], 1, 1);
            }
        }
        int n = 0;
        for (int i = 0; i < 6; i++) n += g_eng_idle[i] >= 0;
        for (int i = 0; i < 5; i++) n += g_eng_load[i] >= 0;
        fprintf(stderr, "[bike] Motorklang: %d von 11 Schleifen gestartet (FUN_8c0f2948)\n", n);
    }
    g_rpm = bike_drive_rpm_display(&g_drv);                      /* Leiste (FUN_8c030038) */
    float rpm = g_drv.rpm;                                       /* satz+0x40 */
    float load = ax0 * (1.0f - g_drv.clutch);                    /* Stapel 0x8 */
    for (int i = 0; i < 6; i++) {
        float w = engine_mix_weight(i, rpm), p = rpm / k_mix[i][0];
        int a = g_eng_idle[i], b = i ? g_eng_load[i - 1] : -1;
        if (a >= 0) {
            pos_audio_emitter_set_pitch(a, p);
            pos_audio_set_volume(a, 1, w - load * 0.2f);
            pos_audio_emitter_set_position(a, player->pos[0], player->pos[1], player->pos[2]);
        }
        if (b >= 0) {
            pos_audio_emitter_set_pitch(b, p);
            pos_audio_set_volume(b, 1, load * w * 0.75f);
            pos_audio_emitter_set_position(b, player->pos[0], player->pos[1], player->pos[2]);
        }
    }
    static int tr = -1, n = 0;
    if (tr < 0) tr = getenv("HH_BIKE_SOUND_TRACE") ? 1 : 0;
    if (tr && (n++ % 30) == 0) {
        fprintf(stderr, "[bike] Motorklang U/min %.0f Last %.2f:", rpm, load);
        for (int i = 0; i < 6; i++) fprintf(stderr, " %d:%.2f/%.2f", (int)k_mix[i][0], engine_mix_weight(i, rpm) - load * 0.2f,
                                            i ? load * engine_mix_weight(i, rpm) * 0.75f : 0.0f);
        fprintf(stderr, "\n");
    }
}

static void engine_tick(const GameObject *player, float throttle)
{
    if (bike_rom()) { engine_mix_tick(player, throttle); return; }
    float f = fabsf(g.speed) / BK_MAX_SPEED;
    static const float lo[5] = { 0.0f, 0.25f, 0.45f, 0.65f, 0.85f }, hi[5] = { 0.25f, 0.45f, 0.65f, 0.85f, 1.0f };
    int gi = bike_gear() - 1; if (gi < 0) gi = 0; if (gi > 4) gi = 4;
    float frac = (f - lo[gi]) / (hi[gi] - lo[gi]); if (frac < 0.0f) frac = 0.0f; if (frac > 1.0f) frac = 1.0f;
    float want = 1000.0f + 9000.0f * frac;
    if (f < 0.01f && throttle <= 0.0f) want = 1000.0f;
    if (bike_rom()) g_rpm = bike_drive_rpm_display(&g_drv);
    else g_rpm += (want - g_rpm) * 0.15f;
    int step = 0;
    for (int i = 1; i < 6; i++) if (fabsf(g_rpm - k_rpm_steps[i]) < fabsf(g_rpm - k_rpm_steps[step])) step = i;
    if (step != g_engine_step) {
        engine_stop();
        char name[64];
        snprintf(name, sizeof name, "Bike\\BIKE_ENGINE_%d_LOOP", k_rpm_steps[step]);
        g_engine = pos_audio_emitter_start(name, player->pos[0], player->pos[1], player->pos[2], 300.0f, 6000.0f, 0.7f, 1, 1);
        g_engine_step = step;
        if (getenv("HH_BIKE_TEST"))
            fprintf(stderr, "[bike] engine loop %d (rpm %.0f, %d km/h, gear %d) -> %s\n",
                    k_rpm_steps[step], g_rpm, bike_kmh(), bike_gear(), g_engine >= 0 ? "playing" : "no sample");
    }
    if (g_engine >= 0) {
        pos_audio_emitter_set_position(g_engine, player->pos[0], player->pos[1], player->pos[2]);
        pos_audio_emitter_set_pitch(g_engine, g_rpm / (float)k_rpm_steps[step]);
    }
}

void bike_reset(void)
{
    engine_stop();
    skidmark_reset();                                /* (1321) the list goes with the level */
    g.vehicle = -1; g.hud = 0; g.speed = 0.0f; g.steer_vis = 0.0f; g.said = 0;
    bike_drive_reset(&g_drv);
    memset(&g_veh, 0, sizeof g_veh);
}

/* (2020) FUN_8c0f2904 writes the row 0x8c151f98[level] = { radius, elevation,
 * azimuth 0, height } into the follow camera; the bike's constructor does it
 * (0x8c0f9ad6) and so does each fresh press of pad key 4 = X (0x8c0f8c8x: the
 * edge of G_8c23ecbc against vehicle+0x1c0), 0 -> 1 -> 2 -> 0.  The level lives
 * in 0x8c151f94 = 1 at boot and is never reset, so it survives level changes.
 * Placing a racer on the grid (FUN_8c0b0d28) runs FUN_8c037e54 afterwards:
 * 300 / 30 degrees / 100 until the next press.  HH_BIKE_ZOOM_OLD=1 = always
 * that one, as the port had it. */
static const float k_bike_cam[3][3] = {
    { 210.0f, 0.89f, 165.0f }, { 277.0f, 0.593f, 140.0f }, { 540.0f, 0.349f, 150.0f } };
static int s_cam_level = 1, s_cam_prev, s_cam_race;

int bike_cam_zoom_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_BIKE_ZOOM_OLD"); v = e && e[0] == '1'; }
    return v;
}

void bike_cam_button(int down)
{
    if (down && !s_cam_prev && !bike_cam_zoom_old()) {
        s_cam_level = (s_cam_level + 1) % 3;
        s_cam_race = 0;
        fprintf(stderr, "[bike] Kamera Stufe %d: Abstand %.0f, Hoehenwinkel %.3f, Hoehe %.0f\n", s_cam_level,
                k_bike_cam[s_cam_level][0], k_bike_cam[s_cam_level][1], k_bike_cam[s_cam_level][2]);
    }
    s_cam_prev = down;
}

void bike_cam_race_start(void) { s_cam_race = 1; }

/* (2061) FUN_8c095274 (API[230], the end of a level's setup) calls the same
 * FUN_8c037e54 at 0x8c095352, AFTER the constructor wrote row 1: in the bike
 * mode every arrival starts at 300 / 30 degrees / 100, until X is pressed.
 * Row 1 without a press is only for a bike set up later in a level.
 * HH_BIKE_ARRIVE_OLD=1 = row 1 on arrival as well. */
void bike_cam_level_ready(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BIKE_ARRIVE_OLD"); old = e && e[0] == '1'; }
    if (!old && g.vehicle >= 0) s_cam_race = 1;
}

void bike_cam_params(float *radius, float *elev, float *height)
{
    if (s_cam_race || bike_cam_zoom_old()) { *radius = 300.0f; *elev = 0.5235988f; *height = 100.0f; return; }
    *radius = k_bike_cam[s_cam_level][0]; *elev = k_bike_cam[s_cam_level][1]; *height = k_bike_cam[s_cam_level][2];
}

void bike_set_vehicle(int handle)
{
    s_cam_race = 0;                          /* (2020) 0x8c0f9ad6 */
    g_hull_have = 0;
    g.vehicle = handle;
    g_wh_init = 0;                                   /* (1308) the wheels start at the rider */
    g_spin.have = 0;                                 /* (1312) */
    skidmark_register();                             /* (1321) FUN_8c095274 -> FUN_8c0d0480 */
    g.speed = 0.0f;
    bike_drive_reset(&g_drv);
    if (getenv("HH_BIKE_DRIVE_TEST")) bike_drive_selftest();
    GameObject *v = bike_obj(handle);
    fprintf(stderr, "[bike] vehicle: handle %d ('%s')\n", handle, v && v->name[0] ? v->name : "?");
}

void bike_hud_show(int on)
{
    g.hud = on;
    if (on && !g.hooked) { g.hooked = 1; kmyAddOverlayHook(hud_overlay); }
}

int bike_vehicle_handle(void) { return g.vehicle; }

int bike_active(void)
{
    return game_mode_get() == 6 && g.vehicle >= 0 && bike_obj(g.vehicle) != NULL;
}

float bike_speed(void) { return g.speed; }
void  bike_set_speed(float ups)
{
    if (bike_rom()) { g_drv.v = ups * BK_KMH_PER_UPS; g.speed = ups; return; }   /* satz+0x18 in km/h */
    g.speed = ups > BK_MAX_SPEED ? BK_MAX_SPEED : (ups < BK_REVERSE ? BK_REVERSE : ups);
}
int   bike_kmh(void)   { int k = (int)(fabsf(g.speed) * BK_KMH_PER_UPS); return k; }
int   bike_gear(void)
{
    /* the DC prints _DAT_8c2e15a0 + 1; the stand-in: bands of the top speed */
    if (bike_rom()) return g_drv.gear + 1;
    float f = fabsf(g.speed) / BK_MAX_SPEED;
    return f < 0.02f ? 1 : (f < 0.25f ? 1 : (f < 0.45f ? 2 : (f < 0.65f ? 3 : (f < 0.85f ? 4 : 5))));
}

static int clip_index(const GameObject *o, const char *name)
{
    if (!o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

__attribute__((weak)) int asb_named_res_swap_in(int handle) { (void)handle; return 0; }

/* The 19 poses of API[242]'s bike set, as clips on the rider.  API[242]
 * preloads them before API[14] spawns JackOnBike, so the rider object
 * itself has none; they are single-frame .AIA files next to its model
 * (RACE.AHF), loaded here on first use. */
static const char *const k_bike_poses[] = {
    "Straight", "StraightTurnRight", "StraightTurnLeft",
    "StraightTurnRightLeanRight", "StraightTurnLeftLeanRight",
    "StraightTurnRightLeanLeft", "StraightTurnLeftLeanLeft",
    "StraightLeanRight", "StraightLeanLeft",
    "Forward", "ForwardTurnRight", "ForwardTurnLeft",
    "ForwardTurnRightLeanRight", "ForwardTurnLeftLeanRight",
    "ForwardTurnRightLeanLeft", "ForwardTurnLeftLeanLeft",
    "ForwardLeanRight", "ForwardLeanLeft",
    "BothFeetOnGround", "Jump",
};

static void rider_clips(GameObject *rider)
{
    if (rider->anim || !rider->aob_path[0]) return;
    char dir[128];
    snprintf(dir, sizeof dir, "%s", rider->aob_path);
    char *bs = strrchr(dir, '\\');
    if (bs) bs[1] = 0; else dir[0] = 0;
    int swapped = asb_named_res_swap_in(rider->type_handle);
    int n = 0;
    for (size_t i = 0; i < sizeof k_bike_poses / sizeof k_bike_poses[0]; i++) {
        char path[256];
        snprintf(path, sizeof path, "%s%s.AIA", dir, k_bike_poses[i]);
        obj_append_anim_clip(rider, path);
        if (rider->anim && rider->anim->clip_count > n) n = rider->anim->clip_count;
    }
    if (swapped) game_ahf_swap_restore();
    fprintf(stderr, "[bike] rider '%s': %d of %d poses loaded from '%s'\n", rider->name, n,
            (int)(sizeof k_bike_poses / sizeof k_bike_poses[0]), dir);
    if (rider->anim && rider->anim->clip_count > 0) { rider->anim_clip = 0; rider->anim_playing = 1; rider->anim_time = 0.0f; }
}

/* (912) Die Posenmischung des DC, 0x8c0f8394..0x8c0f8930 -- todo.md (911).
 * Clips in der DC-Reihenfolge von k_bike_poses; je Knochenplatz Bild 0. */
static const GameObject *g_rider;
static int bike_posemix(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_BIKE_POSEMIX"); on = !(e && e[0] == '0'); }
    return on && bike_rom();
}

/* FUN_8c01174c: out = a*(1-w) + b*(+-w), Vorzeichen nach dem Skalarprodukt, normiert. */
static void nlerp4(float o[4], const float a[4], const float b[4], float w)
{
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    float wb = d > 0.0f ? w : -w, wa = 1.0f - w;
    float r[4], l = 0.0f;
    for (int i = 0; i < 4; i++) { r[i] = a[i] * wa + b[i] * wb; l += r[i] * r[i]; }
    l = l > 1e-12f ? 1.0f / sqrtf(l) : 0.0f;
    for (int i = 0; i < 4; i++) o[i] = r[i] * l;
}

static int pose_q(const GameObject *r, int clip, int slot, float q[4])
{
    if (!r->anim || clip >= r->anim->clip_count) return 0;
    const AoaClip *c = &r->anim->clips[clip];
    if (slot >= c->bone_count || c->frame_count <= 0 || !c->keyframes) return 0;
    const AoaBoneKeyframe *k = &c->keyframes[slot * c->frame_count];
    if (k->qx * k->qx + k->qy * k->qy + k->qz * k->qz + k->qw * k->qw < 0.001f) return 0;
    q[0] = k->qx; q[1] = k->qy; q[2] = k->qz; q[3] = k->qw;
    return 1;
}

void bike_rider_bone(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw)
{
    if (!g_rider || obj != g_rider || !bike_posemix() || !bike_active()) return;
    if (!obj->anim || obj->anim->clip_count < 20) return;
    float L = bike_drive_pose_L(&g_drv), K = bike_drive_pose_K(&g_drv), V = g_drv.pose_fwd;
    {   /* (1623) HH_BIKE_POSE_FORCE="L:K:V" -- feste Posengewichte (Diagnose) */
        const char *pf = getenv("HH_BIKE_POSE_FORCE"); float a, b, c;
        if (pf && sscanf(pf, "%f:%f:%f", &a, &b, &c) == 3) { L = a; K = b; V = c; }
    }
    {   /* (1429) Posenseiten gespiegelt, wie die Schraeglage in (1424): der
         * Fahrer neigt sich in der Kurve nach INNEN (Nutzer am Original,
         * Flycast-Bildserie).  Vorher hing er nach aussen.
         * HH_BIKE_POSE_MIRROR=0 = alt. */
        static int pm = -1;
        /* (1436) WIDERRUFEN: die Spiegelung war die Antwort auf die falsche
         * Rolle aus (1424).  Mit der richtigen Rolle haengt Jack ohne sie nach
         * innen (Originalvideo 2026-11-30, 6,8 s / 18,3 s).  Vorgabe aus;
         * HH_BIKE_POSE_MIRROR=1 = Stand (1430). */
        if (pm < 0) { const char *e = getenv("HH_BIKE_POSE_MIRROR"); pm = (e && e[0] == '1'); }
        /* (1430) nur K (Oberkoerper, *Lean*): L (*Turn*, Lenker + Haende) folgt
         * dem Lenkereinschlag -- gespiegelt griffen die Haende neben den Lenker */
        if (pm) K = -K;
    }
    int c8 = L < 0.0f ? 2 : 1, c4 = L < 0.0f ? 11 : 10, c0, bc, b8, b4;
    if (K < 0.0f) { c0 = 8; b8 = 17; bc = L < 0.0f ? 6 : 5; b4 = L < 0.0f ? 15 : 14; }
    else          { c0 = 7; b8 = 16; bc = L < 0.0f ? 4 : 3; b4 = L < 0.0f ? 13 : 12; }
    L = fabsf(L); K = fabsf(K);
    float q[20][4];
    const int need[] = { 0, 9, 18, 19, c8, c4, c0, bc, b8, b4 };
    for (unsigned i = 0; i < sizeof need / sizeof need[0]; i++)
        if (!pose_q(obj, need[i], slot, q[need[i]])) {   /* ein Platz ohne Daten: Clip bleibt */
            static unsigned char said[64];
            if (getenv("HH_BIKE_POSE_TRACE") && slot < 64 && !said[slot]) {
                said[slot] = 1;
                const AoaClip *c = need[i] < obj->anim->clip_count ? &obj->anim->clips[need[i]] : NULL;
                fprintf(stderr, "[bike_pose] Platz %d: Pose %d '%s' ohne Daten (bone_count %d) -- Platz bleibt beim Clip\n",
                        slot, need[i], c ? c->name : "?", c ? c->bone_count : -1);
            }
            return;
        }
    float a[4], b[4], s[4], t[4], p[4];
    nlerp4(a, q[0], q[c8], L);  nlerp4(b, q[9], q[c4], L);  nlerp4(s, a, b, V);   /* 0x8c0f853a..8664 */
    nlerp4(a, q[c0], q[bc], L); nlerp4(b, q[b8], q[b4], L); nlerp4(t, a, b, V);   /* 0x8c0f86d2..8808 */
    nlerp4(p, s, t, K);                                                          /* 0x8c0f8830 */
    if (slot >= 19 && slot <= 22) nlerp4(p, p, q[18], g_drv.foot_r);             /* 0x8c0f8878 */
    if (slot >= 15 && slot <= 18) nlerp4(p, p, q[18], g_drv.foot_l);             /* 0x8c0f88c8 */
    nlerp4(p, q[19], p, g_drv.ground);                                           /* 0x8c0f8900 */
    *qx = p[0]; *qy = p[1]; *qz = p[2]; *qw = p[3];
}

/* (1995) root translation of the mixed pose, less pose 0's */
static void rider_root_shift(const GameObject *obj, float out[3])
{
    if (!bike_posemix() || !obj->anim || obj->anim->clip_count < 20) return;
    float L = bike_drive_pose_L(&g_drv), K = bike_drive_pose_K(&g_drv), V = g_drv.pose_fwd;
    const char *pf = getenv("HH_BIKE_POSE_FORCE"); float fa, fb, fc;
    if (pf && sscanf(pf, "%f:%f:%f", &fa, &fb, &fc) == 3) { L = fa; K = fb; V = fc; }
    int l = L < 0.0f, k = K < 0.0f;
    const int ix[10] = { 0, 1 + l, 9, 10 + l, 7 + k, (k ? 5 : 3) + l, 16 + k, (k ? 14 : 12) + l, 19, 0 };
    const float *t[10];
    for (int i = 0; i < 10; i++) if (!(t[i] = obj->anim->clips[ix[i]].pos_tracks)) return;
    L = fabsf(L); K = fabsf(K);
    for (int a = 0; a < 3; a++) {
#define MIX(x, y, w) ((x) + ((y) - (x)) * (w))
        float s = MIX(MIX(t[0][a], t[1][a], L), MIX(t[2][a], t[3][a], L), V);
        float n = MIX(MIX(t[4][a], t[5][a], L), MIX(t[6][a], t[7][a], L), V);
        out[a] = MIX(t[8][a], MIX(s, n, K), g_drv.ground) - t[9][a];
#undef MIX
    }
}

/* (1421) seat offset of the rider. HH_BIKE_SEAT_OLD=1 = none, HH_BIKE_SEAT_NODE=1 = the bike's seat node ((1421)). */
/* (1623) obj is the ridden bike itself */
int bike_is_vehicle(const GameObject *obj)
{
    if (!obj || !bike_active()) return 0;
    return bike_obj(g.vehicle) == obj;
}

/* (1622) the bike the rider sits on, for object.c's seat-node follow */
const GameObject *bike_ridden_by(const GameObject *rider)
{
    if (!g_rider || rider != g_rider || !bike_active()) return NULL;
    return bike_obj(g.vehicle);
}

/* (1640) FUN_8c087354 fragt nur den Fahrzeugsatz (G_8c2e156c != 0), nicht
 * den Spielmodus: im Pausenmenue ist der Modus nicht 6. */
const GameObject *bike_vehicle_of_rider(const GameObject *rider)
{
    if (!rider || !g_rider || rider != g_rider || g.vehicle < 0) return NULL;
    return bike_obj(g.vehicle);
}

int bike_rider_seat_offset(const GameObject *obj, float out[3])
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BIKE_SEAT_OLD"); old = (e && e[0] == '1'); }
    if (old || !g_rider || obj != g_rider || !bike_active()) return 0;
    static int node = -1;
    if (node < 0) { const char *e = getenv("HH_BIKE_SEAT_NODE"); node = (e && e[0] == '1'); }
    if (node) { out[0] = 0.4f; out[1] = 0.0f; out[2] = 40.3f; return 1; }
    /* (1995) FUN_8c042294: rider = bike x (0, 93, 30 behind).  The mixed pose
     * then shifts the root by its own translation less Straight's (0x8c0f85a0
     * .. 0x8c0f8aa2, the weights of the bones, no foot term).  The rider's files
     * look along -z, so 30 behind is +z; the shift is in the same space and
     * keeps the hands on the bar (the DC's own chain: 10 units at most over
     * the lean poses, 20..47 with a sign turned). */
    float d[3] = { 0.0f, 0.0f, 0.0f };
    rider_root_shift(obj, d);
    const AOBModel *m = obj->aob_model;
    int rn = m ? m->slot_to_node[0] : -1;
    float hip = (m && rn >= 0 && rn < m->node_count) ? m->nodes[rn].local_matrix[7] : 93.0f;
    out[0] = d[0]; out[1] = 93.0f + d[1] - hip; out[2] = 30.0f + d[2];
    return 1;
}

/* The rider's pose from the preloaded bike set (API[242]). */
static void rider_pose(GameObject *rider, float throttle)
{
    rider_clips(rider);
    g_rider = rider;
    const char *name;
    float s = g.steer_vis;
    /* in the air (the ground snap's fall) the Jump pose; BIKE_LAND when
     * a real fall ends */
    static float peak_fall = 0.0f;
    int airborne = rider->phys_vel_y > 60.0f;
    if (airborne) { if (rider->phys_vel_y > peak_fall) peak_fall = rider->phys_vel_y; }
    else if (land_rom() && peak_fall > 0.0f) {
        /* (1303) slot 14 on satz+0x1a8, 0x8c0f615e..0x8c0f61f2: on the tick
         * the bike touches down (satz+0x178 was airborne, +0x170 is not)
         * and only if the emitter is silent (FUN_8c0d4bdc), at
         * 0.6 * clamp01(satz+0x94 / -30) -- the vertical speed per tick.
         * The port's fall speed is per second; per 1/60 s stands in. */
        static int land = -1;
        float vol = peak_fall / 60.0f / 30.0f; if (vol > 1.0f) vol = 1.0f; vol *= 0.6f;
        if (land < 0 || !pos_audio_emitter_playing(land))
            land = pos_audio_emitter_start("Bike\\BIKE_LAND", rider->pos[0], rider->pos[1], rider->pos[2], 2000.0f, 10000.0f, vol, 0, 1);   /* (1978) as all 15 bike emitters, 0x8c0fa124..0x8c0fa2ca */
        if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Landung: Fall %.0f/s -> Landeklang %.2f\n", peak_fall, vol);
        peak_fall = 0.0f;
    } else if (!land_rom() && peak_fall > 250.0f) {
        pos_audio_emitter_start("Bike\\BIKE_LAND", rider->pos[0], rider->pos[1], rider->pos[2], 300.0f, 6000.0f, 1.0f, 0, 1);
        peak_fall = 0.0f;
    } else peak_fall = 0.0f;
    g_drv.airborne = airborne;
    if (bike_posemix()) {
        /* (912) Die Mischung ersetzt die Clipwahl: ein fester Grundclip,
         * bike_rider_bone() setzt jeden Knochen. */
        if (rider->anim && rider->anim_clip != 0) { rider->anim_clip = 0; rider->anim_time = 0.0f; }
        static int tr = -1, n = 0;
        if (tr < 0) tr = getenv("HH_BIKE_POSE_TRACE") ? 1 : 0;
        if (tr && (n++ % 30) == 0)
            fprintf(stderr, "[bike] Posenmischung v %.0f L %.2f K %.2f Vorbeugen %.2f Fuesse %.2f/%.2f Boden %.2f\n", g_drv.v,
                    bike_drive_pose_L(&g_drv), bike_drive_pose_K(&g_drv), g_drv.pose_fwd,
                    g_drv.foot_r, g_drv.foot_l, g_drv.ground);
        return;
    }
    char buf[64];
    if (airborne)                    name = "Jump";
    else if (fabsf(g.speed) < 30.0f) name = "BothFeetOnGround";
    else {
        /* (734) Das Posenfeld ist ein 3x3: Haltung x Drehung x NEIGUNG.
         * Bisher nahm der Port nur sechs der zwanzig geladenen Posen --
         * die Neigungsachse blieb ungenutzt, obwohl alle neun Namen je
         * Haltung als `.AIA` neben dem Modell liegen.
         *
         * Die DREHUNG ist der Lenkeinschlag, das ist belegt (der Name
         * sagt es). Die NEIGUNG fuehrt der Port mit `s * k` -- demselben
         * geschwindigkeitsskalierten Lenkwert, aus dem er schon die
         * sichtbare Schraeglage `bike->rot[2]` baut. Das ist eine
         * PORT-Entscheidung: wo der DC seine 3x3-Gewichte bildet, ist
         * nicht gefunden (FUN_8c10c266, der einzige Leser der Posenliste,
         * haengt am Heldencontroller 0x8c1067fe und laeuft nur in Modus 5)
         * -- siehe todo.md (734). */
        float kk = fabsf(g.speed) / BK_YAW_SPEED; if (kk > 1.0f) kk = 1.0f;
        float lean = s * kk;
        if (bike_rom() && g_drv.lock > 0.0f) {
            /* (910) die Gewichte der DC-Posenmischung: Drehung = Lenkanteil
             * +0x24/Anschlag (Stapel 0x154), Neigung = +0x2c/35 Grad (0x150).
             * Die Schwellen 0,3/0,5 der Einzelclipwahl bleiben Port. */
            s = g_drv.steer / g_drv.lock;
            lean = g_drv.lean / 0.6108652f;
        }
        const char *base = (throttle > 0.1f) ? "Forward" : "Straight";
        const char *turn = (s >  0.3f) ? "TurnRight" : (s < -0.3f ? "TurnLeft" : "");
        const char *lnm  = (lean >  0.5f) ? "LeanRight" : (lean < -0.5f ? "LeanLeft" : "");
        snprintf(buf, sizeof buf, "%s%s%s", base, turn, lnm);
        name = buf;
        if (clip_index(rider, name) < 0) {          /* Neigung weglassen */
            snprintf(buf, sizeof buf, "%s%s", base, turn);
            if (clip_index(rider, buf) < 0) snprintf(buf, sizeof buf, "%s", base);
            name = buf;
        }
    }
    int idx = clip_index(rider, name);
    if (idx < 0 || idx == rider->anim_clip) return;
    {   static int tr = -1;
        if (tr < 0) tr = getenv("HH_BIKE_TEST") ? 1 : 0;
        if (tr) fprintf(stderr, "[bike] Fahrerpose '%s' (Lenkwert %.2f, Tempo %.0f)\n",
                        name, s, g.speed);
    }
    obj_blend_to_clip(rider, idx);
}

/* (918) Die Ausweispruefung vor dem Tor, FUN_8c0c9930 0x8c0c9968..0x8c0c9dc0:
 * t = ms seit API[518]. Tafel (FUN_8c0c5d1c, mittenbezogen, w = Groesse):
 * gate_back (0, 0, 1,1), logo (0, 20, 1,0), 24 Anzeigen bei x -152 + 13 i,
 * y 70,1, Helligkeitsbyte 127 sobald t > i*4000/24, sonst 10. Texte
 * (FUN_8c0e8460, Font_Estile, x 155): y 165 "ID CHECK..." (String 40), ab
 * 1667 ms y 190 "JACK WADE", ab 3333 ms y 215 "%s %s" = String 39 + Stufe
 * (0x8c13ebdc: None/C/B/A/AAA; Rennen -1 -> String 154), ab 4000 ms y 255
 * String 38 weiss (frei) bzw. 37 rot (gesperrt). Klang: RSCHECKL-Schleife
 * waehrend der Pruefung, ab 4000 ms aus und einmal RSCHECKP bzw. RSCHECKF
 * (FUN_8c0d6698(…, 0, 0,3)). */
static HudSprite g_gate_back, g_gate_logo, g_gate_ind;
static int g_gate_assets, g_gate_hooked, g_gate_loop = -1, g_gate_said, g_gate_check_on;
static const char *const k_gate_level[6] = { "None", "C", "B", "A", "AAA", "AAA" };   /* 0x8c13ebdc */

void bike_gate_assets_init(void)
{
    if (g_gate_assets) return;
    g_gate_assets = 1;
    int a = hud_sprite_load(&g_gate_back, RACE_GATE_SPRITE_BACK);
    int b = hud_sprite_load(&g_gate_logo, RACE_GATE_SPRITE_LOGO);
    int c = hud_sprite_load(&g_gate_ind,  RACE_GATE_SPRITE_IND);
    fprintf(stderr, "[bike] Torpruefung: Sprites gate_back %s, logo %s, indicator %s\n",
            a ? "ja" : "FEHLT", b ? "ja" : "FEHLT", c ? "ja" : "FEHLT");
}

static void gate_text(float x, float y, unsigned argb, const char *s)
{
    int vw = 640, vh = 480; float px, py, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, x, y, PM_ALIGN_L, 0.0f, &px, &py, &sc);
    ui_text_draw_scaled("font_estile", px, py, sc, argb, s);
}

static void gate_overlay(void)
{
    int t = race_gate_check_ms();
    if (t < 0 || !bike_active()) return;
    const RaceGate *rg = race_gate_state();
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float rx, ry, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &rx, &ry, &hox, &hoy);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glTranslatef(hox, hoy, 0.0f);
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    hud_sprite_draw(&g_gate_back, 320.0f * rx, 240.0f * ry, 1.1f * ry, 0xffffffffu);
    hud_sprite_draw(&g_gate_logo, 320.0f * rx, (240.0f + 20.0f) * ry, 1.0f * ry, 0xffffffffu);
    for (int i = 0; i < RACE_GATE_INDICATORS; i++) {
        /* 0x8c0c9aca / 0x8c0c9aec: das ALPA-Byte des Unterobjekts (926) wird
         * UEBERSCHRIEBEN -- 127 oder 10 statt der 38 aus der Datei */
        g_gate_ind.alpa_set = 1;
        g_gate_ind.alpa_value = (float)t > (float)i * 4000.0f / 24.0f ? 127 : 10;
        float x = -165.0f + 13.0f * (float)(i + 1);
        hud_sprite_draw(&g_gate_ind, (320.0f + x) * rx, (240.0f + 70.1f) * ry, 1.0f * ry, 0xffffffffu);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    const char *s40 = locale_table_row("String_Collection", 40);
    gate_text(155.0f, 165.0f, 0xffffffffu, s40 ? s40 : "ID CHECK...");
    if ((float)t > 1666.667f) gate_text(155.0f, 190.0f, 0xffffffffu, "JACK WADE");
    if ((float)t > 3333.333f) {
        const char *s39 = locale_table_row("String_Collection", 39);
        const char *lv = rg->race_index == -1 ? locale_table_row("String_Collection", 154)
                       : (rg->race_index >= 0 && rg->race_index < 5 ? k_gate_level[rg->race_index + 1] : "?");
        char buf[96];
        snprintf(buf, sizeof buf, "%s %s", s39 ? s39 : "ACCESS LEVEL", lv ? lv : "None");
        gate_text(155.0f, 215.0f, 0xffffffffu, buf);
    }
    if ((float)t > 4000.0f) {
        const char *ok = locale_table_row("String_Collection", rg->unlocked ? 38 : 37);
        gate_text(155.0f, 255.0f, rg->unlocked ? 0xffffffffu : 0xffff0000u,
                  ok ? ok : (rg->unlocked ? "ACCESS GRANTED" : "ACCESS DENIED"));
    }
}

/* Je Bild der Pruefung: Klaenge und Meldung. */
static void gate_check_tick(const GameObject *player)
{
    int t = race_gate_check_ms();
    bike_gate_assets_init();
    if (!g_gate_hooked) { g_gate_hooked = 1; kmyAddOverlayHook(gate_overlay); }
    if (!g_gate_check_on) {
        g_gate_check_on = 1; g_gate_said = 0;
        if (g_gate_loop < 0)
            g_gate_loop = pos_audio_emitter_start(RACE_GATE_SND_LOOP, player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, 1.0f, 1, 1);
        fprintf(stderr, "[bike] Torpruefung beginnt (Rennen %d, %s)\n", race_gate_state()->race_index,
                race_gate_state()->unlocked ? "frei" : "gesperrt");
    }
    if (t > 4000 && !g_gate_said) {
        g_gate_said = 1;
        if (g_gate_loop >= 0) { pos_audio_emitter_free(g_gate_loop); g_gate_loop = -1; }   /* FUN_8c0d4b9c */
        pos_audio_emitter_start(race_gate_state()->unlocked ? RACE_GATE_SND_P : RACE_GATE_SND_F,
                                player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, 0.3f, 0, 1);
        fprintf(stderr, "[bike] Torpruefung: %s bei %d ms\n", race_gate_state()->unlocked ? "ACCESS GRANTED" : "ACCESS DENIED", t);
    }
}

/* (700) The start gate's tick, FUN_8c0c9930 (race_gate.h) driven: the
 * DC steers the vehicle to the gate target itself ("Fahrzeugziel =
 * 0x8c270d58, Ort mitfuehren") and fades before the scene change; locked,
 * it fades out, puts the vehicle back to the block point with the given
 * heading and fades in.  Returns 1 while the gate owns the ride. */
static int gate_drive(GameObject *player, float dt)
{
    const RaceGate *rg = race_gate_state();
    if (!rg || !rg->active) return 0;
    g_expect_valid = 0;                                   /* the gate moves him: no wall verdict */
    /* (1931) FUN_8c0c9930 counts its frames once a hero tick (30 a second), and so do
     * the fades it starts; the port stepped it once a picture: put back to the
     * block point at 146/255 of the fade, and through an open gate half the way.
     * HH_GATE_FAST=1 = alt. */
    static int fast = -1; static float acc = 1.0f; static RaceGatePhase last = RACE_GATE_IDLE;
    if (fast < 0) { const char *e = getenv("HH_GATE_FAST"); fast = e && e[0] == '1'; }
    RaceGatePhase ph;
    if (fast || race_gate_check_ms() >= 0) { ph = race_gate_step(); acc = 0.5f; }
    else {
        acc += dt * bike_tick_hz();
        if (acc >= 0.999f) { acc -= 1.0f; if (acc < 0.0f) acc = 0.0f; ph = race_gate_step(); }
        else ph = last == RACE_GATE_FLY ? RACE_GATE_FLY : RACE_GATE_WAIT;
    }
    last = ph;
    if (ph != RACE_GATE_CHECK && g_gate_check_on) {
        g_gate_check_on = 0;
        if (g_gate_loop >= 0) { pos_audio_emitter_free(g_gate_loop); g_gate_loop = -1; }
    }
    switch (ph) {
    case RACE_GATE_CHECK:
        /* (918) die Pruefung: das Rad haelt unter eigener Physik an,
         * bike_tick setzt Gas 0 / Bremse 1 (0x8c0c9996..0x8c0c99a8) */
        gate_check_tick(player);
        g_expect_valid = 1;
        return 0;
    case RACE_GATE_OPEN: {
        GameObject *gate = bike_obj(rg->gate_obj);
        if (gate) gate->flags &= ~OBJ_FLAG_VISIBLE;          /* FUN_8c0204e8(tor, 0) */
        fprintf(stderr, "[bike] gate open: race %d, through to '%s'\n", rg->race_index, rg->next_scene);
        break;
    }
    case RACE_GATE_FLY: {
        /* toward the gate target at the launch speed (100/tick = 3000 u/s) */
        float dx = rg->dest[0] - player->pos[0], dz = rg->dest[2] - player->pos[2];
        if (dx * dx + dz * dz > 100.0f) player->rot[1] = obj_yaw_for_direction(dx, dz);
        g.speed = 3000.0f;
        break;
    }
    case RACE_GATE_FADE:
        screen_fade_start(0, 10, 1);                          /* FUN_8c070114(0, 1, 10) */
        break;
    case RACE_GATE_SCENE:
        /* S14_FA hands API[516] the scene name from an instance variable
         * (A192) no instruction of the script ever writes -- it arrives
         * empty here; where the DC fills it is not found.  An empty name
         * ends the gate without a change. */
        if (rg->next_scene[0]) {
            fprintf(stderr, "[bike] gate: scene change to '%s'\n", rg->next_scene);
            asb_request_level_change(rg->next_scene);
        } else {
            fprintf(stderr, "[bike] gate: no scene name from the script -- the ride goes on\n");
            screen_fade_start(0, 10, 0);
        }
        race_gate_reset();
        bike_input_unlock();                                  /* FUN_8c0c9930: DAT_8c151d18 = 0 */
        return 1;
    case RACE_GATE_DENY:
        screen_fade_start(0, 10, 1);
        fprintf(stderr, "[bike] gate locked: race %d beyond the tier\n", rg->race_index);
        break;
    case RACE_GATE_RESPAWN:
        player->rot[1] = rg->heading;
        obj_set_pos(player, rg->dest[0], rg->dest[1], rg->dest[2]);
        player->phys_last_safe_valid = 0;
        g.speed = 0.0f;
        screen_fade_start(0, 10, 0);
        race_gate_reset();
        bike_input_unlock();                                  /* FUN_8c0c9930: DAT_8c151d18 = 0 */
        return 1;
    default: break;
    }
    /* the ride continues under the gate's hand: position along the facing */
    float fx, fz;
    obj_forward_from_yaw(player->rot[1], &fx, &fz);
    player->pos[0] += fx * g.speed * dt;
    player->pos[2] += fz * g.speed * dt;
    GameObject *bike = bike_obj(g.vehicle);
    if (bike) { obj_set_pos(bike, player->pos[0], player->pos[1], player->pos[2]); bike->rot[1] = player->rot[1]; }
    return 1;
}


/* (731) Die Daempfung des DC aus dem Aufprallwinkel (0 = frontal,
 * 1 = streifend). Siehe den Block bei BK_HIT_GRAZE. */
float bike_impact_damping(float ang)
{
    float d = (ang >= BK_HIT_GRAZE)
            ? BK_HIT_GRAZE_BASE + BK_HIT_GRAZE_SLOPE * (ang - BK_HIT_GRAZE_MID)
            : BK_HIT_HARD;
    return d > 1.0f ? 1.0f : d;
}

/* (922) API[210] = FUN_8c024c1c: drei Schuebe * pi/180 (DAT_8c024c60)
 * nach satz+0x118 (Rolle, Schub 1), +0x114 (Kurs, Schub 2), +0x110 (Nick,
 * Schub 3). Wird im naechsten Takt uebernommen; Nick und Rolle rechnet der
 * Takt danach ohnehin neu (Radauflagen (913), Lenkung (910)). */
static struct { int pending; float pitch, yaw, roll; } g_orient;

void bike_set_orientation(float pitch, float yaw, float roll)
{
    g_orient.pending = !(getenv("HH_BIKE_API210") && getenv("HH_BIKE_API210")[0] == '0');   /* Kontrollarm */
    g_orient.pitch = pitch; g_orient.yaw = yaw; g_orient.roll = roll;
    fprintf(stderr, "[bike] API[210]: Nick %.3f Kurs %.3f Rolle %.3f (rad)%s\n", pitch, yaw, roll,
            bike_active() ? "" : " -- kein Motorrad, gemerkt");
}

int bike_tick(GameObject *player, float dt, float throttle, float brake, float steer)
{
    {   /* (1418) Spielsitzung: Lage alle 2 s ins Protokoll (Absturzstellen finden) */
        static float acc = 0.0f;
        acc += dt;
        if (acc >= 2.0f && player) {
            acc = 0.0f;
            fprintf(stderr, "[bike] Lage (%.0f, %.0f, %.0f) Kurs %.2f, %.0f km/h, Stick %+.2f Gas %.2f Lenkwinkel %+.1f\n",
                    player->pos[0], player->pos[1], player->pos[2], player->rot[1], g_drv.v,
                    steer, throttle, g_drv.steer * 57.29578f);
        }
    }
    if (!bike_active() || !player) return 0;
    GameObject *bike = bike_obj(g.vehicle);
    if (!bike) return 0;
    if (g_orient.pending) {
        g_orient.pending = 0;
        player->rot[1] = g_orient.yaw;                    /* satz+0x114, wie RACE_GATE_RESPAWN */
        g_drv.pitch = g_orient.pitch;
        g_drv.roll  = g_orient.roll;
    }
    if (gate_drive(player, dt)) return 1;
    int gate_check = race_gate_check_ms() >= 0;           /* (918) Tor prueft: Pad gesperrt */
    /* HH_BIKE_TEST=1: full throttle from display frame 400, steering
     * left for a second at 700 (a headless ride). */
    {
        static int test = -1, frame = 0;
        if (test < 0) { const char *e = getenv("HH_BIKE_TEST"); test = e ? atoi(e) : 0; }
        if (test) {
            /* =1: straight on from frame 400, a second of left at 700;
             * =2: a quarter turn right first (400..455), then straight. */
            frame++;
            if (frame >= 400 && !(test == 4 && frame >= 520) && !getenv("HH_BIKE_HOLD")) throttle = 1.0f;   /* =4: coast after 520; HH_BIKE_HOLD: stehen */
            steer = 0.0f;
            if (test == 13 && frame >= 400) brake = 1.0f;          /* (2007) throttle and brake: spin the rear wheel */
            if (test == 1 && frame >= 700 && frame < 760) steer = -1.0f;
            if (test == 11 && frame == (getenv("HH_BIKE_TEST_FRAME") ? atoi(getenv("HH_BIKE_TEST_FRAME")) : 400)) {   /* (1617) frontal auf Verkehrsauto 0 */
                GameObject *car = traffic_object(0);
                if (car) {
                    float fx, fz; obj_forward_from_yaw(car->rot[1], &fx, &fz);
                    float td = getenv("HH_BIKE_TEST_DIST") ? (float)atof(getenv("HH_BIKE_TEST_DIST")) : 800.0f;   /* (1631) */
                    player->pos[0] = car->pos[0] + fx * td; player->pos[2] = car->pos[2] + fz * td;
                    if (getenv("HH_BIKE_TEST_SIDE")) { player->pos[0] = car->pos[0] - fz * 900.0f; player->pos[2] = car->pos[2] + fx * 900.0f; }
                    player->pos[1] = car->pos[1];
                    player->rot[1] = obj_yaw_for_direction(car->pos[0] - player->pos[0], car->pos[2] - player->pos[2]);
                    fprintf(stderr, "[bike_car] Test: Motorrad (%.0f %.0f) vor Auto (%.0f %.0f)\n", player->pos[0], player->pos[2], car->pos[0], car->pos[2]);
                }
            }
            if (test == 14 && frame >= 250 && frame % 12 == 0) {
                /* (2009) sideswipes: beside the traffic cars in turn, about 15 off the
                 * flank, at 200 km/h, 4..40 degrees towards it, both sides */
                static int k; int nt = traffic_count(); GameObject *car = NULL;
                for (int q = 0; q < nt && !car; q++) { GameObject *c = traffic_object((k + q) % nt); if (c && (c->flags & OBJ_FLAG_ACTIVE) && c->aob_model) car = c; }
                if (car) {
                    float cx, cz; obj_forward_from_yaw(car->rot[1], &cx, &cz);
                    float side = (k & 1) ? 1.0f : -1.0f, ang = (4.0f + 4.0f * (float)((k / 2) % 10)) * 0.0174533f;
                    float ox = -cz * side, oz = cx * side;
                    player->pos[0] = car->pos[0] + ox * 165.0f; player->pos[1] = car->pos[1]; player->pos[2] = car->pos[2] + oz * 165.0f;
                    player->rot[1] = obj_yaw_for_direction(cx * cosf(ang) - ox * sinf(ang), cz * cosf(ang) - oz * sinf(ang));
                    g.speed = 200.0f / BK_KMH_PER_UPS;
                    fprintf(stderr, "[streif] %d '%s' Seite %+.0f Winkel %.0f\n", k, car->name, side, ang / 0.0174533f);
                }
                k++;
            }
            if (test == 12 && frame == (getenv("HH_BIKE_TEST_FRAME") ? atoi(getenv("HH_BIKE_TEST_FRAME")) : 400)) {
                /* (1621) vor den ersten Geist (Huelle, sichtbar, NICHT aktiv, abseits des Ursprungs) */
                const ObjectManager *mm = objman_get_global();
                for (int q = 0; q < mm->count; q++) { const GameObject *g = mm->slots[q];
                    if (!g || !g->aob_model || g->aob_model->hull_count <= 0 || !(g->flags & OBJ_FLAG_VISIBLE) || (g->flags & OBJ_FLAG_ACTIVE)) continue;
                    if (fabsf(g->pos[0]) + fabsf(g->pos[2]) < 1.0f) continue;
                    player->pos[0] = g->pos[0] + 700.0f; player->pos[1] = g->pos[1]; player->pos[2] = g->pos[2];
                    player->rot[1] = obj_yaw_for_direction(-1.0f, 0.0f);
                    fprintf(stderr, "[bike_car] Test 12: vor Geist %d '%s' (%.0f %.0f %.0f)\n", q, g->name, g->pos[0], g->pos[1], g->pos[2]);
                    break; }
            }
            if (test == 2 && frame >= 400 && frame < 456) steer = 1.0f;
            {   /* (1423) HH_BIKE_STEER_AT="<bild>:<bilder>:<wert>" -- lenken im Test */
                const char *se = getenv("HH_BIKE_STEER_AT"); int f0, n0; float sv;
                if (se && sscanf(se, "%d:%d:%f", &f0, &n0, &sv) == 3 && frame >= f0 && frame < f0 + n0) {
                    steer = sv;
                    if (frame == f0) fprintf(stderr, "[bike] STEER_AT: Motorradbild %d = Spielbild %ld\n", frame, (long)kmyGetFrameCount());
                }
            }
            /* (1406) =10: Wegprobe -- kein Gas, immer bremsen (Stillstand) */
            if (test == 10) { throttle = 0.0f; brake = 1.0f; }
            /* =6: einmal die Daempfungskurve ausdrucken statt fahren */
            if (test == 6 && frame == 1) {
                static const float probe[] = { 0.0f, 0.38f, 0.5f, 0.69f, 0.7f, 0.85f, 0.9f, 1.0f };
                fprintf(stderr, "[bike] Aufprallkurve (Schwelle %.2f):\n", BK_HIT_GRAZE);
                for (unsigned i = 0; i < sizeof probe / sizeof probe[0]; i++)
                    fprintf(stderr, "  Winkel %.2f (%2.0f Grad) -> Daempfung %.3f\n",
                            probe[i], probe[i] * 90.0, bike_impact_damping(probe[i]));
            }
            /* =3: from the race's start banner, facing its heading (the DC's
             * start heading points at checkpoint 0: 3pi/2 -> +x for C-1) */
            /* =5:x:z:yaw -- set down there at frame 300, full throttle from 400 */
            if (test == 5 && frame == 300) {
                float x = 0, z = 0, yaw = 0, y0 = -1e9f;
                sscanf(getenv("HH_BIKE_TEST"), "5:%f:%f:%f:%f", &x, &z, &yaw, &y0);
                float y = player->pos[1];
                if (y0 > -1e8f) y = y0;
                else if (!asw_ground_probe(x, 400.0f, z, &y, NULL)) asb_ground_height(x, z, &y);
                obj_set_pos(player, x, y + 5.0f, z);
                player->rot[1] = yaw; player->phys_last_safe_valid = 0;
                fprintf(stderr, "[bike] test: set down at (%.0f, %.0f, %.0f) yaw %.2f\n", x, y, z, yaw);
                if (getenv("HH_BIKE_TIER")) {             /* the story tier (flag 12) the gates compare against */
                    asb_numbered_flag_write(12, atoi(getenv("HH_BIKE_TIER")));
                    fprintf(stderr, "[bike] test: tier flag 12 = %d\n", asb_numbered_flag_query(12));
                }
            }
            /* =7: (914) Testautopilot ab Bild 400 -- lenkt auf das naechste
             * offene Ziel, Vollgas, bremst bei mehr als 0,6 rad Abweichung
             * ueber 80 km/h. Die Lenkrichtung je Arm: ROM += Kurs, alt -=. */
            if (test == 7 && frame >= 400) {
                float t[3];
                if (race_track_next_target(t)) {
                    float want = obj_yaw_for_direction(t[0] - player->pos[0], t[2] - player->pos[2]);
                    float dlt = want - player->rot[1];
                    while (dlt > 3.14159265f) dlt -= 6.2831853f;
                    while (dlt < -3.14159265f) dlt += 6.2831853f;
                    steer = (bike_rom() ? 1.0f : -1.0f) * dlt * 3.0f;
                    throttle = 1.0f;
                    if (fabsf(dlt) > 0.6f && bike_kmh() > 80) { throttle = 0.0f; brake = 1.0f; }
                } else { throttle = 0.0f; brake = 1.0f; }
            }
            /* =8: (917) das Fahrstueck aus S14_FA Zone 159 direkt ausloesen
             * (API[519](18142, 173, -51673) ueber race_gate_launch). */
            /* =9[:rennen]: (918) das Starttor direkt: API[518](rennen, 0) und
             * API[516](-1, 2000 voraus, 0, "") -- die Ausweispruefung sehen. */
            if (test == 9 && frame == 300) {
                int race = 0; sscanf(getenv("HH_BIKE_TEST"), "9:%d", &race);
                float fx9, fz9; obj_forward_from_yaw(player->rot[1], &fx9, &fz9);
                float dst[3] = { player->pos[0] + fx9 * 2000.0f, player->pos[1], player->pos[2] + fz9 * 2000.0f };
                int ok = race_gate_begin(race, 0);
                race_gate_pass(-1, dst, 0, "");
                fprintf(stderr, "[bike] test: Tor fuer Rennen %d ausgeloest -> %s\n", race, ok ? "frei" : "gesperrt");
            }
            if (test == 8 && frame == 300) {          /* vor das Ziel, wo die Strecke frei ist */
                float y = player->pos[1];
                if (!asw_ground_probe(18142.0f, 400.0f, -46000.0f, &y, NULL)) asb_ground_height(18142.0f, -46000.0f, &y);
                obj_set_pos(player, 18142.0f, y + 5.0f, -46000.0f);
                player->rot[1] = 0.0f; player->phys_last_safe_valid = 0;
            }
            if (test == 8 && frame == 302) {
                float tgt[3] = { 18142.0f, 173.0f, -51673.0f };
                race_gate_launch(tgt);
            }
            if (test == 8 && frame >= 400) { throttle = 0.0f; steer = 0.0f; }   /* das Pad zaehlt nicht */
            if ((test == 3 || test == 4 || test == 7) && frame == 300) {
                const RaceTrackDef *d = race_track_def(race_track_race());
                if (d) {
                    float y = player->pos[1];
                    asw_ground_probe(d->start[0], 400.0f, d->start[2], &y, NULL);
                    obj_set_pos(player, d->start[0], y + 5.0f, d->start[2]);
                    player->rot[1] = d->start_heading;
                    player->phys_last_safe_valid = 0;
                    fprintf(stderr, "[bike] test: at the start banner (%.0f, %.0f, %.0f) heading %.2f\n", d->start[0], y, d->start[2], d->start_heading);
                }
            }
            if (frame % 120 == 0)
                fprintf(stderr, "[bike] test: frame %d at (%.0f, %.0f, %.0f) %d km/h gear %d\n",
                        frame, player->pos[0], player->pos[1], player->pos[2], bike_kmh(), bike_gear());
        }
    }
    /* (917) solange die Sperre steht, liest der DC das Pad nicht
     * (0x8c04d064): FUN_8c0ca0d4 liefert die Achsen -- auch gegen das
     * Testgeschirr oben. */
    if (g_veh.lock && !(getenv("HH_BIKE_AUTOPILOT") && getenv("HH_BIKE_AUTOPILOT")[0] == '0')) {
        if (g_veh.aim) {                                     /* FUN_8c0ca04c: 0x8c2e1680 = Winkel zum Ziel */
            g_veh.aim = 0;
            player->rot[1] = obj_yaw_for_direction(g_veh.target[0] - player->pos[0], g_veh.target[2] - player->pos[2]);
        }
        vehicle_autopilot(player, &throttle, &brake, &steer);
        /* PORT-NOTAUSGANG, nicht ROM: haelt die Kollision des Ports das
         * gesperrte Rad 3 s lang fest (< 50 Einheiten), erreicht es die
         * freigebende Zone (API[513]) nie -- ein Soft-Lock (769). Dann
         * loest der Port die Sperre selbst und sagt es. */
        {
            float ex = player->pos[0] - g_veh.still_at[0], ez = player->pos[2] - g_veh.still_at[2];
            if (ex * ex + ez * ez > 50.0f * 50.0f) {
                g_veh.still_t = 0.0f;
                g_veh.still_at[0] = player->pos[0]; g_veh.still_at[2] = player->pos[2];
            } else if ((g_veh.still_t += dt) > 3.0f) {
                fprintf(stderr, "[bike] Fahrstueck haengt bei (%.0f, %.0f), %.0f vor dem Ziel -- Port-Notausgang: Sperre geloest\n",
                        player->pos[0], player->pos[2],
                        sqrtf((g_veh.target[0] - player->pos[0]) * (g_veh.target[0] - player->pos[0]) +
                              (g_veh.target[2] - player->pos[2]) * (g_veh.target[2] - player->pos[2])));
                g_veh.lock = 0;
            }
        }
        static int tr = -1, n = 0;
        if (tr < 0) tr = getenv("HH_BIKE_TEST") ? 1 : 0;
        if (tr && (n++ % 60) == 0)
            fprintf(stderr, "[bike] Fahrstueck: %.0f km/h, Gas %.1f Bremse %.1f, Ort (%.0f, %.0f)\n",
                    g_drv.v, throttle, brake, player->pos[0], player->pos[2]);
    }
    if (gate_check) { throttle = 0.0f; brake = 1.0f; steer = 0.0f; }   /* FUN_8c0c9930: ax0 0, ax1 1 */
    throttle = throttle < 0.0f ? 0.0f : (throttle > 1.0f ? 1.0f : throttle);
    brake    = brake < 0.0f ? 0.0f : (brake > 1.0f ? 1.0f : brake);
    steer    = steer < -1.0f ? -1.0f : (steer > 1.0f ? 1.0f : steer);

    /* speed */
    if (bike_rom()) {
        /* (908) Der DC fuehrt Rueckwaerts auf einer eigenen Achse
         * (0x8c23ecb8, bis -3 km/h); der Port legt sie auf die Bremse im
         * Stand, damit das Rad von einer Wand wegkommt. */
        float rev = 0.0f, brk = brake;
        /* nur am Pad: bei Torpruefung und Fahrstueck kommen die Achsen
         * vom DC selbst, die Rueckwaertsachse bleibt dort 0 (918) */
        if (!gate_check && !g_veh.lock && throttle == 0.0f && brake > 0.0f && g_drv.v <= 1.0f) { rev = brake; brk = 0.0f; }
        g_drv.v = g.speed * BK_KMH_PER_UPS;          /* Wanddaempfung und API[211] wirken auf g.speed */
        g_rom_yaw = bike_drive_frame(&g_drv, throttle, brk, rev, steer, dt);
        g.speed = g_drv.v / BK_KMH_PER_UPS;
        {   /* (1299) HH_BIKE_TEST: the skill-point counter every 5 s */
            static int sp = -1, sn = 0;
            if (sp < 0) sp = getenv("HH_BIKE_TEST") ? 1 : 0;
            if (sp && (++sn % 300) == 0)
                fprintf(stderr, "[bike] Punkte %.1f / %.0f (Ziel %d), %.0f km/h\n", skillpoint_hud_value(),
                        skillpoint_hud_target(), skillpoint_hud_goal_reached(), g_drv.v);
        }
        static int tr = -1, n = 0;
        if (tr < 0) tr = getenv("HH_BIKE_DRIVE_TRACE") ? 1 : 0;
        if (tr && (n++ % 30) == 0)
            fprintf(stderr, "[bike_drive] %.1f km/h Gang %d U/min %.0f Kupplung %.2f Schlupf %.2f Gas %.2f Bremse %.2f Lenkung %.1f/%.1f Grad Kurs %.3f\n",
                    g_drv.v, g_drv.gear + 1, bike_drive_rpm_display(&g_drv), g_drv.clutch, g_drv.slip, throttle, brake,
                    g_drv.steer * 57.29578f, g_drv.lock * 57.29578f, player->rot[1]);
    } else {
    if (throttle > 0.0f)      g.speed += BK_ACCEL * throttle * dt;
    if (brake > 0.0f) {
        if (g.speed > 0.0f) { g.speed -= BK_BRAKE * brake * dt; if (g.speed < 0.0f) g.speed = 0.0f; }
        else if (g.speed > BK_REVERSE) g.speed -= BK_ACCEL * 0.5f * brake * dt;
    }
    if (throttle == 0.0f && brake == 0.0f) {
        if (g.speed > 0.0f) { g.speed -= BK_DRAG * dt; if (g.speed < 0.0f) g.speed = 0.0f; }
        else if (g.speed < 0.0f) { g.speed += BK_DRAG * dt; if (g.speed > 0.0f) g.speed = 0.0f; }
    }
    if (g.speed > BK_MAX_SPEED) g.speed = BK_MAX_SPEED;
    if (g.speed < BK_REVERSE)   g.speed = BK_REVERSE;
    }

    /* heading: the yaw rate needs speed, and reverses with it */
    float k = fabsf(g.speed) / BK_YAW_SPEED; if (k > 1.0f) k = 1.0f;
    float dir = g.speed < 0.0f ? -1.0f : 1.0f;
    /* (910) Rechts lenkt im Bild nach RECHTS nur mit +=: die Bildfolge
     * 405/440/460 von HH_BIKE_TEST=2 zeigte beim alten `-=` (auch im
     * Kontrollarm) eine Linkskurve -- der Stand-in war seit dem
     * Weltspiegel (661) seitenverkehrt. */
    float yaw_before = player->rot[1];
    {   /* (1419) HH_BIKE_YAW_TRACE: wer schreibt den Kurs zwischen zwei Takten? */
        static int yt = -1; static float last_after = 1e9f; static int fr = 0;
        if (yt < 0) yt = getenv("HH_BIKE_YAW_TRACE") ? 1 : 0;
        fr++;
        if (yt && last_after < 1e8f && fabsf(player->rot[1] - last_after) > 1e-4f)
            fprintf(stderr, "[bike_yaw] Bild %d: Kurs von aussen %.4f -> %.4f\n", fr, last_after, player->rot[1]);
        if (yt) last_after = player->rot[1] + (bike_rom() ? g_rom_yaw : 0.0f);
    }
    if (bike_rom()) player->rot[1] += g_rom_yaw;
    else player->rot[1] -= steer * BK_YAW_RATE * k * dir * dt;
    g.steer_vis += (steer - g.steer_vis) * (dt * 8.0f > 1.0f ? 1.0f : dt * 8.0f);

    /* position along the facing -- and a wall (object.c reverts the
     * position after this tick) takes the speed: what was expected last
     * frame against where he actually is */
    if (g_expect_valid) {
        float ex = player->pos[0] - g_expect[0], ez = player->pos[2] - g_expect[1];
        float want = fabsf(g.speed) * dt;
        if (want > 2.0f && sqrtf(ex * ex + ez * ez) > want * 0.5f) {
            /* (731) Der Winkel entscheidet, nicht der blosse Kontakt.
             * Die Normale kommt aus einem Strahl entlang der Fahrt. */
            float dx0, dz0; obj_forward_from_yaw(player->rot[1], &dx0, &dz0);
            if (g.speed < 0.0f) { dx0 = -dx0; dz0 = -dz0; }
            float a0[3] = { player->pos[0], player->pos[1] + 80.0f, player->pos[2] };
            float b0[3] = { a0[0] + dx0 * 150.0f, a0[1], a0[2] + dz0 * 150.0f };
            /* Ohne Normale gilt der harte Zweig: der Abgleich oben hat
             * bereits festgestellt, dass die Fahrt blockiert wurde -- wer
             * den Winkel nicht messen kann, darf ihn nicht schoenrechnen. */
            float ang = 0.0f;
            ActHit wh;
            if (asb_collision_query_segment(a0, b0, &wh)) {
                float nx = wh.normal[0], nz = wh.normal[2];
                float nl = sqrtf(nx * nx + nz * nz);
                if (nl > 1e-4f) {
                    nx /= nl; nz /= nl;
                    float dp = fabsf(dx0 * nx + dz0 * nz);
                    if (dp > 1.0f) dp = 1.0f;
                    ang = acosf(dp) / 1.5707963f;
                }
            }
            float damp = bike_impact_damping(ang);
            if (ang < BK_HIT_GRAZE && fabsf(g.speed) > 1000.0f)   /* BIKE_CRASH_1 nur frontal */
                pos_audio_emitter_start("Bike\\BIKE_CRASH_1", player->pos[0], player->pos[1], player->pos[2], 300.0f, 6000.0f, 1.0f, 0, 1);
            float before = g.speed;
            /* (1164) the hard branch's rumble, 0x8c041ddc: FUN_8c1154c0(9.5*x, 2)
             * for dv > 40 with x = clamp(.., 0.1..1). The port has no dv per
             * substep: km/h of the speed lost and the sev formula from (731). */
            if (ang < BK_HIT_GRAZE) {
                float dv = fabsf(before) * (1.0f - damp) * BK_KMH_PER_UPS;
                float x = 0.7f * (dv - 10.0f) / 190.0f;
                if (x > 1.0f) x = 1.0f;
                if (dv > 40.0f && x > 0.1f) rumble_request((int)(x * 9.5f), 2);
            }
            g.speed *= damp;
            if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Wand: Winkel %.2f (%.0f Grad), Daempfung %.2f, Tempo %.0f -> %.0f\n",
                                                 ang, ang * 90.0, damp, before, g.speed);
        }
    }
    float fx, fz;
    obj_forward_from_yaw(player->rot[1], &fx, &fz);
    float from[3] = { player->pos[0], player->pos[1], player->pos[2] };
    player->pos[0] += fx * g.speed * dt;
    player->pos[2] += fz * g.speed * dt;
    g_expect[0] = player->pos[0]; g_expect[1] = player->pos[2]; g_expect_valid = 1;
    float want_x = player->pos[0], want_z = player->pos[2];
    float car_at[3] = { want_x, player->pos[1], want_z };
    int car_hit = bike_cars_on() && bike_cars_sweep(player, bike, from, yaw_before, car_at);   /* (1617) before `_col`, as 0x8c04d870 */
    float after_car[2] = { player->pos[0], player->pos[2] };
    g_wedged = 0;
    int wall_hit = bike_col_rom() && bike_col_sweep(player, from, yaw_before);
    {   /* (2021) PORT: three seconds wedged with a pedal down (between two walls
         * after slipping through one: FACTORYAREA_COL polygon 8646 has a tilted
         * plane and is never a contact, with the ROM's own planes too) -> the
         * ROM's rescue to the road. */
        static float stuck_s;
        stuck_s = g_wedged && (throttle > 0.1f || brake > 0.1f) && !keep_yaw_old() ? stuck_s + dt : 0.0f;
        if (stuck_s > 3.0f) { stuck_s = 0.0f; bike_rescue(player, "wedged"); return 1; }
    }
    /* (2009) Two verdicts, as the ROM has two callers of FUN_8c041a5c.  The
     * car's (0x8c0419ae) takes the correction from the SUB-STEP's aim
     * (0x8c0418b4), not from the frame's: the sweep ends at the first hit, so
     * the way not travelled counted as a push straight back and every
     * sideswipe above ~50 a frame stopped the bike dead (235 -> 0 km/h).
     * HH_BIKE_CARDIR_OLD=1 = alt. */
    static int dir_old = -1;
    if (dir_old < 0) { const char *e = getenv("HH_BIKE_CARDIR_OLD"); dir_old = e && e[0] == '1'; }
    for (int pass = dir_old ? 1 : 0; pass < 2; pass++) {
        if (!(dir_old ? (car_hit || wall_hit) : pass == 0 ? car_hit : wall_hit) || !bike_verdict_rom()) continue;
        g_expect_valid = 0;                               /* (1298) the ROM's verdict replaces the ray */
        /* S[0x3b0] is read from the object at entry = the INTENDED end
         * (0x8c044934, before FUN_8c0110ca puts the start back), and
         * FUN_8c0a792c(&final, &S[0x3b0]) -- dir is the CORRECTION */
        float mx = player->pos[0] - want_x, mz = player->pos[2] - want_z;
        if (!dir_old && pass == 0)      { mx = after_car[0] - car_at[0]; mz = after_car[1] - car_at[2]; }
        else if (!dir_old && car_hit)   { mx = player->pos[0] - after_car[0]; mz = player->pos[2] - after_car[1]; }
        float ml = sqrtf(mx * mx + mz * mz);
        if (!dir_old && pass == 0 && !(ml * ml > 0.01f)) continue;   /* 0x8c0419f4 */
        if (ml > 0.0f) { mx /= ml; mz /= ml; } else { mx = mz = 0.0f; }
        float fx1, fz1; obj_forward_from_yaw(player->rot[1], &fx1, &fz1);
        if (!(mx * fx1 + mz * fz1 > 0.0f)) {
            float c = -mz * fx1 + mx * fz1;
            if (c > 1.0f) c = 1.0f;
            if (c < -1.0f) c = -1.0f;
            float sa = asinf(c) / 1.570796f, a = fabsf(sa);
            float dv = fabsf(g.speed) * BK_KMH_PER_UPS, before = g.speed;
            /* vel . dir: the DC's velocity 0x8c2e15f0 against the correction;
             * the port has no velocity vector, forward * km/h stands in */
            float vd = (fx1 * mx + fz1 * mz) * dv;
            int stop, crash; float scrape;
            float f = bike_impact_rom(a, sa, dv, vd, fx1 * dv, fz1 * dv, mx, mz, &stop, &crash, &scrape);
            if (stop) g.speed = 0.0f;
            g.speed *= f;
            if (crash)                                    /* (1300) slot 12, ROM threshold */
                pos_audio_emitter_start("Bike\\BIKE_CRASH_1", player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, 1.0f, 0, 1);
            if (scrape >= 0.0f) {                         /* (1300) slot 13 */
                if (g_eng_scrape < 0) {
                    g_eng_scrape = pos_audio_emitter_start("Bike\\BIKE_SCRAPE_LOOP", player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, 0.7f, 1, 1);
                    if (g_eng_scrape >= 0) pos_audio_set_volume(g_eng_scrape, 1, 0.0f);
                }
                if (g_eng_scrape >= 0) pos_audio_set_volume(g_eng_scrape, 1, scrape);
            }
            if (getenv("HH_BIKE_TEST")) fprintf(stderr, "[bike] Wand ROM: a %.2f, %.0f km/h, Faktor %.2f%s%s, Tempo %.0f -> %.0f",
                                                 a, dv, f, stop ? " (Stopp)" : "", crash ? " Aufprallklang" : "", before, g.speed);
            if (getenv("HH_BIKE_TEST")) { if (scrape >= 0.0f) fprintf(stderr, ", Schleifklang %.2f (Quelle %d)\n", scrape, g_eng_scrape); else fprintf(stderr, "\n"); }
        }
    }

    if (bike_rom() && bike_air_rom()) bike_vertical(player, dt);

    /* the bike under the rider */
    obj_set_pos(bike, player->pos[0], player->pos[1], player->pos[2]);
    bike->rot[1] = player->rot[1];
    if (bike_rom()) {
        /* (913) Nickwinkel satz+0x110 aus den zwei Radauflagen
         * (FUN_8c0f8d9c -> FUN_8c098b88). Der DC legt jedes Rad als Kreis
         * (27,26/30,65) auf ein Bodenprofil (FUN_8c0f9058); der Port nimmt
         * die Bodenhoehe unter dem Radpunkt. +-70 Grad (0x8c0f8ece). */
        float fx2, fz2; obj_forward_from_yaw(player->rot[1], &fx2, &fz2);
        float yf = player->pos[1], yr = player->pos[1];
        /* Abfrage ab der Radoberkante (2 x Radius): hoeher liegende Kanten
         * erreicht der Radkreis von FUN_8c0f9058 nicht. */
        int okf, okr, surf = 0;
        if (bike_wheel_rom()) {
            /* (1306) FUN_8c0f9058 per wheel: the circle (front 27.26, rear
             * 30.65) on the ROM's ground profile along the bike's axis; the
             * surface is the rear walk's (G_8c240300, the rear wheel runs
             * last, 0x8c0f77a4).  The axis stays horizontal (the pitch's
             * share of the matrix row is left out). */
            float ax[3] = { fx2, 0.0f, fz2 };
            float pf[3] = { player->pos[0] + fx2 * 75.5f, player->pos[1], player->pos[2] + fz2 * 75.5f };
            float pr[3] = { player->pos[0] - fx2 * 74.0f, player->pos[1], player->pos[2] - fz2 * 74.0f };
            yf = asw_wheel_ground(ax, pf, 27.26f, NULL);
            yr = asw_wheel_ground(ax, pr, 30.65f, &surf);
            okf = yf > -1000000.0f; okr = yr > -1000000.0f;
            if (!okf) yf = player->pos[1];
            if (!okr) yr = player->pos[1];
        } else {
        okf = asw_ground_probe(player->pos[0] + fx2 * 75.5f, player->pos[1] + 2.0f * 27.26f, player->pos[2] + fz2 * 75.5f, &yf, NULL);
        okr = asw_ground_probe(player->pos[0] - fx2 * 74.0f, player->pos[1] + 2.0f * 30.65f, player->pos[2] - fz2 * 74.0f, &yr, &surf);
        }
        g_skid_flag = bike_drive_set_surface(&g_drv, okr ? surf : 0);   /* (916) Bodenart unter dem Hinterrad */
        g_surface = okr ? surf : 0;
        float p = (okf && okr) ? atan2f(yf - yr, BIKE_WHEELBASE) : 0.0f;
        { float wp; if (bike_wheel_pitch(&wp)) p = wp; }  /* (1308) the pitch from the two wheels */
        {   /* (1968) FUN_8c0f8d9c 0x8c0f8dd6..0x8c0f8ec0: pitch = angle of the two
             * contacts MINUS the angle of the axles in the sprung model, less the
             * radii; then the body is moved so that the front wheel stands on its
             * contact (0x8c0f8fe0..0x8c0f9014).  So the nose rises under power and
             * dives under the brake.  HH_BIKE_NICK_OLD=1 = alt. */
            static int old = -1, tr2 = 0, n2 = 0;
            if (old < 0) { const char *e = getenv("HH_BIKE_NICK_OLD"); old = e && e[0] == '1'; tr2 = getenv("HH_BIKE_NICK_TRACE") != NULL; }
            float kf, kr, ayf, adf, ayr, adr;
            if (!old && g_wh_init && bike_air_rom() && bike_model_susp(bike, &kf, &kr) &&
                bike_axles(bike, kf, kr, &ayf, &adf, &ayr, &adr)) {
                float sp = atan2f((ayf - 27.26f) - (ayr - 30.65f), adf - adr);
                p -= sp;
                bike->pos[1] = g_wh[0].ry + 27.26f - (ayf * cosf(p) + adf * sinf(p));
                if (tr2 && (n2++ % 15) == 0)
                    fprintf(stderr, "[nick] Achsen vorn (%.2f, %.2f) hinten (%.2f, %.2f), Feder %.3f/%.3f -> %.2f Grad, Nick %.2f, Koerper %+.2f\n",
                            ayf, adf, ayr, adr, kf, kr, -sp * 57.29578f, p * 57.29578f, bike->pos[1] - player->pos[1]);
            }
        }
        if (p > 1.22173f) p = 1.22173f;
        if (p < -1.22173f) p = -1.22173f;
        g_drv.pitch = p;
        bike->rot[0] = p;          /* Vorzeichen per Seitenbild auf der Rampe x 8650 z -32600 belegt (913) */
        static int tr = -1, n = 0;
        if (tr < 0) { const char *e = getenv("HH_BIKE_PITCH_TRACE"); tr = e ? (atoi(e) > 1 ? atoi(e) : 30) : 0; }
        if (tr && (n++ % tr) == 0)
            fprintf(stderr, "[bike] Nick %.2f Grad (Boden vorn %.0f / hinten %.0f, %s) y %.1f, %.0f km/h, Feder %.2f/%.2f, Luft %d/%d, Schraeg %.1f\n",
                    p * 57.29578f, yf, yr, (okf && okr) ? "beide" : "fehlt", player->pos[1], g_drv.v,
                    g_wh[0].k, g_wh[1].k, g_wh[0].air, g_wh[1].air, g_drv.roll * 57.29578f);
        if (tr && ((n - 1) % tr) == 0)
            fprintf(stderr, "[bike] Pose L %+.2f K %+.2f V %.2f Lenk %+.2f/%.2f Grad Stick %+.2f\n",
                    bike_drive_pose_L(&g_drv), bike_drive_pose_K(&g_drv), g_drv.pose_fwd,
                    g_drv.steer * 57.29578f, g_drv.lock * 57.29578f, g_drv.stick);
        if (tr && ((n - 1) % tr) == 0) {              /* (1437) Kamera zum Vergleich mit dem Original */
            const Camera *c = camera_get_active();
            if (c) {
                float dx = c->pos[0] - bike->pos[0], dy = c->pos[1] - bike->pos[1], dz = c->pos[2] - bike->pos[2];
                fprintf(stderr, "[bike] Kamera Abstand %.0f (waagrecht %.0f, Hoehe %+.0f) fov_y %.1f Grad, %.0f km/h\n",
                        sqrtf(dx*dx + dy*dy + dz*dz), sqrtf(dx*dx + dz*dz), dy, c->fov_y * 57.29578f, g_drv.v);
            }
        }
    }
    static int roll_old = -1;
    /* (1436) (1424) WIDERRUFEN: im Originalvideo (Flycast, 150 km/h) kippt
     * das Motorrad in die Kurve; im Port tat das satz+0x118 OHNE Vorzeichen-
     * wechsel (Linkslenken -> Motorrad links, Jack innen).  (1424) hatte ein
     * kleines Bild falsch gelesen.  Vorgabe wieder +roll;
     * HH_BIKE_ROLL_1424=1 = Stand (1424). */
    if (roll_old < 0) { const char *e = getenv("HH_BIKE_ROLL_1424"); roll_old = !(e && e[0] == '1'); }
    /* (1424) Bildbeleg bei 162 km/h: Links lenken kippte das Motorrad nach
     * RECHTS (aus der Kurve heraus) -- seit den Drehungskorrekturen von
     * object.c zeigt rot[2] andersherum.  HH_BIKE_ROLL_OLD=1 = alt. */
    bike->rot[2] = bike_rom() ? (roll_old ? g_drv.roll : -g_drv.roll)   /* (910) satz+0x118, in die Kurve */
                              : -g.steer_vis * 0.30f * k;          /* the lean */
    player->rot[2] = bike->rot[2];
    {   /* (1622) HH_BIKE_SEAT_TRACE=1: Sitzknoten des Motorrads gegen Jacks Becken, Welt */
        static int st = -1; static long sn = 0;
        if (st < 0) st = getenv("HH_BIKE_SEAT_TRACE") ? 1 : 0;
        if (st && (sn++ % 15) == 0 && bike->aob_model && player->aob_model) {
            const AOBModel *bm = bike->aob_model, *pm = player->aob_model;
            int bn = bm->slot_to_node[1], pn = pm->slot_to_node[1];
            if (bn >= 0 && pn >= 0) {
                const float *a = bm->nodes[bn].world_matrix, *b = pm->nodes[pn].world_matrix;
                fprintf(stderr, "[seat] Rolle %+.3f | Sitz (%.0f %.0f %.0f) Becken (%.0f %.0f %.0f) | Sitz-Achse y (%+.2f %+.2f %+.2f) Becken-Achse y (%+.2f %+.2f %+.2f)\n",
                        bike->rot[2], a[3], a[7], a[11], b[3], b[7], b[11], a[1], a[5], a[9], b[1], b[5], b[9]);
                fprintf(stderr, "[seat]   Motorrad pos (%.0f %.0f %.0f) rot (%.3f %.3f %.3f) | Jack pos (%.0f %.0f %.0f) rot (%.3f %.3f %.3f)\n",
                        bike->pos[0], bike->pos[1], bike->pos[2], bike->rot[0], bike->rot[1], bike->rot[2],
                        player->pos[0], player->pos[1], player->pos[2], player->rot[0], player->rot[1], player->rot[2]);
            }
        }
    }

    rider_pose(player, throttle);
    engine_tick(player, throttle);
    if (bike_rom()) {
        /* (916) Rutschklang satz+0x1ac (Gruppe 11 = BIKE_SKID_LOOP, 0,56),
         * zweiter Teil von FUN_8c0f2948 (0x8c0f2ad2..0x8c0f2ca4). */
        int skid = g_eng_skid;
        if (skid < 0) skid = g_eng_skid = pos_audio_emitter_start("Bike\\BIKE_SKID_LOOP", player->pos[0], player->pos[1], player->pos[2], 2000.0f, 10000.0f, 0.56f, 1, 1);
        float v = g_drv.v, vol = 0.0f, cents = 0.0f;
        if (!g_skid_flag) { vol = 0.0f; cents = 0.0f; }
        else if (throttle == 0.0f && brake == 1.0f && !g_drv.airborne) {
            if (50.0f > v) {
                cents = (float)(int)(-(v / 50.0f) * 600.0f - 600.0f);
                vol = 20.0f > v ? v / 30.0f : 1.0f - (v - 30.0f) / 50.0f;
                vol = (vol < 0.0f ? 0.0f : vol > 1.0f ? 1.0f : vol) * 0.5f;
            } else if (v > 150.0f) {
                vol = (v - 150.0f) / 100.0f; vol = vol < 0.0f ? 0.0f : vol > 1.0f ? 1.0f : vol;
            }
        } else { vol = g_drv.slip; cents = (float)(int)((g_drv.slip - 1.0f) * 800.0f); }
        if (skid >= 0) {
            pos_audio_set_volume(skid, 1, vol);
            pos_audio_emitter_set_pitch(skid, powf(2.0f, cents / 1200.0f));
            pos_audio_emitter_set_position(skid, player->pos[0], player->pos[1], player->pos[2]);
        }
        if (g_eng_scrape >= 0) pos_audio_emitter_set_position(g_eng_scrape, player->pos[0], player->pos[1], player->pos[2]);
        bike_surface_fx(throttle, brake);
        static int tr = -1, n = 0;
        if (tr < 0) tr = getenv("HH_BIKE_SOUND_TRACE") ? 1 : 0;
        if (tr && (n++ % 30) == 0)
            fprintf(stderr, "[bike] Boden %d (Haftung %.1f, Rollwid. %.1f, Flagge %d) Rutschklang %.2f bei %.0f Cent\n",
                    g_surface, g_drv.grip, g_drv.soft, g_skid_flag, vol, cents);
    } else
    {   /* BIKE_SKID_LOOP while braking hard at speed */
        static int skid = -1;
        int want = brake > 0.5f && fabsf(g.speed) > 400.0f;
        if (want && skid < 0)
            skid = pos_audio_emitter_start("Bike\\BIKE_SKID_LOOP", player->pos[0], player->pos[1], player->pos[2], 300.0f, 6000.0f, 0.8f, 1, 1);
        if (!want && skid >= 0) { pos_audio_emitter_free(skid); skid = -1; }
        if (skid >= 0) pos_audio_emitter_set_position(skid, player->pos[0], player->pos[1], player->pos[2]);
    }
    bike_halos(brake);                                        /* (1311) FUN_8c0fa3e4 */
    bike_spin_tick(player, dt);                               /* (1312) 0x8c0f7ee8 */
    {   /* (1321) the tyre mark, 0x8c0f8b0e..0x8c0f8bd6: the rear wheel's
         * contact point, 0.5 * the inflow, 0 while the REAR wheel is in the
         * air (sp+0x184 = FUN_8c0f939c's flag at 0x8c0f775a, radius 30.65);
         * once a 30-Hz tick */
        static float acc;
        acc += dt * bike_tick_hz();
        if (acc >= 1.0f) {
            acc -= 1.0f; if (acc > 1.0f) acc = 0.0f;
            float fx, fz; obj_forward_from_yaw(player->rot[1], &fx, &fz);
            float P[3] = { player->pos[0] - fx * 74.0f, g_wh_init ? g_wh[1].ry : player->pos[1], player->pos[2] - fz * 74.0f };
            float fwd[2] = { fx, fz };
            skidmark_add(P, fwd, (g_wh_init ? g_wh[1].air : g_air) ? 0.0f : 0.5f * g_skid_in);
        }
    }
    if (!g.said) { g.said = 1;
        if (bike_rom()) fprintf(stderr, "[bike] riding (DC-Fahrdynamik FUN_8c0f2ff4, max 274 km/h, Radstand %.1f; Schraeglage Stand-in)\n", BIKE_WHEELBASE);
        else fprintf(stderr, "[bike] riding (stand-in physics, max %.0f u/s = %d km/h)\n",
                     BK_MAX_SPEED, (int)(BK_MAX_SPEED * BK_KMH_PER_UPS)); }
    return 1;
}

/* FUN_8c030038 (only in mode 6 with DAT_8c14883c set), (886) read raw:
 *
 *     hC/hS/hO = FUN_8c0ea1f6(Counter30 / Font_EstileSmall / Font_EstileOut)
 *     FUN_8c0e8460(EstileSmall, 550, 370 + hC - hS, "GEAR")   left-aligned
 *     FUN_8c0e8460(EstileOut,   550, 370 + 2hC - hO, "KMH")
 *     FUN_8c0e9598(Counter30,   545, 370,      "%d" gear+1)   RIGHT-aligned
 *     FUN_8c0e9598(Counter30,   545, 370 + hC, "%d" speed)    (speed < 0 -> 0)
 *     rpm = min(0x8c2e16b8 + 0x8c2e15ac, 13000)
 *     for i in 1..16:                                          the rev bar
 *         x = 380 + width(EstileOut, "KMH") + 10 i,  y = 370 + 2 hC
 *         FUN_8c02fe54(rpm > (i-2)*13000/15 ? 0xffffffff : 0xff999999, x, y)
 *
 * The labels sit on the baselines of the two digit rows (top + own height =
 * row bottom), the digits end at x 545 and the labels start at 550.
 * FUN_8c02fe54 is an 8x16 black box with the colour inset by one pixel.
 * Before (886) the port drew both digit rows LEFT-aligned at guessed rows
 * (350/370/410/430) and had no rev bar. RPM here is the stand-in g_rpm. */
#define BK_REV_MAX   13000.0f      /* 0x8c0301d0 */
#define BK_REV_DIV   15.0f         /* 0x8c030234 */
#define BK_REV_SEGS  16
static void hud_text(const char *font, float x, float y, int align, const char *s)
{
    int vw = 640, vh = 480; float px, py, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    float w = align != PM_ALIGN_L ? ui_text_measure(font, s) : 0.0f;
    pause_menu_place_text(vw, vh, x, y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, 0xffffffffu, s);
}

/* a filled DC-space box, the shape of pause_menu.c's pm_rect */
static void hud_box(float x, float y, float w, float h, unsigned argb)
{
    int vw = 640, vh = 480; float px, py, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, x, y, PM_ALIGN_L, 0.0f, &px, &py, &sc);
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_DEPTH_TEST); glDisable(GL_TEXTURE_2D); glDisable(GL_LIGHTING);
    glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4ub((argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff, (argb >> 24) & 0xff);
    float x1 = px + w * sc, y1 = py + h * sc;
    glBegin(GL_QUADS);
    glVertex2f(px, py); glVertex2f(x1, py); glVertex2f(x1, y1); glVertex2f(px, y1);
    glEnd();
    glPopAttrib();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
}

/* rev-bar segment i (1..16) lit at this rpm -- FUN_8c030038's test */
int bike_rev_segment_lit(float rpm, int i)
{
    if (rpm > BK_REV_MAX) rpm = BK_REV_MAX;
    return rpm > (float)(i - 2) * BK_REV_MAX / BK_REV_DIV;
}

static void hud_overlay(void)
{
    if (!game_mode_world_hud()) return;      /* (841) FUN_8c04ddb4: flag 0x40, no letterbox */
    if (!g.hud || !bike_active() || kmyOverlaySuppressed()) return;
    char t[16];
    float hC = ui_text_line_height("Counter30");
    float hS = ui_text_line_height("font_estilesmall");
    float hO = ui_text_line_height("font_estileout");
    { static int said = 0; if (!said++) fprintf(stderr, "[bike] Tacho: hC %.0f hS %.0f hO %.0f, Breite KMH %.0f\n",
        (double)hC, (double)hS, (double)hO, (double)ui_text_measure("font_estileout", "KMH")); }
    hud_text("font_estilesmall", 550.0f, 370.0f + hC - hS, PM_ALIGN_L, "GEAR");
    hud_text("font_estileout", 550.0f, 370.0f + 2.0f * hC - hO, PM_ALIGN_L, "KMH");
    snprintf(t, sizeof t, "%d", bike_gear());
    hud_text("Counter30", 545.0f, 370.0f, PM_ALIGN_R, t);
    int kmh = bike_kmh(); if (kmh < 0) kmh = 0;
    snprintf(t, sizeof t, "%d", kmh);
    hud_text("Counter30", 545.0f, 370.0f + hC, PM_ALIGN_R, t);
    float bx = 380.0f + ui_text_measure("font_estileout", "KMH");
    float by = 370.0f + 2.0f * hC;
    for (int i = 1; i <= BK_REV_SEGS; i++) {
        float x = bx + 10.0f * (float)i;
        hud_box(x, by, 8.0f, 16.0f, 0xff000000u);
        hud_box(x + 1.0f, by + 1.0f, 6.0f, 14.0f,
                bike_rev_segment_lit(g_rpm, i) ? 0xffffffffu : 0xff999999u);
    }
}
