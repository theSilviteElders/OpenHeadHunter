/* interaction_ui.c -- siehe interaction_ui.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "interaction_ui.h"
#include "interaction_mode.h"
#include "hud_sprite.h"
#include "ui_text.h"
#include "config.h"
#include "kamui2.h"
#include "punch_grid.h"
#include "asb_level.h"
#include "locale.h"
#include "pause_menu.h"
#include <ctype.h>
#include <strings.h>
#include <GL/gl.h>
#include "hud_space.h"

#define DC_SCREEN_W 640.0f
#define DC_SCREEN_H 480.0f

/* Die Sprachendungen aus dem Archivbestand. Index = g_config.language,
 * dieselbe Reihenfolge, die API[332] meldet. */
static const char *LANG_SUFFIX[5] = { "", "_GERMAN", "_FRENCH", "_SPANISH", "_ITALIAN" };

static const char *lang_suffix(void)
{
    int l = g_config.language;
    if (l < 0 || l > 4) l = 0;
    return LANG_SUFFIX[l];
}

/* Ein Satz pro Modalart. Die Stanze hat 21 Teile (5 + 16 Loecher). */
#define IUI_MAX_PARTS 24

typedef struct {
    HudSprite sp[IUI_MAX_PARTS];
    char      want[IUI_MAX_PARTS][64];   /* Basisname, "" = leer            */
    int       localized[IUI_MAX_PARTS];  /* Sprachendung anhaengen?         */
    int       count;
    int       tried;
} IuiSet;

static IuiSet g_set[6];      /* indiziert mit IMODAL_*                      */
static int    g_installed = 0;
static int    g_drawn = 0;

static void set_add(IuiSet *s, const char *name, int localized)
{
    if (s->count >= IUI_MAX_PARTS) return;
    snprintf(s->want[s->count], sizeof(s->want[0]), "%s", name);
    s->localized[s->count] = localized;
    s->count++;
}

/* Die vier Bestueckungen, aus dem Archivbestand von S27_HQ_2/S27_HQ_3.
 * Reihenfolge = Zeichenreihenfolge, Rueckwand zuerst. */
static void set_define(int kind)
{
    IuiSet *s = &g_set[kind];
    if (s->count) return;
    switch (kind) {
    case IMODAL_CONFIRM:
        set_add(s, "SELECT_BACK",           0);
        set_add(s, "SELECT_YES_HILIGHT",    1);
        set_add(s, "SELECT_YES_NOHILIGHT",  1);
        set_add(s, "SELECT_NO_HILIGHT",     1);
        set_add(s, "SELECT_NO_NOHILIGHT",   1);
        break;
    case IMODAL_KEYPAD:
        set_add(s, "TENDIGIT_BACK",   0);
        set_add(s, "TENDIGIT_KEY",    0);
        set_add(s, "TENDIGIT_SELECT", 0);
        break;
    case IMODAL_ELEVATOR:
        /* `FUN_8c07f470`s eigene Reihenfolge: Rueckwand, Marke, dann die
         * vier Tasten (`elevator_key_%d`, 1..4). Der Satz haelt immer
         * vier; gezeichnet werden nur so viele, wie API[472]s drittes
         * Argument sagt -- (741). */
        set_add(s, "ELEVATOR_BACK",   0);
        set_add(s, "ELEVATOR_SELECT", 0);
        set_add(s, "ELEVATOR_KEY_1",  0);
        set_add(s, "ELEVATOR_KEY_2",  0);
        set_add(s, "ELEVATOR_KEY_3",  0);
        set_add(s, "ELEVATOR_KEY_4",  0);
        break;
    case IMODAL_SPECIAL:
        /* (848) Der Sondermodus IST das Stanzraetsel (FUN_8c07fe70 setzt
         * 0x8c24613c = 2). Satz und Reihenfolge aus FUN_8c07fabc:
         * 0x8c243d7c back, d80 empty, dd8 select, d84 start_hilight,
         * d88 start_nohilight (beide sprachabhaengig), d8c.. full01..16
         * ("punch_full0%d" fuer 1..9, "punch_full%d" fuer 10..16). */
        set_add(s, "PUNCH_BACK",            0);
        set_add(s, "PUNCH_EMPTY",           0);
        set_add(s, "PUNCH_SELECT",          0);
        set_add(s, "PUNCH_START_HILIGHT",   1);
        set_add(s, "PUNCH_START_NOHILIGHT", 1);
        for (int i = 1; i <= 16; i++) {
            char nm[32];
            snprintf(nm, sizeof(nm), "PUNCH_FULL%02d", i);
            set_add(s, nm, 0);
        }
        break;
    default: break;
    }
}

static void set_load(int kind)
{
    IuiSet *s = &g_set[kind];
    set_define(kind);
    if (s->tried || !s->count) return;
    s->tried = 1;

    char line[512]; int n = 0;
    for (int i = 0; i < s->count; i++) {
        char name[96];
        snprintf(name, sizeof(name), "%s%s", s->want[i],
                 s->localized[i] ? lang_suffix() : "");
        int ok = hud_sprite_load(&s->sp[i], name);
        /* Faellt eine Sprachfassung aus, nimmt die DC die englische -- die
         * Dateien ohne Endung liegen immer im Archiv. */
        if (!ok && s->localized[i] && lang_suffix()[0])
            ok = hud_sprite_load(&s->sp[i], s->want[i]);
        n += snprintf(line + n, sizeof(line) - (size_t)n, " %s=%s(%d)",
                      name, ok ? "ok" : "FEHLT", s->sp[i].count);
        if (n >= (int)sizeof(line) - 40) break;
    }
    fprintf(stderr, "[iui] Satz %d geladen:%s\n", kind, line);
}

void interaction_ui_build(int kind)
{
    if (kind <= 0 || kind > IMODAL_SPECIAL) return;
    set_load(kind);
}

/* ------------------------------------------------------------------ */
/* Zeichnen                                                            */
/* ------------------------------------------------------------------ */

/* Bildschirmplatz der Teile, in DC-Koordinaten, Ursprung Mitte. GESETZT,
 * nicht aus dem ROM gelesen: die DC uebergibt sie als Gleitkommaargumente an
 * FUN_8c09934a, und die stehen in den Aufrufern. */
#define IUI_BACK_Y     0.0f
#define IUI_YES_X    (-70.0f)
#define IUI_NO_X       70.0f
#define IUI_OPT_Y      40.0f
#define IUI_TEXT_Y   (-40.0f)
/* (740) Zeilenabstand der vier Aufzugstasten -- Portentscheidung. */
/* (741) Aus dem ROM, nicht gesetzt: `FUN_8c07f688` legt die Marke bei
 * `(etage - 1) * 0x1e`. Der Abstand der Tasten ist damit 30. */
#define IUI_ELEV_STEP  30.0f
/* `scale` bei hud_sprite_draw() ist ein FAKTOR auf Modelleinheiten, keine
 * Pixelbreite -- use_prompt.c faehrt mit 1.2f. Und die Interface-Modelle
 * tragen ihre Groesse bereits in DC-Bildschirmeinheiten: SELECT_BACK misst
 * 285.5 x 98.0 halbe Ausdehnung, also 571 x 196 auf einem 640er Schirm.
 * Darum 1.0 -- alles andere schiebt die Platte aus dem Bild. */
#define IUI_PLATE_W     1.0f
#define IUI_OPT_W       1.0f

/* `mx`/`my` sind ein Versatz in MODELLeinheiten, nicht in DC-Pixeln. Der
 * Unterschied ist hier keine Feinheit: die Lage geht ueber `scale` in die
 * Vertices ein, waehrend `dcx` ueber `rx` in die Bildschirmmitte geht -- und
 * `rx` und `ry` sind auf einem nicht-4:3-Fenster verschieden. Wer einen
 * Zeiger in DC-Einheiten auf ein Gitter setzt, das in Modelleinheiten
 * gezeichnet wird, trifft es nur bei 640x480. */
static float s_hox, s_hoy;   /* (1174) */
static void draw_sprite_off(const HudSprite *sp, float dcx, float dcy,
                            float mx, float my, float w,
                            float rx, float ry, unsigned int argb)
{
    if (!sp->ok || sp->count <= 0) return;
    float s = w * ry;
    float px = s_hox + (dcx + DC_SCREEN_W * 0.5f) * rx + mx * s;
    float py = s_hoy + (dcy + DC_SCREEN_H * 0.5f) * ry - my * s;
    if (hud_sprite_draw(sp, px, py, s, argb)) g_drawn++;
}

static void draw_sprite(const HudSprite *sp, float dcx, float dcy, float w,
                        float rx, float ry, unsigned int argb)
{
    draw_sprite_off(sp, dcx, dcy, 0.0f, 0.0f, w, rx, ry, argb);
}

/* Die Mittelpunkte der zehn Tasten, in Modelleinheiten von TENDIGIT_KEYs
 * eigenem Ursprung aus. Ausgemessen an der gezeichneten Tastatur, nicht aus
 * dem ROM -- die DC braucht sie nicht, weil dort jede Taste ein eigenes
 * Widget mit eigenen Koordinaten ist. Reihenfolge: Taste 0 zuerst. */
static const float KEY_MX[10] = {   0.0f, -30.0f, 0.0f, 30.0f,
                                  -30.0f,   0.0f, 30.0f,
                                  -30.0f,   0.0f, 30.0f };
static const float KEY_MY[10] = { -47.0f,  45.0f, 45.0f, 45.0f,
                                   15.0f,  15.0f, 15.0f,
                                  -14.0f, -14.0f, -14.0f };

static void interaction_selftest(void);

/* Text wie licence_test.c's text(): die Estile-Schriften haben keine
 * Kleinbuchstaben (siehe font_case_folding), also gross. */
static void iui_text(const char *font, int x, int y, int align,
                     unsigned int argb, const char *s)
{
    if (!s || !s[0]) return;
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    char up[160];
    size_t k = 0;
    int fold = strncasecmp(font, "Font_Estile", 11) == 0;
    for (const char *c = s; *c && k + 1 < sizeof(up); c++)
        up[k++] = fold ? (char)toupper((unsigned char)*c) : *c;
    up[k] = 0;
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, up);
    pause_menu_place_text(vw, vh, (float)x, (float)y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, up);
}

/* FUN_8c07ff4c: der Zeichner des Stanzraetsels. Alle Teile stehen auf
 * (0, 0) -- die Modelle tragen ihre Lage selbst --, nur die Marke wird
 * auf (28x, 28y) geschoben. Steht der Zeiger auf START (3, 4), wird statt
 * START_NOHILIGHT + Marke nur START_HILIGHT gezeichnet. Die z-Werte der
 * DC (1,1 / 1,07 / 1,05 / 1,0) ordnen nur die Tiefe; hier ersetzt sie die
 * Zeichenreihenfolge. Danach zwei Zeilen: die Meldung in der Schrift aus
 * API[477]s erstem Argument links bei (63, 173), weiss, und die Ortszeile
 * (0x8c24766c) rechtsbuendig bei (574, 394) in Font_EstileSmall,
 * 0xff3f8bc9. */
static void draw_punch(const IuiSet *s, float rx, float ry)
{
    const unsigned int W = 0xFFFFFFFFu;
    /* hud_sprite_load zentriert jedes Modell auf seine Huelle; die DC
     * zeichnet alle Teile bei (0, 0) und laesst die Modelle ihre Lage
     * selbst tragen -- also den abgezogenen Mittelpunkt zurueckgeben. */
#define PUNCH_PART(i, mx, my) \
    draw_sprite_off(&s->sp[i], 0.0f, 0.0f, s->sp[i].ox + (mx), \
                    s->sp[i].oy + (my), 1.0f, rx, ry, W)
    PUNCH_PART(0, 0.0f, 0.0f);
    PUNCH_PART(1, 0.0f, 0.0f);
    for (int i = 0; i < 16; i++)
        if (punch_grid_bit(i)) PUNCH_PART(5 + i, 0.0f, 0.0f);
    int cx = 0, cy = 0;
    imode_punch_cursor(&cx, &cy);
    if (cx == 3 && cy == 4) {
        PUNCH_PART(3, 0.0f, 0.0f);
    } else {
        PUNCH_PART(4, 0.0f, 0.0f);
        /* DC-Bildschirm-y zeigt nach UNTEN, die Modellachse nach oben --
         * daher das Minus. */
        PUNCH_PART(2, 28.0f * (float)cx, -28.0f * (float)cy);
    }
#undef PUNCH_PART
    const char *font = imode_special_font();
    const char *key  = imode_special_text();
    if (key && key[0])
        iui_text(font && font[0] ? font : "Font_Estile", 63, 173, PM_ALIGN_L,
                 W, locale_get(key));
    iui_text("Font_EstileSmall", 574, 394, PM_ALIGN_R, 0xff3f8bc9u,
             ui_text_subtitle());
}

static void interaction_overlay(void)
{
    g_drawn = 0;

    /* (859) API[429]: FUN_8c073bf6s fuenf Zeilen, mittig bei x = 320 in
     * Font_EstileSmall (Literal 0x8c138838), die erste blau. */
    {
        const char *cap = asb_placeholder_caption();
        if (cap) {
            iui_text("Font_EstileSmall", 320, 110, PM_ALIGN_C, 0xff3f8bc9u, "*UNFINISHED CUTSCENE*");
            iui_text("Font_EstileSmall", 320, 170, PM_ALIGN_C, 0xffffffffu, cap);
            iui_text("Font_EstileSmall", 320, 240, PM_ALIGN_C, 0xffffffffu, "PUSH CANCEL TO ABORT");
            iui_text("Font_EstileSmall", 320, 260, PM_ALIGN_C, 0xffffffffu, "OR");
            iui_text("Font_EstileSmall", 320, 280, PM_ALIGN_C, 0xffffffffu, "WAIT!!!");
        }
    }
    int kind = interaction_mode_active();
    if (!kind) { interaction_selftest(); return; }
    set_load(kind);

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
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const IuiSet *s = &g_set[kind];
    const unsigned int W = 0xFFFFFFFFu;

    if (kind == IMODAL_CONFIRM) {
        int yes = imode_answer() ? 1 : 0;
        draw_sprite(&s->sp[0], 0.0f, IUI_BACK_Y, IUI_PLATE_W, rx, ry, W);
        /* FUN_8c030b78s Regel: genau eine der beiden Fassungen je Seite --
         * die andere ist unsichtbar, nicht abgedunkelt. */
        draw_sprite(&s->sp[yes ? 1 : 2], IUI_YES_X, IUI_OPT_Y, IUI_OPT_W, rx, ry, W);
        draw_sprite(&s->sp[yes ? 4 : 3], IUI_NO_X,  IUI_OPT_Y, IUI_OPT_W, rx, ry, W);

        const char *msg = imode_message();
        if (msg && msg[0])
        {   /* (1788) FUN_8c0808e8 draws it in the script's own font (Font_Estile),
             * from (49, 263) to the right. The panel's place is still a stand-in,
             * so the line stays centred on it -- by its real width. */
            const char *font = imode_special_text();   /* g_m.prompt: str_a, the font */
            if (!font || !font[0]) font = "Font_Estile";
            ui_text_draw_now(font,
                             (int)(DC_SCREEN_W * 0.5f - ui_text_measure(font, msg) * 0.5f),
                             (int)(DC_SCREEN_H * 0.5f + IUI_TEXT_Y), W, msg);
        }
    } else if (kind == IMODAL_ELEVATOR) {
        /* Rueckwand, n Tasten untereinander, die Marke auf der gewaehlten.
         * Die Bildschirmkoordinaten sind wie bei den anderen Modalen
         * GESETZT (siehe den Kopf dieser Datei) -- der Abstand 30 und die
         * Formel `(etage-1) * 30` aber nicht: die stehen in
         * `FUN_8c07f688`. */
        draw_sprite(&s->sp[0], 0.0f, IUI_BACK_Y, IUI_PLATE_W, rx, ry, W);
        int n = imode_elevator_floors();
        int f = imode_elevator_floor(); if (f < 1 || f > n) f = 1;
        /* Die Tastenmodelle tragen ihre Lage NICHT selbst -- mit gleichem
         * Versatz gezeichnet liegen alle vier uebereinander (nachgesehen,
         * nicht angenommen). Auf der DC haben sie eigene Positionen, sonst
         * waere die Schrittweite 30 der Marke sinnlos; dieser Port stellt
         * sie mit derselben Schrittweite selbst her. Der Versatz von
         * `draw_sprite_off` zeigt nach OBEN, also steht Etage 1 unten --
         * wie an einem Aufzug. */
        for (int k = 1; k <= n; k++)
            draw_sprite_off(&s->sp[1 + k], 0.0f, IUI_OPT_Y, 0.0f,
                            (float)(k - 1) * IUI_ELEV_STEP, IUI_OPT_W,
                            rx, ry, W);
        draw_sprite_off(&s->sp[1], 0.0f, IUI_OPT_Y, 0.0f,
                        (float)(f - 1) * IUI_ELEV_STEP, IUI_OPT_W, rx, ry, W);
        const char *q = imode_message();
        if (q && q[0])
            ui_text_draw_now("font_big",
                             (int)(DC_SCREEN_W * 0.5f) - (int)(strlen(q) * 4),
                             (int)(DC_SCREEN_H * 0.5f) - 110, W, q);
    } else if (kind == IMODAL_SPECIAL) {
        draw_punch(s, rx, ry);
    } else if (kind == IMODAL_KEYPAD) {
        draw_sprite(&s->sp[0], 0.0f, IUI_BACK_Y, IUI_PLATE_W, rx, ry, W);
        draw_sprite(&s->sp[1], 0.0f, IUI_OPT_Y,  IUI_PLATE_W, rx, ry, W);
        /* TENDIGIT_SELECT ist die Marke auf der aktuellen TASTE -- nicht
         * auf der eingetippten Stelle. Der Unterschied fiel erst am Bild
         * auf: die erste Fassung setzte sie neben das Gitter. */
        int k = imode_keypad_key(); if (k < 0 || k > 9) k = 0;
        draw_sprite_off(&s->sp[2], 0.0f, IUI_OPT_Y, KEY_MX[k], KEY_MY[k],
                        IUI_OPT_W, rx, ry, W);

        ui_text_draw_now("font_big",
                         (int)(DC_SCREEN_W * 0.5f) - 60,
                         (int)(DC_SCREEN_H * 0.5f + IUI_TEXT_Y), W, "ENTER CODE:");
        const char *d = imode_display();
        if (d && d[0])
            ui_text_draw_now("font_big",
                             (int)(DC_SCREEN_W * 0.5f) - 20,
                             (int)(DC_SCREEN_H * 0.5f) - 70, W, d);
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    /* Nach dem Zeichnen, damit die gemeldete Zahl die dieses Bildes ist. */
    interaction_selftest();
}

void interaction_ui_init(void)
{
    if (g_installed) return;
    kmyAddOverlayHook(interaction_overlay);
    g_installed = 1;
}

void interaction_ui_shutdown(void)
{
    for (int k = 0; k < 5; k++) {
        for (int i = 0; i < g_set[k].count; i++) hud_sprite_free(&g_set[k].sp[i]);
        g_set[k].tried = 0;
    }
}

int interaction_ui_drawn(void) { return g_drawn; }

void interaction_ui_dump(const char *why)
{
    int kind = interaction_mode_active();
    fprintf(stderr, "[iui] %s -- Art=%d gezeichnete Teile=%d Sprache=%d%s\n",
            why ? why : "", kind, g_drawn, g_config.language, lang_suffix());
    for (int k = 1; k <= IMODAL_SPECIAL; k++) {
        if (!g_set[k].tried) continue;
        for (int i = 0; i < g_set[k].count; i++) {
            const HudSprite *sp = &g_set[k].sp[i];
            float x0 = 0, x1 = 0, y0 = 0, y1 = 0;
            if (sp->ok && sp->count > 0) {
                x0 = x1 = sp->verts[0].x; y0 = y1 = sp->verts[0].y;
                for (int v = 1; v < sp->count; v++) {
                    if (sp->verts[v].x < x0) x0 = sp->verts[v].x;
                    if (sp->verts[v].x > x1) x1 = sp->verts[v].x;
                    if (sp->verts[v].y < y0) y0 = sp->verts[v].y;
                    if (sp->verts[v].y > y1) y1 = sp->verts[v].y;
                }
            }
            fprintf(stderr, "[iui]   Satz %d Teil %d '%s' geladen=%d Dreiecke=%d "
                            "x[%.1f..%.1f] y[%.1f..%.1f] Mitte (%.1f, %.1f)\n",
                    k, i, g_set[k].want[i], sp->ok, sp->count, x0, x1, y0, y1,
                    sp->ox, sp->oy);
        }
    }
}

/* HH_IUI_TEST=<Bild>: die Modale von aussen aufziehen und Bild fuer Bild
 * ausgeben, WIE VIELE Teile wirklich durch hud_sprite_draw gegangen sind.
 * Das ist der Unterschied zwischen "verdrahtet" und "sichtbar" -- ein Satz,
 * dessen Dateien fehlen, meldet hier 0, egal wie richtig der Zustand ist. */
static void interaction_selftest(void)
{
    static int off = 0; static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_IUI_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }
    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    {   /* (1772) HH_IUI_HOLD=j|a|t: nur Ja/Nein, Aufzug (3 Etagen) oder
         * Tastenfeld (1984) aufziehen und offen lassen, fuer HH_IMODE_KEYS */
        const char *h = getenv("HH_IUI_HOLD");
        if (h && h[0]) {
            int k = h[0] == 'a' ? IMODAL_ELEVATOR : h[0] == 't' ? IMODAL_KEYPAD : IMODAL_CONFIRM;
            interaction_ui_build(k);
            if (k == IMODAL_ELEVATOR)    imode_elevator_begin(NULL, "Font_Estile", "Go to which floor?", 3, 2);
            else if (k == IMODAL_KEYPAD) imode_keypad_begin(NULL, 1, 9, 8, 4);
            else                         imode_confirm_begin(NULL, "SPIEL BEENDEN?", "Interface_selection_");
            off = 1;
            return;
        }
    }
    if (f > want + 20) {
        if (!off) { interaction_mode_reset(); off = 1; }
        return;
    }

    /* Der Ablauf treibt den Zustand selbst, damit die Zahl unten wirklich
     * nur die Zeichenschicht misst und nicht davon abhaengt, ob gerade ein
     * Skript einen Modalzustand offen hat. */
    if (f == want) {
        fprintf(stderr, "[iui-test] Bild %ld: Saetze laden, dann Bestaetigung auf\n", f);
        interaction_ui_build(IMODAL_CONFIRM);
        interaction_ui_build(IMODAL_KEYPAD);
        interaction_ui_dump("nach dem Laden");
        imode_confirm_begin(NULL, "SPIEL BEENDEN?", "Interface_selection_");
    }
    if (f == want + 4) {
        fprintf(stderr, "[iui-test] Bild %ld: Antwort auf 0 umlegen\n", f);
        imode_force_answer(0);
    }
    if (f == want + 8) {
        fprintf(stderr, "[iui-test] Bild %ld: Bestaetigung zu, Tastenfeld auf\n", f);
        interaction_mode_reset();
        imode_keypad_begin(NULL, 1, 9, 8, 4);
    }

    fprintf(stderr, "[iui-test] Bild %ld: Art=%d gezeichnet=%d Antwort=%d "
                    "Stelle=%d Anzeige=\"%s\"\n",
            f, interaction_mode_active(), g_drawn, imode_answer(),
            imode_keypad_position(), imode_display());
    if (interaction_mode_active() == IMODAL_KEYPAD)
        fprintf(stderr, "[iui-test]   Tastenzeiger=%d\n", imode_keypad_key());

    /* HH_IUI_SHOT=<Pfad>: ein Bild je Zustand wegschreiben. Die Ueberlagerungs-
     * haken laufen laut kamui2.h unmittelbar VOR der Aufnahme, also ist das,
     * was hier landet, genau das, was der Spieler saehe. */
    const char *shot = getenv("HH_IUI_SHOT");
    if (shot && shot[0] && (f == want + 2 || f == want + 6 || f == want + 10 || f == want + 16)) {
        char path[512];
        snprintf(path, sizeof(path), "%s_%ld.ppm", shot, f - want);
        kmySaveScreenshot(path);
        fprintf(stderr, "[iui-test] Bild %ld: Aufnahme -> %s\n", f, path);
    }
}
