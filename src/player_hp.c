/* player_hp.c -- the player's health state and the hud_ah gauge (FUN_8c07d808,
 * frame, A/H bars, name, weapon part: todo (1148)-(1150)).
 * See player_hp.h for the ground truth and for what is deliberately not
 * reproduced. */

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <GL/gl.h>
#include "bike.h"
#include "deck_boss.h"
#include "player_hp.h"
#include "hud_gauge.h"
#include "kamui2.h"
#include "ui_text.h"
#include "game_mode.h"
#include "hud_sprite.h"
#include "hero_weapon.h"
#include "inventory.h"
#include "hud_space.h"

static float g_hp      = 100.0f;
static float g_hp_max  = 100.0f;
static char  g_label[64] = "";
/* (807) ctx+0xa0, the armour pool, and ctx+0xa4, its "full" mark (50.0 from
 * API[307]'s 0x8c026aac) -- see player_hp.h */
static float g_armour     = 0.0f;
static float g_armour_max = 50.0f;

float player_hp_armour(void)     { return g_armour; }
float player_hp_armour_max(void) { return g_armour_max; }

void player_hp_armour_set(float a) { g_armour = a; }   /* (1798) test aid */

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
    hud_gauge_hp_changed();                     /* (1781) before every refusal, as FUN_8c1125b0 */
    if (amount <= 0.0f) return g_hp;
    if (deck_boss_invulnerable()) return g_hp;  /* (1747) 0x8c14adac, API[590](7, 1, 0) */
    if (getenv("HH_GOD")) return g_hp;          /* (1439) Testhilfe fuer kopflose Wegproben, kein Spielverhalten */
    float pool = g_armour;
    g_hp -= armour_add(-amount);              /* (807) FUN_8c1125b0: the pool first */
    if (getenv("HH_HP_TRACE"))
        fprintf(stderr, "[hp] damage %.2f: armour %.2f -> %.2f, health -> %.2f\n",
                (double)amount, (double)pool, (double)g_armour, (double)(g_hp < 0.0f ? 0.0f : g_hp));
    if (g_hp < 0.0f) g_hp = 0.0f;
    return g_hp;
}

/* (1272) the DC's own kill: `fmov 0,@(ctx+0x9c)` -- health straight to 0,
 * past the armour pool (0x8c103348) */
void player_hp_kill(void)
{
    g_hp = 0.0f;
    if (getenv("HH_HP_TRACE")) fprintf(stderr, "[hp] kill: health -> 0\n");
}

void player_hp_set(float hp)                         /* (1777) */
{
    g_hp = hp < 0.0f ? 0.0f : hp > g_hp_max ? g_hp_max : hp;
}

/* (2079) the plain store `0x8c2e1ab0 = max` of a licence start, a restart and
 * the hero's setup.  Only FUN_8c1125b0 (player_hp_heal / _damage: five call
 * sites, aquadome, API[267], the health pack, two in the hit) starts the 5 s of
 * the HP widget; going through it here put the bar on the screen at every
 * licence start.  HH_HP_STORE_OLD=1 = alt. */
void player_hp_fill(void)
{
    if (getenv("HH_HP_STORE_OLD")) player_hp_heal(g_hp_max); else g_hp = g_hp_max;
}

float player_hp_heal(float amount)
{
    hud_gauge_hp_changed();                     /* (1781) */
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

/* (1316) Was "a plain filled rectangle ... a debug-grade stand-in for
 * `hud_ah`"; since (1148)-(1150) this draws the widget as the DC does, at
 * full health too (the full-health rule was invented, (1148)). */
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

/* (1150) The weapon part of FUN_8c07d808 (0x8c07df66..0x8c07e4da).  Model
 * positions go through FUN_8c0c57ec: screen = (320, 240) + pos.
 *   hud_ah         (x-315, y-233): the A/H letter column
 *   weapon == 0    nothing more (0x8c07dfd0)
 *   W = width("999") in Font_EstileOut, s = W + 2
 *   ammo weapon (FUN_8c08fb8e: the item has a row in 0x8c150dac):
 *     reserve = pool - magazine, "%d" <= 999, LEFT-aligned (FUN_8c0e8460)
 *       at (x+170-s, y+17) -- or, with a negative clip size, item 0x5b or
 *       DAT_8c14addc, the `infinite` model at (x-185, y-215);
 *     s += 10: `hud_ammo` (the three bars) at (x-s-150, y-217); s += 8;
 *     magazine, RIGHT-aligned (FUN_8c0e9598) at (x+170-s, y+17)
 *   other weapon: s += 18; its item count right-aligned at (x+170-s, y+17),
 *     or `infinite` at (x-185, y-215)
 *   `IndicatorItem`, TEXA frame = the weapon's item, at (x-285, y-208).
 * All white at the gauge alpha. */
static int ammo_item_of(int item);
/* (2004) On the motorcycle ctx+0x1ac is 0 (both savestates), so neither the
 * gauge nor the menu's column shows a weapon.  Only the display is masked,
 * the port keeps the weapon for the next level.  HH_BIKE_WEAPON_HUD=1 = alt. */
int player_hp_shown_weapon(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BIKE_WEAPON_HUD"); old = e && e[0] == '1'; }
    return !old && bike_vehicle_handle() >= 0 ? 0 : hero_weapon_current();   /* bike_active() is 0 in the menu (mode 2) */
}
static const int k_ammo_of[][2] = { {2,79},{3,79},{4,80},{9,82},{8,81},{5,83},{12,79} };   /* 0x8c150dac */
int player_hp_ammo_item(int item) { return ammo_item_of(item); }
static int ammo_item_of(int item)
{
    for (unsigned i = 0; i < sizeof k_ammo_of / sizeof k_ammo_of[0]; i++)
        if (k_ammo_of[i][0] == item) return k_ammo_of[i][1];
    return 0;
}

static void rom_ammo(float ga, float sx, float sy)
{
    static HudSprite sp_ah, sp_sep, sp_inf, sp_item; static int loaded = 0;
    if (!loaded) {
        loaded = 1;
        hud_sprite_load(&sp_ah, "HUD_AH");
        hud_sprite_load(&sp_sep, "HUD_AMMO");
        hud_sprite_load(&sp_inf, "INFINITE");
        hud_sprite_load(&sp_item, "INDICATORITEM");
    }
    float x = hud_gauge_x(1), y = hud_gauge_y(1);
    unsigned argb = ((unsigned)(ga * 255.0f) << 24) | 0x00ffffffu;
#define AT(sp, px, py) do { if ((sp).ok) hud_sprite_draw(&(sp), (320.0f + (px)) * sx, (240.0f + (py)) * sy, sy, argb); } while (0)
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    AT(sp_ah, x - 315.0f, y - 233.0f);
    int w = player_hp_shown_weapon();
    if (w <= 0) return;
    int item = hero_weapon_item(w);
    int size = hero_weapon_magazine_size(w);
    int endless = size < 0 || inventory_count(0x5b) > 0;
    const char *F = "font_estileout";
    float W = ui_text_measure(F, "999");          /* atlas units = the 640x480 grid at size 1 */
    float s = W + 2.0f;
    int ammo = item >= 0 ? ammo_item_of(item) : 0;
    /* text is drawn after the sprites: collect it */
    char t1[16] = "", t2[16] = ""; float x1 = 0, x2 = 0;
    if (ammo) {
        if (!endless) {
            int r = inventory_count(ammo) - hero_weapon_magazine();
            if (r > 999) r = 999;
            snprintf(t1, sizeof t1, "%d", r);
            x1 = x + 170.0f - s;                                     /* left-aligned */
        } else AT(sp_inf, x - 185.0f, y - 215.0f);
        s += 10.0f;
        AT(sp_sep, x - s - 150.0f, y - 217.0f);          /* (1708) s holds the 10 already (0x8c07e1a0); it was taken off twice */
        s += 8.0f;
        int m = hero_weapon_magazine();
        if (m > 999) m = 999;
        snprintf(t2, sizeof t2, "%d", m);
        x2 = x + 170.0f - s - ui_text_measure(F, t2);              /* right-aligned */
    } else {
        s += 18.0f;
        if (!endless && item >= 0) {
            int c = inventory_count(item);
            if (c > 999) c = 999;
            snprintf(t2, sizeof t2, "%d", c);
            x2 = x + 170.0f - s - ui_text_measure(F, t2);
        } else AT(sp_inf, x - 185.0f, y - 215.0f);
    }
    if (sp_item.ok && item >= 0)
        hud_sprite_draw_frame(&sp_item, (320.0f + x - 285.0f) * sx, (240.0f + y - 208.0f) * sy, sy, argb, item, NULL);
#undef AT
    glDisable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    if (t1[0]) ui_text_draw_now(F, (int)x1, (int)(y + 17.0f), argb, t1);
    if (t2[0]) ui_text_draw_now(F, (int)x2, (int)(y + 17.0f), argb, t2);
    glMatrixMode(GL_PROJECTION); glPushMatrix();
    glMatrixMode(GL_MODELVIEW);  glPushMatrix();
}

static void player_hp_draw(int from_menu);
static void player_hp_overlay(void) { player_hp_draw(0); }

/* (1352) The pause menu's page drawers call FUN_8c07d808 themselves
 * (FUN_8c08bdec MAP and FUN_8c0854c0 ITEM with the anchor at rest,
 * FUN_8c0866a4 DATA and FUN_8c087998 STAT always), on top of the menu --
 * the world-HUD gate (mode flag 0x40) does not apply there. */
void player_hp_draw_menu(void) { player_hp_draw(1); }

static void player_hp_draw(int from_menu)
{
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    /* (1151) FUN_8c07d2c2 (gauges incl. FUN_8c07d808) runs from 0x8c04de44
     * only with mode flag 0x40 and no letterbox -- game_mode_world_hud(),
     * as hud_gauge.c's own overlay; without it the HP bar stayed up over
     * the game-over screen (mode 28) */
    if (!from_menu && hud_gauge_rom_rules() && !game_mode_world_hud()) return;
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

    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core, as a translate */
    hud_space2(vp[2], vp[3], &sx, &sy, &hox, &hoy);
    glTranslatef(hox, hoy, 0.0f);
    if (anchored && hud_gauge_rom_rules()) {
        rom_widget(ga, sx, sy);
        rom_ammo(ga, sx, sy);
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
