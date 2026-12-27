/* camera_script.h -- (708) the scripted cameras of the AGD CAMS block, as
 * the DC drives them (FUN_8c036f40 per frame, FUN_8c032a72 on activation).
 *
 * The record (FUN_8c0c2006, 30 fields) lands in the 0x178-byte camera
 * instance like this -- every offset read out of the loader's opcodes:
 *
 *   f0..f2    -> +0x148  the GOAL position of the eye
 *   f3..f5    -> +0x154  the goal rotation, as (-f4, -f5, -f3) = (pitch, yaw, roll)
 *   f6        slot   f7+1 type (mode): 1 -> flags 0x002, 2 -> 0x003, 4 -> 0x001,
 *                                       7 -> 0x021, 8 -> 0x041
 *   f8..f10   -> +0x10c  a fixed point to look at (bit 0x1 without an object)
 *   f11, f12  -> +0x128/+0x12c  lock pitch / lock yaw (the look-at leaves them)
 *   f13       attach height: types 2/4/7/8 attach to the possessed object
 *             (the hero, or the bike when a vehicle record exists) with
 *             the offset (0, f13, 0)
 *   f14..f16  /100 -> +0x174/+0x170/+0x16c  look-at tracking scales
 *   f25       the horizontal FOV in RADIANS: focal = 0.5*width / tan(f25/2)
 *   type 7 (bit 0x20, FUN_8c03647c, the RAIL): A = f0..f2, B = vec_e,
 *   F = A + f22 (B - A); the goal follows the hero's XZ projection onto
 *   A->B, f17 * scale_z behind it toward F, clamped to the rail, height
 *   along the rail plus f23 within f24 of the hero
 *   type 8 (bit 0x40, FUN_8c03390c, the PIVOT): the eye sits on the ray
 *   from vec_f through the hero (+f13), |f0..f2 - vec_f| from the pivot;
 *   f29 != 0 holds the eye's height at f1
 *
 * Per frame (mode bits of +0xa8):
 *   !0x4    : eye  += (lim - eye) * min(0.15*G, 1), lim -> goal at 25 u/frame
 *             per axis (FUN_8c0a77c0; G = DAT_8c147b44, 1.0 at 30 fps)
 *    0x1    : P = attached object + offset, else +0x10c; goal_rot =
 *             look_at_euler(eye, P) (FUN_8c098b88), scaled about the
 *             rotation snapshot +0x160 when a scale is not 1, pitch/yaw
 *             each held by its lock (FUN_8c03679c)
 *   !0x4    : rot smoothed toward goal_rot the same way (FUN_8c06f866)
 *   !0x80 && !0x800: the _cam layer between hero+100 and the eye; a hit
 *             moves goal, lim AND eye to the hit point (FUN_8c0470da, mask
 *             0x80 = Camera, the hero exempt)
 * On activation (FUN_8c032a72): !0x4 -> eye = lim = goal; 0x1 -> one
 * look-at; rot = lim_rot = goal_rot; focal from +0x124.
 *
 * Slots 0..9 are the engine's own (FUN_8c032584); slot 0 (mode 0, flag 0x4)
 * is the follow camera game_main.c already models, so this module only
 * claims a slot the CAMS block filled. */
#ifndef CAMERA_SCRIPT_H
#define CAMERA_SCRIPT_H

#include "agd_loader.h"

void camera_script_register(const AgdCamera *c);     /* from agd_load() */
void camera_script_cut(void);                         /* (1743) next tick: no glide from the old place */
/* (1746) the monitor of SXX_LAB_ZWEIBERGS: while on, this pitch and yaw are the
 * active camera's goal rotation and fov_h (radians) its picture. */
void camera_script_aim(int on, float pitch, float yaw, float fov_h);
/* (1747) FUN_8c03550c(0): slot 0 becomes the camera of the deck boss
 * (flag 0x1000, FUN_8c035080 case 0), `gun` = its attached object's place */
void camera_script_boss(const float gun[3]);
struct GameObject;
void camera_script_boss_track(int mode, const struct GameObject *o);   /* (1939) */
void camera_script_reset(void);                       /* level teardown */
int  camera_script_active(void);                      /* the active slot is a CAMS camera */
/* API[144] (FUN_8c032cbc): the next activation glides from the previous
 * eye with these constants -- a * distance per frame, smoothing b for
 * the position, c / d for the rotation; b or d == 1.0 snaps that half. */
void camera_script_blend(int slot, float a, float b, float c, float d);
/* (709) slot 8, the engine's mode-13 band camera: API[150]'s trio and
 * API[151]'s placement behind the hero; opt-in with HH_CAM8=1 (the
 * handler's own collision passes are not read), else the chase camera */
void camera_script_set_band(float a, float b, float c);
/* (785) slot 7, the engine's mode-12 camera (FUN_8c035974): API[145]'s
 * five words (offset x/y/z from the hero's anchor, look height, horizontal
 * FOV in degrees), DAT_8c148874..884 = (-500, 680, 0, 100, 80) at boot */
void camera_script_set_mode12(int ox, int oy, int oz, int look_h, int fov_deg);
void camera_script_init_behind(float angle_rad, const float hero_pos[3], float hero_yaw);
/* the live camera's eye each frame the chase camera owns it (the glide's start) */
void camera_script_note_eye(const float eye[3]);
void camera_script_note_hero_yaw(float yaw);      /* (710) for the anchor's first placement */
int  camera_script_recenter(const float hero_pos[3], float hero_yaw, float angle_rad);   /* (711) FUN_8c0345c4 */

/* Once per frame with the possessed object's position.  Returns 1 and the
 * eye, the (pitch, yaw, roll) and the horizontal FOV (radians) when the
 * active slot is a CAMS camera; 0 leaves the caller's own camera alone. */
int  camera_script_frame(float dt, const float hero_pos[3],
                         float out_eye[3], float out_rot[3], float *out_fov_h);

/* The DC's rotation convention (FUN_8c098b88): forward =
 * (cos p * sin y, -sin p, cos p * cos y), pitch positive looks down. */
void camera_script_forward(const float rot[3], float out_dir[3]);

/* (1311) the rendered camera's view axis (unit, eye -> target), set once a
 * frame by game_main after camera_apply -- the stand-in for
 * FUN_8c09ae84(*0x8c148848), the active camera's axis.  Returns 0 before
 * the first frame. */
void camera_view_axis_set(const float eye[3], const float target[3]);
int  camera_view_axis(float out[3]);
/* (1318) the eye and the camera's own up (row 1 of its matrix, FUN_8c09ae56):
 * the given up made orthogonal to the view axis. */
void camera_view_up_set(const float up[3]);
int  camera_view_eye_up(float eye[3], float up[3]);

/* HH_CAMSCRIPT_TRACE=1 prints the active camera once a second. */
#endif /* CAMERA_SCRIPT_H */
