/* hud_gauge.c -- see hud_gauge.h for the record layout and the ROM functions. */

#include "game_mode.h"
#include "bike.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include "hud_gauge.h"
#include "ui_text.h"
#include "player_hp.h"
#include "kamui2.h"
#include "hud_space.h"

#define GAUGE_SHOWN   2
#define GAUGE_HIDDEN  3
#define GAUGE_MOVING  4
#define GAUGE_STEP    0.1f      /* 0x3dcccccd in FUN_8c07d200 */
#define GAUGE_LEN     330.0f    /* DAT_8c07d07c, record +0x14 */
#define GAUGE_HEIGHT  10.0f     /* DAT_8c07d084, record +0x18 */

typedef struct {
    int   enabled;
    float x, y;
    float alpha;
    int   delay;
    char  label[40];        /* +0x1c .. +0x3c: 32 bytes on the DC */
    int   cur, target;
    float value, max;
    int   shown;            /* +0x4c, record 1 only */
} HudGauge;

static HudGauge g_rec[3];

static int rec_of_slot(int slot)
{
    switch (slot) {
    case 0: return 0;
    case 1: return 1;
    case 3: return 2;
    default: return -1;
    }
}

/* FUN_8c07d010 / FUN_8c07d138 / FUN_8c07d0a4 -- one shape, three records. */
static void activate(int r, int x, int y, const char *label)
{
    HudGauge *g = &g_rec[r];
    g->enabled = 1;
    g->x = (float)x;
    g->y = (float)y;
    g->alpha = 0.0f;
    g->delay = 0;
    g->cur = g->target = 0;
    g->value = g->max = 1.0f;
    g->shown = 0;
    snprintf(g->label, sizeof(g->label), "%s", label ? label : "");
}

void hud_gauge_activate(int mode, int x, int y, const char *label)
{
    /* FUN_8c07cca0. Mode 1 additionally spawns the IndicatorItem / hud_ammo /
     * hud_ah / infinite widgets and mode 2 hud_weapon + hud_ammo; those are
     * the DC's 2D sprite objects and are not built here. */
    switch (mode) {
    case 0: activate(0, x, y, label); break;
    case 3: activate(2, x, y, label); break;
    case 1: activate(1, x, y, label); break;
    case 2: activate(1, x, y, label); activate(0, x, y, label); break;
    default: break;
    }
}

void hud_gauge_set_value(float value, float max, int slot)
{
    /* FUN_8c07e598. The slot-1 branch ramps the displayed integer toward
     * `(int)_DAT_8c2e1ab4` one per frame -- that global is the HP the widget
     * is catching up to; here the ramp runs toward `value` itself. */
    int r = rec_of_slot(slot);
    if (r < 0 || !g_rec[r].enabled) return;
    g_rec[r].value = value;
    g_rec[r].max   = max;
    if (r == 1) {
        int goal = (int)value;
        if (g_rec[r].shown < goal) g_rec[r].shown++;
        else                       g_rec[r].shown = goal;
    }
}

/* FUN_8c07cac4 / FUN_8c07cba8 share one selector: 0, 1, 3 name a record,
 * 2 names records 1 and 0 together. FUN_8c07cba8's slot-3 case tests
 * record 0's enable flag before writing record 2 -- an original slip, kept. */
static void select_and(int sel, int snap, int target, int is_hide)
{
    int list[2] = { -1, -1 };
    switch (sel) {
    case 0: list[0] = 0; break;
    case 1: list[0] = 1; break;
    case 3: list[0] = 2; break;
    case 2: list[0] = 1; list[1] = 0; break;
    default: return;
    }
    for (int i = 0; i < 2; i++) {
        int r = list[i];
        if (r < 0) continue;
        int gate = (is_hide && sel == 3) ? 0 : r;
        if (!g_rec[gate].enabled) continue;
        HudGauge *g = &g_rec[r];
        g->target = target;
        if (snap == 2) {
            g->cur   = target;
            g->alpha = (target == GAUGE_SHOWN) ? 1.0f : 0.0f;
            g->delay = 0;
        }
    }
}

void hud_gauge_show(int sel, int snap) { select_and(sel, snap, GAUGE_SHOWN,  0); }
void hud_gauge_hide(int sel, int snap) { select_and(sel, snap, GAUGE_HIDDEN, 1); }

/* (1781) The HP widget's own rules in the hero tick.  DAT_8c152124 = 5 s of
 * ticks, set by every health change (FUN_8c1125b0, also by a hit that does
 * nothing); while it runs the widget is asked for (0x8c1031a2..0x8c1031b6).
 * Further on (0x8c1038ce..0x8c103932): gun up past 0.6 (ctx+0xfc) or armour
 * left (ctx+0xa0) -> shown; else, unless the alert level is 2 or 3 or the
 * timer runs, hidden.  The hero tick comes from the script round (API[615],
 * FUN_8c0cef40), BEFORE the enemies (FUN_8c04d830), so what a boss or the
 * deck fight asks for wins.  HH_HP_GAUGE_OLD=1 = only the change of level. */
static int g_hp_ticks;
void hud_gauge_hp_changed(void) { g_hp_ticks = 150; }
/* (2070) The object tick FUN_8c0f1d84 branches on obj+0x1e8: 3 = on foot runs
 * the hero tick FUN_8c103168 and with it these rules, 2 = the motorbike runs
 * FUN_8c0f2ff4 only, which never touches the widget; and the hero's setup
 * clears the timer (0x8c101f7e).  HH_GAUGE_BIKE_OLD=1 = neither, as before. */
static int gauge_bike_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_GAUGE_BIKE_OLD"); v = e && e[0] == '1'; }
    return v;
}

static int gauge_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HP_GAUGE_OLD"); old = (e && e[0] == '1') || !hud_gauge_rom_rules(); }
    return old;
}

void hud_gauge_boss_tick(void) { if (!gauge_old()) hud_gauge_show(1, 0); }

void hud_gauge_hero_tick(int ticks, float aim, float armour, int alert)
{
    static int said = -1;
    if (gauge_old() || ticks <= 0) return;
    if (bike_active() && !gauge_bike_old()) return;       /* (2070) */
    g_hp_ticks = g_hp_ticks > ticks ? g_hp_ticks - ticks : 0;
    int why = g_hp_ticks > 0 ? 1 : aim > 0.6f ? 2 : armour > 0.0f ? 3 : (alert == 2 || alert == 3) ? 4 : 0;
    if (why >= 1 && why <= 3) hud_gauge_show(1, 0);
    else if (!why)            hud_gauge_hide(1, 0);
    if (why != said && getenv("HH_HP_GAUGE_TRACE"))
        fprintf(stderr, "[gauge] HP-Leiste: %s\n", why == 1 ? "an, HP geaendert" : why == 2 ? "an, Waffe oben" :
                why == 3 ? "an, Ruestung" : why == 4 ? "bleibt, Alarm" : "aus");
    said = why;
}

void hud_gauge_deactivate_boss(void) { g_rec[0].enabled = 0; }

/* FUN_8c07d200, verbatim: nothing while current == target; count the delay
 * down first; then move alpha 0.1 per frame toward the target and settle. */
static void tick_one(HudGauge *g)
{
    if (g->cur == g->target) return;
    if (g->delay >= 1) { g->delay--; return; }
    if (g->target == GAUGE_HIDDEN) {
        g->cur = GAUGE_MOVING;
        g->alpha -= GAUGE_STEP;
        if (!(g->alpha > 0.0f)) { g->cur = GAUGE_HIDDEN; g->alpha = 0.0f; }
    } else if (g->target == GAUGE_SHOWN) {
        g->cur = GAUGE_MOVING;
        g->alpha += GAUGE_STEP;
        if (!(g->alpha < 1.0f)) { g->cur = GAUGE_SHOWN; g->alpha = 1.0f; }
    }
}

void hud_gauge_tick(void)
{
    static int hpt = -1; static unsigned hpn;
    if (hpt < 0) hpt = getenv("HH_HP_GAUGE_TRACE") != NULL;
    if (hpt && ++hpn % 60 == 0) fprintf(stderr, "[gauge] Satz 1: an %d, Ziel %d, Stand %d, Deckkraft %.1f, Wert %.0f/%.0f\n",
                                       g_rec[1].enabled, g_rec[1].target, g_rec[1].cur, g_rec[1].alpha, g_rec[1].value, g_rec[1].max);
    /* The overlay hook is registered from here rather than from
     * asb_ensure_ui_text(): that one only runs once a script asks for text,
     * and a level can show a gauge (HQ_4's GREYWOLF) without ever doing so. */
    hud_gauge_init();
    /* FUN_8c07d2c2 skips the whole HUD in game modes 0x12, 10 and 1 (menus,
     * cutscene) -- kmyOverlaySuppressed() is this port's version of that gate
     * and is applied at draw time instead. */
    for (int r = 0; r < 3; r++)
        if (g_rec[r].enabled) tick_one(&g_rec[r]);
    hud_gauge_selftest();
}

/* ---- read side ------------------------------------------------------- */

static const HudGauge *rec(int slot)
{
    int r = rec_of_slot(slot);
    return r < 0 ? NULL : &g_rec[r];
}

int hud_gauge_enabled(int slot) { const HudGauge *g = rec(slot); return g && g->enabled; }
/* (1352) FUN_8c07e670: record 1's +0x40 == 2 (the target is SHOWN). */
int hud_gauge_target_shown(int slot)
{
    const HudGauge *g = rec(slot);
    return g && g->target == GAUGE_SHOWN;
}

int hud_gauge_drawn(int slot)
{
    /* FUN_8c07d338's own gate: draw unless the record is stably hidden. */
    const HudGauge *g = rec(slot);
    return g && g->enabled && !(g->cur == g->target && g->cur == GAUGE_HIDDEN);
}
float hud_gauge_alpha(int slot) { const HudGauge *g = rec(slot); return g ? g->alpha : 0.0f; }
float hud_gauge_x(int slot)     { const HudGauge *g = rec(slot); return g ? g->x : 0.0f; }
float hud_gauge_y(int slot)     { const HudGauge *g = rec(slot); return g ? g->y : 0.0f; }
float hud_gauge_value(int slot) { const HudGauge *g = rec(slot); return g ? g->value : 0.0f; }
float hud_gauge_max(int slot)   { const HudGauge *g = rec(slot); return g ? g->max : 0.0f; }
/* (1728) API[443] -> FUN_8c07d1e8: strcpy to 0x8c2437fc = record 1 (0x8c2437e0) + 0x1c */
void hud_gauge_set_player_label(const char *label)
{
    snprintf(g_rec[1].label, sizeof g_rec[1].label, "%s", label ? label : "");
}
const char *hud_gauge_label(int slot) { const HudGauge *g = rec(slot); return g ? g->label : ""; }

/* ---- drawing: records 0 and 2 --------------------------------------- */

static float s_hox, s_hoy;   /* (1174) */
static void draw_bar(const HudGauge *g, float rx, float ry)
{
    float a = g->alpha;
    if (a <= 0.0f) return;
    float x = s_hox + g->x * rx, y = s_hoy + g->y * ry;
    float w = GAUGE_LEN * rx, h = GAUGE_HEIGHT * ry;
    float frac = g->max > 0.0f ? g->value / g->max : 0.0f;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    static int flat = -1;   /* HH_GAUGE_FLAT_OLD=1 = the guessed flat yellow */
    if (flat < 0) { const char *e = getenv("HH_GAUGE_FLAT_OLD"); flat = (e && e[0] == '1'); }
    if (flat) {
        glColor4f(0.0f, 0.0f, 0.0f, 0.63f * a);
        glBegin(GL_QUADS);
            glVertex2f(x - 2, y - 2); glVertex2f(x + w + 2, y - 2);
            glVertex2f(x + w + 2, y + h + 2); glVertex2f(x - 2, y + h + 2);
        glEnd();
        glColor4f(0.85f, 0.65f, 0.15f, 0.86f * a);
        glBegin(GL_QUADS);
            glVertex2f(x, y); glVertex2f(x + w * frac, y);
            glVertex2f(x + w * frac, y + h); glVertex2f(x, y + h);
        glEnd();
    } else {
        /* (2037) FUN_8c07d338: black at 102/255 behind the whole length, the
         * fill one unit short on the right and below (0x8c07d606..0x8c07d624),
         * left corners (180,34,10), right ones FUN_8c047992 of that and
         * (255,152,26) by value/max, black outline 254/255 (FUN_8c017850 x4)
         * -- Jack's own bar, player_hp.c (1149). */
        glColor4f(0.0f, 0.0f, 0.0f, 102.0f / 255.0f * a);
        glBegin(GL_QUADS);
            glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
        glEnd();
        float fx = x + (GAUGE_LEN * frac - 1.0f) * rx, fy = y + (GAUGE_HEIGHT - 1.0f) * ry;
        if (fx > x) {
            GLubyte al = (GLubyte)(254.0f * a);
            GLubyte r = (GLubyte)(255.0f * (0.7058824f + (1.0f - 0.7058824f) * frac));
            GLubyte g2 = (GLubyte)(255.0f * (0.1333333f + (0.5960785f - 0.1333333f) * frac));
            GLubyte b = (GLubyte)(255.0f * (0.03921569f + (0.1019608f - 0.03921569f) * frac));
            glBegin(GL_QUADS);
                glColor4ub(180, 34, 10, al); glVertex2f(x, y);
                glColor4ub(r, g2, b, al);    glVertex2f(fx, y); glVertex2f(fx, fy);
                glColor4ub(180, 34, 10, al); glVertex2f(x, fy);
            glEnd();
        }
        glColor4f(0.0f, 0.0f, 0.0f, 254.0f / 255.0f * a);
        glLineWidth(ry > 1.0f ? ry : 1.0f);
        glBegin(GL_LINE_LOOP);
            glVertex2f(x, y); glVertex2f(x + w, y); glVertex2f(x + w, y + h); glVertex2f(x, y + h);
        glEnd();
        glLineWidth(1.0f);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

    if (g->label[0]) {
        float lh = ui_text_line_height("font_estilesmall");
        unsigned int argb = ((unsigned int)(a * 254.0f) << 24) | 0x00ffffffu;
        ui_text_draw_now("font_estilesmall", (int)g->x,
                         (int)(g->y - lh * 0.5f - 9.0f), argb, g->label);
    }
}

static void gauge_overlay(void)
{
    if (!game_mode_world_hud()) return;      /* (841) FUN_8c04ddb4: flag 0x40, no letterbox */
    if (kmyOverlaySuppressed()) return;
    if (!hud_gauge_drawn(0) && !hud_gauge_drawn(3)) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float rx, ry;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &rx, &ry, &s_hox, &s_hoy);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (hud_gauge_drawn(0)) draw_bar(&g_rec[0], rx, ry);
    if (hud_gauge_drawn(3)) draw_bar(&g_rec[2], rx, ry);

    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* (1148) HH_HUD_AH_ROM=0: the old port (record 1 only after a script's
 * API[439], no level-reset hide, no alert show/hide, HP bar only below
 * full health). */
int hud_gauge_rom_rules(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HUD_AH_ROM"); on = !(e && e[0] == '0'); }
    return on;
}

void hud_gauge_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(gauge_overlay);
    /* (1148) The boot script HEADHUNTER.ASB (instr 105..109) does
     * API[439](1, 421, 403, "JACK WADE") once at start-up; this port never
     * runs that script, so record 1 -- the HP widget -- was never active.
     * Activated here, stably hidden, as after the first level reset. */
    if (hud_gauge_rom_rules()) {
        activate(1, 421, 403, player_hp_label()[0] ? player_hp_label() : "JACK WADE");   /* (1728) API[443] came first */
        g_rec[1].cur = g_rec[1].target = GAUGE_HIDDEN;
    }
}

/* (1148) FUN_8c094e6c's two gauge calls: FUN_8c07e698 (all three records
 * current = target = 3, record 1 re-activated at its own x/y/label -- the
 * re-activation FUN_8c07d138 leaves the state alone and zeroes the alpha),
 * then FUN_8c07cba8(1, 0, 0) (target 3 again). */
void hud_gauge_level_reset(void)
{
    if (!hud_gauge_rom_rules()) return;
    for (int r = 0; r < 3; r++) g_rec[r].cur = g_rec[r].target = GAUGE_HIDDEN;
    g_rec[1].alpha = 0.0f;
    g_rec[1].delay = 0;
    if (!gauge_bike_old()) g_hp_ticks = 0;      /* (2070) FUN_8c094e6c -> FUN_8c100c68, 0x8c101f7e */
}

/* ---- self-test --------------------------------------------------------- */

void hud_gauge_selftest(void)
{
    static int done = 0, frames = 0;
    if (done) return;
    const char *e = getenv("HH_GAUGE_TEST");
    if (!e || (e[0] != '1' && e[0] != '2')) { done = 1; return; }
    /* Two seconds of script passes first, so whatever the level's own
     * scripts do to the table (HEADHUNTER.ASB's mode-1 activation, a hide
     * before an opening sequence) is on record before the experiment. */
    if (++frames < 60) return;
    done = 1;

    static const int SLOT[3] = { 0, 1, 3 };
    for (int i = 0; i < 3; i++) {
        const HudGauge *g = &g_rec[i];
        fprintf(stderr, "[gauge-test] record %d (slot %d) after %d frames: enabled=%d x=%.0f y=%.0f "
                        "label='%s' alpha=%.1f cur=%d target=%d value=%.2f/%.2f drawn=%d\n",
                i, SLOT[i], frames, g->enabled, g->x, g->y, g->label, g->alpha, g->cur,
                g->target, g->value, g->max, hud_gauge_drawn(SLOT[i]));
    }

    /* Record 2 (slot 3) is the one no shipped cd1 script activates before
     * the bank level, so it is free to use here without disturbing a
     * gauge a script may already own. Record 0 is switched on alongside
     * because the DC gates slot 3's HIDE on record 0's flag (the slip in
     * FUN_8c07cba8) -- shown below as a measured fact, not hidden. */
    HudGauge saved = g_rec[2], saved0 = g_rec[0];
    hud_gauge_activate(3, 30, 40, "SAFETY DOOR");
    hud_gauge_set_value(0.25f, 1.0f, 3);
    fprintf(stderr, "[gauge-test] activated slot 3: enabled=%d x=%.0f y=%.0f label='%s' "
                    "value=%.2f/%.2f alpha=%.1f drawn=%d\n",
            hud_gauge_enabled(3), hud_gauge_x(3), hud_gauge_y(3), hud_gauge_label(3),
            hud_gauge_value(3), hud_gauge_max(3), hud_gauge_alpha(3), hud_gauge_drawn(3));
    hud_gauge_show(3, 0);
    int frames_in = 0;
    while (g_rec[2].cur != g_rec[2].target && frames_in < 100) { hud_gauge_tick(); frames_in++; }
    fprintf(stderr, "[gauge-test] show(3,0): %d frames to alpha %.1f (cur=%d)\n",
            frames_in, hud_gauge_alpha(3), g_rec[2].cur);
    hud_gauge_hide(3, 0);
    fprintf(stderr, "[gauge-test] hide(3,0) with record 0 enabled=%d: target=%d (the DC gates slot 3's hide on record 0)\n",
            g_rec[0].enabled, g_rec[2].target);
    if (!g_rec[0].enabled) { activate(0, 30, 40, "GATE"); hud_gauge_hide(3, 0); }
    int frames_out = 0;
    while (g_rec[2].cur != g_rec[2].target && frames_out < 100) { hud_gauge_tick(); frames_out++; }
    fprintf(stderr, "[gauge-test] hide(3,0): %d frames to alpha %.1f drawn=%d\n",
            frames_out, hud_gauge_alpha(3), hud_gauge_drawn(3));
    hud_gauge_show(3, 2);
    fprintf(stderr, "[gauge-test] show(3,2): alpha %.1f at once, drawn=%d\n",
            hud_gauge_alpha(3), hud_gauge_drawn(3));
    g_rec[2] = saved;
    g_rec[0] = saved0;

    /* HH_GAUGE_TEST=2 additionally leaves a gauge ON SCREEN -- slot 3,
     * 'SAFETY DOOR' at the bank level's (30, 40), value 56 of 90 -- so the
     * draw path can be looked at in a level that does not activate one
     * itself. A control surface, not a cheat: a level that never calls
     * API[439] correctly shows nothing, and without this there is no way
     * to tell "the gauge draws" from "nothing activated it". */
    if (e[0] == '2') {
        hud_gauge_activate(3, 30, 40, "SAFETY DOOR");
        hud_gauge_set_value(56.0f, 90.0f, 3);
        hud_gauge_show(3, 2);
    }
}
