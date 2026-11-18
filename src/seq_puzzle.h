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

/* API[448] / FUN_8c028684 -> FUN_8c0307c0 -- the CONSTRUCTOR, found in
 * todo.md (491). It was labelled `menu_show` from its table position alone;
 * the ROM allocates a 0x58-byte record, writes the step count into +0x02 and
 * mallocs the five per-step arrays at +0x0c/+0x10/+0x14/+0x18/+0x1c with
 * exactly the widths this header documents above (n, 2n, 2n, 2n, 4n bytes) --
 * which is what identifies it as this family's own constructor and not a
 * menu at all. It also zeroes +0x00/+0x01/+0x03/+0x20 and pokes one byte in
 * the `Counter30` HUD font, the same font the widget draws its digits with.
 *
 * This closes the gap noted at note_step() in the .c: the step count no
 * longer has to be inferred from the highest configured step. */
void seq_puzzle_create(int step_count);

/* API[458] / FUN_8c028834 -> FUN_8c030c0e -- PARK the run, also (491). Was
 * labelled `menu_close`. Gated on condition flag (0xbc, 0) -- "the bomb
 * chapter's clock is running", the same flag API[459] checks when it puts
 * the display back up. Writes the accumulated timer into numbered flags 4
 * (high byte) and 5 (low byte) and the step position into flag 6, then
 * drops the state to idle. Those three flags are memcpy'd into the VMU save
 * blob on the DC, which is why the countdown survives a level change --
 * API[459] is the matching restore. */
void seq_puzzle_park(void);

/* API[459] / FUN_8c028854 -> FUN_8c030ca0 -- the matching RESTORE, also
 * (491). Same (0xbc, 0) gate, reads flags 4/5/6 back, sets state 3 / armed 1.
 *
 * The comment that used to sit on API[459] said "the resume needs the VMU
 * block this port does not load" -- true of a resume across a SAVE, and not
 * true of the pair itself: park and restore both go through the numbered
 * flags, and this port models those. What is genuinely missing is the second
 * half of FUN_8c030ca0, which also puts the countdown display back on screen
 * (FUN_8c0b12e8 with the record's own two floats at +0x24/+0x2c).
 *
 * One asymmetry transcribed rather than fixed: park writes the high byte
 * through a sign-preserving shift, restore reads it back as `(flag & 0xff)
 * << 8`. A negative accumulator therefore does not survive the round trip on
 * the DC either. */
void seq_puzzle_restore(void);

/* API[457] / FUN_8c028818 -> FUN_8c030b78 -- the step's two objects.
 *
 * `value_a[]`/`value_b[]` are not plain numbers: FUN_8c030b78 feeds them to
 * the object resolver and writes the visibility byte (+3) of what comes
 * back, so each step owns TWO objects and the highlight is mutually
 * exclusive between them. The index is the SUBMITTED GUESS (+0x08), not the
 * current position.
 *
 * Returns 1 when the puzzle is armed (caller shows `state` on a and
 * `1 - state` on b) and 0 when it is not (caller hides BOTH). The handles
 * come back through the out-parameters. Split this way because the object
 * resolver lives in asb_api.c and there is no reason for a second copy of
 * it -- the caller resolves, this module owns the state. */
int seq_puzzle_highlight_targets(int *out_a, int *out_b);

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
int  seq_puzzle_target(float out[3]);   /* (1337) FUN_8c030af6: rec+0x24, 0 = none yet */
int  seq_puzzle_step_count(void);
int  seq_puzzle_position(void);
int  seq_puzzle_score(void);
int  seq_puzzle_step_duration(int step0);
void seq_puzzle_dump(const char *why);

/* (1323) FUN_8c030d58 / FUN_8c030e92: the countdown, its timeout event
 * (6, 0, 3) and the "MM:SS:hh" display.  Tick once a frame; init hooks the
 * overlay once.  HH_SEQ_TIMER=0 = none. */
void seq_puzzle_tick(int logic_steps);
void seq_puzzle_hud_init(void);
void seq_puzzle_timer_text(int frames, int hz, char out[9]);

/* (1325) FUN_8c030b78(v) -- the two objects of the current guess, shown as
 * v / 1 - v (hidden both when unarmed); defined in asb_api.c next to API[457]. */
void seq_puzzle_wire_visibility(int v);

struct GameObject;
struct GameObject *seq_puzzle_resolve(int handle);   /* asb_resolve_obj, asb_api.c */

#endif /* SEQ_PUZZLE_H */
