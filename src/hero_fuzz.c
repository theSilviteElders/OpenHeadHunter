/* hero_fuzz.c -- see hero_fuzz.h */
#include "hero_fuzz.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <SDL2/SDL.h>

#include "object.h"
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
    static int on = -1; static long from = 700;
    if (on < 0) {
        const char *e = getenv("HH_FUZZ"); long seed = 0;
        on = e && sscanf(e, "%ld:%ld", &seed, &from) >= 1;
        s_rng = (uint32_t)seed * 2654435761u + 1u;
    }
    if (!on || frame < from) return 0;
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

void hero_watch_tick(const GameObject *h, int sim)
{
    static int on = -1;
    if (on < 0) on = getenv("HH_HERO_WATCH") || getenv("HH_FUZZ");
    if (!on || !h || !h->anim || h->anim_clip < 0 || h->anim_clip >= h->anim->clip_count) return;
    static float px, py, pz, pyaw, pt; static int pclip = -1, have = 0, loops = 0;
    const char *c = h->anim->clips[h->anim_clip].name;
    int free_play = sim && !acm_play_active() && !player_death_active() && !hero_action_active();
    static const GameObject *ph = NULL;
    if (h != ph) { ph = h; have = 0; loops = 0; }          /* another level */
    if (!free_play) { have = 0; loops = 0; return; }
    unsigned f = (unsigned)kmyGetFrameCount();
    int gait = !strncasecmp(c, "STAND", 5) || !strncasecmp(c, "WALK", 4) || !strncasecmp(c, "RUN", 3) || !strncasecmp(c, "STRAFE", 6) ||
               !strncasecmp(c, "CROUCH_STAND", 12) || !strncasecmp(c, "CROUCH_WAL", 10) || !strncasecmp(c, "CROUCHSTAND", 11);
    if (have) {
        if (h->anim_clip == pclip && !h->anim_frozen && !h->anim_reverse && h->anim_time + 0.02f < pt && !gait) {
            if (++loops == 2) { fprintf(stderr, "[wache] Bild %u: Aktionsclip %s laeuft als Schleife\n", f, c); state_line(h, c); }
        }
        if (h->anim_clip != pclip) loops = 0;
        float dx = h->pos[0] - px, dz = h->pos[2] - pz, d = sqrtf(dx * dx + dz * dz);
        if (!(d < 40.0f)) { fprintf(stderr, "[wache] Bild %u: Ortssprung %.0f\n", f, d); state_line(h, c); }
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
    if (f / 1800u != said) { said = f / 1800u; fprintf(stderr, "[wache] Bild %u laeuft, bei (%.0f, %.0f, %.0f) %s\n", f, h->pos[0], h->pos[1], h->pos[2], c); }
    px = h->pos[0]; py = h->pos[1]; pz = h->pos[2]; pyaw = h->rot[1]; pt = h->anim_time; pclip = h->anim_clip; have = 1;
}
