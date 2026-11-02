/* player_hp.c -- the player's health state plus a stand-in gauge.
 * See player_hp.h for the ground truth and for what is deliberately not
 * reproduced. */

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <GL/gl.h>
#include "player_hp.h"
#include "hud_gauge.h"
#include "kamui2.h"
#include "ui_text.h"

static float g_hp      = 100.0f;
static float g_hp_max  = 100.0f;
static char  g_label[64] = "";
/* (807) ctx+0xa0, the armour pool, and ctx+0xa4, its "full" mark (50.0 from
 * API[307]'s 0x8c026aac) -- see player_hp.h */
static float g_armour     = 0.0f;
static float g_armour_max = 50.0f;

float player_hp_armour(void)     { return g_armour; }
float player_hp_armour_max(void) { return g_armour_max; }

void player_hp_armour_reset(void)
{
    g_armour = 0.0f;
    g_armour_max = 50.0f;
}

/* FUN_8c112676: pool += a; what goes below 0 comes back (positive) */
static float armour_add(float a)
{
    g_armour += a;
    if (g_armour < 0.0f) { float over = -g_armour; g_armour = 0.0f; return over; }
    return 0.0f;
}

void player_hp_armour_tick(float g)
{
    if (g_armour > 0.0f) armour_add(-0.8f / 30.0f * g);     /* 0x8c1036e2: -0.8 / (fps/2) */
}

int player_hp_use_adrenaline(void)
{
    if (!(g_armour_max > g_armour)) return 0;               /* FUN_8c090228 */
    armour_add(g_armour_max);
    return 1;
}

float player_hp_get(void)  { return g_hp; }
float player_hp_max(void)  { return g_hp_max; }

void player_hp_set_max(float max_hp)
{
    if (max_hp <= 0.0f) return;
    g_hp_max = max_hp;
    if (g_hp > g_hp_max) g_hp = g_hp_max;
}

float player_hp_damage(float amount)
{
    if (amount <= 0.0f) return g_hp;
    float pool = g_armour;
    g_hp -= armour_add(-amount);              /* (807) FUN_8c1125b0: the pool first */
    if (getenv("HH_HP_TRACE"))
        fprintf(stderr, "[hp] damage %.2f: armour %.2f -> %.2f, health -> %.2f\n",
                (double)amount, (double)pool, (double)g_armour, (double)(g_hp < 0.0f ? 0.0f : g_hp));
    if (g_hp < 0.0f) g_hp = 0.0f;
    return g_hp;
}

float player_hp_heal(float amount)
{
    if (amount <= 0.0f) return g_hp;
    g_hp += amount;
    if (g_hp > g_hp_max) g_hp = g_hp_max;
    return g_hp;
}

void player_hp_set_label(const char *label)
{
    snprintf(g_label, sizeof(g_label), "%s", label ? label : "");
}

const char *player_hp_label(void) { return g_label; }

/* A plain filled rectangle, drawn only once the player has actually taken a
 * hit -- at full health it stays out of the way, since this is a debug-grade
 * stand-in for `hud_ah` rather than the real widget. */
/* (1149) FUN_8c07d808, the hud_ah widget, as far as it is not the weapon
 * part: in the DC's 640x480 grid, record 1 at (x, y) = (421, 403) --
 *   frame  (x+10, y)..(x+170, y+15): black at 102/255 of the gauge alpha
 *          (G_8c1899f4), black outline 254/255 (FUN_8c017850 x4), divider
 *          at y+7;
 *   A bar  y..y+6, right edge x+9+160*ramp/ctx+0xa4 (ramp = +0x4c, the
 *          armour pool ctx+0xa0 one unit a frame), corners (3,86,166),
 *          (27,139,246), (27,139,246), (3,86,166), all times k: k = 1, or
 *          while the pool is > 0 a 60-frame triangle 0.7..1.0 (0x8c07db08);
 *   H bar  y+7..y+14, right edge x+9+160*hp/max, left corners (180,34,10),
 *          right ones FUN_8c047992: red*(1-t) + (255,152,26)*t, t = hp/max;
 *   label  Font_EstileSmall at (x, y - lh/2 - 8), white (0x8c07e584).
 * Not built: the weapon model, the ammunition count in Font_EstileOut and
 * the infinity / separator sprites (0x8c07dfc6..0x8c07e4da). */
static void rom_quad(float x0, float y0, float x1, float y1, const unsigned c[4], float a, float sx, float sy)
{
    const float xs[4] = { x0, x1, x1, x0 }, ys[4] = { y0, y0, y1, y1 };
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; i++) {
        glColor4ub((c[i] >> 16) & 0xff, (c[i] >> 8) & 0xff, c[i] & 0xff, (GLubyte)(254.0f * a));
        glVertex2f(xs[i] * sx, ys[i] * sy);
    }
    glEnd();
}

static void rom_widget(float ga, float sx, float sy)
{
    static float ramp = -1.0f; static unsigned pulse = 0;
    if (ramp < 0.0f) ramp = (float)(int)g_armour;
    if (ramp < g_armour) ramp = (ramp + 1.0f > g_armour) ? g_armour : ramp + 1.0f;
    else if (ramp > g_armour) ramp = (ramp - 1.0f < g_armour) ? g_armour : ramp - 1.0f;
    float x = hud_gauge_x(1), y = hud_gauge_y(1);

    glColor4f(0.0f, 0.0f, 0.0f, 102.0f / 255.0f * ga);
    glBegin(GL_QUADS);
        glVertex2f((x + 10) * sx, y * sy);        glVertex2f((x + 170) * sx, y * sy);
        glVertex2f((x + 170) * sx, (y + 15) * sy); glVertex2f((x + 10) * sx, (y + 15) * sy);
    glEnd();

    float k = 1.0f;
    if (g_armour > 0.0f) {
        float c = (float)(++pulse % 60);
        if (c > 30.0f) c = 60.0f - c;
        k = 0.7f + 0.3f * (c / 30.0f);
    }
#define K(r, g, b) ((unsigned)((int)(k * r) << 16 | (int)(k * g) << 8 | (int)(k * b)))
    float fa = g_armour_max > 0.0f ? ramp / g_armour_max : 0.0f;
    if (fa > 1.0f) fa = 1.0f;
    if (fa > 0.0f) {
        unsigned ca[4] = { K(3, 86, 166), K(27, 139, 246), K(27, 139, 246), K(3, 86, 166) };
        rom_quad(x + 10, y, x + 9 + 160.0f * fa, y + 6, ca, ga, sx, sy);
    }
#undef K
    float t = g_hp_max > 0.0f ? g_hp / g_hp_max : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    if (t > 0.0f) {
        int r = (int)(255.0f * (0.7058824f * (1 - t) + 1.0f * t));
        int g = (int)(255.0f * (0.1333333f * (1 - t) + 0.5960785f * t));
        int b = (int)(255.0f * (0.03921569f * (1 - t) + 0.1019608f * t));
        unsigned rc = (unsigned)(r << 16 | g << 8 | b);
        unsigned ch[4] = { 0xb4220a, rc, rc, 0xb4220a };
        rom_quad(x + 10, y + 7, x + 9 + 160.0f * t, y + 14, ch, ga, sx, sy);
    }

    glColor4f(0.0f, 0.0f, 0.0f, 254.0f / 255.0f * ga);
    glBegin(GL_LINE_LOOP);
        glVertex2f((x + 10) * sx, y * sy);        glVertex2f((x + 170) * sx, y * sy);
        glVertex2f((x + 170) * sx, (y + 15) * sy); glVertex2f((x + 10) * sx, (y + 15) * sy);
    glEnd();
    glBegin(GL_LINES);
        glVertex2f((x + 10) * sx, (y + 7) * sy);  glVertex2f((x + 170) * sx, (y + 7) * sy);
    glEnd();
}

static void rom_label(float ga)
{
    const char *lb = hud_gauge_label(1);
    if (!lb || !lb[0]) return;
    float lh = ui_text_line_height("font_estilesmall");
    unsigned argb = ((unsigned)(ga * 255.0f) << 24) | 0x00ffffffu;
    ui_text_draw_now("font_estilesmall", (int)hud_gauge_x(1),
                     (int)(hud_gauge_y(1) - lh * 0.5f - 8.0f), argb, lb);
}

static void player_hp_overlay(void)
{
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    /* (1148) the DC's FUN_8c07d808 has no full-health rule; only the
     * old fallback (no record 1) keeps it */
    if (!hud_gauge_enabled(1) && g_hp >= g_hp_max) return;
    /* (623) The gauge record behind `hud_ah` is slot 1 of hud_gauge.c. Once a
     * script has activated it (API[439] mode 1/2), its anchor, fade alpha and
     * shown/hidden state come from there -- API[441](1, 2, 0) is how the
     * shipped scripts take the HP bar off the screen for a sequence. Before
     * any activation the stand-in keeps its old fixed corner. */
    int   anchored = hud_gauge_enabled(1);
    float ga = 1.0f;
    if (anchored) {
        if (!hud_gauge_drawn(1)) return;
        ga = hud_gauge_alpha(1);
        if (ga <= 0.0f) return;
    }

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    float sx = (float)vp[2] / 640.0f, sy = (float)vp[3] / 480.0f;
    if (anchored && hud_gauge_rom_rules()) {
        rom_widget(ga, sx, sy);
        glColor4ub(255, 255, 255, 255);
        glEnable(GL_TEXTURE_2D);
        glMatrixMode(GL_MODELVIEW);
        glPopMatrix();
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
        rom_label(ga);
        return;
    }
    float x = 24.0f * sx, y = 24.0f * sy;
    float w = 160.0f * sx, h = 10.0f * sy;
    if (anchored) { x = hud_gauge_x(1) * sx; y = hud_gauge_y(1) * sy; }
    float frac = g_hp_max > 0.0f ? g_hp / g_hp_max : 0.0f;

    glColor4ub(0, 0, 0, (GLubyte)(160.0f * ga));
    glBegin(GL_QUADS);
        glVertex2f(x - 2, y - 2); glVertex2f(x + w + 2, y - 2);
        glVertex2f(x + w + 2, y + h + 2); glVertex2f(x - 2, y + h + 2);
    glEnd();

    glColor4ub(200, 40, 40, (GLubyte)(220.0f * ga));
    glBegin(GL_QUADS);
        glVertex2f(x, y); glVertex2f(x + w * frac, y);
        glVertex2f(x + w * frac, y + h); glVertex2f(x, y + h);
    glEnd();

    glColor4ub(255, 255, 255, 255);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void player_hp_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(player_hp_overlay);
}
