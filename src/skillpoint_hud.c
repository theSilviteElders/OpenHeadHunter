/* skillpoint_hud.c -- see skillpoint_hud.h for the ground truth. */

#include "licence.h"
#include "locale.h"
#include "pause_menu.h"
#include "ui_text.h"
#include "skillpoint_hud.h"
#include "hud_sprite.h"
#include "game_mode.h"
#include "asb_level.h"
#include "bike.h"
#include "kamui2.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"

#define DC_SCREEN_W 640.0f
#define DC_SCREEN_H 480.0f

#define SP_DIGITS   8    /* four for the value, four for the target */
#define SP_HIST     15   /* FUN_8c049130's smoothing window */
#define SP_UVSLOTS  8    /* one digit quad's UV entries */

/* 0x8c149f40 -- indexed by tier+1, tier being numbered flag 12 (-1..3).
 * Entries 5..7 are the ROM's own trailing 0,0,1; kept verbatim rather than
 * trimmed, because `FUN_8c049420` bails at index 4 and never reads past it,
 * and a shortened table would hide that if the guard ever changes. */
static const int g_tier_target[8] = { 250, 500, 800, 1300, 1300, 0, 0, 1 };

static HudSpriteGroups g_digits;      /* counter_skillpoint */
static HudSpriteGroups g_back;        /* counter_skillpoint_back */
static int   g_loaded;                /* both widgets resolved */
static int   g_tried;                 /* load attempted for this archive */
static int   g_installed;

/* The base UV template. The DC copies digit wheel 0's eight UV entries into
 * 0x8c20c3d4 once, at spawn, and every wheel then draws `base[i] + delta` --
 * so all eight share ONE template. Reproduced literally. */
static float g_base_uv[SP_UVSLOTS][2];
static int   g_have_base;

static float g_cur;                   /* DAT_8c149f38 -- displayed value */
static float g_target = 350.0f;       /* DAT_8c149f3c -- tier target; 350 is the ROM image's value (2088) */
static float g_ramp;                  /* DAT_8c149f30 -- accumulated rate */
static float g_peak;                  /* DAT_8c149f2c -- peak intensity */
static float g_reach_stamp;           /* _DAT_8c20c3c4 -- see integrate() */

/* The ROM's own two tier tables, both 5 floats indexed by tier+1.
 * 0x8c133d9c feeds the ramp, 0x8c133db0 scales the penalty -- so a mistake
 * is free at tier -1 and costs 5.5x at the top. */
static const float k_gain[5]    = { 0.5f, 0.4f, 0.3f, 0.25f, 0.2f };
static const float k_penalty[5] = { 0.0f, 1.0f, 2.0f, 5.0f,  5.5f };
#define SP_RAMP_MAX 0.35f             /* DAT_8c149f34's static init */
static int   g_hist[2][SP_HIST];      /* 0x8c20c414 / 0x8c20c450 */
static float g_anchor;                /* _DAT_8c20c3c8 -- slide timestamp */
static int   g_prev_int;              /* _DAT_8c20c3cc */
static int   g_goal;                  /* _DAT_8c20c3d0 -- API[109] */
static float g_clock;                 /* DAT_8c147b28 -- seconds since init */

static int   g_selftest_frames;   /* HH_SKILLPOINT_TEST: frames left to print */

static float selftest_seed(void);
static float g_selftest_tick;

/* ------------------------------------------------------------------ */

static int progress_tier(void) { return asb_numbered_flag_query(12); }

static int tier_index(void)
{
    int i = progress_tier() + 1;             /* FUN_8c049270's `iVar1 + 1` */
    if (i < 0) i = 0;
    if (i > 7) i = 7;
    return i;
}

void skillpoint_hud_reset(void)
{
    hud_sprite_free_groups(&g_digits);
    hud_sprite_free_groups(&g_back);
    g_loaded = g_tried = g_have_base = 0;
}

static float s_hox, s_hoy;   /* (1174) */
static void capture_base_uv(void)
{
    /* Digit wheel 0 is the first group; its own UV window starts at
     * `uv_base`, so slot i is the model's uv[uv_base + i]. */
    if (g_digits.ngroups < 1 || !g_digits.uv) return;
    const HudSpriteGroup *g0 = &g_digits.group[0];
    for (int i = 0; i < SP_UVSLOTS; i++) {
        int ui = g0->uv_base + i;
        if (ui < 0 || ui >= g_digits.uv_count) return;
        g_base_uv[i][0] = g_digits.uv[ui * 2 + 0];
        g_base_uv[i][1] = g_digits.uv[ui * 2 + 1];
    }
    g_have_base = 1;
}

static void load_widgets(void)
{
    if (g_tried) return;
    g_tried = 1;

    int a = hud_sprite_load_groups(&g_digits, "COUNTER_SKILLPOINT");
    int b = hud_sprite_load_groups(&g_back,   "COUNTER_SKILLPOINT_BACK");
    if (a) capture_base_uv();

    g_loaded = (a && g_digits.ngroups >= SP_DIGITS && g_have_base);

    fprintf(stderr,
            "[skillpoint] counter_skillpoint=%s (%d groups, uv %d, base=%s) "
            "counter_skillpoint_back=%s (%d groups)\n",
            a ? "ok" : "MISSING", g_digits.ngroups, g_digits.uv_count,
            g_have_base ? "yes" : "no",
            b ? "ok" : "MISSING", g_back.ngroups);
    if (a && g_digits.ngroups < SP_DIGITS)
        fprintf(stderr, "[skillpoint] only %d digit wheels, expected %d -- "
                        "not drawing\n", g_digits.ngroups, SP_DIGITS);
}

/* ------------------------------------------------------------------ */
/* API[108] -- FUN_8c049270                                            */

void skillpoint_hud_spawn(void)
{
    load_widgets();

    for (int h = 0; h < 2; h++)
        for (int i = 0; i < SP_HIST; i++) g_hist[h][i] = 0;

    g_goal   = 0;                                   /* _DAT_8c20c3d0 = 0 */
    g_ramp   = 0.0f;
    g_peak   = 0.0f;
    g_target = (float)g_tier_target[tier_index()];  /* DAT_8c149f3c */

    float seed = selftest_seed();
    if (seed > 0.0f) g_cur = seed;

    /* `if (!(target > current)) current = target - 1` -- so a counter that is
     * already at or past its goal still has one tick to run, which is what
     * makes it animate on entering the level instead of sitting still. */
    if (!(g_target > g_cur)) {
        g_cur  = g_target - 1.0f;
        /* FUN_8c049270 writes both of these directly, WITHOUT the
         * SP_RAMP_MAX clamp the award path applies -- 4.5 * 5 * 5 per frame
         * closes that one point immediately, which is how the panel manages
         * to pop in and fire its goal on level entry. Transcribed, not
         * tidied. */
        g_peak = 5.0f;
        g_ramp = 5.0f;
    }

    g_anchor   = g_clock - 5000.0f;   /* -5000.0 + DAT_8c147b28: hidden */
    g_prev_int = (int)g_cur;

    fprintf(stderr, "[skillpoint] spawn: tier=%d target=%d current=%.0f\n",
            progress_tier(), (int)g_target, g_cur);
}

int   skillpoint_hud_goal_reached(void) { return g_goal; }
float skillpoint_hud_value(void)        { return g_cur; }
float skillpoint_hud_target(void)       { return g_target; }
void  skillpoint_hud_restore(float value)
{
    if (value != g_cur) fprintf(stderr, "[skillpoint] %.1f -> %.1f (snapshot)\n", g_cur, value);
    g_cur = value;
}
/* FUN_8c048f90: points, ramp, target 350 (2088); its 0x8c149f54 = 0 has no reader */
void  skillpoint_hud_new_game(void)     { g_cur = 0.0f; g_ramp = 0.0f; g_target = 350.0f; }

/* FUN_8c049978 */
void skillpoint_hud_award(float x)
{
    int idx = tier_index();
    if (idx == 7) return;                    /* the ROM's own early out */
    if (idx > 4) return;                     /* table is 5 wide */
    if (x * 15.0f > g_peak) g_peak = x * 15.0f;
    g_ramp += x * k_gain[idx];
    if (g_ramp > SP_RAMP_MAX) g_ramp = SP_RAMP_MAX;
}

/* FUN_8c049a14 */
void skillpoint_hud_penalty(float x)
{
    int idx = tier_index();
    if (idx == 7) return;
    if (idx > 4) return;
    g_ramp = 0.0f;
    g_peak = 0.0f;
    /* The DC skips the deduction once the counter is parked on the target --
     * an exact float compare, and it is exact because integrate() below
     * assigns the target rather than converging on it. */
    if (g_cur != g_target) {
        g_cur -= x * k_penalty[idx];
        if (g_cur < 0.0f) g_cur = 0.0f;
    }
}

/* The second half of FUN_8c049420, after the digits are drawn. */
/* (1970) HH_SKILLPOINT_OLD=1 = alt: once a drawn frame, and no decay */
static int skillpoint_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_SKILLPOINT_OLD"); o = e && e[0] == '1'; }
    return o;
}

/* (2086) REACHING THE SCORE, FUN_8c049420 0x8c049708..0x8c04992c.  The tier's
 * score only counts in its own chapter: numbered flag 29 must equal
 * {0, 3, 5, 6, 7}[tier + 1] (0x8c133d64).  Then, in the tick the counter gets
 * there, event 30 (120, 0) goes to the level script -- it puts the way to
 * LEILA on the radar and the map -- and API[109]'s flag is set; and for the
 * next 3.14 s row 112 "LEVEL REACHED! GO TO LEILA!" stands in Font_Location at
 * (320, 240), centred, with sin(t) as its alpha, while the chapter's three
 * training licences (0..2, 4..6, 8..10, 12..14) become available.  The port had
 * only the flag, without the chapter.  HH_SKILLPOINT_GOAL_OLD=1 = alt. */
static int goal_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_SKILLPOINT_GOAL_OLD"); o = e && e[0] == '1'; }
    return o;
}
static int goal_chapter(void)
{
    static const int k_chapter[5] = { 0, 3, 5, 6, 7 };
    int i = tier_index();
    return i >= 0 && i < 5 && asb_numbered_flag_query(29) == k_chapter[i] ? i : -1;
}
static void goal_banner(void)
{
    float t = g_clock - g_reach_stamp;
    if (goal_old() || t <= 0.0f || t >= 3.14f) return;
    int group = goal_chapter();
    if (group < 0) return;
    licence_make_group_available(group);          /* nothing for the fifth row */
    const char *s = locale_table_row("STRING_COLLECTION", 112);
    if (!s) return;
    unsigned argb = ((unsigned)(int)(sinf(t) * 255.0f) << 24) | 0xffffffu;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float y = 240.0f, lh = ui_text_line_height("Font_Location");
    while (*s) {                                  /* the other languages have two rows */
        char row[96]; size_t k = 0;
        while (*s && *s != '\n' && !(s[0] == '\\' && s[1] == 'n') && k + 1 < sizeof row) row[k++] = *s++;
        row[k] = 0;
        float px, py, sc;
        pause_menu_place_text(vw, vh, 320.0f, y, PM_ALIGN_C, ui_text_measure("Font_Location", row), &px, &py, &sc);
        ui_text_draw_scaled("Font_Location", px, py, sc, argb, row);
        y += lh;
        if (*s == '\n') s++; else if (*s == '\\') s += 2;
        else if (*s) break;
    }
}

static void integrate(void)
{
    /* `if (target > cur) { reach_stamp = now; goal = 0 }` -- the stamp says
     * "still climbing as of this frame". */
    if (g_target > g_cur) {
        g_reach_stamp = g_clock;
        g_goal = 0;
    }

    g_cur += 4.5f * g_peak * g_ramp;

    if (!(g_target > g_cur)) {
        g_cur = g_target;
        /* Only when the stamp is THIS frame's clock, i.e. the frame the
         * counter crossed its target -- so the goal fires exactly once
         * instead of every frame afterwards. */
        if (g_clock == g_reach_stamp && g_goal == 0 && (goal_old() || goal_chapter() >= 0)) {
            g_goal = 1;
            if (!goal_old()) asb_event_to_level_script(30, 120, 0);
        }
    }
    /* (1970) 0x8c049930..0x8c049952, the function's tail: both fall again every
     * tick.  The port had left this out: once above 150 km/h the counter ran on
     * at any speed.  With it the first point shows near 170 km/h. */
    if (!skillpoint_old()) {
        g_peak *= 0.9f;
        g_ramp -= 0.0015f;
        if (g_ramp < 0.0f) g_ramp = 0.0f;
    }
}

/* ------------------------------------------------------------------ */
/* The odometer -- FUN_8c049130                                        */

/* One wheel's value, smoothed over the last 15 samples. `hist` holds
 * floorf() of the raw value; the DC divides by 1000/100/10/1 per digit,
 * floors, averages, then takes it mod 10. The averaging is what gives the
 * fractional part that rolls the wheel. */
static float wheel_value(const int *hist, float divisor)
{
    float acc = 0.0f;
    for (int i = 0; i < SP_HIST; i++)
        acc += floorf((float)hist[i] / divisor);
    acc /= (float)SP_HIST;
    return fmodf(acc, 10.0f);
}

static void push_history(int *hist, float value)
{
    for (int i = SP_HIST - 2; i >= 0; i--) hist[i + 1] = hist[i];
    hist[0] = (int)floorf(value);
}

/* FUN_8c048fc8: one wheel's UV delta. 17/128 is the cell pitch of
 * skill_point.PVR.
 *
 * The atlas runs in COLUMNS, not rows: digits 0-5 go DOWN the first 17-px
 * column and 6-9 down the second (whose remaining two cells are a spare `0`
 * and a `/`). So the wheel value moves V and the 6-and-up case steps U by one
 * column -- which is also what the ROM stores: FUN_8c048fc8 keeps the two
 * deltas at @(0,r15) and @(4,r15), and the write loop adds @(0,r15) to
 * `base[i].u` and @(4,r15) to `base[i].v`. Writing that pair the other way
 * round is the whole difference between digits and a column of slashes, and
 * it is not visible in the disassembly alone -- the first version of this
 * function had them swapped and only the rendered frame said so. */
static void wheel_uv_delta(float v, float *du, float *dv)
{
    v = fmodf(v, 10.0f);
    if (6.0f > v) { *dv = v * 17.0f / 128.0f;          *du = 0.0f; }
    else          { *dv = (v - 6.0f) * 17.0f / 128.0f; *du = 17.0f / 128.0f; }
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */

static void draw_group(const HudSpriteGroup *g, float ox, float oy,
                       float sx, float sy, float du, float dv, int use_base)
{
    if (!g || g->count < 3) return;

    if (g->tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g->tex);
        hud_sprite_bind_filter(g->filter);   /* (1464) */
        glBlendFunc(GL_SRC_ALPHA,
                    g->additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_TEXTURE_2D);
    }

    glBegin(GL_TRIANGLES);
    for (int i = 0; i < g->count; i++) {
        const HudSpriteGVert *v = &g->verts[i];
        float u = v->u, w = v->v;
        if (use_base && v->uvslot >= 0 && v->uvslot < SP_UVSLOTS) {
            u = g_base_uv[v->uvslot][0] + du;
            w = g_base_uv[v->uvslot][1] + dv;
        }
        glColor4f((float)v->r / 255.0f, (float)v->g / 255.0f,
                  (float)v->b / 255.0f, (float)v->a / 255.0f);
        glTexCoord2f(u, w);
        /* Model Y is up, screen Y is down -- same convention as
         * hud_sprite.c's draw_geometry(). */
        glVertex2f(s_hox + (ox + v->x) * sx, s_hoy + (oy - v->y) * sy);
    }
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

/* The slide offset, straight out of FUN_8c049420's four-branch ladder. */
static float slide_offset(void)
{
    float t = g_clock - g_anchor;
    if (t < 0.5f) return 440.0f * t - 220.0f;
    if (t < 3.5f) return 0.0f;
    if (t < 4.0f) return -440.0f * (t - 3.5f);
    return -220.0f;
}

static void retrigger_slide(void)
{
    /* `if (anchor + 0.5 > now)` -- already sliding in, leave it alone. */
    if (g_anchor + 0.5f > g_clock) return;
    if (g_anchor + 3.5f > g_clock) { g_anchor = g_clock - 0.5f; return; }
    if (g_anchor + 4.0f > g_clock) {
        /* Mid slide-out: mirror how far out it got back into the slide-in,
         * so a re-trigger reverses instead of jumping. */
        g_anchor = 2.0f * g_clock - g_anchor - 4.0f;
        return;
    }
    g_anchor = g_clock;
}

/* HH_SKILLPOINT_TEST=<score>: seed the counter with a real score so the panel
 * has something to roll to, and print what each wheel actually resolves to for
 * the first 40 frames. A value of 1 only prints. */
static float selftest_seed(void)
{
    const char *env = getenv("HH_SKILLPOINT_TEST");
    if (!env || !*env) return -1.0f;
    float v = (float)atof(env);
    if (v <= 0.0f) return -1.0f;
    g_selftest_frames = 40;
    const char *tick = getenv("HH_SKILLPOINT_TICK");
    if (tick && *tick) g_selftest_tick = (float)atof(tick);
    return (v > 1.0f) ? v : 0.0f;
}

static void selftest(void)
{
    if (g_selftest_frames <= 0) return;
    g_selftest_frames--;

    /* Print the four wheel values of both groups plus the derived UV deltas,
     * so a run says what it actually drew rather than that it drew. */
    char buf[320]; int n = 0;
    for (int h = 0; h < 2; h++) {
        float div = 1000.0f;
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, h ? "  tgt" : "  cur");
        for (int d = 0; d < 4; d++) {
            float wv = wheel_value(g_hist[h], div);
            float du, dv; wheel_uv_delta(wv, &du, &dv);
            n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                          " %.2f(u%+.4f v%+.4f)", wv, du, dv);
            div /= 10.0f;
        }
    }
    fprintf(stderr, "[skillpoint-test] cur=%.1f target=%.0f goal=%d "
                    "ramp=%.3f peak=%.2f slide=%+.1f%s\n",
            g_cur, g_target, g_goal, g_ramp, g_peak, slide_offset(), buf);
}

static void skillpoint_overlay(void)
{
    g_clock += kmyGetDeltaTime();

    if (!game_mode_world_hud()) return;      /* (841) FUN_8c04ddb4: flag 0x40, no letterbox */
    if (kmyOverlaySuppressed()) return;

    /* FUN_8c049420's own three guards, in its order. */
    if (game_mode_get() != 6) return;             /* MOTORBIKE only */
    if (asb_cond_flag_query(0xbd, 1)) return;
    int idx = tier_index();
    if (idx == 4) return;                         /* last tier: no panel */

    load_widgets();
    if (!g_loaded) return;

    /* HH_SKILLPOINT_TICK: feed the counter every frame through the ordinary
     * award path, the same call FUN_8c0f2ff4 makes on the DC. It drives the
     * real ramp -- it does not fake the animation. */
    if (g_selftest_tick > 0.0f)      skillpoint_hud_award(g_selftest_tick);
    else if (g_selftest_tick < 0.0f) skillpoint_hud_penalty(-g_selftest_tick);

    g_target = (float)g_tier_target[idx];

    const int steps = skillpoint_old() ? 1 : asb_logic_steps();   /* (1970) FUN_8c049420 runs once a game tick */
    for (int n = 0; n < steps; n++) { push_history(g_hist[0], g_cur); push_history(g_hist[1], g_target); }

    if ((int)g_cur != g_prev_int && getenv("HH_SKILLPOINT_TRACE"))
        fprintf(stderr, "[skillpoint] %d bei %d km/h (Zuwachs %.3f, Spitze %.3f)\n", (int)g_cur, bike_kmh(), g_ramp, g_peak);
    if ((int)g_cur != g_prev_int) retrigger_slide();
    g_prev_int = (int)g_cur;

    selftest();

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &s_hox, &s_hoy);

    /* Model space is centred on the screen; the widgets' own coordinates
     * carry the layout (x -320..-102, so the panel lives bottom-left), and
     * the two node offsets the DC passes to FUN_8c0c57ec are added on top:
     * (slide, 157, 1.2) for the panel and (slide, 20, 1.1) for the wheels.
     * The third component is a depth the port has no use for -- everything
     * here is drawn back to front instead. */
    /* (1971) PORT: beside the 4:3 core a wide window has a margin.  The plate's
     * own 220 units only carry it out of the core, so its end stayed in the
     * margin for good; the way out is longer by the margin, in the same time. */
    float ox = DC_SCREEN_W * 0.5f + slide_offset() * (220.0f + s_hox / sx) / 220.0f;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (int i = 0; i < g_back.ngroups; i++)
        draw_group(&g_back.group[i], ox, DC_SCREEN_H * 0.5f + 157.0f,
                   sx, sy, 0.0f, 0.0f, 0);

    float div = 1000.0f;
    for (int d = 0; d < 4; d++) {
        float du, dv;
        wheel_uv_delta(wheel_value(g_hist[0], div), &du, &dv);
        draw_group(&g_digits.group[d], ox, DC_SCREEN_H * 0.5f + 20.0f,
                   sx, sy, du, dv, 1);
        div /= 10.0f;
    }
    div = 1000.0f;
    for (int d = 0; d < 4; d++) {
        float du, dv;
        wheel_uv_delta(wheel_value(g_hist[1], div), &du, &dv);
        draw_group(&g_digits.group[4 + d], ox, DC_SCREEN_H * 0.5f + 20.0f,
                   sx, sy, du, dv, 1);
        div /= 10.0f;
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    {   /* (2086) 0x8c0496aa..0x8c0496c8: row 12 "Skill points" in Font_EstileSmall,
         * centred on 125 of the sliding plate, y 400 */
        const char *cap = goal_old() ? NULL : locale_table_row("STRING_COLLECTION", 12);
        if (cap && *cap) {
            float px, py, sc;
            pause_menu_place_text(vw, vh, ox - DC_SCREEN_W * 0.5f + 125.0f, 400.0f, PM_ALIGN_C, ui_text_measure("Font_EstileSmall", cap), &px, &py, &sc);
            ui_text_draw_scaled("Font_EstileSmall", px, py, sc, 0xffffffffu, cap);
        }
    }

    /* Last, exactly where FUN_8c049420 puts it: the value the digits just
     * showed is this frame's, and the advance lands in the next one. */
    for (int n = 0; n < steps; n++) integrate();
    goal_banner();
}

void skillpoint_hud_init(void)
{
    if (g_installed) return;
    kmyAddOverlayHook(skillpoint_overlay);
    g_installed = 1;
}

void skillpoint_hud_shutdown(void)
{
    skillpoint_hud_reset();
}
