#ifndef HH_PPF_LOADER_H
#define HH_PPF_LOADER_H

#include <stdint.h>
#include <stddef.h>

/* .PPF -- enemy profile. A plain-text, whitespace-delimited config read from
 * HeadHunter\EnemyProfiles\<Name>.ppf; pre-extracted in this port's asset dump
 * under assets/<LEVEL>/ENEMYPROFILES/ (100 files, 47 distinct names).
 *
 * On the DC this file is the on-disk source of the enemy TYPE record
 * (_DAT_8c235734, 0x8644-byte stride), parsed by FUN_8c06c05c. See AGENTS.md's
 * "Enemy Profile Format (.PPF)" section for the field-by-field ground truth;
 * every flat tag below is traced to a real consumer, and the field names here
 * are those findings, not guesses.
 *
 * GRAMMAR, from the parser's own braf jump table at 0x8c06c1ac (21 entries,
 * guarded by `tag-1 >= 21 -> ignore`, so tag 22 falls through it too):
 *
 *     1  <Name>                     profile name
 *     2  <int>   -> record+0x18     max health (as float)
 *     3  <int>   -> record+0x20     written by the tool, never read by the game
 *     4  <int>   -> record+0x1c     /100.0f, then += 0.15f * <games cleared>
 *     9  <int>   -> record+0x8640   hits taken before the enemy reacts
 *     10 <int>   -> record+0x34     Reaction duration in frames, -= 5 * <games cleared>
 *     11 <int>   -> record+0x28     sight range
 *     12 <int>   -> record+0x2a     sight range while the world alarm is raised
 *     13 <int>   -> record+0x2e     distance band raising Charge   (bit 0x100)
 *     14 <int>   -> record+0x30     distance band raising Attack   (bit 0x200)
 *     15 <int>   -> record+0x2c     "notice the hero" range        (bit 0x80000)
 *     16 <f>,<f> -> record+0x38/0x3c   (scalar, angle-in-degrees) pair
 *     17 <f>,<f> -> record+0x40/0x44   same pair, second preset
 *     18 <f>,<f> -> record+0x48/0x4c   same pair shape
 *     19                             presence-only flag; the dispatcher IGNORES it
 *     20         -> record+0x50      presence-only: "uses ActionPoints"
 *     21         -> record+0x54      presence-only: "never uses ActionPoints"
 *     5  <hdr> <body...> 6           behaviour block, see below
 *     0                              end of file
 *
 * Tags 6, 7, 8 and 19 dispatch to the loop tail (no-ops at top level) and 22 is
 * out of the table's range -- all four are consumed *inside* a 5-block instead.
 *
 * BLOCK (tag 5), parsed by FUN_8c06c508, which ends in
 * FUN_8c06cc84(record, cond_mask, second, goal_id, name):
 *
 *     5 <cond_mask> , <second> , <goal_id> , <Name>
 *         [ 7  <a> , <b> , <c>   ]*
 *         [ 8  <a> , <b> [, <c>] ]*
 *         [ 22 <n>               ]*
 *     6
 *
 * Any header/body value may itself be an OR-expression (`a | b`), which the DC
 * folds with a bitwise OR -- e.g. `5 16777216 | 8 , ...`. cond_mask's bits are
 * the same enemy condition bits the flat tags raise: 0x8 Died, 0x100 Charge,
 * 0x200 Attack, 0x80000 Noticed_Hero, and the block's own <Name> is the
 * designers' label for that condition (`Noticed_Hero`, `Shot_By_Enemy`,
 * `Explosions`, ...), which is how the mapping was confirmed.
 *
 * NOT MODELLED HERE: what `second` selects and what the 7/8/22 body rows mean
 * field-by-field. The runtime consumer is FUN_8c059bc8, the per-frame
 * condition/priority behaviour-script selector documented in todo.md's "Enemy
 * combat FSM" row; this loader keeps the rows as raw value lists rather than
 * inventing names for them.
 */

#define PPF_MAX_BLOCK_VALUES 10   /* the DC reads at most 10 comma-separated ints per row */

typedef struct {
    int      tag;                          /* 7, 8 or 22 */
    int32_t  values[PPF_MAX_BLOCK_VALUES];
    int      count;
} PpfBlockRow;

typedef struct {
    uint32_t     cond_mask;   /* 1st header field (OR-folded) */
    uint32_t     second;      /* 2nd header field OR-folded -- kept for the
                               * Python cross-check; the DC does NOT fold it,
                               * see goal_bits */
    /* (653) The 2nd header field is a BIT ARRAY OF GOAL IDS (FUN_8c06c7f4
     * into a 55-bit BitArray at blk+0x04): `2 | 19` sets bits 2 and 19,
     * `2147483647` or `-1` sets the "every goal" flag at blk+0x10.  The
     * selector FUN_8c059bc8 tests the enemy's CURRENT goal (enemy+0x11c)
     * against it while a goal is active, and `all_goals` when none is. */
    uint64_t     goal_bits;
    int          all_goals;
    /* (653) The 3rd header field is the block's PRIORITY (blk+0x34,
     * FUN_8c054ee0 param_4 -> param_1[0xd]); the selector takes the
     * highest.  `goal_id` was this loader's guess and is the same value. */
    int32_t      goal_id;
    int32_t      priority;
    char         name[32];    /* 4th header field: the designers' condition label */
    PpfBlockRow *rows;
    int          row_count;
    int          loop_index;  /* blk+0x40: row index a tag 19 marks as the restart point */
} PpfBlock;

typedef struct {
    char   name[32];              /* tag 1 */

    /* Flat tags. `has_*` distinguishes "absent" from "present and zero" --
     * the DC leaves absent fields at their allocator defaults, so a consumer
     * that cares must check. */
    float  max_health;            /* tag 2  */
    int    unread_tag3;           /* tag 3  -- kept for completeness; no reader exists */
    float  cover_bias;            /* tag 4, already divided by 100; NG+ term NOT applied */
    int    hits_before_react;     /* tag 9  */
    int    reaction_frames;       /* tag 10, NG+ term NOT applied */
    int    sight_range;           /* tag 11 */
    int    sight_range_alert;     /* tag 12 */
    int    charge_range;          /* tag 13 */
    int    attack_range;          /* tag 14 */
    int    notice_range;          /* tag 15 */
    float  pair[3][2];            /* tags 16/17/18: [scalar, angle in degrees] */

    uint32_t has_tag;             /* bit N set if tag N was present at all */

    int    flag19;                /* tag 19 -- present in no shipped profile */
    int    uses_action_points;    /* tag 20 */
    int    never_action_points;   /* tag 21 */

    PpfBlock *blocks;
    int       block_count;
} PpfProfile;

#define PPF_HAS(p, tag) (((p)->has_tag >> (tag)) & 1u)

/* A tag-8 block row is a SUBGOAL PUSH: values[0] indexes the enemy AI's
 * 68-entry subgoal vocabulary (ROM table 0x8c13f5b0-0x8c13f9bc), the rest are
 * that subgoal's arguments. See the note above k_ppf_subgoal_names in the .c
 * for what is confirmed and what is not. */
#define PPF_SUBGOAL_COUNT                    68
#define PPF_SUBGOAL_GET_TO                    1
#define PPF_SUBGOAL_GET_WITHIN_FIRING_RANGE   2

/* Name for a subgoal id, or NULL if out of range. */
const char *ppf_subgoal_name(int id);

/* Finds this profile's first placement row -- a tag-8 "Get To" or "Get Within
 * Firing Range" with a world position -- and writes (x, y, z). Returns 1 if
 * one was found. y is NOT always 0 -- 9 of the 19 profiles that carry a
 * placement row have a real height (100 in the VR-range profiles, -665 in
 * AquaBossBiker1), so a caller must not assume ground level. The other 10 do
 * store 0 and need a floor snap.
 *
 * This answers docs/formats.md's long-standing open question "where do this
 * level's enemy spawns come from on disk": they are subgoal arguments inside
 * the enemy's own .PPF. */
int ppf_find_spawn(const PpfProfile *p, float out_pos[3]);

/* Parses an in-memory .PPF. Returns 1 on success, 0 only if the buffer is
 * empty/NULL -- the format has no magic and the DC parser skips anything it
 * does not recognise, so this one does too. On success the profile owns
 * malloc'd arrays; release with ppf_free(). A failed load leaves the struct
 * zeroed and is safe to ppf_free(). */
int  ppf_load(PpfProfile *p, const uint8_t *data, size_t size);

/* Convenience wrapper: reads the whole file at `path` and calls ppf_load(). */
int  ppf_load_file(PpfProfile *p, const char *path);

void ppf_free(PpfProfile *p);

/* Number of tokens the parse consumed vs. the file's total token count.
 * ppf_load() sets these so callers (and the self-test) can assert a clean,
 * fully-consumed parse the same way apt_load's "zero leftover bytes" check
 * does for the binary formats. */
extern int g_ppf_last_tokens_total;
extern int g_ppf_last_tokens_consumed;

#endif
