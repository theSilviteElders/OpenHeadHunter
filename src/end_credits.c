#include "video_mode.h"
#include "end_credits.h"
#include "game_stats.h"
#include "game_mode.h"
#include "object.h"
#include "config.h"
#include "asb_vm.h"
#include "hud_sprite.h"
#include "inventory.h"
#include "locale.h"
#include "pause_menu.h"
#include "save_game.h"
#include "ui_text.h"
#include "asb_level.h"
#include "ahf_manager.h"
#include "kamui2.h"
#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LEAD       26
#define MAX_LINES 1024

static struct {
    int   on, mode, state;
    char *text;
    char *line[MAX_LINES];
    int   n, first, ticks, lead;                   /* +0x00, +0x08, +0x0c */
    int   shrink, fade;                            /* +0x24, +0x28 */
    float acc, shown;
    int   award, start_prev;
    HudSpriteGroups pic;
} c;

static int off(void) { const char *e = getenv("HH_END_CREDITS"); return e && e[0] == '0'; }
int end_credits_active(void) { return c.on; }

/* ---- drawing, all on the menus' 4:3 raster ------------------------------ */
static void rect(float x, float y, float w, float h, unsigned argb)
{
    int vw = 640, vh = 480;
    float ox, oy, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, 0.0f, 0.0f, PM_ALIGN_L, 0.0f, &ox, &oy, &sc);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4ub((GLubyte)(argb >> 16), (GLubyte)(argb >> 8), (GLubyte)argb, (GLubyte)(argb >> 24));
    glBegin(GL_QUADS);
    glVertex2f(ox + x * sc, oy + y * sc);             glVertex2f(ox + (x + w) * sc, oy + y * sc);
    glVertex2f(ox + (x + w) * sc, oy + (y + h) * sc); glVertex2f(ox + x * sc, oy + (y + h) * sc);
    glEnd();
    glColor4ub(255, 255, 255, 255);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
}

static void text(const char *font, float x, float y, int align, unsigned argb, const char *s)
{
    if (!s || !*s || !(argb >> 24)) return;
    int vw = 640, vh = 480;
    float px, py, sc;
    char up[128];
    size_t k = 0;
    /* (2083) Only the two Font_Options atlases lack small letters, and font2d.c
     * folds those itself (FUN_8c0e8460); Font_ESTILE has them: the roll says
     * "Director of Product Development".  HH_CREDITS_CAPS_OLD=1 = alt. */
    static int caps = -1;
    if (caps < 0) { const char *e = getenv("HH_CREDITS_CAPS_OLD"); caps = e && e[0] == '1'; }
    int fold = strncasecmp(font, "Font_Options", 12) == 0 || (caps && strcasecmp(font, "FONT_MENU") != 0);
    for (const unsigned char *p = (const unsigned char *)s; *p && k + 1 < sizeof up; p++) {
        unsigned char u = *p;
        if (fold) u = (u >= 0xe0 && u <= 0xfe && u != 0xf7) ? (unsigned char)(u - 0x20) : (unsigned char)toupper(u);
        up[k++] = (char)u;
    }
    up[k] = 0;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, x, y, align, align == PM_ALIGN_L ? 0.0f : ui_text_measure(font, up), &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, up);
}

static void draw_roll(void)
{
    float h = ui_text_line_height("Font_Small");
    float scroll = (float)(20 - c.ticks) / 20.0f * h;
    for (int i = 0; i < LEAD - c.lead && c.first + i < c.n; i++) {
        int at = c.first + i;
        int heading = at > 0 && !c.line[at - 1][0];
        float y = (float)(i + c.lead) * h - scroll - 30.0f;
        text(heading ? "Font_ESTILE" : "FONT_MENU", 320.0f, y, PM_ALIGN_C, 0xffffffffu, c.line[at]);
    }
}

static void draw_stats(void)
{
    const GameStats *t = game_stats_totals();
    unsigned a = (unsigned)((float)c.fade / 30.0f * 254.0f) << 24;
    char v[4][32];
    snprintf(v[0], sizeof v[0], "%uH %uM", t->seconds / 3600u, t->seconds / 60u % 60u);
    snprintf(v[1], sizeof v[1], "%u", t->enemies);
    snprintf(v[2], sizeof v[2], "%u KM/H", t->speed_n ? t->speed_sum / t->speed_n : 0u);
    snprintf(v[3], sizeof v[3], "%u", t->rats);
    text("Font_Options_Big", 320.0f, 125.0f, PM_ALIGN_C, a | 0xffffffu, locale_table_row("STRING_COLLECTION", 161));
    for (int i = 0; i < 4; i++) {
        float y = 25.0f * (float)(i + 1) + 145.0f;
        text("Font_Options_small", 460.0f, y, PM_ALIGN_R, a | 0xffffffu, locale_table_row("STRING_COLLECTION", 136 + i));
        text("Font_Options_small", 470.0f, y, PM_ALIGN_L, a | 0xff6000u, v[i]);
    }
    if (c.award)
        text("Font_Options_small", 320.0f, 305.0f, PM_ALIGN_C, a | 0xff6000u, locale_table_row("STRING_COLLECTION", 125));
}

static void draw(void)
{
    if (!c.on || c.state > 1) return;
    float t = (float)c.shrink / 30.0f;
    float x = 20.0f * t, y = 100.0f * t;
    float w = 600.0f * t + 640.0f * (1.0f - t);
    float h = 200.0f * t + (c.state ? 640.0f : 480.0f) * (1.0f - t);
    unsigned alpha = (unsigned)(230.0f * (1.0f - t) + 128.0f * t);
    hud_model_2d(&c.pic, 0.0f, 0.0f, 0xffffffffu, 0);
    rect(x, y, 2, h, 0xff000000u); rect(x + w - 2, y, 2, h, 0xff000000u);
    rect(x, y, w, 2, 0xff000000u); rect(x, y + h - 2, w, 2, 0xff000000u);
    rect(x, y, w, h, alpha << 24 | 0x05121fu);
    if (c.state == 0) draw_roll(); else draw_stats();
}

/* ---- the sequence ------------------------------------------------------- */
static int load_text(void)
{
    if (!game_ahf_find_entry("LOCALE\\CREDITS.TXT") && !game_ahf_find_entry("HEADHUNTER\\LOCALE\\CREDITS.TXT")) return 0;
    int size = game_ahf_entry_size();
    const void *src = game_ahf_entry_data();
    if (!src || size <= 0 || !(c.text = malloc((size_t)size + 1))) return 0;
    memcpy(c.text, src, (size_t)size);
    c.text[size] = 0;
    for (char *p = c.text; *p && c.n < MAX_LINES; ) {
        c.line[c.n++] = p;
        while (*p && *p != '\r') p++;
        if (!*p) break;
        *p++ = 0;
        if (*p == '\n') p++;
    }
    return c.n;
}

void end_credits_open(void)
{
    static int hooked;
    if (off() || c.on) return;
    memset(&c, 0, sizeof c);
    if (locale_table_row_count("STRING_COLLECTION") == 0) locale_load_from_ahf("STRING_COLLECTION");
    load_text();
    hud_sprite_load_groups(&c.pic, "END_PICTURE");
    c.ticks = 20; c.lead = LEAD;
    const char *at = getenv("HH_END_CREDITS_AT");
    if (at) { c.first = atoi(at); c.lead = 0; }
    game_stats_checkpoint();
    c.mode = game_mode_push_hook(0x203);   /* (1908) 0x8c072172 */
    c.start_prev = 1;
    c.on = 1;
    if (!hooked) { hooked = 1; kmyAddOverlayHook(draw); }
    fprintf(stderr, "[end] credits: %d lines, picture %s\n", c.n, c.pic.ok ? "loaded" : "MISSING");
}

void end_credits_close(void)
{
    if (!c.on) return;
    if (c.state < 2) game_mode_pop(c.mode);
    hud_sprite_free_groups(&c.pic);
    free(c.text);
    memset(&c, 0, sizeof c);
}

static void tick(int start)
{
    if (c.state == 0) {
        if (--c.ticks == 0) {
            if (c.lead) c.lead--; else c.first++;
            c.ticks = 21;
            if (c.first >= c.n) {
                c.state = 1;
                c.award = asb_cond_flag_query(0xbd, 8);
                if (!c.award) {
                    c.award = 1;
                    for (int i = 0; i < 16; i++) if (!asb_numbered_flag_query(0xd + i)) c.award = 0;
                }
                const GameStats *t = game_stats_totals();
                fprintf(stderr, "[end] statistics: %u s, %u enemies, %u rats, bike %u/%u, award %d (render frame %u)\n",
                        t->seconds, t->enemies, t->rats, t->speed_sum, t->speed_n, c.award, (unsigned)kmyGetFrameCount());
                if (c.award) {                                   /* row 125 against the 640-unit raster */
                    const char *r = locale_table_row("STRING_COLLECTION", 125);
                    char up[128]; size_t k = 0;
                    for (const unsigned char *p = (const unsigned char *)(r ? r : ""); *p && k + 1 < sizeof up; p++)
                        up[k++] = (char)((*p >= 0xe0 && *p <= 0xfe && *p != 0xf7) ? *p - 0x20 : toupper(*p));
                    up[k] = 0;
                    fprintf(stderr, "[end] award line: %.0f of 640 units wide\n", ui_text_measure("Font_Options_small", up));
                }
            }
        }
        return;
    }
    if (c.shrink < 30) c.shrink++;
    if (c.shrink > 27 && c.fade < 30) c.fade++;
    if (!start) return;
    c.state = 2;
    game_mode_pop(c.mode);
    save_game_set_ngplus(save_game_ngplus() + 1);
    asb_new_game_plus(c.award);
    pause_menu_new_game_plus();
    fprintf(stderr, "[end] New Game Plus %d: save page open\n", save_game_ngplus());
}

void end_credits_tick(float dt)
{
    if (!c.on || c.state > 1) return;
    int down = g_input.keys[SDL_SCANCODE_RETURN] ||
               (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_START)) != 0;
    int edge = down && !c.start_prev;
    c.start_prev = down;
    if (c.state == 1) {
        const char *e = getenv("HH_END_CREDITS_START");
        c.shown += dt;
        if (e && c.shown >= atof(e)) edge = 1;
    }
    for (c.acc += dt * video_step_rate(); c.acc >= 1.0f && c.on && c.state < 2; c.acc -= 1.0f) { tick(edge); edge = 0; }
}
