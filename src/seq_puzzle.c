/* Step-sequence / code-entry puzzle -- see seq_puzzle.h. */

#include <stdio.h>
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

/* The DC never stores the step count explicitly through this family: +0x02
 * is filled by the puzzle's constructor. Here the highest configured step
 * defines it, which is the same number and needs no separate call. */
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
