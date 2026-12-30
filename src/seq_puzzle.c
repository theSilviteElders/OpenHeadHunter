/* Step-sequence / code-entry puzzle -- see seq_puzzle.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "video_mode.h"
#include "seq_puzzle.h"
#include "asb_level.h"
#include "game_mode.h"
#include "agd_loader.h"
#include "object.h"
#include "hud_radar.h"

typedef struct {
    unsigned char state;        /* +0x00 */
    unsigned char armed;        /* +0x01 */
    unsigned char count;        /* +0x02 */
    signed   char pos;          /* +0x03 */
    int  score;                 /* +0x04 */
    int  guess;                 /* +0x08 */
    unsigned char  field_c  [SEQ_MAX_STEPS];   /* +0x0c */
    unsigned short value_a  [SEQ_MAX_STEPS];   /* +0x10 */
    unsigned short value_b  [SEQ_MAX_STEPS];   /* +0x14 */
    unsigned short expected [SEQ_MAX_STEPS];   /* +0x18 */
    int            duration [SEQ_MAX_STEPS];   /* +0x1c */
} SeqPuzzle;

static SeqPuzzle g_seq;

/* (1337) +0x24 vec3 -- the current step's target, written by FUN_8c031df8:
 *     obj = FUN_8c0567f8(*(short *)(rec+0x14 + pos * 2));   (DYNO id -> object)
 *     FUN_8c09aeb2(obj + 8, rec + 0x24);                    (its translation)
 * Every caller (FUN_8c030914 start, FUN_8c030994 advance while steps are
 * left, FUN_8c030ca0 restore) follows it with FUN_8c0b1424 (radar contacts
 * cleared) and FUN_8c0b12e8(+0x24 x, +0x2c z, 0xffffff00, &DAT_8c13374c, 1):
 * one yellow contact at the target.  FUN_8c030af6 hands +0x24 to the MAP
 * tab's open (FUN_8c08ad90 slot 1).  HH_SEQ_TARGET=0 = neither. */
static float g_target[3];
static int   g_target_ok;

static int target_on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SEQ_TARGET"); v = !(e && e[0] == '0'); }
    return v;
}

static void target_update(void)
{
    if (!target_on()) return;
    int i = g_seq.pos;
    if (i < 0 || i >= SEQ_MAX_STEPS) return;
    int id = (int)(short)g_seq.value_b[i];
    int h = agd_dyno_object_from_id(id);
    ObjectManager *mgr = objman_get_global();
    GameObject *o = (h >= 0 && mgr && h < mgr->count) ? mgr->slots[h] : NULL;
    /* The DC reads 0 + 8 when the id is not registered (FUN_8c0567f8 returns
     * 0); the port keeps the last target instead and says so. */
    if (o) {
        g_target[0] = o->pos[0]; g_target[1] = o->pos[1]; g_target[2] = o->pos[2];
        g_target_ok = 1;
    }
    hud_radar_blips_reset();                                             /* FUN_8c0b1424 */
    if (g_target_ok)
        hud_radar_blip_add_point(g_target[0], g_target[2], (int)0xffffff00, 1);   /* FUN_8c0b12e8 */
    fprintf(stderr, "[seq] Ziel Schritt %d: DYNO %d -> Platz %d '%s'%s (%.0f, %.0f, %.0f)\n",
            i, id, h, o ? o->name : "", o ? "" : " FEHLT", g_target[0], g_target[1], g_target[2]);
}

int seq_puzzle_target(float out[3])                     /* FUN_8c030af6 */
{
    if (!g_target_ok || !target_on()) return 0;
    out[0] = g_target[0]; out[1] = g_target[1]; out[2] = g_target[2];
    return 1;
}

/* DAT_8c147b38, read out of the image: 1.0f. Kept as a factor because the
 * ROM keeps it as one -- a later build or a difficulty path could differ,
 * and folding it away would hide that the multiply exists. */
static const float k_score_factor = 1.0f;

void seq_puzzle_reset_all(void)
{
    memset(&g_seq, 0, sizeof(g_seq));
    g_seq.pos = -1;
    g_target_ok = 0;
}

/* HH_SEQ_PARK_TEST=1 -- the park/restore round trip, checked at construction
 * time (the one moment the record is provably fresh, so the probe cannot
 * disturb a run in progress; it puts the record back afterwards).
 *
 * It has to raise condition flag (0xbc, 0) itself, because both halves are
 * gated on it and no script has armed the bomb clock this early -- that gate
 * is exactly why a plain level run shows the create line and no other. */
static void seq_puzzle_park_selftest(void)
{
    const char *env = getenv("HH_SEQ_PARK_TEST");
    if (!env || !*env || env[0] == '0') return;

    SeqPuzzle saved = g_seq;
    int  flag_was = asb_cond_flag_query(0xbc, 0);
    asb_cond_flag_write(0xbc, 0, 1);

    g_seq.score = 0x1234;      /* 4660 -- high byte 0x12, low byte 0x34 */
    g_seq.pos   = 3;
    g_seq.state = 3;
    seq_puzzle_park();
    int f4 = asb_numbered_flag_query(4), f5 = asb_numbered_flag_query(5),
        f6 = asb_numbered_flag_query(6);
    int state_after_park = g_seq.state;

    g_seq.score = 0; g_seq.pos = 0; g_seq.armed = 0; g_seq.state = 0;
    seq_puzzle_restore();

    fprintf(stderr, "[seq-test] parken: Summe 4660 -> (%d, %d) = %d, Position 3 -> %d, "
                    "Zustand %d\n", f4, f5, (f4 << 8) + f5, f6, state_after_park);
    fprintf(stderr, "[seq-test] zurueck: Summe=%d Position=%d Zustand=%d scharf=%d  %s\n",
            g_seq.score, (int)g_seq.pos, g_seq.state, g_seq.armed,
            (g_seq.score == 4660 && g_seq.pos == 3 && g_seq.state == 3 && g_seq.armed == 1)
                ? "RUNDLAUF OK" : "ABWEICHUNG");

    /* Und die Kontrolle, dass das Tor wirkt: ohne Flagge darf nichts passieren. */
    asb_cond_flag_write(0xbc, 0, 0);
    g_seq.score = 999; g_seq.pos = 9;
    seq_puzzle_park();
    seq_puzzle_restore();
    fprintf(stderr, "[seq-test] ohne Flagge (0xbc,0): Summe=%d Position=%d  %s\n",
            g_seq.score, (int)g_seq.pos,
            (g_seq.score == 999 && g_seq.pos == 9) ? "Tor haelt" : "TOR LECK");

    asb_cond_flag_write(0xbc, 0, flag_was);
    g_seq = saved;
}

/* API[448] / FUN_8c0307c0 -- the constructor. Found in todo.md (491); the
 * comment that used to stand at note_step() below ("the DC never stores the
 * step count explicitly through this family") was true only because this
 * call had not been recognised as belonging to the family.
 *
 * The DC allocates here; this port's record is static, so the equivalent of
 * its "pointer is still NULL" test is `count == 0` -- seq_puzzle_park()
 * relies on that below. The DC leaves the position at 0, not -1. */
void seq_puzzle_create(int step_count)
{
    memset(&g_seq, 0, sizeof(g_seq));
    if (step_count < 0) step_count = 0;
    if (step_count > SEQ_MAX_STEPS) step_count = SEQ_MAX_STEPS;
    g_seq.count = (unsigned char)step_count;
    { extern void font2d_set_spacing(const char *, int) __attribute__((weak));   /* (2057) 0x8c030876 */
      if (font2d_set_spacing) font2d_set_spacing("Counter30", -3); }
    fprintf(stderr, "[seq] angelegt: %d Schritte\n", step_count);
    seq_puzzle_park_selftest();
}

/* API[458] / FUN_8c030c0e. The high/low split is transcribed rather than
 * tidied: the DC biases by +0xff before the arithmetic shift and negates the
 * masked low byte for negative values, so a negative accumulator round-trips
 * through the two flags instead of wrapping. */
void seq_puzzle_park(void)
{
    if (g_seq.count == 0) return;                  /* DC: pointer still NULL */
    if (!asb_cond_flag_query(0xbc, 0)) return;     /* clock not running */

    int t  = g_seq.score;
    int hi = (t < 0 ? t + 0xff : t) >> 8;
    int lo = (t < 0) ? -((-t) & 0xff) : (t & 0xff);

    asb_numbered_flag_write(4, hi);
    asb_numbered_flag_write(5, lo);
    asb_numbered_flag_write(6, (int)g_seq.pos);
    g_seq.state = 0;
    fprintf(stderr, "[seq] geparkt: Summe=%d -> Flagge4=%d Flagge5=%d, "
                    "Position=%d -> Flagge6\n", t, hi, lo, (int)g_seq.pos);
}

/* API[459] / FUN_8c030ca0 -- the counterpart to seq_puzzle_park(). */
void seq_puzzle_restore(void)
{
    if (g_seq.count == 0) return;
    if (!asb_cond_flag_query(0xbc, 0)) return;

    int hi = asb_numbered_flag_query(4) & 0xff;
    int lo = asb_numbered_flag_query(5) & 0xff;
    g_seq.score = (hi << 8) + lo;
    g_seq.pos   = (signed char)asb_numbered_flag_query(6);
    g_seq.state = 3;
    g_seq.armed = 1;
    target_update();                                    /* FUN_8c031df8 + radar */
    fprintf(stderr, "[seq] wiederhergestellt: Flagge4=%d Flagge5=%d -> Summe=%d, "
                    "Flagge6 -> Position=%d\n", hi, lo, g_seq.score, (int)g_seq.pos);
}

/* API[457] / FUN_8c030b78 -- see the header for why this returns handles
 * instead of touching the objects itself. */
int seq_puzzle_highlight_targets(int *out_a, int *out_b)
{
    int i = g_seq.guess;
    if (i < 0 || i >= SEQ_MAX_STEPS) i = 0;
    if (out_a) *out_a = (int)g_seq.value_a[i];
    if (out_b) *out_b = (int)g_seq.value_b[i];
    return g_seq.armed ? 1 : 0;
}

/* Kept for the case the constructor never ran -- a script that configures
 * steps without calling API[448] first still gets a usable count. */
static void note_step(int step0)
{
    if (step0 + 1 > (int)g_seq.count) g_seq.count = (unsigned char)(step0 + 1);
}

/* API[449] / FUN_8c030898. The script's step index is 1-based. */
void seq_puzzle_set_step_values(int step1, int a, int b)
{
    int i = step1 - 1;
    if (i < 0 || i >= SEQ_MAX_STEPS) return;
    g_seq.value_a[i] = (unsigned short)a;
    g_seq.value_b[i] = (unsigned short)b;
    note_step(i);
}

/* API[450] / FUN_8c0286e8 -> FUN_8c0308c4. `seconds * (fps >> 1)`; the DC
 * picks 0x32 or 0x3c off DAT_8c149f5c (PAL/NTSC), which is 1 in this image,
 * so 60 >> 1 = 30 ticks per second. */
void seq_puzzle_set_step_timing(int step1, int expected, float seconds, int field)
{
    int i = step1 - 1;
    if (i < 0 || i >= SEQ_MAX_STEPS) return;
    g_seq.expected[i] = (unsigned short)expected;
    g_seq.duration[i] = (int)((float)(60 >> 1) * seconds);
    g_seq.field_c[i]  = (unsigned char)field;
    note_step(i);
}

/* API[451] / FUN_8c030914 */
void seq_puzzle_start(void)
{
    g_seq.armed = 1;
    g_seq.pos   = 0;
    g_seq.score = (int)((float)g_seq.duration[0] * k_score_factor);
    g_seq.state = 3;
    target_update();                                    /* FUN_8c031df8 + radar */
}

/* API[452] / FUN_8c030994 */
void seq_puzzle_advance(void)
{
    g_seq.pos = (signed char)(g_seq.pos + 1);
    if (g_seq.pos < (signed char)g_seq.count) {
        int i = g_seq.pos;
        if (i >= 0 && i < SEQ_MAX_STEPS)
            g_seq.score += (int)((float)g_seq.duration[i] * k_score_factor);
        g_seq.state = 3;
        target_update();                                /* FUN_8c031df8 + radar */
        return;
    }
    /* FUN_8c0308fc: disarm, back to idle, then tell the scripts. */
    g_seq.armed = 0;
    g_seq.state = 0;
    asb_dispatch_level_event(6, 0, 2);
}

/* API[453] / FUN_8c030a4e. FUN_8c028790 passes `idx - 1`, so the guess is
 * already in the same 0-based space as the position it is compared with. */
void seq_puzzle_submit_guess(int guess) { g_seq.guess = guess; }

/* API[454] / FUN_8c030a64 */
void seq_puzzle_validate(void)
{
    int pos = (int)g_seq.pos;
    if (g_seq.guess < pos)      { asb_dispatch_level_event(6, 0, 4); return; }
    if (pos < g_seq.guess)      { asb_dispatch_level_event(6, 0, 5); return; }

    /* Exact match. The DC clears `_DAT_8c2e1a38 + 3` -- the same object
     * visibility byte API[21]/[22] write -- on the player, then switches
     * the global game mode. */
    asb_set_player_visible(0);
    game_mode_set(0x13);
    g_seq.state = 4;
}

/* API[455] / FUN_8c0287d0: the ROM adds 1, handing the script a 1-based
 * step number to match the 1-based index API[449]/[450] take. */
int seq_puzzle_step_number(void) { return (int)g_seq.pos + 1; }

/* API[456] / FUN_8c030b4c: -1 while the puzzle is not armed. */
int seq_puzzle_expected_value(void)
{
    if (!g_seq.armed) return -1;
    int i = (int)g_seq.pos;
    if (i < 0 || i >= SEQ_MAX_STEPS) return -1;
    return (int)g_seq.expected[i];
}

int seq_puzzle_state(void)      { return g_seq.state; }
int seq_puzzle_armed(void)      { return g_seq.armed; }
int seq_puzzle_step_count(void) { return g_seq.count; }
int seq_puzzle_position(void)   { return g_seq.pos; }
int seq_puzzle_score(void)      { return g_seq.score; }

int seq_puzzle_step_duration(int step0)
{
    if (step0 < 0 || step0 >= SEQ_MAX_STEPS) return 0;
    return g_seq.duration[step0];
}

void seq_puzzle_dump(const char *why)
{
    fprintf(stderr, "[seq] %s -- Zustand=%d scharf=%d Schritt %d/%d Summe=%d Tipp=%d\n",
            why ? why : "", g_seq.state, g_seq.armed,
            (int)g_seq.pos, (int)g_seq.count, g_seq.score, g_seq.guess);
    for (int i = 0; i < (int)g_seq.count && i < 8; i++)
        fprintf(stderr, "[seq]   Schritt %d: a=%u b=%u erwartet=%u Dauer=%d Ticks Feld=%u\n",
                i + 1, g_seq.value_a[i], g_seq.value_b[i], g_seq.expected[i],
                g_seq.duration[i], g_seq.field_c[i]);
}

/* ------------------------------------------------------------------ */
/* (1323) The frame tick FUN_8c030d58 (render list FUN_8c04dc12, once a  */
/* 30-Hz game frame) and the timer display FUN_8c030e92.                 */
/*                                                                      */
/*   record NULL or state 0: nothing.                                    */
/*   state != 2: draw the timer (score = frames left); score == 0 ->     */
/*     FUN_8c0308fc (armed = 0, state = 0) and FUN_8c0dc278(level, 6, 0, */
/*     3) -- the bomb went off; else score -= 1 unless state is 6 or 7.  */
/*   state 4 (after a right guess, API[454]): the disarm board           */
/*     FUN_8c0319ca (D_title, D_dummy*, D_disarmed, 3 x 10 wires),       */
/*     wire visibility FUN_8c030b78(1), clip 0 on the bomb, camera       */
/*     FUN_8c037520, radar off, state 5.  state 8: its input             */
/*     FUN_8c0311b8, ending in state 6 + event (6, 0, 1).  NOT BUILT --  */
/*     the port leaves states 4/5/8 standing (the timer keeps running).  */
/*                                                                      */
/*   FUN_8c030e92: frames f, Hz h = 60 or 50 (G_8c149f5c), t = h / 2:    */
/*     "MM:SS:hh" from template "00:00:00": hh = f*100/t, SS = f/t,      */
/*     MM = SS/60 (tens digits mod 6 for SS and MM);                     */
/*     FUN_8c0c57ec(1.0, type 93 = OSD\CounterBack, (-150, -224));       */
/*     Font_EstileSmall (26, 23) STRING_COLLECTION row 0, white;         */
/*     Counter30 (20, 32) the digits, white.                             */
/* HH_SEQ_TIMER=0 = none of it (the port before 1323).                  */
/* ------------------------------------------------------------------ */
#include "hud_sprite.h"
#include "game_state.h"
#include "locale.h"
#include "ui_text.h"
#include "kamui2.h"

static int  g_show;             /* the tick drew the timer this frame */
void seq_puzzle_hud_init(void);
static void board_state_step(void);

static int timer_on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SEQ_TIMER"); v = !(e && e[0] == '0'); }
    return v;
}

static void seq_tick_once(void)
{
    g_show = 0;
    if (g_seq.count > 0 && g_seq.state == 0 && getenv("HH_BOMB_FORCE")) {
        static int armed_once = 0;
        if (!armed_once) { armed_once = 1; seq_puzzle_start(); fprintf(stderr, "[seq] Sonde: scharf gemacht\n"); }
    }
    if (g_seq.count == 0 || g_seq.state == 0) return;
    {   /* probe: HH_SEQ_TIMER_SET=<frames> cuts the clock once, to see the timeout */
        static int done = 0;
        const char *e = getenv("HH_SEQ_TIMER_SET");
        if (e && !done) { done = 1; g_seq.score = atoi(e); fprintf(stderr, "[seq] Sonde: Zaehler auf %d\n", g_seq.score); }
        /* probe: HH_BOMB_FORCE=<ticks> hands in the right guess after that
         * many armed ticks (API[453] + API[454]), to reach the board */
        static int ticks = 0, forced = 0;
        const char *f = getenv("HH_BOMB_FORCE");
        if (f && !forced && g_seq.state == 3 && ++ticks >= atoi(f)) {
            forced = 1;
            fprintf(stderr, "[seq] Sonde: richtiger Tipp %d\n", (int)g_seq.pos);
            seq_puzzle_submit_guess((int)g_seq.pos);
            seq_puzzle_validate();
        }
    }
    if (g_seq.state != 2) {
        g_show = 1;
        if (g_seq.score == 0) {
            g_seq.armed = 0; g_seq.state = 0; g_show = 0;
            fprintf(stderr, "[seq] Zeit abgelaufen -> Ereignis (6, 0, 3)\n");
            asb_dispatch_level_event(6, 0, 3);
            return;
        }
        if (g_seq.state != 6 && g_seq.state != 7) g_seq.score--;
    }
    board_state_step();                       /* (1325) the rest of FUN_8c030d58 */
}

void seq_puzzle_tick(int steps)
{
    seq_puzzle_hud_init();
    if (!timer_on()) return;
    /* (2064) FUN_8c030d58 hangs in the render list FUN_8c04dc12, which the main
     * loop calls only with mode flag 1 (0x8c04f09a).  The pause menu (mode 2,
     * flags 0x280) has none: the clock stands and is not drawn.
     * HH_BOMB_PAUSE_OLD=1 = it ran on. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BOMB_PAUSE_OLD"); old = e && e[0] == '1'; }
    if (!old && !(game_mode_tick_flags(game_mode_get()) & GM_TICK_RENDER)) { g_show = 0; return; }
    for (int i = 0; i < steps; i++) seq_tick_once();
}

void seq_puzzle_timer_text(int frames, int hz, char out[9])
{
    int t = (hz + (hz < 0)) >> 1;
    strcpy(out, "00:00:00");
    int a = frames * 100 / t;
    out[7] += a % 10; out[6] += (a / 10) % 10;
    int sec = frames / t;
    out[4] += sec % 10; out[3] += (sec / 10) % 6;
    int min = sec / 60;
    out[1] += min % 10; out[0] += (min / 10) % 6;
}

static void seq_overlay(void)
{
    if (!timer_on() || !g_show || kmyOverlaySuppressed()) return;
    static HudSpriteGroups back; static int tried = 0;
    if (!tried) { tried = 1; hud_sprite_load_groups(&back, "CounterBack"); }
    char txt[9];
    seq_puzzle_timer_text(g_seq.score, DAT_8c149f5c ? 60 : 50, txt);
    hud_model_2d(&back, -150.0f, -224.0f, 0xffffffffu, 0);
    const char *label = locale_table_row("STRING_COLLECTION", 0);
    if (label) ui_text_draw_now("Font_EstileSmall", 26, 23, 0xffffffffu, label);
    ui_text_draw_now("Counter30", 20, 32, 0xffffffffu, txt);
    static int tr = -1, n = 0;
    if (tr < 0) tr = getenv("HH_SEQ_TRACE") ? 1 : 0;
    if (tr && (n++ % 30) == 0)
        fprintf(stderr, "[seq] Zeit %s (Zaehler %d, Zustand %d, Schritt %d) Beschriftung '%s' Feld %d\n",
                txt, g_seq.score, g_seq.state, (int)g_seq.pos, label ? label : "-", back.ngroups);
}

void seq_puzzle_hud_init(void)
{
    static int hooked = 0;
    if (!hooked) { hooked = 1; kmyAddOverlayHook(seq_overlay); }
}

/* ------------------------------------------------------------------ */
/* (1325) The disarm board -- a memory game on the bomb case, read off  */
/* the SH-4 (todo.md (1324)/(1325)).  Record fields of 0x8c148840:      */
/*   +0x20 the case   +0x30 sub-state   +0x31 time lamps left (5)       */
/*   +0x32 ticks per lamp (h/2)   +0x33 row   +0x35 signed tick counter */
/*   +0x36 index in the row   +0x37 held key (-1)   +0x38 seq[3][10]    */
/* ------------------------------------------------------------------ */
#include "object.h"
#include "aob_loader.h"
#include "anim_state.h"
#include "camera.h"
#include "camera_script.h"
#include "hud_radar.h"
#include "dc_rng.h"
#include "positional_audio.h"
#include <SDL2/SDL.h>

static struct {
    GameObject *obj;
    int sub, lamps, lamp_tick, row, i, held;
    int t;                         /* +0x35, signed char on the DC */
    signed char seq[30];
    int last_vis_disarmed;
} g_bd;

static int board_on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_BOMB_BOARD"); v = !(e && e[0] == '0'); }
    return v;
}
static int board_trace(void) { static int v = -1; if (v < 0) v = getenv("HH_BOMB_TRACE") ? 1 : 0; return v; }

static AOBModel *bd_model(void) { return g_bd.obj ? g_bd.obj->aob_model : NULL; }
static void bd_vis(const char *name, int on)            /* FUN_8c031fc2 / FUN_8c031ff0 */
{
    AOBModel *m = bd_model();
    if (m) aob_set_surface_visible_by_name(m, name, on);
}
static int bd_vis_get(const char *name)                 /* FUN_8c031f78 */
{
    AOBModel *m = bd_model();
    if (!m) return 0;
    for (int si = 0; si < m->surface_count; si++) {
        int ni = m->surf_obj_node[si];
        if (ni >= 0 && ni < m->node_count && !strcasecmp(m->nodes[ni].name, name)) return m->surf_visible[si];
    }
    return 0;
}
static void butt_name(char out[16], int row, int col1)  /* "D_butt_r1c01" */
{
    snprintf(out, 16, "D_butt_r%dc%02d", row + 1, col1);
}
static void lamps(int on)                               /* FUN_8c031c64 */
{
    char n[16];
    for (int k = 0; k < 5; k++) { snprintf(n, sizeof n, "D_timer%02d", k + 1); bd_vis(n, on); }
}
static void hide_marks(void)                            /* FUN_8c031cb8 */
{
    static const char *k[6] = { "D_error01", "D_error02", "D_error03", "D_cleared01", "D_cleared02", "D_cleared03" };
    for (int i = 0; i < 6; i++) bd_vis(k[i], 0);
}
static void hide_rows(int n)                            /* FUN_8c031ce4 -> FUN_8c031d28 */
{
    char b[16];
    for (int r = 0; r < n; r++) for (int c = 1; c <= 10; c++) { butt_name(b, r, c); bd_vis(b, 0); }
}
static void button_frame(int row, int i, int lit)       /* FUN_8c031d88 / FUN_8c031894's store */
{
    char b[16]; butt_name(b, row, i + 1);
    AOBModel *m = bd_model();
    if (m) aob_uvan_set_frame_by_name(m, b, g_bd.seq[row * 10 + i] + (lit ? 0 : 10));
}
static int row_len(void)
{
    int p = (int)g_seq.pos;
    return (p >= 0 && p < SEQ_MAX_STEPS) ? g_seq.field_c[p] : 3;
}
static void bd_event(int code) { asb_dispatch_level_event(0x1e, (uint32_t)code, 0); }
static void bd_sound(int n)                             /* FUN_8c0d6a64(.., group 0x26, n) */
{
    static const char *k[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical", "Menu\\InputOK", "Menu\\InputCancel" };
    if (n >= 0 && n < 4) pos_audio_emitter_start(k[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
}
static void bd_lamp_reset(void)                         /* FUN_8c031afa */
{
    g_bd.lamps = 5;
    g_bd.lamp_tick = (DAT_8c149f5c ? 60 : 50) >> 1;
    lamps(1);
}

/* LAB_8c031034: the case's clip cues */
static void board_cue(GameObject *obj, int code)
{
    (void)obj;
    int exp = seq_puzzle_expected_value();
    if (board_trace()) fprintf(stderr, "[bomb] Marke %d (Zustand %d)\n", code, g_seq.state);
    switch (code) {
    case 0: bd_event(0x400); break;
    case 1: bd_event(0x401); break;
    case 2: bd_event(0x408);
            camera_script_blend(exp - 1, 0.3f, 0.1f, 0.017453292f, 0.3f);
            camera_slot_request(exp - 1, game_mode_get()); break;
    case 3: if (g_seq.state == 5) { g_seq.state = 8; g_bd.sub = 0; } break;
    case 4: bd_event(0x409); bd_event(0x406);
            camera_script_blend(exp, 0.3f, 0.1f, 0.005235988f, 0.1f);
            camera_slot_request(exp, game_mode_get()); break;
    case 5: bd_event(0x407); break;
    case 6: asb_set_player_visible(1);
            camera_slot_request(8, game_mode_get());
            game_mode_set(5);
            seq_puzzle_wire_visibility(0);              /* FUN_8c030b78(0) */
            seq_puzzle_advance();                       /* FUN_8c030994 */
            hud_radar_set_state(1);
            break;
    }
}

/* FUN_8c03149c's key: 10 symbols on the DC's virtual keys
 *   2 A -> 0, 3 B -> 1, 4 X -> 2, 5 Y -> 3, 0 R -> 4, 1 L -> 5,
 *   13 / stick 9 -> 6, 12 / 8 -> 7, 14 / 10 -> 8, 11 / 7 -> 9.
 *   (1328) The board's own icons (UVAN frames, seen in the close-up) name
 *   them: 0 A, 1 B, 2 X, 4 R, 6 UP, 7 RIGHT, 8 DOWN, 9 LEFT -- so in this
 *   key set 11 = left, 12 = right, 13 = up, 14 = down.  The port also takes
 *   the keyboard digits 0..9.
 *   HH_BOMB_AUTO=1 presses the right symbol every 4th tick, =2 makes the
 *   first press of each row wrong (probe). */
static int board_key(void)
{
    const char *a = getenv("HH_BOMB_AUTO");
    if (a && a[0] && a[0] != '0') {
        static int n = 0, wrong_done_row = -1;
        if ((++n & 3) != 0) return -1;
        int want = g_bd.seq[g_bd.row * 10 + g_bd.i];
        if (a[0] == '2' && wrong_done_row != g_bd.row) { wrong_done_row = g_bd.row; return (want + 1) % 10; }
        return want;
    }
    for (int k = 0; k < 10; k++) {
        int sc = k == 0 ? SDL_SCANCODE_0 : SDL_SCANCODE_1 + (k - 1);
        if (g_input.keys[sc]) return k;
    }
    uint32_t b = g_input.gp_buttons;
    if (b & (1u << SDL_CONTROLLER_BUTTON_A)) return 0;
    if (b & (1u << SDL_CONTROLLER_BUTTON_B)) return 1;
    if (b & (1u << SDL_CONTROLLER_BUTTON_X)) return 2;
    if (b & (1u << SDL_CONTROLLER_BUTTON_Y)) return 3;
    if (g_input.gp_trigger_r > 0.5f) return 4;
    if (g_input.gp_trigger_l > 0.5f) return 5;
    if ((b & (1u << SDL_CONTROLLER_BUTTON_DPAD_UP))    || g_input.gp_left_y < -0.5f) return 6;
    if ((b & (1u << SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) || g_input.gp_left_x >  0.5f) return 7;
    if ((b & (1u << SDL_CONTROLLER_BUTTON_DPAD_DOWN))  || g_input.gp_left_y >  0.5f) return 8;
    if ((b & (1u << SDL_CONTROLLER_BUTTON_DPAD_LEFT))  || g_input.gp_left_x < -0.5f) return 9;
    return -1;
}

static void board_setup(void)                           /* FUN_8c0319ca + the state-4 branch */
{
    int p = (int)g_seq.pos;
    int id = (p >= 0 && p < SEQ_MAX_STEPS) ? (int)(short)g_seq.value_a[p] : -1;
    g_bd.obj = seq_puzzle_resolve(id);                  /* FUN_8c0567f8 */
    if (board_trace()) fprintf(stderr, "[bomb] Brett: Schritt %d, Objekt %d -> '%s' bei (%.0f, %.0f, %.0f) Drehung (%.3f, %.3f, %.3f)\n", p, id,
                               g_bd.obj ? g_bd.obj->name : "-", g_bd.obj ? g_bd.obj->pos[0] : 0, g_bd.obj ? g_bd.obj->pos[1] : 0,
                               g_bd.obj ? g_bd.obj->pos[2] : 0, g_bd.obj ? g_bd.obj->rot[0] : 0, g_bd.obj ? g_bd.obj->rot[1] : 0,
                               g_bd.obj ? g_bd.obj->rot[2] : 0);
    {   /* probe: HH_BOMB_ROTPROBE="a,b,c" multiplies the case's rot */
        const char *e = getenv("HH_BOMB_ROTPROBE"); float k[3];
        if (e && g_bd.obj && sscanf(e, "%f,%f,%f", &k[0], &k[1], &k[2]) == 3)
            for (int q = 0; q < 3; q++) g_bd.obj->rot[q] *= k[q];
    }
    bd_vis("D_title", 1);
    bd_vis("D_dummy", 0); bd_vis("D_dummy_x", 0); bd_vis("D_dummy_y", 0);
    hide_marks();
    bd_vis("D_disarmed", 0);
    lamps(0);
    char b[16];
    for (int r = 0; r < 3; r++) for (int c = 1; c <= 10; c++) {
        butt_name(b, r, c); bd_vis(b, 0);
        if (bd_model()) aob_uvan_set_frame_by_name(bd_model(), b, 0);   /* +0x94 = 1: held */
    }
    seq_puzzle_wire_visibility(1);                      /* FUN_8c030b78(1) */
    if (g_bd.obj) {
        anim_state_transition(g_bd.obj, 0);             /* FUN_8c0204e8(case, 0): OPEN */
        anim_state_set_cue_callback(g_bd.obj, board_cue);
    }
    {
        CameraSwitchResult r = camera_slot_request(seq_puzzle_expected_value(), game_mode_get());   /* FUN_8c037520 */
        if (board_trace()) fprintf(stderr, "[bomb] Kamerafach %d (Modus %d): Ergebnis %d\n",
                                   seq_puzzle_expected_value(), game_mode_get(), (int)r);
    }
    g_seq.state = 5;
    hud_radar_set_state(0);                             /* FUN_8c0b1378(0) */
}

static void board_seq_new(void)                         /* FUN_8c032016 */
{
    int last = -1, n = row_len();
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < n; ) {
            int v = (int)(dc_lcg() % 10);
            g_bd.seq[r * 10 + k] = (signed char)v;
            if (v != last) { last = v; k++; }
        }
    {   /* probe HH_BOMB_SEQ="a,b,c": the first row's symbols */
        const char *e = getenv("HH_BOMB_SEQ");
        for (int k = 0; e && *e && k < n; k++) { g_bd.seq[k] = (signed char)atoi(e); while (*e && *e != ',') e++; if (*e) e++; }
    }
    if (board_trace()) {
        fprintf(stderr, "[bomb] Folge:");
        for (int r = 0; r < 3; r++) { fprintf(stderr, " |"); for (int k = 0; k < n; k++) fprintf(stderr, " %d", g_bd.seq[r * 10 + k]); }
        fprintf(stderr, "\n");
    }
}

/* (1975) the board's lengths: (int)(n * G) without a rounding half (0x8c0318e0,
 * 0x8c0314d0, 0x8c0317f4, 0x8c0312d0), counted once a logic tick: 2/10/20/50 at
 * 60 Hz, 1/8/16/41 at 50.  HH_BOMB_G_OLD=1 = alt (unscaled, 20 % too long at 50). */
static int bd_g(int n)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BOMB_G_OLD"); old = e && e[0] == '1'; }
    return old ? n : (int)((float)n * video_g());
}

static void board_input(void)                           /* FUN_8c03149c */
{
    int k = board_key();
    if (k >= 0) g_bd.t = bd_g(10);                      /* +0x35 = 10 * G */
    int prev = g_bd.held;
    if (k < 0) g_bd.held = -1;
    else if (g_bd.held == -1) g_bd.held = k;
    if (prev != -1 || g_bd.held == -1) return;
    if (g_bd.seq[g_bd.row * 10 + g_bd.i] == g_bd.held) {
        bd_sound(2);
        button_frame(g_bd.row, g_bd.i, 1);
        if (++g_bd.i == row_len()) {
            bd_event(0x404);
            g_bd.row++; g_bd.i = 0; g_bd.sub = 3; g_bd.t = bd_g(20);
        }
    } else {
        bd_sound(3); bd_event(0x405);
        g_bd.i = 0; g_bd.sub = 4; g_bd.t = bd_g(20);
    }
}

static void board_timer(void)                           /* FUN_8c031b3c */
{
    if (--g_bd.lamp_tick > 0) return;
    g_bd.lamps--;
    g_bd.lamp_tick = (DAT_8c149f5c ? 60 : 50) >> 1;
    bd_event(0x403);
    char n[16]; snprintf(n, sizeof n, "D_timer%02d", 5 - g_bd.lamps); 
    if (g_bd.lamps >= 0 && g_bd.lamps <= 4) bd_vis(n, 0);
    if (g_bd.lamps == 0) { bd_event(0x405); g_bd.i = 0; g_bd.sub = 4; g_bd.t = bd_g(20); }
}

static void board_tick(void)                            /* FUN_8c0311b8 */
{
    char b[16];
    switch (g_bd.sub) {
    case 0:                                             /* FUN_8c031acc + FUN_8c031afa */
        board_seq_new(); g_bd.row = 0; g_bd.t = 0; g_bd.i = 0; g_bd.sub = 1; g_bd.held = -1;
        bd_lamp_reset();
        /* fall through: the DC tests +0x30 again in the same call */
    case 1:                                             /* FUN_8c031894: show */
        if (--g_bd.t < 0) {
            g_bd.i++;
            g_bd.t = bd_g(2);
            butt_name(b, g_bd.row, g_bd.i); bd_vis(b, 1);
            button_frame(g_bd.row, g_bd.i - 1, 0);
            if (g_bd.i == row_len()) { bd_event(0x402); g_bd.sub = 2; g_bd.held = -1; g_bd.i = 0; }
        }
        break;
    case 2: board_timer(); if (g_bd.sub == 2) board_input(); break;
    case 3:                                             /* FUN_8c031254: row cleared */
        if (g_bd.t == bd_g(20)) { snprintf(b, sizeof b, "D_cleared%02d", g_bd.row); bd_vis(b, 1); lamps(0); }
        else if (g_bd.t < 1) {
            if (g_bd.row == 3) { g_bd.sub = 5; g_bd.t = bd_g(50); }
            else { g_bd.sub = 1; g_bd.t = bd_g(10); bd_lamp_reset(); }
        }
        g_bd.t--;
        break;
    case 4:                                             /* FUN_8c031324: error */
        if (g_bd.t == bd_g(20)) { snprintf(b, sizeof b, "D_error%02d", g_bd.row + 1); bd_vis(b, 1); lamps(0); }
        else if (g_bd.t < 1) {
            hide_marks(); hide_rows(g_bd.row + 1);
            g_bd.row = 0; g_bd.sub = 1; g_bd.t = bd_g(10); bd_lamp_reset();
        }
        g_bd.t--;
        break;
    case 5:                                             /* FUN_8c0313e2: DISARMED blinks */
        g_bd.t--;
        if (((g_bd.t / 10) & 1) == 0) {
            if (!bd_vis_get("D_disarmed")) bd_event(0x404);
            bd_vis("D_disarmed", 1);
        } else bd_vis("D_disarmed", 0);
        if (g_bd.t < 1) { bd_vis("D_disarmed", 0); g_bd.sub = 6; }
        break;
    case 6:
        g_seq.state = 6;
        if (board_trace()) fprintf(stderr, "[bomb] entschaerft -> Ereignis (6, 0, 1)\n");
        asb_dispatch_level_event(6, 0, 1);
        break;
    }
    if (board_trace()) {
        static int n = 0;
        if ((n++ % 15) == 0 || g_bd.sub != 2)
            fprintf(stderr, "[bomb] Unterzustand %d Reihe %d Index %d Zeitlampen %d t %d\n",
                    g_bd.sub, g_bd.row, g_bd.i, g_bd.lamps, g_bd.t);
    }
}

static void board_state_step(void)
{
    if (!board_on()) return;
    if (g_seq.state == 8) board_tick();
    else if (g_seq.state == 4) board_setup();
    else if (g_seq.state == 6) {                        /* clip 1: CLOSE */
        if (g_bd.obj) anim_state_transition(g_bd.obj, 1);
        g_seq.state = 7;
    }
}

/* FUN_8c030b78(v): the two highlight objects of the current guess --
 * API[457]'s resolver lives in asb_api.c (seq_puzzle_highlight_targets). */
