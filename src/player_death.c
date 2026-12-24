/* player_death.c -- (667) the hero's death and the Game Over screen.
 * The DC chain is in player_death.h. */

#include "positional_audio.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdlib.h>
#include <ctype.h>
#include "player_death.h"
#include "hero_hit.h"
#include "footsteps.h"
#include "player_hp.h"
#include "asw_loader.h"
#include "bike.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "game_mode.h"
#include "hud_radar.h"
#include "music.h"
#include "music_fade.h"
#include "audio64.h"
#include "locale.h"
#include "ui_text.h"
#include "pause_menu.h"
#include <GL/gl.h>
#include "kamui2.h"
#include "hud_sprite.h"
#include "hud_space.h"

enum { ST_ALIVE = 0, ST_DYING, ST_GAMEOVER, ST_DONE, ST_LICENCE };

static int   g_state = ST_ALIVE;
static float g_t = 0.0f;            /* seconds in the current state */
static int   g_cursor = 0;          /* 0 = Continue, 1 = EXIT */
static int   g_saved_mode = 0;      /* 0x8c238748 */
static int   g_result = PLAYER_DEATH_NONE;
static int   g_frames = 0;

#define GO_MENU_DELAY   1.0f        /* 0x8c238758: (rate/2)*2 frames */
#define GO_TIMEOUT     15.0f        /* 0x8c238750: (rate/2)*30 frames */
#define DIE_FALLBACK    4.0f        /* port: if the clip never reports its end */

/* (1862) the clip of a death by a hit is EXPLOSION_FRONT / _BACK on the DC, and
 * the screen goes black after 22 ticks (the user's choice, 2026-12-23: as in
 * the original).  HH_DEATH_HIT_CLIP=0 = always DIE, he falls forward. */
static int g_by_hit = 0, g_die_tick = 0;
static int death_hit_clip(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_DEATH_HIT_CLIP"); on = !(e && e[0] == '0'); }
    return on;
}

void player_death_reset(void)
{
    if (g_state != ST_ALIVE) kmySetPlayerInputSuppressed(0);
    g_state = ST_ALIVE; g_t = 0.0f; g_cursor = 0; g_result = PLAYER_DEATH_NONE;
    hero_hit_death_end(); g_by_hit = 0;
}

int player_death_active(void) { return g_state != ST_ALIVE; }

/* FUN_8c0dcc50's hero reset: out of state 0xd, the locomotion clip back. */
void player_death_revive(GameObject *jack)
{
    player_death_reset();
    if (jack && jack->anim && jack->anim->clip_count > 0) {
        jack->anim_once = 0;
        obj_blend_to_clip(jack, 0);           /* STAND */
        jack->anim_playing = 1;
    }
}

static int find_clip(GameObject *o, const char *name)
{
    if (!o || !o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strcasecmp(o->anim->clips[i].name, name) == 0) return i;
    return -1;
}

/* FUN_8c102c98 */
static void begin_dying(GameObject *jack)
{
    g_state = ST_DYING; g_t = 0.0f;
    g_die_tick = 0;
    g_by_hit = death_hit_clip() && hero_hit_death(jack);
    int die = g_by_hit ? -1 : find_clip(jack, "DIE");           /* clip 0x4c in JACK.AAD */
    if (jack && die >= 0) {
        /* (1858) whatever held the old clip lets go: the fall pose freezes it,
         * the gait sets its rate, walking backwards runs it in reverse */
        jack->anim_frozen = 0; jack->anim_reverse = 0; jack->anim_rate = 0.0f;
        obj_blend_to_clip(jack, die);
        jack->anim_once = 1;
        jack->anim_reverse = 0;
        jack->anim_playing = 1;
    }
    kmySetPlayerInputSuppressed(1);              /* +0x80 = 0: no locomotion */
    asb_enemy_post_all(0x400000u);               /* FUN_8c05cb68: HeroDied */
    fprintf(stderr, "[death] hero down: clip %s, HeroDied posted\n",
            g_by_hit ? "EXPLOSION" : die >= 0 ? "DIE" : "(none found)");
}

/* FUN_8c073190 */
static void begin_game_over(void)
{
    /* (685) In a licence level (flag 0x84/0xff, set by the LICENCE_*
     * scripts) there is no Game Over: FUN_8c073190's other arm sends
     * event 0x1e (-1, 1) to the level script, whose handler calls
     * API[536] mode 1 -- the FAILED panel and its Retry/EXIT list. */
    if (asb_cond_flag_query(0x84, 0xff)) {
        g_state = ST_LICENCE; g_t = 0.0f;
        asb_event_to_level_script(0x1e, 0xffffffffu, 1);
        fprintf(stderr, "[death] licence level: event 0x1e to the level script instead of Game Over\n");
        return;
    }
    g_state = ST_GAMEOVER; g_t = 0.0f; g_cursor = 0;
    g_saved_mode = game_mode_get();
    /* (1787) he died while steering a spider: the continued level has none,
     * and nothing would ever leave mode 29 again */
    if (g_saved_mode == 0x1d) g_saved_mode = 5;
    hud_radar_set_state(0);                          /* (1779) 0x8c0731fc: FUN_8c0b1378(0) */
    game_mode_set(0x1c);
    /* (1798) FUN_8c073190 0x8c07320c..: FUN_8c09fe68(1, 1.0, 0) -- Kanal 1
     * sofort auf 1,0 --, FUN_8c09ef00(1.0, 0.5, 0.5, 0.5), dann der Titel. */
    if (!getenv("HH_MUSIC_BASE_OLD")) {
        music_fade_to(1, 1.0f, 0);
        music_fade_set_base(1.0f);
        music_alert_set_levels(0.5f, 0.5f, 0.5f);
        a64SetMusicVolume(music_fade_volume255());
    }
    fprintf(stderr, "[musik] Game Over: Musikpegel %d/255\n", a64GetMusicVolume());
    music_play("GameOverGM", 0, 0);
    /* (1349) FUN_8c073190: FUN_8c0d7918(4) -- the world's emitters hold for
     * the Game Over screen (the level is reloaded after it). */
    if (!pos_audio_snd_mode_old()) pos_audio_menu_pause(1, -1);
    fprintf(stderr, "[death] game over: mode %d -> 28, GameOverGM, %.0f s (frame %d)\n",
            g_saved_mode, (double)GO_TIMEOUT, g_frames);
}

void player_death_game_over(void)
{
    if (g_state == ST_GAMEOVER || g_state == ST_LICENCE || g_state == ST_DONE) return;
    kmySetPlayerInputSuppressed(1);
    begin_game_over();
}

static void go_sound(const char *n)
{
    int h = pos_audio_emitter_start(n, 0, 0, 0, 0, 0, 1.0f, 0, 0);
    fprintf(stderr, "[death] Klang %s -> %s\n", n, h >= 0 ? "spielt" : "kein Klang");
}

int player_death_tick(GameObject *jack, float dt, int nav, int confirm)
{
    /* HH_DIE_TEST=<frame>: kill the hero at that frame (headless check of
     * the whole chain); HH_DIE_TEST_PICK=<frame>: confirm the menu then. */
    static int test_frame = -2, pick_frame = -2;
    int *pframes = &g_frames; int frames;
    if (test_frame == -2) {
        const char *v = getenv("HH_DIE_TEST"); test_frame = v ? atoi(v) : -1;
        v = getenv("HH_DIE_TEST_PICK"); pick_frame = v ? atoi(v) : -1;
    }
    frames = ++*pframes;
    if (frames == test_frame && g_state == ST_ALIVE) player_hp_damage(player_hp_get() + 1.0f);
    if (frames == pick_frame) confirm = 1;

    /* (1272) The fall into the void, hero controller 0x8c10330e..0x8c10335e:
     * FUN_8c077d9c(ctx+0x50) == -9999999 (no GBSP ground triangle under him)
     * counts G_8c152460 up once per controller tick; once it is no longer
     * below trunc(0.5 + 15 * G_8c147b38 (1.0)) = 15, ctx+0x9c (health) = 0.
     * Any tick WITH ground resets it.  On foot only (the bike has its own
     * controller); a level without ground triangles is skipped (the probe
     * there says "nothing" everywhere).  Ticks at 30/s (fps>>1, feedback
     * memory).  HH_FALL_DEATH=0 = off. */
    if (g_state == ST_ALIVE && jack) {
        static int on = -1; static float acc = 0.0f;
        if (on < 0) { const char *e = getenv("HH_FALL_DEATH"); on = !(e && e[0] == '0'); }
        /* (1914) the counter lives in the hero controller, so it needs the level
         * tick and the hero's own gate.  Without them the VR menu, which has no
         * ground, killed him 5 s after he came in from a level.
         * HH_FALL_ANY_MODE=1 = alt. */
        static int any = -1;
        if (any < 0) { const char *e = getenv("HH_FALL_ANY_MODE"); any = e && e[0] == '1'; }
        int md = game_mode_get();
        int runs = any || ((game_mode_tick_flags(md) & GM_TICK_LEVEL) && game_mode_runs_hero(md));
        if (!runs) acc = 0.0f;
        if (on && runs && !bike_active() && asw_ground_tri_count() > 0) {
            float gy; int surf;
            if (asw_ground_probe(jack->pos[0], jack->pos[1], jack->pos[2], &gy, &surf)) acc = 0.0f;
            else {
                acc += dt;
                if (acc > 15.0f / 30.0f && player_hp_get() > 0.0f) {
                    fprintf(stderr, "[death] kein GBSP-Boden unter Jack (%.0f, %.0f, %.0f) seit %.2f s -- Sturz ins Leere, HP = 0 (0x8c103348)\n",
                            jack->pos[0], jack->pos[1], jack->pos[2], acc);
                    player_hp_kill();
                }
            }
        } else acc = 0.0f;
    }

    switch (g_state) {
    case ST_ALIVE:
        if (player_hp_get() <= 0.0f) begin_dying(jack);
        return g_state == ST_ALIVE ? PLAYER_DEATH_NONE : PLAYER_DEATH_BUSY;
    case ST_DYING:
        g_t += dt;
        /* 0x8c109554..0x8c10967a: the sounds of the fall, and for a death by a
         * hit the end after 22 ticks */
        for (int t = (int)(g_t * 30.0f + 0.001f); g_die_tick < t; ) {
            g_die_tick++;
            if (!jack) continue;
            if (!g_by_hit && g_die_tick == 11) hero_rustle(jack, 0, 0.4f);
            if (g_die_tick == (g_by_hit ? 10 : 38))
                pos_audio_emitter_start("WalkSounds\\BodyFall2", jack->pos[0], jack->pos[1], jack->pos[2], 0.0f, 1000.0f, 0.3f, 0, 1);
        }
        if (g_by_hit) { if (g_die_tick >= 22) begin_game_over(); return PLAYER_DEATH_BUSY; }
        /* 0x8c109682: the DIE clip has run out (frame counter 0) */
        if ((jack && !jack->anim_playing) || g_t >= DIE_FALLBACK) begin_game_over();
        return PLAYER_DEATH_BUSY;
    case ST_LICENCE:
        return PLAYER_DEATH_BUSY;           /* the licence frame owns the exits */
    case ST_GAMEOVER:
        g_t += dt;
        if (g_t < GO_MENU_DELAY) return PLAYER_DEATH_BUSY;
        /* (1773) the clicks: InputVertical on a real move (0x8c0735ca,
         * 0x8c07365c), InputOk for Continue only (0x8c0736fc) -- EXIT
         * leaves without one */
        if (nav < 0 && g_cursor > 0) { g_cursor--; go_sound("Menu\\InputVertical"); }
        if (nav > 0 && g_cursor < 1) { g_cursor++; go_sound("Menu\\InputVertical"); }
        if (confirm) {
            if (g_cursor == 0) go_sound("Menu\\InputOK");
            g_result = g_cursor == 0 ? PLAYER_DEATH_CONTINUE : PLAYER_DEATH_EXIT;
            g_state = ST_DONE;
            fprintf(stderr, "[death] %s chosen\n", g_cursor == 0 ? "Continue" : "EXIT");
        } else if (g_t >= GO_TIMEOUT) {
            g_result = PLAYER_DEATH_EXIT;
            g_state = ST_DONE;
            fprintf(stderr, "[death] countdown over -> MainMenu\n");
        }
        if (g_state == ST_DONE) {
            game_mode_set(g_saved_mode);
            /* (1349) the DC clears the mode with the next level load
             * (FUN_8c0954b4 / FUN_8c0f0050: FUN_8c0d7918(0)); here at the
             * same hand-over, so a continue without a reload hears again. */
            if (!pos_audio_snd_mode_old()) pos_audio_menu_pause(0, -1);
            return g_result;
        }
        return PLAYER_DEATH_BUSY;
    default:
        return g_result;
    }
}

/* Mode 0x1c's drawer (0x8c07330c ff.): a dark screen, the two rows in
 * font_options_small centred at x = 320 (FUN_8c0e9168 centres), the
 * countdown in font_options_big.  Colours as the options menu: the cursor
 * row white, the other grey (0xff828282); the countdown 0xffbababa. */
/* (990) FUN_8c0e9168 zentriert.  Auf dem verhaeltnistreuen Raster der
 * Menues (pause_menu_place_text, (589)): ui_text_draw_now() streckt Orte mit
 * vw/640, Glyphen mit vh/480 -- auf 16:9 stand die Zeile so um ein Achtel
 * ihrer Breite links von der Mitte. */
static void pd_text_centered(const char *font, float x, float y, unsigned argb, const char *t)
{
    int vw = 640, vh = 480;
    float px, py, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, x, y, PM_ALIGN_C, ui_text_measure(font, t), &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, t);
}

static void draw_game_over(void)
{
    /* Not gated on kmyOverlaySuppressed(): that hides the HUD during a
     * cutscene, and mode 0x1c is a screen of its own. */
    if (g_state != ST_GAMEOVER) return;
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_GAMEOVER_ROM"); rom = !(e && e[0] == '0'); }
    if (!rom && g_t < GO_MENU_DELAY) return;

    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_TEXTURE_2D); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    /* (1152) FUN_8c073190's FUN_8c070114(0, 0, 0) cuts to black at once;
     * the port's 150/255 left the world showing.  HH_GAMEOVER_ROM=0 = alt. */
    glColor4ub(0, 0, 0, rom ? 255 : 150);
    glBegin(GL_QUADS);
        glVertex2f(0, 0); glVertex2f((float)vp[2], 0);
        glVertex2f((float)vp[2], (float)vp[3]); glVertex2f(0, (float)vp[3]);
    glEnd();
    if (rom) {
        /* (1152) the `Menu\gameover` model (FUN_8c073128 -> 0x8c238754:
         * a 640x480 black quad, the GAME OVER logo, the blue glow) drawn by
         * FUN_8c0c5d1c every tick of mode 0x1c (0x8c0733f6) around the
         * screen centre, model y down; its alpha 0 while the 60-tick delay
         * 0x8c238758 is above 30, then 1 - delay/30 (0x8c073364..0x8c0733ca) */
        static HudSpriteGroups m; static int tried = 0;
        if (!tried) { tried = 1; hud_sprite_load_groups(&m, "GAMEOVER"); }
        float left = GO_MENU_DELAY - g_t;
        float a = left > 0.5f ? 0.0f : (left <= 0.0f ? 1.0f : 1.0f - left / 0.5f);
        float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
        hud_space2(vp[2], vp[3], &sx, &sy, &hox, &hoy);
        for (int gi = 0; gi < m.ngroups && a > 0.0f; gi++) {
            const HudSpriteGroup *gr = &m.group[gi];
            glBlendFunc(GL_SRC_ALPHA, gr->additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            if (gr->tex) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, gr->tex); hud_sprite_bind_filter(gr->filter); }
            else glDisable(GL_TEXTURE_2D);
            glBegin(GL_TRIANGLES);
            for (int i = 0; i < gr->count; i++) {
                const HudSpriteGVert *v = &gr->verts[i];
                glColor4ub(v->r, v->g, v->b, (unsigned char)(v->a * a));
                glTexCoord2f(v->u, v->v);
                glVertex2f(hox + (320.0f + v->x) * sx, hoy + (240.0f - v->y) * sy);
            }
            glEnd();
        }
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    glColor4ub(255, 255, 255, 255);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW); glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    if (g_t < GO_MENU_DELAY) return;

    const char *rows[2] = { locale_table_row("STRING_COLLECTION", 140),
                            locale_table_row("STRING_COLLECTION", 141) };
    if (!rows[0]) rows[0] = "Continue";
    if (!rows[1]) rows[1] = "EXIT";
    const int y[2] = { 0xe6, 0xfa };
    for (int i = 0; i < 2; i++) {
        /* FONT_OPTIONS_SMALL has capitals only (font2d.c); the DC's glyph
         * lookup folds "Continue" onto them, so fold here as well. */
        char up[64]; int k = 0;
        for (const char *c = rows[i]; *c && k < 63; c++) up[k++] = (char)toupper((unsigned char)*c);
        up[k] = 0;
        /* (1152) 0x8c073432..0x8c07349c: both rows 0xff808080, the cursor
         * row a grey pulsing 120..255 over 40 ticks */
        unsigned c = i == g_cursor ? 0xffffffffu : 0xff828282u;
        if (rom) {
            int k = (int)(g_t * 30.0f) % 40;
            float f = (float)(k > 20 ? 40 - k : k) / 20.0f;
            unsigned gv = (unsigned)(120.0f + 135.0f * f);
            c = i == g_cursor ? (0xff000000u | gv << 16 | gv << 8 | gv) : 0xff808080u;
        }
        pd_text_centered("font_options_small", 320.0f, (float)y[i], c, up);
    }
    char num[16];
    int left = (int)(GO_TIMEOUT - g_t + 0.999f);
    if (left < 0) left = 0;
    snprintf(num, sizeof(num), "%d", left);
    pd_text_centered("font_options_big", 320.0f, (float)0x122, 0xffbababau, num);
}

void player_death_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(draw_game_over);
}
