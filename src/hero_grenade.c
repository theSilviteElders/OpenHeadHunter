/* Jack throws a grenade.  See hero_grenade.h. */

#include "hero_grenade.h"
#include "dc_rng.h"   /* (1211) */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include "decoy_pool.h"
#include "hero_crouch.h"
#include "grenade_pool.h"
#include "hero_weapon.h"
#include "inventory.h"
#include "kamui2.h"
#include "object.h"
#include "video_mode.h"

#define GRENADE_WEAPON  7
#define DECOY_WEAPON    8     /* (1005) state 10 */

static const struct {
    const char *clip;
    int   release;
    float hand[3], dir[3], base;
} k_throw[3] = {
    { "CROUCH_THROW", 26, { -35.0f, 86.73f, 15.7f },  { 0.0f, 0.4f, -0.5f }, 280.0f },  /* 39 */
    { "THROW_SHORT",  20, { -35.0f, 19.48f, 10.15f }, { 0.0f, 0.1f, -0.5f }, 230.0f },  /* 40 */
    { "THROW_LONG",   26, { -35.0f, 86.73f, 17.0f },  { 0.0f, 0.1f, -0.5f }, 480.0f },  /* 41 */
};

static int   s_busy, s_kind, s_thrown, s_weapon;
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
    if (on < 0) { const char *e = getenv("HH_HERO_GRENADE"); on = !(e && e[0] == '0'); }
    return on;
}

#define frand dc_frand   /* FUN_8c0b6d16, (1211) */

void hero_grenade_reset(void) { s_busy = 0; s_thrown = 0; s_t = 0.0f; }

static int owns_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_THROW_OWNS_OLD"); old = e && e[0] == '1'; }
    return old;
}
int hero_grenade_busy(void) { return s_busy && !owns_old(); }
void hero_grenade_abort(void)
{
    if (!s_busy || owns_old()) return;
    fprintf(stderr, "[hgren] Wurf abgebrochen (%s)\n", s_thrown ? "Granate war schon los" : "nichts geworfen");
    kmySetPlayerInputSuppressed(0);
    hero_grenade_reset();
}

/* The DC builder's rows for a pure yaw (as grenade_hand_point, (978)):
 * x -> (cb, 0, -sb), y -> (0, 1, 0), z -> (sb, 0, cb). */
static void yaw_vec(float yaw, const float v[3], float out[3])
{
    float sb = sinf(yaw), cb = cosf(yaw);
    out[0] = v[0] * cb + v[2] * sb;
    out[1] = v[1];
    out[2] = -v[0] * sb + v[2] * cb;
}

static void start_clip(GameObject *jack, int kind)
{
    int clip = find_clip(jack, k_throw[kind].clip);
    if (clip < 0) return;
    obj_blend_to_clip(jack, clip);
    jack->anim_once = 1;
    jack->anim_playing = 1;
    s_kind = kind;
}

static void release(GameObject *jack)
{
    const float *h = k_throw[s_kind].hand, *d = k_throw[s_kind].dir;
    float pos[3], dir[3];
    yaw_vec(jack->rot[1], h, pos);
    for (int k = 0; k < 3; k++) pos[k] += jack->pos[k];
    /* (1846) 0x8c1081fe: the point goes through the OBJECT matrix, whose origin
     * is the pelvis; from the feet he threw at shin height.  HH_THROW_OLD=1 = alt */
    if (!getenv("HH_THROW_OLD")) pos[1] += s_kind == 0 ? 40.6f : 97.6f;
    yaw_vec(jack->rot[1], d, dir);
    float l = sqrtf(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
    float st = k_throw[s_kind].base + 40.0f * frand();
    float sp = st * 100.0f / 30.0f;   /* (1946) FUN_8c0a4168 divides by G_8c147b44: 752..883 / 1569..1700 E/s at 50 Hz too (live 762 / 1650) */
    float vel[3] = { dir[0] / l * sp, dir[1] / l * sp, dir[2] / l * sp };
    if (s_weapon == DECOY_WEAPON) {
        /* (1005) state 10: FUN_8c054d00, and then straight to the state's
         * end (0x8c1082fc -> 0x8c10830e) -- no item is spent */
        const float axis[3] = { 1.0f, 1.0f, 1.0f };
        int ds = decoy_pool_throw(pos, vel, axis, 30.0f);
        fprintf(stderr, "[hgren] Jack wirft einen Koeder (%s): Staerke %.0f, v %.0f, Platz %d\n",
                k_throw[s_kind].clip, st, sp, ds);
        return;
    }
    int slot = grenade_pool_throw(pos, vel, 1);   /* r7 = 1 at 0x8c108212 */
    int item = hero_weapon_item(GRENADE_WEAPON);
    if (slot >= 0 && !hero_weapon_free_ammo()) inventory_remove(item, 1);   /* 0x8c10822e */
    fprintf(stderr, "[hgren] Jack wirft (%s): Staerke %.0f, v %.0f, Platz %d, %d uebrig\n",
            k_throw[s_kind].clip, st, sp, slot, inventory_count(item));
    if (inventory_count(item) <= 0)               /* 0x8c1082b4 */
        hero_weapon_select_item(inventory_count(2) > 0 ? 2 : 3);
}

int hero_grenade_tick(GameObject *jack, int pressed, float dt)
{
    if (!enabled() || !jack) return 0;
    {   /* HH_HERO_GRENADE_ITEMS=<n>: the test aid, n grenades once */
        static int given = 0;
        const char *e = getenv("HH_HERO_GRENADE_ITEMS");
        if (!given && e) { given = 1; inventory_add(hero_weapon_item(GRENADE_WEAPON), atoi(e));
                                       inventory_add(hero_weapon_item(DECOY_WEAPON), 1); }
    }
    if (!s_busy) {
        if (pressed && getenv("HH_HERO_GRENADE_TRACE"))
            fprintf(stderr, "[hgren] Druck: Waffe %d, Gegenstand %d x %d, Pool %d\n", hero_weapon_current(),
                    hero_weapon_item(GRENADE_WEAPON), inventory_count(hero_weapon_item(GRENADE_WEAPON)), grenade_pool_init());
        int w = hero_weapon_current();
        if (!pressed || (w != GRENADE_WEAPON && w != DECOY_WEAPON)) return 0;
        int item = hero_weapon_item(w);
        if (item < 0 || inventory_count(item) <= 0) return 0;
        if ((w == GRENADE_WEAPON ? grenade_pool_init() : decoy_pool_init()) <= 0) return 0;
        s_weapon = w;
        if (find_clip(jack, k_throw[1].clip) < 0) return 0;
        start_clip(jack, hero_crouch_active() ? 0 : 1);   /* (1006) crouched: CROUCH_THROW (0x8c105aba) */
        kmySetPlayerInputSuppressed(1);
        s_busy = 1; s_thrown = 0; s_t = 0.0f;
        return 1;
    }
    s_t += dt;
    int frame = (int)(s_t * video_mark_rate());
    if (s_kind == 1 && frame == video_mark(10) && hero_weapon_fire_held()) {   /* 0x8c107f42 */
        int t = frame;
        start_clip(jack, 2);
        s_t = (float)t / video_mark_rate();
        /* (2014) one counter ctx+0x18c for both rows: 0x8c107f68 changes only the
         * row, 0x8c107f1c goes on at the same frame, without a blend.  Started at
         * 0 the arm was 10 frames late and the grenade left him while he still
         * swung back.  HH_THROW_LONG_OLD=1 = alt. */
        if (!getenv("HH_THROW_LONG_OLD") && s_kind == 2) { jack->anim_time = s_t; jack->blend_alpha = 1.0f; }
        fprintf(stderr, "[hgren] A gehalten bei Bild 10 -> THROW_LONG\n");
    }
    if (!s_thrown && frame >= video_mark(k_throw[s_kind].release)) { s_thrown = 1;
        fprintf(stderr, "[hgren] los: Zaehler %d, Clip %s bei Bild %.1f\n", frame, k_throw[s_kind].clip,
                jack->anim_time * video_mark_rate());
        release(jack); }
    int clip = find_clip(jack, k_throw[s_kind].clip);
    int frames = (clip >= 0) ? jack->anim->clips[clip].frame_count : 40;
    if (frame > frames - 4 || (clip >= 0 && jack->anim_clip != clip && s_thrown)) {   /* 0x8c108352 */
        kmySetPlayerInputSuppressed(0);
        s_busy = 0;
        {   /* (1006) back to the stance he threw from */
            int back = hero_crouch_active() ? find_clip(jack, "CROUCH_STAND") : 0;
            obj_blend_to_clip(jack, back < 0 ? 0 : back);
        }
        jack->anim_once = 0;
    }
    return 1;
}
