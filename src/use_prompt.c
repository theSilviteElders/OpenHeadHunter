/* use_prompt.c -- see use_prompt.h for the ROM derivation. */

#include "use_prompt.h"
#include "game_mode.h"
#include "asb_level.h"
#include "hud_sprite.h"
#include "ui_text.h"
#include "locale.h"
#include "kamui2.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"
#include "video_mode.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DC_SCREEN_W 640.0f
#define DC_SCREEN_H 480.0f

/* 0x8c081f4c / 0x8c082030, both 20.0 -- and the same 20 the alpha ramp uses. */
#define PROMPT_FADE_FRAMES 20
/* 0x8c081f5c / 0x8c082040. */
#define PROMPT_SLIDE_STEP  10.0f
/* FUN_8c08281a's own start values, 0x8c082924/0x8c08292c/0x8c082934: x is
 * off-screen left and the fade counter walks it in. */
#define PROMPT_START_X   (-380.0f)
#define PROMPT_START_Y    ( 160.0f)
#define PROMPT_TIMED_Y    ( 180.0f)   /* FUN_8c082966, 0x8c082a7c */
#define PROMPT_START_W    (   1.2f)
/* FUN_8c082b48 (mode 1) uses DIFFERENT literals -- 0x8c082c58/c60/c68 -- and
 * this was a real bug in the first cut here: mode 1 does not slide, so giving
 * it the sliding variant's start left it parked off-screen at x = -380 for its
 * whole life. Its own x is -260, i.e. already in place, which also happens to
 * be where the sliding one settles (measured -247.7). */
#define PROMPT_ICON_START_X (-260.0f)
/* Line 231 of the ticker: the caption sits at pos + (0x122, 0xdd). */
#define PROMPT_CAPTION_DX 0x122
#define PROMPT_CAPTION_DY 0x0dd
/* The draw block, now fully decoded (0x8c0820f6..0x8c08227e). Both modes draw
 * a plate and then the icon, and the record's `w` field is not state at all --
 * the ticker overwrites it around every single draw call:
 *
 *   mode 0:  w = 1.2; draw IndicatorBG at pos
 *            w = 1.1; pos += (40, 20); draw IndicatorItem; pos -= (40, 20)
 *   mode 1:  w = 1.2; draw Use_bg at pos          (via FUN_8c0c5d1c, not ..ce4)
 *            w = 1.1; draw IndicatorItem at pos   (no offset)
 *
 * So `Hud\Use_bg` IS drawn -- an earlier note here said no draw of it was
 * found, which was simply reading too little of the block: it is mode 1's
 * plate, exactly where mode 0 puts IndicatorBG. Retracted.
 *
 * (1710) CORRECTED: `w` is no size.  FUN_8c0c57ec takes pos[2] as the DEPTH
 * (vertex z and 1/z, 0x8c0c5854..0x8c0c5860) and the size from fr4, which is
 * 1.0 (`fldi1 fr4`) at all four draws here; a vertex lands at pos + model
 * coordinate, so the model's ORIGIN sits at pos, not the centre of its hull.
 * IndicatorBG is authored from y = +3 to -50: centring it lifted the plate
 * 28 px and left the icon hanging out of its lower edge.  Confirmed against
 * a picture of the original (plate y 397..450, icon centre 420).
 * HH_PROMPT_OLD=1 = the old scales, centring, fade and 20-frame slide. */
#define PROMPT_PLATE_W  1.2f
#define PROMPT_ICON_W   1.1f
#define PROMPT_ICON_DX  ( 40.0f)
#define PROMPT_ICON_DY  ( 20.0f)

typedef struct {
    float x, y, w;      /* +0x0c / +0x10 / +0x14 */
    int   id;           /* +0x18, -1 = free */
    int   fade;         /* +0x1c */
    int   life;         /* +0x20 */
    int   mode;         /* +0x28 */
    char  caption[64];  /* the DC keeps only the string id at +0x24 */
} PromptSlot;

static int prompt_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PROMPT_OLD"); v = (e && e[0] == '1'); }
    return v;
}

/* (1710) trunc(20 * G_8c147b38), G = 1 at 60 Hz and 25/30 at 50 Hz: 20 or 16
 * frames.  The slide sums over them, so the plate rests at x = -247.7 (60 Hz)
 * or -273.1 (50 Hz; the original's picture shows -273). */
static int prompt_fade_frames(void)
{
    return prompt_old() ? PROMPT_FADE_FRAMES : PROMPT_FADE_FRAMES * video_tick_rate() / 30;
}

static PromptSlot g_slots[USE_PROMPT_MAX_SLOTS];
static int find_slot(int icon_id);
static int g_ready = 0, g_installed = 0, g_visible = 0;

static HudSprite g_item, g_bg, g_usebg;
static int       g_sprites_tried = 0;

int use_prompt_visible_count(void) { return g_visible; }

int use_prompt_is_showing(int icon_id)
{
    if (!g_ready) return 0;
    return find_slot(icon_id) >= 0;
}

void use_prompt_reset(void)
{
    for (int i = 0; i < USE_PROMPT_MAX_SLOTS; i++) {
        memset(&g_slots[i], 0, sizeof(g_slots[i]));
        g_slots[i].id   = -1;
        g_slots[i].life = -1;
    }
    g_ready = 1;
    g_visible = 0;
}

/* FUN_8c0817e8 */
static int alloc_slot(void)
{
    for (int i = 0; i < USE_PROMPT_MAX_SLOTS; i++)
        if (g_slots[i].id == -1) return i;
    return -1;
}

/* FUN_8c08182c */
static int find_slot(int icon_id)
{
    for (int i = 0; i < USE_PROMPT_MAX_SLOTS; i++)
        if (g_slots[i].id == icon_id) return i;
    return -1;
}

static void prompt_show_common(int icon_id, const char *caption, int life, int mode)
{
    if (!g_ready) use_prompt_reset();
    int i = alloc_slot();
    if (i < 0) return;                    /* the DC has no error string here */

    PromptSlot *s = &g_slots[i];
    s->id   = icon_id;
    s->life = life;
    s->fade = prompt_fade_frames();
    s->x    = (mode == 1) ? PROMPT_ICON_START_X : PROMPT_START_X;
    s->y    = (mode == 0 && life >= 0 && !prompt_old()) ? PROMPT_TIMED_Y : PROMPT_START_Y;
    s->w    = PROMPT_START_W;
    s->mode = mode;
    /* No caption given: take the one the DC would have. `FUN_8c07b210` parses
     * `Locale\Inventory.csv` into 128-byte rows and the prompt draws row
     * `icon_id` -- the same index that picks the icon. So the default is not a
     * placeholder, it is the real string. */
    const char *row = (caption && caption[0]) ? caption : locale_inventory_row(icon_id);
    if (row && row[0]) snprintf(s->caption, sizeof(s->caption), "%s", row);
    else               s->caption[0] = '\0';
}

void use_prompt_show(int icon_id, const char *caption)
{
    prompt_show_common(icon_id, caption, -1, 0);
}

void use_prompt_show_timed(int icon_id, const char *caption, int life_frames)
{
    prompt_show_common(icon_id, caption, life_frames, 0);
}

void use_prompt_show_icon(int icon_id)
{
    /* FUN_8c082b48: life 20, mode 1, no caption. */
    prompt_show_common(icon_id, NULL, 20, 1);
}

void use_prompt_hide(int icon_id, int mode)
{
    if (!g_ready) return;
    int i = find_slot(icon_id);
    if (i < 0) return;
    PromptSlot *s = &g_slots[i];
    if (s->fade < 0) return;              /* already leaving */
    s->fade = mode ? -prompt_fade_frames() : -1;
}

static int alpha_for(const PromptSlot *s)
{
    /* (1710) the ticker writes 0xff into the models' alpha (0x8c08218c) and
     * never a ramp; the ramp belongs to the indicator table (FUN_8c081af6's
     * first loop).  The plate only slides. */
    if (!prompt_old()) return 255;
    if (s->fade == 0) return 255;
    int m = s->fade < 0 ? -s->fade : s->fade;
    int a = m * 255 / PROMPT_FADE_FRAMES;
    if (a > 255) a = 255;
    if (a < 0)   a = 0;
    return (s->fade < 0) ? a : 255 - a;
}

static void prompt_selftest(void);

static void prompt_overlay(void)
{
    if (!game_mode_indicators()) return;     /* (842) FUN_8c04ddb4: 0x40 or mode 10 */
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    prompt_selftest();
    g_visible = 0;
    if (!g_ready) return;

    int any = 0;
    for (int i = 0; i < USE_PROMPT_MAX_SLOTS; i++) if (g_slots[i].id >= 0) any = 1;
    if (!any) return;

    if (!g_sprites_tried) {
        g_sprites_tried = 1;
        int a = hud_sprite_load(&g_item,  "INDICATORITEM");
        int b = hud_sprite_load(&g_bg,    "INDICATORBG");
        int c = hud_sprite_load(&g_usebg, "USE_BG");
        fprintf(stderr, "[use-prompt] widgets: Item=%s(%d) BG=%s(%d, %.1f x %.1f) "
                        "Use_bg=%s(%d, %.1f x %.1f)\n",
                a ? "ok" : "MISSING", g_item.count,
                b ? "ok" : "MISSING", g_bg.count,    g_bg.hw,    g_bg.hh,
                c ? "ok" : "MISSING", g_usebg.count, g_usebg.hw, g_usebg.hh);
    }

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float rx, ry, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &rx, &ry, &hox, &hoy);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (int i = 0; i < USE_PROMPT_MAX_SLOTS; i++) {
        PromptSlot *s = &g_slots[i];
        if (s->id < 0) continue;

        int a = alpha_for(s);

        /* (831) life, fades and the slide step are DC frames (30 Hz) --
         * once per logic tick, not per drawn frame, as indicator.c (830) */
        int gone = 0;
        /* (842) x2 in ordinary play: FUN_8c04ddb4 calls FUN_8c081af6 twice */
        int passes = asb_logic_steps() * game_mode_indicator_passes();
        for (int st = 0; st < passes && !gone; st++) {
            if (s->fade == 0) {
                if (s->life > 0) s->life--;
                else if (s->life == 0) use_prompt_hide(s->id, 1);
            } else if (s->fade < 0) {
                if (s->mode == 0) {
                    float t = fabsf((float)s->fade + 1.0f) / (float)prompt_fade_frames();
                    s->x -= PROMPT_SLIDE_STEP * cosf((float)M_PI * 0.5f * t);
                }
                s->fade++;
                if (s->fade == 0) { s->id = -1; gone = 1; }
            } else {
                if (s->mode == 0) {
                    float t = (float)s->fade / (float)prompt_fade_frames();
                    s->x += PROMPT_SLIDE_STEP * sinf((float)M_PI * 0.5f * t);
                }
                s->fade--;
            }
        }
        if (gone) continue;

        /* Centred DC coordinates -> viewport pixels. */
        float px = hox + (s->x + DC_SCREEN_W * 0.5f) * rx;
        float py = hoy + (s->y + DC_SCREEN_H * 0.5f) * ry;
        unsigned int mod = ((unsigned int)a << 24) | 0x00FFFFFFu;

        /* The plate: IndicatorBG in mode 0, Use_bg in mode 1. */
        const HudSprite *pl = s->mode == 0 ? &g_bg : &g_usebg;
        float pw = PROMPT_PLATE_W, iw = PROMPT_ICON_W, pcx = 0.0f, pcy = 0.0f;
        if (!prompt_old()) { pw = iw = 1.0f; pcx = pl->ox; pcy = pl->oy; }   /* (1710) */
        hud_sprite_draw(pl, px + pcx * rx, py - pcy * ry, pw * ry, mod);

        /* The icon, offset only in mode 0. */
        float ix = (s->mode == 0) ? px + PROMPT_ICON_DX * rx : px;
        float iy = (s->mode == 0) ? py + PROMPT_ICON_DY * ry : py;
        const char *icon = NULL;
        hud_sprite_draw_frame(&g_item, ix, iy, iw * ry, mod, s->id, &icon);

        if (s->mode == 0 && s->caption[0]) {
            /* One frame at a time -- the prompt owns the line, so it is
             * re-pushed while it is up rather than queued once. */
            ui_text_push_screen_text("font_estilesmall",
                                     (int)(s->x + PROMPT_CAPTION_DX),
                                     (int)(s->y + PROMPT_CAPTION_DY),
                                     mod, 1, s->caption);
        }
        g_visible++;
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* HH_PROMPT_TEST=<frame>: drive all three show variants and print the slide,
 * the alpha and which icon each slot resolved to, frame by frame. */
static void prompt_selftest(void)
{
    static int off = 0; static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_PROMPT_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }
    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    if (f > want + 45) { off = 1; return; }

    const char *one = getenv("HH_PROMPT_TEST_ID");   /* one plate only, this item id */
    if (one && one[0]) {
        if (f == want) use_prompt_show(atoi(one), NULL);
    } else if (f == want) {
        fprintf(stderr, "[prompt-test] frame %ld: show(6,\"USE CROWBAR\"), "
                        "show_timed(1,\"DECOY\",10), show_icon(5)\n", f);
        use_prompt_show(6, NULL);            /* caption from Inventory.csv row 6 */
        use_prompt_show_timed(1, NULL, 10);  /* row 1 */
        use_prompt_show_icon(5);
    }
    if (f == want + 30 && !(one && one[0])) {
        fprintf(stderr, "[prompt-test] frame %ld: hide(6, mode 1)\n", f);
        use_prompt_hide(6, 1);
    }

    char buf[512]; int n = 0, used = 0;
    for (int i = 0; i < USE_PROMPT_MAX_SLOTS; i++) {
        if (g_slots[i].id < 0) continue;
        used++;
        n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                      " [%d]id=%d mode=%d fade=%d a=%d x=%.1f cap='%s'",
                      i, g_slots[i].id, g_slots[i].mode, g_slots[i].fade,
                      alpha_for(&g_slots[i]), g_slots[i].x,
                      g_slots[i].caption[0] ? g_slots[i].caption : "-");
        if (n >= (int)sizeof(buf) - 60) break;
    }
    fprintf(stderr, "[prompt-test] frame %ld: used=%d drawn=%d%s\n", f, used, g_visible, buf);
}

void use_prompt_init(void)
{
    if (!g_ready) use_prompt_reset();
    if (g_installed) return;
    kmyAddOverlayHook(prompt_overlay);
    g_installed = 1;
}

void use_prompt_shutdown(void)
{
    hud_sprite_free(&g_item);
    hud_sprite_free(&g_bg);
    hud_sprite_free(&g_usebg);
    g_sprites_tried = 0;
    use_prompt_reset();
}
