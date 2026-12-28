/* Jack lays a mine.  See hero_mine.h. */

#include "hero_mine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "aoa_loader.h"
#include "asw_loader.h"
#include "hero_crouch.h"
#include "hero_weapon.h"
#include "inventory.h"
#include "kamui2.h"
#include "mine_pool.h"
#include "video_mode.h"
#include "object.h"
#include "positional_audio.h"

#define MINE_WEAPON     9
#define MINE_CLIP       "CROUCH_ADAPT_MINE"
#define MINE_LAY_FRAME  31      /* 0x8c107990 */
#define MINE_FORWARD    40.0f   /* port: the DC's hand offset is untranscribed */

static int   s_busy;                        /* 1 = the clip, 2 = getting down first */
static int   s_laid;
static int   s_sound;
static float s_t;

static int find_clip(const GameObject *o, const char *name)
{
    if (!o || !o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_MINE"); on = !(e && e[0] == '0'); }
    return on;
}

static int old_way(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_MINE_OLD"); v = e && e[0] == '1'; }
    return v;
}

static void start_clip(GameObject *jack, int clip)
{
    obj_blend_to_clip(jack, clip);
    jack->anim_once = 1;
    jack->anim_playing = 1;
    s_busy = 1; s_laid = 0; s_sound = 0; s_t = 0.0f;
    fprintf(stderr, "[mine] Jack: %s (%d frames)\n", MINE_CLIP, jack->anim->clips[clip].frame_count);
}

void hero_mine_reset(void) { hero_crouch_hold(0); s_busy = 0; s_laid = 0; s_t = 0.0f; }

/* (1927) as hero_grenade_busy()/_abort(): hero state 2 owns him, a heavy hit ends it */
static int owns_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_THROW_OWNS_OLD"); old = e && e[0] == '1'; }
    return old;
}
int hero_mine_busy(void) { return s_busy == 1 && !owns_old(); }
void hero_mine_abort(void)
{
    if (!s_busy || owns_old()) return;
    fprintf(stderr, "[mine] Legen abgebrochen (%s)\n", s_laid ? "Mine lag schon" : "nichts gelegt");
    kmySetPlayerInputSuppressed(0);
    hero_mine_reset();                                   /* 0x8c10ed32: ctx+0x2a0 = 0 */
}

int hero_mine_tick(GameObject *jack, int pressed, float dt)
{
    if (!enabled() || !jack) return 0;
    if (!s_busy) {
        if (!pressed || hero_weapon_current() != MINE_WEAPON) return 0;
        int item = hero_weapon_item(MINE_WEAPON);
        if (item < 0 || inventory_count(item) <= 0) return 0;
        int clip = find_clip(jack, MINE_CLIP);
        if (clip < 0) return 0;
        if (mine_pool_init() <= 0) return 0;
        if (!mine_pool_has_free_slot()) {
            /* (1773) 0x8c1052c4..0x8c1052e0: five mines are out, the press
             * only gives the menu's InputCancel */
            pos_audio_emitter_start("Menu\\InputCancel", 0, 0, 0, 0, 0, 1.0f, 0, 0);
            fprintf(stderr, "[mine] alle Plaetze belegt -> InputCancel\n");
            return 0;
        }
        kmySetPlayerInputSuppressed(1);
        if (!old_way() && !hero_crouch_active()) {
            /* (1845) 0x8c1052ec..0x8c10534a: ctx+0x2a0 = 1 and state 1, clip 24
             * CROUCH; state 2 follows once ctx+0x1fc is set (0x8c1055cc) */
            hero_crouch_hold(1);
            s_busy = 2; s_t = 0.0f;
            return 1;
        }
        if (!old_way()) hero_crouch_hold(1);
        start_clip(jack, clip);
        return 1;
    }
    if (s_busy == 2) {
        s_t += dt;
        if (!hero_crouch_active() && s_t < 1.0f) return 1;     /* PORT: 1 s in case the crouch is off */
        start_clip(jack, find_clip(jack, MINE_CLIP));
        return 1;
    }
    s_t += dt;
    int frame = (int)(s_t * video_mark_rate());
    if (!s_sound && frame >= video_mark(18)) {
        /* (955) FUN_8c0d6462(G_8c2400a0, 2, ...): cache slot 2 is
         * "Weapons\mine_adapt" (FUN_8c0741b8 0x8c07464c), gain 0.7, to 2000 */
        s_sound = 1;
        pos_audio_emitter_start("Weapons\\mine_adapt", jack->pos[0], jack->pos[1], jack->pos[2],
                                0.0f, 2000.0f, 0.7f, 0, 1);
    }
    if (!s_laid && frame >= video_mark(MINE_LAY_FRAME)) {
        s_laid = 1;
        float fx = -sinf(jack->rot[1]), fz = -cosf(jack->rot[1]);
        float at[3] = { jack->pos[0] + fx * MINE_FORWARD, jack->pos[1], jack->pos[2] + fz * MINE_FORWARD };
        if (!old_way()) {
            /* 0x8c1079aa: the hand (-24.64, -37.32, -39.61) through the object
             * matrix (origin = pelvis, 40.6 up while crouched), then the floor
             * under it (FUN_8c077d9c) */
            float sb = sinf(jack->rot[1]), cb = cosf(jack->rot[1]), gy;
            at[0] = jack->pos[0] - 24.64f * cb - 39.61f * sb;
            at[1] = jack->pos[1] + 40.6f - 37.32f;
            at[2] = jack->pos[2] + 24.64f * sb - 39.61f * cb;
            if (asw_ground_probe(at[0], at[1], at[2], &gy, NULL)) at[1] = gy; else at[1] = jack->pos[1];
        }
        int slot = mine_pool_lay(at);
        if (slot >= 0 && !hero_weapon_free_ammo()) inventory_remove(hero_weapon_item(MINE_WEAPON), 1);
        fprintf(stderr, "[mine] Jack legt Mine %d bei (%.0f, %.0f, %.0f), %d uebrig\n",
                slot, at[0], at[1], at[2], inventory_count(hero_weapon_item(MINE_WEAPON)));
    }
    int clip = jack->anim ? find_clip(jack, MINE_CLIP) : -1;
    int frames = (clip >= 0) ? jack->anim->clips[clip].frame_count : 40;
    if (frame > frames - (old_way() ? 1 : 4) ||       /* 0x8c107a3e */
        (clip >= 0 && jack->anim_clip != clip && s_laid)) {
        kmySetPlayerInputSuppressed(0);
        s_busy = 0;
        hero_crouch_hold(0);                         /* ctx+0x2a0 = 0: up again unless the key is held */
        int back = hero_crouch_active() ? find_clip(jack, "CROUCH_STAND") : 0;
        obj_blend_to_clip(jack, back < 0 ? 0 : back);
        jack->anim_once = 0;
    }
    return 1;
}
