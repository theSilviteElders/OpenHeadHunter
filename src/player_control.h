/* player_control.h -- the player's own "you are not driving right now" byte.
 *
 * Ground truth: `*(char*)(*(int*)0x8c2e1a38 + 3)`, a byte on the player
 * object. Eight write sites, all of the same shape -- cleared on entry to a
 * non-interactive beat and set again on the way out:
 *
 *   API[257] `FUN_8c025d0c`  -> 1     API[258] `FUN_8c025d1e`  -> 0
 *   API[524] `FUN_8c029724`  -> 0, then a door move + a modal message box
 *   API[525] `FUN_8c029798`  -> 1
 *   `FUN_8c030a64`           -> 0, then `set_game_mode(0x13)`
 *   `FUN_8c04ad62`           -> 1
 *   mode 15's own callback: 0 at the start of a focus sequence, 1 at its end
 *   (0x8c0a71fa / 0x8c0a723e), around the camera move and the message box.
 *
 * CORRECTION. `asb_api.c` filed API[257]/[258] as
 * `set/clear_player_visible_flag (tentative)` and offered "player targetable
 * by AI" or "player visible on radar" as candidates. Both are wrong in kind:
 * every single write site brackets a mode switch or a blocking beat, and none
 * of them touches AI or the radar. It is the agency gate.
 *
 * What this port does with it: `kmySetPlayerInputSuppressed()` drops exactly
 * the movement inputs (WASD, arrows, left stick) while it is clear. Not all
 * input -- the DC's blocking modes keep polling, they only take the character
 * away. No reader of the DC's byte was found through that global (the object
 * reads its own header), so what it gates BEYOND control is still open.
 */

#ifndef HH_PLAYER_CONTROL_H
#define HH_PLAYER_CONTROL_H

/* 1 = the player is driving (the DC's byte = 1), 0 = a scripted beat owns it. */
void player_control_set(int enabled);
int  player_control_enabled(void);

/* How many frames the port has spent with control taken away -- the direct
 * measure of the gate, in the same spirit as asb_block_skip_count(). */
unsigned long player_control_suppressed_frames(void);
void          player_control_tick(void);

#endif /* HH_PLAYER_CONTROL_H */
