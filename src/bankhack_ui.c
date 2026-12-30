/* (988) BANKHACK an API[398]: Blockieren, Eingabe, Zeichnen.
 *
 * Blockieren wie choice_menu.c / interaction_mode.c: das rufende Skript
 * haelt mit einem Platzhalter auf dem Stapel an, das Ergebnis (G_8c25aed0)
 * wird beim Ende hineingeschrieben; der Spieler steht still.
 *
 * Eingabe: Satz 12 der DC -- Kreuz/Stick bewegen den Cursor (je Druck ein
 * Feld, G_8c25aec4 verlangt Loslassen), A/B/X/Y (Achsen 2/3/4/5) setzen
 * die Werte 0/1/2/3.  Tastatur: Pfeile, 1-4.
 *
 * ZEICHNEN (989) wie die DC: Tunnel (puzzle_bank_tunnel, Abschnitte entlang
 * z), Kaesten (puzzle_bank_box) in den Farben aus 0x8c1518c8, pulsierender
 * Cursor, Kamera je Stufe aus den Tabellen des Hakenprologs, linear ueber
 * 1,5 s (FUN_8c0a9930).  HUD (990) wie die DC: bank_interface, 20 Stuecke
 * puzzle_bank_bar als Zeitbalken, die String_Collection-Zeilen 162..168.
 * PORT-ERSATZ bleibt nur das 2D-Gitter als Rueckfall ohne Modelle (oder
 * HH_BANKHACK_2D=1).  KLAENGE (992): Gruppen 0x34/0x26 an den ROM-Stellen.
 *
 * HH_BANKHACK_AUTO=play     spielt fehlerfrei (Laeufe ohne Spieler)
 * HH_BANKHACK_AUTO=<0|1|2>  endet sofort mit diesem Ergebnis
 * HH_API398=0               alter Stummel (gibt 0 zurueck)              */
#include "bankhack_ui.h"
#include "game_mode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>
#include <SDL2/SDL.h>

#include "bankhack.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "player_control.h"
#include "ui_text.h"
#include "positional_audio.h"
#include "acm_play.h"
#include "locale.h"
#include "pause_menu.h"
#include "kamui2.h"
#include "hud_sprite.h"
#include <math.h>

static struct {
    int    open;
    struct asb_script *waiter;
    int    slot;
    int    autoplay;       /* 1 = fehlerfreier Spieler */
    int    prev_dx, prev_dy, prev_btn;
    long   frames;
    int   mode_handle;                 /* (1906) */
} g_ui;

int asb_script_is_blocked_chain(struct asb_script *s) __attribute__((weak));

int bankhack_ui_blocks(struct asb_script *s)
{
    return g_ui.open && s && s == g_ui.waiter;
}

static int bh_block_fn(asb_script_t *s)
{
    if (bankhack_ui_blocks(s)) return 1;
    return asb_script_is_blocked_chain ? asb_script_is_blocked_chain(s) : 0;
}

static void bh_loops(int on);

static void bh_finish(int result, const char *why)
{
    if (!g_ui.open) return;
    if (g_ui.waiter && g_ui.slot >= 0 && g_ui.slot < g_ui.waiter->stack_top)
        g_ui.waiter->stack[g_ui.slot] = (uint64_t)(uint32_t)result;
    bh_loops(0);                                       /* FUN_8c0d4b9c x2 */
    if (g_ui.mode_handle) { game_mode_pop(g_ui.mode_handle); g_ui.mode_handle = 0; }
    player_control_set(1);
    fprintf(stderr, "[bankhack] Ende: Ergebnis %d nach %ld Bildern (%s)\n", result, g_ui.frames, why);
    g_ui.open = 0;
    g_ui.waiter = NULL;
    g_ui.slot = -1;
}

static int key(int sc) { return g_input.keys[sc] != 0; }
static int pad(int b)  { return (g_input.gp_buttons & (1u << b)) != 0; }

static void read_input(BankhackInput *in)
{
    memset(in, 0, sizeof *in);
    in->button = -1;
    int dx = 0, dy = 0;
    if (key(SDL_SCANCODE_LEFT)  || pad(SDL_CONTROLLER_BUTTON_DPAD_LEFT)  || g_input.gp_left_x < -0.5f) dx = -1;
    if (key(SDL_SCANCODE_RIGHT) || pad(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || g_input.gp_left_x >  0.5f) dx =  1;
    /* 0x8c0aa450/0x8c0aa482: hoch -> +0x284 = +1, runter -> -1 (Zeile 0 unten) */
    if (key(SDL_SCANCODE_UP)    || pad(SDL_CONTROLLER_BUTTON_DPAD_UP)    || g_input.gp_left_y < -0.5f) dy =  1;
    if (key(SDL_SCANCODE_DOWN)  || pad(SDL_CONTROLLER_BUTTON_DPAD_DOWN)  || g_input.gp_left_y >  0.5f) dy = -1;
    int btn = -1;
    if (key(SDL_SCANCODE_1) || pad(SDL_CONTROLLER_BUTTON_A)) btn = 0;
    if (key(SDL_SCANCODE_2) || pad(SDL_CONTROLLER_BUTTON_B)) btn = 1;
    if (key(SDL_SCANCODE_3) || pad(SDL_CONTROLLER_BUTTON_X)) btn = 2;
    if (key(SDL_SCANCODE_4) || pad(SDL_CONTROLLER_BUTTON_Y)) btn = 3;
    /* Flanken: je Druck ein Schritt (G_8c25aec4) */
    if (dx != g_ui.prev_dx) in->dx = dx;
    if (dy != g_ui.prev_dy) in->dy = dy;
    if (btn != g_ui.prev_btn && btn >= 0) { in->button = btn; in->press = 1; }
    g_ui.prev_dx = dx; g_ui.prev_dy = dy; g_ui.prev_btn = btn;
}

static const char *bh_sound_name(int group, int idx)
{
    static const char *bank[7] = { "Puzzles\\Bank\\denied", "Puzzles\\Bank\\granted",
        "Puzzles\\Bank\\drone_loop", "Puzzles\\Bank\\swoosh", "Puzzles\\Bank\\zoom",
        "Puzzles\\Bank\\bankatmos", "Puzzles\\Bank\\Tick" };
    static const char *menu[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical",
                                   "Menu\\InputOK", "Menu\\InputCancel" };
    if (group == 0x34 && idx >= 0 && idx < 7) return bank[idx];
    if (group == 0x26 && idx >= 0 && idx < 4) return menu[idx];
    return NULL;
}

static void bh_sound(int group, int idx, float vol, int cents)
{
    const char *n = bh_sound_name(group, idx);
    if (!n) return;
    int h = pos_audio_emitter_start(n, 0, 0, 0, 0, 0, vol, 0, 0);
    if (h >= 0 && cents) pos_audio_emitter_set_pitch(h, powf(2.0f, (float)cents / 1200.0f));   /* FUN_8c0d6e94 */
}

static int g_loops[2] = { -1, -1 };   /* drone_loop 0,75 / bankatmos 0,2 (FUN_8c0aa138) */

static void bh_loops(int on)
{
    if (on) {
        g_loops[0] = pos_audio_emitter_start(bh_sound_name(0x34, 2), 0, 0, 0, 0, 0, 0.75f, 1, 0);
        g_loops[1] = pos_audio_emitter_start(bh_sound_name(0x34, 5), 0, 0, 0, 0, 0, 0.2f, 1, 0);
        fprintf(stderr, "[bankhack] Klangschleifen %d/%d\n", g_loops[0], g_loops[1]);
    } else {
        for (int i = 0; i < 2; i++)
            if (g_loops[i] >= 0) { pos_audio_emitter_stop(g_loops[i]); g_loops[i] = -1; }
    }
}

int bankhack_ui_open(struct asb_script *s)
{
    if (g_ui.open) return 0;
    const char *a = getenv("HH_BANKHACK_AUTO");
    if (a && a[0] >= '0' && a[0] <= '2' && a[1] == 0) {
        fprintf(stderr, "[bankhack] HH_BANKHACK_AUTO: sofort Ergebnis %c\n", a[0]);
        if (s) asb_push_int(s, a[0] - '0');
        return 1;
    }
    memset(&g_ui, 0, sizeof g_ui);
    g_ui.autoplay = (a && strcmp(a, "play") == 0);
    g_ui.prev_btn = -1;
    bankhack_start();
    bankhack_set_sound_fn(bh_sound);                   /* (992) */
    bh_loops(1);
    player_control_set(0);
    /* (1906) 0x8c0aa162: FUN_8c073eba(0x200, hook, 0) = mode 0x16 without the
     * level tick -- guards, shots and doors rest while he is at the terminal.
     * The port ran the level on behind the picture.  HH_BANKHACK_MODE_OLD=1 = alt. */
    if (!getenv("HH_BANKHACK_MODE_OLD")) g_ui.mode_handle = game_mode_push_hook(0x200);
    g_ui.open = 1;
    g_ui.waiter = s;
    g_ui.slot = -1;
    if (s) {
        asb_push_int(s, 0);
        g_ui.slot = s->stack_top - 1;
        s->sleep_remaining = 1;
        asb_set_script_block_fn(bh_block_fn);
    }
    fprintf(stderr, "[bankhack] Raetsel offen%s\n", g_ui.autoplay ? " (fehlerfreier Spieler)" : "");
    return 1;
}

/* ------------------------------------------------------------------ */
/* (989) 3D wie FUN_8c0aa328: Tunnel, Kaesten, Cursor, eigene Kamera    */
/* ------------------------------------------------------------------ */

/* Je Stufe 0..8 (Hakenprolog, FUN_8c123eb8 von 0x8c13ca8c/caf8/cb64):
 * Kameraauge, Blickziel, Brettposition.
 * (1002) Die vierte Stufentabelle 0x8c13cbd0 (9 Punkte, 108 Bytes nach
 * r15+0x28 kopiert, 0x8c0aa376..80) liest der Haken NIE: seine Stapelzugriffe
 * gehen nur ueber +4 (Zeitgrenzen), 0x94/0x100/0x16c (diese drei) und die
 * Locals ab 0x1d8.  Ein Ueberbleibsel -- die Punkte liegen zwischen Brett und
 * Blickziel ((0,0,-30000), (-200,0,-800), (200,0,1400), ...). Nicht gebaut. */
static const float k_eye[9][3]   = { {0,0,-45000}, {0,0,-1500}, {0,0,500}, {1000,1000,5000},
    {1000,1000,7000}, {1001,0,13033}, {1001,0,15033}, {0,0,23000}, {0,0,31000} };
static const float k_look[9][3]  = { {0,0,-30000}, {0,0,0}, {0,0,2000}, {-1000,-1000,7000},
    {-1000,-1000,9000}, {-1000,0,13000}, {-1000,0,15000}, {0,0,70000}, {0,0,70000} };
static const float k_board[9][3] = { {0,0,-30000}, {75,-25,-750}, {75,-25,1150}, {780,715,5450},
    {780,715,7450}, {550,75,13000}, {550,75,15000}, {0,0,70000}, {0,0,70000} };
/* 0x8c1518c8: Farbe je Wert, 4 = leer */
static const unsigned k_rgb[5] = { 0xff0000, 0x0000ff, 0xffff00, 0x00ff00, 0xffffff };

static HudSpriteGroups g_box, g_tunnel, g_iface, g_bar;
static int g_models = -1;           /* 1 = geladen, 0 = fehlen */
static float g_cam_r[3], g_cam_u[3], g_cam_f[3], g_cam_e[3];

static void norm3(float *v) { float l = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]); if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; } }

/* Linkshaendig wie die DC: Blick +z -> +x liegt rechts. */
static void set_camera(const float eye[3], const float look[3])
{
    for (int k = 0; k < 3; k++) { g_cam_e[k] = eye[k]; g_cam_f[k] = look[k] - eye[k]; }
    norm3(g_cam_f);
    float up[3] = { 0, 1, 0 };
    g_cam_r[0] = up[1]*g_cam_f[2] - up[2]*g_cam_f[1];
    g_cam_r[1] = up[2]*g_cam_f[0] - up[0]*g_cam_f[2];
    g_cam_r[2] = up[0]*g_cam_f[1] - up[1]*g_cam_f[0];
    norm3(g_cam_r);
    g_cam_u[0] = g_cam_f[1]*g_cam_r[2] - g_cam_f[2]*g_cam_r[1];
    g_cam_u[1] = g_cam_f[2]*g_cam_r[0] - g_cam_f[0]*g_cam_r[2];
    g_cam_u[2] = g_cam_f[0]*g_cam_r[1] - g_cam_f[1]*g_cam_r[0];
}

static void vtx(float x, float y, float z)
{
    float d[3] = { x - g_cam_e[0], y - g_cam_e[1], z - g_cam_e[2] };
    glVertex3f(d[0]*g_cam_r[0] + d[1]*g_cam_r[1] + d[2]*g_cam_r[2],
               d[0]*g_cam_u[0] + d[1]*g_cam_u[1] + d[2]*g_cam_u[2],
               -(d[0]*g_cam_f[0] + d[1]*g_cam_f[1] + d[2]*g_cam_f[2]));
}

/* FUN_8c0a981c: Skalierung, (Knoten), Verschiebung; Farbe aus FUN_8c0a97dc
 * (argb != 0 ersetzt die Vertexfarbe). y_to_z = Knoten 0 des Tunnels. */
static void draw_model(const HudSpriteGroups *m, const float pos[3], const float scl[3],
                       unsigned argb, int y_to_z)
{
    for (int gi = 0; gi < m->ngroups; gi++) {
        const HudSpriteGroup *gr = &m->group[gi];
        /* (2041) the colour replaces the VERTEX colour (FUN_8c0a97dc), not the
         * texture: cube3 is the glass with the bright rim; and ADDI surfaces
         * add up -- the boxes and two of the three tunnel layers.  The port
         * had flat opaque boxes in a dark tunnel.  HH_BANKHACK_FLAT=1 = alt. */
        static int flat = -1;
        if (flat < 0) { const char *e = getenv("HH_BANKHACK_FLAT"); flat = (e && e[0] == '1'); }
        int add = !flat && gr->additive;
        glBlendFunc(GL_SRC_ALPHA, add ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        if (add) glDepthMask(GL_FALSE);
        /* the box has every side in both windings; the DC culls one of them
         * and gets two layers of glass, front and back */
        if (add && m == &g_box) glEnable(GL_CULL_FACE);
        if (gr->tex && (!argb || !flat)) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, gr->tex); hud_sprite_bind_filter(gr->filter); }
        else glDisable(GL_TEXTURE_2D);
        glBegin(GL_TRIANGLES);
        for (int i = 0; i < gr->count; i++) {
            const HudSpriteGVert *v = &gr->verts[i];
            if (argb) glColor4ub((argb >> 16) & 0xff, (argb >> 8) & 0xff, argb & 0xff, argb >> 24);
            else      glColor4ub(v->r, v->g, v->b, v->a);
            glTexCoord2f(v->u, v->v);
            float lx = v->x, ly = y_to_z ? v->z : v->y, lz = y_to_z ? v->y : v->z;
            vtx(pos[0] + lx * scl[0], pos[1] + ly * scl[1], pos[2] + lz * scl[2]);
        }
        glEnd();
        if (add) { glDepthMask(GL_TRUE); glDisable(GL_CULL_FACE); }
    }
}

static int draw3d(void)
{
    if (g_models < 0) {
        int a = hud_sprite_load_groups(&g_box, "PUZZLE_BANK_BOX");
        int b = hud_sprite_load_groups(&g_tunnel, "PUZZLE_BANK_TUNNEL");
        hud_sprite_load_groups(&g_iface, "BANK_INTERFACE");
        hud_sprite_load_groups(&g_bar, "PUZZLE_BANK_BAR");
        g_models = (a && b && g_box.ngroups > 0 && g_tunnel.ngroups > 0) ? 1 : 0;
        fprintf(stderr, "[bankhack] 3D-Modelle: Kasten %d Gruppen, Tunnel %d Gruppen%s\n",
                g_box.ngroups, g_tunnel.ngroups, g_models ? "" : " -- 2D-Ersatz");
    }
    if (!g_models || getenv("HH_BANKHACK_2D")) return 0;

    int st = bankhack_stage(), tgt = bankhack_target_stage();
    float f = 0.0f;
    if (st != tgt) { f = bankhack_stage_time() / 1.5f; if (f > 1.0f) f = 1.0f; }   /* 0,6665 = 1/1,5 */
    int a = st < 0 ? 0 : (st > 8 ? 8 : st), b = tgt < 0 ? 0 : (tgt > 8 ? 8 : tgt);
    float eye[3], look[3];
    for (int k = 0; k < 3; k++) {                       /* FUN_8c0a9930 */
        eye[k]  = k_eye[a][k]  + (k_eye[b][k]  - k_eye[a][k])  * f;
        look[k] = k_look[a][k] + (k_look[b][k] - k_look[a][k]) * f;
    }
    set_camera(eye, look);

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    const float zn = 20.0f, focal = 500.0f;             /* Brennweite der Vorgabekamera */
    glFrustum(-320.0f / focal * zn, 320.0f / focal * zn, -240.0f / focal * zn, 240.0f / focal * zn, zn, 200000.0f);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_LIGHTING); glDisable(GL_FOG); glDisable(GL_CULL_FACE);
    glClearColor(0, 0, 0, 1);
    kmyDepthClassic(1);   /* (1632) eigenes glFrustum: alte Tiefenkonvention */
    glDepthMask(GL_TRUE);   /* (1907) before the clear: it leaves a masked depth buffer as it is */
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    /* Tunnel, 0x8c0ab018..0x8c0ab14e: Skalierung (2,5; 2,5; 1), Abschnitte
     * bei z = -20500 (nur Stufe 0), 0, 16500, und ab Stufe 2 33000, 49500. */
    const float ts[3] = { 2.5f, 2.5f, 1.0f };
    float tp[3] = { 0, 0, -20500.0f };
    if (st < 1) draw_model(&g_tunnel, tp, ts, 0, 1);
    tp[2] = 0.0f;     draw_model(&g_tunnel, tp, ts, 0, 1);
    tp[2] = 16500.0f; draw_model(&g_tunnel, tp, ts, 0, 1);
    if (st > 1) { tp[2] = 33000.0f; draw_model(&g_tunnel, tp, ts, 0, 1);
                  tp[2] = 49500.0f; draw_model(&g_tunnel, tp, ts, 0, 1); }

    /* Kaesten, FUN_8c0a9990: Code in den Zeigestufen, Eingabe in den
     * Eingabestufen, je an Brettposition + Feldversatz. */
    int show = (st == tgt) && (st == 1 || st == 3 || st == 5);
    int input = (st == tgt) && (st == 2 || st == 4 || st == 6);
    if (show || input) {
        int w, h;
        bankhack_board(&w, &h);
        const float one[3] = { 1, 1, 1 };
        for (int c = 0; c < w * h; c++) {
            int v = show ? bankhack_code(c) : bankhack_entry(c);
            if (v < 0 || v > 4) v = 4;
            float o[3], p[3];
            bankhack_cell_pos(c, o);
            for (int k = 0; k < 3; k++) p[k] = k_board[a][k] + o[k];
            draw_model(&g_box, p, one, 0xff000000u | k_rgb[v], 0);
        }
        if (input) {                                    /* 0x8c0aae16..0x8c0aaf78 */
            int cx, cy;
            bankhack_cursor(&cx, &cy);
            float o[3], p[3], t = (float)g_ui.frames / 60.0f;
            bankhack_cell_pos(cy * w + cx, o);
            for (int k = 0; k < 3; k++) p[k] = k_board[a][k] + o[k];
            float sc[3] = { 1.4f + 0.2f * sinf(t), 1.4f + 0.2f * cosf(t), 1.4f + 0.2f * sinf(t) };
            glDepthMask(GL_FALSE);
            draw_model(&g_box, p, sc, 0x6fffffffu, 0);
            glDepthMask(GL_TRUE);
        }
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    kmyDepthClassic(0);
    return 1;
}

static const char *sc_row(int n)
{
    const char *t = locale_table_row("STRING_COLLECTION", n);
    return t ? t : "";
}

/* FUN_8c0e9168 zentriert -- auf dem verhaeltnistreuen Raster der Menues
 * (pause_menu_place_text, (589)), nicht mit ui_text_draw_now(), das Ort
 * und Glyphen verschieden skaliert. */
static void centered(const char *font, int x, int y, unsigned argb, const char *text)
{
    if (!text || !*text) return;
    int vw = 640, vh = 480;
    float px, py, sc;
    kmyGetDisplayRegionSize(&vw, &vh);
    pause_menu_place_text(vw, vh, (float)x, (float)y, PM_ALIGN_C, ui_text_measure(font, text), &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, text);
}

/* FUN_8c0c57ec: ein Modell als Bildschirmfigur -- Mitte (320, 240) +
 * Position + (x, -y), Modell-y nach unten (697).  `skip` laesst es weg. */
void hud_model_2d(const HudSpriteGroups *m, float px, float py, unsigned argb, int skip)
{
    if (skip) return;
    hud_model_2d_scaled(m, px, py, 1.0f, argb);
}

/* (1477) dasselbe mit dem Massstab, den FUN_8c0c57ec in fr4 bekommt
 * (Modell-Ecken * Massstab, um den Modellursprung) */
void hud_model_2d_scaled(const HudSpriteGroups *m, float px, float py, float k, unsigned argb)
{
    if (!m || m->ngroups <= 0) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float ox, oy, sc;                     /* dasselbe Raster wie centered() */
    pause_menu_place_text(vw, vh, 0.0f, 0.0f, PM_ALIGN_L, 0.0f, &ox, &oy, &sc);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glEnable(GL_BLEND);
    for (int gi = 0; gi < m->ngroups; gi++) {
        const HudSpriteGroup *gr = &m->group[gi];
        glBlendFunc(GL_SRC_ALPHA, gr->additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
        if (gr->tex) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, gr->tex); hud_sprite_bind_filter(gr->filter); }
        else glDisable(GL_TEXTURE_2D);
        glBegin(GL_TRIANGLES);
        for (int i = 0; i < gr->count; i++) {
            const HudSpriteGVert *v = &gr->verts[i];
            glColor4ub((unsigned char)(v->r * ((argb >> 16) & 0xff) / 255),
                       (unsigned char)(v->g * ((argb >> 8) & 0xff) / 255),
                       (unsigned char)(v->b * (argb & 0xff) / 255),
                       (unsigned char)(v->a * (argb >> 24) / 255));
            glTexCoord2f(v->u, v->v);
            glVertex2f(ox + (320.0f + px + k * v->x) * sc, oy + (240.0f + py - k * v->y) * sc);
        }
        glEnd();
    }
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_TEXTURE_2D);
    glColor4f(1, 1, 1, 1);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* Port-Ersatz-Zeichnung, 640x480-Raum. */
static void fill(float x0, float y0, float x1, float y1, float r, float g, float b, float a)
{
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx = (float)vw / 640.0f, sy = (float)vh / 480.0f;
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
        glVertex2f(x0 * sx, y0 * sy); glVertex2f(x1 * sx, y0 * sy);
        glVertex2f(x1 * sx, y1 * sy); glVertex2f(x0 * sx, y1 * sy);
    glEnd();
}

static void draw(void)
{
    /* Dreamcast-Tastenfarben: A rot, B blau, X gelb, Y gruen */
    static const float col[4][3] = { { 0.9f, 0.2f, 0.2f }, { 0.2f, 0.4f, 0.95f },
                                     { 0.95f, 0.85f, 0.2f }, { 0.2f, 0.8f, 0.3f } };
    static const char *lab[4] = { "A", "B", "X", "Y" };
    int st = bankhack_stage(), tgt = bankhack_target_stage();
    int show = (st == tgt) && (st == 1 || st == 3 || st == 5);
    int input = (st == tgt) && (st == 2 || st == 4 || st == 6);
    int w, h, cx, cy;
    bankhack_board(&w, &h);
    bankhack_cursor(&cx, &cy);

    int is3d = draw3d();
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (!is3d) fill(0, 0, 640, 480, 0.0f, 0.03f, 0.08f, 0.85f);
    const float cell = 80.0f, gap = 12.0f;
    float bw = w * cell + (w - 1) * gap, bh = h * cell + (h - 1) * gap;
    float x0 = 320.0f - bw * 0.5f, y0 = 250.0f - bh * 0.5f;
    if (!is3d && (show || input)) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int c = y * w + x;
                int v = show ? bankhack_code(c) : bankhack_entry(c);
                float px = x0 + x * (cell + gap), py = y0 + (h - 1 - y) * (cell + gap);
                if (input && x == cx && y == cy)
                    fill(px - 5, py - 5, px + cell + 5, py + cell + 5, 1, 1, 1, 0.9f);
                if (v >= 0 && v <= 3) fill(px, py, px + cell, py + cell, col[v][0], col[v][1], col[v][2], 1.0f);
                else                  fill(px, py, px + cell, py + cell, 0.25f, 0.25f, 0.3f, 1.0f);
            }
    }
    glColor4f(1, 1, 1, 1);
    glEnable(GL_TEXTURE_2D);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    if (!is3d && (show || input))
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int v = show ? bankhack_code(y * w + x) : bankhack_entry(y * w + x);
                if (v >= 0 && v <= 3)
                    ui_text_draw_now("Font_Options_Big", (int)(x0 + x * (cell + gap) + cell * 0.4f),
                                     (int)(y0 + (h - 1 - y) * (cell + gap) + cell * 0.3f), 0xffffffffu, lab[v]);
            }

    /* HUD, 0x8c0ab16c..0x8c0ab648.  Texte: String_Collection-Zeilen
     * (Zeiger 0x8c2e2f0c + 4 * Zeile), FUN_8c0e9168 zentriert. */
    float el = bankhack_stage_time();
    if (show || input) {
        float L = input ? bankhack_limit() : 15.0f;
        hud_model_2d(&g_iface, 0.0f, 0.0f, 0xffffffffu, !input);     /* bank_interface (0, 0) */
        float fr = L > 0.0f ? floorf(el / L * 20.0f) : 0.0f;
        for (int i = 0; i < 20; i++)                                   /* puzzle_bank_bar */
            hud_model_2d(&g_bar, -200.0f + 21.0f * (float)i, -150.0f,
                         (float)i > fr ? 0x7fffffffu : 0xffffffffu, 0);
        char line[96];
        snprintf(line, sizeof line, "%s %i", sc_row(168), input ? (st >> 1) : ((st + 1) >> 1));
        centered("Font_Options_Small", 400, 35, 0xff7f7f7fu, line);
        centered("Font_Options_Big", 320, 55, 0xffffffffu, sc_row(input ? 164 : 167));
        if (input) {
            centered("Font_EstileSmall", 121, 430, 0xffffffffu, sc_row(165));
            centered("Font_EstileSmall", 455, 430, 0xffffffffu, sc_row(166));
        }
    }
    if (st != tgt && st > tgt) centered("Font_Options_Big", 320, 240, 0xffffffffu, sc_row(162));
    if (tgt == 7)              centered("Font_Options_Big", 320, 240, 0xffffffffu, sc_row(163));
}

static void bh_overlay(void)
{
    if (!g_ui.open) return;
    g_ui.frames++;
    BankhackInput in;
    if (g_ui.autoplay) bankhack_perfect_input(&in);
    else read_input(&in);
    int r = bankhack_tick(kmyGetDeltaTime(), &in);
    const char *cue = bankhack_take_cue();
    if (cue) {                                   /* FUN_8c02e400(3) + 43c(3, 0) */
        char path[640] = "";
        pos_audio_stop_2d(0);
        pos_audio_2d_set_gain(1.0f);             /* (1117) FUN_8c02e488(3, 1.0), 0x8c0aaa68 */
        if (acm_find_stream_path(cue, path, sizeof path)) pos_audio_play_2d(path);
        fprintf(stderr, "[bankhack] Ansage '%s'%s\n", cue, path[0] ? "" : " (nicht gefunden)");
    }
    if (r >= 0) { bh_finish(r, g_ui.autoplay ? "fehlerfreier Spieler" : "gespielt"); return; }
    draw();
}

void bankhack_ui_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(bh_overlay);
}

/* (1881) the script is about to be freed */
void bankhack_ui_forget_script(const struct asb_script *s) { if (g_ui.waiter == s) g_ui.waiter = NULL; }

int bankhack_ui_is_open(void) { return g_ui.open; }   /* (1904) FUN_8c073eba(0x200, ..): no level tick */

/* (1897) the level goes away under the open terminal */
void bankhack_ui_level_reset(void) { bh_finish(0, "Levelwechsel"); }
