#ifndef HH_PLAYER_DEATH_H
#define HH_PLAYER_DEATH_H

#include "object.h"

/* (667) The hero's death and the Game Over screen -- the DC's chain, read
 * from the opcode (all cd1):
 *
 *   hero machine (undiscovered block 0x8c103100 ff., at 0x8c10344c):
 *     ctx+0x9c (HP) == 0  ->  FUN_8c102c98(ctx)
 *   FUN_8c102c98  once (not while +0x198 == 0xd with +0x188 set): state
 *     +0x198 = 0xd, clip +0x194 = 0x4c (= "DIE" in JACK.AAD), +0x188 =
 *     1e-4, +0x184 = 0.25, speed +0x80 = 0; FUN_8c08e704(0) (gadget
 *     controller off); FUN_8c05cb68(): mailbox 0x400000 (HeroDied) to
 *     every enemy.
 *   state 0xd tick (0x8c1095fa ff.): with clip 0x4d/0x4e (the explosion
 *     deaths) a sound at one frame and FUN_8c073190 at another; with DIE,
 *     FUN_8c073190 once the frame counter +0x18c reads 0 (clip over).
 *   FUN_8c073190 (= API[436] trigger_game_over): save the mode in
 *     0x8c238748, enter mode 0x1c, music "GameOverGM" (FUN_8c09f010),
 *     fade (FUN_8c070114(0,0,0)); 0x8c238750 = 15 s, 0x8c238758 = 1 s.
 *   mode 0x1c tick (0x8c07330c): after 1 s draw "Continue" / "EXIT"
 *     (String_Collection rows 140/141, font_options_small, centred at
 *     x=320, y=230/250) and the countdown in font_options_big at y=290;
 *     up/down pick, confirm: 0 -> FUN_8c0dcb04 (restore the checkpoint
 *     taken at level entry and reload the scene), 1 -> "MainMenu"; the
 *     countdown running out -> "MainMenu".
 *
 * Port: the same states over player_hp.c's HP, Jack's own DIE clip, the
 * enemy mailbox, game_mode_set(0x1c) and music_play("GameOverGM").  The
 * two exits are reported to the caller (game_main.c owns the scene
 * teardown/rebuild): PLAYER_DEATH_CONTINUE = rebuild the current level,
 * PLAYER_DEATH_EXIT = request "MainMenu" (a scene this port does not
 * have -- the request is logged and the level rebuilt instead). */

enum {
    PLAYER_DEATH_NONE = 0,       /* alive, nothing to do */
    PLAYER_DEATH_BUSY,           /* dying or on the Game Over screen */
    PLAYER_DEATH_CONTINUE,       /* "Continue" chosen: rebuild the level */
    PLAYER_DEATH_EXIT            /* "EXIT" chosen or 15 s over: main menu */
};

void player_death_reset(void);      /* level (re)start */
void player_death_revive(GameObject *jack);   /* Continue in place: state back, STAND clip */
void player_death_init(void);       /* overlay hook, idempotent */

/* Per frame, after the HP for the frame is settled.  `nav` is -1/0/+1
 * (menu cursor), `confirm` an edge. */
int  player_death_tick(GameObject *jack, float dt, int nav, int confirm);

/* (1742) FUN_8c073190 called by a script, API[436]: the Game Over screen
 * without a death before it (a lost fight, a bomb gone off). */
void player_death_game_over(void);

int  player_death_active(void);     /* 1 from the moment HP hit 0 */
#endif /* HH_PLAYER_DEATH_H */
