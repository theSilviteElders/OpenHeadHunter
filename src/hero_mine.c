/* Jack lays a mine.  See hero_mine.h. */

#include "hero_mine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "aoa_loader.h"
#include "hero_weapon.h"
#include "inventory.h"
#include "kamui2.h"
#include "mine_pool.h"
#include "object.h"

#define MINE_WEAPON     9
#define MINE_CLIP       "CROUCH_ADAPT_MINE"
#define MINE_LAY_FRAME  31      /* 0x8c107990 */
#define MINE_FORWARD    40.0f   /* port: the DC's hand offset is untranscribed */

static int   s_busy;
static int   s_laid;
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

void hero_mine_reset(void) { s_busy = 0; s_laid = 0; s_t = 0.0f; }

int hero_mine_tick(GameObject *jack, int pressed, float dt)
{
    if (!enabled() || !jack) return 0;
    if (!s_busy) {
        if (!pressed || hero_weapon_current() != MINE_WEAPON) return 0;
        int item = hero_weapon_item(MINE_WEAPON);
        if (item < 0 || inventory_count(item) <= 0) return 0;
        int clip = find_clip(jack, MINE_CLIP);
        if (clip < 0) return 0;
        if (mine_pool_init() <= 0 || !mine_pool_has_free_slot()) return 0;
        obj_blend_to_clip(jack, clip);
        jack->anim_once = 1;
        jack->anim_playing = 1;
        kmySetPlayerInputSuppressed(1);
        s_busy = 1; s_laid = 0; s_t = 0.0f;
        fprintf(stderr, "[mine] Jack: %s (%d frames)\n", MINE_CLIP, jack->anim->clips[clip].frame_count);
        return 1;
    }
    s_t += dt;
    int frame = (int)(s_t * 30.0f);
    if (!s_laid && frame >= MINE_LAY_FRAME) {
        s_laid = 1;
        float fx = -sinf(jack->rot[1]), fz = -cosf(jack->rot[1]);
        float at[3] = { jack->pos[0] + fx * MINE_FORWARD, jack->pos[1], jack->pos[2] + fz * MINE_FORWARD };
        int slot = mine_pool_lay(at);
        if (slot >= 0) inventory_remove(hero_weapon_item(MINE_WEAPON), 1);
        fprintf(stderr, "[mine] Jack legt Mine %d bei (%.0f, %.0f, %.0f), %d uebrig\n",
                slot, at[0], at[1], at[2], inventory_count(hero_weapon_item(MINE_WEAPON)));
    }
    int clip = jack->anim ? find_clip(jack, MINE_CLIP) : -1;
    int frames = (clip >= 0) ? jack->anim->clips[clip].frame_count : 40;
    if (frame >= frames || (clip >= 0 && jack->anim_clip != clip && s_laid)) {
        kmySetPlayerInputSuppressed(0);
        s_busy = 0;
        obj_blend_to_clip(jack, 0);
        jack->anim_once = 0;
    }
    return 1;
}
