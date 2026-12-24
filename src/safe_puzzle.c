/* (1746) safe_puzzle.c -- see safe_puzzle.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL2/SDL.h>

#include "safe_puzzle.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "camera_script.h"
#include "config.h"
#include "dc_rng.h"
#include "game_mode.h"
#include "hud_sprite.h"
#include "kamui2.h"
#include "locale.h"
#include "music_fade.h"
#include "pause_menu.h"
#include "object.h"
#include "player_control.h"
#include "positional_audio.h"
#include "ui_text.h"

enum { M_BACK, M_OFF, M_ON, M_PIN, M_CAMERA, M_RING, M_SELECT = M_RING + 9, M_COUNT = M_SELECT + 9 };
static struct { HudSpriteGroups g; int ok; } g_mod[M_COUNT];   /* 0x8c25afe8..b06c */
static unsigned g_tex[2][9];                      /* safe_1..9, safe_select_1..9 */

enum { OFF, MONITOR, LOCK };
static int   g_open, g_held, g_cursor, g_variant;
static int   g_code[9], g_ring[9], g_left[4][9];  /* 0x8c25af70 / af4c / af94 */
static float g_now, g_pan, g_tilt, g_zoom, g_vol; /* 0x8c25afdc / afe0 / afe4 / b074 */
static int   g_drone = -1, g_motor = -1;
static float g_plate[3];                         /* the dial plate API[401] set, for the test run */
static asb_script_t *g_waiter;
static int   g_slot = -1, g_auto, g_mode;        /* g_mode: game mode 0x16 while open */
static float g_auto_at;

static int sp_off(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SAFE_PUZZLE"); v = (e && e[0] == '0'); }
    return v;
}

void safe_puzzle_load(void)
{
    if (sp_off()) return;
    static const char *const lang[5] = { "", "_GERMAN", "_FRENCH", "_SPANISH", "_ITALIAN" };
    int l = g_config.language, got = 0;
    if (l < 0 || l > 4) l = 0;
    for (int i = 0; i < M_COUNT; i++) {
        char n[48];
        if (i == M_BACK)        snprintf(n, sizeof n, "SAFE_BACK");
        else if (i == M_OFF)    snprintf(n, sizeof n, "SAFE_CANCEL_OFF%s", lang[l]);
        else if (i == M_ON)     snprintf(n, sizeof n, "SAFE_CANCEL_ON%s", lang[l]);
        else if (i == M_PIN)    snprintf(n, sizeof n, "SAFE_PINNE");
        else if (i == M_CAMERA) snprintf(n, sizeof n, "CAMERA_INTERFACE");
        else if (i < M_SELECT)  snprintf(n, sizeof n, "SAFE_CIRCLE_%d", i - M_RING + 1);
        else                    snprintf(n, sizeof n, "SAFE_SELECT_%d", i - M_SELECT + 1);
        if (g_mod[i].ok) hud_sprite_free_groups(&g_mod[i].g);
        g_mod[i].ok = hud_sprite_load_groups(&g_mod[i].g, n);
        got += g_mod[i].ok != 0;
    }
    for (int i = 0; i < 9; i++) {
        char n[32];
        snprintf(n, sizeof n, "safe_%d", i + 1);        g_tex[0][i] = hud_sprite_named_texture(n);
        snprintf(n, sizeof n, "safe_select_%d", i + 1); g_tex[1][i] = hud_sprite_named_texture(n);
    }
    fprintf(stderr, "[safe] %d of %d puzzle models\n", got, M_COUNT);
}

static void make_code(int variant)                /* FUN_8c0ac4e4 */
{
    uint32_t keep = dc_rng_state();
    dc_srand((uint32_t)(variant * 40 + (signed char)asb_numbered_flag_query(30)));
    for (int i = 0; i < 9; i++) g_code[i] = dc_rand_range(0, 8);
    dc_srand(keep);
}

static void print9(const char *what, const int *v)
{
    fprintf(stderr, "[safe] %s", what);
    for (int i = 0; i < 9; i++) fprintf(stderr, " %d", v[i]);
    fprintf(stderr, "\n");
}

void safe_puzzle_show_code(struct GameObject *o, int variant)
{
    if (sp_off() || !o || !o->aob_model) return;
    int n = 0;
    make_code(variant);
    for (int i = 0; i < 9; i++) {
        char name[16];
        snprintf(name, sizeof name, "SYMBOL_%02d", i + 1);      /* sub-object i + 1 in both plates */
        n += aob_uvan_set_frame_by_name(o->aob_model, name, g_code[i]);
    }
    memcpy(g_plate, o->pos, sizeof g_plate);
    print9("code on the plate", g_code);
    fprintf(stderr, "[safe] variant %d, %d of 9 symbols set (%s)\n", variant, n, o->name);
}

static void open_mode(int mode, asb_script_t *s)
{
    const char *e = getenv("HH_SAFE_PUZZLE_AUTO");
    g_auto = !e ? 0 : strcmp(e, "win") == 0 ? 1 : strcmp(e, "lose") == 0 ? 2 : 3;
    g_auto_at = 0.5f;
    g_now = 0.0f; g_held = 1;                     /* 0x8c25af40 = 1 = free; the opening press is still down here */
    g_open = mode;
    g_waiter = s; g_slot = s->stack_top;
    player_control_set(0);
    g_mode = game_mode_push_hook(0x205);
}

int safe_puzzle_monitor(asb_script_t *s)
{
    if (sp_off() || g_open) return 0;
    open_mode(MONITOR, s);
    g_pan = g_tilt = g_zoom = g_vol = 0.0f;
    music_fade_to(0, 0.4f, 15);                   /* FUN_8c09ff7e: half a second */
    g_drone = pos_audio_emitter_start("Puzzles\\Camera\\drone_Loop", 0, 0, 0, 0, 0, 0.65f, 1, 0);
    g_motor = pos_audio_emitter_start("Puzzles\\Camera\\Move_Camera_Loop", 0, 0, 0, 0, 0, 0.8f, 1, 0);
    if (g_motor >= 0) pos_audio_set_volume(g_motor, 1, 0.0f);
    fprintf(stderr, "[safe] monitor on\n");
    return 1;
}

int safe_puzzle_lock(asb_script_t *s, int variant)
{
    if (sp_off() || g_open || variant < 0 || variant > 3) return 0;
    open_mode(LOCK, s);
    g_variant = variant; g_cursor = 0;
    memcpy(g_ring, g_left[variant], sizeof g_ring);
    make_code(variant);
    print9("lock opened, code", g_code);
    return 1;
}

int safe_puzzle_blocks(asb_script_t *s) { return g_open && s == g_waiter; }

static void shut(void)
{
    if (g_open == MONITOR) {
        if (g_drone >= 0) pos_audio_emitter_free(g_drone);
        if (g_motor >= 0) pos_audio_emitter_free(g_motor);
        g_drone = g_motor = -1;
        music_fade_to(0, 1.0f, 15);               /* FUN_8c09ffa2 */
        camera_script_aim(0, 0.0f, 0.0f, 0.0f);
    } else if (g_open == LOCK)
        memcpy(g_left[g_variant], g_ring, sizeof g_ring);
    g_open = OFF; g_waiter = NULL; g_slot = -1;
    game_mode_pop(g_mode);
    player_control_set(1);
}

static void finish(int answer)
{
    if (g_waiter && g_slot >= 0 && g_slot < g_waiter->stack_top)
        g_waiter->stack[g_slot] = (uint64_t)(uint32_t)answer;
    fprintf(stderr, "[safe] over -> %d\n", answer);
    shut();
}

static int key(int sc) { return g_input.keys[sc] != 0; }
static int pad(int b)  { return (g_input.gp_buttons & (1u << b)) != 0; }
static void sound(const char *n) { pos_audio_emitter_start(n, 0, 0, 0, 0, 0, 1.0f, 0, 0); }

static void monitor_tick(float dt, float x, float y, int out, int in, int back)
{
    float G = dt * 30.0f, sum = fabsf(x) + fabsf(y);
    if (g_auto) {                                 /* turn to the plate, zoom in on it, leave */
        float eye[3], up[3];
        x = y = 0.0f; out = in = 0; sum = 0.0f;
        if (g_now > 1.0f && camera_view_eye_up(eye, up)) {
            float dx = g_plate[0] - eye[0], dy = g_plate[1] - eye[1], dz = g_plate[2] - eye[2];
            float ex = remainderf(atan2f(dx, dz) - (g_pan + 2.67f), 6.2831853f);
            float ey = (1.45f - g_tilt) - atan2f(-dy, hypotf(dx, dz));
            x = ex > 0.04f ? 1.0f : ex < -0.04f ? -1.0f : ex * 25.0f;
            y = ey > 0.04f ? 1.0f : ey < -0.04f ? -1.0f : ey * 25.0f;
            sum = fabsf(x) + fabsf(y);
        }
        in = g_now > 5.0f && g_now < 9.0f;
        back = g_now > 10.0f;
    }
    if (out) { g_zoom -= 0.4f * G; sum += 0.07f; }
    if (in)  { g_zoom += 0.4f * G; sum += 0.07f; }
    if (g_zoom < 0.0f)  g_zoom = 0.0f;
    if (g_zoom > 95.0f) g_zoom = 95.0f;
    g_vol += (sum > 0.005f ? sum : -0.15f) * G;
    if (g_vol < 0.0f) g_vol = 0.0f;
    if (g_vol > 0.5f) g_vol = 0.5f;
    if (g_motor >= 0) pos_audio_set_volume(g_motor, 1, g_vol * 2.0f);
    float focal = 280.0f + g_zoom * g_zoom, k = 280.0f / focal * 0.04f * G;
    g_tilt += y * k;                              /* up = look up */
    g_pan  += x * k;
    if (g_tilt < 0.0f) g_tilt = 0.0f;
    if (g_tilt > 0.8f) g_tilt = 0.8f;
    if (g_pan < 0.0f)  g_pan = 0.0f;
    if (g_pan > 1.9f)  g_pan = 1.9f;
    camera_script_aim(1, 1.45f - g_tilt, g_pan + 2.67f, 2.0f * atanf(320.0f / focal));
    if (back) { sound("Menu\\InputCancel"); finish(1); }
}

static void lock_tick(int dx, int dy, int ok, int back)
{
    if (g_auto && g_now >= g_auto_at) {
        int want = 9;                             /* the first ring that is off, else CANCEL */
        g_auto_at = g_now + 0.12f;
        if (g_held) { dx = dy = ok = back = 0; }
        else {
            for (int i = 8; i >= 0; i--) if (g_ring[i] != g_code[i]) want = i;
            if (g_auto != 1 && g_now > 4.0f) want = 9;
            if (g_cursor == want) ok = 1;
            else if (want == 9) dy = 1;
            else dx = g_cursor < want ? 1 : -1;
        }
    } else if (g_auto) return;

    if (back) { sound("Menu\\InputCancel"); finish(0); return; }
    if (dx && dy) dx = dy = 0;
    int any = dx || dy || ok;
    if (g_held) dx = dy = ok = 0;                 /* one step per press */
    g_held = any;
    if (dx) sound("Menu\\InputHorizontal");
    if (dy) sound("Menu\\InputVertical");
    if (ok) sound("Menu\\InputOk");
    if (dx) {
        g_cursor += dx;
        if (g_cursor > 0) g_cursor %= 9;
        while (g_cursor < 0) g_cursor += 9;
    }
    if (dy) g_cursor = g_cursor < 9 ? 9 : 3;
    if (ok) {
        if (g_cursor >= 9) { finish(0); return; }
        g_ring[g_cursor] = (g_ring[g_cursor] + 1) % 9;
    }
    if (memcmp(g_ring, g_code, sizeof g_ring) == 0) finish(1);
}

void safe_puzzle_tick(float dt)
{
    if (!g_open) return;
    g_now += dt;
    float x = fabsf(g_input.gp_left_x) > 0.15f ? g_input.gp_left_x : 0.0f;
    float y = fabsf(g_input.gp_left_y) > 0.15f ? -g_input.gp_left_y : 0.0f;
    int l = key(SDL_SCANCODE_LEFT)  || key(SDL_SCANCODE_A) || pad(SDL_CONTROLLER_BUTTON_DPAD_LEFT);
    int r = key(SDL_SCANCODE_RIGHT) || key(SDL_SCANCODE_D) || pad(SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    int u = key(SDL_SCANCODE_UP)    || key(SDL_SCANCODE_W) || pad(SDL_CONTROLLER_BUTTON_DPAD_UP);
    int d = key(SDL_SCANCODE_DOWN)  || key(SDL_SCANCODE_S) || pad(SDL_CONTROLLER_BUTTON_DPAD_DOWN);
    int ok = key(SDL_SCANCODE_E) || key(SDL_SCANCODE_RETURN) || pad(SDL_CONTROLLER_BUTTON_A);
    int in = key(SDL_SCANCODE_Q) || pad(SDL_CONTROLLER_BUTTON_X);
    int back = key(SDL_SCANCODE_BACKSPACE) || pad(SDL_CONTROLLER_BUTTON_B);
    if (g_open == MONITOR) {
        /* the DC pans with the stick only; keys and D-pad stand in for it */
        if (l) x = -1.0f;
        if (r) x = 1.0f;
        if (u) y = 1.0f;
        if (d) y = -1.0f;
        if (g_held) { if (ok) ok = 0; else g_held = 0; }   /* the press that switched it on */
        monitor_tick(dt, x, y, ok, in, back);
    } else
        lock_tick((r || x > 0.5f) ? 1 : (l || x < -0.5f) ? -1 : 0, u || d || fabsf(y) > 0.5f, ok, back);
}

static void ring(int model, int kind, int symbol, unsigned argb)
{
    HudSpriteGroups *g = &g_mod[model].g;
    if (g->ngroups > 0 && g_tex[kind][8 - symbol]) g->group[0].tex = g_tex[kind][8 - symbol];
    hud_model_2d_scaled(g, -10.0f, 0.0f, 1.0f, argb);
}

static void text_right(const char *t, int x, int y)
{
    if (t) ui_text_draw_now("Font_EstileSmall", x - (int)ui_text_measure("Font_EstileSmall", t), y, 0xffffffffu, t);
}

void safe_puzzle_draw(void)
{
    if (!g_open) return;
    if (g_open == MONITOR) {
        hud_model_2d_scaled(&g_mod[M_CAMERA].g, 0.0f, 0.0f, 1.0f, 0xffffffffu);
        const char *t = locale_table_row("STRING_COLLECTION", 56);
        if (t) ui_text_draw_now("Font_EstileSmall", 98, 410, 0xffffffffu, t);
        text_right(locale_table_row("STRING_COLLECTION", 121), 555, 293);
        text_right(locale_table_row("STRING_COLLECTION", 120), 555, 353);
        text_right(locale_table_row("STRING_COLLECTION", 2), 555, 410);
        return;
    }
    hud_model_2d_scaled(&g_mod[M_BACK].g, 0.0f, 0.0f, 1.0f, 0xffffffffu);      /* depth 1.3 */
    hud_model_2d_scaled(&g_mod[M_PIN].g, -10.0f, 0.0f, 1.0f, 0xffffffffu);     /* 1.275 */
    hud_model_2d_scaled(&g_mod[M_OFF].g, -70.0f, 0.0f, 1.0f, 0xffffffffu);     /* 1.2 */
    for (int i = 0; i < 9; i++) ring(M_RING + i, 0, g_ring[i], 0xffffffffu);   /* 1.15 */
    if (g_cursor < 9) {                                                        /* 1.05 */
        unsigned a = (unsigned)(180.0f + 50.0f * cosf(3.0f * g_now));
        ring(M_SELECT + g_cursor, 1, g_ring[g_cursor], (a << 24) | 0xffffffu);
    } else
        hud_model_2d_scaled(&g_mod[M_ON].g, -70.0f, 0.0f, 1.0f, 0xffffffffu);
    const char *t = locale_table_row("STRING_COLLECTION", 119);
    if (t) ui_text_draw_now("Font_Estile", 75, 140, 0xffffffffu, t);
}

void safe_puzzle_reset(void)
{
    if (g_open) shut();
}

/* (1881) the script is about to be freed */
void safe_puzzle_forget_script(const struct asb_script *s) { if (g_waiter == s) g_waiter = NULL; }
