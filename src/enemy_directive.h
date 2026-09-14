#ifndef HH_ENEMY_DIRECTIVE_H
#define HH_ENEMY_DIRECTIVE_H

#include <stdint.h>
#include "ppf_loader.h"

/* (653) The enemy's DIRECTIVE machine -- the data-driven layer of the DC's
 * enemy AI that picks WHAT an enemy does from its .PPF profile.  This is
 * the part of the AI the port had been standing in for with hard-coded
 * rules since (642); the rules now come from the profile.
 *
 * Ground truth (all cd1):
 *
 *   FUN_8c05813a  per frame, per enemy: enemy+0x110 = 0; the perception
 *                 scan FUN_8c059384 raises the CONTINUOUS conditions
 *                 (Seen_Hero 0x2, Noticed_Hero 0x80000, Died 0x8, the
 *                 Charge/Attack bands 0x100/0x200, Close_Combat 0x800000);
 *                 then 0x110 &= ~0x118 (API[184]'s suppression mask),
 *                 0x110 |= 0x114 (the MAILBOX of one-shot messages --
 *                 HeardSound 0x20, Shot 0x40, Stumble 0x400 ...), 0x114 = 0,
 *                 0x110 |= 1 (so a "Default" block, mask 1, is always
 *                 eligible).  NOTE: the mailbox memory used to say +0x110
 *                 was persistent; it is rebuilt every frame.
 *   FUN_8c06c508  .PPF block parser: `5 <cond_mask>, <goal filter>,
 *                 <priority>, <Name>`.  The 2nd field is a 55-bit BIT ARRAY
 *                 of GOAL ids (FUN_8c06c7f4: `a | b` sets bits a and b;
 *                 2147483647 or -1 sets the "all goals" flag at blk+0x10),
 *                 the 3rd is the block's PRIORITY (blk+0x34) -- not a goal
 *                 id, as ppf_loader.h still calls it.  Rows: `7 goal, prio,
 *                 timeout` -> step type 0 (FUN_8c05ba96 set_enemy_ai_state:
 *                 enemy+0x11c = goal, +0x140 = prio, +0x4b7c = timeout in
 *                 frames, +0x15c = 1); `8 subgoal, queue, args...` -> type 1
 *                 (FUN_8c05c234, pushed on subgoal queue `queue`, 0..3);
 *                 `22 category` -> type 2 (FUN_8c05d4f8: enemy+0x4c8c);
 *                 `19` -> blk+0x40 = current step count = the loop point.
 *   FUN_8c059bc8  the SELECTOR (every frame): over all blocks whose
 *                 cond_mask is fully present in 0x110 and that are eligible
 *                 -- with no goal active only "all goals" blocks, with one
 *                 active those whose filter has the current goal's bit --
 *                 take the highest priority (first wins a tie).  Switch to
 *                 it when there is none, when its priority beats the
 *                 current block's, when it beats the active goal's, or when
 *                 the current block has run out and nothing is active.  The
 *                 same block again: continue, or restart it when its
 *                 priority beats the active goal's.  Queue 3 busy blocks
 *                 any change unless the block's mask has both 0x8 and 0x10.
 *   FUN_8c059e82  the SEQUENCER: runs steps from the cursor; a subgoal step
 *                 waits while its queue is busy; a goal step runs only when
 *                 no goal is active and all four queues are empty.
 *   FUN_8c098fc8  the step dispatcher (types 0/1/2 above).
 *   FUN_8c05d1f8  goal timeout: frames (+0x4b78) >= +0x4b7c ends the goal;
 *                 a block whose steps are all done is dropped then.
 *   FUN_8c05d2a2  a goal that reported done (+0x144) ends.
 *   FUN_8c059ae0  goal cleanup on every change.
 *
 * What the engine does NOT contain: the 54 goal handlers and the 71 subgoal
 * executors.  Those are the host's (asb_api.c's stand-in behaviours),
 * reached through EnemyDirectiveOps.  The engine only decides WHICH goal
 * and WHICH subgoals, WHEN -- exactly the DC's split. */

#define ED_QUEUES 4

typedef struct EnemyDirective {
    const PpfProfile *profile;
    uint32_t cond;          /* enemy+0x110, rebuilt every frame            */
    uint32_t mailbox;       /* enemy+0x114                                  */
    uint32_t suppress;      /* enemy+0x118 (API[184])                       */
    int      cur;           /* enemy+0x4b70: block index, -1 = none         */
    int      cursor;        /* enemy+0x4b74: next step                      */
    int      frames;        /* enemy+0x4b78: frames in the active goal      */
    int      goal_active;   /* enemy+0x15c                                  */
    int      goal;          /* enemy+0x11c                                  */
    int      goal_prio;     /* enemy+0x140                                  */
    int      goal_timeout;  /* enemy+0x4b7c (frames)                        */
    int      goal_done;     /* enemy+0x144 (Goal_Completed)                 */
    int      category;      /* enemy+0x4c8c                                 */
    /* Port-side queue model: on the DC a queue is busy while it holds
     * subgoals; here the host says how long a pushed subgoal keeps its
     * queue busy (frames, or -1 until enemy_directive_queue_done()). */
    int      busy[ED_QUEUES];
    int      loop_index[64];/* blk+0x40 per block (tag 19), by block index */
    int      changes;       /* statistics: block switches                   */
} EnemyDirective;

typedef struct {
    /* FUN_8c05ba96: a goal starts.  category is the state table's alert
     * category for it (-1 = leave as is). */
    void (*set_goal)(void *ctx, int goal, int prio, int timeout, int category);
    /* FUN_8c05c234: a subgoal is pushed on queue row->values[1].  Return
     * the frames the queue stays busy (0 = instant), or -1 = until the
     * host calls enemy_directive_queue_done(). */
    int  (*push_subgoal)(void *ctx, const PpfBlockRow *row);
    /* FUN_8c05d4f8: `22 n` sets the category directly. */
    void (*set_category)(void *ctx, int category);
    /* FUN_8c059ae0: the active goal ends (timeout, done, or overridden). */
    void (*goal_cleanup)(void *ctx);
} EnemyDirectiveOps;

void enemy_directive_init(EnemyDirective *d, const PpfProfile *profile);

/* FUN_8c05ddcc: post a one-shot message (delivered at the next fold). */
void enemy_directive_post(EnemyDirective *d, uint32_t bits);

/* FUN_8c05813a's per-enemy part: `perception` are this frame's continuous
 * conditions from the host's perception scan. */
void enemy_directive_fold(EnemyDirective *d, uint32_t perception);

/* FUN_8c05d1f8 + FUN_8c05d2a2 + FUN_8c059bc8 + FUN_8c059e82, in the DC's
 * order (FUN_8c0582f4's per-enemy sequence).  Returns nonzero when the
 * host should run the active goal's handler this frame (FUN_8c059f84's
 * gate: a goal is active and all four queues are idle). */
int  enemy_directive_tick(EnemyDirective *d, const EnemyDirectiveOps *ops, void *ctx);

/* The host reports a subgoal it took as "until done" finished. */
void enemy_directive_queue_done(EnemyDirective *d, int queue);
/* Subgoal 0x33 EMPTY SUBGOAL QUES / the Goal_Completed push. */
void enemy_directive_clear_queues(EnemyDirective *d);
void enemy_directive_goal_completed(EnemyDirective *d);

/* FUN_8c05ba96's 54-entry state table: name and alert category (-1 for
 * the ten Adam2_/Adam3_ states that leave it standing). */
const char *enemy_goal_name(int goal);
int         enemy_goal_category(int goal);
/* FUN_8c05c234's switch: the .PPF subgoal value -> the push function's
 * own name string (NOT the display table at 0x8c13f5b0, whose order is
 * different -- ppf_subgoal_name() indexes that one). */
const char *enemy_subgoal_name(int value);

#endif
