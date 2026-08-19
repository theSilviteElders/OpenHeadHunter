#ifndef HH_ASB_LEVEL_H
#define HH_ASB_LEVEL_H

#include <stddef.h>

/* The script-staged level change: API[229] (destination) + API[234] (entry
 * transform).  See `src/asb_api.c` for the ground truth on both.
 *
 * This lives in its own header rather than in `asb_vm.h` next to the other
 * ASB entry points purely to keep an in-progress file untouched; if that
 * constraint ever lifts, it belongs there.
 *
 * The DC never switches levels inside the script call -- it stages the
 * destination and raises a flag, and something outside the script pass acts
 * on it later.  This port stages identically, and this is the handover point:
 * the scene code calls asb_take_pending_level() once per frame, after
 * asb_manager_execute_all() has returned, and rebuilds the level if it
 * reports one.  Calling it from inside an API handler would tear the level
 * down while the script list is still being walked.
 *
 * Returns 0 when nothing is pending, 1 when a destination was staged without
 * an entry transform, and 2 when both were staged (only then are `pos`, `yaw`
 * and `camera_slot` written).  The pending request is cleared by the call, so
 * one request is applied exactly once.  `pos`, `yaw` and `camera_slot` may be
 * NULL.
 *
 * NOTE: no caller exists yet.  The level teardown/rebuild lives in
 * `game_main.c`, which this pass deliberately did not modify -- so the script
 * side is complete and the applying side is an open, clearly-bounded task,
 * not a half-finished one. */
int asb_take_pending_level(char *name_out, size_t name_cap,
                           float pos[3], float *yaw, int *camera_slot);

/* Resolve a script by name against the level's script pool, loading it from
 * the mounted archive on a miss. Returns the manager index, or -1.
 *
 * This is the shared half of what API[160] does; the spawn path needs it too,
 * because a spawned object's TYPE names the scripts it wants (the .AOB's ASLF
 * tag) and something has to turn those names into instances. See
 * `AOBModel.script_names` and todo.md (264). */
int asb_load_script_by_name(const char *name);

/* Like the above, but always creates a NEW instance rather than reusing one
 * already in the pool. A prop needs its own instance: its script keeps the
 * object handle and its own state in script variables, so several props
 * sharing one instance corrupt each other. See asb_api.c for the measurement
 * that made this necessary. */
int asb_load_script_instance(const char *name);

#endif /* HH_ASB_LEVEL_H */
