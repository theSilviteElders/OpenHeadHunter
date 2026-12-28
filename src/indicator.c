/* indicator.c -- see indicator.h for the ROM derivation. */

#include "game_mode.h"
#include "indicator.h"
#include "font2d.h"
#include "asb_level.h"
#include "hud_sprite.h"
#include "kamui2.h"
#include "ui_text.h"
#include "locale.h"

#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"
#include "video_mode.h"

#define DC_SCREEN_W 640.0f
#define DC_SCREEN_H 480.0f
/* 0x8c081cdc / 0x8c081dd8, both 20.0f. */
/* (1966) trunc(20 * G), no rounding: 20 at 60 Hz, 16 at 50 Hz (0x8c0826da,
 * 0x8c081cba).  HH_HUD_G_OLD=1 = alt. */
static int indicator_fade_frames(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HUD_G_OLD"); old = e && e[0] == '1'; }
    return old ? 20 : (int)(20.0f * video_g());
}

typedef struct {
    float x, y;        /* DC +0x04 / +0x08, kept in 640x480 space here */
    int   id;          /* DC +0x10, -1 = free */
    int   fade;        /* DC +0x14 */
    int   life;        /* DC +0x18 */
    char  text[20];    /* DC +0x28 */
    char  icon[64];    /* port-only: which TEXA frame the id resolved to */
} IndicatorSlot;

static IndicatorSlot g_slots[INDICATOR_MAX_SLOTS];
static int  g_id_to_slot[INDICATOR_MAX_IDS];
static int  g_installed = 0;
static int  g_visible   = 0;
static int  g_ready     = 0;

/* ONLY IndicatorItem. `IndicatorBG` was in here too until a pixel comparison
 * showed it painting a solid white 246x79 plate behind every slot -- reading
 * FUN_8c08188c again settles why: its FIRST loop builds eight
 * `IngameMenu\IndicatorItem` widgets into this table (0x8c243ed8, stride
 * 0x3c), and `IndicatorBG` belongs to its SECOND loop, which fills a
 * different table at 0x8C2440B8 with stride 0x2c holding
 * {IndicatorItem, IndicatorBG, Use_bg} per entry. That second table is a
 * separate widget group -- the `Hud\Use_bg` interaction prompt -- and is not
 * this system. Left alone rather than guessed at. */
static HudSprite g_item;
static int       g_sprites_tried = 0;

int indicator_visible_count(void) { return g_visible; }

void indicator_reset(void)
{
    /* The DC's reset is a raw `memset(0x8c243ed8, 0, 0x1e0)` followed by
     * FUN_8c0827a0. A plain zero fill would leave every `id` field reading 0,
     * i.e. "id 0 is showing in this slot", so the free marker has to be
     * written explicitly -- that is what the follow-up call is for. */
    for (int i = 0; i < INDICATOR_MAX_SLOTS; i++) {
        memset(&g_slots[i], 0, sizeof(g_slots[i]));
        g_slots[i].id   = -1;
        g_slots[i].life = -1;
    }
    for (int i = 0; i < INDICATOR_MAX_IDS; i++) g_id_to_slot[i] = -1;
    g_ready = 1;
    g_visible = 0;
}

static int id_ok(int id, const char *who)
{
    if (id >= 0 && id < INDICATOR_MAX_IDS) return 1;
    /* The DC's own wording, from 0x8c13ad20. */
    fprintf(stderr, "[indicator] %s: Indicator was out of range, contact the "
                    "coding department. (id=%d)\n", who, id);
    return 0;
}

/* The two functions share everything but the fade source and the life value,
 * which is exactly how the ROM has them -- FUN_8c082588 is a near-duplicate of
 * FUN_8c0822cc, not a separate implementation. */
static void indicator_show_common(int id, int x, int y, int fade_frames,
                                  int life, const char *text);

void indicator_show(int id, int x, int y, int fade_frames, const char *text)
{
    indicator_show_common(id, x, y, fade_frames, -1, text);
}

/* FUN_8c082588. The fade is not the caller's here: 0x8c0826d6 loads the fixed
 * 20.0 at 0x8c082704, scales it by the frame-rate global and truncates. */
void indicator_show_timed(int id, int x, int y, int life_frames, const char *text)
{
    indicator_show_common(id, x, y, indicator_fade_frames(), life_frames, text);
}

static void indicator_show_common(int id, int x, int y, int fade_frames,
                                  int life, const char *text)
{
    if (!g_ready) indicator_reset();
    if (!id_ok(id, "show")) return;

    int slot = g_id_to_slot[id];
    int is_new = 0;
    if (slot < 0) {
        is_new = 1;
        for (slot = 0; slot < INDICATOR_MAX_SLOTS; slot++)
            if (g_slots[slot].id == -1) break;
        if (slot == INDICATOR_MAX_SLOTS) {
            /* The DC's second error string, 0x8c13ad5c. */
            fprintf(stderr, "[indicator] Reached max amount of visible "
                            "indicators (%d)\n", INDICATOR_MAX_SLOTS);
            return;
        }
    }

    IndicatorSlot *s = &g_slots[slot];
    if (text && text[0]) snprintf(s->text, sizeof(s->text), "%s", text);
    else                 memset(s->text, 0, sizeof(s->text));

    g_id_to_slot[id] = slot;
    s->id = id;
    s->x  = (float)x;
    s->y  = (float)y;

    /* FUN_8c0822cc: a fresh slot takes the caller's fade length; re-showing a
     * slot that is already fading OUT just reverses the sign, so the widget
     * fades back in from wherever it had got to. */
    if (is_new)          s->fade = fade_frames;
    else if (s->fade < 0) s->fade = -s->fade;
    s->life = life;
}

void indicator_hide(int id, int frames, int mode)
{
    if (!g_ready) return;
    if (!id_ok(id, "hide")) return;
    int slot = g_id_to_slot[id];
    if (slot < 0) return;
    IndicatorSlot *s = &g_slots[slot];
    if (s->fade < 0) return;              /* already on the way out */
    s->fade = mode ? -frames : -1;
}

static int alpha_for(const IndicatorSlot *s)
{
    if (s->fade == 0) return 255;
    float f = (float)(s->fade < 0 ? -s->fade : s->fade) * 255.0f / (float)indicator_fade_frames();
    int a = (int)f;
    if (a > 255) a = 255;
    if (a < 0)   a = 0;
    return (s->fade < 0) ? a : 255 - a;
}

/* HH_INDICATOR_TEST=<frame>: drive the pool from outside and print what every
 * slot holds, frame by frame. Values, not a verdict -- the alpha ramp, the
 * slot allocation, the pool-full refusal and the release-on-fade-out are four
 * different behaviours and a single "ok" would hide which of them moved. */
static void indicator_selftest(void)
{
    static int  off = 0;
    static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_INDICATOR_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }

    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    if (f > want + 40) { off = 1; return; }

    if (f == want) {
        fprintf(stderr, "[ind-test] frame %ld: show 0x73 at (320,460) fade=15\n", f);
        /* Text id 1 = STRING_COLLECTION.CSV row 1, which the DC would resolve
         * through 0x8c2e2f0c. Printed below so the row is visible, not
         * asserted. */
        indicator_show(0x73, 0x140, 0x1cc, 0xf, locale_table_row("STRING_COLLECTION", 1));
        fprintf(stderr, "[ind-test] filling the pool: ");
        for (int i = 0; i < INDICATOR_MAX_SLOTS + 1; i++)
            indicator_show(i, 100 + i * 40, 120, 20, NULL);
        fprintf(stderr, "[ind-test] out-of-range probe: ");
        indicator_show(INDICATOR_MAX_IDS, 0, 0, 5, NULL);
    }
    if (f == want + 12) {
        fprintf(stderr, "[ind-test] frame %ld: hide 0x73 with a 15-frame fade\n", f);
        indicator_hide(0x73, 15, 1);
    }

    int used = 0;
    char buf[512]; int n = 0;
    for (int i = 0; i < INDICATOR_MAX_SLOTS; i++) {
        if (g_slots[i].id < 0) continue;
        used++;
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, " [%d]id=%d a=%d icon=%s txt='%s'",
                      i, g_slots[i].id, alpha_for(&g_slots[i]),
                      g_slots[i].icon[0] ? g_slots[i].icon : "-",
                      g_slots[i].text[0] ? g_slots[i].text : "-");
        if (n >= (int)sizeof(buf) - 40) break;
    }
    fprintf(stderr, "[ind-test] frame %ld: used=%d drawn=%d%s\n", f, used, g_visible, buf);
}

static void indicator_overlay(void)
{
    if (!game_mode_indicators()) return;     /* (841) FUN_8c04ddb4: 0x40 or mode 10 */
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    indicator_selftest();
    g_visible = 0;
    if (!g_ready) return;

    int any = 0;
    for (int i = 0; i < INDICATOR_MAX_SLOTS; i++) if (g_slots[i].id >= 0) any = 1;
    if (!any) return;

    if (!g_sprites_tried) {
        g_sprites_tried = 1;
        int a = hud_sprite_load(&g_item, "INDICATORITEM");
        fprintf(stderr, "[indicator] widget IndicatorItem=%s (%d tri-verts, "
                        "half extents %.1f x %.1f, tex=%u, TEXA '%s' %d frames, "
                        "seq %d)\n",
                a ? "ok" : "MISSING", g_item.count, g_item.hw, g_item.hh,
                g_item.tex, g_item.anim_name, g_item.frame_count, g_item.seq_len);
    }

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    /* The widgets are authored in DC screen units, so the scale that keeps
     * them the right size is the same viewport ratio, not a perspective one. */
    float scale = sy;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (int i = 0; i < INDICATOR_MAX_SLOTS; i++) {
        IndicatorSlot *s = &g_slots[i];
        if (s->id < 0) continue;

        int a = alpha_for(s);

        /* FUN_8c081af6's own order: advance the counters first, and a slot
         * whose fade-out reaches 0 is released before it can draw again. */
        /* (830) once per DC frame (30 Hz), not per drawn frame: life and
         * fades are in DC frames -- "New objective" stood 2.5 s, not 5 */
        int gone = 0;
        /* (842) x2 in ordinary play: FUN_8c04ddb4 calls FUN_8c081af6 twice */
        int passes = asb_logic_steps() * game_mode_indicator_passes();
        for (int st = 0; st < passes && !gone; st++) {
            if (s->fade == 0) {
                if (s->life > 0) s->life--;
                else if (s->life == 0) { indicator_hide(s->id, 15, 1); }
            } else if (s->fade < 0) {
                s->fade++;
                if (s->fade == 0) {
                    g_id_to_slot[s->id] = -1;
                    s->id = -1;
                    gone = 1;
                }
            } else {
                s->fade--;
            }
        }
        if (gone) continue;

        unsigned int mod = ((unsigned int)a << 24) | 0x00FFFFFFu;
        float px = hox + s->x * sx, py = hoy + s->y * sy;
        /* The id IS the icon: FUN_8c0822cc writes it as a u16 into the
         * widget at *(w+0x1a8)+8, which is the TEXA frame selector, and
         * IndicatorItem's TEXA block is `InvItems` -- one frame per inventory
         * icon. That is what an "indicator" is: an item icon on screen. */
        const char *icon = NULL;
        hud_sprite_draw_frame(&g_item, px, py, scale, mod, s->id, &icon);
        if (icon) snprintf(s->icon, sizeof(s->icon), "%s", icon);

        /* The DC draws the slot's own 20-byte text buffer alongside the icon
         * (FUN_8c081af6, colour `alpha << 0x18 | 0xffffff` -- i.e. white
         * modulated by the same fade). Empty unless the caller passed a text
         * id, which is the usual case, so this normally draws nothing. */
        if (s->text[0])
        {
            /* (1911) 0x8c081db2: FUN_8c0e9168 CENTRES the line on x - 2, y + 15.
             * It was drawn from x to the right, 13 units too low.
             * HH_IND_TEXT_OLD=1 = alt. */
            static int old = -1;
            if (old < 0) { const char *e = getenv("HH_IND_TEXT_OLD"); old = e && e[0] == '1'; }
            const Font2DFont *f = ui_text_font("font_estilesmall");
            int w = f ? (int)font2d_text_width(f, s->text, 1.0f) : 0;
            if (old) ui_text_push_screen_text("font_estilesmall", (int)s->x, (int)s->y + 28, mod, 1, s->text);
            /* (1912) at once, not queued: a queued line of life 1 was dropped
             * undrawn whenever the next picture carried a logic tick */
            else     ui_text_draw_now("font_estilesmall", (int)s->x - 2 - w / 2, (int)s->y + 15, mod, s->text);
            glDisable(GL_DEPTH_TEST); glEnable(GL_BLEND);   /* font2d_draw leaves them the other way round */
        }
        g_visible++;
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* (1477) The quick-select wheel's item icon: FUN_8c0ae260 draws the same
 * IndicatorItem widget (0x8c243ed8) through FUN_8c0c5ce4 with the item id as
 * its TEXA frame.  (x, y) are centre-relative DC units, y down, like
 * FUN_8c0c57ec's positions. */
void indicator_draw_item_icon(int id, float x, float y, int alpha)
{
    if (id <= 0 || alpha <= 0) return;
    if (!g_sprites_tried) {
        g_sprites_tried = 1;
        hud_sprite_load(&g_item, "INDICATORITEM");
    }
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy, hox, hoy;
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (alpha > 255) alpha = 255;
    hud_sprite_draw_frame(&g_item, hox + (320.0f + x) * sx, hoy + (240.0f + y) * sy, sy,
                          ((unsigned)alpha << 24) | 0x00FFFFFFu, id, NULL);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void indicator_init(void)
{
    if (!g_ready) indicator_reset();
    if (g_installed) return;
    kmyAddOverlayHook(indicator_overlay);
    g_installed = 1;
}

void indicator_shutdown(void)
{
    hud_sprite_free(&g_item);
    g_sprites_tried = 0;
    indicator_reset();
}
