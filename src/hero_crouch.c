/* Jack crouches.  See hero_crouch.h. */

#include "hero_crouch.h"

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "object.h"
#include "hero_roll.h"
#include "hero_aim_pose.h"
#include "footsteps.h"
#include "video_mode.h"

#define CROUCH_CLIP "CROUCH"          /* JACK.AAD 24 */

static int   s_crouched;              /* ctx+0x1fc */
static int   s_busy;                  /* state 1 */
static float s_frame;                 /* ctx+0x18c */
static float s_head = 80.0f;          /* ctx+0x60 - feet */
static float s_acc;                   /* ticks owed */

/* (1962) one step a game tick: 30 a second at 60 Hz, 25 at 50 Hz.
 * HH_CROUCH_TICKS30=1 = alt. */
static float tick_rate(void)
{
    static int t30 = -1;
    if (t30 < 0) { const char *e = getenv("HH_CROUCH_TICKS30"); t30 = e && e[0] == '1'; }
    return t30 ? 30.0f : (float)video_tick_rate();
}

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_CROUCH"); on = !(e && e[0] == '0'); }
    return on;
}

static int find_clip(const GameObject *o, const char *name)
{
    if (!o || !o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

int   hero_crouch_active(void)      { return s_crouched; }
int   hero_crouch_busy(void)        { return s_busy; }
void  hero_crouch_set(int c)        { s_crouched = c ? 1 : 0; s_busy = 0; }
float hero_crouch_head_height(void) { return s_head; }
void  hero_crouch_reset(void)       { hero_crouch_hold(0); s_crouched = 0; s_busy = 0; s_frame = 0.0f; s_head = 80.0f; s_acc = 0.0f; }

static void show(GameObject *jack, int clip)
{
    const AoaClip *c = &jack->anim->clips[clip];
    jack->anim_time = (c->fps > 0) ? s_frame / (float)c->fps : 0.0f;
}

static int s_hold;
static int s_neutral = 1;                            /* ctx+0x210 */
/* (1871) 0x8c107e78: the roll's end asks for a released stick again */
void hero_crouch_need_neutral(void) { s_neutral = 0; }
void hero_crouch_hold(int on) { s_hold = on; }

int hero_crouch_key(int held, float mag, float side, float aim, float wall, int wall_side, int peek, float dt)
{
    static int old = -1, prev = 0, up = 0;
    static float left = 2.0f;                            /* ctx+0x21c */
    if (old < 0) { const char *e = getenv("HH_CROUCH_RISE_OLD"); old = e && e[0] == '1'; }
    {   /* HH_CROUCH_TEST="<from>:<to>" -- hold the crouch for that frame window */
        static int from = -2, to = 0, fr = 0;
        if (from == -2) { const char *e = getenv("HH_CROUCH_TEST"); from = -1; if (e) sscanf(e, "%d:%d", &from, &to); }
        fr++;
        if (from >= 0 && fr >= from && fr < to) held = 1;
    }
    if (s_hold) return 1;
    if (old) return held;
    if (!held) { s_neutral = 1; prev = 0; left = 2.0f; up = 0; return 0; }
    if (!prev) s_neutral = 0;
    prev = 1;
    if (mag < 0.1f) s_neutral = 1;
    int push = mag >= 0.95f && s_neutral && !peek && (wall != 0.0f || aim > 0.5f);
    if (push && wall_side > 0) push = side < -0.95f;
    else if (push && wall_side < 0) push = side > 0.95f;
    if (push && wall_side) left = 0.0f;                  /* 0x8c103ca4: at the wall's end at once */
    if (!push) { left = 2.0f; }
    else if (left > 0.0f) left -= dt * tick_rate();
    int now = push && left <= 0.0f;
    if (now != up) { up = now; fprintf(stderr, "[crouch] Stick %s\n", up ? "voll: aufstehen trotz gehaltener Taste" : "zurueck: wieder in die Hocke"); }
    return !now;
}

int hero_crouch_tick(GameObject *jack, int held, float dt)
{
    if (!enabled() || !jack || !jack->anim) return 0;
    int clip = find_clip(jack, CROUCH_CLIP);
    if (clip < 0) return 0;
    int last = jack->anim->clips[clip].frame_count - 1;

    s_acc += dt * tick_rate();
    int ticks = (int)s_acc;
    s_acc -= (float)ticks;

    for (int t = 0; t < ticks; t++) {
        /* FUN_8c0ff998: the head point, 0.3 of the way each tick */
        float want = (s_crouched || hero_roll_active()) ? 30.0f : 80.0f;   /* (1007) state 3 too */
        int hip_follow = 0;
        {   /* (1801) 0x8c0ffa84..0x8c0ffaca: while falling (ctx+0xc4) or in
             * CLIMB_OBSTACLE (ctx+0x194 == 48 with the action weight +0x188
             * != 0) ctx+0x60 runs after the HIP ctx+0x50 itself, in world
             * height, 0.3 a tick -- so it lags behind a fall and rises with
             * the climb.  Port: feet + 97.6 (1705), tracked absolutely while
             * the state lasts.  HH_CAM_HEAD_HIP_OLD=1 = always feet + 80/30. */
            static int old = -1;
            if (old < 0) { const char *e = getenv("HH_CAM_HEAD_HIP_OLD"); old = (e && e[0] == '1'); }
            static int in_state = 0; static float abs_y = 0.0f;
            int climb = jack->anim && jack->anim_clip >= 0 && jack->anim_clip < jack->anim->clip_count &&
                        strcasecmp(jack->anim->clips[jack->anim_clip].name, "CLIMB_OBSTACLE") == 0;
            if (!old && (jack->phys_falling || climb)) {
                if (!in_state) { in_state = 1; abs_y = jack->pos[1] + s_head;
                    if (getenv("HH_CAM_HEAD_TRACE")) fprintf(stderr, "[crouch] Blickbezug folgt der Huefte (%s)\n", climb ? "Klettern" : "Fall"); }
                abs_y += 0.3f * ((jack->pos[1] + 97.6f) - abs_y);
                s_head = abs_y - jack->pos[1];
                if (getenv("HH_CAM_HEAD_TRACE"))
                    fprintf(stderr, "[crouch] Bezug %.1f ueber den Fuessen (Fuesse %.1f)\n", s_head, jack->pos[1]);
                hip_follow = 1;
            } else in_state = 0;
        }
        if (!hip_follow) s_head += 0.3f * (want - s_head);

        if (!s_busy) {
            if (hero_roll_active()) continue;          /* (1007) state 3 owns him */
            if (hero_action_slot_taken()) continue;    /* (1878) 0x8c1053c8 / 0x8c10548c: ctx+0x188 == 0 */
            if (held && !s_crouched) {                 /* 0x8c1053a8 */
                s_busy = 1; s_frame = 0.0f;
                obj_blend_to_clip(jack, clip);
                jack->anim_frozen = 1;
                hero_rustle(jack, 0, 0.2f);            /* (1769) 0x8c10541c */
                { static int fr0; (void)fr0; } fprintf(stderr, "[crouch] runter (Clip %d, %d Bilder)\n", clip, last + 1);
            } else if (!held && s_crouched) {          /* 0x8c10546c */
                s_busy = 1; s_frame = (float)last;     /* ctx+0x1fc stays set until 0x8c107818 */
                obj_blend_to_clip(jack, clip);
                jack->anim_frozen = 1;
                hero_rustle(jack, 1, 0.3f);            /* (1769) 0x8c1054e4 */
                fprintf(stderr, "[crouch] hoch\n");
            }
            continue;
        }
        if (held) {                                    /* 0x8c1076b0: FUN_8c100b8c, frame + 1 a tick */
            s_frame += 1.0f;
            if (s_frame >= (float)(last - 1)) {        /* count - 2 */
                s_busy = 0; s_crouched = 1;
                jack->anim_frozen = 0;
                fprintf(stderr, "[crouch] in der Hocke\n");
            }
        } else {                                       /* 0x8c107798: one frame back a tick */
            s_frame -= 1.0f;
            if (s_frame <= 1.0f) {
                s_busy = 0; s_crouched = 0;
                jack->anim_frozen = 0;
                fprintf(stderr, "[crouch] steht\n");
            }
        }
    }
    if (s_busy) show(jack, clip);
    return s_busy;
}

float hero_hip_height(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HERO_HIP_OLD"); old = (e && e[0] == '1'); }
    return old ? 0.0f : hero_crouch_active() ? 40.6f : 97.6f;
}
