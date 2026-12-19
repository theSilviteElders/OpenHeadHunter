#ifndef HH_SHIP_PUZZLE_H
#define HH_SHIP_PUZZLE_H
/* (1745) The chemicals puzzle in SXX_SHIP_MAIN_F2, API[399]/[400]: "Mix
 * chemicals to match color sample" (String_Collection row 118).
 *
 * ROM
 * ---
 * API[399] = FUN_8c027b8c -> FUN_8c0ab790: load the five Puzzle\Ship models.
 * API[400] = FUN_8c027bac -> FUN_8c0abd4c, blocking (hook FUN_8c0abe50, level
 *   0x205, input set 12): 1 = solved, 0 = left.
 *
 * FUN_8c0ab934: no pick yet (five -1 at 0x8c25aef4), the sample = five
 *   FUN_8c0b6cc4(0, 2) at 0x8c25af08.
 * FUN_8c0abe50 per frame:
 *   left/right  cursor 0..3 (0x8c25aef0, starts at 1), wraps; held = one step
 *               every 0.35 s (0x8c25aee0/aee8)
 *   A           0..2: the next pick, then one second without input;
 *               3 (CANCEL): return 0
 *   B           return 0
 *   one second after the fifth pick: FUN_8c0abca8 compares how often each of
 *   the three colours occurs -- equal: return 1; else a NEW sample.
 * FUN_8c0ab9a8 (168, 318) and (218, 318): the two columns, 29 wide, 20 high per
 *   pick, colour = 255 * count / picks for red, green, blue; the newest pick
 *   grows in over its second. */
struct asb_script;
void ship_puzzle_load(void);                     /* API[399] */
int  ship_puzzle_start(struct asb_script *s);    /* API[400]; 1 = running, the answer is written later */
int  ship_puzzle_blocks(struct asb_script *s);
void ship_puzzle_tick(float dt);
void ship_puzzle_draw(void);
void ship_puzzle_reset(void);                    /* level change */
#endif
