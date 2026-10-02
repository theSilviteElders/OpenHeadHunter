/* quick_select.h -- (806) the quick-select wheel: how the player picks a
 * weapon (or uses Health) during play.
 *
 * Ground truth: FUN_8c0ae260 (per frame, only in game mode 5 = on foot),
 * read from the raw disassembly and Ghidra's control flow (its FPU reading
 * is noise; the constants come from the literal pools):
 *
 * THE LIST: a zero-terminated id list per character -- Jack 0x8c151aa4
 *   {2, 3, 4, 9, 8, 5, 7, 1, 6, 56, 13}, Angela 0x8c151ad4 {12, 7, 1, 6,
 *   56, 13} -- filtered to ids held in the bank (count != 0) whose usable
 *   flag (item record +0x10, DAT_8c14db04) is set.
 * THE KEYS: virtual keys 11..14 = the D-pad up/down/left/right
 *   (reference_pad_mapping); exactly one may be down, else none counts.
 *   Closed: up, down or right opens it (Menu\QuickMenuOpen), the cursor on
 *   the item last confirmed (_DAT_8c25b088).  Open: up = previous, down =
 *   next (Menu\QuickMenuScroll, only with 2+ entries), right = confirm,
 *   edge-gated by DAT_8c151b30 (Menu\QuickMenuClose).  Left is the reload
 *   and never part of the wheel.  All three sounds group 0x1f, gain 0.4.
 * CONFIRM: a weapon (FUN_8c08fb5a) -> FUN_8c08feb4(id), deferred through
 *   _DAT_8c25b07c while ctx+0x13c == 0; anything else -> FUN_8c08f6b8(id),
 *   the use table 0x8c150d7c: Health (13) -> FUN_8c0901d8 = if max HP >
 *   HP: heal by the maximum, remove one Health.  Filofax/goggles/
 *   adrenaline/shades have callbacks the port does not carry.
 * TIMING (seconds of game time since the last key): fade in over 0.2 s
 *   (x1275), full to 5.0 s, fade out to 5.2 s, then closed.
 *
 * (816) THE REPEAT GATE (0x8c0ae622..0x8c0ae6a0): an action within 0.4 s
 *   (0x8c0ae67c) of the last one does not count; no key puts the stamp
 *   _DAT_8c25b094 to now - 1, so the next press passes at once; opening
 *   stamps now, so the first 0.4 s are locked.  A scroll sets the fade
 *   clock to now - 0.2 (fully shown at once), a confirm to now - 5.0 (the
 *   fade-out starts at once).
 * (817) THE DEFERRAL: a weapon confirmed while ctx+0x13c is 0 waits in
 *   _DAT_8c25b07c, swallows the keys, and is applied once the hero may
 *   switch; ctx+0x13c = action weight ctx+0x188 == 0 && no reload && no
 *   shot pending (0x8c1074ea).  The port asks only the last two.  The close
 *   sound plays only for a weapon applied at once.  HH_QUICK_BUSY="a-b".
 * Not ported, named: * the icon wheel's rotation animation (the port draws the three names;
 * _DAT_8c25b098/9c/a0 = 90 on up/down/confirm drive it).
 * Keyboard: 1 = up, 2 = down, 3 = right.  HH_QUICK_TEST="<call>:<u|d|r>,..."
 * holds a key on that overlay call; HH_QUICK_ITEMS="<id>,..." puts items into
 * the bank once; HH_QUICK_TRACE=1 prints. */
#ifndef QUICK_SELECT_H
#define QUICK_SELECT_H

/* hooks the wheel into the overlay pass; idempotent */
void quick_select_install(void);
int  quick_select_open(void);
/* (833) the use callback of a non-weapon item (table 0x8c150d7c, called by
 * FUN_8c08f6b8 and the pause menu's ITEM page); 0 = none in the port */
int  quick_select_use_item(int id);
/* (836) whether the port carries a use callback for `id` (no side effect) */
int  quick_select_has_use(int id);

#endif
