#define _GNU_SOURCE
/* hero_fuzz.c -- see hero_fuzz.h */
#include "hero_hit.h"
#include "game_mode.h"
#include "hero_fuzz.h"
#include "act_loader.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <SDL2/SDL.h>

#include "object.h"
#include "aob_loader.h"
#include "kamui2.h"
#include "aoa_loader.h"
#include "hero_action.h"
#include "hero_aim_pose.h"
#include "hero_crouch.h"
#include "hero_input.h"
#include "hero_roll.h"
#include "hero_wall.h"
#include "hero_weapon.h"
#include "acm_play.h"
#include "player_death.h"
#include "bike.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "asw_loader.h"
/* (1943) the jump limits are for 60 frames a second */
static float ew_scale(void) { float d = kmyGetDeltaTime() * 60.0f; return d < 1.0f ? 1.0f : d; }

static uint32_t s_rng;
static uint32_t rnd(uint32_t n)          /* its own sequence: the game's stays untouched */
{
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return n ? s_rng % n : s_rng;
}

enum { C_STICK, C_L, C_R, C_A, C_B, C_X, C_Y, C_RELOAD, C_N };
static int s_left[C_N], s_on[C_N];
static float s_x, s_y;

int hero_fuzz_pad(long frame, float *lx, float *ly, float *tl, float *tr, uint32_t *buttons)
{
    static int on = -1; static long from = 700; static long upto = 0;
    if (on < 0) {
        const char *e = getenv("HH_FUZZ"); long seed = 0;
        on = e && sscanf(e, "%ld:%ld:%ld", &seed, &from, &upto) >= 1;      /* third value: hands off from there */
        s_rng = (uint32_t)seed * 2654435761u + 1u;
    }
    if (!on || frame < from) return 0;
    if (upto > 0 && frame >= upto) { *lx = *ly = *tl = *tr = 0.0f; *buttons = 0; memset(s_on, 0, sizeof s_on); return 1; }
    /* how often each control is held, in percent, and for how many frames */
    static const int pct[C_N] = { 70, 30, 45, 35, 15, 10, 12, 6 };
    static const int len[C_N] = { 60, 40, 70,  8,  6, 30,  8, 6 };
    for (int c = 0; c < C_N; c++) {
        if (s_left[c]-- > 0) continue;
        s_on[c] = (int)rnd(100) < pct[c];
        s_left[c] = 1 + (int)rnd((uint32_t)len[c] * (s_on[c] ? 1u : 2u));
        if (c == C_STICK && s_on[c]) {
            float a = (float)rnd(360) * 0.01745329f, m = rnd(3) ? 1.0f : 0.5f;
            s_x = sinf(a) * m; s_y = cosf(a) * m;
        }
    }
    *lx = s_on[C_STICK] ? s_x : 0.0f; *ly = s_on[C_STICK] ? s_y : 0.0f;
    *tl = s_on[C_L] ? 1.0f : 0.0f;    *tr = s_on[C_R] ? 1.0f : 0.0f;
    if (bike_active()) {                          /* (1931) drive: gas unless he brakes, steer in short bends */
        static int bl, br, slow; static float sx;
        int slot = asb_get_player_slot();
        const GameObject *h = slot >= 0 ? objman_get(objman_get_global(), slot) : NULL;
        slow = bike_kmh() < 12 && br != 2 ? slow + 1 : 0;
        if (slow > 90) { slow = 0; br = 2; bl = 70 + (int)rnd(60); sx = rnd(2) ? 1.0f : -1.0f; }    /* stuck: back out */
        else if (bl-- <= 0 && h) {
            /* look 7 ways, 4000 far, and steer for the longest; now and then anywhere */
            float best = -1.0f, bs = 0.0f, a0[3] = { h->pos[0], h->pos[1] + 70.0f, h->pos[2] };
            for (int k = -3; k <= 3; k++) {
                float y = h->rot[1] + (float)k * 0.3f, b0[3] = { a0[0] - sinf(y) * 4000.0f, a0[1] + 30.0f, a0[2] - cosf(y) * 4000.0f };
                ActHit q; memset(&q, 0, sizeof q); float l = 4000.0f;
                if (asb_collision_query_segment(a0, b0, &q)) { float dx = q.point[0] - a0[0], dz = q.point[2] - a0[2]; l = sqrtf(dx * dx + dz * dz); }
                l -= fabsf((float)k) * 60.0f;
                if (l > best) { best = l; bs = (float)k / 3.0f; }
            }
            if (getenv("HH_FUZZ_TRACE")) fprintf(stderr, "[fahrer] Bild %ld (%.0f, %.0f) Gier %.0f: weit %.0f bei %+.1f, %d km/h\n", frame, a0[0], a0[2], h->rot[1] * 57.29578f, best, bs, bike_kmh());
            sx = rnd(100) < 10 ? ((float)rnd(200) - 100.0f) * 0.01f : bs;
            br = rnd(100) < 4 || (best < 1500.0f && bike_kmh() > 45); bl = 6 + (int)rnd(10);
        }
        *lx = sx; *ly = 0.0f; *tr = br ? 0.0f : 1.0f; *tl = br ? 1.0f : 0.0f; *buttons = 0;
        return 1;
    }
    uint32_t b = 0;
    if (s_on[C_A]) b |= 1u << SDL_CONTROLLER_BUTTON_A;
    if (s_on[C_B]) b |= 1u << SDL_CONTROLLER_BUTTON_B;
    if (s_on[C_X]) b |= 1u << SDL_CONTROLLER_BUTTON_X;
    if (s_on[C_Y]) b |= 1u << SDL_CONTROLLER_BUTTON_Y;
    if (s_on[C_RELOAD]) b |= 1u << SDL_CONTROLLER_BUTTON_DPAD_LEFT;
    *buttons = b;
    return 1;
}

static void state_line(const GameObject *h, const char *clip)
{
    fprintf(stderr, "[wache]   Clip %s t %.2f gefroren %d, Hocke %d/%d Rolle %d Wand %d Spaehen %d Ziel %.2f Laden %d Schuss %d Koerper %d, "
                    "L %d R %d A %d B %d X %d Y %d Stick %.1f/%.1f, bei (%.0f, %.0f, %.0f) Gier %.0f\n",
            clip, h->anim_time, h->anim_frozen, hero_crouch_active(), hero_crouch_busy(), hero_roll_active(), hero_wall_cover_active(),
            hero_wall_peek_dir(), hero_run_factor(), hero_weapon_reloading(), hero_aim_pose_pending(), hero_aim_pose_body_busy(),
            s_on[C_L], s_on[C_R], s_on[C_A], s_on[C_B], s_on[C_X], s_on[C_Y], s_on[C_STICK] ? s_x : 0.0f, s_on[C_STICK] ? s_y : 0.0f,
            h->pos[0], h->pos[1], h->pos[2], h->rot[1] * 57.29578f);
}

/* 1 the first time a condition has lasted `limit` frames */
static int lasting(int k, int cond, int limit)
{
    static int n[8];
    n[k] = cond ? n[k] + 1 : 0;
    return n[k] == limit;
}

/* (1931) the motorbike: the walking rules do not fit, these do */
static void bike_watch(const GameObject *h, int sim)
{
    static float x, y, z, ox, oz; static int have, still, off, held; static const GameObject *who;
    if (!sim || acm_play_active() || h != who) { who = h; have = 0; still = off = 0; ox = h->pos[0]; oz = h->pos[2]; held = 30; return; }
    if (held > 0) { held--; have = 0; }
    unsigned f = (unsigned)kmyGetFrameCount();
    float dx = h->pos[0] - x, dz = h->pos[2] - z, d = sqrtf(dx * dx + dz * dz), gy; int s;
    if (have && d > 130.0f * ew_scale()) fprintf(stderr, "[mwache] Bild %u: Ortssprung %.0f bei (%.0f, %.0f, %.0f)\n", f, d, h->pos[0], h->pos[1], h->pos[2]);
    if (have && fabsf(h->pos[1] - y) > 60.0f) fprintf(stderr, "[mwache] Bild %u: Hoehensprung %.0f bei (%.0f, %.0f, %.0f)\n", f, h->pos[1] - y, h->pos[0], h->pos[1], h->pos[2]);
    if (fabsf(h->pos[0] - ox) + fabsf(h->pos[2] - oz) > 60.0f) { ox = h->pos[0]; oz = h->pos[2]; still = 0; }
    else if (++still == 600) fprintf(stderr, "[mwache] Bild %u: haengt seit 10 s bei (%.0f, %.0f, %.0f) Gier %.0f\n", f, h->pos[0], h->pos[1], h->pos[2], h->rot[1] * 57.29578f);
    off = asw_ground_probe(h->pos[0], h->pos[1] + 100.0f, h->pos[2], &gy, &s) ? 0 : off + 1;
    if (off == 30) fprintf(stderr, "[mwache] Bild %u: kein Boden bei (%.0f, %.0f, %.0f)\n", f, h->pos[0], h->pos[1], h->pos[2]);
    x = h->pos[0]; y = h->pos[1]; z = h->pos[2]; have = 1;
}

static int s_settle;      /* (1923) pictures after a level start in which he is still being placed */

void hero_watch_tick(const GameObject *h, int sim)
{
    static int on = -1;
    if (on < 0) on = getenv("HH_HERO_WATCH") || getenv("HH_FUZZ");
    if (on && h && bike_active()) { bike_watch(h, sim); return; }
    if (!on || !h || !h->anim || h->anim_clip < 0 || h->anim_clip >= h->anim->clip_count) return;
    static float px, py, pz, pyaw, pt; static int pclip = -1, have = 0, loops = 0;
    const char *c = h->anim->clips[h->anim_clip].name;
    int free_play = sim && !bike_active() && !acm_play_active() && !player_death_active() && !hero_action_active();
    static const GameObject *ph = NULL;
    if (h != ph) { ph = h; have = 0; loops = 0; }          /* another level */
    if (s_settle > 0) { s_settle--; have = 0; loops = 0; return; }
    if (!free_play) { have = 0; loops = 0; return; }
    unsigned f = (unsigned)kmyGetFrameCount();
    int gait = !strncasecmp(c, "STAND", 5) || !strncasecmp(c, "WALK", 4) || !strncasecmp(c, "RUN", 3) || !strncasecmp(c, "STRAFE", 6) ||
               !strncasecmp(c, "CROUCH_STAND", 12) || !strncasecmp(c, "CROUCH_WAL", 10) || !strncasecmp(c, "CROUCHSTAND", 11);
    if (have) {
        if (h->anim_clip == pclip && !h->anim_frozen && !h->anim_reverse && h->anim_time + 0.02f < pt && !gait) {
            if (++loops == 2) { fprintf(stderr, "[wache] Bild %u: Aktionsclip %s laeuft als Schleife\n", f, c); state_line(h, c); }
        }
        {   /* (1927) a one-shot clip cut off by a gait or stand clip well before its end */
            static int once = 0;
            if (h->anim_clip != pclip && once && gait && pclip >= 0 && pclip < h->anim->clip_count) {
                const AoaClip *q = &h->anim->clips[pclip];
                if (q->fps > 0 && pt < 0.7f * (float)q->frame_count / (float)q->fps && !strstr(q->name, "STAND") && !strstr(q->name, "WALK") && strncmp(q->name, "RUN", 3) && strncmp(q->name, "STRAFE", 6)) {
                    fprintf(stderr, "[wache] Bild %u: %s bei %.2f von %.2f s ersetzt durch %s\n", f, q->name, pt, (float)q->frame_count / (float)q->fps, c);
                    state_line(h, c); }
            }
            once = h->anim_once;
        }
        if (h->anim_clip != pclip) loops = 0;
        float dx = h->pos[0] - px, dz = h->pos[2] - pz, d = sqrtf(dx * dx + dz * dz);
        /* EXPLOSION_FRONT/_BACK: 99 units in the clip's first three frames (57 + 42) */
        if (!(d < (strncasecmp(c, "EXPLOSION_", 10) ? 40.0f : 70.0f))) { fprintf(stderr, "[wache] Bild %u: Ortssprung %.0f\n", f, d); state_line(h, c); }
        if (fabsf(h->pos[1] - py) > 60.0f) { fprintf(stderr, "[wache] Bild %u: Hoehensprung %.0f\n", f, h->pos[1] - py); state_line(h, c); }
        float dy = fabsf(remainderf(h->rot[1] - pyaw, 6.2831853f)) * 57.29578f;
        if (dy > 45.0f) { fprintf(stderr, "[wache] Bild %u: Drehsprung %.0f Grad\n", f, dy); state_line(h, c); }
    }
    int still = !hero_crouch_busy() && !hero_roll_active() && !hero_aim_pose_body_busy() && hero_wall_peek_dir() == 0;
    int low = !strncasecmp(c, "CROUCH", 6);
    if (lasting(0, still && hero_crouch_active() && !low, 40)) { fprintf(stderr, "[wache] Bild %u: geduckt, aber Clip aufrecht\n", f); state_line(h, c); }
    if (lasting(1, still && !hero_crouch_active() && low, 40)) { fprintf(stderr, "[wache] Bild %u: aufrecht, aber Clip geduckt\n", f); state_line(h, c); }
    if (lasting(2, h->anim_frozen, 240))                       { fprintf(stderr, "[wache] Bild %u: Clip seit 240 Bildern gefroren\n", f); state_line(h, c); }
    if (lasting(3, hero_aim_pose_pending() && !hero_aim_pose_body_busy(), 90))               { fprintf(stderr, "[wache] Bild %u: Schuss seit 90 Bildern vorgemerkt\n", f); state_line(h, c); }
    if (lasting(4, hero_weapon_reloading(), 300))              { fprintf(stderr, "[wache] Bild %u: Nachladen seit 300 Bildern\n", f); state_line(h, c); }
    if (lasting(5, hero_run_factor() > 0.5f && !hero_aim_trigger() && !hero_weapon_reloading() && !hero_aim_pose_pending(), 90))
                                                               { fprintf(stderr, "[wache] Bild %u: Waffe oben ohne Grund\n", f); state_line(h, c); }
    if (lasting(6, hero_crouch_busy(), 60))                    { fprintf(stderr, "[wache] Bild %u: Hockwechsel haengt\n", f); state_line(h, c); }
    if (lasting(7, hero_aim_pose_body_busy(), 400))            { fprintf(stderr, "[wache] Bild %u: Koerperaktion haengt\n", f); state_line(h, c); }
    static unsigned said = 0;
    { static int lost = 0; int l = hero_hit_lost(h);      /* (1926) */
      if (l && !lost) { fprintf(stderr, "[wache] Bild %u: Treffersturz ersetzt durch %s\n", f, c); state_line(h, c); }
      lost = l; }
    { static int n1 = 0;                                  /* (1929) a gait clip that will stop at its end */
      if (gait && h->anim_once && !h->anim_frozen) { if (++n1 == 8) { fprintf(stderr, "[wache] Bild %u: Gangclip %s als einmalig markiert\n", f, c); state_line(h, c); } } else n1 = 0; }
    if (f / 1800u != said) { said = f / 1800u; fprintf(stderr, "[wache] Bild %u laeuft, bei (%.0f, %.0f, %.0f) %s\n", f, h->pos[0], h->pos[1], h->pos[2], c); }
    px = h->pos[0]; py = h->pos[1]; pz = h->pos[2]; pyaw = h->rot[1]; pt = h->anim_time; pclip = h->anim_clip; have = 1;
}

#define EW_MAX 64
typedef struct {
    const GameObject *o; float x, y, z, t, wx, wz; int clip, loops, walk, dead, off, quiet, once;
} EnemyWatch;

static int ew_loop_ok(const char *c)
{
    static const char *const ok[] = { "STAND", "WALK", "RUN", "STRAFE", "SIT", "IDLE", "CROUCH_STAND", "CROUCH_WALK", "NORMAL", "GUARD" };
    for (unsigned i = 0; i < sizeof ok / sizeof ok[0]; i++) if (strcasestr(c, ok[i])) return 1;
    return 0;
}

static void ew_say(int i, const EnemyWatch *w, const GameObject *o, const char *c, const char *what, float v)
{
    static int n = 0;
    if (n++ > 200) return;
    fprintf(stderr, "[gwache] Bild %u Gegner %d: %s (%.0f), Clip %s t %.2f, bei (%.0f, %.0f, %.0f), vorher (%.0f, %.0f, %.0f)\n",
            (unsigned)kmyGetFrameCount(), i, what, v, c, o->anim_time, o->pos[0], o->pos[1], o->pos[2], w->x, w->y, w->z);
}

static EnemyWatch ew[EW_MAX];
void enemy_watch_reset(void) { s_settle = 5; memset(ew, 0, sizeof ew); }     /* the next level reuses the slots */

int   asb_enemy_blast_from(int obj_slot, float damage, const float centre[3]);
float asb_enemy_hp_max(int idx);
void  asb_enemy_hp_set(int idx, float hp);

/* (1929) HH_FUZZ_HITS=<frames>[:e|h]: every <frames> frames one random enemy is
 * hit -- a bullet, a shotgun load, a blast -- and so is Jack, lightly or
 * heavily, whatever he is doing.  :e = enemies only, :h = Jack only. */
static void fuzz_hits(int sim)
{
    static int every = -1; static char who = 'b';
    if (every < 0) { const char *e = getenv("HH_FUZZ_HITS"); every = e ? atoi(e) : 0; const char *c = e ? strchr(e, ':') : NULL; if (c) who = c[1];
                     if (every > 0 && !s_rng) s_rng = 12345u; }
    if (every <= 0 || !sim || acm_play_active() || (unsigned)kmyGetFrameCount() % (unsigned)every) return;
    int slot = asb_get_player_slot(), n = asb_enemy_spawn_count();
    GameObject *h = slot >= 0 ? objman_get(objman_get_global(), slot) : NULL;
    if (!h || bike_active()) return;
    if (who != 'h' && n > 0) {
        int i = (int)rnd((uint32_t)n), obj = -1, k = (int)rnd(3);
        const GameObject *o = asb_enemy_spawn_object(i);
        ObjectManager *mgr = objman_get_global();
        for (int q = 0; o && mgr && q < mgr->count; q++) if (mgr->slots[q] == o) { obj = q; break; }
        if (o && obj >= 0 && (o->flags & OBJ_FLAG_ACTIVE) && !asb_enemy_is_dead(i) && !asb_enemy_out_of_level(i)) {
            float a = (float)rnd(360) * 0.01745329f, from[3] = { o->pos[0] + 200.0f * sinf(a), o->pos[1], o->pos[2] + 200.0f * cosf(a) };
            const char *c = (o->anim && o->anim_clip >= 0 && o->anim_clip < o->anim->clip_count) ? o->anim->clips[o->anim_clip].name : "?";
            fprintf(stderr, "[treffer] Bild %u Gegner %d %s in %s t %.2f\n", (unsigned)kmyGetFrameCount(), i, k == 0 ? "Schuss" : k == 1 ? "Schrot" : "Druckwelle", c, o->anim_time);
            asb_enemy_hp_set(i, asb_enemy_hp_max(i));        /* he is to live through it */
            if (k == 2) asb_enemy_blast_from(obj, 32.0f, from); else asb_enemy_hit(obj, k ? 9.0f : 3.0f, k ? 2 : 1, from);
        }
    }
    if (who != 'e' && !player_death_active()) {
        float a = (float)rnd(360) * 0.01745329f, from[3] = { h->pos[0] + 200.0f * sinf(a), h->pos[1], h->pos[2] + 200.0f * cosf(a) };
        int k = (int)rnd(4);
        const char *c = (h->anim && h->anim_clip >= 0 && h->anim_clip < h->anim->clip_count) ? h->anim->clips[h->anim_clip].name : "?";
        fprintf(stderr, "[treffer] Bild %u Jack Art %d in %s t %.2f\n", (unsigned)kmyGetFrameCount(), k, c, h->anim_time);
        hero_hit_react(h, from, k == 3 ? 31.0f : k == 2 ? 26.0f : 4.0f, k);
    }
}

void enemy_watch_tick(int sim)
{
    fuzz_hits(sim);
    static int on = -1;
    if (on < 0) on = getenv("HH_ENEMY_WATCH") || getenv("HH_FUZZ");
    if (!on) return;
    if (!acm_play_active() && !(game_mode_tick_flags(game_mode_get()) & 0x20)) return;   /* (1928) they stand, nothing to count */
    int n = asb_enemy_spawn_count();
    if ((unsigned)kmyGetFrameCount() % 600u == 0) {        /* what it looks at, so that silence means something */
        int seen = 0, walk = 0;
        for (int i = 0; i < n && i < EW_MAX; i++) {
            const GameObject *o = asb_enemy_spawn_object(i);
            if (!o || !o->anim || !(o->flags & OBJ_FLAG_ACTIVE) || o->render_mode == 2 || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) continue;
            seen++;
            const char *c = o->anim->clips[o->anim_clip].name;
            if (strcasestr(c, "WALK") || strcasestr(c, "RUN")) walk++;
        }
        fprintf(stderr, "[gwache] Bild %u: %d Gegner, %d beobachtet, %d im Gang, Spiel %d Szene %d\n", (unsigned)kmyGetFrameCount(), n, seen, walk, sim, acm_play_active());
    }
    for (int i = 0; i < n && i < EW_MAX; i++) {
        EnemyWatch *w = &ew[i];
        const GameObject *o = asb_enemy_spawn_object(i);
        if (!sim || acm_play_active() || !o || !o->anim || !(o->flags & OBJ_FLAG_ACTIVE) || o->render_mode == 2 ||
            o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) { w->o = NULL; continue; }
        const char *c = o->anim->clips[o->anim_clip].name;
        int dead = asb_enemy_is_dead(i);
        {   /* HH_ENEMY_PIN=<i>, 99 = all: hold him in place, the watchdog's own test */
            static int pin = -2;
            if (pin == -2) { const char *e = getenv("HH_ENEMY_PIN"); pin = e ? atoi(e) : -1; }
            if ((i == pin || pin == 99) && w->o == o) { GameObject *m = (GameObject *)o; m->pos[0] = w->x; m->pos[2] = w->z; }
        }
        if (w->o == o && w->dead == dead) {
            float dx = o->pos[0] - w->x, dz = o->pos[2] - w->z, d = sqrtf(dx * dx + dz * dz);
            if (!(d < 45.0f * ew_scale())) ew_say(i, w, o, c, "Ortssprung", d);
            if (!(fabsf(o->pos[1] - w->y) < 60.0f)) ew_say(i, w, o, c, "Hoehensprung", o->pos[1] - w->y);
            if (dead && d > 25.0f) ew_say(i, w, o, c, "Toter bewegt sich", d);
            if (o->anim_clip != w->clip && w->once && !dead && ew_loop_ok(c) && w->clip >= 0 && w->clip < o->anim->clip_count && !o->anim_reverse) {
                /* (1929) a one-shot cut off by a gait or stand clip well before its end */
                const AoaClip *q = &o->anim->clips[w->clip];
                float len = q->fps > 0 ? (float)q->frame_count / (float)q->fps : 0.0f;
                if (len > 0.3f && w->t < 0.7f * len)
                    fprintf(stderr, "[gwache] Bild %u Gegner %d: %s bei %.2f von %.2f s ersetzt durch %s\n", (unsigned)kmyGetFrameCount(), i, q->name, w->t, len, c);
            }
            if (o->anim_clip != w->clip) w->loops = 0;
            else if (!o->anim_frozen && !o->anim_reverse && !o->anim_once && o->anim_time + 0.02f < w->t && !ew_loop_ok(c) && ++w->loops == 3)
                ew_say(i, w, o, c, "Aktionsclip als Schleife", 0.0f);
            /* on the spot: 120 frames of gait, pauses not counted (a blocked guard
             * gives up after about 50 and tries again), without leaving a 20 unit circle */
            int gait = !dead && !o->anim_frozen && (strcasestr(c, "WALK") || strcasestr(c, "RUN")) != 0;
            if (dead || fabsf(o->pos[0] - w->wx) + fabsf(o->pos[2] - w->wz) > 20.0f) { w->walk = 0; w->wx = o->pos[0]; w->wz = o->pos[2]; }
            else if (gait && ++w->walk == 120) ew_say(i, w, o, c, "laeuft auf der Stelle", 120.0f);
            const char *wt = getenv("HH_ENEMY_WATCH_TRACE");   /* =<n>, n > 1: every n frames, else 30; 0 = every frame */
            unsigned wn = wt ? (atoi(wt) == 1 ? 30u : atoi(wt) <= 0 ? 1u : (unsigned)atoi(wt)) : 0;
            if (wn && (unsigned)kmyGetFrameCount() % wn == 0)
                fprintf(stderr, "[gwache] . Bild %u Gegner %d %s t %.2f gefroren %d tot %d Gang %d Zaehler %d bei (%.1f, %.1f)\n", (unsigned)kmyGetFrameCount(), i, c, o->anim_time, o->anim_frozen, dead, gait, w->walk, o->pos[0], o->pos[2]);
            float gy; int s;
            int off = !dead && (!asw_ground_probe(o->pos[0], o->pos[1], o->pos[2], &gy, &s) || fabsf(gy - o->pos[1]) > 40.0f);
            w->off = off ? w->off + 1 : 0;
            if (w->off == 120) ew_say(i, w, o, c, "2 s ohne Boden unter den Fuessen", 0.0f);
        } else { w->loops = w->walk = w->off = 0; w->wx = o->pos[0]; w->wz = o->pos[2]; }
        w->o = o; w->x = o->pos[0]; w->y = o->pos[1]; w->z = o->pos[2]; w->t = o->anim_time; w->clip = o->anim_clip; w->dead = dead; w->once = o->anim_once && !o->anim_reverse;
    }
}

/* HH_OBJ_DUMP=<frame>[,<frame>...]: every object of the level, for comparing
 * a Continue with a fresh level. */
void obj_dump_tick(void)
{
    static const char *e = NULL; static int parsed = 0;
    if (!parsed) { parsed = 1; e = getenv("HH_OBJ_DUMP"); }
    if (!e || (long)kmyGetFrameCount() < atol(e)) return;
    ObjectManager *om = objman_get_global();
    for (int i = 0; om && i < om->count; i++) {
        const GameObject *o = om->slots[i];
        if (!o) continue;
        fprintf(stderr, "[obj] %u %d '%s' (%.0f, %.0f, %.0f) (%.2f, %.2f, %.2f) flags %x mode %d clip %d\n", (unsigned)atol(e), i, o->name,
                o->pos[0], o->pos[1], o->pos[2], o->rot[0], o->rot[1], o->rot[2], (unsigned)o->flags, o->render_mode, o->anim ? o->anim_clip : -1);
        if (getenv("HH_OBJ_DUMP_NODES") && o->aob_model) {   /* node names and drawn place, to match the DC's objects */
            const AOBModel *m = o->aob_model; int um = (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) != 0;
            fprintf(stderr, "[objn] %d|%d|%d|%.0f|%.0f|%.0f|%s|", i, (o->flags & OBJ_FLAG_VISIBLE) != 0, o->render_mode, um ? o->world_matrix[3] : o->pos[0],
                    um ? o->world_matrix[7] : o->pos[1], um ? o->world_matrix[11] : o->pos[2], o->name);
            for (int k = 0; k < m->node_count && k < 12; k++) fprintf(stderr, "%s;", m->nodes[k].name);
            fputc('\n', stderr);
        }
        {   /* HH_OBJ_DUMP_BONES=<name part>: parent, matrix flag and place of every node */
            const char *b = getenv("HH_OBJ_DUMP_BONES"); const AOBModel *m = o->aob_model;
            if (b && m && strcasestr(o->name, b)) for (int k = 0; k < m->node_count; k++) {
                const float *w = m->nodes[k].world_matrix, *l = m->nodes[k].local_matrix;
                fprintf(stderr, "[objb] %d Knoten %d '%s' Eltern %d Platz %d | Welt (%.1f, %.1f, %.1f) | lokal (%.1f, %.1f, %.1f)\n", i, k, m->nodes[k].name,
                        m->nodes[k].parent, k < AOB_MAX_BONE_SLOTS ? m->slot_to_node[k] : -1, w[3], w[7], w[11], l[3], l[7], l[11]);
            }
        }
    }
    e = strchr(e, ','); if (e) e++;
}
