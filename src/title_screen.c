/* title_screen.c -- (670) the title screen, see title_screen.h. */

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
#include <GL/gl.h>
#include "rumble.h"
#include "title_screen.h"
#include "kamui2.h"
#include "config.h"
#include "locale.h"
#include "ui_text.h"
#include "music.h"
#include "music_fade.h"
#include "audio64.h"
#include "fmv_player.h"
#include "screen_fade.h"
#include "game_mode.h"
#include "asb_level.h"
#include "video_mode.h"
#include "positional_audio.h"
#include "pause_menu.h"
#include "menu_options.h"
#include "vr_menu.h"
#include "save_game.h"
#include "sh4math.h"

/* The widget list of FUN_8c0ef320 (the part these states draw), with the
 * constructor's (fr4, fr6, fr5) = (x, y, z). */
enum {
    W_LOGO = 0,     /* logo_headhunter[_german|_french|_spanish|_italian] */
    W_START,        /* StartButton      */
    W_COPYRIGHT,    /* Copyrighttext    */
    W_SELECT,       /* selectscreen     */
    W_NOISEBOX,     /* logo_noisebox    */
    W_OPTIONS,      /* optionscreen     */
    W_SEGA,         /* logo_sega        */
    W_4X,           /* logo_4x          */
    W_ADX,          /* logo_adx         */
    W_BG1,          /* bglayer_1        */
    W_BG2,          /* bglayer_2        */
    W_RING,         /* bglayer_3_ring   */
    W_BG4,          /* bglayer_4        */
    W_BUTTONS,      /* bglayer_5_buttons */
    W_LG_FRAME,     /* loadgame_frame   (678) */
    W_LG_SELECT,    /* loadgame_select  */
    W_COUNT
};

typedef struct { const char *name; float x, y, z; } WidgetDef;

static const WidgetDef k_widgets[W_COUNT] = {
    [W_LOGO]      = { "logo_headhunter",   0, 0, 0 },
    [W_START]     = { "StartButton",       0, 0, 0 },
    [W_COPYRIGHT] = { "Copyrighttext",     0, 0, 0 },
    [W_SELECT]    = { "selectscreen",      0, 0, 0 },
    [W_NOISEBOX]  = { "logo_noisebox",     0, 0, 0 },
    [W_OPTIONS]   = { "optionscreen",      0, 0, 0 },
    [W_SEGA]      = { "logo_sega",         0, 0, 0 },
    [W_4X]        = { "logo_4x",           0, 0, 0 },
    [W_ADX]       = { "logo_adx",          0, 0, 0 },
    [W_BG1]       = { "bglayer_1",         0, 0, 0 },
    [W_BG2]       = { "bglayer_2",         0, 185.0f, -0.01f },
    [W_RING]      = { "bglayer_3_ring", -487.0f, 48.0f, -0.02f },
    [W_BG4]       = { "bglayer_4",         0, 0, -0.03f },
    [W_BUTTONS]   = { "bglayer_5_buttons", -13.0f, 0, -0.05f },
    [W_LG_FRAME]  = { "loadgame_frame",     0, 0, -0.10f },
    [W_LG_SELECT] = { "loadgame_select",    0, 127.0f, -0.20f },
};

static const char *k_logo_by_lang[5] = {
    "logo_headhunter", "logo_headhunter_german", "logo_headhunter_french",
    "logo_headhunter_spanish", "logo_headhunter_italian"
};

enum { ST_SEGA = 0, ST_NOISEBOX = 2, ST_ADX = 3, ST_4X = 4, ST_START = 5,
       ST_SELECT = 6, ST_OPTIONS = 7, ST_LANGUAGE = 8, ST_ADJUST = 9,
       ST_LOADGAME = 10, ST_NEWGAME = 14 };

#define LOGO_FRAMES     62      /* `mov #62; cmp/gt` in states 0/2/3/4 */
#define TRANS_FRAMES    20      /* +0x2c reload, FUN_8c070114(0,1,0x14) */
#define ATTRACT_IDLE    0x2c    /* DAT_8c147b30 - +0x40 > 0x2c */
#define CAM_Z         -500.0f   /* 0x8c0f07f0 */
#define FOCAL_PX       500.0f   /* _DAT_8c032914, the slot default */

static struct {
    int active;
    int state, next;            /* +0x88 / +0x8c */
    int trans;                  /* +0x2c */
    int entered;                /* +0x84: 0 only on the transition frame */
    int frames_in_state;        /* +0x30 */
    int cur_y, y_min, y_max;    /* +0x18 / +0x20 / +0x1c */
    int saves;                  /* (678) save files present = "a VMU" */
    int loading;                /* state 10: the file is being read */
    int cur_x, x_max;           /* +0x24 / +0x28 */
    int a_target, b_target, start_target;   /* +0x90 / +0x94 / +0x98 */
    int result;                 /* +4: 1 = ident movie, 2 = intro/attract */
    float angle;                /* +0x14, the ring */
    int pulse;                  /* +0x3c */
    float music_frame;          /* +0x40, DAT_8c147b30 at the music start */
    float frame_acc;            /* dt -> 30 Hz frames */
    float frames;               /* DAT_8c147b30 */
    int repeat, accel;          /* FUN_8c0f024c: [0xd] / [0xe] */
    int movie;                  /* a movie of ours is running */
    int saved_mode;
    int player_hidden;
    GameObject *w[W_COUNT];
    int loaded;
    int fired;                  /* event 8 sent, waiting for the level change */
    int toggled;                /* left/right on an options row this tick */
    int msg_row, msg_x, msg_y, msg_ticks;   /* (1797) FUN_8c0e9e74 record of state 10 */
    const char *msg_font;
} g;

static ObjectManager *g_mgr;

int  title_screen_active(void)  { return g.active; }
int  title_screen_state(void)   { return g.state; }
int  title_screen_widgets_loaded(void) { return g.loaded; }

/* ---- the camera: slot 1 at (0,0,-500), rotation 0, focal length 500 ---- */
static int title_camera_hook(Camera *cam, float dt)
{
    (void)dt;
    if (!g.active) return 0;
    cam->pos[0] = 0; cam->pos[1] = 0; cam->pos[2] = CAM_Z;
    cam->target[0] = 0; cam->target[1] = 0; cam->target[2] = 0;
    cam->up[0] = 0; cam->up[1] = 1; cam->up[2] = 0;
    float fov_y = 2.0f * atanf(240.0f / FOCAL_PX);
    if (fabsf(cam->fov_y - fov_y) > 1e-4f) {
        cam->fov_y = fov_y; cam->target_fov = fov_y;
        /* the DC's 1 / 100000 (FUN_8c0324f4/FUN_8c032540); 10 here, so
         * the layers' 0.01 steps survive the GL depth buffer at 500 */
        cam->near_clip = 10.0f; cam->far_clip = 100000.0f;
        mat4_perspective(cam->proj, fov_y, cam->aspect, cam->near_clip, cam->far_clip);
    }
    /* what camera_update() would do; done here so the view is right on
     * the frame the hook is installed. */
    mat4_look_at(cam->view, cam->pos, cam->target, cam->up);
    return 1;
}

static void widgets_show(int mask)
{
    /* HH_TITLE_MASK=<bits>: show exactly these widgets (W_* order),
     * whatever the state -- the control for a screenshot of one layer. */
    static int force = -2;
    if (force == -2) { const char *e = getenv("HH_TITLE_MASK"); force = e ? (int)strtol(e, NULL, 0) : -1; }
    if (force >= 0) mask = force;
    for (int i = 0; i < W_COUNT; i++) {
        if (!g.w[i]) continue;
        if (mask & (1 << i)) g.w[i]->flags |= OBJ_FLAG_VISIBLE;
        else                 g.w[i]->flags &= ~OBJ_FLAG_VISIBLE;
    }
}

static void menu_sound(int n)
{
    static const char *k[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical",
                                "Menu\\InputOK", "Menu\\InputCancel" };
    if (n < 0 || n > 3) return;
    pos_audio_emitter_start(k[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
}

/* FUN_8c0ed42c */
static void title_music_start(void)
{
    g.music_frame = g.frames;
    /* (1798) FUN_8c0ed42c: FUN_8c09fe54(1.0) -> 0x8c24d850, FUN_8c09ef00(1.0,
     * 0, 0, 0) -> Basis 1,0 und die drei Alarmpegel 0, dann der Titel.  Der
     * Port spielte ihn mit dem Startwert 160/255 oder dem letzten Levelpegel. */
    if (!getenv("HH_MUSIC_BASE_OLD")) {
        music_fade_set_master_base(1.0f);
        music_fade_set_base(1.0f);
        music_alert_set_levels(0.0f, 0.0f, 0.0f);
        a64SetMusicVolume(music_fade_volume255());
    }
    fprintf(stderr, "[musik] Titel: Musikpegel %d/255\n", a64GetMusicVolume());
    music_play("TitleScreenGM", 0, 0);
}

static void set_state(int s)
{
    g.state = g.next = s;
    g.entered = 0;
    g.frames_in_state = 0;
    g.cur_y = g.cur_x = 0;
    g.a_target = g.b_target = g.start_target = s;
}

static int g_start_state = 0;      /* DAT_8c151e98 */
void title_screen_set_start_state(int state) { g_start_state = state; }

void title_screen_start(void)
{
    title_screen_init();
    memset(&g, 0, sizeof(g));
    g_mgr = objman_get_global();
    g.active = 1;
    g.saved_mode = game_mode_get();

    int lang = g_config.language;
    if (lang < 0 || lang > 4) lang = 0;
    /* the rows come from STRING_COLLECTION; asb_api.c loads it lazily
     * with the first text API, which this level never calls */
    if (locale_table_row_count("STRING_COLLECTION") == 0)
        locale_load_from_ahf("STRING_COLLECTION");
    for (int i = 0; i < W_COUNT; i++) {
        char path[256];
        const char *nm = (i == W_LOGO) ? k_logo_by_lang[lang] : k_widgets[i].name;
        snprintf(path, sizeof(path), "OBJECT\\MENU\\%s.AOB", nm);
        GameObject *o = objman_create_from_aob(g_mgr, path, k_widgets[i].x, k_widgets[i].y, k_widgets[i].z, 1.0f);
        if (!o || !o->aob_model) {
            if (o) objman_free(g_mgr, o);
            if (i == W_LOGO && lang != 0) {     /* the English logo as the fallback */
                snprintf(path, sizeof(path), "OBJECT\\MENU\\%s.AOB", k_logo_by_lang[0]);
                o = objman_create_from_aob(g_mgr, path, 0, 0, 0, 1.0f);
                if (o && !o->aob_model) { objman_free(g_mgr, o); o = NULL; }
            } else o = NULL;
        }
        if (o) {
            snprintf(o->name, sizeof(o->name), "title:%s", nm);
            o->flags |= OBJ_FLAG_NO_SHADOW;
            g.w[i] = o;
            g.loaded++;
        }
    }
    if (getenv("HH_TITLE_DUMP")) {
        for (int i = 0; i < W_COUNT; i++) {
            const AOBModel *m = g.w[i] ? g.w[i]->aob_model : NULL;
            if (!m) continue;
            fprintf(stderr, "[title] %-18s nodes %d verts %d\n", k_widgets[i].name, m->node_count, m->vertex_count);
            for (int n = 0; n < m->node_count && n < 4; n++) {
                const float *lm = m->nodes[n].local_matrix;
                fprintf(stderr, "    node %d '%s' parent %d local [%g %g %g %g | %g %g %g %g | %g %g %g %g]\n",
                        n, m->nodes[n].name, m->nodes[n].parent,
                        lm[0], lm[1], lm[2], lm[3], lm[4], lm[5], lm[6], lm[7], lm[8], lm[9], lm[10], lm[11]);
            }
            for (int v = 0; v < m->vertex_count && v < 8; v++)
                fprintf(stderr, "    v%d (%g %g %g) bone %d 2d %d\n", v, m->vertices[v].x, m->vertices[v].y, m->vertices[v].z,
                        m->vert_owner_bone[v], m->vert_2d[v]);
        }
    }
    widgets_show(0);
    set_state(ST_SEGA);
    g.entered = 1;
    save_game_set_ngplus(0);            /* (963) FUN_8c0f0050 0x8c0f01fe: _DAT_8c238738 = 0 */
    g.a_target = g.b_target = g.start_target = 0;
    /* FUN_8c0f0050: flag 0xbd/4 (back from a game) starts at 5 with the
     * music at once. */
    if (g_start_state) {
        set_state(g_start_state); g.entered = 1;
        g_start_state = 0;
        title_music_start();
    }
    if (asb_cond_flag_query(0xbd, 4)) {
        asb_cond_flag_write(0xbd, 4, 0);
        set_state(ST_START); g.entered = 1;
        title_music_start();
    }
    fprintf(stderr, "[title] start: %d/%d widgets, language %d, state %d\n",
            g.loaded, W_COUNT, lang, g.state);
}

void title_screen_stop(void)
{
    if (!g.active) return;
    if (g.player_hidden) kmySetPlayerInputSuppressed(0);
    for (int i = 0; i < W_COUNT; i++) {
        if (g.w[i] && g_mgr) objman_free(g_mgr, g.w[i]);
        g.w[i] = NULL;
    }
    g.active = 0;
    g.loaded = 0;
    fprintf(stderr, "[title] stop (state %d)\n", g.state);
}

/* FUN_8c0f0bcc */
void title_screen_set_state(int state)
{
    if (!g.active) return;
    set_state(state);
    screen_fade_start(0, 10, 0);
}

/* FUN_8c0f024c -- the pad, with the DC's accelerating repeat. Returns the
 * nav step for this frame (or 0) and the edge-detected buttons. */
static void read_input(const TitleInput *in, int *nx, int *ny, int *a, int *b, int *start)
{
    static int prev_a, prev_b, prev_start;
    *nx = *ny = 0;
    *a = in->a && !prev_a; *b = in->b && !prev_b; *start = in->start && !prev_start;
    prev_a = in->a; prev_b = in->b; prev_start = in->start;

    /* HH_TITLE_TEST="<frame>:<key>,..." -- the pad from the outside, for a
     * headless walk through the states: keys s(tart) a b u(p) d(own)
     * l(eft) r(ight), frames are this screen's own 30-Hz ticks. */
    {
        static const char *script = NULL; static int parsed = 0;
        if (!parsed) { parsed = 1; script = getenv("HH_TITLE_TEST"); }
        const char *c = script;
        while (c && *c) {
            long f = strtol(c, (char **)&c, 10);
            if (*c != ':') break;
            char key = c[1];
            if (f == (long)g.frames) {
                switch (key) {
                case 's': *start = 1; break;
                case 'a': *a = 1; break;
                case 'b': *b = 1; break;
                case 'u': *ny = -1; g.repeat = 0; break;
                case 'd': *ny =  1; g.repeat = 0; break;
                case 'l': *nx = -1; g.repeat = 0; break;
                case 'r': *nx =  1; g.repeat = 0; break;
                }
                fprintf(stderr, "[title] test key '%c' at frame %ld (state %d)\n", key, f, g.state);
            }
            c += 2;
            if (*c == ',') c++;
        }
        if (*nx || *ny) return;
    }
    if (g.repeat > 0) { g.repeat--; return; }
    if (in->nav_x == 0 && in->nav_y == 0) { g.accel = 0; return; }
    *nx = in->nav_x; *ny = in->nav_y;
    g.repeat = 10 - g.accel;                 /* [0xd] = 10 - [0xe] */
    if (g.accel < 9) g.accel++;
}

/* The select screen's rows, drawn from the overlay. */
static uint32_t pulse_colour(void)
{
    int v = g.pulse;
    if (v > 0x7d) v = 0xfa - v;
    v += 0x81;
    if (g.state != g.next) v = 0xff;
    return 0xff000000u | (uint32_t)(v << 16) | (uint32_t)(v << 8) | (uint32_t)v;
}

/* The menu fonts carry capitals only (font2d.c); the DC's glyph lookup
 * folds "training mission" onto them, as (667) found for "Continue".
 * Latin-1 as the CSVs and the font charsets are: a-grave..thorn fold to
 * their capitals 0x20 below (the division sign 0xf7 excepted). */
static void fold_upper(char *dst, size_t cap, const char *src)
{
    size_t k = 0;
    for (const unsigned char *c = (const unsigned char *)src; *c && k + 1 < cap; c++) {
        unsigned char u = *c;
        if (u >= 0xe0 && u <= 0xfe && u != 0xf7) u = (unsigned char)(u - 0x20);
        else u = (unsigned char)toupper(u);
        dst[k++] = (char)u;
    }
    dst[k] = 0;
}

static float measure_up(const char *font, const char *text)
{
    char up[96];
    fold_upper(up, sizeof(up), text);
    return ui_text_measure(font, up);
}

/* Text on the same 4:3 grid as the widgets: pause_menu_place_text()'s
 * one raster (sc = min(vw/640, vh/480)), not ui_text_draw_now()'s
 * anisotropic one -- at 16:9 the latter puts x = 472 a third too far
 * right of the A button it belongs to. */
static void draw_text(const char *font, int x, int y, int align, uint32_t argb, const char *text)
{
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    char up[96];
    fold_upper(up, sizeof(up), text);
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, up);
    pause_menu_place_text(vw, vh, (float)x, (float)y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, up);
}

static void draw_right(const char *font, int right_x, int y, uint32_t argb, const char *text)
{
    draw_text(font, right_x, y, PM_ALIGN_R, argb, text);
}

static void draw_hints(void)
{
    const char *ok = locale_table_row("STRING_COLLECTION", 63);
    const char *ex = locale_table_row("STRING_COLLECTION", 49);
    if (ok) draw_right("Font_EstileSmall", 472, 0x1b5, 0xffffffffu, ok);
    if (ex) draw_text("font_EstileSmall", 497, 0x1b5, PM_ALIGN_L, 0xffffffffu, ex);
}

/* A row of the options screens: pieces right-aligned from `right`,
 * each one moved left by the width of the previous (LAB_8c0edd30:
 * FUN_8c0e9598 then FUN_8c0e9ab4 per piece, in Font_Options_Small). */
static void draw_pieces(int right, int y, int n, const char *const *piece, const uint32_t *argb)
{
    int x = right;
    for (int i = 0; i < n; i++) {
        if (!piece[i]) continue;
        draw_right("Font_Options_Small", x, y, argb[i], piece[i]);
        /* measured folded, like the drawing: the lower-case rows would
         * otherwise measure as nothing and the pieces pile up */
        x -= (int)measure_up("Font_Options_Small", piece[i]);
    }
}

#define COL_ON    0xff828282u       /* the valid value */
#define COL_OFF   0xff454545u       /* the other one, dimmed */
#define COL_WHITE 0xffffffffu

/* LAB_8c0edd30 -- the options screen. */
static void draw_options(void)
{
    const char *t;
    if ((t = locale_table_row("STRING_COLLECTION", 62))) draw_right("Font_Options_Big", 0x208, 0x82, COL_WHITE, t);
    /* the three toggles: "> |" value_b value_a " <" LABEL, right to left */
    static const int label_row[3] = { 67, 70, 114 };
    static const int val_row[3][2] = { { 66, 65 }, { 69, 68 }, { 69, 68 } };   /* a (on/stereo), b (off/mono) */
    static const int mo_row[3] = { MO_AUDIO, MO_VIBRATION, MO_SUBTITLE };
    for (int i = 0; i < 3; i++) {
        int on = menu_options_value(mo_row[i]);
        uint32_t lab = g.cur_y == i ? COL_WHITE : COL_ON;
        const char *pc[5] = { "> |", locale_table_row("STRING_COLLECTION", val_row[i][1]),
                              locale_table_row("STRING_COLLECTION", val_row[i][0]), " <",
                              locale_table_row("STRING_COLLECTION", label_row[i]) };
        uint32_t cl[5] = { lab, on ? COL_OFF : COL_ON, on ? COL_ON : COL_OFF, lab, lab };
        if (i == 1 && !getenv("HH_OPT_VIB_SKIP_OLD") && !rumble_present())   /* (1802) all three ff454545 */
            for (int k = 0; k < 5; k++) cl[k] = COL_OFF;
        draw_pieces(0x208, 0xbe + 0x1e * i, 5, pc, cl);
    }
    static const int plain_row[4] = { 71, 72, 73, 74 };
    for (int i = 0; i < 4; i++) {
        uint32_t lab = g.cur_y == 3 + i ? COL_WHITE : COL_ON;
        const char *pc[2] = { " |", locale_table_row("STRING_COLLECTION", plain_row[i]) };
        uint32_t cl[2] = { lab, lab };
        draw_pieces(0x208, 0x118 + 0x1e * i, 2, pc, cl);
    }
    draw_hints();
}

/* LAB_8c0ee4c0 -- the language screen: the four rows the disc carries
 * (no Italian), the current one bright, the cursor row white. */
static void draw_language(void)
{
    const char *t;
    if ((t = locale_table_row("STRING_COLLECTION", 72))) draw_right("Font_Options_Big", 0x208, 0x82, COL_WHITE, t);
    static const int rows[4] = { 75, 76, -1, 78 };
    for (int i = 0; i < 4; i++) {
        const char *name = rows[i] >= 0 ? locale_table_row("STRING_COLLECTION", rows[i]) : "FRAN\xc7" "AIS";
        uint32_t c = g.cur_y == i ? COL_WHITE : (g_config.language == i ? COL_ON : COL_OFF);
        const char *pc[2] = { " |", name };
        uint32_t cl[2] = { c, c };
        draw_pieces(0x208, 0xbe + 0x1e * i, 2, pc, cl);
    }
    {
        uint32_t c = g.cur_y == 4 ? COL_WHITE : COL_ON;
        const char *pc[2] = { " |", locale_table_row("STRING_COLLECTION", 74) };
        uint32_t cl[2] = { c, c };
        draw_pieces(0x208, 0x168, 2, pc, cl);
    }
    draw_hints();
}

static void draw_overlay(void)
{
    if (!g.active || g.movie || fmv_player_playing()) return;
    if (g.state == ST_OPTIONS)  { draw_options();  return; }
    if (g.state == ST_LANGUAGE) { draw_language(); return; }
    if (g.state == ST_SELECT) {
        /* rows 59..62, right edge 525 - width(" |") in Font_Options_Small */
        int right = 0x20d - (int)ui_text_measure("Font_Options_Small", " |");
        static const int rows[4] = { 59, 60, 61, 62 };
        static const int ys[4]   = { 0xa0, 0xc8, 0xf0, 0x118 };
        for (int i = 0; i < 4; i++) {
            if (i == 1 && !g.saves) continue;   /* LOAD GAME only with a VMU (FUN_8c09c42a): here, with a save file */
            const char *t = locale_table_row("STRING_COLLECTION", rows[i]);
            if (!t) continue;
            draw_right("Font_Options_Big", right, ys[i], i == g.cur_y ? pulse_colour() : 0xff828282u, t);
        }
        draw_hints();
    } else if (g.state == ST_LOADGAME) {
        const char *t;
        if ((t = locale_table_row("STRING_COLLECTION", 80))) draw_text("Font_Options_Big", 0x140, 0x7a, PM_ALIGN_C, 0xffffffffu, t);
        save_game_draw_list(0x6f, 0x9f, 0, 0xffffffffu, 0, g.cur_y);
        if (g.loading && (t = locale_table_row("STRING_COLLECTION", 97)))
            draw_text("Font_EstileSmall", 0x140, 0x172, PM_ALIGN_C, 0xffffffffu, t);
        if (g.msg_ticks > 0 && (t = locale_table_row("STRING_COLLECTION", g.msg_row)))
            draw_text(g.msg_font, g.msg_x, g.msg_y, PM_ALIGN_C, 0xffffffffu, t);
        draw_hints();
    } else if (g.state == ST_NEWGAME) {
        const char *t;
        if ((t = locale_table_row("STRING_COLLECTION", 88))) draw_right("Font_Options_Big", 0x26c, 0xa0, 0xffffffffu, t);
        if ((t = locale_table_row("STRING_COLLECTION", 89))) draw_right("FONT_OPTIONS_SMALL", 0x26c, 0xb9, 0xffaaaaaau, t);
        if ((t = locale_table_row("STRING_COLLECTION", 90))) draw_right("FONT_OPTIONS_SMALL", 0x208, 0xfa, g.cur_y == 0 ? pulse_colour() : 0xff828282u, t);
        if ((t = locale_table_row("STRING_COLLECTION", 91))) draw_right("FONT_OPTIONS_SMALL", 0x208, 0x10e, g.cur_y == 1 ? pulse_colour() : 0xff828282u, t);
        draw_hints();
    }
}

/* One DC frame of the state handlers. */
static void handler(int a, int b, int start)
{
    int entry = !g.entered;
    g.entered = 1;
    switch (g.state) {
    case ST_SEGA:
        g.y_min = g.y_max = g.x_max = 0;
        g.a_target = g.b_target = g.start_target = ST_SEGA;
        widgets_show(1 << W_SEGA);
        if (g.frames_in_state > LOGO_FRAMES) g.next = ST_ADX;
        break;
    case ST_ADX:
        if (entry) { g.result = 1; return; }    /* Scene0.4xm first */
        g.a_target = g.b_target = g.start_target = ST_ADX;
        widgets_show(1 << W_ADX);
        if (g.frames_in_state > LOGO_FRAMES) g.next = ST_4X;
        break;
    case ST_4X:
        g.a_target = g.b_target = g.start_target = ST_4X;
        widgets_show(1 << W_4X);
        if (g.frames_in_state > LOGO_FRAMES) g.next = ST_NOISEBOX;
        break;
    case ST_NOISEBOX:
        g.a_target = g.b_target = g.start_target = ST_NOISEBOX;
        widgets_show(1 << W_NOISEBOX);
        if (g.frames_in_state > LOGO_FRAMES) {
            g.next = ST_START;
            g.a_target = g.b_target = g.start_target = ST_START;
            g.result = 2;                       /* the intro movie, then 5 */
        }
        break;
    case ST_START:
        if (entry) title_music_start();
        g.y_min = g.y_max = g.x_max = 0;
        g.a_target = g.b_target = ST_START;
        g.start_target = ST_SELECT;
        widgets_show(1 << W_LOGO);
        if (start && g.state == g.next) {
            menu_sound(2);
            g.next = ST_SELECT;
        }
        break;
    case ST_SELECT:
        if (entry) { g.y_max = 3; g.y_min = 0; g.x_max = 0; g.cur_y = 0; g.saves = save_game_count(); }
        g.b_target = ST_START; g.start_target = ST_SELECT;
        /* rows: 0 NEW GAME -> 14, 1 LOAD GAME -> 10, 2 LEILA -> VRMENU, 3 OPTIONS -> 7 */
        widgets_show((1 << W_BG1) | (1 << W_BG2) | (1 << W_RING) | (1 << W_BG4) | (1 << W_BUTTONS));
        switch (g.cur_y) {
        case 0: g.a_target = ST_NEWGAME; break;
        case 1: g.a_target = ST_LOADGAME; break;
        case 2: g.a_target = ST_SELECT; break;
        case 3: g.a_target = ST_OPTIONS; break;
        }
        if (a && g.state == g.next) {
            menu_sound(2);
            if (g.cur_y == 0) g.next = ST_NEWGAME;
            else if (g.cur_y == 1) g.next = ST_LOADGAME;
            else if (g.cur_y == 3) g.next = ST_OPTIONS;
            else if (g.cur_y == 2 && !g.fired) {
                /* LAB_8c0ed6c0 case 2: DAT_8c151e90/DAT_8c152620 = 1,
                 * FUN_8c095444("VRMENU") -- Leila's VR menu (676) */
                g.fired = 1;
                screen_fade_start(0, 10, 1);
                vr_menu_set_from_title(1);
                asb_request_level_change("VRMENU");
                fprintf(stderr, "[title] LEILA: level change to VRMENU\n");
            }
        }
        if (b && g.state == g.next) { menu_sound(3); g.next = ST_START; }
        break;
    case ST_NEWGAME:
        if (entry) { g.y_max = 1; g.y_min = 0; g.cur_y = 0; }
        widgets_show((1 << W_BG1) | (1 << W_BG2) | (1 << W_RING) | (1 << W_BG4) | (1 << W_BUTTONS));
        g.a_target = ST_NEWGAME; g.b_target = ST_SELECT; g.start_target = ST_NEWGAME;
        if (a && g.state == g.next && !g.fired) {
            /* FUN_8c048f90, sound 2, fade (0,1,10), event 8 with 20 / 30,
             * (1762) then numbered flag 30 = clock * 17 & 0x7f (0x8c0edb24):
             * the seed of this game's safe code */
            menu_sound(2);
            screen_fade_start(0, 10, 1);
            int arg = g.cur_y == 0 ? 20 : 30;
            asb_event_to_level_script(8, (uint32_t)arg, 0);
            asb_numbered_flag_write(0x1e, (int)(video_frames() * 17u & 0x7fu));
            save_game_set_disc(1);     /* (1672) NEW GAME gibt es nur mit Disc 1 (FUN_8c0ed6c0) */
            g.fired = 1;
            fprintf(stderr, "[title] %s: event 8 arg %d to the level script\n",
                    g.cur_y == 0 ? "Play" : "Skip", arg);
        }
        if (b && g.state == g.next && !g.fired) { menu_sound(3); g.next = ST_SELECT; }
        break;
    case ST_OPTIONS: {
        /* LAB_8c0edd30: rows 0 AUDIO / 1 VIBRATION / 2 SUBTITLE toggle on
         * A or left/right; 3 ADJUST DISPLAY -> 9; 4 LANGUAGE -> 8;
         * 5 INITIALIZE SETTINGS (FUN_8c0f020c: display centre reset,
         * stereo); 6 EXIT -> 6.  B -> 6. */
        if (entry) { g.y_max = 6; g.y_min = 0; g.x_max = 1; g.cur_y = 0; }
        widgets_show((1 << W_BG1) | (1 << W_BG2) | (1 << W_RING) | (1 << W_BG4) | (1 << W_BUTTONS));
        g.b_target = ST_SELECT; g.start_target = ST_OPTIONS;
        {   /* (1802) FUN_8c0edd30's two FUN_8c115584 checks around the frame
             * (cursor 1 -> 0 at the start, 0 -> 1 at the end) amount to: no
             * Jump Pack, row 1 (VIBRATION) is skipped -- down from 0 lands
             * on 2, up from 2 on 0.  HH_OPT_VIB_SKIP_OLD=1 = reachable. */
            static int prev_y = 0;
            if (entry) prev_y = g.cur_y;
            if (g.cur_y == 1 && !getenv("HH_OPT_VIB_SKIP_OLD") && !rumble_present())
                g.cur_y = prev_y <= 0 ? 2 : 0;
            if (g.cur_y != prev_y && getenv("HH_TITLE_OPT_TRACE"))
                fprintf(stderr, "[title] options row %d -> %d (render frame %u)\n", prev_y, g.cur_y, (unsigned)kmyGetFrameCount());
            prev_y = g.cur_y;
        }
        g.a_target = g.cur_y == 3 ? ST_ADJUST : g.cur_y == 4 ? ST_LANGUAGE : g.cur_y == 6 ? ST_SELECT : ST_OPTIONS;
        if (g.state == g.next && (a || g.toggled)) {
            g.toggled = 0;
            if (g.cur_y <= 2) {
                static const int mo_row[3] = { MO_AUDIO, MO_VIBRATION, MO_SUBTITLE };
                menu_options_set_value(mo_row[g.cur_y], !menu_options_value(mo_row[g.cur_y]));
                menu_sound(2);
            } else if (a && g.cur_y == 3) {
                fprintf(stderr, "[title] ADJUST DISPLAY: the DC's kmAdjustDisplayCenter, nothing to adjust here\n");
                menu_sound(3);
            } else if (a && g.cur_y == 4) { menu_sound(2); g.next = ST_LANGUAGE; }
            else if (a && g.cur_y == 5) { menu_sound(2); menu_options_set_value(MO_AUDIO, 1); }
            else if (a && g.cur_y == 6) { menu_sound(3); g.next = ST_SELECT; }
        }
        if (b && g.state == g.next) { menu_sound(3); g.next = ST_SELECT; }
        break;
    }
    case ST_LOADGAME:
        /* LAB_8c0eea20: loadgame_frame + the cursor loadgame_select, the
         * file list FUN_8c09c714(111, 159, 0, white, 0), "Load Game" (row
         * 80) centred 320/122 Font_Options_Big, OK/EXIT; A -> "LOADING..."
         * (97) at 320/370 and the file (FUN_8c09c2ea), B -> 6.  The VMU
         * port and disc choices have no PC shape and are left out. */
        if (entry) { g.saves = save_game_count(); g.y_max = g.saves > 0 ? g.saves - 1 : 0; g.y_min = 0; g.x_max = 0; g.cur_y = 0; g.loading = 0; }
        widgets_show((1 << W_BG1) | (1 << W_BG2) | (1 << W_RING) | (1 << W_BG4) | (1 << W_BUTTONS) |
                     (1 << W_LG_FRAME) | (g.saves > 0 ? (1 << W_LG_SELECT) : 0));
        if (g.w[W_LG_SELECT]) obj_set_pos(g.w[W_LG_SELECT], 0.0f, 127.0f - 20.0f * (float)g.cur_y, k_widgets[W_LG_SELECT].z);
        g.b_target = ST_SELECT; g.start_target = ST_LOADGAME; g.a_target = ST_LOADGAME;
        if (a && g.state == g.next && !g.fired && g.saves > 0) {
            int slot = save_game_slot_of(g.cur_y);
            menu_sound(2);
            if (slot >= 0 && save_game_load(slot)) {
                g.fired = 1; g.loading = 1;
                screen_fade_start(0, 10, 1);
                fprintf(stderr, "[title] LOAD GAME: file %d (slot %d)\n", g.cur_y, slot + 1);
            } else {
                /* (1797) FUN_8c0eea20: a save of the other disc -> row 81
                 * "Load from Disc 2" (row 82 "... Disc 1") centred at 300/0x168,
                 * Font_Options_Small, 0x28 frames; a failed read -> row 173
                 * "NOT LOADED CORRECTLY." centred at 320/0x172, Font_EstileSmall,
                 * 100 frames.  The menu stays. */
                int d = save_game_refused_disc();
                menu_sound(3);                           /* (1796) refused: the menu stays */
                if (d) { g.msg_row = d == 2 ? 81 : 82; g.msg_font = "Font_Options_Small"; g.msg_x = 300; g.msg_y = 0x168; g.msg_ticks = 0x28; }
                else   { g.msg_row = 173; g.msg_font = "Font_EstileSmall"; g.msg_x = 0x140; g.msg_y = 0x172; g.msg_ticks = 100; }
                fprintf(stderr, "[title] LOAD GAME refused: file %d, row %d (render frame %u)\n",
                        g.cur_y, g.msg_row, (unsigned)kmyGetFrameCount());
            }
        }
        if (b && g.state == g.next && !g.fired) { menu_sound(3); g.next = ST_SELECT; }
        break;
    case ST_LANGUAGE:
        /* LAB_8c0ee4c0: rows 0..3 = DAT_8c152470, 4 = EXIT -> 7; B -> 7 */
        if (entry) { g.y_max = 4; g.y_min = 0; g.x_max = 0; g.cur_y = 0; }
        widgets_show((1 << W_BG1) | (1 << W_BG2) | (1 << W_RING) | (1 << W_BG4) | (1 << W_BUTTONS));
        g.b_target = ST_OPTIONS; g.start_target = ST_LANGUAGE;
        g.a_target = g.cur_y == 4 ? ST_OPTIONS : ST_LANGUAGE;
        if (a && g.state == g.next) {
            if (g.cur_y < 4) {
                menu_sound(2);
                g_config.language = g.cur_y;
                screen_fade_start(0, 10, 0);
                fprintf(stderr, "[title] language %d\n", g.cur_y);
            } else { menu_sound(3); g.next = ST_OPTIONS; }
        }
        if (b && g.state == g.next) { menu_sound(3); g.next = ST_OPTIONS; }
        break;
    default:
        /* 9..13: not walked; back to the options / select screen */
        fprintf(stderr, "[title] state %d is not on this port, back\n", g.state);
        g.next = g.state == ST_ADJUST ? ST_OPTIONS : ST_SELECT;
        break;
    }
}

/* FUN_8c0f0af4 -- mode 1's callback B, after the frame. */
static void post_frame(void)
{
    fprintf(stderr, "[title] result %d at frame %.0f (state %d)\n", g.result, (double)g.frames, g.state);
    if (g.result == 1) {
        if (fmv_player_start("0") == 0) g.movie = 1;
    } else if (g.result == 2) {
        asb_subtitle_track_play("01_06");
        if (!music_is_playing() && fmv_player_start("01_06") == 0) g.movie = 2;
        else g.movie = 0;
        if (!g.movie) {
            /* no movie: straight to 5 as the DC does after it */
            screen_fade_start(0, 0xd, 0);
            set_state(ST_START); g.entered = 1;
            title_music_start();
        }
    }
    g.result = 0;
}

void title_screen_tick(Camera *cam, GameObject *player, float dt, const TitleInput *in)
{
    if (!g.active) return;

    /* the hero is not part of this scene */
    if (player && !g.player_hidden) {
        player->flags &= ~OBJ_FLAG_VISIBLE;
        kmySetPlayerInputSuppressed(1);
        g.player_hidden = 1;
    }
    if (cam) {
        camera_set_type(cam, CAMERA_CINEMATIC);
        camera_set_path_hook(title_camera_hook);
    }

    /* a movie of ours: wait for it, then continue as FUN_8c0f0af4 does */
    if (g.movie) {
        fmv_player_tick();
        if (fmv_player_playing()) return;
        int which = g.movie; g.movie = 0;
        if (which == 2) {
            screen_fade_start(0, 0xd, 0);
            set_state(ST_START); g.entered = 1;
            title_music_start();
        }
        return;
    }

    /* object.c's line-of-sight stand-in turns every animated prop to face
     * the hero each frame; the widgets are screens, not props */
    for (int i = 0; i < W_COUNT; i++)
        if (g.w[i] && i != W_RING) obj_set_rot(g.w[i], 0, 0, 0);
    if (g.w[W_RING]) obj_set_rot(g.w[W_RING], 0, 0, g.angle);

    /* The DC's game frame is rate/2 = 30 Hz (DAT_8c147b30 counts them;
     * the Game Over timers are (rate/2)*seconds, (667)), so the 62/20/44
     * above are 30-Hz frames -- as are screen_fade.c's. */
    g.frame_acc += dt * video_step_rate();   /* (1984) */
    int steps = (int)g.frame_acc;
    if (steps > 4) steps = 4;
    g.frame_acc -= (float)steps;
    if (steps <= 0) return;

    int nx, ny, a, b, start;
    read_input(in, &nx, &ny, &a, &b, &start);

    for (int step = 0; step < steps; step++) {
        g.frames += 1.0f;
        g.frames_in_state++;
        if (g.msg_ticks > 0) g.msg_ticks--;          /* (1797) FUN_8c0e9fe0 counts the record down */
        if (!g.entered) g.entered = 1;

        /* the cursor (FUN_8c0f024c), once per tick */
        if (step == 0 && g.state == g.next) {
            if (ny < 0 && g.cur_y > g.y_min) { g.cur_y--; menu_sound(1); }
            else if (ny > 0 && g.cur_y < g.y_max) { g.cur_y++; menu_sound(1); }
            /* the hidden LOAD GAME row is not a stop (LAB_8c0ed6c0 without a VMU) */
            if (g.state == ST_SELECT && g.cur_y == 1 && !g.saves) g.cur_y = ny < 0 ? 0 : 2;
            if (g.state == ST_OPTIONS && nx != 0 && g.cur_y <= 2) g.toggled = 1;
            else if (nx < 0 && g.cur_x > 0) { g.cur_x--; menu_sound(0); }
            else if (nx > 0 && g.cur_x < g.x_max) { g.cur_x++; menu_sound(0); }
        }

        /* the ring and the pulse */
        g.angle += 0.001f;
        if (g.angle > 6.2831855f) g.angle -= 6.2831855f;
        g.pulse += 7;
        if (g.pulse > 0xfa) g.pulse -= 0xfa;

        /* the transition */
        int switched = 0;
        if (g.next != g.state) {
            g.trans--;
            if (g.trans < 0) { g.trans = TRANS_FRAMES; screen_fade_start(0, TRANS_FRAMES, 1); }
            if (g.trans == 0) {
                g.entered = 0;
                g.state = g.next;
                screen_fade_start(0, TRANS_FRAMES, 0);
                g.cur_y = 0; g.cur_x = 0; g.frames_in_state = 0;
                switched = 1;
                if (g.result) { post_frame(); return; }
            }
        }
        (void)switched;

        /* state 5 idle with the music run out -> the attract movie */
        if (g.state == ST_START && g.frames - g.music_frame > ATTRACT_IDLE && !music_is_playing()) {
            g.result = 2;
            music_stop();
            post_frame();
            return;
        }
        handler(step == 0 ? a : 0, step == 0 ? b : 0, step == 0 ? start : 0);
        if (g.result) { post_frame(); return; }
    }
}

void title_screen_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(draw_overlay);
}
