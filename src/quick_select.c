/* quick_select.c -- see quick_select.h. */
#include "quick_select.h"
#include "inventory.h"
#include "hero_weapon.h"
#include "hero_gear.h"
#include "hero_aim_pose.h"
#include "player_hp.h"
#include "game_mode.h"
#include "asb_level.h"
#include "positional_audio.h"
#include "projectile.h"
#include "font2d.h"
#include "ui_text.h"
#include "kamui2.h"
#include "locale.h"
#include "hud_sprite.h"
#include "hud_space.h"
#include "indicator.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QS_MAX 32

static const int k_jack[]   = { 2, 3, 4, 9, 8, 5, 7, 1, 6, 56, 13, 0 };   /* 0x8c151aa4 */
static const int k_angela[] = { 12, 7, 1, 6, 56, 13, 0 };                 /* 0x8c151ad4 */

static int   s_open;          /* DAT_8c151af0 */
static int   s_armed;         /* DAT_8c151b30: keys were up since the last move */
static int   s_cursor;        /* _DAT_8c25b080 */
static int   s_last = -1;     /* _DAT_8c25b088 */
static int   s_conf = -1;     /* _DAT_8c25b084 */
static float s_now, s_t0;     /* DAT_8c147b28 / _DAT_8c25b090, seconds */
static int   s_deferred = -1;    /* _DAT_8c25b07c: a weapon waiting for ctx+0x13c */
static float s_press = -1000.0f;  /* _DAT_8c25b094: the last action's time */
static float s_flash[3] = { -1000.0f, -1000.0f, -1000.0f };   /* (1478) left/right/down press times */
static int   s_list[QS_MAX], s_n;

static int trace(void)
{
    static int t = -1;
    if (t < 0) t = getenv("HH_QUICK_TRACE") ? 1 : 0;
    return t;
}

int quick_select_open(void) { return s_open; }

static void sound(const char *name)
{
    pos_audio_emitter_start(name, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.4f, 0, 0);   /* FUN_8c0d6a64, 0.4 */
}

static void build_list(void)
{
    {   /* HH_QUICK_ITEMS="<id>,..." puts one of each into the bank, once, and unlocks it (test aid) */
        static int done = 0;
        const char *e = getenv("HH_QUICK_ITEMS");
        if (!done && e) {
            done = 1;
            for (const char *c = e; *c; ) {
                long v = strtol(c, (char **)&c, 10);
                if (v > 0) inventory_add((int)v, 1);
                if (*c == ',') c++; else break;
            }
        }
        for (const char *c = e; c && *c; ) {                /* and usable: 5/8/9 start locked, levels lock more */
            long v = strtol(c, (char **)&c, 10);
            if (v > 0) inventory_set_available((int)v, 1);
            if (*c == ',') c++; else break;
        }
    }
    const int *l = asb_get_active_character() ? k_angela : k_jack;
    s_n = 0;
    for (int i = 0; l[i] && s_n < QS_MAX; i++)
        if (inventory_count(l[i]) > 0 && inventory_is_available(l[i]))
            s_list[s_n++] = l[i];
}

/* FUN_8c08f6b8 for the one callback the port carries; (833) also the
 * pause menu's ITEM page.  Returns 1 when the id has a use callback. */
int quick_select_use_item(int id)
{
    if (id == 13) {                                         /* FUN_8c0901d8 */
        float mx = player_hp_max(), hp = player_hp_get();
        if (mx > hp) {
            player_hp_heal(mx);
            inventory_remove(13, 1);
            if (trace()) fprintf(stderr, "[quick] Health used: %.0f -> %.0f\n", hp, player_hp_get());
        } else if (trace()) fprintf(stderr, "[quick] Health refused: already full\n");
        return 1;
    }
    if (id == 56) {                                         /* (807) FUN_8c090228 */
        float a = player_hp_armour();
        if (player_hp_use_adrenaline()) {
            inventory_remove(56, 1);
            if (trace()) fprintf(stderr, "[quick] adrenaline used: armour %.1f -> %.1f\n", a, player_hp_armour());
        } else if (trace()) fprintf(stderr, "[quick] adrenaline refused: armour %.1f\n", a);
        return 1;
    }
    /* (818) 90/50 are in the use table but in neither wheel list: their
     * real caller is the pause menu's ITEM page (the loop at 0x8c089c12
     * reads the same table), pause_menu.c's pm_item_keys since (833) */
    if (id == 24) {                                         /* (838) FUN_8c071340 */
        /* DAT_8c151490 = 0, then FUN_8c08a1c0("filofax", 0x65, 0x8c071310)
         * -- and FUN_8c08a1c0 is EMPTY in the retail ROM (it spills its
         * three arguments and returns).  0x8c071310 appears nowhere else as
         * a literal, so the callback never runs: it would have swapped the
         * Filofax for a LockerKey (FUN_8c08f460(24, 1); FUN_8c08f2dc(26, 1);
         * rings, preview).  Using the Filofax does nothing, as on the DC. */
        if (trace()) fprintf(stderr, "[quick] Filofax used: FUN_8c08a1c0 is empty, nothing happens\n");
        return 1;
    }
    if (id == 90) { hero_gear_use_shades(); return 1; }                       /* FUN_8c0902ae, not consumed */
    if (id == 50) { hero_gear_use_goggles(); return 1; }                      /* FUN_8c090262 */
    if (trace()) fprintf(stderr, "[quick] use %d: callback not in the port\n", id);
    return 0;
}

/* (817) ctx+0x13c, written by the hero tick at 0x8c1074ea..0x8c107542:
 * 1 when the action weight ctx+0x188 is 0.0, no reload (ctx+0x130) and no
 * shot pending (ctx+0x128).  The port does not keep the action weight (the
 * hero state machine's blend into special poses, rate ctx+0x184), so only
 * the other two are asked. */
static int s_calls;   /* overlay calls, for the probes */
static int hero_may_switch(void)
{
    {   /* HH_QUICK_BUSY="<from>-<to>": the hero counts as busy on those calls */
        static int parsed = 0, from = 0, to = -1;
        if (!parsed) { parsed = 1; const char *e = getenv("HH_QUICK_BUSY"); if (e) sscanf(e, "%d-%d", &from, &to); }
        if (s_calls >= from && s_calls <= to) return 0;
    }
    return !hero_weapon_reloading() && !hero_aim_pose_pending();
}

/* the four D-pad keys, virtual 11..14 */
static void keys(int *up, int *down, int *left, int *right)
{
    /* (1411) KORREKTUR: die Namen up/down/left/right hier sind die virtuellen
     * Tasten 11/12/13/14, und die liegen laut FUN_8c08dce8 auf dem Kreuz
     * LINKS/RECHTS/OBEN/UNTEN (0x8e/0x8f/0x8c/0x8d), nicht oben/unten/links/
     * rechts wie (711) las. HH_PAD_CROSS_OLD=1 = alt. */
    static int cold = -1;
    if (cold < 0) { const char *ce = getenv("HH_PAD_CROSS_OLD"); cold = (ce && ce[0] == '1'); }
    const uint32_t b = g_input.gp_buttons;
    const int k11 = cold ? SDL_CONTROLLER_BUTTON_DPAD_UP    : SDL_CONTROLLER_BUTTON_DPAD_LEFT;
    const int k12 = cold ? SDL_CONTROLLER_BUTTON_DPAD_DOWN  : SDL_CONTROLLER_BUTTON_DPAD_RIGHT;
    const int k13 = cold ? SDL_CONTROLLER_BUTTON_DPAD_LEFT  : SDL_CONTROLLER_BUTTON_DPAD_UP;
    const int k14 = cold ? SDL_CONTROLLER_BUTTON_DPAD_RIGHT : SDL_CONTROLLER_BUTTON_DPAD_DOWN;
    *up    = g_input.keys[SDL_SCANCODE_1] || (b & (1u << k11));
    *down  = g_input.keys[SDL_SCANCODE_2] || (b & (1u << k12));
    *left  = g_input.keys[SDL_SCANCODE_G] || (b & (1u << k13));
    *right = g_input.keys[SDL_SCANCODE_3] || (b & (1u << k14));
    /* HH_QUICK_TEST="<call>:<u|d|r>,..." */
    static int n = 0; static const char *e = NULL; static int parsed = 0;
    if (!parsed) { parsed = 1; e = getenv("HH_QUICK_TEST"); }
    n++;
    for (const char *c = e; c && *c; ) {
        long v = strtol(c, (char **)&c, 10);
        char k = (*c == ':') ? c[1] : 0;
        if (v == n) { if (k == 'u') *up = 1; if (k == 'd') *down = 1; if (k == 'r') *right = 1; }
        while (*c && *c != ',') c++;
        if (*c == ',') c++; else break;
    }
    if (*up + *down + *left + *right != 1) *up = *down = *left = *right = 0;
}

static void tick(float dt)
{
    s_now += dt;
    if (game_mode_get() != 5) return;
    int up, down, left, right;
    keys(&up, &down, &left, &right);
    /* (817) 0x8c0ae2e8..: a deferred weapon swallows the keys and is
     * applied as soon as the hero may switch (ctx+0x13c) */
    if (s_deferred != -1) {
        up = down = left = right = 0;
        if (hero_may_switch()) {
            hero_weapon_select_item(s_deferred);
            if (trace()) fprintf(stderr, "[quick] deferred %d applied at %.2f s -> weapon %d\n",
                                 s_deferred, s_now, hero_weapon_current());
            s_deferred = -1;
        }
    }
    build_list();

    if (!s_open) {
        if (!up && !down && !right) return;
        sound("Menu\\QuickMenuOpen");
        s_open = 1; s_armed = 0; s_t0 = s_now;
        s_press = s_now;                                 /* _DAT_8c25b094 = now: 0.4 s locked */
        s_cursor = 0;
        for (int i = 0; i < s_n; i++) if (s_list[i] == s_last) s_cursor = i;
        if (trace()) fprintf(stderr, "[quick] open: %d entr%s, on %d\n", s_n, s_n == 1 ? "y" : "ies",
                             s_n ? s_list[s_cursor] : -1);
        return;
    }
    float t = s_now - s_t0;
    if (t > 5.2f) {
        if (s_n && inventory_item_is_weapon(s_list[s_cursor])) { s_last = s_conf; s_conf = s_list[s_cursor]; }
        s_open = 0;
        if (trace()) fprintf(stderr, "[quick] closed\n");
        return;
    }
    if (!s_n) return;
    /* (816) 0x8c0ae622..0x8c0ae6a0: right 2, up 3, down 4; within 0.4 s
     * (0x8c0ae67c) of the last action none counts; with no key the stamp
     * goes to now - 1 so the next press passes at once; an action stamps
     * now.  Action 0 -- also a suppressed one -- arms right. */
    int act = right ? 2 : up ? 3 : down ? 4 : 0;
    if (act && s_now - s_press < 0.4f) act = 0;
    else if (!act) s_press = s_now - 1.0f;
    if (act) s_press = s_now;
    if (act == 0) { s_armed = 1; return; }
    if (act == 3 || act == 4) {
        s_armed = 0;
        s_t0 = s_now - 0.2f;                             /* 0x8c0ae720: fully shown at once */
        s_flash[act == 3 ? 0 : 1] = s_now;               /* (1478) 0x8c0ae6cc/0x8c0ae73a */
        s_cursor += (act == 3) ? -1 : 1;
        while (s_cursor < 0) s_cursor += s_n;
        while (s_cursor >= s_n) s_cursor -= s_n;
        if (s_n > 1) sound("Menu\\QuickMenuScroll");
        if (trace()) fprintf(stderr, "[quick] %s -> %d (%s) at %.2f s\n", act == 3 ? "up" : "down",
                             s_list[s_cursor], inventory_item_name(s_list[s_cursor]), s_now);
        return;
    }
    if (!s_armed) return;
    s_armed = 0;
    s_flash[2] = s_now;                                  /* (1478) 0x8c0ae78a */
    int id = s_list[s_cursor];
    if (inventory_item_is_weapon(id)) {
        s_last = s_conf; s_conf = id;
        if (hero_may_switch()) {                         /* 0x8c0ae7b0: ctx+0x13c */
            hero_weapon_select_item(id);
            sound("Menu\\QuickMenuClose");               /* only here (sound 3) */
            if (trace()) fprintf(stderr, "[quick] confirm %d (%s) -> weapon %d\n", id,
                                 inventory_item_name(id), hero_weapon_current());
        } else {
            s_deferred = id;                             /* _DAT_8c25b07c */
            if (trace()) fprintf(stderr, "[quick] confirm %d (%s) deferred: hero busy\n", id,
                                 inventory_item_name(id));
        }
    } else quick_select_use_item(id);
    s_t0 = s_now - 5.0f;                                 /* 0x8c0ae87c: the fade-out starts now */
}

/* (1477) The wheel as FUN_8c0ae260 draws it (0x8c0aeac0..0x8c0aef5c, read
 * raw).  Seven models from the name table 0x8c151af8, each through
 * FUN_8c0c57ec at a centre-relative position (y down), per-model alpha
 * byte +4 set every frame; S = the open/close slide (0 -> 1 in 0.2 s, back
 * after 5 s: literals 0.2 / 5 / -5 at 0x8c0ae99c..a4).  Then up to three
 * item icons (IndicatorItem 0x8c243ed8, TEXA frame = id) at
 * x = -160 + 67*S*(k-1), y 160, alpha 255 until 5 s, then -1275/s
 * (0x8c0ae5a0..d0), and the centre item's name in Font_EstileSmall centred
 * on (160, 360), colour alpha*0x01010101 (FUN_8c0e9168).
 * The arrows' brightening on a press: arrow_col() (1478). */
typedef struct { const char *name; HudSpriteGroups g; int ok; } QsModel;
/* (1478) arrow flash: a press writes 90 to 0x8c25b098 (left), 0x8c25b09c
 * (right), 0x8c25b0a0 (down = confirm); each drawn DC frame the arrow is
 * grey (v + 0xa0) and v drops by 10, i.e. 0xfa back to 0xa0 in 9 frames at
 * 30 Hz.  Kept as press time stamps; HH_QUICK_FLASH_OFF=1 = none. */
static unsigned arrow_col(float since)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_QUICK_FLASH_OFF"); off = (e && e[0] == '1'); }
    int v = off ? 0 : 90 - 10 * (int)(since * 30.0f);
    if (v < 0 || since < 0.0f) v = 0;
    unsigned g = (unsigned)(v + 0xa0);
    return 0xff000000u | g << 16 | g << 8 | g;
}
static QsModel s_mod[7] = {
    { .name = "QUICKSELECT_BG2" }, { .name = "QUICKSELECT_FRAME_GLOW" }, { .name = "QUICKSELECT_BG1" },
    { .name = "QUICKSELECT_FRAME_BLACK" }, { .name = "QUICKSELECT_ARROW_LEFT" },
    { .name = "QUICKSELECT_ARROW_RIGHT" }, { .name = "QUICKSELECT_ARROW_DOWN" },
};
enum { QM_BG2, QM_GLOW, QM_BG1, QM_BLACK, QM_LEFT, QM_RIGHT, QM_DOWN };

static int gfx_old(void)
{
    static int o = -1;
    if (o < 0) { const char *e = getenv("HH_QUICK_GFX_OLD"); o = (e && e[0] == '1'); }
    return o;
}

static void overlay_rom(float t)
{
    static int loaded = 0;
    if (!loaded) {
        loaded = 1;
        for (int i = 0; i < 7; i++) {
            s_mod[i].ok = hud_sprite_load_groups(&s_mod[i].g, s_mod[i].name);
            if (trace()) fprintf(stderr, "[quick] model %s: %s\n", s_mod[i].name, s_mod[i].ok ? "ok" : "MISSING");
        }
    }
    float S = t < 0.2f ? t * 5.0f : t <= 5.0f ? 1.0f : 1.0f - (t - 5.0f) * 5.0f;
    if (S < 0.0f) S = 0.0f;
    if (S > 1.0f) S = 1.0f;
    const float d = 67.0f * S;
    /* back to front, as the ROM calls them */
    hud_model_2d_scaled(&s_mod[QM_BG2].g,   -160.0f,     160.0f, 1.0f,  0xbeffffffu);
    hud_model_2d_scaled(&s_mod[QM_GLOW].g,  -160.0f,     149.0f, 1.05f, 0xffffffffu);
    hud_model_2d_scaled(&s_mod[QM_BG1].g,   -160.0f - d, 157.0f, 1.0f,  0x7fffffffu);
    hud_model_2d_scaled(&s_mod[QM_BLACK].g, -160.0f - d, 150.0f, 1.0f,  0xffffffffu);
    hud_model_2d_scaled(&s_mod[QM_BG1].g,   -160.0f + d, 157.0f, 1.0f,  0x7fffffffu);
    hud_model_2d_scaled(&s_mod[QM_BLACK].g, -160.0f + d, 150.0f, 1.0f,  0xffffffffu);
    hud_model_2d_scaled(&s_mod[QM_LEFT].g,  -198.0f - d, 160.0f, 1.0f,  arrow_col(s_now - s_flash[0]));
    hud_model_2d_scaled(&s_mod[QM_RIGHT].g, -122.0f + d, 160.0f, 1.0f,  arrow_col(s_now - s_flash[1]));
    hud_model_2d_scaled(&s_mod[QM_DOWN].g,  -160.0f,     190.0f, 1.0f,  arrow_col(s_now - s_flash[2]));

    float ia = t <= 5.0f ? 255.0f : 255.0f - (t - 5.0f) * 1275.0f;
    if (ia < 0.0f) ia = 0.0f;
    for (int k = 0; k < 3; k++) {
        int i = s_cursor + k - 1;
        if (s_n >= 3) i = ((i % s_n) + s_n) % s_n;
        else if (i < 0 || i >= s_n) continue;
        indicator_draw_item_icon(s_list[i], -160.0f + d * (float)(k - 1), 160.0f, (int)ia);
    }
    const Font2DFont *f = ui_text_font("Font_EstileSmall");
    if (!f) f = ui_text_font("Font_menu");
    if (!f) return;
    const char *nm = locale_inventory_row(s_list[s_cursor]);
    if (!nm || !*nm) nm = inventory_item_name(s_list[s_cursor]);
    if (!nm) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy, hox, hoy;
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    float w = font2d_text_width(f, nm, sy);
    unsigned char c = (unsigned char)ia;
    font2d_draw(f, hox + 160.0f * sx - w * 0.5f, hoy + 360.0f * sy, sy, c, c, c, c, nm);
}

static void overlay(void)
{
    s_calls++;
    if (!game_mode_world_hud()) return;      /* (841) FUN_8c04ddb4: flag 0x40, no letterbox */
    tick(projectile_last_dt());
    if (!s_open || !s_n) return;
    float t = s_now - s_t0;
    if (!gfx_old()) { overlay_rom(t); return; }
    float a = t < 0.2f ? t * 1275.0f : t <= 5.0f ? 255.0f : (5.2f - t) * 1275.0f;
    if (a < 0.0f) a = 0.0f;
    if (a > 255.0f) a = 255.0f;
    const Font2DFont *f = ui_text_font("Font_menu");
    if (!f) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    const float sc = (float)vh / 480.0f;
    for (int k = -1; k <= 1; k++) {
        if (s_n < 2 && k) continue;
        int i = (s_cursor + k + s_n) % s_n;
        /* the item's row of INVENTORY.CSV is its localized name (locale.h) */
        const char *nm = locale_inventory_row(s_list[i]);
        if (!nm || !*nm) nm = inventory_item_name(s_list[i]);
        char buf[64];
        snprintf(buf, sizeof buf, "%s", nm ? nm : "?");
        float w = font2d_text_width(f, buf, 1.0f);
        float y = 380.0f + 22.0f * (float)k;
        unsigned char c = k ? 160 : 255;
        font2d_draw(f, (560.0f - w) * sc, y * sc, sc, c, c, k ? c : 120,
                    (unsigned char)(k ? a * 0.6f : a), buf);
    }
}

void quick_select_install(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(overlay);
}
