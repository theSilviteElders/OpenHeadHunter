/* (988) BANKHACK an API[398]: Blockieren, Eingabe, Zeichnen.
 *
 * Blockieren wie choice_menu.c / interaction_mode.c: das rufende Skript
 * haelt mit einem Platzhalter auf dem Stapel an, das Ergebnis (G_8c25aed0)
 * wird beim Ende hineingeschrieben; der Spieler steht still.
 *
 * Eingabe: Satz 12 der DC -- Kreuz/Stick bewegen den Cursor (je Druck ein
 * Feld, G_8c25aec4 verlangt Loslassen), A/B/X/Y (Achsen 2/3/4/5) setzen
 * die Werte 0/1/2/3.  Tastatur: Pfeile, 1-4.
 *
 * ZEICHNEN IST PORT-ERSATZ.  Die DC zeigt die Felder als 3D-Kaesten
 * (puzzle_bank_box) in einem Tunnel (puzzle_bank_tunnel) mit eigener
 * Kamerafahrt (FUN_8c0a9930/FUN_8c0a981c).  Hier ein 2D-Gitter mit den
 * vier Werten als Tastenfarben, Zeit und Versuchen -- bis zum 3D-Schritt.
 *
 * HH_BANKHACK_AUTO=play     spielt fehlerfrei (Laeufe ohne Spieler)
 * HH_BANKHACK_AUTO=<0|1|2>  endet sofort mit diesem Ergebnis
 * HH_API398=0               alter Stummel (gibt 0 zurueck)              */
#include "bankhack_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <SDL2/SDL.h>

#include "bankhack.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "player_control.h"
#include "ui_text.h"
#include "positional_audio.h"
#include "acm_play.h"
#include "kamui2.h"

static struct {
    int    open;
    struct asb_script *waiter;
    int    slot;
    int    autoplay;       /* 1 = fehlerfreier Spieler */
    int    prev_dx, prev_dy, prev_btn;
    long   frames;
} g_ui;

int asb_script_is_blocked_chain(struct asb_script *s) __attribute__((weak));

int bankhack_ui_blocks(struct asb_script *s)
{
    return g_ui.open && s && s == g_ui.waiter;
}

static int bh_block_fn(asb_script_t *s)
{
    if (bankhack_ui_blocks(s)) return 1;
    return asb_script_is_blocked_chain ? asb_script_is_blocked_chain(s) : 0;
}

static void bh_finish(int result, const char *why)
{
    if (!g_ui.open) return;
    if (g_ui.waiter && g_ui.slot >= 0 && g_ui.slot < g_ui.waiter->stack_top)
        g_ui.waiter->stack[g_ui.slot] = (uint64_t)(uint32_t)result;
    player_control_set(1);
    fprintf(stderr, "[bankhack] Ende: Ergebnis %d nach %ld Bildern (%s)\n", result, g_ui.frames, why);
    g_ui.open = 0;
    g_ui.waiter = NULL;
    g_ui.slot = -1;
}

static int key(int sc) { return g_input.keys[sc] != 0; }
static int pad(int b)  { return (g_input.gp_buttons & (1u << b)) != 0; }

static void read_input(BankhackInput *in)
{
    memset(in, 0, sizeof *in);
    in->button = -1;
    int dx = 0, dy = 0;
    if (key(SDL_SCANCODE_LEFT)  || pad(SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || g_input.gp_left_x < -0.5f) dx = -1;
    if (key(SDL_SCANCODE_RIGHT) || pad(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || g_input.gp_left_x >  0.5f) dx =  1;
    if (key(SDL_SCANCODE_UP)    || pad(SDL_CONTROLLER_BUTTON_DPAD_UP)    || g_input.gp_left_y < -0.5f) dy = -1;
    if (key(SDL_SCANCODE_DOWN)  || pad(SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || g_input.gp_left_y >  0.5f) dy =  1;
    int btn = -1;
    if (key(SDL_SCANCODE_1) || pad(SDL_CONTROLLER_BUTTON_A)) btn = 0;
    if (key(SDL_SCANCODE_2) || pad(SDL_CONTROLLER_BUTTON_B)) btn = 1;
    if (key(SDL_SCANCODE_3) || pad(SDL_CONTROLLER_BUTTON_X)) btn = 2;
    if (key(SDL_SCANCODE_4) || pad(SDL_CONTROLLER_BUTTON_Y)) btn = 3;
    /* Flanken: je Druck ein Schritt (G_8c25aec4) */
    if (dx != g_ui.prev_dx) in->dx = dx;
    if (dy != g_ui.prev_dy) in->dy = dy;
    if (btn != g_ui.prev_btn && btn >= 0) { in->button = btn; in->press = 1; }
    g_ui.prev_dx = dx; g_ui.prev_dy = dy; g_ui.prev_btn = btn;
}

int bankhack_ui_open(struct asb_script *s)
{
    if (g_ui.open) return 0;
    const char *a = getenv("HH_BANKHACK_AUTO");
    if (a && a[0] >= '0' && a[0] <= '2' && a[1] == 0) {
        fprintf(stderr, "[bankhack] HH_BANKHACK_AUTO: sofort Ergebnis %c\n", a[0]);
        if (s) asb_push_int(s, a[0] - '0');
        return 1;
    }
    memset(&g_ui, 0, sizeof g_ui);
    g_ui.autoplay = (a && strcmp(a, "play") == 0);
    g_ui.prev_btn = -1;
    bankhack_start();
    player_control_set(0);
    g_ui.open = 1;
    g_ui.waiter = s;
    g_ui.slot = -1;
    if (s) {
        asb_push_int(s, 0);
        g_ui.slot = s->stack_top - 1;
        s->sleep_remaining = 1;
        asb_set_script_block_fn(bh_block_fn);
    }
    fprintf(stderr, "[bankhack] Raetsel offen%s\n", g_ui.autoplay ? " (fehlerfreier Spieler)" : "");
    return 1;
}

/* Port-Ersatz-Zeichnung, 640x480-Raum. */
static void fill(float x0, float y0, float x1, float y1, float r, float g, float b, float a)
{
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx = (float)vw / 640.0f, sy = (float)vh / 480.0f;
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
        glVertex2f(x0 * sx, y0 * sy); glVertex2f(x1 * sx, y0 * sy);
        glVertex2f(x1 * sx, y1 * sy); glVertex2f(x0 * sx, y1 * sy);
    glEnd();
}

static void draw(void)
{
    /* Dreamcast-Tastenfarben: A rot, B blau, X gelb, Y gruen */
    static const float col[4][3] = { { 0.9f, 0.2f, 0.2f }, { 0.2f, 0.4f, 0.95f },
                                     { 0.95f, 0.85f, 0.2f }, { 0.2f, 0.8f, 0.3f } };
    static const char *lab[4] = { "A", "B", "X", "Y" };
    int st = bankhack_stage(), tgt = bankhack_target_stage();
    int show = (st == tgt) && (st == 1 || st == 3 || st == 5);
    int input = (st == tgt) && (st == 2 || st == 4 || st == 6);
    int w, h, cx, cy;
    bankhack_board(&w, &h);
    bankhack_cursor(&cx, &cy);

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    fill(0, 0, 640, 480, 0.0f, 0.03f, 0.08f, 0.85f);
    const float cell = 80.0f, gap = 12.0f;
    float bw = w * cell + (w - 1) * gap, bh = h * cell + (h - 1) * gap;
    float x0 = 320.0f - bw * 0.5f, y0 = 250.0f - bh * 0.5f;
    if (show || input) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int c = y * w + x;
                int v = show ? bankhack_code(c) : bankhack_entry(c);
                float px = x0 + x * (cell + gap), py = y0 + y * (cell + gap);
                if (input && x == cx && y == cy)
                    fill(px - 5, py - 5, px + cell + 5, py + cell + 5, 1, 1, 1, 0.9f);
                if (v >= 0 && v <= 3) fill(px, py, px + cell, py + cell, col[v][0], col[v][1], col[v][2], 1.0f);
                else                  fill(px, py, px + cell, py + cell, 0.25f, 0.25f, 0.3f, 1.0f);
            }
    }
    glColor4f(1, 1, 1, 1);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    if (show || input)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int v = show ? bankhack_code(y * w + x) : bankhack_entry(y * w + x);
                if (v >= 0 && v <= 3)
                    ui_text_draw_now("Font_Options_Big", (int)(x0 + x * (cell + gap) + cell * 0.4f),
                                     (int)(y0 + y * (cell + gap) + cell * 0.3f), 0xffffffffu, lab[v]);
            }

    char line[96];
    snprintf(line, sizeof line, "LEVEL %d", (st >> 1) + (st & 1));
    ui_text_draw_now("Font_Options_Small", 400, 35, 0xff7f7f7fu, line);
    if (show)  ui_text_draw_now("Font_Options_Big", 200, 55, 0xffffffffu, "MEMORIZE THE CODE");
    if (input) {
        float left = bankhack_limit() - bankhack_stage_time();
        if (left < 0.0f) left = 0.0f;
        snprintf(line, sizeof line, "ENTER THE CODE  %.0f", left);
        ui_text_draw_now("Font_Options_Big", 200, 55, 0xffffffffu, line);
    }
    snprintf(line, sizeof line, "TRIES %d", bankhack_tries());
    ui_text_draw_now("Font_EstileSmall", 121, 430, 0xffffffffu, line);
    ui_text_draw_now("Font_EstileSmall", 455, 430, 0xffffffffu, "A B X Y");
}

static void bh_overlay(void)
{
    if (!g_ui.open) return;
    g_ui.frames++;
    BankhackInput in;
    if (g_ui.autoplay) bankhack_perfect_input(&in);
    else read_input(&in);
    int r = bankhack_tick(kmyGetDeltaTime(), &in);
    const char *cue = bankhack_take_cue();
    if (cue) {                                   /* FUN_8c02e400(3) + 43c(3, 0) */
        char path[640] = "";
        pos_audio_stop_2d(0);
        if (acm_find_stream_path(cue, path, sizeof path)) pos_audio_play_2d(path);
        fprintf(stderr, "[bankhack] Ansage '%s'%s\n", cue, path[0] ? "" : " (nicht gefunden)");
    }
    if (r >= 0) { bh_finish(r, g_ui.autoplay ? "fehlerfreier Spieler" : "gespielt"); return; }
    draw();
}

void bankhack_ui_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(bh_overlay);
}
