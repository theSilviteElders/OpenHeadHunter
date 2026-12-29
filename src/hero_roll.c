/* Jack rolls.  See hero_roll.h. */

#include "hero_wall.h"
#include "hero_target.h"
#include "hero_input.h"
#include "hero_aim_pose.h"
#include "hero_roll.h"
#include "video_mode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "hero_crouch.h"
#include "object.h"
#include "footsteps.h"
#include "positional_audio.h"
#include "root_motion.h"
#include "asb_level.h"
#include "asb_vm.h"

void kmySaveScreenshot(const char *path);

/* HH_ROLL_SHOT=<prefix>: a picture as the roll starts and as it ends */
static void roll_shot(const char *tag)
{
    const char *e = getenv("HH_ROLL_SHOT");
    if (!e) return;
    char p[512]; snprintf(p, sizeof p, "%s_%s.ppm", e, tag);
    kmySaveScreenshot(p);
}

static int   s_busy, s_mirror, s_frame, s_cool, s_armed = 1, s_booked, s_clip = -1, s_kind;
static float s_acc;

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_ROLL"); on = !(e && e[0] == '0'); }
    return on;
}

static int find_clip(const GameObject *o, const char *name)
{
    if (!o || !o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

static float s_fade;                      /* (1953) ctx+0x188 after the roll */
static float s_fade_t;                    /* clip time of the frame that stands */

static int fade_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_ROLL_FADE_OLD"); v = e && e[0] == '1'; }
    return v;
}

static int fade_on(const GameObject *o)
{
    if (s_fade <= 0.0f || !o || !o->anim || s_clip < 0 || s_clip >= o->anim->clip_count) return 0;
    int ps = asb_get_player_slot();
    return ps >= 0 && objman_get(objman_get_global(), ps) == o;
}

void hero_roll_bone(const GameObject *o, int slot, float *qx, float *qy, float *qz, float *qw)
{
    float q[4], out[4], cur[4] = { *qx, *qy, *qz, *qw };
    if (slot < 0 || !fade_on(o) || !pose_clip_time(o, slot, o->anim->clips[s_clip].name, s_fade_t, q)) return;
    pose_slerp(out, cur, q, s_fade);
    *qx = out[0]; *qy = out[1]; *qz = out[2]; *qw = out[3];
}

/* FUN_8c07f286 lerps the way (+0x418) by the layer's weight like the pose */
float hero_roll_way(void)  { return s_busy || s_fade <= 0.0f ? 1.0f : 1.0f - s_fade; }

int hero_roll_keeps_gait(void) { return !fade_old() && (s_busy || s_fade > 0.0f); }

float hero_roll_hip(const GameObject *o, float h)
{
    if (!fade_on(o)) return h;
    const AoaClip *c = &o->anim->clips[s_clip];
    int f = (int)(s_fade_t * (float)c->fps + 0.5f);
    if (!c->height_track || c->frame_count < 1) return h;
    if (f >= c->frame_count) f = c->frame_count - 1;
    return h + s_fade * (c->height_track[f] - h);
}

int  hero_roll_active(void) { return s_busy; }
int  hero_roll_clip(void)   { return s_busy ? s_kind : 0; }
void hero_roll_reset(void)  { s_busy = 0; s_cool = 0; s_armed = 1; s_booked = 0; s_acc = 0.0f; s_fade = 0.0f; }

void hero_roll_abort(GameObject *jack)
{
    if (!s_busy) return;
    s_busy = 0; s_acc = 0.0f;                                    /* no cooldown: that is the roll's own end (0x8c107e6e) */
    if (jack) jack->anim_reverse = 0, jack->anim_frozen = 0;                            /* ctx+0x1a0 = 0 */
    fprintf(stderr, "[roll] abgeloest bei Bild %d\n", s_frame);
}

static void apply_frame(GameObject *jack, const AoaClip *c, int f)
{
    float d[3];
    root_motion_frame_delta(c, s_mirror ? c->frame_count - 1 - f : f, d);
    if (s_mirror) { d[0] = -d[0]; d[1] = -d[1]; d[2] = -d[2]; }   /* FUN_8c0a7a48 */
    /* the character's axes: x right, -z forward (root_motion.h), by rot[1] */
    float sb = sinf(jack->rot[1]), cb = cosf(jack->rot[1]);
    jack->pos[0] += d[0] * cb + d[2] * sb;
    jack->pos[2] += -d[0] * sb + d[2] * cb;
}

int hero_roll_tick(GameObject *jack, int b_down, float sx, float sy, int l_held, float dt)
{
    /* (1867) sideways only with ctx+0xfc > 0.5, the gun up (0x8c103770 ->
     * ctx+0xb0 = 1 and S[0x74] = 1), or with X held (ctx+0xb0 = 0); else 0x8c105848
     * takes the forward roll whatever the stick says.  HH_ROLL_SIDE_OLD=1 = alt. */
    static int side_old = -1;
    if (side_old < 0) { const char *e = getenv("HH_ROLL_SIDE_OLD"); side_old = e && e[0] == '1'; }
    int side_ok = side_old || hero_run_factor() > 0.5f || hero_target_x_held();
    if (!enabled() || !jack || !jack->anim) return 0;
    {   /* HH_ROLL_TEST="<frame>[:<x>:<y>]" */
        static int at = -2, fr = 0; static float tx = 0.0f, ty = 1.0f;
        if (at == -2) { const char *e = getenv("HH_ROLL_TEST"); at = -1; if (e) sscanf(e, "%d:%f:%f", &at, &tx, &ty); }
        fr++;
        if (at >= 0 && fr >= at && fr < at + 3) { b_down = 1; sx = tx; sy = ty; }
    }
    if (b_down && hero_crouch_busy()) { s_booked = 1; }   /* 0x8c107690: booked in state 1 */

    /* (1953) real logic ticks: at 50 Hz the loader has the clips at 25 frames a
     * second (21 -> 17), and 30 ticks played the roll a fifth too fast */
    float hz = fade_old() ? 30.0f : (float)video_tick_rate();
    if (s_fade > 0.0f) { s_fade -= 0.25f * dt * hz; if (s_fade < 0.01f) s_fade = 0.0f; }
    s_acc += dt * hz;
    int ticks = (int)s_acc;
    s_acc -= (float)ticks;
    if (getenv("HH_ROLL_SHOT")) {                                /* 16 drawn frames after the roll's end */
        static int was = 0, n = 99; char tag[8];
        if (was && !s_busy) n = 0;
        was = s_busy;
        {   static int m = 99, had = 0;                           /* and 12 from the press on */
            if (s_busy && !had) m = 0;
            had = s_busy;
            if (m < 12) { snprintf(tag, sizeof tag, "s%02d", m++); roll_shot(tag); }
        }
        if (n < 16) { snprintf(tag, sizeof tag, "a%02d", n++); roll_shot(tag); }
    }
    for (int t = 0; t < ticks; t++) {
        if (!s_busy) {
            if (!b_down) s_armed = 1;                            /* 0x8c103a02 */
            if (s_cool > 0) { s_cool--; continue; }
            if (hero_crouch_busy()) continue;
            /* (1878) 0x8c1056d0: ctx+0x188 == 0, no other action -- the port let him
             * roll out of a stumble.  HH_ACTION_GATE_OLD=1 = alt. */
            if (hero_action_slot_taken()) continue;
            if (!((b_down && s_armed) || s_booked)) continue;
            s_booked = 0;
            const char *name; s_mirror = 0;
            if (!side_ok)        { name = "CROUCH_ROLL_FORWARD"; s_kind = 38; }   /* (1867) 0x8c105860 */
            else if (sx < -0.3f) { name = "CROUCH_ROLL_LEFT"; s_kind = 37; }
            else if (sx > 0.3f)  { name = "CROUCH_ROLL_LEFT"; s_kind = 37; s_mirror = 1; }
            else if (sy >= 0.0f) { name = "CROUCH_ROLL_FORWARD"; s_kind = 38; }
            else continue;                                       /* pulled back: no roll */
            s_clip = find_clip(jack, name);
            if (s_clip < 0) continue;
            obj_blend_to_clip(jack, s_clip);
            /* (1955) ctx+0x184 = 0.25 (0x8c1058a0): in over 4 ticks, the clip running
             * meanwhile.  0x8c106278..92 / 0x8c103f00 read as if it stood on frame 0
             * until the weight is 1; the original side by side (2026-12-28) shows it
             * bent forward 4 ticks after the press, so it does not. */
            if (!fade_old()) jack->blend_dur = 4.0f / hz;
            s_fade = 0.0f;
            jack->anim_frozen = 1;
            jack->anim_reverse = (uint8_t)s_mirror;
            s_busy = 1; s_frame = 0;
            hero_wall_cover_leave();                             /* (1025) 0x8c105886 */
            roll_shot("start");
            if (s_kind == 38) asb_enemy_hero_roll_forward();       /* (1399) 0x8c1058d0 */
            fprintf(stderr, "[roll] %s%s bei (%.0f, %.0f, %.0f) Gier %.2f\n", name, s_mirror ? " (gespiegelt = rechts)" : "",
                    jack->pos[0], jack->pos[1], jack->pos[2], jack->rot[1]);
            continue;
        }
        const AoaClip *c = &jack->anim->clips[s_clip];
        s_frame++;                                               /* FUN_8c100b8c */
        if (s_frame < c->frame_count) apply_frame(jack, c, s_frame);
        if (s_frame == 5) roll_shot("f05");                     /* (1411) Mitte der Rolle */
        if (s_frame == 10) roll_shot("f10");
        /* G_8c2e2154 == 5 -- (1068) the GBSP ground's material, not _col's */
        int water = (hero_ground_material(jack, jack->phys_ground_material & 0xfu) & 0xfu) == 5u;
        if ((s_kind == 37 && s_frame == 4) || (s_kind == 38 && s_frame == video_mark(8))) {
            pos_audio_emitter_start("WalkSounds\\BodyFall2", jack->pos[0], jack->pos[1], jack->pos[2],
                                    0.0f, 1000.0f, 0.3f, 0, 1);
            if (water)                                    /* FUN_8c0d686c(group 0x18, 0, 0, 0.28) */
                pos_audio_emitter_start("WalkSounds\\Jack\\JackFootsJumpWater1", jack->pos[0], jack->pos[1],
                                        jack->pos[2], 0.0f, 1000.0f, 0.28f, 0, 1);
        }
        /* (1015) 0x8c107bb4: in water, clip 37 at frame count/2 - 3 sets
         * G_8c152104 = 5, clip 38 at count/2 + 1 G_8c15210c = 5; the hero
         * tick (0x8c10aeb2) runs FUN_8c0cace2 on ctx+0x410 / ctx+0x40c for
         * the next 5 ticks.  (1070) CORRECTED: FUN_8c101c4x stores the names
         * one slot further on than (1015) read them -- +0x3fc Left, +0x400
         * Right, +0x404 Left_Low, +0x408 Right_Low, +0x40c Neck, +0x410
         * Stomach -- so 37 is All_Water_Splash_Stomach and 38 ..._Neck, not
         * Neck / Right_Low.  HH_ROLL_SPLASH_OLD=1 = the (1015) names. */
        if (water && ((s_kind == 37 && s_frame == c->frame_count / 2 - 3) ||
                      (s_kind == 38 && s_frame == c->frame_count / 2 + 1))) {
            static int old_names = -1;
            if (old_names < 0) { const char *e = getenv("HH_ROLL_SPLASH_OLD"); old_names = (e && e[0] == '1'); }
            const char *fx = old_names ? (s_kind == 37 ? "All_Water_Splash_Neck" : "All_Water_Splash_Right_Low")
                                       : (s_kind == 37 ? "All_Water_Splash_Stomach" : "All_Water_Splash_Neck");
            int ok = asb_emitter_named(asb_get_player_slot(), fx, 1);
            fprintf(stderr, "[roll] Wasser: %s %s\n", fx, ok ? "gestartet" : "nicht am Modell");
        }
        if (s_frame > c->frame_count - 4) {                      /* 0x8c107dd2 */
            s_busy = 0; s_cool = 12 * (int)hz / 30; s_armed = 0;       /* 0x8c107e60: 12 / G */
            if (!getenv("HH_ROLL_NEUTRAL_OLD")) hero_crouch_need_neutral();   /* (1871) */
            roll_shot("end");
            jack->anim_frozen = 0; jack->anim_reverse = 0;
            hero_crouch_set(l_held);                             /* ctx+0x1fc = the L trigger */
            int back = l_held ? find_clip(jack, "CROUCH_STAND") : 0;
            obj_blend_to_clip(jack, back < 0 ? 0 : back);
            if (!fade_old()) {                                   /* (1953) the layer fades, not the clip under it */
                int f = s_mirror ? c->frame_count - 1 - s_frame : s_frame;
                s_fade = 1.0f;
                s_fade_t = c->fps > 0 ? (float)(f < 0 ? 0 : f) / (float)c->fps : 0.0f;
                jack->blend_alpha = 1.0f;
            }
            fprintf(stderr, "[roll] Ende bei Bild %d von %d -> %s, bei (%.0f, %.0f, %.0f)\n", s_frame, c->frame_count,
                    l_held ? "Hocke" : "steht", jack->pos[0], jack->pos[1], jack->pos[2]);
        }
    }
    if (s_busy) {
        const AoaClip *c = &jack->anim->clips[s_clip];
        jack->anim_time = (c->fps > 0) ? (float)s_frame / (float)c->fps : 0.0f;
    }
    return s_busy;
}
