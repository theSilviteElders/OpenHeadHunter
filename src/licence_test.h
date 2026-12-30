#ifndef HH_LICENCE_TEST_H
#define HH_LICENCE_TEST_H

/* (677) The licence test frame -- API[536] (FUN_8c029984 -> FUN_8c092f88),
 * 111 call sites in the 17 LICENCE_* scripts.  Read from the opcode, cd1:
 *
 *   mode 3 (arg2 = licence 0..15, arg3 = target time in seconds)
 *          FUN_8c0941d4: the run begins.  _DAT_8c247648 = licence,
 *          _DAT_8c247658 = target, score _DAT_8c247654 = -1, result
 *          _DAT_8c247660 = -1, HP 100 / armour 50 (0x8c2e1ab0/b8), the
 *          list widget DAT_8c150e1c (0,200,640,60) in Font_Options_small,
 *          DAT_8c150e18 = 1 (the HUD below draws).
 *   mode 2 (arg2 = seconds)   FUN_8c0941b4: score = arg2 while running.
 *          The script counts: its event-0 timer adds 1 per second and
 *          calls this (LICENCE_C03.ASB instr 797..801).
 *   mode 1 (arg3 = seconds)   the run FAILED: score = arg3, then
 *          FUN_8c09403c -- result 1, game mode 0x1a (the old one saved in
 *          _DAT_8c24765c), voice floor 4 (FUN_8c0d7918), the list "Retry"
 *          (row 157) / "EXIT" (49), callback LAB_8c094100.
 *   mode 0 (arg3 = seconds)   the run is over: HP <= 0 -> mode 1, else
 *          FUN_8c093e8c -- beat = score < FUN_8c11c6d0(n) (lower is
 *          better), FUN_8c11c70c records the run, "granted" when the
 *          group is above the tier (flag 12) and all four of its licences
 *          are now completed; result 0, the list "PLAY AGAIN" (105) /
 *          "EXIT" (49), callback LAB_8c093db4.
 *   mode 4 vr_status.c (the three lights); mode 5 FUN_8c093d40(1) = mode
 *          0x1a + voice floor without a list; mode 6 FUN_8c09436c teardown.
 *
 *   The list (FUN_8c11dca0): up/down move, A commits the cursor row, B
 *   commits the LAST row; both fire event 0x19 at the scripts and call
 *   the callback.  Row 0 = FUN_8c093d40(0) (mode back, list hidden,
 *   result -1) + FUN_8c0dcc50 (the checkpoint back) + FUN_8c09568c +
 *   event 1 to the level script = the level restarts (PLAY AGAIN also
 *   copies the two flag snapshots and fades in over 30/25 frames); row 1
 *   = fade out + FUN_8c095444("VRMenu").
 *
 *   Drawer FUN_8c09346c (from the 2D pass), only with DAT_8c150e18 and
 *   flag (0x84, 0xff):
 *     running: "TIME" (row 107) font_estilesmall at 40/32, the score as
 *              "00:00" in Counter30 at 40/45; with a target: "TARGET
 *              TIME" (108) at 40/76 and the target at 40/89.
 *     over:    a black panel whose alpha climbs 15 a frame to 210
 *              (DAT_8c150e4c), then after DAT_8c150e48 frames:
 *              result 0: "CLEARED" (106) Font_Message centred 320/100
 *              white, "YOUR TIME: m:ss" (109) and "RECORD TIME: m:ss"
 *              (110, FUN_8c11c6d0) Font_options_small centred at y 190 /
 *              210; result 1: "FAILED" (111) centred 320/200 orange
 *              0xffff6e00 (result 2 "Pause" (156) at 320/180);
 *              beat: "NEW RECORD" (36) Font_Options_Small centred 320/143,
 *              alpha 105 + 150 * tri(counter, 20)/10 in orange;
 *              granted: "%s LICENSE GRANTED" (153) with C/B/A/AAA at
 *              320/165, same pulse.  The list rows sit at y 255 in
 *              Font_Estile height * 2 -- its own drawer (FUN_8c11d814) is
 *              not read; two centred rows stand in for it.
 *
 * Port: the frame is a state block here, the API arms are
 * licence_test_api(), the list runs in licence_test_tick() from the
 * level scene and answers with what the callback did; the level rebuild
 * (restart) and the level change (exit) are the caller's. */

void licence_test_init(void);                       /* overlay hook, idempotent */
void licence_test_api(int mode, int arg2, int arg3);/* API[536] modes 0/1/2/3/5/6 */
void licence_test_reset(void);                      /* level teardown */
int  licence_test_active(void);
int  licence_test_paused(void);     /* (2056) 0x8c247664: the VR pause list is up */                     /* DAT_8c150e18 */
int  licence_test_result(void);                     /* _DAT_8c247660 */
int  licence_test_pause(void);                      /* (1806) FUN_8c09308a, Start in a VR test */

enum { LICENCE_TEST_NONE = 0, LICENCE_TEST_BUSY, LICENCE_TEST_RESTART, LICENCE_TEST_EXIT };

/* Per frame while a list is up.  `nav` -1/0/+1 edges, `confirm`/`cancel`
 * edges.  Returns NONE when nothing is up, BUSY while the list waits,
 * RESTART / EXIT once (the caller rebuilds the level / changes it). */
int  licence_test_tick(float dt, int nav, int confirm, int cancel);

#endif /* HH_LICENCE_TEST_H */
