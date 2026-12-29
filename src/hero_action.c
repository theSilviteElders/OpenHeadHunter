/* hero_action.c -- see hero_action.h; the numbers are todo.md (1041)'s. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "footsteps.h"
#include "hero_action.h"
#include "hero_input.h"
#include "asw_loader.h"
#include "hero_hit.h"
#include "hero_roll.h"
#include "hero_crouch.h"
#include "hero_grenade.h"
#include "hero_mine.h"
#include "hero_aim_pose.h"
#include "object.h"
#include "screen_fade.h"
#include "video_mode.h"

static struct {
    int   active;
    int   mode;          /* ctx+0x2f8 */
    int   clip;          /* ctx+0x194, a JACK.AAD number */
    const char *clip_name;
    int   report;        /* ctx+0x2fc: the report frame */
    int   approach;      /* ctx+0x300: approach frames left */
    int   follow;        /* ctx+0x304: frames of the 0.1 glide in the clip */
    int   fade_from;     /* ctx+0x374 */
    int   duration;      /* ctx+0x378 -- every start writes it (0x8c10b128) */
    int   no_coll;       /* Held+0x1e3 == 0 */
    int   has_b;         /* ctx+0x308 */
    float pos_b[3];      /* ctx+0x30c */
    float target[2];     /* ctx+0x360/+0x364 */
    float yaw;           /* ctx+0x368 */
    int   obj;           /* ctx+0x35c */
    void *script;        /* ctx+0x36c */
    int   reported;
    int   last_frame;
    int   clip_started;
} g;

static void (*g_done_cb)(void *script, int obj);

void hero_action_set_done_cb(void (*cb)(void *script, int obj)) { g_done_cb = cb; }
int  hero_action_active(void) { return g.active; }
int  hero_action_no_collision(void) { return g.active && g.no_coll; }
void hero_action_reset(void) { int d = g.duration; memset(&g, 0, sizeof g); g.duration = d; }

int hero_action_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_ACTION"); on = !(e && e[0] == '0'); }
    return on;
}

static int trace(void)
{
    static int t = -1;
    if (t < 0) t = getenv("HH_HERO_ACTION_TRACE") ? 1 : 0;
    return t;
}

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

static int clip_index(const GameObject *o, const char *name)
{
    if (!o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

static int clip_frames(const GameObject *o)
{
    if (!o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0;
    return o->anim->clips[o->anim_clip].frame_count;
}

static int clip_frame(const GameObject *o)
{
    if (!o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return 0;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    return (int)(o->anim_time * (float)c->fps);
}

static int s_gate;
int hero_action_refused(void) { return s_gate; }

int hero_action_start(GameObject *hero, const float pos_a[3], const float *pos_b,
                      int obj, float angle_deg, void *script, int scheme, int mode, int duration)
{
    (void)scheme;
    s_gate = 0;
    if (!hero || !hero_action_enabled()) return 0;
    /* 0x8c10b03e..0x8c10b084: the gates, in the ROM's order: ctx+0x128 a parked
     * shot, +0xc4 falling, +0x2d4 the light hit sequence, +0x188 a body action,
     * +0xfc the gun raised.  (1929) all but the last were missing: a door could be
     * opened out of the stumble.  +0x37c (the quick turn into the cover) is not
     * asked here.  HH_ACTION_GATES_OLD=1 = alt. */
    const char *why = NULL;
    static int gates_old = -1;
    if (gates_old < 0) { const char *e = getenv("HH_ACTION_GATES_OLD"); gates_old = e && e[0] == '1'; }
    int pa, pb; float pw, pe;
    if (g.active) why = "eine Aktion laeuft schon";
    else if (!gates_old && hero_aim_pose_pending()) why = "Schuss vorgemerkt (ctx+0x128)";
    else if (!gates_old && hero->phys_falling) why = "faellt (ctx+0xc4)";
    else if (!gates_old && hero_hit_pose_state(&pa, &pb, &pw, &pe)) why = "leichter Treffer laeuft (ctx+0x2d4)";
    else if (!gates_old && (hero_hit_owns(hero) || hero_roll_active() || hero_crouch_busy() || hero_grenade_busy() || hero_mine_busy()))
        why = "Koerperaktion laeuft (ctx+0x188)";
    else if (hero_run_factor() != 0.0f) why = "Waffe gehoben (ctx+0xfc)";
    float th;
    if (!why) {
        if (angle_deg == HERO_ANGLE_ANY) {
            /* 0x8c10b100: FUN_8c098d44 -- he faces the target */
            th = obj_yaw_for_direction(pos_a[0] - hero->pos[0], pos_a[2] - hero->pos[2]);
        } else {
            th = angle_deg * 0.017453292f;
            /* 0x8c10b0d6: no more than 45 degrees off his own facing */
            if (fabsf(wrap_pi(th - hero->rot[1])) > 0.7853982f) why = "mehr als 45 Grad abgewandt";
        }
    }
    s_gate = why != NULL && !gates_old;
    if (why) {
        fprintf(stderr, "[hero_action] Modus %d abgelehnt: %s (Gier %.0f, Winkel %.0f)\n",
                mode, why, hero->rot[1] * 57.29578f, angle_deg);
        return 0;
    }

    /* (1960) 0x8c10b128 stores the caller's duration BEFORE the mode switch: a door
     * opens behind a fade too.  (1042) had read the stores of modes 0 and 5 only.
     * HH_DOOR_FADE_OLD=1 = alt. */
    static int df_old = -1;
    if (df_old < 0) { const char *e = getenv("HH_DOOR_FADE_OLD"); df_old = e && e[0] == '1'; }
    if (!df_old) g.duration = duration;
    float a = 0.0f, b = 0.0f;   /* 0x8c0a7f8c(vec, a, b): across, distance */
    g.approach = 0; g.follow = 0; g.no_coll = 0;
    switch (mode) {
    case 0:   /* 0x8c10b1a4 */
        g.clip = 51; a = 4.661f; b = 79.114f;
        g.duration = duration;
        g.report = video_ticks(29.0f) + g.duration; g.follow = 20;
        break;
    case 1: { /* 0x8c10b258: the hand height picks the clip */
        float dy = pos_a[1] - hero->pos[1];
        float best = dy - 103.189f;
        g.clip = 50; a = 4.754f; b = 74.426f;
        if (fabsf(best) > dy - 18.33f) { best = dy - 18.33f; g.clip = 51; a = 4.661f; b = 69.114f; }
        if (fabsf(best) > dy + 99.0f)  { g.clip = 52; a = 4.7f; b = 72.0f; }
        g.report = g.follow = video_ticks(11.0f);            /* 0x8c10b312, 0x8c10b36e: both 11 * G */
        break;
    }
    case 2: case 3:   /* 0x8c10b39c, after FUN_8c10bf4c (the hero stopped) */
        g.clip = 53; a = 15.1f; b = 48.1f;
        g.report = -6;          /* clip frames - 6, set once the clip is known */
        g.no_coll = 1;
        break;
    case 4:   /* 0x8c10b440 */
        g.clip = 54; a = 4.661f; b = 69.114f;
        g.report = -6; g.no_coll = 1;
        break;
    case 5:   /* 0x8c10b4d4 */
        g.clip = 49; a = 0.0f; b = 42.14f;
        g.duration = duration;
        g.report = video_ticks(59.0f); g.approach = 10; g.no_coll = 1;
        hero_cloth(hero, 1);                                 /* (1976) 0x8c10b564 */
        break;
    default:
        return 0;
    }
    static const char *const k_names[] = { "CLIMB_LADDER", "PICK_HIGH", "PICK_MID", "PICK_LOW",
                                           "OPEN_DOOR_ONE", "OPEN_DOOR_WHEEL" };
    g.clip_name = k_names[g.clip - 49];
    if (clip_index(hero, g.clip_name) < 0) {
        fprintf(stderr, "[hero_action] Clip %s fehlt -- abgelehnt (Held '%s', %d Clips)\n", g.clip_name,
                hero->name, hero->anim ? hero->anim->clip_count : 0);
        return 0;
    }
    /* 0x8c10b5a4..0x8c10b62e: the approach point, b in front of the target
     * along the facing th, a across it */
    float s = sinf(th), c = cosf(th);
    g.target[0] = pos_a[0] + b * s + a * c;
    g.target[1] = pos_a[2] + b * c - a * s;
    g.yaw = th;
    g.fade_from = (g.report > 0 ? g.report : 0) - g.duration;
    g.has_b = pos_b != NULL;
    if (pos_b) memcpy(g.pos_b, pos_b, sizeof g.pos_b);
    g.mode = mode; g.obj = obj; g.script = script;
    g.reported = 0; g.last_frame = -1; g.clip_started = 0;
    g.active = 1;
    if (trace())
        fprintf(stderr, "[hero_action] Modus %d %s: Ziel (%.0f, %.0f, %.0f) -> Anfahrt (%.0f, %.0f) Gier %.0f, "
                "Meldung Bild %d, Dauer %d%s\n", mode, g.clip_name, pos_a[0], pos_a[1], pos_a[2],
                g.target[0], g.target[1], th * 57.29578f, g.report, g.duration,
                pos_b ? ", danach versetzt" : "");
    return 1;
}

static void glide(GameObject *hero, float k)
{
    hero->pos[0] += k * (g.target[0] - hero->pos[0]);
    hero->pos[2] += k * (g.target[1] - hero->pos[2]);
    hero->rot[1] += k * wrap_pi(g.yaw - hero->rot[1]);
}

static void report(GameObject *hero)
{
    /* 0x8c108b4c..0x8c108bc4 */
    g.reported = 1;
    if (trace()) fprintf(stderr, "[hero_action] Meldung: Ereignis 0x0f, Objekt %d\n", g.obj);
    if (g.has_b) {                                           /* FUN_8c0ff994 */
        hero->pos[0] = g.pos_b[0]; hero->pos[1] = g.pos_b[1]; hero->pos[2] = g.pos_b[2];
        hero->phys_last_safe_valid = 0;
        /* (1929) FUN_8c0ff994 -> FUN_8c10bf4c finds the floor at once ((1886)); pos_b
         * of API[248] has the height of the door's middle, and he dropped from there */
        float gy;
        if (!getenv("HH_ACTION_GATES_OLD") && asw_ground_probe(hero->pos[0], hero->pos[1], hero->pos[2], &gy, NULL)) hero->pos[1] = gy;
    }
    if (g.duration) screen_fade_start(0, g.duration, 0);     /* FUN_8c070114(0, 0, d) */
    if (g_done_cb && g.script) g_done_cb(g.script, g.obj);
}

int hero_action_tick(GameObject *hero, float dt)
{
    if (!g.active || !hero) return 0;
    float ticks = dt * 30.0f;                      /* the DC's 30-Hz hero frames */
    if (!g.clip_started) {
        if (g.approach > 0) {
            /* 0x8c108674..0x8c1086c0: glide 0.2 a frame, snap on the last */
            static float acc = 0.0f;
            acc += dt * video_step_rate();     /* (1988) ctx+0x300 counts raw ticks, 0x8c10867e */
            while (acc >= 1.0f && g.approach > 0) {
                acc -= 1.0f;
                if (--g.approach == 0) {
                    hero->pos[0] = g.target[0]; hero->pos[2] = g.target[1]; hero->rot[1] = g.yaw;
                } else glide(hero, 0.2f * 30.0f / video_step_rate());   /* 0x8c108738: 0.2 * dt */
            }
            if (g.approach > 0) return 1;
        }
        obj_blend_to_clip(hero, clip_index(hero, g.clip_name));
        hero->anim_once = 1;
        if (g.report < 0) g.report = clip_frames(hero) + g.report;   /* doors: frames - 6 */
        g.fade_from = g.report - g.duration;
        g.clip_started = 1;
    }
    int f = clip_frame(hero);
    /* 0x8c10881e: in the first +0x304 frames he goes on gliding at 0.1 */
    if (f < g.follow) glide(hero, 1.0f - powf(0.9f, ticks));
    {   /* HH_HERO_ACTION_SHOT=<datei>[:<bild>]: ein Bild bei diesem Clipbild (Vorgabe 12) */
        static int done = 0;
        const char *e = getenv("HH_HERO_ACTION_SHOT");
        if (e && !done) {
            char path[512]; int at = 12;
            snprintf(path, sizeof path, "%s", e);
            char *c = strrchr(path, ':');
            if (c && c[1] >= '0' && c[1] <= '9') { at = atoi(c + 1); *c = 0; }
            if (f >= at) { done = 1; void kmySaveScreenshot(const char *p); kmySaveScreenshot(path); }
        }
    }
    for (int k = g.last_frame + 1; k <= f; k++) {
        if (g.duration && k == g.fade_from)
            screen_fade_start(0, g.duration, 1);             /* FUN_8c070114(0, 1, d) */
        if (g.mode == 5) {                                   /* (1976) 0x8c108930..0x8c108a4e */
            if (k == video_ticks(15.0f) || k == video_ticks(45.0f)) hero_ladder_step(hero);
            if (k == video_ticks(24.0f) || k == video_ticks(54.0f)) hero_cloth(hero, 1);
        }
        if (!g.reported && k == g.report) report(hero);
    }
    g.last_frame = f;
    /* 0x8c108a5c: the end, five frames before the clip's -- not on a ladder */
    int n = clip_frames(hero);
    if (g.mode != 5 && n > 0 && f >= n - 5) {
        if (!g.reported) report(hero);   /* a report frame past the end: still answer */
        if (trace()) fprintf(stderr, "[hero_action] Ende bei Bild %d von %d, (%.0f, %.0f, %.0f)\n",
                             f, n, hero->pos[0], hero->pos[1], hero->pos[2]);
        hero->anim_once = 0;
        if (hero->anim && hero->anim->clip_count > 0) obj_blend_to_clip(hero, 0);   /* STAND */
        g.active = 0;
        return 0;
    }
    if (g.mode == 5 && !hero->anim_playing) {
        /* the ladder's own state (7) is not built: let him go at the top */
        if (!g.reported) report(hero);
        hero->anim_once = 0;
        g.active = 0;
        return 0;
    }
    return 1;
}
