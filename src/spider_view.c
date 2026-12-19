/* spider_view.c -- see spider_view.h. */
#include "spider_view.h"
#include "spider_pool.h"
#include "game_mode.h"
#include "hud_gauge.h"
#include "hud_sprite.h"
#include "ui_text.h"
#include "locale.h"
#include "pause_menu.h"
#include "kamui2.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static HudSpriteGroups s_iface;
static int   s_loaded;                   /* 1 = there, -1 = missing */
static float s_from[3], s_to[3], s_yaw_from, s_yaw_to, s_t;
static unsigned s_serial;
static int   s_was_active, s_a_prev = 1;

int spider_view_active(void)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_SPIDER_VIEW"); off = e && e[0] == '0'; }
    return !off && game_mode_get() == 29 && spider_pool_tracked() >= 0;
}

void spider_view_input(float steer, int a_down)
{
    if (!spider_view_active()) { s_a_prev = 1; spider_pool_control(0.0f, 0); return; }
    /* the press that used the spider is still down on the first frame */
    spider_pool_control(steer, a_down && !s_a_prev);
    s_a_prev = a_down;
}

int spider_view_camera(float dt, float eye[3], float *yaw)
{
    float e[3], y;
    unsigned n;
    if (!spider_view_active() || !spider_pool_eye(e, &y, &n)) { s_was_active = 0; return 0; }
    if (!s_was_active) {
        s_was_active = 1;
        memcpy(s_from, e, sizeof e); memcpy(s_to, e, sizeof e);
        s_yaw_from = s_yaw_to = y; s_t = 1.0f; s_serial = n;
    } else if (n != s_serial) {
        s_serial = n;
        float k = s_t < 1.0f ? s_t : 1.0f;
        for (int i = 0; i < 3; i++) { s_from[i] += (s_to[i] - s_from[i]) * k; s_to[i] = e[i]; }
        s_yaw_from += (s_yaw_to - s_yaw_from) * k;
        s_yaw_to = s_yaw_from + remainderf(y - s_yaw_from, 6.2831853f);
        s_t = 0.0f;
    }
    s_t += dt * 30.0f;
    float k = s_t < 1.0f ? s_t : 1.0f;
    for (int i = 0; i < 3; i++) eye[i] = s_from[i] + (s_to[i] - s_from[i]) * k;
    *yaw = s_yaw_from + (s_yaw_to - s_yaw_from) * k;
    return 1;
}

/* FUN_8c0e9168: centred text on the 640x480 grid. */
static void centered(int x, int y, int row)
{
    const char *t = locale_table_row("STRING_COLLECTION", row);
    if (!t || !*t) return;
    int vw = 640, vh = 480;
    float px, py, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, (float)x, (float)y, PM_ALIGN_C, ui_text_measure("Font_EstileSmall", t), &px, &py, &sc);
    ui_text_draw_scaled("Font_EstileSmall", px, py, sc, 0xffffffffu, t);
}

/* FUN_8c0b6b34 */
static void overlay(void)
{
    if (!spider_view_active()) return;
    if (!s_loaded) {
        s_loaded = hud_sprite_load_groups(&s_iface, "SPIDER_INTERFACE") ? 1 : -1;
        fprintf(stderr, "[spider] Spider_Interface: %s\n", s_loaded > 0 ? "geladen" : "FEHLT");
    }
    if (s_loaded > 0) hud_model_2d(&s_iface, 0.0f, 0.0f, 0xffffffffu, 0);
    centered(103, 432, 147);   /* Move */
    centered(537, 432, 148);   /* Jump */
}

void spider_view_init(void)
{
    static int done = 0;
    s_loaded = 0;              /* the archive may have changed */
    if (done) return;
    done = 1;
    kmyAddOverlayHook(overlay);
}
