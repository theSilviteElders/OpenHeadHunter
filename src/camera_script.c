/* camera_script.c -- (708) the AGD CAMS cameras; see camera_script.h. */

#include "hero_crouch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "kamui2.h"   /* kmyGetFrameCount for HH_CAM_QSTATS */
#include "camera_script.h"
#include "video_mode.h"
#include "bike.h"
#include "hero_body.h"
#include "object.h"
#include "camera.h"
#include "asb_vm.h"
#include "act_loader.h"
#include "hero_wall.h"
#include "hero_input.h"
#include "game_mode.h"
#include "hero_target.h"

#define CS_SLOTS   256
#define CS_RATE    25.0f      /* 0x8c032c88: lim -> goal per 30-Hz frame */
#define CS_SMOOTH  0.15f      /* 0x8c032c90: eye/rot -> lim per 30-Hz frame */
#define CS_ROT_RATE 0.15f     /* 0x8c205604: lim_rot -> goal_rot, radians per frame */
#define CS_HERO_Y  100.0f     /* 0x8c03731c: the collision segment's start */

typedef struct {
    int      used;
    int      type;
    unsigned flags;
    float    goal[3], eye[3], lim[3];
    float    fixed_pt[3];
    float    goal_rot[3], rot[3], lim_rot[3], rot_snap[3];
    int      lock_pitch, lock_yaw;
    float    scale[3];
    int      attach;          /* types 2/4/7/8: the possessed object */
    float    attach_h;
    float    fov_h;           /* radians */
    /* type 7, the rail (FUN_8c03647c): A = +0xe0 (f0..f2), B = +0xec
     * (vec_e), F = +0xf8 = A + f22 * (B - A); range = f17 * scale_z;
     * f23/f24 the height lift near the hero */
    float    rail_a[3], rail_b[3], rail_f[3];
    float    rail_range, rail_lift, rail_lift_dist;
    /* type 8, the pivot (FUN_8c03390c): P = +0x130 (vec_f), R = +0x13c =
     * |f0..f2 - vec_f|, +0x140 (f29) holds the height at +0x144 (f1) */
    float    pivot[3], pivot_r, pivot_y;
    int      pivot_hold_y;
} CsCamera;

static void boss_forget(void);
static CsCamera g_cs[CS_SLOTS];
static int g_wall_state = 0;          /* (786) 0x8c2051cc, see effective_slot() */
static int      g_prev_active = -1;

/* (709) slot 8 = the engine's mode-13 camera (FUN_8c033d9c, read in its
 * first half): the ANCHOR +0xf8 stays put while the hero's lead point
 * L = pos + 2 * (pos - prev) is between `a` and `b` (XZ) from it, gets
 * pulled to distance b when he runs off and pushed to a when he closes in,
 * sits `c` above L, and looks at the hero 70 above his feet (170 when he
 * is within 20, 70 + 1.25 * (100 - d) within 100).  The trio (a, b, c) is
 * API[150]'s, DAT_8c14885c/60/64 = 200 / 350 / 50 by default.  API[151]
 * (FUN_8c0339e4) puts the anchor b behind the hero at the given angle.
 * (710) Its second half (0x8c0340ba..0x8c034570) is the handler's own
 * _cam pass, see band_collide() below. */
/* the live smoothing constants: FUN_8c032a72 resets them (25 / 0.15 /
 * 0.15 / 0.15), FUN_8c032cbc (API[144]) sets them from its arguments */
static float    g_rate_pos = CS_RATE, g_smooth_pos = CS_SMOOTH, g_rate_rot = CS_ROT_RATE, g_smooth_rot = CS_SMOOTH;
static float g_band[3] = { 200.0f, 350.0f, 50.0f };
static float g_anchor[3]; static int g_anchor_valid = 0;
static float g_hero_prev[3]; static int g_hero_prev_valid = 0;
static float g_look_h = 70.0f;
static float g_last_lead[3]; static int g_last_lead_valid = 0;   /* 0x8c2e1e04 */
static float g_hero_yaw = 0.0f;

void camera_script_set_band(float a, float b, float c)
{
    g_band[0] = a; g_band[1] = b; g_band[2] = c;
}


/* (1139) FUN_8c0470da MODE 2 = the static _cam tree AND the dynamic phase
 * (FUN_8c116800/FUN_8c116980, todo (387)): the COLS hulls of moving
 * objects -- doors -- with mask 0x80, the hero excluded.  The port asked
 * the static tree only, so a closed door did not stop the camera: at the
 * garage entrance of S37_39_MALL_STAIRS the anchor went through the door
 * into the garage, which that level does not contain (a white void).
 * HH_CAM_DYN=0 = alt. */
/* (1259) the other _cam callers, read with the same script as (1253)
 * (.claude/work/dispatch_masks.txt): all FUN_8c0470da(*0x8c148ce4, ., ., MODE,
 * rec) with rec+0x28 = 0x80 -- wall camera FUN_8c035568 mode 1
 * (0x8c035720/0x8c035786), aim camera FUN_8c035c08 mode 2 (0x8c036328/
 * 0x8c03638a), the common pass FUN_8c036f40 mode 1 (0x8c0372ac).  Mode 1 at
 * this dispatcher = the two-sided walk, mode 2 = the one-sided one.
 * HH_CAM_ROM=0 = the old ray test (all categories), as for the anchor. */
static int cs_cam_q(const float a[3], const float b[3], int mode, ActHit *h)
{
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_CAM_ROM"); rom = !(e && e[0] == '0'); }
    return rom ? asb_camera_query_segment_rom(a, b, mode, 0x80u, h) : asb_camera_query_segment(a, b, h);
}

static int cam_query_mode2(const float a[3], const float b[3], ActHit *h)
{
    /* (1254) FUN_8c0470da(_cam, a, b, MODE 2, rec+0x28 = 0x80) -> the
     * one-sided walk FUN_8c046664 (act_query_segment_rom).  HH_CAM_ROM=0 =
     * the old two-sided ray test with every category. */
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_CAM_ROM"); rom = !(e && e[0] == '0'); }
    int got = rom ? asb_camera_query_segment_rom(a, b, 2, 0x80u, h) : asb_camera_query_segment(a, b, h);
    if (getenv("HH_CAM_QLOG")) fprintf(stderr, "[camqlog] %u (%.3f %.3f %.3f)->(%.3f %.3f %.3f) got %d t %.5f P (%.3f %.3f %.3f)\n",
        (unsigned)kmyGetFrameCount(), a[0], a[1], a[2], b[0], b[1], b[2], got, got ? h->t : 0.0f, got ? h->point[0] : 0.0f, got ? h->point[1] : 0.0f, got ? h->point[2] : 0.0f);
    {   static long at = -2, n = 0, hits = 0, differ = 0;   /* HH_CAM_QSTATS=<frame> */
        if (at == -2) { const char *e = getenv("HH_CAM_QSTATS"); at = e ? atol(e) : -1; }
        if (at >= 0) {
            ActHit h2; int other = rom ? asb_camera_query_segment(a, b, &h2) : asb_camera_query_segment_rom(a, b, 2, 0x80u, &h2);
            n++; hits += got != 0;
            if (getenv("HH_CAM_QDIFF") && !got && !other && memcmp(h, &h2, sizeof h2)) {
                static int said2 = 0;
                if (said2++ < 4) fprintf(stderr, "[camq] Bild %ld: FEHLSCHUSS mit verschiedenen Feldern: t %g/%g P (%g %g %g)/(%g %g %g) poly %d/%d\n",
                    (long)kmyGetFrameCount(), h->t, h2.t, h->point[0], h->point[1], h->point[2], h2.point[0], h2.point[1], h2.point[2], h->poly_index, h2.poly_index);
            }
            if (getenv("HH_CAM_QDIFF") && (other != 0) == (got != 0) && got) {
                static int said = 0;
                if ((fabsf(h->t - h2.t) > 1e-4f || h->poly_index != h2.poly_index || h->normal[1] != h2.normal[1]) && said++ < 6)
                    fprintf(stderr, "[camq] Bild %ld: t %.5f/%.5f poly %d/%d n (%.3f %.3f %.3f)/(%.3f %.3f %.3f) P (%.2f %.2f %.2f)/(%.2f %.2f %.2f)\n",
                            (long)kmyGetFrameCount(), h->t, h2.t, h->poly_index, h2.poly_index, h->normal[0], h->normal[1], h->normal[2],
                            h2.normal[0], h2.normal[1], h2.normal[2], h->point[0], h->point[1], h->point[2], h2.point[0], h2.point[1], h2.point[2]);
            }
            if ((other != 0) != (got != 0)) differ++;
            else if (got && other) { float d = 0; for (int i = 0; i < 3; i++) d += (h->point[i] - h2.point[i]) * (h->point[i] - h2.point[i]); if (d > 1.0f) differ++; }
            if ((long)kmyGetFrameCount() >= at) {
                fprintf(stderr, "[camq] bis Bild %ld: %ld Ankerabfragen, %ld Treffer, %ld anders im anderen Weg\n", at, n, hits, differ);
                /* sweep: 72 directions x 3 lengths around this query's start */
                float L0 = sqrtf((b[0]-a[0])*(b[0]-a[0]) + (b[1]-a[1])*(b[1]-a[1]) + (b[2]-a[2])*(b[2]-a[2]));
                int sn = 0, sh_new = 0, sh_old = 0, sd = 0;
                for (int k = 0; k < 72; k++) for (int q = 1; q <= 3; q++) {
                    float L = L0 * (float)q, an = (float)k * 0.0872665f;
                    float e2[3] = { a[0] + sinf(an) * L, a[1], a[2] + cosf(an) * L };
                    ActHit x, y; int hn = asb_camera_query_segment_rom(a, e2, 2, 0x80u, &x), ho = asb_camera_query_segment(a, e2, &y);
                    sn++; sh_new += hn != 0; sh_old += ho != 0;
                    if ((hn != 0) != (ho != 0)) sd++;
                    else if (hn) { float d = 0; for (int i = 0; i < 3; i++) d += (x.point[i]-y.point[i])*(x.point[i]-y.point[i]); if (d > 1.0f) sd++; }
                }
                fprintf(stderr, "[camq] Rundumprobe bei (%.0f %.0f %.0f), Laenge %.0f..%.0f: %d Strecken, Treffer ROM-Weg %d / alt %d, verschieden %d\n",
                        a[0], a[1], a[2], L0, 3 * L0, sn, sh_new, sh_old, sd);
                at = 1L << 40; }
        }
    }
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_CAM_DYN"); on = !(e && e[0] == '0'); }
    if (!on) return got;
    ObjectManager *m = objman_get_global();
    int ps = asb_get_player_slot();
    const GameObject *hero = (m && ps >= 0) ? objman_get(m, ps) : NULL;
    float t, n[3];
    if (dyn_hull_hit_mask(hero, a, b, 0x80u, &t, n) && (!got || t < h->t)) {
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int i = 0; i < 3; i++) {
            h->point[i] = a[i] + (b[i] - a[i]) * t;
            h->normal[i] = l > 0.0f ? n[i] / l : 0.0f;
        }
        /* the normal must face the segment's start */
        float d = 0.0f; for (int i = 0; i < 3; i++) d += h->normal[i] * (b[i] - a[i]);
        if (d > 0.0f) for (int i = 0; i < 3; i++) h->normal[i] = -h->normal[i];
        h->t = t; h->poly_index = -1; h->surface_mask = 0;
        if (getenv("HH_CAMSCRIPT_TRACE")) {
            static int said = 0;
            if (said++ < 4) fprintf(stderr, "[camscript] mode 2: object hull hit t %.2f at (%.0f, %.0f, %.0f)\n",
                                    t, h->point[0], h->point[1], h->point[2]);
        }
        return 1;
    }
    return got;
}

static float dist3(const float a[3], const float b[3]);
int asb_camera_tree_present(void);
/* (1036) FUN_8c0339e4, read whole: E = rotY(angle + ctx+0x88) x (0, 0, b)
 * + the hero (ctx+0x68) + the record's +0x118 offset (y = the look
 * height); with a _cam tree, one FUN_8c0470da (mode 2, mask 0x80) from
 * S = hero + 80 + offset to E -- a hit puts E at the hit point + its
 * normal (0x8c033afc) -- then by d = |S - E| (0x8c033b26..0x8c033c0c):
 *   d >= 100:      E.y += c
 *   50 < d < 100:  look height = 70 + 0.8 (100 - d), E.y += c + 0.2 (100 - d)
 *   d <= 50:       look height = 110 (the ACTIVE camera's +0x11c), E.y += c + 10
 * The port's anchor carries no look-height offset, so E is built at the
 * hero's height + the look height and the offset taken back off.  The
 * port used to stop at E: no query, the anchor b away even through a
 * wall (S05_LAB, camera button at a wall: the eye outside the room).
 * HH_RECENTER_CAM=0 = alt. */
static int cam_smooth_old(void)   /* (2015) */
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CAM_SMOOTH_OLD"); old = e && e[0] == '1'; }
    return old;
}

void camera_script_init_behind(float angle_rad, const float hero_pos[3], float hero_yaw)
{
    /* (2015) placed somewhere else (level start, Continue): no step, no lead.
     * More than 30 units is no picture's walk (the run is 21.5 a tick at 50 Hz). */
    if (g_hero_prev_valid && !cam_smooth_old()) {
        float jx = hero_pos[0] - g_hero_prev[0], jz = hero_pos[2] - g_hero_prev[2];
        if (jx * jx + jz * jz > 30.0f * 30.0f) memcpy(g_hero_prev, hero_pos, sizeof g_hero_prev);
    }
    float y = hero_yaw + angle_rad;
    float off = g_look_h;
    float E[3] = { hero_pos[0] + sinf(y) * g_band[1], hero_pos[1] + off, hero_pos[2] + cosf(y) * g_band[1] };
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_RECENTER_CAM"); on = (e && e[0] == '0') ? 0 : 1; }
    float extra = g_band[2];
    if (on && asb_camera_tree_present()) {
        float S[3] = { hero_pos[0], hero_pos[1] + 80.0f + off, hero_pos[2] };
        ActHit h;
        if (cam_query_mode2(S, E, &h)) {
            float hn[3] = { h.normal[0], h.normal[1], h.normal[2] };
            /* the port's polygons carry no reliable winding: face the start */
            if (hn[0] * (S[0] - E[0]) + hn[1] * (S[1] - E[1]) + hn[2] * (S[2] - E[2]) < 0.0f) {
                hn[0] = -hn[0]; hn[1] = -hn[1]; hn[2] = -hn[2];
            }
            for (int i = 0; i < 3; i++) E[i] = h.point[i] + hn[i];
        }
        float d = dist3(S, E);
        if (d < 100.0f) {
            float k = 100.0f - d;
            if (d > 50.0f) { g_look_h = 70.0f + 0.8f * k; extra += 0.2f * k; }
            else           { g_look_h = 110.0f;           extra += 10.0f; }
        }
        if (getenv("HH_CAMSCRIPT_TRACE"))
            fprintf(stderr, "[camscript] recenter _cam: d %.0f, look height %.0f\n", d, g_look_h);
    }
    g_anchor[0] = E[0];
    g_anchor[1] = E[1] - off + extra;
    g_anchor[2] = E[2];
    g_anchor_valid = 1;
}

/* weak fallback for a build without the WIP asb_api.c definition */
__attribute__((weak)) int asb_camera_tree_present(void) { return 1; }

static float dist3(const float a[3], const float b[3])            /* FUN_8c011526 */
{
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
static float dist_xz_(const float a[3], const float b[3])         /* FUN_8c011542 */
{
    float dx = a[0] - b[0], dz = a[2] - b[2];
    return sqrtf(dx * dx + dz * dz);
}
/* FUN_8c0977c2(p, q, r): 1 when r lies on or right of the XZ line p -> q */
static int side_of(const float p[3], const float q[3], const float r[3])
{
    float ux = r[0] - p[0], uz = r[2] - p[2], vx = q[0] - p[0], vz = q[2] - p[2];
    return (ux * vz - uz * vx > 0.0f) ? 0 : 1;
}

/* (710) FUN_8c033d9c, second half (0x8c0340ba..0x8c034570): the mode-13
 * camera's own _cam pass, run after the band logic placed the new anchor.
 *   A = lead point L raised by the look height + 80, C = new anchor at
 *   the same height, B = old anchor at C's height (all three get the
 *   record's +0x118 offset, whose y the first half set to the look
 *   height).  Four FUN_8c0470da queries (mode 2, hero ignored, mask 0x80):
 *   1. B -> C when the anchor retreated (dist_xz(A,C) > dist_xz(A,B)):
 *      a hit puts C at the hit point + 0.01 * normal, at B's height --
 *      the camera does not back through a wall.
 *   2. A -> C: clear means the eye is accepted.  Blocked means the hero
 *      walked round a corner: bisect at most four times between the last
 *      frame's lead point D (0x8c2e1e04, assumed clear) and A, querying
 *      M -> B each time; every blocked midpoint moves A' and remembers the
 *      hit point P.  If any step hit, P is nudged 2 units sideways
 *      (perpendicular to A -> P in XZ, to the side of D as decided by
 *      FUN_8c0977c2(A, B, D)) and the eye swings toward it at the old
 *      distance capped at b (0x8c148860) -- round the corner.
 *   3./4. A -> C once more: a hit clamps C to the hit point.
 *   Then 0x8c2e1e04 = A, and, with the active camera in mode 13, the live
 *   rates become 25 / 0.3 (position) and 0.2 / 0.15 (rotation); without a
 *   _cam tree only the two smoothings are set.  The "height unchanged"
 *   flag (local 0x70, C.y == B.y before the offsets) compares a fresh
 *   feet+c against last frame's stored feet+c+look+80 and never fires;
 *   it is transcribed as always false: goal and anchor take C. */
/* the A -> C queries start at the lead point, which sits in the wall
 * whenever the hero presses against it (the lead runs two frames ahead of
 * him, and the port's hero gets within a unit of a _cam wall); the same
 * stated deviation as the common pass in camera_script_frame(): a hit
 * inside the first 2 % of the segment is the hero at the wall, not an
 * occluder */
static int hit_from_lead(const float a[3], const float b[3], ActHit *h)   /* also the bisection's M -> B */
{
    return cam_query_mode2(a, b, h) && h->t > 0.05f;
}

static void band_collide(CsCamera *k, const float L[3], const float old_anchor[3])
{
    float lift = g_look_h + 80.0f;                       /* +0x118 offset y, then 0x8c034144 */
    float A[3] = { L[0], L[1] + lift, L[2] };
    float C[3] = { g_anchor[0], g_anchor[1] + lift, g_anchor[2] };
    float B[3] = { old_anchor[0], C[1], old_anchor[2] };
    ActHit h;
    if (asb_camera_tree_present()) {
        if (dist_xz_(A, C) > dist_xz_(A, B) && cam_query_mode2(B, C, &h)) {
            /* (1719) 0x8c0341a0..b8: hit + 0.01 * the ROM normal, i.e. in FRONT
             * of the wall; ActHit carries the negated one. */
            for (int i = 0; i < 3; i++) C[i] = h.point[i] - 0.01f * h.normal[i];
            C[1] = B[1];
        }
        if (hit_from_lead(A, C, &h)) {
            float d = dist3(A, C), P[3], D[3], Ap[3];
            int hit_any = 0;
            memcpy(P, h.point, sizeof(P));
            memcpy(D, g_last_lead_valid ? g_last_lead : A, sizeof(D));
            memcpy(Ap, A, sizeof(Ap));
            for (int i = 0; i < 4 && dist3(D, Ap) > 1.0f; i++) {
                float M[3] = { 0.5f * (D[0] + Ap[0]), 0.5f * (D[1] + Ap[1]), 0.5f * (D[2] + Ap[2]) };
                if (hit_from_lead(M, B, &h)) { memcpy(Ap, M, sizeof(Ap)); memcpy(P, h.point, sizeof(P)); hit_any = 1; }
                else                                     memcpy(D, M, sizeof(D));
            }
            if (hit_any) {
                float V[3] = { P[0] - A[0], 0.0f, P[2] - A[2] };
                float len = sqrtf(V[0] * V[0] + V[2] * V[2]);
                if (len > 0.0f) { V[0] *= 2.0f / len; V[2] *= 2.0f / len; }
                float W[3];
                if (side_of(A, B, D)) { W[0] = -V[2]; W[1] = 0.0f; W[2] =  V[0]; }
                else                  { W[0] =  V[2]; W[1] = 0.0f; W[2] = -V[0]; }
                for (int i = 0; i < 3; i++) P[i] += W[i];
                float r = d < g_band[1] ? d : g_band[1];
                float Q[3] = { P[0] - A[0], P[1] - A[1], P[2] - A[2] };
                float ql = sqrtf(Q[0] * Q[0] + Q[1] * Q[1] + Q[2] * Q[2]);
                if (ql > 0.0f) for (int i = 0; i < 3; i++) C[i] = A[i] + Q[i] * (r / ql);
            }
            if (hit_from_lead(A, C, &h)) memcpy(C, h.point, sizeof(C));
            if (getenv("HH_CAMSCRIPT_TRACE"))
                fprintf(stderr, "[camscript] band: lead (%.0f, %.0f, %.0f) blocked, %s -> eye (%.0f, %.0f, %.0f)\n",
                        A[0], A[1], A[2], hit_any ? "swung round the corner" : "clamped", C[0], C[1], C[2]);
        }
        memcpy(g_last_lead, A, sizeof(g_last_lead)); g_last_lead_valid = 1;
        g_rate_pos = 25.0f; g_rate_rot = 0.2f;           /* 0x8c2055f0 / 0x8c205604 */
    }
    g_smooth_pos = 0.3f; g_smooth_rot = 0.15f;           /* 0x8c2055f4 / 0x8c205608 */
    memcpy(k->goal, C, sizeof(k->goal));
    g_anchor[0] = C[0]; g_anchor[1] = C[1] - lift; g_anchor[2] = C[2];
}

static float g_cam_dt30;
static void band_step(CsCamera *k, const float hero_pos[3])
{
    float L[3] = { hero_pos[0], hero_pos[1], hero_pos[2] };
    float old_anchor[3];
    /* the DC's lead is matrix position minus position field, i.e. this
     * frame's own step (0 on a placement); the port's previous-frame
     * difference has to reject a jump: more than 100 units (the run is
     * ~14 per frame) is a spawn or a script, not a step */
    if (g_hero_prev_valid) {
        /* (2015) 0x8c033e28: twice the step of a GAME tick (25 or 30 a second);
         * two pictures' worth put the lead closer the more pictures were drawn,
         * and the camera hung further back.  The jump test goes by the tick too. */
        float t = cam_smooth_old() ? 1.0f : g_cam_dt30 * (float)video_tick_rate() / 30.0f;
        if (t < 0.01f) t = 0.01f;
        float jx = (hero_pos[0] - g_hero_prev[0]) / t, jz = (hero_pos[2] - g_hero_prev[2]) / t;
        if (jx * jx + jz * jz < 100.0f * 100.0f) { L[0] += 2.0f * jx; L[2] += 2.0f * jz; }
    }
    memcpy(g_hero_prev, hero_pos, sizeof(g_hero_prev)); g_hero_prev_valid = 1;
    /* (710) the hero controller's FUN_8c0345c4(0) -- FUN_8c0339e4 at
     * angle 0, one handler step, slot 8 -- puts the anchor straight
     * behind him; without a recorded anchor the port starts there too */
    if (g_anchor_valid && g_hero_prev_valid) {
        float jx = hero_pos[0] - g_hero_prev[0], jz = hero_pos[2] - g_hero_prev[2];
        if (jx * jx + jz * jz > 400.0f * 400.0f) g_anchor_valid = 0;   /* a spawn / teleport, not a step */
    }
    if (!g_anchor_valid) {
        camera_script_init_behind(0.0f, hero_pos, g_hero_yaw);
        if (getenv("HH_CAMSCRIPT_TRACE"))
            fprintf(stderr, "[camscript] band: anchor placed behind the hero (%.0f, %.0f, %.0f) yaw %.2f -> (%.0f, %.0f, %.0f)\n",
                    hero_pos[0], hero_pos[1], hero_pos[2], g_hero_yaw, g_anchor[0], g_anchor[1], g_anchor[2]);
    }
    memcpy(old_anchor, g_anchor, sizeof(old_anchor));
    float mid = 0.5f * (g_band[0] + g_band[1]), half = 0.5f * (g_band[1] - g_band[0]);
    float dx = g_anchor[0] - L[0], dz = g_anchor[2] - L[2];
    float d = sqrtf(dx * dx + dz * dz);
    float e = d - mid;
    if (e > half || e < -half) {
        float want = e > half ? g_band[1] : g_band[0];
        if (d > 0.0f) { dx = dx / d * want; dz = dz / d * want; } else { dx = want; dz = 0.0f; }
        g_anchor[0] = L[0] + dx; g_anchor[2] = L[2] + dz;
    }
    float y = L[1] + g_band[2];
    g_look_h = 70.0f;
    if (e < -half && d < 100.0f) {                 /* 0x8c034000..10: 100, 20, 70, 1.25, 0.625 */
        if (d > 20.0f) { g_look_h = 70.0f + 1.25f * (100.0f - d); y -= 0.625f * (100.0f - d); }
        else           { g_look_h = 170.0f; y -= 50.0f; }
    }
    g_anchor[1] = y;
    k->attach_h = g_look_h;
    band_collide(k, L, old_anchor);
}
static int      g_blend_pending = 0;
static float    g_blend[4];
static float    g_prev_eye[3];              /* the live camera's eye, for a glide */
static int      g_prev_eye_valid = 0;
/* (1328) and its rotation: FUN_8c032cbc starts the glide's ROTATION where
 * the previous camera left it too (unless d = 1.0).  The port copied only
 * the eye, so the rotation started from the slot's stale record -- the S52
 * bomb's close-up (20 -> 19) swung ~150 degrees round through floor and
 * wall.  HH_CAM_GLIDE_ROT_OLD=1 = the old way. */
static float    g_prev_rot[3];
static float    g_cam_dt30 = 1.0f;   /* (1482) G of the current camera tick */
static int      g_prev_rot_valid = 0;

/* FUN_8c0326fc's mode -> +0xa8 map for the CAMS types */
static unsigned mode_flags(int type)
{
    switch (type) {
    case 1: return 0x002; case 2: return 0x003; case 3: return 0x000;
    case 4: return 0x001; case 5: return 0x008; case 6: return 0x011;
    case 7: return 0x021; case 8: return 0x041; case 9: return 0x001;
    case 10: return 0x080; case 11: return 0x100; case 12: return 0x200;
    case 13: return 0x401; case 14: return 0x801; default: return 0x004;
    }
}

/* (1706) the constructor FUN_8c0326fc gives EVERY camera focal +0x124 = 500.0
 * (0x8c0328a8..0x8c0328ae) at 640 wide; of the engine's own cameras only
 * mode 12 writes it again (0x8c0359d4).  2 atan(320 / 500) = 65.2 degrees.
 * The 80 degrees that used to be here were assumed.  HH_CAM_FOV80=1 = old. */
static float engine_fov_h(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CAM_FOV80"); old = (e && e[0] == '1'); }
    return old ? 80.0f * 3.14159265f / 180.0f : 2.0f * atanf(320.0f / 500.0f);
}

static int as_int(float f) { int v; memcpy(&v, &f, sizeof(v)); return v; }

void camera_script_register(const AgdCamera *c)
{
    if (!c || c->slot < 0 || c->slot >= CS_SLOTS) return;
    CsCamera *k = &g_cs[c->slot];
    memset(k, 0, sizeof(*k));
    k->used = 1;
    k->type = c->type_raw + 1;
    k->flags = mode_flags(k->type);
    for (int i = 0; i < 3; i++) { k->goal[i] = c->target[i]; k->fixed_pt[i] = c->vec_c[i]; }
    /* FUN_8c033244(-f4, -f5, -f3, slot) -> +0x154..0x15c */
    k->goal_rot[0] = -c->vec_b[1]; k->goal_rot[1] = -c->vec_b[2]; k->goal_rot[2] = -c->vec_b[0];
    memcpy(k->rot, k->goal_rot, sizeof(k->rot));
    memcpy(k->rot_snap, k->goal_rot, sizeof(k->rot_snap));   /* +0x160 <- +0x90 */
    /* f11..f18, f23, f24 and f29 are INTEGERS on disk (the loader does
     * `lds fpul; float` on them, or passes them as r5/r6); agd_loader.c
     * stores every field as a float, so take the bit patterns back */
    k->lock_pitch = as_int(c->f11) != 0;
    k->lock_yaw   = as_int(c->f12) != 0;
    k->scale[0] = (float)as_int(c->f14) / 100.0f;             /* +0x174 (x = pitch) */
    k->scale[1] = (float)as_int(c->f15) / 100.0f;             /* +0x170 (y = yaw) */
    k->scale[2] = (float)as_int(c->f16) / 100.0f;
    k->attach   = (k->type == 2 || k->type == 4 || k->type == 7 || k->type == 8);
    k->attach_h = (float)as_int(c->f13);
    k->fov_h    = c->f25 > 0.0f ? c->f25 : engine_fov_h();
    memcpy(k->eye, k->goal, sizeof(k->eye));
    memcpy(k->lim, k->goal, sizeof(k->lim));
    if (getenv("HH_CAMSCRIPT_LIST"))
        fprintf(stderr, "[camlist] slot %d type %d eye (%.0f, %.0f, %.0f) rot (%.2f, %.2f) fov %.0f%s\n", c->slot, k->type,
                k->eye[0], k->eye[1], k->eye[2], k->goal_rot[0], k->goal_rot[1], k->fov_h * 57.29578f, k->attach ? " looks at the hero" : "");
    if (k->type == 7) {
        memcpy(k->rail_a, c->target, sizeof(k->rail_a));      /* FUN_8c03377c: +0xe0 */
        memcpy(k->rail_b, c->vec_e, sizeof(k->rail_b));       /*               +0xec */
        for (int i = 0; i < 3; i++)                            /* FUN_8c033844: F = A + f22 (B - A), eye = F */
            k->rail_f[i] = k->rail_a[i] + c->f22 * (k->rail_b[i] - k->rail_a[i]);
        memcpy(k->eye, k->rail_f, sizeof(k->eye));
        memcpy(k->lim, k->rail_f, sizeof(k->lim));
        k->rail_range     = (float)as_int(c->f17);            /* +0xd8, times +0x16c per frame */
        k->rail_lift      = (float)as_int(c->f23);            /* +0x104 */
        k->rail_lift_dist = (float)as_int(c->f24);            /* +0x108 */
    }
    if (k->type == 8) {                                       /* FUN_8c033724 */
        memcpy(k->pivot, c->vec_f, sizeof(k->pivot));
        float dx = c->target[0] - c->vec_f[0], dy = c->target[1] - c->vec_f[1], dz = c->target[2] - c->vec_f[2];
        k->pivot_r = sqrtf(dx * dx + dy * dy + dz * dz);      /* FUN_8c011526 in the loader */
        k->pivot_hold_y = as_int(c->f29) != 0;
        k->pivot_y = c->target[1];
    }
}

/* (711) FUN_8c0345c4(angle): the hero controller's camera button.  With
 * slot 8 selected (0x8c2055d0 == 8) and the pause camera (slot 3) not
 * live: FUN_8c0339e4(slot 8, angle) puts the anchor behind the hero at
 * that angle, one handler step, 0x8c148850 = 9, FUN_8c034654(8).  Its
 * callers (0x8c1034f0..0x8c1035d6): X held (virtual key 4 -> 0x69 -> Maple
 * 0x400), the hero standing (ctx+0xfc <= 0.5), angle 0 -- or +-110 deg
 * (1.9198622) by the stick's x with ctx+0x328 == 1.0. */
/* (1487) the mode-14 swing (FUN_8c034654 start / FUN_8c0348a0 step, todo
 * (1486)): the eye travels on a circle round the hero from the old view to
 * the target camera's, angle * t, radius and height lerped, rotation lerped
 * per axis; t += G / (5 + 10 * |angle| / pi).  Built for the camera button
 * (FUN_8c0345c4 -> FUN_8c034654(8)) only; the 0 -> 2 path still glides.
 * HH_CAM_SWING_OLD=1 = the old glide. */
static int   s_sw_on, s_sw_init, s_sw_slot = 8;
static float s_sw_fixed;
static int   s_sw_sign;   /* (1493) 0x8c148858 */
static float s_sw_last_eye[3], s_sw_last_rot[3];   /* (1490) > 0: fixed length in DC frames (FUN_8c034654 with r4 != 8/3) */
static float s_sw_t, s_sw_step, s_sw_eye0[3], s_sw_rot0[3];
static int cam_swing_enabled(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_CAM_SWING_OLD"); v = !(e && e[0] == '1'); }
    return v;
}
static float lerp_ang(float a, float b, float t)
{
    float d = b - a;
    while (d >  3.14159265f) d -= 6.2831853f;
    while (d < -3.14159265f) d += 6.2831853f;
    return a + d * t;
}
static void cam_swing_apply(const float hero_pos[3], const float goal[3], const float goal_rot[3], float eye[3], float rot[3])
{
    if (!s_sw_on) return;
    memcpy(eye, goal, sizeof(float) * 3); memcpy(rot, goal_rot, sizeof(float) * 3);   /* the target camera after its step */
    const float H[3] = { hero_pos[0], hero_pos[1] + 97.6f, hero_pos[2] };   /* the object matrix: pelvis */
    float a0x = s_sw_eye0[0] - H[0], a0z = s_sw_eye0[2] - H[2];
    float a1x = eye[0] - H[0],       a1z = eye[2] - H[2];
    float r0 = sqrtf(a0x * a0x + a0z * a0z), r1 = sqrtf(a1x * a1x + a1z * a1z);
    if (r0 < 1e-3f || r1 < 1e-3f) { s_sw_on = 0; return; }
    float ang = atan2f(a0x * a1z - a0z * a1x, a0x * a1x + a0z * a1z);   /* signed, the cross-product side */
    /* (1493) 0x8c034a96..0x8c034abc: the side flips -> FUN_8c034654(3)
     * restarts the swing from where the camera is now (angle-based length) */
    if (s_sw_init && ((ang < 0.0f) ? -1 : 1) != s_sw_sign && fabsf(ang) > 0.001f) {
        static int ro = -1;
        if (ro < 0) { const char *e = getenv("HH_CAM_SWING_RESTART_OLD"); ro = (e && e[0] == '1'); }
        if (!ro) {
            memcpy(s_sw_eye0, s_sw_last_eye, sizeof(s_sw_eye0));
            memcpy(s_sw_rot0, s_sw_last_rot, sizeof(s_sw_rot0));
            s_sw_init = 0; s_sw_t = 0.0f; s_sw_fixed = 0.0f;
            if (getenv("HH_CAMSCRIPT_TRACE")) fprintf(stderr, "[camscript] swing: side flipped, restart\n");
            a0x = s_sw_eye0[0] - H[0]; a0z = s_sw_eye0[2] - H[2];
            r0 = sqrtf(a0x * a0x + a0z * a0z);
            if (r0 < 1e-3f) { s_sw_on = 0; return; }
            ang = atan2f(a0x * a1z - a0z * a1x, a0x * a1x + a0z * a1z);
        }
    }
    if (!s_sw_init) {
        s_sw_init = 1;
        s_sw_sign = (ang < 0.0f) ? -1 : 1;
        s_sw_step = 1.0f / (s_sw_fixed > 0.0f ? s_sw_fixed : 5.0f + 10.0f * fabsf(ang) / 3.14159265f);
        if (getenv("HH_CAMSCRIPT_TRACE"))
            fprintf(stderr, "[camscript] swing: %.0f deg over %.1f frames\n", ang * 57.29578f, 1.0f / s_sw_step);
    }
    s_sw_t += s_sw_step * g_cam_dt30;
    if (s_sw_t >= 1.0f || fabsf(ang) < 0.001f) { s_sw_on = 0; return; }
    /* (1495) FUN_8c032234: t = 0.5 - 0.5 * cos(pi * progress) (literals pi,
     * 0.5 at 0x8c032278/80) -- a cosine ease, not linear; every lerp below
     * and the end blend use it (sp+24).  HH_CAM_SWING_EASE_OLD=1 = linear. */
    static int eo = -1;
    if (eo < 0) { const char *ev = getenv("HH_CAM_SWING_EASE_OLD"); eo = (ev && ev[0] == '1'); }
    float t = eo ? s_sw_t : 0.5f - 0.5f * cosf(3.14159265f * s_sw_t);
    float c = cosf(ang * t), sn = sinf(ang * t);
    float ux = a0x / r0, uz = a0z / r0;
    float dx = ux * c - uz * sn, dz = ux * sn + uz * c;    /* rotated by ang*t, same sense as ang */
    float r = r0 + (r1 - r0) * t;
    const float G3[3] = { eye[0], eye[1], eye[2] };   /* the target camera's eye */
    eye[0] = H[0] + dx * r; eye[2] = H[2] + dz * r;
    eye[1] = s_sw_eye0[1] + (eye[1] - s_sw_eye0[1]) * t;
    /* (1494) 0x8c034bc6..0x8c034d56: b = min(1, 10 deg / |angle|) (1 below
     * 0.001 rad); once t > 1 - b the orbit point is blended into the target
     * eye with e = (t + b - 1) / b (FUN_8c08f004) -- the last 10 degrees
     * land exactly on the target, and a swing under 10 degrees is a straight
     * blend.  HH_CAM_SWING_BLEND_OLD=1 = orbit only. */
    {
        static int bo = -1;
        if (bo < 0) { const char *ev = getenv("HH_CAM_SWING_BLEND_OLD"); bo = (ev && ev[0] == '1'); }
        float b = fabsf(ang) < 0.001f ? 1.0f : 0.17453f / fabsf(ang);
        if (b > 1.0f) b = 1.0f;
        if (!bo && t > 1.0f - b) {
            float e = (t + b - 1.0f) / b;
            for (int i = 0; i < 3; i++) eye[i] += (G3[i] - eye[i]) * e;
        }
    }
    const float yaw_tgt = rot[1];
    for (int i = 0; i < 3; i++) rot[i] = lerp_ang(s_sw_rot0[i], rot[i], t);
    /* (1496) the yaw outside the end blend goes through FUN_8c032454 with
     * the side 0x8c148858: in the swing's own sense, not the short way
     * (0x8c034f48..0x8c034f68).  The orbit angle measured x->z turns the
     * look yaw (atan2(dx, dz)) the other way.  HH_CAM_SWING_YAW_OLD=1 = short. */
    {
        static int yo = -1;
        if (yo < 0) { const char *ev = getenv("HH_CAM_SWING_YAW_OLD"); yo = (ev && ev[0] == '1'); }
        float b = fabsf(ang) < 0.001f ? 1.0f : 0.17453f / fabsf(ang);
        if (!yo && b < 1.0f && t <= 1.0f - b) {
            float d = yaw_tgt - s_sw_rot0[1];
            while (d >  3.14159265f) d -= 6.2831853f;
            while (d < -3.14159265f) d += 6.2831853f;
            if (ang > 0.0f && d > 0.0f) d -= 6.2831853f;   /* the yaw must turn by -ang */
            if (ang < 0.0f && d < 0.0f) d += 6.2831853f;
            rot[1] = s_sw_rot0[1] + d * t;
        }
    }
    /* (1492) the type-14 camera's own pass (0x8c03735a..0x8c0373d8): D =
     * |eye - hero HIP| (FUN_8c011526, ctx+0x50, (2050)), S = eye + D * view axis
     * (FUN_8c09ae84, row 2 = forward), _cam mode 2 / mask 0x80 S -> eye; a hit
     * puts the eye there.  HH_CAM_SWING_COL_OLD=1 = without. */
    static int co = -1;
    if (co < 0) { const char *e = getenv("HH_CAM_SWING_COL_OLD"); co = (e && e[0] == '1'); }
    if (!co && asb_camera_tree_present()) {
        /* (2050) 0x8c2e1a64 = ctx+0x50 is the HIP (1705), not the feet: from the
         * feet D came out some 50 too long, S lay behind Jack in the wall of a
         * narrow place, and the eye was put on that wall for a few pictures.
         * HH_CAM_SWING_FEET=1 = alt. */
        extern float hero_hip_height(void);
        static int fo = -1;
        if (fo < 0) { const char *e = getenv("HH_CAM_SWING_FEET"); fo = (e && e[0] == '1'); }
        float dx0 = eye[0] - hero_pos[0], dy0 = eye[1] - hero_pos[1] - (fo ? 0.0f : hero_hip_height()), dz0 = eye[2] - hero_pos[2];
        float D = sqrtf(dx0 * dx0 + dy0 * dy0 + dz0 * dz0);
        float cp = cosf(rot[0]);   /* look_at_euler: pitch = asin((eye.y - look.y) / len) */
        float F[3] = { sinf(rot[1]) * cp, -sinf(rot[0]), cosf(rot[1]) * cp };
        float S[3] = { eye[0] + D * F[0], eye[1] + D * F[1], eye[2] + D * F[2] };
        ActHit h;
        if (cam_query_mode2(S, eye, &h)) {
            static int said = 0;
            if (said++ < 6 && getenv("HH_CAMSCRIPT_TRACE"))
                fprintf(stderr, "[camscript] swing: _cam hit t %.2f -> eye (%.0f, %.0f, %.0f)\n", h.t, h.point[0], h.point[1], h.point[2]);
            memcpy(eye, h.point, sizeof(float) * 3);
        }
    }
    memcpy(s_sw_last_eye, eye, sizeof(s_sw_last_eye));
    memcpy(s_sw_last_rot, rot, sizeof(s_sw_last_rot));
}

int camera_script_recenter(const float hero_pos[3], float hero_yaw, float angle_rad)
{
    if (camera_slot_get_active() != 8 || !g_cs[8].used) return 0;
    if (s_sw_on && cam_swing_enabled()) return 0;   /* (1489) FUN_8c0345c4: not while slot 3 is live */
    if (cam_swing_enabled() && g_prev_eye_valid) {
        memcpy(s_sw_eye0, g_prev_eye, sizeof(s_sw_eye0));
        memcpy(s_sw_rot0, g_prev_rot, sizeof(s_sw_rot0));
        s_sw_on = 1; s_sw_init = 0; s_sw_t = 0.0f; s_sw_slot = 8; s_sw_fixed = 0.0f;
    }
    camera_script_init_behind(angle_rad, hero_pos, hero_yaw);
    if (getenv("HH_CAMSCRIPT_TRACE"))
        fprintf(stderr, "[camscript] recenter: anchor at %.0f deg behind the hero -> (%.0f, %.0f, %.0f)\n",
                angle_rad * 180.0f / 3.14159265f, g_anchor[0], g_anchor[1], g_anchor[2]);
    return 1;
}

void camera_script_note_hero_yaw(float yaw)
{
    g_hero_yaw = yaw;
}

void camera_script_note_eye(const float eye[3])
{
    memcpy(g_prev_eye, eye, sizeof(g_prev_eye));
    g_prev_eye_valid = 1;
}

int camera_script_active(void)
{
    int slot = camera_slot_get_active();
    return slot >= 0 && slot < CS_SLOTS && g_cs[slot].used;
}

/* (1743) The hero was put somewhere else (arrival, Continue): the DC builds
 * the level camera anew there.  The active camera is activated again on the
 * next tick and starts at its goal instead of gliding over from the old eye. */
void camera_script_cut(void)
{
    g_prev_active = -1;
    g_hero_prev_valid = 0; g_prev_eye_valid = 0; g_last_lead_valid = 0; g_prev_rot_valid = 0;
    g_wall_state = 0;
    s_sw_on = 0; s_sw_init = 0; s_sw_t = 0.0f;
}

void camera_script_reset(void)
{
    hero_cut_reset();                                  /* (1838) */
    memset(g_cs, 0, sizeof(g_cs)); boss_forget();
    g_prev_active = -1;
    g_anchor_valid = 0; g_hero_prev_valid = 0; g_prev_eye_valid = 0; g_last_lead_valid = 0;
    g_prev_rot_valid = 0;
    g_wall_state = 0;
    s_sw_on = 0; s_sw_init = 0; s_sw_t = 0.0f;   /* (1499) no swing across a level load */
    g_band[0] = 200.0f; g_band[1] = 350.0f; g_band[2] = 50.0f;
}

void camera_script_forward(const float rot[3], float d[3])
{
    float cp = cosf(rot[0]);
    d[0] = cp * sinf(rot[1]); d[1] = -sinf(rot[0]); d[2] = cp * cosf(rot[1]);
}

/* FUN_8c098b88 */
static void look_at_euler(const float a[3], const float b[3], float out[3])
{
    float dx = b[0] - a[0], dy = a[1] - b[1], dz = b[2] - a[2];
    out[1] = (dz == 0.0f) ? ((dx > 0.0f) ? 1.5707964f : -1.5707964f) : atan2f(dx, dz);
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    out[0] = (len == 0.0f) ? 0.0f : asinf(dy / len);
    out[2] = 0.0f;
}

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

/* FUN_8c0a77c0 per axis: the limiter walks toward the goal at `rate` per
 * frame, the value follows the limiter by `smooth` per frame. */
static void approach(float *cur, float *lim, float goal, float rate, float smooth, float G, int angle)
{
    float k = smooth * G; if (k > 1.0f) k = 1.0f;
    /* (2015) 0x8c0a77de multiplies by G once a GAME tick (25 or 30 a second).
     * Taken per picture the same factor trails further behind a moving goal,
     * the more pictures the more: v (1-k)/k.  As (1986): k1 = the tick's
     * factor, t / (t + (1-k1)/k1) for t ticks.  HH_CAM_SMOOTH_OLD=1 = alt. */
    if (!cam_smooth_old() && G > 0.0f) {
        float hz = (float)video_tick_rate(), k1 = smooth * 30.0f / hz, t = G * hz / 30.0f;
        k = k1 >= 1.0f ? 1.0f : k1 <= 0.0f ? 0.0f : t / (t + (1.0f - k1) / k1);
        if (k > 1.0f) k = 1.0f;
    }
    float d = goal - *lim;
    if (angle) d = wrap_pi(d);
    /* (788) the step against the remaining distance, not a sign test after
     * the step: with mode 10's rotation rate of 25 rad a frame the step
     * overshot by several turns, the wrapped sign came out either way and
     * the limiter wandered off (-200, -450, ...) */
    float step = rate * G;
    if (fabsf(d) <= step) *lim = goal;
    else *lim += d > 0.0f ? step : -step;
    if (angle) *lim = wrap_pi(*lim);
    float e = *lim - *cur;
    if (angle) e = wrap_pi(e);
    *cur += e * k;
    if (angle) *cur = wrap_pi(*cur);
}

/* (1695) the cameras measure from the vec3 at 0x8c2e1a70 (ctx+0x5c = the
 * feet + 80, FUN_8c10bf4c), not from the hero's feet: the look-at
 * (FUN_8c03679c, 0x8c0367d0), the pivot (FUN_8c03390c, 0x8c03392a) and the
 * common pass's start (0x8c037274) all copy it and put their own height on
 * top.  The port used the feet: the band camera (slot 8, eye 200 up, 350
 * back) looked 70 instead of 150 above them and tilted ~20 degrees down
 * instead of ~8.  HH_CAM_LOOK_OLD=1 = alt.
 * (1718) Its height ctx+0x60 is not fixed: FUN_8c0ff998 (0x8c0ffaf0) eases
 * it to feet + 30 while he crouches (ctx+0x1fc) or rolls.  The eye hangs on
 * ctx+0x68 (the ground) and stays up, so the camera tilts down and Jack sits
 * higher in the picture.  HH_CAM_CROUCH_OLD=1 = a fixed 80. */
static float cs_ref_y(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CAM_LOOK_OLD"); old = (e && e[0] == '1'); }
    static int co = -1;
    if (co < 0) { const char *e = getenv("HH_CAM_CROUCH_OLD"); co = (e && e[0] == '1'); }
    return old ? 0.0f : co ? 80.0f : hero_crouch_head_height();
}

/* FUN_8c03679c: the look-at half */
static void look_at(CsCamera *k, const float hero_pos[3])
{
    float P[3];
    if (k->attach) { P[0] = hero_pos[0]; P[1] = hero_pos[1] + cs_ref_y() + k->attach_h; P[2] = hero_pos[2]; }
    else memcpy(P, k->fixed_pt, sizeof(P));
    float ang[3];
    look_at_euler(k->eye, P, ang);
    if (k->scale[1] != 1.0f || k->scale[0] != 1.0f) {
        float d0 = wrap_pi(ang[0] - k->rot_snap[0]) * k->scale[0];
        float d1 = wrap_pi(ang[1] - k->rot_snap[1]) * k->scale[1];
        ang[0] = k->rot_snap[0] + d0;
        ang[1] = k->rot_snap[1] + d1;
    }
    if (!k->lock_pitch) k->goal_rot[0] = ang[0];
    if (!k->lock_yaw)   k->goal_rot[1] = ang[1];
    k->goal_rot[2] = 0.0f;
}

/* FUN_8c097a0c: the projection of P onto the line A->B, in XZ only (y
 * keeps A's); FUN_8c097b7e: the same in 3D, 1 when it lies on the segment */
static void proj_xz(const float a[3], const float b[3], const float p[3], float out[3])
{
    float dx = b[0] - a[0], dz = b[2] - a[2];
    float d2 = dx * dx + dz * dz;
    float t = d2 > 0.0f ? ((p[0] - a[0]) * dx + (p[2] - a[2]) * dz) / d2 : 0.0f;
    out[0] = a[0] + t * dx; out[1] = a[1]; out[2] = a[2] + t * dz;
}
static int proj_3d_inside(const float a[3], const float b[3], const float p[3])
{
    float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    float t = d2 > 0.0f ? ((p[0] - a[0]) * d[0] + (p[1] - a[1]) * d[1] + (p[2] - a[2]) * d[2]) / d2 : 0.0f;
    return !(t > 1.0f) && !(t < 0.0f);
}
static float dist_xz(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dz = a[2] - b[2];
    return sqrtf(dx * dx + dz * dz);
}
static float dist2_3d(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

/* FUN_8c03647c, the rail: the eye's goal follows the hero's projection
 * onto A->B, `range` behind it toward F, clamped to the rail's ends, its
 * height interpolated along the rail (with the DC's squared ratio) and
 * lifted by f23 when the hero is within f24. */
static void rail_step(CsCamera *k, const float hero_pos[3])
{
    const float *A = k->rail_a, *B = k->rail_b, *F = k->rail_f;
    float range = k->rail_range * k->scale[2];
    float P[3]; proj_xz(A, B, hero_pos, P);
    for (int i = 0; i < 3; i++) P[i] = F[i] + (P[i] - F[i]) * k->scale[2];
    float Q[3];
    if (range > dist_xz(P, F)) memcpy(Q, F, sizeof(Q));
    else {
        float dir[3] = { F[0] - P[0], F[1] - P[1], F[2] - P[2] };
        float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (l > 0.0f) for (int i = 0; i < 3; i++) dir[i] = dir[i] / l * range;
        for (int i = 0; i < 3; i++) Q[i] = P[i] + dir[i];
    }
    if (!proj_3d_inside(A, B, Q)) {
        if (dist2_3d(Q, B) > dist2_3d(Q, A)) memcpy(Q, A, sizeof(Q)); else memcpy(Q, B, sizeof(Q));
    }
    float dh = dist_xz(Q, hero_pos);
    float lift = (k->rail_lift_dist > dh && k->rail_lift_dist != 0.0f)
                 ? (k->rail_lift_dist - dh) * k->rail_lift / k->rail_lift_dist : 0.0f;
    float y = A[1] + lift;
    float L2 = (B[0] - A[0]) * (B[0] - A[0]) + (B[2] - A[2]) * (B[2] - A[2]);
    float l2 = (Q[0] - A[0]) * (Q[0] - A[0]) + (Q[2] - A[2]) * (Q[2] - A[2]);
    if (L2 > 0.0f) y += (B[1] - A[1]) * l2 / L2;
    Q[1] = y;
    memcpy(k->goal, Q, sizeof(k->goal));
}

/* FUN_8c03390c, the pivot: the eye on the ray from the pivot through the
 * hero (+ attach height), R from the pivot; the height held when f29 says so. */
static void pivot_step(CsCamera *k, const float hero_pos[3])
{
    float h[3] = { hero_pos[0], hero_pos[1] + cs_ref_y() + k->attach_h, hero_pos[2] };
    float d[3] = { h[0] - k->pivot[0], h[1] - k->pivot[1], h[2] - k->pivot[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 0.0f) for (int i = 0; i < 3; i++) d[i] = d[i] / l * k->pivot_r;
    for (int i = 0; i < 3; i++) k->goal[i] = k->pivot[i] + d[i];
    if (k->pivot_hold_y) k->goal[1] = k->pivot_y;
}

void camera_script_blend(int slot, float a, float b, float c, float d)
{
    (void)slot;
    g_blend[0] = a; g_blend[1] = b; g_blend[2] = c; g_blend[3] = d;
    g_blend_pending = 1;
}

/* (785) slot 7 = the engine's mode-12 camera, FUN_8c035974 (read from the
 * disassembly; activation passes 1, the per-frame driver FUN_8c036f40 0):
 *   anchor A = 0x8c2e1a70 (ctx+0x5c, the feet + 80), off = DAT_8c148874..
 *   87c as floats; focal +0x124 = 0.5 * width / tan(DAT_8c148884 * pi/360)
 *   -- a horizontal FOV in degrees.  eye = A + off; the _cam layer
 *   (FUN_8c0470da, mode 2) is asked from A - (0, 100, 0) to the eye: a hit
 *   starts a bisection in XZ -- halve off.x/off.z, step the eye by them
 *   toward the anchor while blocked, away again once clear, until the
 *   first clear position or both halves are within +/-20.  Never clear:
 *   the eye takes the last hit's height.  goal_rot = look_at(eye, A +
 *   (0, DAT_8c148880, 0)), goal = eye.  The common pass does the rest.
 * The SECOND block (DAT_8c148888.., API[146]) is copied over this one only
 * in FUN_8c036950's state 3, and no instruction ever stores 3 into its
 * state word 0x8c2051cc (writers: FUN_8c032584 with 0, FUN_8c036950 with
 * 0/1/2) -- so it is never read. */
static int g_m12[5] = { -500, 680, 0, 100, 80 };

/* (786) slot 6 = the engine's mode-11 camera, FUN_8c035568: the WALL
 * camera.  Read from the disassembly:
 *   lateral L = +100 when ctx+0x338 (the side the wall ends to) is -1,
 *   -100 when +1, else 0 (DAT_8c14886c; FUN_8c032350 ramps it, then the
 *   handler overwrites it with the target -- so it is the target);
 *   live smoothing 25 / 0.2 (position), 0.2 / 0.15 (rotation) -- every
 *   frame (FUN_8c0324f4, FUN_8c032540);
 *   yaw = look_at(ctx+0x32c, origin): facing INTO the wall; M = that yaw
 *   (FUN_8c09acc8) at ctx+0x50, the HIP (1705); eye P = (L, 80, -250) x M, look
 *   point T = (L, 60, -30) x M -- 250 out from the wall, beside Jack;
 *   _cam (mode 1): hip -> hip + 100 n; a hit moves the start to the
 *   hit point + its normal; start -> P; a hit puts P there.
 *   goal = P, goal_rot = look_at(P, T).
 * The handler sets no focal length: the constructor's 500 (1706). */
static void wall_cam_local(const float pos[3], float yaw, float lx, float ly, float lz, float out[3])
{
    float s = sinf(yaw), c = cosf(yaw);
    out[0] = pos[0] + lx * c + lz * s;       /* row vector x RotY (FUN_8c09aee0) */
    out[1] = pos[1] + ly;
    out[2] = pos[2] - lx * s + lz * c;
}

static void mode11_step(CsCamera *k, const float hero_pos[3])
{
    int side = hero_wall_side();
    float L = side == -1 ? 100.0f : side == 1 ? -100.0f : 0.0f;
    g_rate_pos = 25.0f; g_smooth_pos = 0.2f; g_rate_rot = 0.2f; g_smooth_rot = 0.15f;
    const float *n = hero_wall_normal();
    float zero[3] = { 0.0f, 0.0f, 0.0f }, r[3];
    look_at_euler(n, zero, r);
    float P[3], T[3];
    float A[3] = { hero_pos[0], hero_pos[1] + hero_hip_height(), hero_pos[2] };   /* (1705) ctx+0x50 = hip */
    wall_cam_local(A, r[1], L, 80.0f, -250.0f, P);
    wall_cam_local(A, r[1], L, 60.0f, -30.0f, T);
    float B[3] = { A[0] + n[0] * 100.0f, A[1] + n[1] * 100.0f, A[2] + n[2] * 100.0f };
    ActHit h;
    if (cs_cam_q(A, B, 1, &h)) {
        float hn[3] = { h.normal[0], h.normal[1], h.normal[2] };
        float l = sqrtf(hn[0] * hn[0] + hn[1] * hn[1] + hn[2] * hn[2]);
        if (l > 1e-6f) { hn[0] /= l; hn[1] /= l; hn[2] /= l; }
        /* the port's polygons carry no reliable winding: face the start */
        if (hn[0] * (B[0] - A[0]) + hn[1] * (B[1] - A[1]) + hn[2] * (B[2] - A[2]) > 0.0f) {
            hn[0] = -hn[0]; hn[1] = -hn[1]; hn[2] = -hn[2];
        }
        for (int i = 0; i < 3; i++) A[i] = h.point[i] + hn[i];
    }
    if (cs_cam_q(A, P, 1, &h)) memcpy(P, h.point, sizeof(P));
    memcpy(k->goal, P, sizeof(k->goal));
    look_at_euler(P, T, k->goal_rot);
}

/* (788) slot 4 = the engine's mode-10 camera, FUN_8c035c08 -- with no
 * lock-on target (0x8c1488b4 == 0) the AIM camera -- (792): ctx+0xfc is the
 * gun raised, not running -- read from 0x8c03624e..0x8c036448:
 *   smoothing 25 / 0.2, 25 / 0.15 (0x8c035dc0: no lock-on target);
 *   E = (X, 100, Z) x hero matrix, X = +30 when ctx+0x338 == 1, else -30,
 *   Z = 160 (100 when ctx+0x158 != 0 -- (1028) built); the hero faces
 *   local -Z, so E is 160 BEHIND him, 100 up, 30 to the side;
 *   S = (0, -30, 0) x hero matrix; _cam (mode 2) S -> E: a hit puts E at
 *   the hit point + its normal, and if S -> (E.x, anchor.y + 100, E.z) is
 *   clear too, E.y = anchor.y + 100 (anchor = feet + 80);
 *   T = (0, 0, -300) x hero matrix with T.y = anchor.y + 20 -- 300 ahead;
 *   goal = E, goal_rot = look_at(E, T).  Flags 0x80: the common _cam pass
 *   runs for this camera ONLY -- (1139), the old note had it inverted. */
/* (1480) FUN_8c035c08 WITH a lock-on target (0x8c1488b4 != 0), read raw
 * 0x8c035c26..0x8c03624e:
 *   head: hero target T = ctx+0x290; with T (and pad key 4 not held) the
 *     lock is T and its position 0x8c1488b8 = T's object-matrix translation;
 *   smoothing 35 / 0.2 (pos), 15 / 0.08 (rot) while T is set
 *     (0x8c035d52..0x8c035d6a, ctx+0xe4 <= 1);
 *   P = (s, 80, 0) x hero matrix, s = -60 if 0x8c1488b0 else +60;
 *   E = P + 150 * normalize(P - target) (FUN_8c0a792c a-=b, FUN_8c011508,
 *     FUN_8c0a79e4 a*=s, FUN_8c0a78f0 a+=b -- read raw);
 *   FUN_8c0470da(_cam, target, E, mode 1, rec+0x28 = 0x80, hero excluded):
 *   - clear: goal = E, goal_rot = look_at(E, target);
 *   - hit h1 within 150 of E (|E-h1|^2 < 22500): goal_rot = look_at(h1,
 *     target), goal = h1 only if the current goal is more than 10 away;
 *   - else the other shoulder (-s): E2, test 2:
 *     clear -> flip 0x8c1488b0, goal = E2;
 *     hit h2: c = |cam+0x9c - ctx+0x5c|^2; c > |E-h1|^2 -> goal = h1;
 *     else c > |E2-h2|^2 -> flip, goal = h2; else the plain aim camera.
 * (1482) pad key 4 = X built below.  Not built: keeping the lock after T
 * drops while |wrap(0x8c23fc78 - ctx+0x88)| <= 40 deg -- 0x8c23fc78 is the
 * yaw of the LAST FUN_8c098b88 call, which looking ahead is the hero yaw
 * + pi in the port's convention, so taken literally the rule would drop
 * at once; the convention is unproven (todo (1482)).
 * HH_AIMCAM_LOCK_OLD=1 = always the plain aim camera (1481). */
static int g_lock_side;   /* 0x8c1488b0 */
static float dist2(const float a[3], const float b[3])
{
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z;
}
static void lock_eye(const float M[3], float yaw, int side, const float tgt[3], float E[3])
{
    float P[3];
    wall_cam_local(M, yaw, side ? -60.0f : 60.0f, 80.0f, 0.0f, P);
    float d[3] = { P[0] - tgt[0], P[1] - tgt[1], P[2] - tgt[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 1e-6f) { d[0] /= l; d[1] /= l; d[2] /= l; }
    for (int i = 0; i < 3; i++) E[i] = P[i] + 150.0f * d[i];
}
static int mode10_lock_step(CsCamera *k, const float M[3], float yaw, const float hero_pos[3])
{
    static int old = -1;
    /* (1481) measured with a real lock (S48_HQ_2), on by default */
    if (old < 0) { const char *e = getenv("HH_AIMCAM_LOCK_OLD"); old = (e && e[0] == '1'); }
    if (old) return 0;
    int T = hero_target_locked();
    /* (1482) 0x8c035c2e..0x8c035c9e: with X (pad key 4, FUN_8c08d910(pad, 4))
     * held the lock survives only while 0x8c1488c4 (+1 per frame, 0 on
     * release) stays below (int)(8.0 / G) = 8 DC frames; then the plain aim
     * camera.  HH_AIMCAM_XHOLD_OLD=1 = ignore X. */
    {
        static float held = 0.0f;
        static int xo = -1;
        if (xo < 0) { const char *e = getenv("HH_AIMCAM_XHOLD_OLD"); xo = (e && e[0] == '1'); }
        if (T >= 0 && !xo && hero_target_x_held()) {
            held += g_cam_dt30;
            if (!(8.0f > held)) {
                static int said = 0;
                if (said++ < 4 && getenv("HH_CAMSCRIPT_TRACE"))
                    fprintf(stderr, "[camscript] lock-on camera: X held %.1f frames -> plain aim camera\n", held);
                return 0;
            }
        } else held = 0.0f;
    }
    ObjectManager *mgr = objman_get_global();
    GameObject *t = (mgr && T >= 0 && T < mgr->count) ? mgr->slots[T] : NULL;
    if (!t) return 0;
    g_rate_pos = 35.0f; g_smooth_pos = 0.2f; g_rate_rot = 15.0f; g_smooth_rot = 0.08f;
    /* object-matrix translation = the animated ROOT bone (1374): Jack +97.6,
     * active bikers +85..88, AI-less enemies on the floor.  (1484) the
     * target's own root node world translation when its model has one,
     * else feet + 97.6.  HH_AIMCAM_ROOT_OLD=1 = always feet + 97.6. */
    float tgt[3] = { t->pos[0], t->pos[1] + 97.6f, t->pos[2] };
    {
        static int ro = -1;
        if (ro < 0) { const char *e = getenv("HH_AIMCAM_ROOT_OLD"); ro = (e && e[0] == '1'); }
        const AOBModel *m = t->aob_model;
        if (!ro && m) for (int ni = 0; ni < m->node_count; ni++)
            if (m->nodes[ni].parent < 0) {
                const float *w = m->nodes[ni].world_matrix;
                if (w[3] == w[3] && w[7] == w[7] && w[11] == w[11] &&
                    fabsf(w[3] - t->pos[0]) < 300.0f && fabsf(w[11] - t->pos[2]) < 300.0f &&
                    w[7] - t->pos[1] > -50.0f && w[7] - t->pos[1] < 250.0f) {
                    tgt[0] = w[3]; tgt[1] = w[7]; tgt[2] = w[11];
                }
                break;
            }
    }
    float E[3], E2[3];
    ActHit h1, h2;
    const char *how;
    lock_eye(M, yaw, g_lock_side, tgt, E);
    if (!asb_camera_query_segment_rom(tgt, E, 1, 0x80u, &h1)) {
        memcpy(k->goal, E, sizeof(k->goal)); look_at_euler(E, tgt, k->goal_rot); how = "frei";
    } else {
        float d1 = dist2(E, h1.point);
        if (d1 < 22500.0f) {
            look_at_euler(h1.point, tgt, k->goal_rot);
            if (dist2(k->goal, h1.point) > 100.0f) memcpy(k->goal, h1.point, sizeof(k->goal));
            how = "Treffer nah";
        } else {
            lock_eye(M, yaw, !g_lock_side, tgt, E2);
            if (!asb_camera_query_segment_rom(tgt, E2, 1, 0x80u, &h2)) {
                g_lock_side = !g_lock_side;
                memcpy(k->goal, E2, sizeof(k->goal)); look_at_euler(E2, tgt, k->goal_rot); how = "andere Schulter";
            } else {
                float d2 = dist2(E2, h2.point);
                float anchor[3] = { hero_pos[0], hero_pos[1] + hero_crouch_head_height(), hero_pos[2] };
                float c = dist2(k->eye, anchor);   /* cam+0x9c vs ctx+0x5c */
                if (c > d1) {
                    memcpy(k->goal, h1.point, sizeof(k->goal)); look_at_euler(h1.point, tgt, k->goal_rot); how = "h1";
                } else if (c > d2) {
                    g_lock_side = !g_lock_side;
                    memcpy(k->goal, h2.point, sizeof(k->goal)); look_at_euler(h2.point, tgt, k->goal_rot); how = "h2";
                } else return 0;
            }
        }
    }
    static int said = 0;
    if (said < 12 && getenv("HH_CAMSCRIPT_TRACE")) { said++;
        fprintf(stderr, "[camscript] lock-on camera: target %d '%s' (%.0f, %.0f, %.0f; feet y %.0f), side %d, %s -> eye (%.0f, %.0f, %.0f)\n",
                T, t->name, tgt[0], tgt[1], tgt[2], t->pos[1], g_lock_side, how, k->goal[0], k->goal[1], k->goal[2]); }
    return 1;
}

static void mode10_step(CsCamera *k, const float hero_pos[3])
{
    g_rate_pos = 25.0f; g_smooth_pos = 0.2f; g_rate_rot = 25.0f; g_smooth_rot = 0.15f;
    float X = hero_wall_side() == 1 ? 30.0f : -30.0f;
    float yaw = g_hero_yaw;
    /* the port's object matrix is the DC's: row0 = (cos, 0, -sin), row2 =
     * (sin, 0, cos) (object.h), which wall_cam_local() applies */
    float E[3], Sp[3], T[3];
    /* (1028) Z = 100 instead of 160 while he peeks round a wall's end
     * (ctx+0x158 != 0, hero_wall_peek_active(), (1026)) */
    /* (1434) "x hero matrix" ist die OBJEKTmatrix G_8c2e1a38+8 (0x8c0362e0),
     * und deren Verschiebung ist das BECKEN (live 97,6 ueber dem Boden,
     * geduckt 40,6 -- (1374)).  Der Port rechnete ab den Fuessen: das Auge
     * lag ~98 zu tief ("Zielkamera zu tief").  HH_AIMCAM_PELVIS_OLD=1 = alt. */
    static int pel_old = -1;
    if (pel_old < 0) { const char *e = getenv("HH_AIMCAM_PELVIS_OLD"); pel_old = (e && e[0] == '1'); }
    float M[3] = { hero_pos[0], hero_pos[1] + (pel_old ? 0.0f : (hero_crouch_active() ? 40.6f : 97.6f)), hero_pos[2] };
    if (mode10_lock_step(k, M, yaw, hero_pos)) return;
    wall_cam_local(M, yaw, X, 100.0f, hero_wall_peek_active() ? 100.0f : 160.0f, E);
    wall_cam_local(M, yaw, 0.0f, -30.0f, 0.0f, Sp);
    wall_cam_local(M, yaw, 0.0f, 0.0f, -300.0f, T);
    /* (1006) 0x8c0363c8/0x8c03645c read the hero's head point ctx+0x60
     * (0x8c2e1a74): feet + 80, easing to + 30 while he crouches */
    float anchor_y = hero_pos[1] + hero_crouch_head_height();
    T[1] = anchor_y + 20.0f;
    ActHit h;
    if (cs_cam_q(Sp, E, 2, &h)) {
        float hn[3] = { h.normal[0], h.normal[1], h.normal[2] };
        float l = sqrtf(hn[0] * hn[0] + hn[1] * hn[1] + hn[2] * hn[2]);
        if (l > 1e-6f) { hn[0] /= l; hn[1] /= l; hn[2] /= l; }
        if (hn[0] * (E[0] - Sp[0]) + hn[1] * (E[1] - Sp[1]) + hn[2] * (E[2] - Sp[2]) > 0.0f) {
            hn[0] = -hn[0]; hn[1] = -hn[1]; hn[2] = -hn[2];
        }
        for (int i = 0; i < 3; i++) E[i] = h.point[i] + hn[i];
        float B[3] = { E[0], anchor_y + 100.0f, E[2] };
        if (!cs_cam_q(Sp, B, 2, &h)) E[1] = anchor_y + 100.0f;
        static int said = 0;
        if (said < 4 && getenv("HH_CAMSCRIPT_TRACE")) { said++;
            fprintf(stderr, "[camscript] run camera: _cam hit t %.2f -> eye (%.0f, %.0f, %.0f)\n", h.t, E[0], E[1], E[2]); }
    }
    memcpy(k->goal, E, sizeof(k->goal));
    look_at_euler(E, T, k->goal_rot);
}

/* (786) FUN_8c036950's state word 0x8c2051cc, the half this port drives:
 *   1 when ctx+0x328 == 1.0 and ctx+0x338 != 0 (fully at a wall that ends
 *     beside Jack), or ctx+0x328 != 0 and ctx+0x34c and the requested slot
 *     is not 8;
 *   0 otherwise.
 * 0 -> 1 glides to slot 6 (FUN_8c032cbc 0.5 / 0.3 / 0.5 / 0.3), 1 -> 0
 * glides back to the requested slot (1.0 / 0.6 / 1.0 / 0.6).  The
 * requested register itself is never touched.  (1035) built: ctx+0x158
 * (-1 forces 1, +1 picks 1, or 2 once ctx+0x154 == 1.0).  State 2 (slot 4,
 * mode 10, FUN_8c035c08) is built since (788), its lock-on half (1480)-(1482).
 * (1483) FUN_8c033d10 (0x8c036c52, only 1 -> 0 with slot 8 requested)
 * copies the active camera's eye (+0x9c) and rotation (+0x90) into slot 8
 * (+0xf8/+0x148/+0x9c, +0x154/+0x90) before the glide: activate() already
 * starts every glide from g_prev_eye/g_prev_rot, which is the same handover.
 * State 3 is unreachable in the ROM (see g_m12). */
static int effective_slot(int sel, const float hero_pos[3])
{
    if (sel == 5 || game_mode_get() == 14) { g_wall_state = 0; return sel; }
    {   /* (1420) auf dem Motorrad ist der R-Ausloeser das GAS, nicht das
         * Zielen (ctx+0xfc) -- der Zustandswechsel FUN_8c036950 gehoert dem
         * Fusshelden (Modus 5).  Sonst sprang beim Gasgeben die Zielkamera
         * (Platz 4) ein.  HH_BIKE_AIMCAM_OLD=1 = alt. */
        static int bo = -1;
        if (bo < 0) { const char *e = getenv("HH_BIKE_AIMCAM_OLD"); bo = (e && e[0] == '1'); }
        if (!bo && bike_active()) { g_wall_state = 0; return sel; }
    }
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WALLCAM"); on = (e && e[0] == '0') ? 0 : 1; }
    static int run_on = -1;
    if (run_on < 0) { const char *e = getenv("HH_RUNCAM"); run_on = (e && e[0] == '0') ? 0 : 1; }
    static int peek_on = -1;
    if (peek_on < 0) { const char *e = getenv("HH_PEEKCAM"); peek_on = (e && e[0] == '0') ? 0 : 1; }
    float W = hero_wall_contact();
    int now = 0;
    if (on && ((W >= 1.0f && hero_wall_side() != 0) || (W != 0.0f && hero_wall_end() && sel != 8)))
        now = 1;
    /* (1035) 0x8c036a2c..0x8c036a60: peeking back (ctx+0x158 == -1) keeps
     * the wall camera; peeking out keeps it until ctx+0x154 reaches 1.0,
     * then the aim camera (state 2, slot 4, Z = 100 by (1028)) */
    else if (peek_on && hero_wall_peek_dir() == -1)
        now = 1;
    else if (peek_on && hero_wall_peek_dir() == 1)
        now = hero_wall_peek_time() >= 1.0f ? 2 : 1;
    /* (788) 0x8c036aa0: no wall contact and ctx+0xfc above 0.5 -> state 2,
     * slot 4 -- (792) the gun up, i.e. the over-the-shoulder aim camera */
    else if (run_on && W == 0.0f && hero_run_factor() > 0.5f)
        now = 2;
    if (now != g_wall_state) {
        int was = g_wall_state;
        if (now == 1) camera_script_blend(6, 0.5f, 0.3f, 0.5f, 0.3f);
        else if (now == 2) {
            /* (1491) entering state 2 sets the lock-on shoulder 0x8c1488b0:
             * from 0 to 1 (0x8c036b88), from 1 to 0 if ctx+0x338 == 1 else 1
             * (0x8c036c72) -- so by default the lock camera sits on the
             * plain aim camera's (-30) side.  HH_LOCK_SIDE_OLD=1 = keep. */
            static int lso = -1;
            if (lso < 0) { const char *e = getenv("HH_LOCK_SIDE_OLD"); lso = (e && e[0] == '1'); }
            if (!lso) g_lock_side = (was == 1 && hero_wall_side() == 1) ? 0 : 1;
            /* 1 -> 2: FUN_8c032cbc(4, 0.4 / 0.2 / 0.3 / 0.2); 0 -> 2 with
             * slot 8 requested goes through the mode-14 transition camera
             * (slot 3, FUN_8c0348a0) -- the same glide stands in for it;
             * 0 -> 2 otherwise is FUN_8c032a72(4), a cut */
            /* (1488) 0 -> 2 with slot 8: 0x8c036bc6..0x8c036be6 steps the aim
             * camera, 0x8c148850 = 4, FUN_8c034654(8) -- the swing, to slot 4 */
            /* (1489) the DC skips this while the transition camera (0x8c2051dc
             * = table entry 3) is live and stays on it; the port's slot
             * switch is immediate, so a new swing from the current eye is the
             * closer stand-in (a skip would be a hard cut here) */
            if (was == 0 && sel == 8 && cam_swing_enabled() && g_prev_eye_valid) {
                memcpy(s_sw_eye0, g_prev_eye, sizeof(s_sw_eye0));
                memcpy(s_sw_rot0, g_prev_rot, sizeof(s_sw_rot0));
                s_sw_on = 1; s_sw_init = 0; s_sw_t = 0.0f; s_sw_slot = 4; s_sw_fixed = 0.0f;
            } else if (was == 1 || sel == 8) camera_script_blend(4, 0.4f, 0.2f, 0.3f, 0.2f);
        }
        else if (was == 1) camera_script_blend(sel, 1.0f, 0.6f, 1.0f, 0.6f);
        /* 2 -> 0 is FUN_8c032a72(sel): a cut -- (1490) except with slot 8
         * requested (0x8c036da8..0x8c036dea): FUN_8c0339e4(slot 8, 0) puts the
         * band anchor behind the hero, one handler step, 0x8c148850 = 8 and
         * FUN_8c034654(4) -- a swing of a FIXED 5 frames -- via slot 3 */
        else if (was == 2 && now == 0 && sel == 8 && cam_swing_enabled() && g_prev_eye_valid && g_cs[8].used) {
            camera_script_init_behind(0.0f, hero_pos, g_hero_yaw);
            memcpy(s_sw_eye0, g_prev_eye, sizeof(s_sw_eye0));
            memcpy(s_sw_rot0, g_prev_rot, sizeof(s_sw_rot0));
            s_sw_on = 1; s_sw_init = 0; s_sw_t = 0.0f; s_sw_slot = 8; s_sw_fixed = 5.0f;
        }
        fprintf(stderr, "[camscript] player camera state %d -> %d (contact %.2f, side %d, run %.2f)\n",
                was, now, W, hero_wall_side(), hero_run_factor());
        g_wall_state = now;
    }
    return g_wall_state == 1 ? 6 : g_wall_state == 2 ? 4 : sel;
}

void camera_script_set_mode12(int ox, int oy, int oz, int look_h, int fov_deg)
{
    g_m12[0] = ox; g_m12[1] = oy; g_m12[2] = oz; g_m12[3] = look_h; g_m12[4] = fov_deg;
}

static void mode12_step(CsCamera *k, const float hero_pos[3])
{
    /* (1006) 0x8c035a9c: ctx+0x60, the head point (hero_crouch.h) */
    float A[3] = { hero_pos[0], hero_pos[1] + hero_crouch_head_height(), hero_pos[2] };
    float ox = (float)g_m12[0], oz = (float)g_m12[2];
    float from[3] = { A[0], A[1] - 100.0f, A[2] };
    float eye[3]  = { A[0] + ox, A[1] + (float)g_m12[1], A[2] + oz };
    ActHit h;
    int found = 1;
    if (hit_from_lead(from, eye, &h)) {
        found = 0;
        float sign = -1.0f;
        while (ox > 20.0f || ox < -20.0f || oz > 20.0f || oz < -20.0f) {
            ox *= 0.5f; oz *= 0.5f;
            eye[0] += ox * sign; eye[2] += oz * sign;
            if (hit_from_lead(from, eye, &h)) sign = -1.0f;
            else { found = 1; break; }
        }
        if (!found) eye[1] = h.point[1];
    }
    float T[3] = { A[0], A[1] + (float)g_m12[3], A[2] };
    memcpy(k->goal, eye, sizeof(k->goal));
    look_at_euler(eye, T, k->goal_rot);
    k->fov_h = (float)g_m12[4] * 3.14159265f / 180.0f;
}

/* FUN_8c032a72's tail -- or, with API[144]'s arguments pending,
 * FUN_8c032cbc: the eye and rotation start where the previous camera
 * left them (unless b / d are 1.0), and the limiter's rate becomes
 * a * |lim - goal|, the smoothing b; c / d the same for the rotation. */
/* (1747) 0x8c0350c8..0x8c03522e: on the line gun -> Jack's hip, 1.1 d + 300
 * from the gun, 100 - (3000 - d) / 15 above it, cut where the _cam layer
 * blocks the line from the gun; it looks at the gun, d / 3 lower. */
static float g_boss_gun[3];
static int   g_boss_mode;             /* (1939) G_8c2055e0 */
static const GameObject *g_boss_obj;  /* record +0xac when it moves, else NULL = g_boss_gun */
void camera_script_boss(const float gun[3])
{
    g_boss_mode = 0; g_boss_obj = NULL;
    CsCamera *k = &g_cs[0];
    memset(k, 0, sizeof(*k));
    k->used = 1; k->type = 1; k->flags = 0x1001;
    k->scale[0] = k->scale[1] = k->scale[2] = 1.0f;
    k->fov_h = 80.0f * 3.14159265f / 180.0f;   /* the level script's API[137](0, 80); nothing writes slot 0 after it */
    memcpy(g_boss_gun, gun, sizeof(g_boss_gun));
    if (g_prev_active == 0) g_prev_active = -1;
}
/* (1939) The same handler's two other modes, slot 0 again, on an object:
 *   2  ADAM2 -- FUN_8c06176c, every frame while he is in play (0x8c0617b4):
 *      as mode 0, but it looks 200 - d / 3 over his origin
 *   1  Jack lifts Adam's gun -- FUN_8c01afb0 (0x8c01b094): the eye 150 over
 *      Jack's hip less 1.2 times what the target stands higher; it looks
 *      100 - d / 3 over the target; no wall test
 * The port left slot 0 to the fallback camera.  HH_BOSSCAM_OLD=1 = alt. */
static void boss_forget(void) { g_boss_obj = NULL; g_boss_mode = 0; }
void camera_script_boss_track(int mode, const GameObject *o)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BOSSCAM_OLD"); old = e && e[0] == '1'; }
    if (old || !o || (g_boss_obj == o && g_boss_mode == mode && (g_cs[0].flags & 0x1000))) return;
    float fov = g_cs[0].used ? g_cs[0].fov_h : engine_fov_h();
    float at[3] = { o->pos[0], o->pos[1], o->pos[2] };
    camera_script_boss(at);
    g_cs[0].fov_h = fov;
    g_boss_mode = mode; g_boss_obj = o;
    fprintf(stderr, "[camscript] boss camera mode %d on '%s' (FUN_8c03550c)\n", mode, o->name);
}
static void boss_step(CsCamera *k, const float hero_pos[3])
{
    if (g_boss_obj) {
        g_boss_gun[0] = g_boss_obj->pos[0]; g_boss_gun[2] = g_boss_obj->pos[2];
        g_boss_gun[1] = g_boss_obj->pos[1] + obj_hip_height(g_boss_obj);       /* the DC origin */
    }
    g_rate_pos = 25.0f; g_smooth_pos = 0.15f; g_rate_rot = 0.15f; g_smooth_rot = 0.15f;
    float dx = hero_pos[0] - g_boss_gun[0], dz = hero_pos[2] - g_boss_gun[2];
    float d = sqrtf(dx * dx + dz * dz);
    float f = d > 0.0f ? (300.0f + 1.1f * d) / d : 0.0f;
    k->goal[0] = g_boss_gun[0] + dx * f;
    k->goal[1] = g_boss_gun[1] + 100.0f - (3000.0f - d) * 200.0f / 3000.0f;
    k->goal[2] = g_boss_gun[2] + dz * f;
    ActHit hit;
    if (g_boss_mode == 1) {
        const GameObject *h = objman_get(objman_get_global(), asb_get_player_slot());
        float hy = h ? h->pos[1] + hero_hip_height() : hero_pos[1];
        k->goal[1] = hy - (g_boss_gun[1] - hy) * 1.2f + 150.0f;               /* 0x8c0352f8 */
    }
    else if (cs_cam_q(g_boss_gun, k->goal, 2, &hit)) memcpy(k->goal, hit.point, sizeof(k->goal));
    k->fixed_pt[0] = g_boss_gun[0];
    k->fixed_pt[1] = g_boss_gun[1] - d / 3.0f + (g_boss_mode == 2 ? 200.0f : g_boss_mode == 1 ? 100.0f : 0.0f); k->fixed_pt[2] = g_boss_gun[2];
}

static void activate(CsCamera *k, const float hero_pos[3])
{
    if (k->flags & 0x1000) boss_step(k, hero_pos);
    if (k->flags & 0x20) rail_step(k, hero_pos);   /* the handler runs once on activation too */
    if (k->flags & 0x40) pivot_step(k, hero_pos);
    if (k->flags & 0x400) band_step(k, hero_pos);
    if (k->flags & 0x200) mode12_step(k, hero_pos);
    if (k->flags & 0x100) mode11_step(k, hero_pos);
    if (k->flags & 0x080) mode10_step(k, hero_pos);
    int glide = g_blend_pending;
    g_blend_pending = 0;
    if (!glide) hero_cut_begin();                      /* (1838) FUN_8c032a72 -> FUN_8c102d50 */
    if (!(k->flags & 0x4)) {
        if (glide && g_blend[1] != 1.0f && g_prev_eye_valid) {
            memcpy(k->eye, g_prev_eye, sizeof(k->eye)); memcpy(k->lim, g_prev_eye, sizeof(k->lim));
        } else {
            memcpy(k->eye, k->goal, sizeof(k->eye)); memcpy(k->lim, k->goal, sizeof(k->lim));
        }
    }
    if (k->flags & 0x1) look_at(k, hero_pos);
    if (!(glide && g_blend[3] != 1.0f && (k->flags & 0x4) == 0 && g_prev_eye_valid)) {
        memcpy(k->rot, k->goal_rot, sizeof(k->rot));
        memcpy(k->lim_rot, k->goal_rot, sizeof(k->lim_rot));
    } else {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_CAM_GLIDE_ROT_OLD"); old = (e && e[0] == '1'); }
        if (!old && g_prev_rot_valid) {
            memcpy(k->rot, g_prev_rot, sizeof(k->rot));
            memcpy(k->lim_rot, g_prev_rot, sizeof(k->lim_rot));
        }
    }
    if (glide) {
        float d[3] = { k->goal[0] - k->lim[0], k->goal[1] - k->lim[1], k->goal[2] - k->lim[2] };
        g_rate_pos   = g_blend[0] * sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        g_smooth_pos = g_blend[1];
        g_rate_rot   = g_blend[2];
        g_smooth_rot = g_blend[3];
    } else {
        g_rate_pos = CS_RATE; g_smooth_pos = CS_SMOOTH; g_rate_rot = CS_ROT_RATE; g_smooth_rot = CS_SMOOTH;
    }
}

static int band_enabled(void)
{
    static int v = -1;
    /* (710) on by default -- 65 of the 107 scene-registry spawns arrive on
     * slot 8, it is the DC's on-foot follow camera; HH_CAM8=0 opts out */
    if (v < 0) { const char *e = getenv("HH_CAM8"); v = (e && e[0] == '0') ? 0 : 1; }
    return v;
}

static int g_aim_on; static float g_aim[3];       /* (1746) */
void camera_script_aim(int on, float pitch, float yaw, float fov_h)
{
    g_aim_on = on; g_aim[0] = pitch; g_aim[1] = yaw; g_aim[2] = fov_h;
}

int camera_script_frame(float dt, const float hero_pos[3],
                        float out_eye[3], float out_rot[3], float *out_fov_h)
{
    /* slot 8 is the engine's own; give it a record once so the common
     * frame below can drive it (type 13, flags 0x401) */
    if (band_enabled() && !g_cs[8].used) {
        CsCamera *k = &g_cs[8];
        memset(k, 0, sizeof(*k));
        k->used = 1; k->type = 13; k->flags = 0x401;
        k->scale[0] = k->scale[1] = k->scale[2] = 1.0f;
        k->attach = 1; k->attach_h = 70.0f;
        k->fov_h = engine_fov_h();
    }
    /* (788) and slot 4: type 10, flags 0x080 (FUN_8c0326fc(10, 4)) */
    if (!g_cs[4].used) {
        CsCamera *k = &g_cs[4];
        memset(k, 0, sizeof(*k));
        k->used = 1; k->type = 10; k->flags = 0x080;
        k->scale[0] = k->scale[1] = k->scale[2] = 1.0f;
        k->fov_h = engine_fov_h();
    }
    /* (786) and slot 6: type 11, flags 0x100 (FUN_8c0326fc(0xb, 6)) */
    if (!g_cs[6].used) {
        CsCamera *k = &g_cs[6];
        memset(k, 0, sizeof(*k));
        k->used = 1; k->type = 11; k->flags = 0x100;
        k->scale[0] = k->scale[1] = k->scale[2] = 1.0f;
        k->fov_h = engine_fov_h();
    }
    /* (785) slot 7 likewise: type 12, flags 0x200 (FUN_8c032584 ->
     * FUN_8c0326fc(0xc, 7)), unless a CAMS record took the slot */
    if (!g_cs[7].used) {
        CsCamera *k = &g_cs[7];
        memset(k, 0, sizeof(*k));
        k->used = 1; k->type = 12; k->flags = 0x200;
        k->scale[0] = k->scale[1] = k->scale[2] = 1.0f;
        k->fov_h = (float)g_m12[4] * 3.14159265f / 180.0f;
    }
    /* HH_CAMSCRIPT_FORCE="<frame>:<slot>" -- select a CAMS slot from the
     * outside, for a look at a camera no zone of the test run reaches */
    {
        static const char *e = NULL; static int parsed = 0, fr = 0, done = 0;
        if (!parsed) { parsed = 1; e = getenv("HH_CAMSCRIPT_FORCE"); }
        fr++;
        int f, sl;
        if (e && !done && sscanf(e, "%d:%d", &f, &sl) == 2 && fr >= f) {
            done = 1;
            camera_slot_set_active(sl);
            fprintf(stderr, "[camscript] test: slot %d selected at frame %d\n", sl, fr);
        }
    }
    /* HH_LAYER_PROBE=<frame>: how far do the _col and the _cam layer sit
     * from the hero, in eight directions at waist height -- for the
     * question whether a _cam wall can lie INSIDE the hero */
    {
        static int fr2 = 0, want = -2;
        if (want == -2) { const char *e = getenv("HH_LAYER_PROBE"); want = e ? atoi(e) : -1; }
        if (want >= 0 && ++fr2 == want) {
            for (int i = 0; i < 8; i++) {
                float ang = (float)i * 3.14159265f / 4.0f;
                float a[3] = { hero_pos[0], hero_pos[1] + 100.0f, hero_pos[2] };
                float b[3] = { a[0] + sinf(ang) * 2000.0f, a[1], a[2] + cosf(ang) * 2000.0f };
                ActHit hc, hk;
                int c = asb_collision_query_segment(a, b, &hc), k = asb_camera_query_segment(a, b, &hk);
                fprintf(stderr, "[camscript] layer probe %3.0f deg: _col %s  _cam %s\n", ang * 180.0f / 3.14159265f,
                        c ? ({ static char s1[32]; snprintf(s1, 32, "%6.0f", hc.t * 2000.0f); s1; }) : "  none",
                        k ? ({ static char s2[32]; snprintf(s2, 32, "%6.0f", hk.t * 2000.0f); s2; }) : "  none");
            }
        }
    }
    /* HH_FLOOR_PROBE="<x>:<z>": every _col polygon a vertical through that
     * XZ crosses (+5000..-5000), once, at frame 300 */
    {
        static int fr3 = 0, done = 0;
        const char *e = getenv("HH_FLOOR_PROBE");
        float px, pz;
        if (e && !done && ++fr3 == 300 && sscanf(e, "%f:%f", &px, &pz) == 2) {
            done = 1;
            float a[3] = { px, 5000.0f, pz }, b[3] = { px, -5000.0f, pz };
            for (int i = 0; i < 16; i++) {
                ActHit h;
                if (!asb_collision_query_segment(a, b, &h)) break;
                fprintf(stderr, "[camscript] floor probe (%.0f, %.0f): _col hit y %.0f normal (%.2f, %.2f, %.2f) poly %d\n",
                        px, pz, h.point[1], h.normal[0], h.normal[1], h.normal[2], h.poly_index);
                a[1] = h.point[1] - 1.0f;
            }
            {   /* (789) the same vertical through _dec, every mask */
                extern int asb_dec_query_segment_masked(const float a[3], const float b[3], unsigned m, ActHit *o);
                float c[3] = { px, 5000.0f, pz }, d[3] = { px, -5000.0f, pz };
                for (int i = 0; i < 16; i++) {
                    ActHit h;
                    if (!asb_dec_query_segment_masked(c, d, 0xffffffffu, &h)) break;
                    fprintf(stderr, "[camscript] floor probe (%.0f, %.0f): _dec hit y %.0f mask 0x%04x normal (%.2f, %.2f, %.2f)\n",
                            px, pz, h.point[1], h.surface_mask, h.normal[0], h.normal[1], h.normal[2]);
                    c[1] = h.point[1] - 1.0f;
                }
            }
            fprintf(stderr, "[camscript] floor probe (%.0f, %.0f): hero at (%.0f, %.0f, %.0f)\n", px, pz, hero_pos[0], hero_pos[1], hero_pos[2]);
        }
    }
    int slot = effective_slot(camera_slot_get_active(), hero_pos);
    if (slot < 0 || slot >= CS_SLOTS || !g_cs[slot].used) { g_prev_active = slot; g_blend_pending = 0; return 0; }
    CsCamera *k = &g_cs[slot];
    float G = dt * 30.0f;                        /* DAT_8c147b44: frames of the 30-Hz clock */
    g_cam_dt30 = G;
    if (slot != g_prev_active) {
        activate(k, hero_pos);
        g_prev_active = slot;
        fprintf(stderr, "[camscript] slot %d (type %d, flags 0x%03x) active: eye (%.0f, %.0f, %.0f) rot (%.2f, %.2f) fov %.0f deg%s\n",
                slot, k->type, k->flags, k->eye[0], k->eye[1], k->eye[2], k->rot[0], k->rot[1],
                k->fov_h * 180.0f / 3.14159265f, k->attach ? ", looking at the hero" : "");
    }
    if (k->flags & 0x1000) boss_step(k, hero_pos);      /* (1747) */
    if (k->flags & 0x20) rail_step(k, hero_pos);
    if (k->flags & 0x40) pivot_step(k, hero_pos);
    if (k->flags & 0x400) band_step(k, hero_pos);
    if (k->flags & 0x200) mode12_step(k, hero_pos);
    if (k->flags & 0x100) mode11_step(k, hero_pos);
    if (k->flags & 0x080) mode10_step(k, hero_pos);
    /* (2017) 0x8c03498c..0x8c0349a0: under a swing the target camera steps with
     * the rates 100000 / 1.0, so it stands ON its goal and looks from there.
     * With its usual rates, and the swing's own eye written over it below, the
     * look yaw flipped between two answers every picture near a wall.
     * HH_SWING_TARGET_OLD=1 = alt. */
    static int sto = -1;
    if (sto < 0) { const char *e = getenv("HH_SWING_TARGET_OLD"); sto = e && e[0] == '1'; }
    const int snap = !sto && s_sw_on && slot == s_sw_slot;
    if (snap && !(k->flags & 0x4)) { memcpy(k->eye, k->goal, sizeof(k->eye)); memcpy(k->lim, k->goal, sizeof(k->lim)); }
    else if (!(k->flags & 0x4))
        for (int i = 0; i < 3; i++) approach(&k->eye[i], &k->lim[i], k->goal[i], g_rate_pos, g_smooth_pos, G, 0);
    if (k->flags & 0x1) look_at(k, hero_pos);
    if (g_aim_on) { k->goal_rot[0] = g_aim[0]; k->goal_rot[1] = g_aim[1]; }
    if (snap && !(k->flags & 0x4)) { memcpy(k->rot, k->goal_rot, sizeof(k->rot)); memcpy(k->lim_rot, k->goal_rot, sizeof(k->lim_rot)); }
    else if (!(k->flags & 0x4))
        for (int i = 0; i < 3; i++) approach(&k->rot[i], &k->lim_rot[i], k->goal_rot[i], g_rate_rot, g_smooth_rot, G, 1);
    static int camcol = -1;                    /* HH_CAMCOL=0: the common pass off, for a look at what a camera was placed to see */
    if (camcol < 0) { const char *e = getenv("HH_CAMCOL"); camcol = (e && e[0] == '0') ? 0 : 1; }
    /* (1139) FUN_8c037xxx 0x8c0371f6..0x8c03733c: `tst #128` / `bf` -- the
     * mode-1 query from the hero (0x8c2e1a70) + 100 to the eye runs only
     * WITH flag 0x80 (type 10, the race camera); without it, flag 0x800
     * (type 14) runs a mode-2 query of its own (0x8c03735a..0x8c0373d8, built
     * for the swing in cam_swing_apply(), (1492)) and every other camera none.  The port had the test the wrong
     * way round: all CAMS types but 10 and 14 were pulled in -- the band
     * camera (type 13, slot 8) of S37_39_MALL_STAIRS crept into the hero
     * and showed black, (1138).  HH_CAMCOL_DC=0 = alt. */
    static int dc_cond = -1;
    if (dc_cond < 0) { const char *e = getenv("HH_CAMCOL_DC"); dc_cond = !(e && e[0] == '0'); }
    int common = dc_cond ? (k->flags & 0x80) != 0 : (!(k->flags & 0x80) && !(k->flags & 0x800));
    /* (1488) during the swing the DC's active camera is slot 3 (mode 14),
     * so the target slot's own common pass does not run */
    if (s_sw_on && slot == s_sw_slot) common = 0;
    if (camcol && common) {
        float a[3] = { hero_pos[0], hero_pos[1] + cs_ref_y() + CS_HERO_Y, hero_pos[2] };
        ActHit hit;
        /* (1901) every hit counts, as in the ROM (0x8c0372ae..0x8c0372ee); the
         * old exemption of the first 5 % came from the gate cameras of (708),
         * which no longer pass here -- 0 of 3900 aim-camera queries met it. */
        if (cs_cam_q(a, k->eye, 1, &hit)) {
            static int said = 0;
            if (said < 6) { said++;
                fprintf(stderr, "[camscript] slot %d: the _cam layer between hero (%.0f, %.0f, %.0f) and the eye (%.0f, %.0f, %.0f): hit t %.2f at (%.0f, %.0f, %.0f) n (%.2f, %.2f, %.2f), poly %d\n",
                        slot, a[0], a[1], a[2], k->eye[0], k->eye[1], k->eye[2], hit.t, hit.point[0], hit.point[1], hit.point[2], hit.normal[0], hit.normal[1], hit.normal[2], hit.poly_index); }
            memcpy(k->goal, hit.point, sizeof(k->goal));
            memcpy(k->lim,  hit.point, sizeof(k->lim));
            memcpy(k->eye,  hit.point, sizeof(k->eye));
        }
    }
    memcpy(out_eye, k->eye, sizeof(float) * 3);
    memcpy(out_rot, k->rot, sizeof(float) * 3);
    if (s_sw_on && slot == s_sw_slot) { cam_swing_apply(hero_pos, k->goal, k->goal_rot, out_eye, out_rot); if (s_sw_on) { memcpy(k->eye, out_eye, sizeof(k->eye)); memcpy(k->lim, out_eye, sizeof(k->lim)); memcpy(k->rot, out_rot, sizeof(k->rot)); memcpy(k->lim_rot, out_rot, sizeof(k->lim_rot)); } }   /* (1487) */
    camera_script_note_eye(k->eye);
    memcpy(g_prev_rot, k->rot, sizeof(g_prev_rot)); g_prev_rot_valid = 1;   /* (1328) */
    *out_fov_h = g_aim_on ? g_aim[2] : k->fov_h;
    static int trace = -1, n = 0;
    if (trace < 0) trace = getenv("HH_CAMSCRIPT_TRACE") ? 1 : 0;
    static int every = -1; if (every < 0) { const char *e = getenv("HH_CAMSCRIPT_EVERY"); every = e ? atoi(e) : 60; if (every < 1) every = 1; }
    if (trace && (++n % every) == 0)
        fprintf(stderr, "[camscript] slot %d eye (%.1f, %.1f, %.1f) rot (%.4f, %.4f) goal_rot (%.2f, %.2f) lim_rot (%.2f, %.2f) hero (%.0f, %.0f, %.0f) locks %d/%d scale %.2f/%.2f\n",
                slot, k->eye[0], k->eye[1], k->eye[2], k->rot[0], k->rot[1], k->goal_rot[0], k->goal_rot[1], k->lim_rot[0], k->lim_rot[1],
                hero_pos[0], hero_pos[1], hero_pos[2], k->lock_pitch, k->lock_yaw, k->scale[0], k->scale[1]);
    return 1;
}

/* (1311) see camera_script.h */
static float s_view_axis[3];
static int   s_view_axis_ok;

static float s_view_eye[3], s_view_up[3] = { 0, 1, 0 };

void camera_view_axis_set(const float eye[3], const float target[3])
{
    for (int i = 0; i < 3; i++) s_view_eye[i] = eye[i];
    float d[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
    float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(l > 0.0001f)) return;
    for (int i = 0; i < 3; i++) s_view_axis[i] = d[i] / l;
    s_view_axis_ok = 1;
}

int camera_view_axis(float out[3])
{
    if (!s_view_axis_ok) return 0;
    for (int i = 0; i < 3; i++) out[i] = s_view_axis[i];
    return 1;
}

void camera_view_up_set(const float up[3])
{
    float d = up[0] * s_view_axis[0] + up[1] * s_view_axis[1] + up[2] * s_view_axis[2];
    float u[3] = { up[0] - d * s_view_axis[0], up[1] - d * s_view_axis[1], up[2] - d * s_view_axis[2] };
    float l = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!(l > 1e-4f)) return;
    for (int i = 0; i < 3; i++) s_view_up[i] = u[i] / l;
}

int camera_view_eye_up(float eye[3], float up[3])
{
    if (!s_view_axis_ok) return 0;
    for (int i = 0; i < 3; i++) { eye[i] = s_view_eye[i]; up[i] = s_view_up[i]; }
    return 1;
}
