#ifndef HH_TITLE_SCREEN_H
#define HH_TITLE_SCREEN_H

#include "object.h"
#include "camera.h"

/* (670) The title screen -- game mode 1, ASB API[593]/[594], the DC's
 * FUN_8c0f0050 (build) / FUN_8c0f06f8 (tick, mode-1 callback A) /
 * FUN_8c0f0af4 (post-frame, callback B).  Read from the opcode, all cd1.
 *
 * The record (0x13c bytes at DAT_8c151e84) holds 15 handler slots at
 * +0x48..+0x80, state = (slot - 0x48) / 4; the ones this port walks:
 *
 *      0  LAB_8c0ed47c  logo_sega       62 frames, then 3
 *      3  LAB_8c0ed568  logo_adx        on entry result 1 (= Scene0.4xm,
 *                                       the ADX/4X ident), 62 frames, then 4
 *      4  LAB_8c0ed5ec  logo_4x         62 frames, then 2
 *      2  LAB_8c0ed4e4  logo_noisebox   62 frames, then 5 with result 2
 *                                       (= the intro Scene01_06.4xm, then
 *                                       state 5 with TitleScreenGM)
 *      5  LAB_8c0ed654  logo + press start; Start -> 6; idle with the
 *                                       music run out -> the attract movie
 *      6  LAB_8c0ed6c0  select: NEW GAME (-> 14) / LOAD GAME (-> 10) /
 *                                       LEILA (-> "VRMENU") / OPTIONS (-> 7)
 *     14  LAB_8c0ed9d4  training mission: Play | -> event 8 arg 20,
 *                                       Skip | -> event 8 arg 30; B -> 6
 *
 * Not walked here: 7 options (1936 B), 8..13 the VMU / load-game screens.
 * The widgets (FUN_8c0ef320) are "OBJECT\Menu\<name>.AOB" from
 * MAINMENU.AHF, built with FUN_8c09934a(type, 0, 0, -1, fr4=x, fr5=z,
 * fr6=y, 0, 0, 0): 640x480 quads at the origin, the depth in tiny z steps
 * (bglayer_2 -0.01, ring -0.02, bglayer_4 -0.03, buttons -0.05).  The
 * camera: slot 1 at (0, 0, -500) with the constructor's default focal
 * length of 500 px (FUN_8c0326fc, _DAT_8c032914), i.e. 640 units at 500
 * fill the 640x480 screen exactly.
 *
 * Text (FUN_8c0e9598 right-aligned, FUN_8c0e8460 left-aligned):
 *   state 6:  STRING_COLLECTION rows 59..62 in Font_Options_Big, right
 *             edge at x = 525 - width(" |"), y = 160/200/240/280; row 60
 *             (LOAD GAME) only with a VMU (FUN_8c09c42a); the cursor row
 *             pulses (+0x3c += 7 mod 250, triangle, +0x81), the others
 *             0xff828282.  "OK" (row 63) right-aligned at 472 and "EXIT"
 *             (row 49) left-aligned at 497, y = 437, Font_EstileSmall.
 *   state 14: row 88 "training mission" right at 620/160 white
 *             (Font_Options_Big), row 89 "(recommended)" right at 620/185
 *             0xffaaaaaa (FONT_OPTIONS_SMALL), rows 90/91 "Play |"/"Skip |"
 *             right at 520, y = 250/270 (FONT_OPTIONS_SMALL), cursor
 *             colours as above.
 *
 * Input (FUN_8c0f024c): pad rows 0xb/7 left, 0xc/8 right, 0xd/9 up,
 * 0xe/10 down with a repeat of 10 - n frames, 2 = A (target +0x90),
 * 3 = B (+0x94), 6 = Start (+0x98, state 5 only); FUN_8c0d6a64 plays
 * Menu samples 0 horizontal / 1 vertical / 2 OK / 3 cancel.
 *
 * Transitions (the tick): next != state -> +0x2c counts 20 frames with
 * FUN_8c070114(0,1,20) (to black), then the switch and (0,0,20) (reveal).
 *
 * Port: the widgets are GameObjects in the level's own manager, shown per
 * state; the camera is a CameraPathHook (like cani_loader.c); the text an
 * overlay hook; the two movies go through fmv_player.c; the choice fires
 * event 8 at the level script (MAINMENU.ASB), which does the level change
 * itself.  LEILA and LOAD GAME are logged and stay on the select screen. */

typedef struct {
    int nav_x, nav_y;       /* held: -1 / 0 / +1 */
    int a, b, start;        /* held */
} TitleInput;

void title_screen_init(void);                 /* overlay hook, idempotent */
void title_screen_start(void);                /* API[593] FUN_8c0f0050 */
void title_screen_stop(void);                 /* level teardown */
int  title_screen_active(void);
void title_screen_set_state(int state);       /* FUN_8c0f0bcc */
/* DAT_8c151e98: the state the NEXT title screen starts in (0 = the
 * logos).  FUN_8c11a6f0 sets 5 on the way out of the VR menu, and the
 * soft reset FUN_8c0d1230 (A+B+X+Y+Start) raises DAT_8c151d64 for the
 * same effect. */
void title_screen_set_start_state(int state);

/* Per frame from the level scene, before the camera update.  `player` is
 * hidden while the screen is up (the DC's menu level has no hero). */
void title_screen_tick(Camera *cam, GameObject *player, float dt, const TitleInput *in);

int  title_screen_state(void);
int  title_screen_widgets_loaded(void);

#endif /* HH_TITLE_SCREEN_H */
