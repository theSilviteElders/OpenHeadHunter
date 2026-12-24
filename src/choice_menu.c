/* (985) Die Auswahlabfrage API[327].  See choice_menu.h. */
#include "choice_menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <SDL2/SDL.h>

#include "asb_vm.h"
#include "asb_level.h"
#include "game_mode.h"
#include "player_control.h"
#include "ui_text.h"
#include "pause_menu.h"
#include "kamui2.h"

#define CM_MAX      150                  /* FUN_8c0c8130: 0x96 Stuecke */
#define CM_LEN      40                   /* 0x8c26f3d0, Schritt 40 */
#define CM_FONT     "Font_Estile"        /* 0x8c151cd0 ohne Debugmenue */
#define CM_X0       10                   /* G_8c151cc8 */
#define CM_Y0       40                   /* G_8c151ccc */
#define CM_COL_ON   0xff00ff00u
#define CM_COL_OFF  0xffbbbbbbu

static struct {
    int    active;
    char   title[256];
    char   opt[CM_MAX][CM_LEN];
    int    count;                        /* G_8c151cb8 */
    int    per_col;                      /* G_8c151cbc */
    float  height, col_w;                /* G_8c270b48, G_8c270b4c */
    int    lh;                           /* Schrift+0x212a */
    int    cursor;                       /* G_8c270b40 */
    int    delay;                        /* G_8c151cc4 */
    struct asb_script *waiter;
    int    slot;
    int    mode_handle;
    long   frames;
    long   auto_frames;
    int    auto_answer;
} g_cm;

int asb_script_is_blocked_chain(struct asb_script *s) __attribute__((weak));

int choice_menu_active(void) { return g_cm.active; }

int choice_menu_blocks(struct asb_script *s)
{
    return g_cm.active && s && s == g_cm.waiter;
}

static int cm_block_fn(asb_script_t *s)
{
    if (choice_menu_blocks(s)) return 1;
    return asb_script_is_blocked_chain ? asb_script_is_blocked_chain(s) : 0;
}

static void cm_finish(int answer, const char *why)
{
    if (!g_cm.active) return;
    if (g_cm.waiter && g_cm.slot >= 0 && g_cm.slot < g_cm.waiter->stack_top)
        g_cm.waiter->stack[g_cm.slot] = (uint64_t)(uint32_t)answer;
    game_mode_pop(g_cm.mode_handle);
    g_cm.mode_handle = 0;
    player_control_set(1);
    fprintf(stderr, "[choice] '%s' -> Antwort %d ('%s') nach %ld Bildern (%s)\n",
            g_cm.title, answer, (answer >= 1 && answer <= g_cm.count) ? g_cm.opt[answer - 1] : "?",
            g_cm.frames, why);
    g_cm.active = 0;
    g_cm.waiter = NULL;
    g_cm.slot = -1;
}

/* FUN_8c0c8130's Zerlegung und Kastenmass. */
static void cm_layout(const char *text)
{
    float lh = ui_text_line_height(CM_FONT);
    if (lh <= 0.0f) lh = 20.0f;
    g_cm.lh = (int)lh;
    g_cm.count = 0;
    g_cm.title[0] = 0;
    float maxw = 0.0f, h = 0.0f, saved = 0.0f;
    int seg = 0, breaks = 0;
    const char *start = text;
    for (const char *p = text; *p; p++) {
        if (*p != ':') continue;
        size_t n = (size_t)(p - start);
        if (seg == 0) {
            if (n >= sizeof g_cm.title) n = sizeof g_cm.title - 1;
            memcpy(g_cm.title, start, n); g_cm.title[n] = 0;
            maxw = ui_text_measure(CM_FONT, g_cm.title);
            h = (float)g_cm.lh;
        } else {
            if (g_cm.count + 1 >= CM_MAX) break;
            char *o = g_cm.opt[g_cm.count++];
            if (n >= CM_LEN) n = CM_LEN - 1;
            memcpy(o, start, n); o[n] = 0;
            float w = ui_text_measure(CM_FONT, o);
            if (w > maxw) maxw = w;
            h += (float)g_cm.lh + 1.0f;
            if ((float)CM_Y0 + h > 460.0f) {          /* neue Spalte */
                saved = h;
                h = (float)g_cm.lh;
                if (breaks++ == 0) g_cm.per_col = g_cm.count - 1;
            }
        }
        seg++;
        start = p + 1;
    }
    if (saved != 0.0f) h = saved;
    else g_cm.per_col = g_cm.count;
    if (g_cm.per_col <= 0) g_cm.per_col = 1;
    g_cm.height = h + (float)(CM_Y0 + 4);
    g_cm.col_w  = (float)(CM_X0 + 4) + maxw;
}

int choice_menu_open(struct asb_script *s, const char *text)
{
    if (g_cm.active || !text || !*text) return 0;
    cm_layout(text);
    if (g_cm.count <= 0) return 0;
    g_cm.cursor = 0;
    g_cm.delay  = 10;
    g_cm.frames = 0;
    {
        const char *e = getenv("HH_CHOICE_AUTO");
        g_cm.auto_frames = 0; g_cm.auto_answer = 1;
        if (e && e[0]) {
            g_cm.auto_frames = strtol(e, NULL, 0);
            const char *c = strchr(e, ':');
            if (c) g_cm.auto_answer = atoi(c + 1);
        }
    }
    g_cm.mode_handle = game_mode_push(8);
    player_control_set(0);
    g_cm.active = 1;
    g_cm.waiter = s;
    g_cm.slot = -1;
    if (s) {
        asb_push_int(s, 0);
        g_cm.slot = s->stack_top - 1;
        s->sleep_remaining = 1;
        asb_set_script_block_fn(cm_block_fn);
    }
    fprintf(stderr, "[choice] '%s': %d Optionen, %d je Spalte, Zeile %d\n",
            g_cm.title, g_cm.count, g_cm.per_col, g_cm.lh);
    return 1;
}

static int key(int sc) { return g_input.keys[sc] != 0; }
static int pad(int b)  { return (g_input.gp_buttons & (1u << b)) != 0; }

/* FUN_8c0c8490 (der Rueckruf von Modus 8), Eingabeteil. */
static void cm_tick(void)
{
    g_cm.frames++;
    if (g_cm.auto_frames > 0 && g_cm.frames >= g_cm.auto_frames) {
        cm_finish(g_cm.auto_answer, "HH_CHOICE_AUTO");
        return;
    }
    float a = -g_input.gp_left_y;
    if (key(SDL_SCANCODE_UP)   || pad(SDL_CONTROLLER_BUTTON_DPAD_UP))   a =  1.0f;
    if (key(SDL_SCANCODE_DOWN) || pad(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) a = -1.0f;

    if (g_cm.delay != 0) {
        g_cm.delay--;
        if (a >= -0.5f && a <= 0.5f) g_cm.delay = 0;
        return;
    }
    if (key(SDL_SCANCODE_RETURN) || key(SDL_SCANCODE_KP_ENTER) || pad(SDL_CONTROLLER_BUTTON_A)) {
        cm_finish(g_cm.cursor + 1, "bestaetigt");
        return;
    }
    if (key(SDL_SCANCODE_BACKSPACE) || pad(SDL_CONTROLLER_BUTTON_B)) {
        cm_finish(g_cm.count, "abgebrochen");
        return;
    }
    if (a > 0.5f) {
        if (--g_cm.cursor < 0) g_cm.cursor = g_cm.count - 1;
        g_cm.delay = 3;
    }
    if (a < -0.5f) {
        if (++g_cm.cursor >= g_cm.count) g_cm.cursor = 0;
        g_cm.delay = 3;
    }
}

/* FUN_8c0c8490, Zeichenteil. */
static void cm_draw(void)
{
    /* (991) Menueraster (pause_menu_place_text, (589)): Kasten und Text in
     * derselben Groesse, auch auf 16:9. */
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float ox, oy, sc;
    pause_menu_place_text(vw, vh, 0.0f, 0.0f, PM_ALIGN_L, 0.0f, &ox, &oy, &sc);
    int cols = (g_cm.count - 1) / g_cm.per_col + 1;
    float x1 = (float)cols * g_cm.col_w;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 0.0f, 0.0f, 128.0f / 255.0f);
    glBegin(GL_QUADS);
        glVertex2f(ox + (CM_X0 - 2) * sc, oy + (CM_Y0 - 2) * sc);
        glVertex2f(ox + x1 * sc,          oy + (CM_Y0 - 2) * sc);
        glVertex2f(ox + x1 * sc,          oy + g_cm.height * sc);
        glVertex2f(ox + (CM_X0 - 2) * sc, oy + g_cm.height * sc);
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    ui_text_draw_scaled(CM_FONT, ox + CM_X0 * sc, oy + CM_Y0 * sc, sc, 0xffffffffu, g_cm.title);
    for (int i = 0; i < g_cm.count; i++) {
        int row = i % g_cm.per_col, col = i / g_cm.per_col;
        ui_text_draw_scaled(CM_FONT, ox + (float)(col * (int)g_cm.col_w + CM_X0) * sc,
                            oy + (float)((row + 2) * g_cm.lh + CM_Y0) * sc, sc,
                            i == g_cm.cursor ? CM_COL_ON : CM_COL_OFF, g_cm.opt[i]);
    }
}

static void cm_overlay(void)
{
    if (!g_cm.active) return;
    cm_tick();
    if (!g_cm.active) return;
    cm_draw();
}

void choice_menu_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(cm_overlay);
}

/* (1881) the script is about to be freed */
void choice_menu_forget_script(const struct asb_script *s) { if (g_cm.waiter == s) g_cm.waiter = NULL; }

/* (1897) the level goes away under the open menu */
void choice_menu_level_reset(void) { cm_finish(0, "Levelwechsel"); }
