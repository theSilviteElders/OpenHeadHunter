/* level_flags.h -- (1181) the per-level base of the AGD flag banks.
 *
 * The condition-flag array persists across level changes and in saves (only
 * boot and New Game clear it, FUN_8c070f60). The AGD banks are therefore not
 * indexed by the raw door/item/look-at number but by number + a per-level
 * base, looked up by the level index the level script hands API[231]
 * (FUN_8c025fac -> FUN_8c094e6c(n) stores n in 0x8c150e60):
 *
 *   doors   banks 0x00/0x10/0x20  FUN_8c094d98  table 0x8c150e74
 *   items   bank  0x50            FUN_8c094db6  table 0x8c150fe4
 *   look-at banks 0x30/0x40       FUN_8c094de2  table 0x8c151154
 *
 * Every reader and writer of those banks has to go through the same resolver,
 * or a script's write and the loader's read land on different bits.
 * HH_LEVEL_FLAG_BASE=0 = base 0 everywhere (the old identity). */
#ifndef LEVEL_FLAGS_H
#define LEVEL_FLAGS_H

#define LEVEL_FLAGS_LEVELS 92

void level_flags_set_level(int n);   /* API[231] */
int  level_flags_level(void);
int  level_flag_door(int index);
int  level_flag_item(int index);
int  level_flag_loat(int index);

#endif
