#ifndef LICENCE_H
#define LICENCE_H

/* The LICENCE challenges and the progression tier they drive.
 *
 * 16 licences, four groups of four: three training runs and one exam
 * (0,1,2 -> 3   4,5,6 -> 7   8,9,10 -> 11   12,13,14 -> 15). That matches
 * the corpus exactly -- LICENCE_{A,AA,B,C}0{1..4}.
 *
 * State lives in condition-flag bank 0x84, three bits per licence at the
 * bit positions n, n + 0x10 and n + 0x20 (FUN_8c11acb4 / FUN_8c11ac5c):
 *
 *   bit 0 (0x1) available   -- the licence can be attempted
 *   bit 1 (0x2) completed   -- set by FUN_8c11c70c when a run finishes
 *   bit 2 (0x4) target met  -- also set when the run BEAT the stored score
 *
 * FUN_8c11ac5c mirrors the same three bits into a byte at 0x8c30f3a2 + n*2,
 * and FUN_8c11c70c writes the run's score into the byte right after it
 * (0x8c30f3a3 + n*2) plus numbered flag `n + 0xd`. Flag 12 is the tier, so
 * flags 13..28 are the 16 licence scores -- one contiguous block.
 *
 * FUN_8c11aeda is the evaluator that ties it to the story: complete a
 * group's three training runs and its exam becomes available; complete the
 * exam and the progression tier (numbered flag 12) advances to that group's
 * number, unlocking that chapter's documents. It is the NORMAL route --
 * FUN_8c11b1bc (document_db.h) is the debug-menu cheat that does the same
 * plus items.
 */

#define LICENCE_COUNT      16
#define LICENCE_GROUPS      4

#define LIC_AVAILABLE   0x1
#define LIC_COMPLETED   0x2
#define LIC_TARGET_MET  0x4

void licence_reset(void);

int  licence_state(int n);                  /* FUN_8c11acb4; -1 out of range */
void licence_set_state(int n, int bits);    /* FUN_8c11ac5c */

/* FUN_8c11c6d0: the licence's stored score, or the ROM's default for it
 * (0x8c1526c4) when nothing has been stored yet. */
int  licence_score(int n);
int  licence_default_score(int n);

/* FUN_8c11c70c(licence, score): record a finished run. Always marks the
 * licence completed; if `score` beats what licence_score() returns, it also
 * stores the score, writes numbered flag n+0xd and sets the target-met bit.
 * Returns the licence's new state bits, or -1 if `n` is out of range. */
int  licence_record_run(int n, int score);

/* DAT_8c152704 -- the licence whose run last beat the all-time record, or
 * -1.  (683) The record table is the s16 block 0x8c1526e4: zero in the ROM,
 * filled from the system file H_HUNTER_SYS (FUN_8c09c574) -- but only when
 * the VR menu was entered from the TITLE (DAT_8c151e94), so in-game every
 * improvement is a record and gets written to the file. */
int  licence_last_record(void);

/* FUN_8c09c322 + FUN_8c09c574: read the system file; `from_title` =
 * DAT_8c151e94, which decides whether the records reach the table.
 * Returns 1 when the file was there. */
int  licence_sys_load(int from_title);

/* FUN_8c09c2ea -> FUN_8c09c4c0: the last record's score into the file
 * image and the file to disk. */
int  licence_sys_save(void);

/* FUN_8c1190d8's loop: the state bytes from the flag bank; the score
 * bytes from numbered flags 13..28 in-game, from the record table from the
 * title (unless a run just set a record -- then they stay). */
void licence_sync_scores(int from_title);

/* FUN_8c118dcc: a record pending?  Write the system file, clear it. */
void licence_commit_record(void);

/* FUN_8c049420's four arms: story progress makes a group's three training
 * licences available. `group` is 0..3; the DC reaches these from story
 * values 0, 3, 5 and 6 respectively. */
void licence_make_group_available(int group);

/* FUN_8c11aeda. Walks all four groups: promotes exams whose training runs
 * are done, then advances the tier for every completed exam. Returns the
 * tier it left behind (unchanged if nothing qualified). Idempotent -- the
 * DC's guards are `tier < g`, so re-running it changes nothing. */
int  licence_progress_evaluate(void);

void licence_dump(const char *why);

#endif /* LICENCE_H */
