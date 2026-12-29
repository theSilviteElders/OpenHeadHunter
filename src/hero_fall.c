/* hero_fall.c -- see hero_fall.h; the numbers are todo.md (1072)'s. */
#include "video_mode.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <strings.h>
#include "aoa_loader.h"
#include "hero_fall.h"
#include "hero_hit.h"
#include "hero_grenade.h"
#include "hero_mine.h"
#include "object.h"
#include "positional_audio.h"

static int old_arm(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HERO_GRAVITY_OLD"); old = (e && e[0] == '1'); }
    return old;
}

float hero_fall_gravity(void)
{
    /* 0x8c10a2c6: ctx+0xc8 += 2 per frame, y -= ctx+0xc8 per frame:
     * 2 * 30 * 30 = 1800 units/s^2 */
    return old_arm() ? 1000.0f : 1800.0f;
}

void hero_fall_landed(const struct GameObject *o)
{
    if (old_arm() || !o) return;
    /* 0x8c10a334: FUN_8c0d686c(G_8c2400e4, slot 0, 0.0, 0.28) */
    int h = pos_audio_emitter_start("WalkSounds\\Jack\\JackFootsJumpWater1", o->pos[0], o->pos[1], o->pos[2],
                                    0.0f, 1000.0f, 0.28f, 0, 1);
    if (getenv("HH_HERO_FALL_TRACE"))
        fprintf(stderr, "[fall] gelandet bei (%.0f, %.0f, %.0f), Landeklang %s\n", o->pos[0], o->pos[1], o->pos[2],
                h >= 0 ? "spielt" : "nicht im Archiv");
}

/* row 42 of JACK.AAD, behind THROW_LONG (41) */
static int fall_clip(const struct GameObject *o)
{
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, "FALL") == 0) return i;
    return -1;
}

int hero_fall_tick(struct GameObject *o, float dt)
{
    static int on = -1, state = 0;        /* 0 ground, 1 falling, 2 landing */
    static float px, pz, vx, vz, w, frame; static const struct GameObject *who;
    if (on < 0) { const char *e = getenv("HH_HERO_FALL_POSE"); on = !(e && e[0] == '0'); }
    if (!on || !o || !o->anim || dt <= 0.0f) return 0;
    {   /* HH_FALL_TEST="<frame>:<height>": lift him then and let him drop */
        static int at = -2, fr = 0; static float h;
        if (at == -2) { const char *e = getenv("HH_FALL_TEST"); at = -1; if (e) sscanf(e, "%d:%f", &at, &h); }
        if (++fr == at) { o->pos[1] += h; o->phys_falling = 1; o->phys_vel_y = 0.0f; }
    }
    if (o != who) { who = o; state = 0; px = o->pos[0]; pz = o->pos[2]; vx = vz = 0.0f; }
    float g = dt * 30.0f, dx = (o->pos[0] - px) / dt, dz = (o->pos[2] - pz) / dt;
    /* (1929) the ROM looks once a tick, after the collision; here a clip's root step
     * could carry him over a gap for one picture (the cell under a crate) and that
     * already was a fall.  It has to last a tick, and states 12, 9/10 and 2 keep
     * their clip -- only state 0 asks (0x8c107482).  HH_FALL_EAGER=1 = alt. */
    static int eager = -1; static float air = 0.0f;
    if (eager < 0) { const char *e = getenv("HH_FALL_EAGER"); eager = e && e[0] == '1'; }
    air = o->phys_falling ? air + g : 0.0f;
    int wait = !eager && state == 0 && (air < 0.99f || !hero_hit_lets_fall(o) || hero_grenade_busy() || hero_mine_busy());
    if (state == 0 && o->phys_falling && wait) return 0;
    if (state == 0 && !o->phys_falling) {
        vx = dx; vz = dz;
        if (vx * vx + vz * vz > 900.0f * 900.0f) vx = vz = 0.0f;      /* PORT: placed by a script */
        px = o->pos[0]; pz = o->pos[2];
        return 0;
    }
    int fc = fall_clip(o);
    if (fc < 0) return 0;
    const AoaClip *c = &o->anim->clips[fc];
    if (state == 0) {
        if (!eager) hero_hit_give_way(o);
        state = 1; w = 0.0f; frame = 0.0f;
        obj_blend_to_clip(o, fc);
        o->blend_dur = 10.0f / 30.0f;                                 /* ctx+0x184 = 0.1 */
        o->anim_frozen = 1; o->anim_rate = 0.0f;
        fprintf(stderr, "[fall] Sturz: %s (%d Bilder), Schwung %.0f u/s\n", c->name, c->frame_count, sqrtf(vx * vx + vz * vz));
    }
    if (state == 1) {
        if (o->phys_falling) {
            w += 0.1f * g;
            if (w >= 1.0f) { frame += dt * video_step_rate(); if (frame > 10.0f) frame = 10.0f; }   /* state 11 proper; (1988) +1 a tick, 0x8c109804 */
            o->pos[0] += vx * dt; o->pos[2] += vz * dt;
            float k = powf(0.99f, g); vx *= k; vz *= k;
        } else if (w >= 1.0f) { state = 2; frame = 11.0f; vx = vz = 0.0f; }
        else state = 3;
    } else if (state == 2) {
        frame += dt * video_step_rate();                             /* (1988) 0x8c109856 */
        if (frame >= (float)(c->frame_count - 5)) state = 3;
    }
    px = o->pos[0]; pz = o->pos[2];
    if (state == 3 || o->anim_clip != fc) {
        state = 0; vx = vz = 0.0f;
        o->anim_frozen = 0;
        if (o->anim_clip == fc) obj_blend_to_clip(o, 0);
        return 0;
    }
    o->anim_time = c->fps > 0 ? frame / (float)c->fps : 0.0f;
    return 1;
}
