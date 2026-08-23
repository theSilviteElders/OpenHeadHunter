#ifndef SEQ_PUZZLE_H
#define SEQ_PUZZLE_H

/* The step-sequence / code-entry puzzle -- ASB API[449]..[456].
 *
 * All 20 real corpus call sites are in S52_BOMB_SEWER_1 / S52_BOMB_SEWER_2
 * (plus S22_GS / S27_HQ_1 for the config half), which is what makes the
 * "bomb-defusal step sequence" reading more than a shape argument.
 *
 * One struct behind the pointer at DAT_8c148840:
 *
 *   +0x00 u8   state      0 idle, 3 running, 4 solved
 *   +0x01 u8   armed      set by the reset (API[451]), cleared on completion
 *   +0x02 u8   step count
 *   +0x03 s8   current step position
 *   +0x04 int  accumulated timer/score
 *   +0x08 int  the player's submitted guess
 *   +0x0c ptr  u8 [] per step -- API[450]'s 4th argument
 *   +0x10 ptr  u16[] per step value A   \_ API[449]
 *   +0x14 ptr  u16[] per step value B   /
 *   +0x18 ptr  u16[] per step EXPECTED value -- what API[456] returns
 *   +0x1c ptr  int[] per step duration in game ticks
 *
 * API[450] takes the duration as a float in SECONDS and stores
 * `seconds * (fps >> 1)` -- 25 on PAL, 30 on NTSC, i.e. the DC's 30 Hz game
 * tick. That halving is what identifies the unit; a plain `fps` factor would
 * have been frames.
 *
 * Advancing accumulates `duration[pos] * DAT_8c147b38`, and that global is
 * 1.0f in this build -- so the accumulator is a plain tick sum here. It is
 * kept as a factor because the ROM keeps it as one.
 *
 * Events fired at the level scripts, all event type 6:
 *   sub-code 2  the sequence ran out of steps (puzzle complete)
 *   sub-code 4  the guess was BELOW the current step
 *   sub-code 5  the guess was ABOVE it
 * An exact match instead hides the player, switches the game mode to 0x13
 * and marks the puzzle solved.
 */

#define SEQ_MAX_STEPS 64

void seq_puzzle_reset_all(void);

/* API[451] / FUN_8c030914 -- arm the puzzle at step 0. */
void seq_puzzle_start(void);

void seq_puzzle_set_step_values(int step1, int a, int b);          /* [449] */
void seq_puzzle_set_step_timing(int step1, int expected,
                                float seconds, int field);          /* [450] */
void seq_puzzle_advance(void);                                      /* [452] */
void seq_puzzle_submit_guess(int guess);                            /* [453] */
void seq_puzzle_validate(void);                                     /* [454] */
int  seq_puzzle_step_number(void);                                  /* [455] */
int  seq_puzzle_expected_value(void);                               /* [456] */

/* Inspection. */
int  seq_puzzle_state(void);
int  seq_puzzle_armed(void);
int  seq_puzzle_step_count(void);
int  seq_puzzle_position(void);
int  seq_puzzle_score(void);
int  seq_puzzle_step_duration(int step0);
void seq_puzzle_dump(const char *why);

#endif /* SEQ_PUZZLE_H */
