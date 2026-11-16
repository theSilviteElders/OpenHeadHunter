/* Step-sequence / code-entry puzzle -- see seq_puzzle.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "seq_puzzle.h"
#include "asb_level.h"
#include "game_mode.h"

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

/* DAT_8c147b38, read out of the image: 1.0f. Kept as a factor because the
 * ROM keeps it as one -- a later build or a difficulty path could differ,
 * and folding it away would hide that the multiply exists. */
static const float k_score_factor = 1.0f;

void seq_puzzle_reset_all(void)
{
    memset(&g_seq, 0, sizeof(g_seq));
    g_seq.pos = -1;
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

static int timer_on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SEQ_TIMER"); v = !(e && e[0] == '0'); }
    return v;
}

static void seq_tick_once(void)
{
    g_show = 0;
    if (g_seq.count == 0 || g_seq.state == 0) return;
    {   /* probe: HH_SEQ_TIMER_SET=<frames> cuts the clock once, to see the timeout */
        static int done = 0;
        const char *e = getenv("HH_SEQ_TIMER_SET");
        if (e && !done) { done = 1; g_seq.score = atoi(e); fprintf(stderr, "[seq] Sonde: Zaehler auf %d\n", g_seq.score); }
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
}

void seq_puzzle_tick(int steps)
{
    seq_puzzle_hud_init();
    if (!timer_on()) return;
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
