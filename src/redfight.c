/* (1740) redfight.c -- see redfight.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL2/SDL.h>

#include "redfight.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "acm_play.h"
#include "object.h"
#include "hud_sprite.h"
#include "kamui2.h"
#include "positional_audio.h"
#include "projectile.h"
#include "ui_text.h"

int asb_acm_load(const char *name);          /* asb_api.c, the loader of API[430] */
int asb_get_player_slot(void);

enum { RF_L = 3, RF_LEFT = 4, RF_RIGHT = 5, RF_A = 6 };
enum { RF_IDLE, RF_FIGHT, RF_DIE, RF_WIN };

static const float k_start[4] = { 8.3333f, 9.6667f, 10.6667f, 11.6667f };  /* 0x8c13e6e0 */
static const float k_end[4]   = { 9.1f,   10.4333f, 11.4333f, 12.4333f };  /* 0x8c13e6f0 */
static const float k_shot[4]  = { 9.2333f, 10.5f,   11.4333f, 99999.0f };  /* 0x8c13e700 */
static const int   k_key[4]   = { RF_LEFT, RF_RIGHT, RF_L, RF_A };      /* 0x8c13e710 */
static const float k_gun[3]   = { -53308.0f, 145.0f, 33940.0f };           /* 0x8c13e720 */
static const float k_aim[3]   = { -53298.0f, 120.0f, 33100.0f };           /* 0x8c13e72c */

static int g_h[3] = { -1, -1, -1 };           /* 0x8c25f238 / f240 / f23c */
static struct { HudSpriteGroups g; int ok; } g_mod[4];   /* 0x8c25f244.. : L, left, right, A */
static int g_state, g_lost, g_prompt, g_prev, g_last, g_shots;
static float g_sec;
static asb_script_t *g_waiter;
static int g_slot = -1;

static int rf_off(void)                      /* HH_REDFIGHT=0: the old stub */
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_REDFIGHT"); v = (e && e[0] == '0'); }
    return v;
}

void redfight_load(void)
{
    static const char *const sc[3] = { "Lab_RedFight", "Lab_RedFightDie", "Lab_RedFightWin" };
    static const char *const md[4] = { "REDWOOD_ARROW_DOWN", "REDWOOD_ARROW_LEFT",
                                       "REDWOOD_ARROW_RIGHT", "REDWOOD_BUTTON_A" };
    if (rf_off()) return;
    for (int i = 0; i < 3; i++) g_h[i] = asb_acm_load(sc[i]);
    for (int i = 0; i < 4; i++) {
        if (g_mod[i].ok) hud_sprite_free_groups(&g_mod[i].g);
        g_mod[i].ok = hud_sprite_load_groups(&g_mod[i].g, md[i]);
    }
    fprintf(stderr, "[redfight] scenes %d/%d/%d, button models %d%d%d%d\n", g_h[0], g_h[1], g_h[2],
            g_mod[0].ok, g_mod[1].ok, g_mod[2].ok, g_mod[3].ok);
}

static int pad(int b) { return (g_input.gp_buttons & (1u << b)) != 0; }
static int key(int k) { return g_input.keys[k] != 0; }

static void read_buttons(void)
{
    /* HH_REDFIGHT_AUTO=win presses each button in its window, =<n> only the
     * first n of them */
    static int aut = -2;
    if (aut == -2) {
        const char *e = getenv("HH_REDFIGHT_AUTO");
        aut = !e ? -1 : e[0] == 'w' ? 4 : atoi(e);
    }
    /* pad 1 = the left trigger: the model is called arrow_down but shows an L */
    if (key(SDL_SCANCODE_X) || key(SDL_SCANCODE_L) || g_input.gp_trigger_l > 0.5f) g_last = RF_L;
    if (key(SDL_SCANCODE_LEFT)  || key(SDL_SCANCODE_A) || pad(SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || g_input.gp_left_x < -0.5f) g_last = RF_LEFT;
    if (key(SDL_SCANCODE_RIGHT) || key(SDL_SCANCODE_D) || pad(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || g_input.gp_left_x >  0.5f) g_last = RF_RIGHT;
    if (key(SDL_SCANCODE_E) || pad(SDL_CONTROLLER_BUTTON_A)) g_last = RF_A;
    if (aut >= 0 && g_prompt)
        for (int i = 0; i < aut && i < 4; i++) if (k_key[i] == g_prompt) g_last = g_prompt;
}

/* FUN_8c0c2e70 */
static int hook_fight(float t)
{
    int now = 0;
    g_sec = t;
    for (int i = 0; i < 4; i++)
        if (t > k_start[i] && k_end[i] > t) now = k_key[i];
    if (g_shots < 4 && t > k_shot[g_shots]) {
        float d[3] = { k_aim[0] - k_gun[0], k_aim[1] - k_gun[1], k_aim[2] - k_gun[2] };
        /* descriptor 0x8c13e738 = row 0 (trail, damage 10, speed 210, range 13000) */
        const ProjDescriptor *pd = projectile_descriptor(0);
        int p = projectile_spawn_desc(k_gun, d, 0, 10.0f, 13000.0f / (pd->speed * PROJ_DESC_SPEED_SCALE),
                                      1, 0.0f, -1);
        fprintf(stderr, "[redfight] %.2f s: shot %d -> projectile %d\n", t, g_shots, p);
        g_shots++;
    }
    if (now != g_prompt && now) fprintf(stderr, "[redfight] %.2f s: button %d wanted\n", t, now);
    g_prompt = now;
    read_buttons();
    if (g_prev && !now) {
        fprintf(stderr, "[redfight] %.2f s: window %d closed, last button %d -> %s\n", t, g_prev, g_last,
                g_last == g_prev ? "passed" : "LOST");
        if (g_last != g_prev) { g_lost = 1; return 0; }
        g_last = 0;
    }
    g_prev = now;
    return 1;
}

static GameObject *hero(void)
{
    ObjectManager *m = objman_get_global();
    int s = asb_get_player_slot();
    return (m && s >= 0) ? objman_get(m, s) : NULL;
}

/* FUN_8c0c32d0: hero yaw (ctx+0x8c, +0x88) = pi, matrix rebuilt */
static int hook_die(float t) { (void)t; GameObject *h = hero(); if (h) h->rot[1] = 3.14159265f; return 1; }
/* FUN_8c0c3328 */
static int hook_win(float t) { (void)t; return 1; }

int redfight_start(asb_script_t *s)
{
    if (rf_off() || g_h[0] < 0 || g_state != RF_IDLE) return 0;
    g_lost = g_prompt = g_prev = g_last = g_shots = 0;      /* 0x8c25f254..f260 */
    g_sec = 0.0f;
    acm_play_set_hook(hook_fight);
    if (acm_play_start(g_h[0]) != 0) { acm_play_set_hook(NULL); return 0; }
    g_state = RF_FIGHT;
    g_waiter = s;
    g_slot = s->stack_top;                   /* where the caller pushes its placeholder */
    return 1;
}

int redfight_blocks(asb_script_t *s) { return g_state != RF_IDLE && s == g_waiter; }

static void finish(int answer)
{
    if (g_waiter && g_slot >= 0 && g_slot < g_waiter->stack_top)
        g_waiter->stack[g_slot] = (uint64_t)(uint32_t)answer;
    fprintf(stderr, "[redfight] over -> %d\n", answer);
    g_state = RF_IDLE; g_waiter = NULL; g_slot = -1;
}

void redfight_tick(void)
{
    if (g_state == RF_IDLE || acm_play_active()) return;
    g_prompt = 0;
    if (g_state == RF_FIGHT) {
        if (g_lost) {
            acm_play_set_hook(hook_die);
            /* 0x8c0c3376..0x8c0c33a8: groups 1, 32, 10 of the sound cache */
            pos_audio_emitter_start("Weapons\\Phat4_Shot",     0, 0, 0, 0, 0, 0.5f, 0, 0);
            pos_audio_emitter_start("Hero\\JackHit4",          0, 0, 0, 0, 0, 0.4f, 0, 0);
            pos_audio_emitter_start("Weapons\\BulletRicohet4", 0, 0, 0, 0, 0, 1.0f, 0, 0);
        } else acm_play_set_hook(hook_win);
        g_state = g_lost ? RF_DIE : RF_WIN;
        if (acm_play_start(g_h[g_lost ? 1 : 2]) == 0) return;
    }
    if (g_state == RF_DIE) {
        acm_play_set_hook(NULL);             /* 0x8c0c33da; after a win the hook stays */
        hook_die(0.0f);
    }
    finish(g_state == RF_WIN);
}

void redfight_draw(void)
{
    if (g_state != RF_FIGHT || !g_prompt || !acm_play_active()) return;
    int i = g_prompt - RF_L;                 /* 3 L, 4 left, 5 right, 6 A */
    if (!g_mod[i].ok) return;
    int a = (int)(sinf(g_sec * 25.0f) * 100.0f + 100.0f);
    hud_model_2d_scaled(&g_mod[i].g, 0.0f, 0.0f, 1.0f, ((unsigned)(a & 0xff) << 24) | 0xffffffu);
}

void redfight_reset(void)
{
    if (g_state != RF_IDLE) acm_play_stop();
    g_state = RF_IDLE; g_waiter = NULL; g_slot = -1; g_prompt = 0;
    acm_play_set_hook(NULL);                 /* FUN_8c049c14 */
    g_h[0] = g_h[1] = g_h[2] = -1;
}

/* (1881) the script is about to be freed */
void redfight_forget_script(const struct asb_script *s) { if (g_waiter == s) g_waiter = NULL; }
