/* licence_test.c -- (677) the licence test frame, API[536]; see licence_test.h. */

#include "video_mode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "licence_test.h"
#include "kamui2.h"
#include "licence.h"
#include "locale.h"
#include "ui_text.h"
#include "font2d.h"
#include "pause_menu.h"
#include "player_hp.h"
#include "game_mode.h"
#include "vr_menu.h"
#include "list_widget.h"
#include "race_track.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"
#include "screen_fade.h"
#include "positional_audio.h"
#include "vr_status.h"
#include <GL/gl.h>

#define RESULT_MODE   0x1a          /* FUN_8c093d40(1): FUN_8c073870(0x1a) */
#define PANEL_MAX     0xd2          /* DAT_8c150e4c climbs 15 a frame to 210 */
#define ORANGE        0xffff6e00u

static struct {
    int active;                     /* DAT_8c150e18 */
    int licence;                    /* _DAT_8c247648 */
    int target;                     /* _DAT_8c247658 */
    int score;                      /* _DAT_8c247654 */
    int result;                     /* _DAT_8c247660: -1 running, 0 cleared, 1 failed */
    int beat;                       /* _DAT_8c24764c: 0 or the pulse counter */
    int granted;                    /* _DAT_8c247650 */
    int msg_delay;                  /* DAT_8c150e48 */
    int panel;                      /* DAT_8c150e4c */
    int saved_mode;                 /* _DAT_8c24765c */
    int list_up;                    /* DAT_8c150e1c +0x24 */
    int cursor;
    int rows[3];                    /* STRING_COLLECTION rows */
    int nrows;                      /* (1806) 2, or 3 for the VR pause list */
    int pending;                    /* LICENCE_TEST_RESTART / _EXIT once */
    float acc;                      /* 30 Hz frame accumulator */
} g;

int  licence_test_active(void) { return g.active; }
int  licence_test_paused(void) { return g.active && g.result == 2; }
int  licence_test_result(void) { return g.active ? g.result : -1; }

static void menu_sound(int n)
{
    static const char *k[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical",
                                "Menu\\InputOK", "Menu\\InputCancel" };
    if (n < 0 || n > 3) return;
    pos_audio_emitter_start(k[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
}

/* FUN_8c093d40 */
static void result_mode(int on)
{
    /* (1350) FUN_8c093d40: FUN_8c0d7918(4) / (0) -- the world's emitters
     * hold while the result panel is up.  HH_SND_MODE_OLD=1 = not. */
    int snd = !pos_audio_snd_mode_old();
    if (on) {
        if (snd) pos_audio_menu_pause(1, -1);
        g.saved_mode = game_mode_get();
        game_mode_set(RESULT_MODE);
        kmySetPlayerInputSuppressed(1);
    } else {
        if (snd) pos_audio_menu_pause(0, -1);
        g.list_up = 0;
        g.result = -1;
        game_mode_set(g.saved_mode);
        kmySetPlayerInputSuppressed(0);
    }
}

static void open_list(int row0, int row1)
{
    g.rows[0] = row0; g.rows[1] = row1; g.nrows = 2;
    g.cursor = 0; g.list_up = 1; g.msg_delay = 0; g.panel = 0;
    list_widget_reset();
}

/* (1806) FUN_8c09308a, the VR pause list: Start while a test runs and
 * flag 0xbd/1 is set (FUN_8c04ceac's other branch).  Only while
 * _DAT_8c247660 < 0; it becomes 2 ("Pause", row 156 in the draw), the
 * list at y 0xdc, 640 wide, 3 rows of Font_options_small: 158 WEITER,
 * 157 ERNEUT VERSUCHEN, 141 VERLASSEN; FUN_8c093d40(1) = mode 0x1a.
 * HH_VR_PAUSE_OLD=1 = Start does nothing (as before). */
/* (1813) FUN_8c09308a 0x8c0930..: _DAT_8c247668 = _DAT_8c2e1ab0 (the
 * hero's health) on opening; FUN_8c09317c row 0 writes it back.
 * HH_VR_PAUSE_HP_OLD=1 = not saved. */
static float s_pause_hp = -1.0f;
static int vr_pause_hp_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_VR_PAUSE_HP_OLD"); v = e && e[0] == '1'; }
    return v;
}

int licence_test_pause(void)
{
    if (getenv("HH_VR_PAUSE_OLD")) return 0;
    if (!g.active || g.result >= 0) return 0;
    result_mode(1);
    g.result = 2;
    g.rows[0] = 158; g.rows[1] = 157; g.rows[2] = 141; g.nrows = 3;
    g.cursor = 0; g.list_up = 1; g.msg_delay = 0; g.panel = 0;
    list_widget_reset();
    s_pause_hp = vr_pause_hp_old() ? -1.0f : player_hp_get();
    fprintf(stderr, "[licence] VR pause (FUN_8c09308a): licence %d, HP %.1f gesichert\n", g.licence, s_pause_hp);
    return 1;
}

/* FUN_8c09403c */
static void fail(void)
{
    if (g.result != -1) return;
    result_mode(1);
    g.result = 1;
    open_list(157, 49);
    fprintf(stderr, "[licence] FAILED: licence %d, %d s\n", g.licence, g.score);
}

/* FUN_8c093e8c */
static void clear(void)
{
    if (g.result != -1) return;
    int group = (g.licence >> 2) & 3;
    g.beat = (g.score >= 0 && g.score < licence_score(g.licence)) ? 1 : 0;
    g.granted = 0;
    int tier = asb_numbered_flag_query(12);                    /* FUN_8c093048 */
    int passed = group <= tier;
    licence_record_run(g.licence, g.score);                    /* FUN_8c11c70c */
    if (!passed && !vr_menu_from_title()) {                    /* DAT_8c151e94 == 0 */
        int open = 0;
        for (int n = group * 4; n < group * 4 + 4; n++)
            if (!(licence_state(n) & LIC_COMPLETED)) open = 1;
        if (!open) g.granted = 1;
    }
    result_mode(1);
    g.result = 0;
    open_list(105, 49);
    fprintf(stderr, "[licence] CLEARED: licence %d, %d s (record %d)%s%s\n", g.licence, g.score,
            licence_score(g.licence), g.beat ? ", new record" : "", g.granted ? ", licence granted" : "");
}

void licence_test_api(int mode, int arg2, int arg3)
{
    licence_test_init();
    if (mode == 0 && player_hp_get() <= 0.0f) mode = 1;       /* fcmp/gt 0x8c092f9e */
    switch (mode) {
    case 3:     /* FUN_8c0941d4 */
        g.beat = 0; g.granted = 0; g.result = -1; g.score = -1;
        g.licence = arg2; g.target = arg3;
        {   /* (2066) 0x8c093014: FUN_8c092f88 follows up with FUN_8c0941b4(0), so
             * "TIME 00:00" stands from the first picture.  HH_LICENCE_TIME0_OLD=1 = old. */
            const char *e = getenv("HH_LICENCE_TIME0_OLD");
            if (!(e && e[0] == '1')) g.score = 0;
        }
        g.list_up = 0; g.pending = 0; g.panel = 0;
        player_hp_fill();                                      /* 0x8c2e1ab0 = 100 */
        g.active = 1;
        font2d_set_spacing("font_terminator", -3);               /* (2057) 0x8c094268 */
        font2d_set_spacing("font_message", 3);                   /* 0x8c09427e */
        fprintf(stderr, "[licence] test %d begins, target %d s\n", g.licence, g.target);
        break;
    case 2:     /* FUN_8c0941b4 */
        if (g.result < 0) g.score = arg2;
        break;
    case 1:
        if (g.result != 1) {
            if (g.result < 0) g.score = arg3;
            fail();
        }
        break;
    case 0:
        clear();
        break;
    case 5:
        result_mode(1);
        break;
    case 6:     /* FUN_8c09436c */
        licence_test_reset();
        vr_status_reset();
        break;
    default:
        break;
    }
}

void licence_test_reset(void)
{
    if (g.active && g.result >= 0) kmySetPlayerInputSuppressed(0);
    memset(&g, 0, sizeof(g));
    g.result = -1;
}

/* LAB_8c093db4 (cleared) / LAB_8c094100 (failed): row 0 restarts, row 1
 * leaves for "VRMenu". */
static int commit(int row)
{
    if (g.result == 2) {
        /* (1806) FUN_8c09317c: 0 = FUN_8c093d40(0), back to the test;
         * 1 = also FUN_8c0dcc50 (Continue) + event 1 to the level script =
         * the port's rebuild, like Retry below; 2 = fade + "VRMenu". */
        if (row == 0) {
            result_mode(0);
            if (s_pause_hp >= 0.0f) player_hp_set(s_pause_hp);   /* (1813) */
            fprintf(stderr, "[licence] VR pause: WEITER (HP %.1f)\n", player_hp_get());
            return LICENCE_TEST_BUSY;
        }
        if (row == 1) {
            result_mode(0);
            g.pending = LICENCE_TEST_RESTART;
            fprintf(stderr, "[licence] VR pause: ERNEUT VERSUCHEN -> restart\n");
            return g.pending;
        }
        row = 1;                                       /* VERLASSEN = the EXIT below */
    }
    result_mode(0);
    if (row == 0) {
        if (g.rows[0] == 105) asb_checkpoint_keep_flags();        /* (1880) */
        g.pending = LICENCE_TEST_RESTART;
        fprintf(stderr, "[licence] %s -> restart\n", g.rows[0] == 105 ? "PLAY AGAIN" : "Retry");
    } else {
        screen_fade_start(0, 20, 1);
        asb_request_level_change("VRMenu");
        g.pending = LICENCE_TEST_EXIT;
        fprintf(stderr, "[licence] EXIT -> VRMenu\n");
    }
    return g.pending;
}

/* HH_LICENCE_GOTO="<frame>:<x>:<y>:<z>" -- put the hero down there (a
 * headless check of a finish zone: the on-foot tests end on event 9 with
 * their exit zone, see todo (705)). */
static void goto_aid(int fr)
{
    static const char *e = NULL; static int parsed = 0, done = 0;
    if (!parsed) { parsed = 1; e = getenv("HH_LICENCE_GOTO"); }
    if (!e || done) return;
    int f; float x, y, z;
    if (sscanf(e, "%d:%f:%f:%f", &f, &x, &y, &z) != 4 || fr < f) return;
    done = 1;
    int slot = asb_get_player_slot();
    GameObject *hero = slot >= 0 ? objman_get(objman_get_global(), slot) : NULL;
    if (!hero) { fprintf(stderr, "[licence] goto: no hero\n"); return; }
    obj_set_pos(hero, x, y, z);
    hero->phys_last_safe_valid = 0;
    fprintf(stderr, "[licence] goto: hero to (%.0f, %.0f, %.0f) at frame %d\n", x, y, z, fr);
}

/* (1932) FUN_8c09346c runs once a tick (30 a second) and counts the panel, the two
 * pulsing lines and msg_delay there; the port counted the first three once a
 * picture, twice as fast at 60.  HH_LICENCE_PULSE_OLD=1 = alt. */
static int per_picture(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_LICENCE_PULSE_OLD"); o = e && e[0] == '1'; }
    return o;
}
static void panel_step(void)
{
    if (g.result < 0 || !asb_cond_flag_query(0x84, 0xff)) return;
    if (g.panel < PANEL_MAX && getenv("HH_LICENCE_TRACE"))
        fprintf(stderr, "[licence] panel %d at picture %u\n", g.panel, (unsigned)kmyGetFrameCount());
    g.panel += 0xf; if (g.panel > PANEL_MAX) g.panel = PANEL_MAX;
    if (g.msg_delay >= 1) return;
    if (g.beat) g.beat++;
    if (g.granted) g.granted++;
}

int licence_test_tick(float dt, int nav, int confirm, int cancel)
{
    /* HH_LICENCE_TEST="<frame>:<key>,..." keys u/d/a/b (30 Hz frames) */
    static const char *script = NULL; static int parsed = 0; static int fr = 0;
    if (!parsed) { parsed = 1; script = getenv("HH_LICENCE_TEST"); }
    if (!g.active) return LICENCE_TEST_NONE;
    if (g.pending) { int p = g.pending; g.pending = 0; return p; }

    g.acc += dt * video_step_rate();         /* (1984) */
    int steps = (int)g.acc; if (steps > 4) steps = 4;
    g.acc -= (float)steps;
    for (int s = 0; s < steps; s++) {
        fr++;
        goto_aid(fr);
        const char *c = script;
        while (c && *c) {
            long f = strtol(c, (char **)&c, 10);
            if (*c != ':') break;
            if (f == fr) {
                switch (c[1]) {
                case 'u': nav = -1; break; case 'd': nav = 1; break;
                case 'a': confirm = 1; break; case 'b': cancel = 1; break;
                case 'c': licence_test_api(0, g.licence, g.score < 0 ? 0 : g.score); break;   /* test aid: cleared now */
                case 'f': licence_test_api(1, 0, g.score < 0 ? 0 : g.score); break;           /* test aid: failed now */
                }
                fprintf(stderr, "[licence] test key '%c' at frame %ld (cursor %d, result %d)\n", c[1], f, g.cursor, g.result);
            }
            c += 2; if (*c == ',') c++;
        }
        if (g.msg_delay > -1) g.msg_delay--;
        if (!per_picture()) panel_step();
    }
    if (!g.list_up) return LICENCE_TEST_NONE;
    if (nav < 0 && g.cursor > 0) { g.cursor--; menu_sound(1); }
    if (nav > 0 && g.cursor < (g.nrows > 2 ? g.nrows - 1 : 1)) { g.cursor++; menu_sound(1); }
    if (confirm) { menu_sound(2); return commit(g.cursor); }
    /* FUN_8c11dca0: cancel (enabled by the constructor FUN_8c11d350, [0xd] = 1)
     * calls the answer with the LAST row, sound 3 -- (1806) in the pause
     * list that is VERLASSEN */
    if (cancel) { menu_sound(3); return commit(g.nrows > 2 ? g.nrows - 1 : 1); }
    return LICENCE_TEST_BUSY;
}

/* ---- FUN_8c09346c ---- */
static void text(const char *font, int x, int y, int align, uint32_t argb, const char *s)
{
    if (!s) return;
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    char up[128];
    if (strncasecmp(font, "font_options", 12) == 0 || strncasecmp(font, "Font_Estile", 11) == 0 ||
        strncasecmp(font, "Font_Message", 12) == 0) {
        size_t k = 0;
        for (const char *c = s; *c && k + 1 < sizeof(up); c++) up[k++] = (char)toupper((unsigned char)*c);
        up[k] = 0;
    } else snprintf(up, sizeof(up), "%s", s);
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, up);
    pause_menu_place_text(vw, vh, (float)x, (float)y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, up);
}

/* "00:00" as the drawer builds it from the template at 0x8c0935ec */
static void fmt_clock(char out[8], int t)
{
    if (t < 0) t = 0;
    snprintf(out, 8, "%02d:%02d", (t / 60) % 100, t % 60);
}

/* 105 + 150 * tri(counter mod 20)/10: 0x8c093b80.. */
static uint32_t pulse(int counter)
{
    int c = counter % 20; if (c > 10) c = 20 - c;
    int a = (int)((float)c / 10.0f * 150.0f + 105.0f);
    if (a > 255) a = 255;
    return ((uint32_t)a << 24) | 0xff6e00u;
}

static void draw(void)
{
    if (!g.active || !asb_cond_flag_query(0x84, 0xff)) return;
    if (g.result < 0) {
        g.panel = 0;
        char t[8];
        if (g.score >= 0) {
            fmt_clock(t, g.score);
            text("Counter30", 0x28, 0x2d, PM_ALIGN_L, 0xffffffffu, t);
            text("font_estilesmall", 0x28, 0x20, PM_ALIGN_L, 0xffffffffu, locale_table_row("STRING_COLLECTION", 107));
        }
        if (g.target > 0) {
            fmt_clock(t, g.target);
            text("Counter30", 0x28, 0x59, PM_ALIGN_L, 0xffffffffu, t);
            text("font_estilesmall", 0x28, 0x4c, PM_ALIGN_L, 0xffffffffu, locale_table_row("STRING_COLLECTION", 108));
        }
        race_track_draw_strip();                               /* FUN_8c0b05cc (697) */
        return;
    }
    /* the panel: the DC's _DAT_8c1899f4 quad over the whole screen */
    if (per_picture()) panel_step();
    {
        GLint vp[4];
        glGetIntegerv(GL_VIEWPORT, vp);
        glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
        glOrtho(0, vp[2], vp[3], 0, -1, 1);
        glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
        glDisable(GL_DEPTH_TEST); glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4ub(0, 0, 0, (GLubyte)g.panel);
        glBegin(GL_QUADS);
            glVertex2f(0, 0); glVertex2f((float)vp[2], 0);
            glVertex2f((float)vp[2], (float)vp[3]); glVertex2f(0, (float)vp[3]);
        glEnd();
        glColor4ub(255, 255, 255, 255);
        glEnable(GL_TEXTURE_2D);
        glMatrixMode(GL_MODELVIEW); glPopMatrix();
        glMatrixMode(GL_PROJECTION); glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
    }
    if (g.msg_delay >= 1) return;
    static const int   rowtab[3] = { 106, 111, 156 };            /* DAT_8c150e20 */
    static const uint32_t coltab[3] = { 0xffffffffu, ORANGE, ORANGE }; /* DAT_8c150e2c */
    static const int   ytab[3] = { 200, 200, 180 };              /* DAT_8c150e38 */
    int st = g.result > 2 ? 2 : g.result;
    if (st == 0) {
        char t[8], line[96];
        text("Font_Message", 0x140, 0x64, PM_ALIGN_C, coltab[0], locale_table_row("STRING_COLLECTION", rowtab[0]));
        fmt_clock(t, g.score);
        snprintf(line, sizeof(line), "%s: %s", locale_table_row("STRING_COLLECTION", 109), t);
        text("Font_options_small", 0x140, 0xbe, PM_ALIGN_C, coltab[0], line);
        fmt_clock(t, licence_score(g.licence));
        snprintf(line, sizeof(line), "%s: %s", locale_table_row("STRING_COLLECTION", 110), t);
        text("Font_options_small", 0x140, 0xd2, PM_ALIGN_C, coltab[0], line);
    } else {
        text("Font_Message", 0x140, ytab[st], PM_ALIGN_C, coltab[st], locale_table_row("STRING_COLLECTION", rowtab[st]));
    }
    if (g.beat) {
        text("Font_Options_Small", 0x140, 0x8f, PM_ALIGN_C, pulse(g.beat), locale_table_row("STRING_COLLECTION", 36));
    }
    if (g.granted) {
        static const char *grp[4] = { "C", "B", "A", "AAA" };    /* 0x8c13be0c */
        const char *fmt = locale_table_row("STRING_COLLECTION", 153);
        char line[96];
        snprintf(line, sizeof(line), fmt ? fmt : "%s LICENSE GRANTED", grp[(g.licence >> 2) & 3]);
        text("Font_Options_Small", 0x140, 0xa5, PM_ALIGN_C, pulse(g.granted), line);
    }
    if (g.list_up) {        /* FUN_8c11d41c(list, 0, 255, 640, 2 * Font_Estile height); mode 1 */
        float lh = ui_text_line_height("Font_Estile");
        if (lh <= 0.0f) lh = 20.0f;
        ListWidget l = { "Font_Options_small", 0, 0xff, 0x280, (int)(lh * 2.0f), 2, g.cursor, 1, 1, { 0 } };
        if (g.result == 2) {                           /* (1806) FUN_8c11d41c(list, 0, 0xdc, 640, 3 * h) */
            float ph = ui_text_line_height("Font_options_small");
            l.y = 0xdc; l.h = (int)((ph > 0.0f ? ph : 20.0f) * 3.0f); l.count = 3;
        }
        for (int k = 0; k < l.count; k++) l.rows[k] = locale_table_row("STRING_COLLECTION", g.rows[k]);
        list_widget_draw(&l);
    }
}

void licence_test_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    g.result = -1;
    kmyAddOverlayHook(draw);
}
