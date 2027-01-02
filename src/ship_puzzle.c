/* (1745) ship_puzzle.c -- see ship_puzzle.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <SDL2/SDL.h>

#include "ship_puzzle.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "config.h"
#include "dc_rng.h"
#include "game_mode.h"
#include "hud_sprite.h"
#include "kamui2.h"
#include "locale.h"
#include "pause_menu.h"
#include "player_control.h"
#include "positional_audio.h"
#include "ui_text.h"

enum { M_BACK, M_OFF, M_ON, M_SELECT, M_FLASH, M_COUNT };
static struct { HudSpriteGroups g; int ok; } g_mod[M_COUNT];   /* 0x8c25af1c..af2c */

static int   g_open, g_move, g_cursor, g_pick[5], g_sample[5];
static float g_now, g_last_input, g_picked;      /* 0x8c147b28 / 0x8c25aee8 / aeec */
static asb_script_t *g_waiter;
static int   g_slot = -1, g_auto, g_mode;        /* g_mode: game mode 0x16 while open */
static float g_auto_at;

static int sp_off(void)                          /* HH_SHIP_PUZZLE=0: the old stub */
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SHIP_PUZZLE"); v = (e && e[0] == '0'); }
    return v;
}

void ship_puzzle_load(void)
{
    if (sp_off()) return;
    static const char *const lang[5] = { "", "_GERMAN", "_FRENCH", "_SPANISH", "_ITALIAN" };
    int l = g_config.language;
    if (l < 0 || l > 4) l = 0;
    char off[48], on[48];
    snprintf(off, sizeof off, "SHIP_CANCEL_OFF%s", lang[l]);
    snprintf(on, sizeof on, "SHIP_CANCEL_ON%s", lang[l]);
    const char *n[M_COUNT] = { "SHIP_BACK", off, on, "SHIP_SELECT", "SHIP_SELECT_FLASH" };
    int got = 0;
    for (int i = 0; i < M_COUNT; i++) {
        if (g_mod[i].ok) hud_sprite_free_groups(&g_mod[i].g);
        g_mod[i].ok = hud_sprite_load_groups(&g_mod[i].g, n[i]);
        got += g_mod[i].ok != 0;
    }
    fprintf(stderr, "[ship] %d of %d puzzle models\n", got, M_COUNT);
}

static void new_round(void)                      /* FUN_8c0ab934 */
{
    for (int i = 0; i < 5; i++) { g_pick[i] = -1; g_sample[i] = dc_rand_range(0, 2); }
    fprintf(stderr, "[ship] sample %d %d %d %d %d\n", g_sample[0], g_sample[1], g_sample[2], g_sample[3], g_sample[4]);
}

static int matches(void)                         /* FUN_8c0abca8 */
{
    int a[3] = { 0 }, b[3] = { 0 };
    for (int i = 0; i < 5; i++) { a[g_sample[i]]++; b[g_pick[i]]++; }
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

static void sound(const char *n) { pos_audio_emitter_start(n, 0, 0, 0, 0, 0, 1.0f, 0, 0); }

int ship_puzzle_start(asb_script_t *s)
{
    if (sp_off() || g_open) return 0;
    const char *e = getenv("HH_SHIP_PUZZLE_AUTO");   /* win = solves it; lose = picks 0 only, then CANCEL */
    g_auto = !e ? 0 : (strcmp(e, "win") == 0 ? 1 : 2);
    g_now = 0.0f; g_last_input = 0.0f; g_picked = -1.0f;
    g_auto_at = 0.5f;
    g_move = 1; g_cursor = 1;
    g_open = 1;
    g_waiter = s; g_slot = s->stack_top;         /* where the caller pushes its placeholder */
    player_control_set(0);
    g_mode = game_mode_push_hook(0x205);
    new_round();
    return 1;
}

int ship_puzzle_blocks(asb_script_t *s) { return g_open && s == g_waiter; }

static void finish(int answer)
{
    if (g_waiter && g_slot >= 0 && g_slot < g_waiter->stack_top)
        g_waiter->stack[g_slot] = (uint64_t)(uint32_t)answer;
    fprintf(stderr, "[ship] over -> %d\n", answer);
    g_open = 0; g_waiter = NULL; g_slot = -1;
    game_mode_pop(g_mode);
    player_control_set(1);
}

static int key(int sc) { return g_input.keys[sc] != 0; }
static int pad(int b)  { return (g_input.gp_buttons & (1u << b)) != 0; }

void ship_puzzle_tick(float dt)
{
    if (!g_open) return;
    g_now += dt;
    int dx = 0, dy = 0, ok = 0, back = 0;
    if (key(SDL_SCANCODE_LEFT)  || key(SDL_SCANCODE_A) || pad(SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || g_input.gp_left_x < -0.5f) dx = -1;
    if (key(SDL_SCANCODE_RIGHT) || key(SDL_SCANCODE_D) || pad(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || g_input.gp_left_x >  0.5f) dx = 1;
    if (key(SDL_SCANCODE_UP) || key(SDL_SCANCODE_DOWN) || fabsf(g_input.gp_left_y) > 0.5f) dy = 1;   /* holds the repeat, does nothing else */
    ok   = key(SDL_SCANCODE_E) || key(SDL_SCANCODE_RETURN) || pad(SDL_CONTROLLER_BUTTON_A);
    back = key(SDL_SCANCODE_BACKSPACE) || pad(SDL_CONTROLLER_BUTTON_B);

    if (g_auto && g_now - g_picked > 1.0f && g_now >= g_auto_at) {
        int n = 0, want = 3;
        while (n < 5 && g_pick[n] != -1) n++;
        if (n < 5) want = g_auto == 1 ? g_sample[n] : 0;
        else if (g_auto == 1 || g_cursor != 3) want = -1;        /* the check comes by itself */
        if (g_auto == 2 && n == 0 && g_now > 12.0f) want = 3;
        g_auto_at = g_now + 0.5f;
        if (want >= 0) { if (g_cursor < want) dx = 1; else if (g_cursor > want) dx = -1; else ok = 1; }
    }

    if (back) { sound("Menu\\InputCancel"); finish(0); return; }
    if (ok) sound("Menu\\InputOk");
    int any = dx || dy || ok;
    if (!g_move) dx = ok = 0;                    /* 0x8c0abfce */
    if (any && g_now - g_last_input < 0.35f) g_move = 0;
    else { g_move = 1; g_last_input = g_now; }
    if (dx) sound("Menu\\InputHorizontal");

    if (g_now - g_picked <= 1.0f) return;
    if (g_pick[4] != -1) {
        if (matches()) { finish(1); return; }
        new_round();
    }
    if (dx) g_cursor = (g_cursor + dx + 4) % 4;
    if (ok) {
        if (g_cursor == 3) { finish(0); return; }
        int n = 0;
        while (g_pick[n] != -1) n++;
        g_pick[n] = g_cursor;
        sound("Puzzles\\Chemicals\\bubble");
        g_picked = g_now;
    }
}

static void part(const char *obj)                /* one sub-object of ship_back */
{
    HudSpriteGroups v = g_mod[M_BACK].g;
    v.ngroups = 0;
    for (int i = 0; i < g_mod[M_BACK].g.ngroups; i++)
        if (strcasecmp(g_mod[M_BACK].g.group[i].objname, obj) == 0)
            v.group[v.ngroups++] = g_mod[M_BACK].g.group[i];
    hud_model_2d_scaled(&v, 0.0f, 0.0f, 1.0f, 0xffffffffu);
}

static void column(float x, const int *p, float grow)   /* FUN_8c0ab9a8 */
{
    float c[3] = { 0 }, h = 0.0f;
    int n = 0;
    for (; n < 5 && p[n] != -1; n++) { c[p[n]] += 1.0f; h += 1.0f; }
    if (n && grow < 0.9999f) { c[p[n - 1]] += grow - 1.0f; h += grow - 1.0f; }
    if (h <= 0.0f) return;
    int vw = 640, vh = 480;
    float ox, oy, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, 0.0f, 0.0f, PM_ALIGN_L, 0.0f, &ox, &oy, &sc);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_TEXTURE_2D);
    glColor4ub((unsigned char)(c[0] * 255.0f / h), (unsigned char)(c[1] * 255.0f / h),
               (unsigned char)(c[2] * 255.0f / h), 255);
    float x0 = ox + x * sc, x1 = ox + (x + 29.0f) * sc, y0 = oy + (318.0f - 20.0f * h) * sc, y1 = oy + 318.0f * sc;
    glBegin(GL_QUADS);
    glVertex2f(x0, y0); glVertex2f(x1, y0); glVertex2f(x1, y1); glVertex2f(x0, y1);
    glEnd();
    glColor4ub(255, 255, 255, 255);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void ship_puzzle_draw(void)
{
    if (!g_open) return;
    float el = g_now - g_picked;
    part("ship_back");                           /* depth 1.2 */
    /* (2094) The columns go straight to the strip function *0x8c1899f4 with the
     * raw depth 1.15, where larger is nearer; the models' depths come out as
     * 1 / z (1.1 -> 0.91).  So the fill lies OVER the frame and its tick marks
     * (video 12500 s).  HH_SHIP_FILL_OLD=1 = alt: under them. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_SHIP_FILL_OLD"); old = e && e[0] == '1'; }
    for (int k = 0; k < 2; k++) {
        if ((k == 0) == old) {
            column(168.0f, g_pick, el > 1.0f ? 1.0f : el);
            column(218.0f, g_sample, 1.0f);
        } else {
            part("ship_frame");
            part("ship_frame01");
        }
    }
    if (g_cursor < 3) {
        float x = 49.0f * (float)g_cursor;
        hud_model_2d_scaled(&g_mod[M_OFF].g, 0.0f, 112.0f, 1.0f, 0xffffffffu);
        hud_model_2d_scaled(&g_mod[M_SELECT].g, x, 117.0f, 1.0f, 0xffffffffu);      /* 1.05 */
        if (el < 1.0f) {                         /* 1.025, alpha 0.6 - 0.4 cos(6 pi t) */
            unsigned a = (unsigned)((0.6f - 0.4f * cosf(18.849556f * el)) * 255.0f);
            hud_model_2d_scaled(&g_mod[M_FLASH].g, x, 117.0f, 1.0f, (a << 24) | 0xffffffu);
        }
    } else
        hud_model_2d_scaled(&g_mod[M_ON].g, 0.0f, 112.0f, 1.0f, 0xffffffffu);
    const char *t = locale_table_row("STRING_COLLECTION", 118);
    if (t) ui_text_draw_now("Font_Estile", 100, 150, 0xffffffffu, t);
}

void ship_puzzle_reset(void)
{
    if (g_open) { game_mode_pop(g_mode); player_control_set(1); }
    g_open = 0; g_waiter = NULL; g_slot = -1;
}

/* (1881) the script is about to be freed */
void ship_puzzle_forget_script(const struct asb_script *s) { if (g_waiter == s) g_waiter = NULL; }
