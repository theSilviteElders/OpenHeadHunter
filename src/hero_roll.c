/* Jack rolls.  See hero_roll.h. */

#include "hero_roll.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "hero_crouch.h"
#include "object.h"
#include "positional_audio.h"
#include "root_motion.h"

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

int  hero_roll_active(void) { return s_busy; }
void hero_roll_reset(void)  { s_busy = 0; s_cool = 0; s_armed = 1; s_booked = 0; s_acc = 0.0f; }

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
    if (!enabled() || !jack || !jack->anim) return 0;
    {   /* HH_ROLL_TEST="<frame>[:<x>:<y>]" */
        static int at = -2, fr = 0; static float tx = 0.0f, ty = 1.0f;
        if (at == -2) { const char *e = getenv("HH_ROLL_TEST"); at = -1; if (e) sscanf(e, "%d:%f:%f", &at, &tx, &ty); }
        fr++;
        if (at >= 0 && fr >= at && fr < at + 3) { b_down = 1; sx = tx; sy = ty; }
    }
    if (b_down && hero_crouch_busy()) { s_booked = 1; }   /* 0x8c107690: booked in state 1 */

    s_acc += dt * 30.0f;
    int ticks = (int)s_acc;
    s_acc -= (float)ticks;
    for (int t = 0; t < ticks; t++) {
        if (!s_busy) {
            if (!b_down) s_armed = 1;                            /* 0x8c103a02 */
            if (s_cool > 0) { s_cool--; continue; }
            if (hero_crouch_busy()) continue;
            if (!((b_down && s_armed) || s_booked)) continue;
            s_booked = 0;
            const char *name; s_mirror = 0;
            if (sx < -0.3f)      { name = "CROUCH_ROLL_LEFT"; s_kind = 37; }
            else if (sx > 0.3f)  { name = "CROUCH_ROLL_LEFT"; s_kind = 37; s_mirror = 1; }
            else if (sy >= 0.0f) { name = "CROUCH_ROLL_FORWARD"; s_kind = 38; }
            else continue;                                       /* pulled back: no roll */
            s_clip = find_clip(jack, name);
            if (s_clip < 0) continue;
            obj_blend_to_clip(jack, s_clip);
            jack->anim_frozen = 1;
            jack->anim_reverse = (uint8_t)s_mirror;
            s_busy = 1; s_frame = 0;
            roll_shot("start");
            fprintf(stderr, "[roll] %s%s bei (%.0f, %.0f, %.0f) Gier %.2f\n", name, s_mirror ? " (gespiegelt = rechts)" : "",
                    jack->pos[0], jack->pos[1], jack->pos[2], jack->rot[1]);
            continue;
        }
        const AoaClip *c = &jack->anim->clips[s_clip];
        s_frame++;                                               /* FUN_8c100b8c */
        if (s_frame < c->frame_count) apply_frame(jack, c, s_frame);
        if ((s_kind == 37 && s_frame == 4) || (s_kind == 38 && s_frame == 8))
            pos_audio_emitter_start("WalkSounds\\BodyFall2", jack->pos[0], jack->pos[1], jack->pos[2],
                                    0.0f, 1000.0f, 0.3f, 0, 1);
        if (s_frame > c->frame_count - 4) {                      /* 0x8c107dd2 */
            s_busy = 0; s_cool = 12; s_armed = 0;
            roll_shot("end");
            jack->anim_frozen = 0; jack->anim_reverse = 0;
            hero_crouch_set(l_held);                             /* ctx+0x1fc = the L trigger */
            int back = l_held ? find_clip(jack, "CROUCH_STAND") : 0;
            obj_blend_to_clip(jack, back < 0 ? 0 : back);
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
