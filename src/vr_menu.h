#ifndef HH_VR_MENU_H
#define HH_VR_MENU_H

#include "object.h"
#include "camera.h"
#include "title_screen.h"     /* TitleInput */

/* (676) Leila's VR menu -- the licence hub.  Game mode 3, API[529]
 * (FUN_8c118d54), read from cd1 (see todo.md 675/676):
 *
 *   VRMENU.ASB: flag 0xbd/1, mode 3, API[529](0,1) background + licence
 *   widgets (FUN_8c1190d8, all "VRMenu\..." at (0,0,1) -- the layout is in
 *   the meshes), fade, API[529](1,1) = FUN_8c118dcc: camera slot 0 at
 *   (0,0,-500), the list widget, sub-page 1 = the licence page
 *   (FUN_8c11b44e); API[529](5,1) briefings.  Event 13 -> API[529](2,0).
 *
 *   Tick FUN_8c11a2ee (from FUN_8c04ceac, every frame, mode 3 only) ->
 *   FUN_8c11a6f0 for the licence page: left/right = +-4 (DAT_8c152664),
 *   up/down = +-1 inside the group of four; the GLOW (_DAT_8c30ea00[5])
 *   is the cursor -- down past the last row hides it, up brings it back,
 *   A with it hidden LEAVES (B as well): DAT_8c152620 (came from the
 *   title) -> "MainMenu" with DAT_8c151e98 = 5, else "LEILA_OFFICE".  A
 *   on a licence: not available (FUN_8c11acb4 bit 0) -> "Skill level %d
 *   required" (rows 131/132, DAT_8c149f40[group] = 250/500/800/1300) for
 *   20 frames in Font_Menu centred at (220,400); available -> the
 *   two-row list "TAKE TEST" (155) / "CANCEL" (41) (FUN_8c11b66c at
 *   350,325 100x40); TAKE TEST (FUN_8c11b78e case 0): the par
 *   (DAT_8c152684[n]) to FUN_8c093080, then FUN_8c11c7a0 = the scene
 *   registry row "LICENCE_<name>" -> level change with its entry.
 *
 *   Drawer FUN_8c119734 -> by sub-page: 1 = FUN_8c119b72, the grid: the
 *   four icon models NOT_ACCESSIBLE / ACCESSIBLE / COMPLETED / RECORD each
 *   carry the 16 cells "x00y00".."x03y03"; per cell the one matching the
 *   licence's state bits (available / completed / target met) shows;
 *   FRAME01, bglayer_5_abutton, the GLOW at (96*col - 121, 36 - 39*row).
 *   Text: row 48 "Vr missions" centred 319/104 font_options_small; row 44
 *   "Level" 104/147 font_small 0xff78c8be; "C" "B" "A" "AAA" at x
 *   190/285/381/462 y 147 font_menu, orange 0xffff6e00 up to the unlocked
 *   tier (FUN_8c093048) else 0xff404040; "1".."4" at x 115, y
 *   196/234/272/310 orange; row 74 "EXIT" centred 320/344, alpha pulsing
 *   from 0x80 in steps of 0x10 while the glow is hidden, else 0x80; "OK"
 *   (47) 462/436 and "CANCEL" (41) 493/436 alpha 0x80, Font_EstileSmall.
 *
 *   2 = FUN_8c119f6c, the info page A opens on an available licence
 *   (FUN_8c11b66c): INFO_FRAME, INFO_LEVEL (cells "C01".."AA04", the level
 *   picture, only the licence's cell; names from FUN_8c11addc: group 0=C
 *   1=B 2=A 3=AA, then 0(n%4+1)), AB_BUTTONS; row 45 "Mission briefing"
 *   centred 319/104; row 44 "Level" 121/138 font_small; the caption
 *   (LICENCECAPTIONS.TXT line n) 260/147 font_menu orange; the briefing
 *   (LICENCEBRIEFINGS.TXT line n) word-wrapped by FUN_8c0e8854 in the box
 *   260..560 from y 171, white; row 108 "TARGET TIME" 260/263 purple
 *   0xff32aaff with DAT_8c152684[n] as " m:ss" right-aligned at 540; row
 *   46 "Record" 260/281; "Jack Wade" if the stored run byte 0x8c30f3a3+2n
 *   is set else "Hank Redwood" at 260/299 with the score (the byte, else
 *   DAT_8c1526c4[n]) right at 540; OK/CANCEL as above but both white; the
 *   list widget (DAT_8c152628) TAKE TEST (155) / CANCEL (41) at 350,325
 *   100x40 -- its callback FUN_8c11b78e: 0 = the par to FUN_8c093080 and
 *   FUN_8c11c7a0 (registry row LICENCE_<name> -> level change), 1 =
 *   FUN_8c11b44e back to the grid.
 *
 * Port: the widgets as GameObjects under the title camera (the meshes are
 * the pause menu's kind, raw XZ under a swapping root -- upright at 500),
 * text as an overlay hook, the exits as level changes.  API[529](5,1) =
 * FUN_8c1194a8 loads the 16 caption/briefing lines (677c).  Not built:
 * sub-page 0, the database -- only FUN_8c118dcc(1, 0) would open it and
 * no script passes 0; its drawer FUN_8c11b428 is the pause menu's
 * (document_screen.c) -- and the generic list widget's own drawer (the
 * TAKE TEST / CANCEL rows are two font_menu lines here).  FUN_8c093080,
 * which TAKE TEST calls with the par, is an empty function. */

void vr_menu_init(void);                  /* overlay hook, idempotent */
void vr_menu_page(int page, int arg);     /* API[529] pages 0/1/2/5 */
void vr_menu_stop(void);                  /* level teardown */
int  vr_menu_active(void);
void vr_menu_set_from_title(int on);      /* DAT_8c152620 */
/* DAT_8c151e94: the title's LEILA arm sets it with DAT_8c152620, NEW/LOAD
 * GAME clear it -- between the VR menu's leave and a new game no test can
 * run, so the one flag stands for both here. */
int  vr_menu_from_title(void);
void vr_menu_tick(Camera *cam, GameObject *player, float dt, const TitleInput *in);

#endif /* HH_VR_MENU_H */
